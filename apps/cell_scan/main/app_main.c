/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* cell_scan: receive only. Lists the LTE cells the board hears (scan.c) and measures the board's crystal against
 * them; console commands on the "scan" task (core 1). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_idf_version.h"
#include "esp_system.h"

#include <esp_sdr/esp_sdr.h>

#include "board_xtal.h"
#include "lab_shell.h"
#include "scan.h"
#include "sdr_os.h"
#include "stats_display.h"

#define SCAN_CORE 1
#define P sdr_console_printf

static const char build_stamp[] = LTE_BUILD_STAMP;
static struct cell g_cells[SCAN_CELLS_MAX];
static int g_n = -1;		/* cells of the last scan, -1: none yet */
static bool g_stored;		/* the crystal value came from NVS */

/* Every FDD band the radio reaches (1840-2780 MHz), as kHz ranges. */
static const int32_t all_ranges[][2] = {
	{1840000, 1880000}, {1930000, 2020000}, {2110000, 2200000}, {2350000, 2360000}, {2620000, 2690000},
};

static int32_t mhz_to_khz(const char *s) { return (int32_t)lroundf(strtof(s, NULL) * 10.0f) * 100; }

/* After a scan: the crystal measured again on the strongest cell; stored when new or off by more than the tolerance
 * (cells drift a little). Flash is written here, with the radio idle. */
static void calibrate(void)
{
	enum { tolerance_ppb = 1000 };
	int32_t ppb, stored;
	int which;
	if (scan_xtal_measure(g_cells, g_n, &ppb, &which) != 0) return;
	if (labs(ppb) > SCAN_XTAL_MAX_PPB) {
		P("crystal: %ld ppb is beyond +-%d ppm: not used (check the board, or scan with `ppb` set near it)\n",
		  (long)ppb, SCAN_XTAL_MAX_PPB / 1000);
		return;
	}
	const bool have = board_xtal_load(&stored) == 0;
	const bool store = !have || labs(stored - ppb) > tolerance_ppb;
	P("crystal: %ld ppb (cell at %ld.%ld MHz, PCI %d)", (long)ppb, (long)(g_cells[which].khz / 1000),
	  (long)(g_cells[which].khz % 1000 / 100), g_cells[which].pci);
	if (!store) {
		P(", stored %ld ppb is within %d ppb: kept\n", (long)stored, tolerance_ppb);
		ppb = stored;
	} else {
		g_stored = board_xtal_store(ppb) == 0;
		P("%s\n", g_stored ? ", stored" : ", NOT stored (NVS error)");
	}
	(void)esp_sdr_set_freq_corr_ppb(ppb);
}

/* scan | scan <band> | scan <from MHz> <to MHz> */
static void cmd_scan(char **w, int n)
{
	int32_t r[1][2];
	const int32_t (*ranges)[2] = all_ranges;
	int count = sizeof(all_ranges) / sizeof(all_ranges[0]);
	if (n == 3) {
		r[0][0] = mhz_to_khz(w[1]);
		r[0][1] = mhz_to_khz(w[2]);
		ranges = (const int32_t (*)[2])r, count = 1;
	} else if (n == 2) {
		const int band = atoi(w[1]);
		r[0][0] = r[0][1] = 0;
		for (int32_t k = 1840000; k <= 2780000; k += 100)
			if (scan_band(k) == band) {
				if (!r[0][0]) r[0][0] = k;
				r[0][1] = k;
			}
		if (!r[0][0]) {
			P("scan: band %d is not an FDD band this radio reaches\n", band);
			return;
		}
		ranges = (const int32_t (*)[2])r, count = 1;
	}
	g_n = scan_run(ranges, count, g_stored ? 3 : CS_SHIFTS_WIDE, g_cells, SCAN_CELLS_MAX);
	scan_print(g_cells, g_n);
	calibrate();
}

/* xtal: the stored crystal value; xtal clear: forget it (the next scan measures again). */
static void cmd_xtal(char **w, int n)
{
	int32_t ppb;
	if (n == 2 && !strcmp(w[1], "clear")) {
		g_stored = false;
		P("xtal: %s\n", board_xtal_clear() == 0 ? "cleared; the next scan measures it again" : "clear failed");
	} else if (board_xtal_load(&ppb) == 0) {
		P("xtal: %ld ppb (stored)\n", (long)ppb);
	} else {
		P("xtal: nothing stored yet; a scan that finds a cell measures it\n");
	}
}

