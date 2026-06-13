# SpaceLab Fan Controller

ESP-IDF **v6.x** firmware for a fan controller built on the
[LilyGO T-Encoder-Pro](https://github.com/Xinyuan-LilyGO/T-Encoder-Pro)
(ESP32-S3-R8, 1.2" round AMOLED, rotary encoder).

Scaffolded from the upstream `espidf-v5.4` reference and ported to ESP-IDF 6.

## Hardware

| Peripheral | Detail | GPIO |
|---|---|---|
| MCU | ESP32-S3-R8, 16 MB flash, 8 MB Octal PSRAM | — |
| AMOLED | SH8601, DXQ120MYB2416A, 390×390, QSPI | CS 10, SCLK 12, D0–D3 11/13/7/14, RST 4, EN 3 |
| Touch | CHSC5816 (I2C) | INT 9, RST 8 |
| I2C bus | shared (touch + sensors) | SDA 5, SCL 6 |
| Encoder | quadrature + push | A 1, B 2, KEY 0 |
| Buzzer | — | 17 |

Full pin map: [`components/board/pin_config.h`](components/board/pin_config.h).

## Layout

```
CMakeLists.txt            top-level project
partitions.csv           custom 16MB table (15M factory app)
sdkconfig.defaults       esp32s3 + 16MB flash + Octal PSRAM @80MHz + LVGL
main/
  app_main.cpp           entry point (board bring-up + heartbeat)
  idf_component.yml      managed deps (idf >=6.0, lvgl ~9.3)
components/board/
  pin_config.h           verbatim board pin map
components/display/
  display.c / display.h  SH8601 AMOLED bring-up over QSPI + test pattern
  idf_component.yml      managed dep (espressif/esp_lcd_sh8601 ^2.0.0)
```

## Display

The 1.2" SH8601 AMOLED is driven via Espressif's `esp_lcd_sh8601` managed
component over QSPI (SPI2, 40 MHz, RGB565) — not the 5.4-era LilyGO C++ driver.
`display_init()` powers the panel rail (VCI_EN / GPIO3 high), installs the
panel, turns it on, and sets brightness; `display_draw_test_pattern()` paints
four colour bars as an "is it alive?" check. LVGL is pulled but not yet wired to
the panel (next step).

## Build & flash

```bash
# 1. Export ESP-IDF 6 (adjust the path to your install)
. $HOME/.espressif/v6.0.1/esp-idf/export.sh

# 2. From this directory
idf.py set-target esp32s3      # first time only
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

## Notes on the ESP-IDF 6 port

- The upstream display stack (LilyGO `cpp_bus_driver`, `SensorLib`) was **not**
  vendored — those are 5.4-era C++ submodules that need patching for IDF 6.
  Bring the AMOLED up incrementally (see the TODOs in `app_main.cpp`).
- `CONFIG_SPIRAM_SPEED_80M` requires `CONFIG_IDF_EXPERIMENTAL_FEATURES=y`
  (both set in `sdkconfig.defaults`).
- LVGL 9.3 is pulled as a managed component so the UI layer is ready, but it is
  not yet initialised.
