# SpaceLab Fan Controller

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v6.x-E7352C.svg?logo=espressif&logoColor=white)](https://docs.espressif.com/projects/esp-idf/en/latest/)
[![Target](https://img.shields.io/badge/target-ESP32--S3-000000.svg?logo=espressif&logoColor=white)](https://www.espressif.com/en/products/socs/esp32-s3)
[![LVGL](https://img.shields.io/badge/LVGL-~9.3-2C3E50.svg)](https://lvgl.io/)
[![Language](https://img.shields.io/badge/C%20%2F%20C%2B%2B-00599C.svg?logo=c%2B%2B&logoColor=white)](https://en.cppreference.com/)
[![Board](https://img.shields.io/badge/board-LilyGO%20T--Encoder--Pro-1B998B.svg)](https://github.com/Xinyuan-LilyGO/T-Encoder-Pro)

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

Full pin map and board details: **[docs/hardware.md](docs/hardware.md)**
(source of truth: [`components/board/pin_config.h`](components/board/pin_config.h)).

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
docs/                    detailed documentation (see below)
```

## Documentation

| Doc | Contents |
|---|---|
| **[docs/hardware.md](docs/hardware.md)** | Board specs, full pin map, peripheral status |
| **[docs/display.md](docs/display.md)** | SH8601 AMOLED bring-up, QSPI gotchas, troubleshooting |
| **[docs/control.md](docs/control.md)** | Fan curves, fail-safes, knob, NAS feed, HTTP API |
| **[docs/telemetry.md](docs/telemetry.md)** | USB telemetry line protocol streamed to the HUD |
| **[docs/development.md](docs/development.md)** | Build/flash, project layout, ESP-IDF 6 port notes |

## Status

- ✅ **Display** — SH8601 AMOLED working over QSPI (verified on hardware).
  See [docs/display.md](docs/display.md).
- ✅ **LVGL** — wired to the panel; drives the rack dashboard UI.
- ✅ **TMP117** — rack temperature sensor on the Qwiic I2C bus, shown on the UI.
- ✅ **Fan PWM** — 25 kHz LEDC output to the ARCTIC hub (ganged, GPIO43).
- ✅ **Fan tach** — slot-1 RPM via PCNT (GPIO44), shown on the UI.
- ✅ **Automatic control** — fans follow the max of rack, NAS CPU and NAS NVMe
  curves, with fail-safes. See [docs/control.md](docs/control.md).
- ✅ **Encoder** — 30-minute manual override (5%/detent); push for quiet, push
  again to return to auto.
- 🧪 **Wi-Fi + HTTP API** — `POST /nas` feed from the NAS, `GET /status` and
  `/metrics` (Prometheus). Written, not yet built or flashed.
- ✅ **Telemetry** — temp/RPM/duty streamed to the HUD as framed lines over the
  USB console. See [docs/telemetry.md](docs/telemetry.md).
- ⬜ **Touch, buzzer** — not yet implemented.

## Build & flash

```bash
. $HOME/.espressif/v6.0.1/esp-idf/export.sh   # adjust to your IDF install
idf.py set-target esp32s3                      # first time only
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

Full details, configuration notes, and the ESP-IDF 6 port rationale are in
[docs/development.md](docs/development.md).
