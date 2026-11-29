# Development Guide

## Prerequisites

- **ESP-IDF v6.x** (developed against v6.0.1). Install per the
  [Espressif getting-started guide](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/get-started/).
- The board exposes native USB-Serial-JTAG, so it enumerates as `/dev/ttyACM*`
  (Linux) / `/dev/cu.usbmodem*` (macOS) with no extra driver.

## Build & flash

```bash
# Export the toolchain (adjust the path to your install)
. $HOME/.espressif/v6.0.1/esp-idf/export.sh

# From the repo root
idf.py set-target esp32s3        # first time only
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

Wi-Fi credentials and the NAS API token go in the gitignored
`sdkconfig.secrets` (copy `sdkconfig.secrets.example`); see
[control.md](control.md#network-setup). Without it the build runs rack-only.

Host unit tests for the pure-C control logic: `make -C test/host`.

`Ctrl-]` exits the monitor. On first build the component manager downloads the
managed dependencies (LVGL, `esp_lcd_sh8601`) into `managed_components/`.

## Project layout

```
CMakeLists.txt            top-level project
partitions.csv           custom 16 MB table (15 M factory app)
sdkconfig.defaults       esp32s3 + 16 MB flash + Octal PSRAM @80 MHz + LVGL
main/
  app_main.cpp           entry point (board info, display bring-up, heartbeat)
  CMakeLists.txt         REQUIRES board, display, nvs_flash, driver, esp_psram
  idf_component.yml      managed deps: idf >=6.0, lvgl ~9.3
components/
  board/                 header-only board pin map (pin_config.h)
  display/               SH8601 AMOLED bring-up over QSPI  →  docs/display.md
docs/                    this documentation
```

### Adding a component

Each subdirectory under `components/` with a `CMakeLists.txt` is an auto-discovered
component. Declare managed (registry) dependencies in that component's own
`idf_component.yml` and inter-component deps via `REQUIRES` in its `CMakeLists.txt`
(see `components/display/` for a worked example). Add the component to `main`'s
`REQUIRES` to use it from `app_main`.

## Configuration notes (`sdkconfig.defaults`)

`sdkconfig.defaults` is applied to a fresh build; edit live config with
`idf.py menuconfig`. Notable settings and *why* they're there:

| Setting | Reason |
|---|---|
| `CONFIG_IDF_TARGET="esp32s3"` | The SoC |
| `CONFIG_ESPTOOLPY_FLASHSIZE_16MB`, QIO @ 80 MHz | 16 MB flash |
| `CONFIG_PARTITION_TABLE_CUSTOM` → `partitions.csv` | 15 M factory app |
| `CONFIG_SPIRAM` + `_MODE_OCT` + `_SPEED_80M` | 8 MB Octal PSRAM @ 80 MHz |
| `CONFIG_IDF_EXPERIMENTAL_FEATURES` | **required** for 80 MHz PSRAM |
| `CONFIG_LV_*` | LVGL build options (driver pulled, UI not yet wired) |

## ESP-IDF 6 port notes

This project was scaffolded from the LilyGO T-Encoder-Pro reference, which targets
ESP-IDF **5.4**. Deviations made for the 6.x port:

- The upstream display stack (LilyGO `cpp_bus_driver`, `SensorLib`) is **not**
  vendored — they are 5.4-era C++ submodules that would need patching for IDF 6.
  The display is reimplemented on the Espressif `esp_lcd_sh8601` managed component
  instead (see [display.md](display.md)).
- Peripherals are brought up incrementally with native IDF 6 driver APIs rather
  than ported wholesale.

## Git hygiene

`build/`, `managed_components/`, `sdkconfig`, and `dependencies.lock` are
git-ignored (see `.gitignore`). Managed dependencies are re-fetched from the
versions pinned in each `idf_component.yml` on a clean build.

## Troubleshooting

- **Display black / misbehaving** → [display.md → Troubleshooting](display.md#troubleshooting-checklist).
- **Won't boot / enters download mode** → the encoder button is on GPIO0 (boot
  strap); make sure it isn't held at reset. See [hardware.md](hardware.md).
- **PSRAM fails to init** → confirm `CONFIG_IDF_EXPERIMENTAL_FEATURES=y` (needed
  for the 80 MHz Octal mode).
