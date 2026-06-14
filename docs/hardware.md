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

The encoder drives fan speed, read by the `encoder` component using the **PCNT**
peripheral in two-channel quadrature mode (4 counts/detent, 4× decode) on a
separate PCNT unit from the tach. Each detent changes the commanded duty by 5%;
pressing the knob toggles "quiet" (drop to 0%, press again to restore the prior
speed), and turning the knob cancels quiet. The latest speed is saved to NVS
(namespace `fan`, key `duty`) a few seconds after the knob falls idle, so the
rack returns to the same speed after a power cycle. See `app_main.cpp`
`encoder_task` for the control loop. Phases A/B and the switch all use internal
pull-ups (the encoder's contacts are otherwise open); swap A/B to flip direction.

### Buzzer

| Signal | GPIO | Macro |
|---|---|---|
| Buzzer | 17 | `BUZZER_DATA` |

### Fan hub (ARCTIC 10-fold PWM distributor, SATA-powered)

Local wiring, not from the LilyGO reference. GPIO43/44 are the ESP32-S3 UART0
TX/RX pins, free to repurpose because the console runs over native USB.

| Signal | GPIO | Macro | Direction |
|---|---|---|---|
| TACH (RPM sense) | 44 | `FAN_TACH` | input (PCNT) |
| PWM (speed control) | 43 | `FAN_PWM` | output (LEDC, 25 kHz) |

The hub's motherboard plug has only **PWM (pin 4)** and **TACH (pin 3)**
populated; +12 V and GND come from the SATA lead. It forwards **only fan slot 1's
RPM** to the host, so one tach channel covers the whole hub.

> **Wiring rules — read before connecting:**
> - **Common ground is mandatory.** The 2-pin motherboard plug carries no ground,
>   so tie an ESP32 **GND** to the hub's **SATA/PSU ground** or the
>   open-collector tach has no return path.
> - **Pull TACH up to 3.3 V only — never 12 V.** The `fan_tach` driver enables the
>   internal pull-up; for long rack runs add an external 10 kΩ to 3.3 V instead.
> - Leave the hub's 12 V pin disconnected from the ESP32.

RPM is read by the `fan_tach` component using the **PCNT** peripheral: it counts
tach rising edges (2 pulses/rev) and divides by elapsed time. See `app_main.cpp`
`tach_task` for the sampling loop.

Speed is set by the `fan_pwm` component using the **LEDC** peripheral: one 25 kHz
channel on GPIO43 drives the hub's PWM input. All fans share this single duty
cycle — the hub has no per-port control, so they move together (ganged). Current
fleet: 4× NF-A4x20 PWM (max 5000 RPM) + 2× NF-S12A PWM (max 1200 RPM), ~5 W total
— far under the SATA/hub budget.

> **3.3 V PWM gives a compressed range.** Noctua fans want a 5 V PWM signal;
> driven at 3.3 V (ESP32 direct, through the passive hub) they only partially obey.
> A boot-time duty sweep measured the slot-1 NF-A4x20 spanning just **~2760 RPM at
> 0% duty → ~4740 RPM at 100%** — monotonic and repeatable, but it never stops at
> 0% and never reaches the full 5000. Accepted as-is: fans always spinning is fine
> for a rack, and the band is usable for proportional control. A **5 V level
> shifter (e.g. 74AHCT125)** would restore full range + clean 0%-off if deeper
> turndown is ever needed. Do **not** use open-drain to a 5 V pull-up — ESP32-S3
> GPIOs are not 5 V tolerant.

## Peripheral status in this firmware

| Peripheral | Status |
|---|---|
| AMOLED display | ✅ working — [display.md](display.md) |
| PSRAM / flash | ✅ configured in `sdkconfig.defaults` |
| I2C bus | ✅ working — `i2c_bus` component (port 0, GPIO5/6) |
| TMP117 temp sensor | ✅ working — `tmp117` component, drives the rack temp UI |
| Rotary encoder | ✅ working — `encoder` component (PCNT quadrature, GPIO1/2 + push GPIO0), drives fan duty |
| Touch (CHSC5816) | ⬜ not yet implemented |
| Buzzer | ⬜ not yet implemented |
| Fan tach (RPM) | ✅ working — `fan_tach` component (PCNT, GPIO44) |
| Fan PWM output | ✅ working — `fan_pwm` component (LEDC, GPIO43, 25 kHz, ganged) |
