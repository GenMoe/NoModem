/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* An SSD1306 OLED on I2C (0.96" 128 x 64 or 0.91" 128 x 32): 21 characters of the 5x7 font per line, one line per
 * 8-pixel page (8 or 4 lines). A line is 128 bytes, sent as it is drawn: no frame buffer. */
#include "sdkconfig.h"

#if CONFIG_STATS_DISPLAY_SSD1306

#include "driver/i2c_master.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_ssd1306.h"

#include "font5x7.h"
#include "panel.h"

#define WIDTH  128
#define HEIGHT (CONFIG_STATS_DISPLAY_HEIGHT >= 64 ? 64 : 32)
#define COLS   (WIDTH / 6) /* 21 */

static esp_lcd_panel_handle_t panel;
static uint8_t line[WIDTH];

esp_err_t stats_panel_init(int *cols, int *rows)
{
	i2c_master_bus_handle_t bus;
	const i2c_master_bus_config_t bus_cfg = {
		.i2c_port = -1,
		.sda_io_num = CONFIG_STATS_DISPLAY_I2C_SDA,
		.scl_io_num = CONFIG_STATS_DISPLAY_I2C_SCL,
		.clk_source = I2C_CLK_SRC_DEFAULT,
		.glitch_ignore_cnt = 7,
		.flags.enable_internal_pullup = true,
	};
	esp_err_t err = i2c_new_master_bus(&bus_cfg, &bus);
	if (err != ESP_OK) return err;

	esp_lcd_panel_io_handle_t io;
	const esp_lcd_panel_io_i2c_config_t io_cfg = {
		.dev_addr = CONFIG_STATS_DISPLAY_I2C_ADDR,
		.scl_speed_hz = 400 * 1000,
		.control_phase_bytes = 1,
		.dc_bit_offset = 6,
		.lcd_cmd_bits = 8,
		.lcd_param_bits = 8,
		.transaction_timeout_ms = 100,
	};
	err = esp_lcd_new_panel_io_i2c(bus, &io_cfg, &io);
	if (err != ESP_OK) return err;

	esp_lcd_panel_ssd1306_config_t ssd = {.height = HEIGHT};
	const esp_lcd_panel_dev_config_t dev = {
		.bits_per_pixel = 1,
		.reset_gpio_num = CONFIG_STATS_DISPLAY_RESET_GPIO,
		.vendor_config = &ssd,
	};
	err = esp_lcd_new_panel_ssd1306(io, &dev, &panel);
	if (err != ESP_OK) return err;
	esp_lcd_panel_reset(panel);
	err = esp_lcd_panel_init(panel); /* the first transfer: fails here when nothing answers at the address */
	if (err != ESP_OK) return err;
#if CONFIG_STATS_DISPLAY_ROTATE
	esp_lcd_panel_mirror(panel, true, true);
#endif
	for (int i = 0; i < WIDTH; i++) line[i] = 0;
	for (int y = 0; y < HEIGHT; y += 8) esp_lcd_panel_draw_bitmap(panel, 0, y, WIDTH, y + 8, line);
	esp_lcd_panel_disp_on_off(panel, true);
	*cols = COLS;
	*rows = HEIGHT / 8;
	return ESP_OK;
}

void stats_panel_row(int row, const char *text, bool header)
{
	const uint8_t invert = header ? 0xff : 0x00;
	int x = 0;
	for (int c = 0; c < COLS; c++) {
		unsigned ch = (unsigned char)text[c];
		if (ch < FONT5X7_FIRST || ch > FONT5X7_LAST) ch = '?';
		for (int i = 0; i < 5; i++) line[x++] = font5x7[ch - FONT5X7_FIRST][i] ^ invert;
		line[x++] = invert;
	}
	while (x < WIDTH) line[x++] = invert;
	esp_lcd_panel_draw_bitmap(panel, 0, row * 8, WIDTH, row * 8 + 8, line);
}

#endif
