/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* stats_display: the pages (always built: the console prints them) and the display task (CONFIG_STATS_DISPLAY). */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include <esp_sdr/esp_sdr.h>

#include "stats_display.h"

#if CONFIG_STATS_DISPLAY
#include "driver/gpio.h"
#include "panel.h"
#endif

#define BLOCK "\x7f" /* the font's full block */

void stats_display_line(struct stats_display_page *out, int line, const char *fmt, ...)
{
	if (line < 0 || line >= STATS_DISPLAY_LINES) return;
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(out->line[line], sizeof(out->line[line]), fmt, ap);
	va_end(ap);
}

const char *stats_display_band(uint32_t mhz)
{
	/* FDD downlinks the S3 radio reaches (1840-2690 MHz in parts); overlaps give the common band. */
	static const struct { uint16_t lo, hi; const char *name; } bands[] = {
		{1805, 1880, "B3"}, {1930, 1995, "B2"}, {1995, 2020, "B70"}, {2110, 2170, "B1"},
		{2170, 2200, "B66"}, {2350, 2360, "B30"}, {2620, 2690, "B7"},
	};
	for (size_t i = 0; i < sizeof(bands) / sizeof(bands[0]); i++)
		if (mhz >= bands[i].lo && mhz <= bands[i].hi) return bands[i].name;
	return "";
}

void stats_display_duration(char *s, size_t size, int64_t seconds)
{
	const unsigned d = (unsigned)(seconds / 86400), h = (unsigned)(seconds / 3600 % 24),
		       m = (unsigned)(seconds / 60 % 60), sec = (unsigned)(seconds % 60);
	if (d) snprintf(s, size, "%ud %02u:%02u:%02u", d, h, m, sec);
	else snprintf(s, size, "%02u:%02u:%02u", h, m, sec);
}

void stats_display_bar(char *s, int width, float value, float full)
{
	int k = full > 0.0f ? (int)(value / full * (float)width + 0.5f) : 0;
	k = k < 0 ? 0 : k > width ? width : k;
	for (int i = 0; i < width; i++) s[i] = i < k ? BLOCK[0] : '.';
	s[width] = 0;
}

/* RADIO: the esp_sdr counters, and their rates since the previous call with the same `prev`. */
struct radio_prev {
	struct esp_sdr_stats s;
	int64_t us;
};

static float per_s(uint64_t now, uint64_t before, float dt) { return dt > 0.0f ? (float)(now - before) / dt : 0.0f; }

static void page_radio(struct stats_display_page *p, struct radio_prev *prev, bool tx)
{
	struct esp_sdr_stats s;
	esp_sdr_stats_get(&s);
	const int64_t us = esp_timer_get_time();
	const float dt = prev->us ? (float)(us - prev->us) / 1e6f : 0.0f;
	const struct esp_sdr_stats b = prev->us ? prev->s : s;
	prev->s = s;
	prev->us = us;

	snprintf(p->title, sizeof(p->title), "RADIO");
	if (esp_sdr_ready) {
		const uint32_t mhz = esp_sdr_get_freq();
		stats_display_line(p, 0, "LO   %lu MHz %s", (unsigned long)mhz, stats_display_band(mhz));
	} else {
		stats_display_line(p, 0, "LO   radio not up yet");
	}
	stats_display_line(p, 1, "xtal %+ld ppb", (long)esp_sdr_get_freq_corr_ppb());
	stats_display_line(p, 2, "RX   %.1f/s %.2f MS/s", (double)per_s(s.rx_captures, b.rx_captures, dt),
			   (double)(per_s(s.rx_samples, b.rx_samples, dt) / 1e6f));
	stats_display_line(p, 3, "     %lu cap %lu err", (unsigned long)s.rx_captures, (unsigned long)s.rx_errors);
	stats_display_line(p, 4, "     %.1f Ms, gain fix %lu", (double)s.rx_samples / 1e6,
			   (unsigned long)s.rx_gain_refreshes);
	if (tx) {
		stats_display_line(p, 5, "TX   %.1f fr/s %lu fr", (double)per_s(s.tx_frames, b.tx_frames, dt),
				   (unsigned long)s.tx_frames);
		stats_display_line(p, 6, "     late %lu err %lu", (unsigned long)s.tx_late, (unsigned long)s.tx_errors);
		stats_display_line(p, 7, "     sessions %lu", (unsigned long)s.tx_sessions);
	} else {
		stats_display_line(p, 5, "TX   none: receive only");
	}
	stats_display_line(p, 8, "tune %lu, %.1f/s", (unsigned long)s.tunes, (double)per_s(s.tunes, b.tunes, dt));
}

