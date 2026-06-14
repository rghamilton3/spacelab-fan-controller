# Hardware Reference

Target board: **LilyGO T-Encoder-Pro**
([upstream repo](https://github.com/Xinyuan-LilyGO/T-Encoder-Pro), `espidf-v5.4`
branch). This firmware is an ESP-IDF 6 port; see [development.md](development.md)
for the port notes.

## MCU / memory

| Item | Value |
|---|---|
| SoC | ESP32-S3-R8 (Xtensa LX7, dual core, rev 2 observed) |
| Flash | 16 MB, QIO @ 80 MHz |
| PSRAM | 8 MB, Octal SPI @ 80 MHz |
| USB | native USB-Serial-JTAG (shows up as `/dev/ttyACM*`) |

> 80 MHz Octal PSRAM requires `CONFIG_IDF_EXPERIMENTAL_FEATURES=y` — already set
> in `sdkconfig.defaults`.

## Pin map

The authoritative source is [`components/board/pin_config.h`](../components/board/pin_config.h),
copied verbatim from the LilyGO reference. Reproduced here for reference:

### Display — SH8601 AMOLED (panel DXQ120MYB2416A, 390×390, QSPI)

| Signal | GPIO | Macro |
|---|---|---|
| CS | 10 | `SCREEN_CS` |
| SCLK | 12 | `SCREEN_SCLK` |
| DATA0 | 11 | `SCREEN_SDIO0` |
| DATA1 | 13 | `SCREEN_SDIO1` |
| DATA2 | 7 | `SCREEN_SDIO2` |
| DATA3 | 14 | `SCREEN_SDIO3` |
| RST | 4 | `SCREEN_RST` |
| VCI_EN (power) | 3 | `SCREEN_EN` |

> **GPIO3 is an ESP32-S3 strapping pin** (JTAG source select). It works fine as a
> plain output for VCI_EN, but avoid repurposing it. It must be driven **high** to
> power the panel — see [display.md](display.md).

### Touch — CHSC5816 (I2C)

| Signal | GPIO | Macro |
|---|---|---|
| INT | 9 | `TOUCH_INT` |
| RST | 8 | `TOUCH_RST` |

Shares the I2C bus below.

### I2C buses

The on-board touch controller and the external sensors run on **separate** I2C
buses:

| Bus | Signal | GPIO | Macro |
|---|---|---|---|
| Touch (CHSC5816) | SDA | 5 | `IIC_SDA` |
| Touch (CHSC5816) | SCL | 6 | `IIC_SCL` |
| Sensors (Qwiic) | SDA | 16 | `SENSOR_IIC_SDA` |
| Sensors (Qwiic) | SCL | 15 | `SENSOR_IIC_SCL` |

The sensor bus is brought up by the `i2c_bus` component (port 0, internal
pull-ups). A SparkFun Qwiic **TMP117** rack-temperature sensor sits on it at
address `0x48` (driver: `tmp117` component), feeding the rack temperature UI.
The sensor pins are local wiring, not part of the LilyGO reference.

### Rotary encoder (quadrature + push)

| Signal | GPIO | Macro |
|---|---|---|
| A | 1 | `KNOB_DATA_A` |
| B | 2 | `KNOB_DATA_B` |
| KEY (push) | 0 | `KNOB_KEY` |

> `KNOB_KEY` is on **GPIO0**, the boot strapping pin. Holding the encoder button
> at reset puts the chip into download mode — expected, but worth knowing when
> debugging "won't boot" reports.

### Buzzer

| Signal | GPIO | Macro |
|---|---|---|
| Buzzer | 17 | `BUZZER_DATA` |

## Peripheral status in this firmware

| Peripheral | Status |
|---|---|
| AMOLED display | ✅ working — [display.md](display.md) |
| PSRAM / flash | ✅ configured in `sdkconfig.defaults` |
| I2C bus | ✅ working — `i2c_bus` component (port 0, GPIO5/6) |
| TMP117 temp sensor | ✅ working — `tmp117` component, drives the rack temp UI |
| Rotary encoder | ⬜ not yet implemented |
| Touch (CHSC5816) | ⬜ not yet implemented |
| Buzzer | ⬜ not yet implemented |
| Fan PWM output | ⬜ not yet implemented (application target) |
