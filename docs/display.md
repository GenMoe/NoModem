# Status display

A small screen on the board shows what the firmware does, without a PC: uptime, the band and frequency, the cells
found or the link, the radio's counters and memory. The same pages print on the console with `stats`, on any
board.

<p align="center"><img src="img/status-display.jpg" alt="The status display on a LilyGO T-Display-S3: the SCAN, CELLS, RADIO and SYSTEM pages" width="700"><br>
<sub>On a LilyGO T-Display-S3: SCAN, CELLS, RADIO and SYSTEM (the right-hand button turns the page).</sub></p>

## Displays

| Display | What | Text |
|---|---|---|
| **LilyGO T-Display-S3** | the board's own 1.9" ST7789 screen, nothing to wire | 26 x 10 |
| **SSD1306 OLED** on I2C | 0.96" 128x64 or 0.91" 128x32, four wires: 3.3 V, GND, SDA, SCL | 21 x 8 (or 4) |

The T-Display-S3 is an ESP32-S3 with 16 MB flash and 8 MB PSRAM, so it runs every firmware here. For an
OLED, any pins work (menuconfig, below); the defaults are SDA 8 and SCL 9, free on a DevKitC-1.

## Build

In `apps/cell_scan` (or `apps/lte_sockets`), name the display, in a build folder of its own:

```sh
export NOMODEM_DISPLAY=tdisplay_s3          # or ssd1306
idf.py -B build-display -D SDKCONFIG=build-display/sdkconfig build flash
```

`NOMODEM_DISPLAY` adds `components/stats_display/sdkconfig.<name>` to the settings of a **new** sdkconfig (a new
build folder, as above). To change one later, or the pins: `idf.py menuconfig` → "Component config" →
"Status display". Without a display (the default), no display code is linked and nothing changes for the radio.

## Pages

The T-Display-S3's right-hand button (GPIO 14) turns the page; without a button the pages turn every 5 s. Every
page has a header: the title on the left, the uptime on the right.

| Page | Shows |
|---|---|
| SCAN (`cell_scan`) | idle, scanning (point, band, progress, cells so far) or `lock` (PCI, signal, SNR, offset); crystal |
| CELLS (`cell_scan`) | the cells found: MHz, band, PCI, signal, SNR |
| LINK (`lte_sockets`) | signing in, up or down; the cell, address, DNS, link age; sign-ins; packets and drops; why the last one ended |
| RADIO (all) | the LO and its band, crystal; captures and MS/s; transmitted frames, late frames, sessions (or "receive only"); retunes |
| SYSTEM (all) | uptime, reset reason, free and lowest RAM, chip, firmware and IDF versions |

```
lte> stats
== RADIO             00:03:04
   LO   2170 MHz B1
   xtal +0 ppb
   RX   0.0/s 0.00 MS/s
        3612 cap 0 err
        59.2 Ms, gain fix 301
   TX   none: receive only
   tune 603, 0.0/s
```

The RADIO counters come from `esp_sdr_stats_get()` (`components/esp_sdr`), counted after each capture or frame
returns, never in its timed part. Rates are since the previous redraw (or the previous `stats`).

## Cost

The display task runs on core 0 at the lowest priority, about once a second, and redraws only the lines that
changed; the radio keeps core 1. It takes about 12 KB of internal RAM (task, a 3.4 KB DMA piece, the driver). On
the T-Display-S3 a `scan 1` took the same time with and without it (182 s), with 0 capture errors in 3612.
