#pragma once

// Automatic fan control: temperature curves, the "which input wins" decision,
// and a slew limiter that keeps duty changes gentle.
//
// Pure C with no ESP-IDF dependencies, so it builds and is unit-tested on the
// host (see test/host/). All the tuning lives in fan_curve.c.

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// One breakpoint of a piecewise-linear curve: at `temp_c`, run at `duty` %.
typedef struct {
    float temp_c;
    float duty;
} fan_curve_point_t;

// A curve is an ascending list of breakpoints. Below the first point the first
// duty applies; above the last point the last duty applies.
typedef struct {
    const fan_curve_point_t *pts;
    int n;
} fan_curve_t;

// Built-in curves (defined and tuned in fan_curve.c).
extern const fan_curve_t FAN_CURVE_RACK;      // TMP117 rack ambient
extern const fan_curve_t FAN_CURVE_NAS_CPU;   // NAS CPU package temperature
extern const fan_curve_t FAN_CURVE_NAS_NVME;  // hottest NAS NVMe composite

// Duty used when an input the controller depends on has gone silent.
#define FAN_FAILSAFE_DUTY 70.0f

// NAS readings older than this are stale.
#define FAN_NAS_STALE_S 30.0f

// At/above these NAS temperatures a manual override is cancelled: the knob may
// make the rack quieter, but not while the NAS is close to its limits.
#define FAN_NAS_CPU_CRIT_C  92.0f
#define FAN_NAS_NVME_CRIT_C 78.0f

// Evaluates `curve` at `temp_c`, clamped to the curve's end points.
float fan_curve_eval(const fan_curve_t *curve, float temp_c);

// Everything the automatic decision looks at, sampled once per control tick.
typedef struct {
    bool  rack_ok;      // TMP117 read succeeded
    float rack_c;
    bool  nas_seen;     // at least one NAS sample has arrived since boot
    float nas_age_s;    // seconds since the last NAS sample (ignored if !nas_seen)
    float nas_cpu_c;
    float nas_nvme_c;
} fan_inputs_t;

// Which input set the automatic duty (for the UI, telemetry and logs).
typedef enum {
    FAN_SRC_RACK = 0,
    FAN_SRC_NAS_CPU,
    FAN_SRC_NAS_NVME,
    FAN_SRC_FAILSAFE,
} fan_src_t;

const char *fan_src_name(fan_src_t src);

// True when a NAS sample has arrived and is no older than FAN_NAS_STALE_S.
bool fan_nas_fresh(const fan_inputs_t *in);

// Target duty in automatic mode: the max of every live input's curve. A failed
// rack sensor, or a NAS feed that was live this boot and has since gone stale,
// contributes FAN_FAILSAFE_DUTY instead. A NAS feed that has never reported is
// ignored, so the controller still works rack-only before the feed is set up.
// `src` (optional) receives the input that won.
float fan_auto_target(const fan_inputs_t *in, fan_src_t *src);

// True when fresh NAS readings are at/above the critical thresholds.
bool fan_nas_critical(const fan_inputs_t *in);

// Slew limiter: moves the output toward a target at bounded rates. Rising fast
// and falling slowly gives hysteresis-like behaviour without a deadband: a
// short CPU spike spins the fans up quickly, then they coast down over a minute
// or two instead of hunting.
typedef struct {
    float out;
    float up_per_s;
    float down_per_s;
} fan_slew_t;

void  fan_slew_init(fan_slew_t *s, float initial, float up_per_s, float down_per_s);
void  fan_slew_reset(fan_slew_t *s, float value);  // jump straight to `value`
float fan_slew_step(fan_slew_t *s, float target, float dt_s);

#ifdef __cplusplus
}
#endif