/* The status pages (components/stats_display): SCAN (what the scan does now) and CELLS (the cells found). Read
 * while the scan task writes: a line may show a cell being replaced; the next redraw is right. */
static void page_scan(struct stats_display_page *p)
{
	const struct scan_status *st = &scan_status;
	const long mhz = (long)(st->khz / 1000), tenth = (long)(st->khz % 1000 / 100);
	char bar[21];
	switch (st->mode) {
	case SCAN_SCANNING:
		snprintf(p->title, sizeof(p->title), "SCAN %d%%", st->total ? st->points * 100 / st->total : 0);
		stats_display_line(p, 0, "at    %ld.%ld MHz %s", mhz, tenth, stats_display_band((uint32_t)mhz));
		stats_display_line(p, 1, "point %d of %d", st->points, st->total);
		stats_display_bar(bar, 20, (float)st->points, (float)st->total);
		stats_display_line(p, 2, "[%s]", bar);
		stats_display_line(p, 3, "cells %d so far", st->cells);
		break;
	case SCAN_LOCKED:
		snprintf(p->title, sizeof(p->title), "LOCK");
		stats_display_line(p, 0, "at    %ld.%ld MHz %s", mhz, tenth, stats_display_band((uint32_t)mhz));
		if (st->pci < 0) {
			stats_display_line(p, 1, "no cell");
			break;
		}
		stats_display_line(p, 1, "PCI   %d", st->pci);
		stats_display_line(p, 2, "sig   %.1f dB (relative)", (double)st->signal_db);
		stats_display_line(p, 3, "SNR   %.1f dB", (double)st->snr_db);
		stats_display_bar(bar, 20, st->snr_db, 20.0f);
		stats_display_line(p, 4, "[%s]", bar);
		stats_display_line(p, 5, "off   %+.0f Hz", (double)st->cfo_hz);
		break;
	case SCAN_SELFTEST:
		snprintf(p->title, sizeof(p->title), "SELFTEST");
		stats_display_line(p, 0, "made-up cells through");
		stats_display_line(p, 1, "the detector (~30 s)");
		break;
	default:
		snprintf(p->title, sizeof(p->title), "SCAN idle");
		if (g_n < 0) {
			stats_display_line(p, 0, "no scan yet: type");
			stats_display_line(p, 1, "scan, or scan <band>");
		} else {
			int best = -1;
			for (int i = 0; i < g_n; i++)
				if (best < 0 || g_cells[i].signal_db > g_cells[best].signal_db) best = i;
			stats_display_line(p, 0, "cells %d (last scan)", g_n);
			if (best >= 0)
				stats_display_line(p, 1, "best  %ld.%ld B%d PCI %d", (long)(g_cells[best].khz / 1000),
						   (long)(g_cells[best].khz % 1000 / 100), g_cells[best].band, g_cells[best].pci);
		}
		break;
	}
	stats_display_line(p, 7, "xtal  %+ld ppb %s", (long)esp_sdr_get_freq_corr_ppb(),
			   g_stored ? "stored" : "not stored");
	stats_display_line(p, 8, "cmds  scan lock xtal stats");
}

static void page_cells(struct stats_display_page *p)
{
	const bool scanning = scan_status.mode == SCAN_SCANNING;
	const int n = scanning ? scan_status.cells : g_n < 0 ? 0 : g_n;
	snprintf(p->title, sizeof(p->title), "CELLS %d", n);
	if (n == 0) {
		stats_display_line(p, 0, g_n < 0 && !scanning ? "no scan yet" : "none found");
		return;
	}
	stats_display_line(p, 0, "   MHz band PCI   dB  SNR");
	for (int i = 0; i < n && i < STATS_DISPLAY_LINES - 1; i++) {
		if (i == STATS_DISPLAY_LINES - 2 && n > STATS_DISPLAY_LINES - 1) {
			stats_display_line(p, i + 1, "+%d more: `stats` lists", n - i);
			break;
		}
		const struct cell *c = &g_cells[i];
		stats_display_line(p, i + 1, "%4ld.%ld  %3d %3d %5.1f %4.1f", (long)(c->khz / 1000),
				   (long)(c->khz % 1000 / 100), c->sib1 && c->si.band < 64 ? c->si.band : c->band, c->pci,
				   (double)c->signal_db, (double)c->snr_db);
	}
}

