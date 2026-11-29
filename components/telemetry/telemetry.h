#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Streams rack telemetry to a host (the SpaceLab HUD on the Pi) over the same
// native-USB console used for logs and flashing. There is only one USB-C port on
// the T-Encoder-Pro and GPIO19/20 are shared between USB-Serial-JTAG and
// USB-OTG, so a dedicated CDC port is not an option — instead each reading is
// emitted as a single framed line that the host filters out of the log stream:
//
//   SLT1 {"seq":12,"up_s":13.480,"temp_c":23.44,"temp_ok":true,"rpm":1180,"rpm_ok":true,"duty":50,"quiet":false,...}*A3
//
// (Full field list in docs/telemetry.md.)
//
// Framing rules (so the host can reject lines mangled by interleaved log output):
//   - Lines begin with the literal prefix "SLT1 " (protocol version 1).
//   - The body is a compact JSON object with no spaces or '*'.
//   - "*" then two uppercase hex digits is a CRC-8 (poly 0x07, init 0x00) over
//     the JSON body only — not the prefix, not the checksum.
// A reader splits on the final '*', validates the CRC, then parses the JSON.
//
// The protocol is one-way (controller -> HUD) but extensible: new JSON fields
// are additive, and the "SLT1" tag can bump to "SLT2" for a breaking change.

#define TELEMETRY_PREFIX        "SLT1 "
#define TELEMETRY_PERIOD_MS_DEFAULT 1000

// Starts the telemetry task, which emits one framed line every `period_ms`
// (pass 0 for TELEMETRY_PERIOD_MS_DEFAULT). Readings are seeded as invalid until
// the corresponding telemetry_set_*() is called, so it is safe to start this
// before — or without — the sensor tasks. Idempotent: a second call is a no-op.
esp_err_t telemetry_init(uint32_t period_ms);

// Thread-safe latest-value setters, called from the sampling tasks. Each just
// stamps the most recent reading; the telemetry task snapshots and emits them on
// its own cadence. `ok`/`valid` false means "no trustworthy reading" and is
// reported as such (e.g. a failed sensor read) rather than emitting a stale one.
void telemetry_set_temp(float celsius, bool ok);
void telemetry_set_rpm(float rpm, bool ok);
void telemetry_set_duty(float duty_pct, bool quiet);

// Control-loop state: "auto", "manual" or "quiet"; the input that set the auto
// target (fan_src_name()); the auto target itself; and seconds left on a manual
// override (0 in auto).
void telemetry_set_control(const char *mode, const char *src, float target_pct,
                           uint32_t override_left_s);

// NAS temperatures as last pushed (see components/net_api). `ok` false = no
// fresh sample; `age_s` < 0 = never received since boot.
void telemetry_set_nas(bool ok, float cpu_c, float nvme_c, float age_s);

// A consistent copy of every channel, for the HTTP /status and /metrics views.
typedef struct {
    uint32_t seq;
    double   up_s;
    float    temp_c;
    bool     temp_ok;
    float    rpm;
    bool     rpm_ok;
    float    duty;
    bool     quiet;
    char     mode[8];
    char     src[12];
    float    target;
    uint32_t override_left_s;
    bool     nas_ok;
    float    nas_cpu_c;
    float    nas_nvme_c;
    float    nas_age_s;
} telemetry_snapshot_t;

void telemetry_snapshot(telemetry_snapshot_t *out);

#ifdef __cplusplus
}
#endif
