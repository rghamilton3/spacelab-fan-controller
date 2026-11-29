// Automatic fan control — see fan_curve.h.
//
// Tuning notes (measured on the NAS, a GMKtec NucBox G9 / Intel N150, 2026-11):
//   - CPU package idles ~65-70°C and pins at 93-94°C under sustained load,
//     where it thermally throttles (TjMax 105°C, throttle point ~94°C).
//   - The Samsung 970 EVO idles 60-62°C composite and reached 72°C after three
//     minutes of sustained reads; its warning/critical limit is 85°C.
//   - The ganged fans never stop: on the 3.3 V PWM line 0% duty still spins the
//     NF-A4x20s at ~2760 RPM (see docs/hardware.md), so a low floor is quiet
//     enough and still moves air.

#include "fan_curve.h"

#include <math.h>
#include <stddef.h>

static const fan_curve_point_t k_rack_pts[] = {
    {25.0f, 20.0f},
    {30.0f, 50.0f},
    {35.0f, 100.0f},
};

static const fan_curve_point_t k_nas_cpu_pts[] = {
    {70.0f, 20.0f},
    {80.0f, 60.0f},
    {90.0f, 100.0f},
};

static const fan_curve_point_t k_nas_nvme_pts[] = {
    {55.0f, 20.0f},
    {65.0f, 60.0f},
    {75.0f, 100.0f},
};

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

const fan_curve_t FAN_CURVE_RACK     = {k_rack_pts, COUNT(k_rack_pts)};
const fan_curve_t FAN_CURVE_NAS_CPU  = {k_nas_cpu_pts, COUNT(k_nas_cpu_pts)};
const fan_curve_t FAN_CURVE_NAS_NVME = {k_nas_nvme_pts, COUNT(k_nas_nvme_pts)};

float fan_curve_eval(const fan_curve_t *curve, float temp_c)
{
    if (curve == NULL || curve->n <= 0) {
        return FAN_FAILSAFE_DUTY;
    }
    const fan_curve_point_t *p = curve->pts;
    if (!isfinite(temp_c)) {
        return FAN_FAILSAFE_DUTY;
    }
    if (temp_c <= p[0].temp_c) {
        return p[0].duty;
    }
    for (int i = 1; i < curve->n; i++) {
        if (temp_c <= p[i].temp_c) {
            float span = p[i].temp_c - p[i - 1].temp_c;
            float f = (span > 0.0f) ? (temp_c - p[i - 1].temp_c) / span : 1.0f;
            return p[i - 1].duty + f * (p[i].duty - p[i - 1].duty);
        }
    }
    return p[curve->n - 1].duty;
}

const char *fan_src_name(fan_src_t src)
{
    switch (src) {
    case FAN_SRC_RACK:     return "rack";
    case FAN_SRC_NAS_CPU:  return "nas_cpu";
    case FAN_SRC_NAS_NVME: return "nas_nvme";
    case FAN_SRC_FAILSAFE: return "failsafe";
    }
    return "?";
}

bool fan_nas_fresh(const fan_inputs_t *in)
{
    return in->nas_seen && in->nas_age_s >= 0.0f && in->nas_age_s <= FAN_NAS_STALE_S;
}

// Keeps the larger candidate; ties keep the earlier (more ambient) source.
static void consider(float duty, fan_src_t src, float *best, fan_src_t *best_src)
{
    if (duty > *best) {
        *best = duty;
        *best_src = src;
    }
}

float fan_auto_target(const fan_inputs_t *in, fan_src_t *src)
{
    float best = -1.0f;
    fan_src_t best_src = FAN_SRC_RACK;

    if (in->rack_ok) {
        consider(fan_curve_eval(&FAN_CURVE_RACK, in->rack_c), FAN_SRC_RACK, &best, &best_src);
    } else {
        consider(FAN_FAILSAFE_DUTY, FAN_SRC_FAILSAFE, &best, &best_src);
    }

    if (fan_nas_fresh(in)) {
        consider(fan_curve_eval(&FAN_CURVE_NAS_CPU, in->nas_cpu_c), FAN_SRC_NAS_CPU,
                 &best, &best_src);
        consider(fan_curve_eval(&FAN_CURVE_NAS_NVME, in->nas_nvme_c), FAN_SRC_NAS_NVME,
                 &best, &best_src);
    } else if (in->nas_seen) {
        // The feed was working and stopped: the NAS may be hot and unwatched.
        consider(FAN_FAILSAFE_DUTY, FAN_SRC_FAILSAFE, &best, &best_src);
    }

    if (best < 0.0f) best = 0.0f;
    if (best > 100.0f) best = 100.0f;
    if (src != NULL) *src = best_src;
    return best;
}

bool fan_nas_critical(const fan_inputs_t *in)
{
    return fan_nas_fresh(in) &&
           (in->nas_cpu_c >= FAN_NAS_CPU_CRIT_C || in->nas_nvme_c >= FAN_NAS_NVME_CRIT_C);
}

void fan_slew_init(fan_slew_t *s, float initial, float up_per_s, float down_per_s)
{
    s->out = initial;
    s->up_per_s = up_per_s;
    s->down_per_s = down_per_s;
}

void fan_slew_reset(fan_slew_t *s, float value)
{
    s->out = value;
}

float fan_slew_step(fan_slew_t *s, float target, float dt_s)
{
    if (!isfinite(target)) {
        target = FAN_FAILSAFE_DUTY;
    }
    if (dt_s < 0.0f) dt_s = 0.0f;
    float diff = target - s->out;
    if (diff > 0.0f) {
        float step = s->up_per_s * dt_s;
        s->out += (diff < step) ? diff : step;
    } else if (diff < 0.0f) {
        float step = s->down_per_s * dt_s;
        s->out -= (-diff < step) ? -diff : step;
    }
    return s->out;
}
