/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* LilyGO T-Display-S3: the built-in 1.9" ST7789 (170 x 320, IPS) on the S3's 8-bit parallel LCD bus, shown
 * landscape (320 x 170): 26 x 10 characters of the 5x7 font, doubled (12 x 16 each). A row goes out in three
 * small DMA pieces (3.4 KB of internal RAM), so no frame buffer is kept. */
#include "sdkconfig.h"

#if CONFIG_STATS_DISPLAY_TDISPLAY_S3

#include <string.h>

#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_i80.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "font5x7.h"
#include "panel.h"

/* The board's wiring (LilyGO's pin_config.h). */
#define PIN_POWER 15 /* the LCD's supply on battery */
#define PIN_BL	  38
#define PIN_RD	  9
#define PIN_WR	  8
#define PIN_DC	  7
#define PIN_CS	  6
#define PIN_RST	  5
static const int pin_data[8] = {39, 40, 41, 42, 45, 46, 47, 48};

#define WIDTH	320
#define HEIGHT	170
#define GAP	35 /* the 170 visible lines sit 35 into the controller's 240 */
#define SCALE	2
#define CELL_W	(6 * SCALE)
#define CELL_H	(8 * SCALE)
#define COLS	(WIDTH / CELL_W)  /* 26 */
#define ROWS	(HEIGHT / CELL_H) /* 10 */
#define X0	((WIDTH - COLS * CELL_W) / 2)
#define Y0	((HEIGHT - ROWS * CELL_H) / 2)
#define PIECE	9 /* characters per DMA piece */
#define PIECE_W (PIECE * CELL_W)

/* RGB565, sent high byte first: stored byte-swapped. */
#define RGB(r, g, b) ((uint16_t)((((r) & 0xf8) << 8 | ((g) & 0xfc) << 3 | (b) >> 3) >> 8 | \
				 (((r) & 0xf8) << 8 | ((g) & 0xfc) << 3 | (b) >> 3) << 8))
static const uint16_t ink = RGB(230, 230, 230), paper = RGB(0, 0, 0);
static const uint16_t head_ink = RGB(0, 0, 0), head_paper = RGB(255, 176, 0);

static esp_lcd_panel_handle_t panel;
static SemaphoreHandle_t done;
static uint16_t *buf; /* one piece: PIECE_W x CELL_H */

static bool on_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *e, void *ctx)
{
	(void)io;
	(void)e;
	BaseType_t woken = pdFALSE;
	xSemaphoreGiveFromISR((SemaphoreHandle_t)ctx, &woken);
	return woken == pdTRUE;
}

/* Send buf as the w x h block at (x, y) and wait until the DMA is done with it. */
static void blit(int x, int y, int w, int h)
{
	if (esp_lcd_panel_draw_bitmap(panel, x, y, x + w, y + h, buf) == ESP_OK)
		xSemaphoreTake(done, pdMS_TO_TICKS(100));
}

static void fill(uint16_t c, int n)
{
	for (int i = 0; i < n; i++) buf[i] = c;
}

static void out_pin(int pin, int level)
{
	gpio_config_t io = {.pin_bit_mask = 1ULL << pin, .mode = GPIO_MODE_OUTPUT};
	gpio_config(&io);
	gpio_set_level(pin, level);
}

esp_err_t stats_panel_init(int *cols, int *rows)
{
	out_pin(PIN_POWER, 1);
	out_pin(PIN_RD, 1);
	out_pin(PIN_BL, 0);
	done = xSemaphoreCreateBinary();
	buf = heap_caps_malloc(PIECE_W * CELL_H * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
	if (!done || !buf) return ESP_ERR_NO_MEM;

	esp_lcd_i80_bus_handle_t bus;
	esp_lcd_i80_bus_config_t bus_cfg = {
		.dc_gpio_num = PIN_DC,
		.wr_gpio_num = PIN_WR,
		.clk_src = LCD_CLK_SRC_DEFAULT,
		.bus_width = 8,
		.max_transfer_bytes = PIECE_W * CELL_H * sizeof(uint16_t),
		.dma_burst_size = 64,
	};
	for (int i = 0; i < 8; i++) bus_cfg.data_gpio_nums[i] = pin_data[i];
	esp_err_t err = esp_lcd_new_i80_bus(&bus_cfg, &bus);
	if (err != ESP_OK) return err;

	esp_lcd_panel_io_handle_t io;
	const esp_lcd_panel_io_i80_config_t io_cfg = {
		.cs_gpio_num = PIN_CS,
		.pclk_hz = 10 * 1000 * 1000,
		.trans_queue_depth = 4,
		.on_color_trans_done = on_done,
		.user_ctx = done,
		.lcd_cmd_bits = 8,
		.lcd_param_bits = 8,
		.dc_levels = {.dc_data_level = 1},
	};
	err = esp_lcd_new_panel_io_i80(bus, &io_cfg, &io);
	if (err != ESP_OK) return err;

	const esp_lcd_panel_dev_config_t dev = {
		.reset_gpio_num = PIN_RST,
		.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
		.bits_per_pixel = 16,
	};
	err = esp_lcd_new_panel_st7789(io, &dev, &panel);
	if (err != ESP_OK) return err;
	esp_lcd_panel_reset(panel);
	esp_lcd_panel_init(panel);
	esp_lcd_panel_invert_color(panel, true);
	esp_lcd_panel_swap_xy(panel, true);
#if CONFIG_STATS_DISPLAY_ROTATE
	esp_lcd_panel_mirror(panel, true, false);
#else
	esp_lcd_panel_mirror(panel, false, true);
#endif
	esp_lcd_panel_set_gap(panel, 0, GAP);

	/* Clear, then light it. */
	fill(paper, PIECE_W * CELL_H);
	for (int y = 0; y < HEIGHT; y += CELL_H)
		for (int x = 0; x < WIDTH; x += PIECE_W) {
			const int w = WIDTH - x < PIECE_W ? WIDTH - x : PIECE_W;
			const int h = HEIGHT - y < CELL_H ? HEIGHT - y : CELL_H;
			blit(x, y, w, h);
		}
	esp_lcd_panel_disp_on_off(panel, true);
	gpio_set_level(PIN_BL, 1);
	*cols = COLS;
	*rows = ROWS;
	return ESP_OK;
}

void stats_panel_row(int row, const char *text, bool header)
{
	const uint16_t fg = header ? head_ink : ink, bg = header ? head_paper : paper;
	for (int c0 = 0; c0 < COLS; c0 += PIECE) {
		const int n = COLS - c0 < PIECE ? COLS - c0 : PIECE, w = n * CELL_W;
		for (int c = 0; c < n; c++) {
			unsigned ch = (unsigned char)text[c0 + c];
			if (ch < FONT5X7_FIRST || ch > FONT5X7_LAST) ch = '?';
			const uint8_t *g = font5x7[ch - FONT5X7_FIRST];
			for (int y = 0; y < CELL_H; y++)
				for (int x = 0; x < CELL_W; x++) {
					const int gx = x / SCALE, gy = y / SCALE;
					const bool on = gx < 5 && gy < 7 && (g[gx] >> gy & 1);
					buf[y * w + c * CELL_W + x] = on ? fg : bg;
				}
		}
		blit(X0 + c0 * CELL_W, Y0 + row * CELL_H, w, CELL_H);
	}
}

#endif
