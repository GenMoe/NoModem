/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* stats_display: the board's status as pages of text, on a small display (menuconfig "Status display") and on the
 * console (stats_display_print). Pages: the app's own first, then RADIO (the esp_sdr counters) and SYSTEM
 * (uptime, reset, memory, versions). Every page has a header line: its title on the left, the uptime on the right. */
#ifndef STATS_DISPLAY_H_
#define STATS_DISPLAY_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The widest panel's text (T-Display-S3, 320 x 170): narrower panels show the left part, shorter ones the top. */
#define STATS_DISPLAY_COLS  26
#define STATS_DISPLAY_LINES 9	/* below the header */

struct stats_display_page {
	char title[STATS_DISPLAY_COLS + 1];
	char line[STATS_DISPLAY_LINES][STATS_DISPLAY_COLS + 1];
};

struct stats_display_app {
	const char *name;	/* the firmware's name (SYSTEM page) */
	int pages;		/* the app's own pages, shown first */
	/* Fill page (0 to pages - 1), given zeroed. Runs on the display task (core 0) about once a second, or on the
	 * console's task: read the app's state, never wait for the radio. */
	void (*fill)(int page, struct stats_display_page *out);
	bool tx;		/* this firmware may transmit (the RADIO page shows TX counters, else "receive only") */
};

/* Start the display task (core 0, low priority). ESP_ERR_NOT_SUPPORTED when built without a display
 * (CONFIG_STATS_DISPLAY off; stats_display_print still works), ESP_ERR_INVALID_STATE when already started,
 * ESP_ERR_NO_MEM, or the panel's error. app must stay valid. */
esp_err_t stats_display_start(const struct stats_display_app *app);

/* Every page as text through print (a console's `stats` command). */
void stats_display_print(const struct stats_display_app *app, int (*print)(const char *fmt, ...));

/* printf into out->line[line] (cut to the width). */
void stats_display_line(struct stats_display_page *out, int line, const char *fmt, ...)
	__attribute__((format(printf, 3, 4)));

/* A downlink frequency's band ("B1"; the common one where bands overlap), "" if none in the radio's range. */
const char *stats_display_band(uint32_t mhz);

/* "12:34:56", or "3d 04:05:06" from a day on, into s (12 bytes or more). */
void stats_display_duration(char *s, size_t size, int64_t seconds);

/* A bar of width cells, filled to value of full (the font's block character). s holds width + 1. */
void stats_display_bar(char *s, int width, float value, float full);

#ifdef __cplusplus
}
#endif

#endif /* STATS_DISPLAY_H_ */