static void fill_page(int page, struct stats_display_page *p)
{
	if (page == 0) page_scan(p);
	else page_cells(p);
}

static const struct stats_display_app status_app = {.name = "cell_scan", .pages = 2, .fill = fill_page, .tx = false};

static bool run(char **w, int n)
{
	if (!strcmp(w[0], "scan") && n <= 3) cmd_scan(w, n);
	else if (!strcmp(w[0], "lock") && (n == 2 || n == 3))
		scan_lock(mhz_to_khz(w[1]), n == 3 ? atoi(w[2]) : -1, g_stored ? 3 : CS_SHIFTS_WIDE);
	else if (!strcmp(w[0], "xtal")) cmd_xtal(w, n);
	else if (!strcmp(w[0], "selftest")) {
		scan_status.mode = SCAN_SELFTEST;
		scan_selftest();
		scan_status.mode = SCAN_IDLE;
	}
	else if (!strcmp(w[0], "stats")) stats_display_print(&status_app, sdr_console_printf);
	else if (!strcmp(w[0], "diag") && n == 2) { /* one raster point, every step printed; the crystal is not stored */
		const int32_t k = mhz_to_khz(w[1]), r[1][2] = {{k, k}};
		scan_diag = 1;
		P("diag: ppb %ld\n", (long)esp_sdr_get_freq_corr_ppb());
		g_n = scan_run(r, 1, CS_SHIFTS_WIDE, g_cells, SCAN_CELLS_MAX);
		scan_diag = 0;
		scan_print(g_cells, g_n);
	}
	else if (!strcmp(w[0], "gain") && n == 2) P("gain %s: %d\n", w[1], esp_sdr_rx_set_gain(atoi(w[1])));
	else if (!strcmp(w[0], "ppb") && n == 2) P("ppb %s: %d\n", w[1], esp_sdr_set_freq_corr_ppb(atoi(w[1])));
	else if (!strcmp(w[0], "heap"))
		P("heap int_free=%u int_min=%u stack_unused=%u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
		  (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), (unsigned)uxTaskGetStackHighWaterMark(NULL));
	else return false;
	return true;
}

static int no_sim(const char *hex, size_t len) { (void)hex; (void)len; return -1; }
static bool sim_none(void) { return false; }
static const char *sim_clear(void) { return "no SIM in this firmware"; }

static void scan_task(void *arg)
{
	(void)arg;
	P("cell_scan %s idf %s reset=%d (receive only)\n", build_stamp, IDF_VER, (int)esp_reset_reason());
	int32_t ppb = 0;
	g_stored = board_xtal_load(&ppb) == 0;
	int rc = esp_sdr_set_freq_corr_ppb(ppb);
	if (rc == 0) rc = esp_sdr_init();
	if (rc == 0) rc = esp_sdr_rx_set_lpf(0);
	if (rc == 0) rc = esp_sdr_rx_set_gain(40);
	if (rc == 0) rc = scan_init();
	if (rc != 0) P("cell_scan: start failed (%d)\n", rc);
	else P("cell_scan: ready; crystal %ld ppb (%s). Commands: scan [band | from to], lock <MHz> [PCI], xtal [clear], "
	       "selftest, stats, diag <MHz>\n", (long)ppb, g_stored ? "stored" : "not measured yet");
	static const struct lab_shell shell = {build_stamp, no_sim, sim_none, sim_clear, run};
	lab_shell_run(&shell);
}

void app_main(void)
{
	sdr_os_init();
	esp_log_set_vprintf(sdr_console_vprintf);
	if (xTaskCreatePinnedToCore(scan_task, "scan", 16384, NULL, 5, NULL, SCAN_CORE) != pdPASS)
		P("cell_scan: no memory for the task\n");
	/* The status display, if this build has one (menuconfig "Status display"). */
	const esp_err_t err = stats_display_start(&status_app);
	if (err != ESP_OK && err != ESP_ERR_NOT_SUPPORTED) P("cell_scan: display: %s\n", esp_err_to_name(err));
}