static const char *reset_text(esp_reset_reason_t r)
{
	switch (r) {
	case ESP_RST_POWERON: return "power on";
	case ESP_RST_EXT: return "reset pin";
	case ESP_RST_SW: return "software";
	case ESP_RST_PANIC: return "crash";
	case ESP_RST_INT_WDT:
	case ESP_RST_TASK_WDT:
	case ESP_RST_WDT: return "watchdog";
	case ESP_RST_DEEPSLEEP: return "deep sleep";
	case ESP_RST_BROWNOUT: return "brownout";
	case ESP_RST_USB: return "USB";
	case ESP_RST_JTAG: return "JTAG";
	default: return "other";
	}
}

static void page_system(struct stats_display_page *p, const struct stats_display_app *app)
{
	char up[16];
	esp_chip_info_t chip;
	const esp_app_desc_t *desc = esp_app_get_description();
	esp_chip_info(&chip);
	stats_display_duration(up, sizeof(up), esp_timer_get_time() / 1000000);
	snprintf(p->title, sizeof(p->title), "SYSTEM");
	stats_display_line(p, 0, "up   %s", up);
	stats_display_line(p, 1, "boot %s", reset_text(esp_reset_reason()));
	stats_display_line(p, 2, "RAM  %uk free %uk low",
			   (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
			   (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));
	stats_display_line(p, 3, "     %uk largest block",
			   (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
	stats_display_line(p, 4, "chip S3 rev %d.%d, %d cores", chip.revision / 100, chip.revision % 100, chip.cores);
	stats_display_line(p, 5, "app  %s", app->name);
	stats_display_line(p, 6, "     %s", desc->version);
	stats_display_line(p, 7, "idf  %s", esp_get_idf_version());
	stats_display_line(p, 8, "tasks %u", (unsigned)uxTaskGetNumberOfTasks());
}

/* Page k of all of them: the app's, then RADIO and SYSTEM. */
static int page_count(const struct stats_display_app *app) { return app->pages + 2; }

static void page_fill(const struct stats_display_app *app, int k, struct radio_prev *prev,
		      struct stats_display_page *p)
{
	memset(p, 0, sizeof(*p));
	if (k < app->pages) app->fill(k, p);
	else if (k == app->pages) page_radio(p, prev, app->tx);
	else page_system(p, app);
}

/* The header in cols characters: the title left, the uptime right. */
static void header(char *out, int cols, const char *title)
{
	char up[16];
	stats_display_duration(up, sizeof(up), esp_timer_get_time() / 1000000);
	const int ul = (int)strlen(up);
	memset(out, ' ', (size_t)cols);
	out[cols] = 0;
	const int room = cols - ul - 1;
	const int tl = (int)strnlen(title, (size_t)(room > 0 ? room : 0));
	memcpy(out, title, (size_t)tl);
	if (ul <= cols) memcpy(out + cols - ul, up, (size_t)ul);
}

void stats_display_print(const struct stats_display_app *app, int (*print)(const char *fmt, ...))
{
	static struct radio_prev prev; /* the console's own rates: since its previous `stats` */
	static struct stats_display_page p;
	char head[STATS_DISPLAY_COLS + 1];
	for (int k = 0; k < page_count(app); k++) {
		page_fill(app, k, &prev, &p);
		header(head, STATS_DISPLAY_COLS, p.title);
		print("== %s\n", head);
		for (int i = 0; i < STATS_DISPLAY_LINES; i++)
			if (p.line[i][0]) print("   %s\n", p.line[i]);
	}
}

#if CONFIG_STATS_DISPLAY

#define BUTTON_GPIO CONFIG_STATS_DISPLAY_BUTTON_GPIO
#define POLL_MS	    30

static const struct stats_display_app *g_app;
static int g_cols, g_rows;
static char g_shown[STATS_DISPLAY_LINES + 1][STATS_DISPLAY_COLS + 1]; /* what each row shows now */

/* Draw the rows that changed (or all of them). */
static void show(const struct stats_display_page *p, bool all)
{
	char text[STATS_DISPLAY_COLS + 1];
	for (int r = 0; r < g_rows && r <= STATS_DISPLAY_LINES; r++) {
		if (r == 0) {
			header(text, g_cols, p->title);
		} else {
			const char *s = p->line[r - 1];
			const int n = (int)strnlen(s, (size_t)g_cols);
			memcpy(text, s, (size_t)n);
			memset(text + n, ' ', (size_t)(g_cols - n));
			text[g_cols] = 0;
		}
		if (all || strcmp(text, g_shown[r]) != 0) {
			stats_panel_row(r, text, r == 0);
			memcpy(g_shown[r], text, (size_t)g_cols + 1);
		}
	}
}

static void display_task(void *arg)
{
	(void)arg;
	static struct stats_display_page p;
	static struct radio_prev prev;
	const TickType_t refresh = pdMS_TO_TICKS(CONFIG_STATS_DISPLAY_REFRESH_MS);
	const TickType_t turn = pdMS_TO_TICKS(CONFIG_STATS_DISPLAY_PAGE_S * 1000);
	TickType_t drawn = 0, turned = xTaskGetTickCount();
	int page = 0, was_up = 1;
	bool all = true;
	for (;;) {
		const TickType_t now = xTaskGetTickCount();
		bool next = false;
		if (BUTTON_GPIO >= 0) {
			const int up = gpio_get_level(BUTTON_GPIO);
			next = was_up && !up; /* pressed (active low) */
			was_up = up;
		} else {
			next = now - turned >= turn;
		}
		if (next) {
			page = (page + 1) % page_count(g_app);
			turned = now;
			all = true;
		}
		if (all || now - drawn >= refresh) {
			page_fill(g_app, page, &prev, &p);
			show(&p, all);
			drawn = now;
			all = false;
		}
		vTaskDelay(pdMS_TO_TICKS(POLL_MS));
	}
}

esp_err_t stats_display_start(const struct stats_display_app *app)
{
	if (g_app) return ESP_ERR_INVALID_STATE;
	esp_err_t err = stats_panel_init(&g_cols, &g_rows);
	if (err != ESP_OK) return err;
	if (g_cols > STATS_DISPLAY_COLS) g_cols = STATS_DISPLAY_COLS;
	if (BUTTON_GPIO >= 0) {
		const gpio_config_t io = {.pin_bit_mask = 1ULL << BUTTON_GPIO, .mode = GPIO_MODE_INPUT,
					  .pull_up_en = GPIO_PULLUP_ENABLE};
		err = gpio_config(&io);
		if (err != ESP_OK) return err;
	}
	g_app = app;
	/* Core 0, just above idle: the radio's tasks own core 1. */
	if (xTaskCreatePinnedToCore(display_task, "display", 4096, NULL, 1, NULL, 0) != pdPASS) {
		g_app = NULL;
		return ESP_ERR_NO_MEM;
	}
	return ESP_OK;
}

#else

esp_err_t stats_display_start(const struct stats_display_app *app)
{
	(void)app;
	return ESP_ERR_NOT_SUPPORTED;
}

#endif
