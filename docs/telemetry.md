# Telemetry — USB link to the HUD

The fan controller streams its live rack readings to the [SpaceLab
HUD](https://github.com/) (a Raspberry Pi running `spacelab-hud`) so the rack
temperature, fan RPM, and fan duty can be shown alongside the rest of the
homelab metrics. This document is the wire-protocol spec; the controller is the
sender, the HUD is the receiver.

## Why it rides the console link

The T-Encoder-Pro has a single USB-C port, and on the ESP32-S3 the native-USB
pins (GPIO19/20) are shared between USB-Serial-JTAG and USB-OTG — you get one or
the other, not both. That one port is already the console used for logging and
flashing, and it is the only USB path to the Pi. So rather than stand up a
separate CDC interface, telemetry is emitted as distinct framed lines on the
**same** console stream, and the host filters them out from the log output.

At one line per second carrying three small numbers, the bandwidth cost is
negligible and the log stream stays perfectly readable in `idf.py monitor`.

## Line format

One line per sample, terminated by `\n`:

```
SLT1 {"seq":12,"up_s":13.480,"temp_c":23.44,"temp_ok":true,"rpm":1180,"rpm_ok":true,"duty":50,"quiet":false}*A3
```

| Part | Meaning |
|---|---|
| `SLT1 ` | Literal prefix (protocol **S**pace**L**ab **T**elemetry, version **1**), including the trailing space. |
| `{...}` | Compact JSON object — no spaces, never contains `*`. |
| `*A3` | `*` followed by two uppercase hex digits: a **CRC-8** (poly `0x07`, init `0x00`) over the JSON body only — not the prefix, not the checksum itself. |

### JSON fields

| Field | Type | Meaning |
|---|---|---|
| `seq` | int | Monotonic line counter since boot (wraps at 2³²). Detects dropped lines. |
| `up_s` | float | Controller uptime in seconds (ms resolution). |
| `temp_c` | float | Rack temperature in °C (TMP117). |
| `temp_ok` | bool | `false` if the last sensor read failed — treat `temp_c` as stale. |
| `rpm` | int | Fan-hub slot-1 RPM (median-filtered). |
| `rpm_ok` | bool | `false` if no trustworthy RPM reading yet. |
| `duty` | int | Commanded fan duty, 0–100 %. |
| `quiet` | bool | `true` while the quiet override (button, 0 %) is active. |
| `mode` | string | `auto`, `manual` or `quiet` (see [control.md](control.md)). |
| `src` | string | Input that set the auto target: `rack`, `nas_cpu`, `nas_nvme`, `failsafe`. |
| `target` | int | Automatic-mode target duty, 0–100 %. |
| `override_s` | int | Seconds left on a manual/quiet override; 0 in auto. |
| `nas_ok` | bool | `true` if a fresh (≤ 30 s) NAS sample is in use. |
| `nas_cpu_c` | float | Last NAS CPU package temperature, °C. |
| `nas_nvme_c` | float | Last hottest NAS NVMe composite, °C. |
| `nas_age_s` | float | Seconds since the last NAS sample; `-1` if none since boot. |

Fields are **additive** — a receiver should ignore unknown keys. A breaking
change bumps the tag (`SLT2`).

## Receiving (host side)

Read the port line-by-line (e.g. `/dev/ttyACM0`; it is USB CDC/JTAG so the baud
rate is nominal — `115200` is fine). For each line:

1. Keep only lines starting with `SLT1 `; everything else is log output.
2. Split off the trailing `*XX`, recompute CRC-8 over the JSON body, and drop the
   line if it mismatches — a log message from another task can occasionally
   interleave between USB buffer flushes and corrupt a line.
3. Parse the JSON and use the `*_ok` flags to decide whether each value is live.

CRC-8 reference (matches the firmware in
[`components/telemetry/telemetry.c`](../components/telemetry/telemetry.c)):

```python
def crc8(body: bytes) -> int:
    crc = 0
    for byte in body:
        crc ^= byte
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc
```

## Firmware side

`components/telemetry/` owns this. The sampling tasks in
[`main/app_main.cpp`](../main/app_main.cpp) push each new reading via
`telemetry_set_temp/rpm/duty()`, and a dedicated telemetry task snapshots all
three under a spinlock and emits one consistent, CRC-tagged line every
`kTelemetryPeriodMs` (1 s). The emit is a single `printf` so the line is as close
to atomic as the console allows; the host's CRC check covers the rest.
