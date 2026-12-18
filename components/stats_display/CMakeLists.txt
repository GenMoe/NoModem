# stats_display: the board's status as pages, on a small display (menuconfig "Status display") and the console.
# Every file builds in every app; without CONFIG_STATS_DISPLAY only the text pages are linked.
idf_component_register(SRCS "stats_display.c" "panel_tdisplay_s3.c" "panel_ssd1306.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_sdr esp_common
                       PRIV_REQUIRES esp_app_format esp_driver_gpio esp_driver_i2c esp_lcd esp_system esp_timer
                                     freertos heap)
