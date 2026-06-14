#pragma once

/*
 * LilyGO T-Encoder-Pro (ESP32-S3-R8) board pin map.
 *
 * Ported verbatim from the LilyGO T-Encoder-Pro reference (espidf-v5.4 branch),
 * components/private_library/pin_config.h. These are the physical GPIO
 * assignments for the on-board peripherals — do not change them unless your
 * hardware differs.
 */

/* ---------------- Buzzer ---------------- */
#define BUZZER_DATA     17

/* ---------------- I2C bus — on-board touch (CHSC5816) ---------------- */
#define IIC_SDA         5
#define IIC_SCL         6

/* ---------------- I2C bus — external Qwiic sensors (TMP117, ...) ----------------
 * Local wiring, NOT from the LilyGO reference: the Qwiic sensor chain is run on
 * its own pins rather than sharing the on-board touch bus above.
 */
#define SENSOR_IIC_SDA  16
#define SENSOR_IIC_SCL  15

/* ---------------- Capacitive touch (CHSC5816, on the I2C bus) ---------------- */
#define TOUCH_INT       9
#define TOUCH_RST       8

/* ---------------- AMOLED display (SH8601, QSPI) ----------------
 * Panel: DXQ120MYB2416A, 1.2" round, 390 x 390.
 */
#define SCREEN_WIDTH    390
#define SCREEN_HEIGHT   390

#define SCREEN_SDIO0    11
#define SCREEN_SDIO1    13
#define SCREEN_SDIO2    7
#define SCREEN_SDIO3    14
#define SCREEN_SCLK     12
#define SCREEN_CS       10
#define SCREEN_RST      4
#define SCREEN_EN       3

/* ---------------- Rotary encoder + push ---------------- */
#define KNOB_DATA_A     1
#define KNOB_DATA_B     2
#define KNOB_KEY        0

/* ---------------- Fan hub (ARCTIC 10-fold PWM distributor) ----------------
 * Local wiring, NOT from the LilyGO reference. GPIO43/44 are the ESP32-S3 UART0
 * TX/RX pins, free to repurpose because the console runs over native USB.
 *
 * TACH is the hub's RPM sense line (open-collector, ~2 pulses/rev). It needs a
 * pull-up to 3.3 V (never 12 V), and the ESP32 ground MUST be common with the
 * hub's SATA/PSU ground. The hub reports only fan slot 1's RPM.
 */
#define FAN_TACH        44      // U0RXD — fan hub TACH (RPM sense) input
#define FAN_PWM         43      // U0TXD — fan hub PWM control output (not yet wired)
