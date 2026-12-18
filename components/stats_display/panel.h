/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* stats_display's panels: one text row at a time (row 0 the header), one panel per build (menuconfig). */
#ifndef STATS_DISPLAY_PANEL_H_
#define STATS_DISPLAY_PANEL_H_

#include <stdbool.h>

#include "esp_err.h"

/* Bring the panel up, cleared; its text size. */
esp_err_t stats_panel_init(int *cols, int *rows);

/* Draw text (exactly cols characters) on row; header: the highlighted style. Returns when the row is out. */
void stats_panel_row(int row, const char *text, bool header);

#endif /* STATS_DISPLAY_PANEL_H_ */
