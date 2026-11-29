// Host-side unit tests for components/fan_curve (no ESP-IDF needed).
//
//   make -C test/host        # builds and runs
//
// Exits non-zero on the first failure.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "fan_curve.h"

static int s_checks;

#define CHECK(cond)                                                          \
    do {                                                                     \
        s_checks++;                                                          \
        if (!(cond)) {                                                       \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, \
                    #cond);                                                  \
            exit(1);                                                         \
        }                                                                    \
    } while (0)

#define NEAR(a, b) (fabsf((a) - (b)) < 0.01f)

static fan_inputs_t rack_only(float rack_c)
{
    fan_inputs_t in = {.rack_ok = true, .rack_c = rack_c};
    return in;
}

static fan_inputs_t with_nas(float rack_c, float cpu_c, float nvme_c, float age_s)
{
    fan_inputs_t in = rack_only(rack_c);
    in.nas_seen = true;
    in.nas_age_s = age_s;
    in.nas_cpu_c = cpu_c;
    in.nas_nvme_c = nvme_c;
    return in;
}

static void test_curve_eval(void)
{
    // Clamped below the first and above the last point.
    CHECK(NEAR(fan_curve_eval(&FAN_CURVE_RACK, 10.0f), 20.0f));
    CHECK(NEAR(fan_curve_eval(&FAN_CURVE_RACK, 50.0f), 100.0f));
    // Exactly on a breakpoint, and interpolated between two.
    CHECK(NEAR(fan_curve_eval(&FAN_CURVE_RACK, 30.0f), 50.0f));
    CHECK(NEAR(fan_curve_eval(&FAN_CURVE_RACK, 27.5f), 35.0f));
    CHECK(NEAR(fan_curve_eval(&FAN_CURVE_NAS_CPU, 85.0f), 80.0f));
    // Non-finite input fails safe.
    CHECK(NEAR(fan_curve_eval(&FAN_CURVE_RACK, NAN), FAN_FAILSAFE_DUTY));
    // Monotonic across the whole range for every curve.
    const fan_curve_t *curves[] = {&FAN_CURVE_RACK, &FAN_CURVE_NAS_CPU, &FAN_CURVE_NAS_NVME};
    for (int c = 0; c < 3; c++) {
        float prev = -1.0f;
        for (float t = 0.0f; t <= 120.0f; t += 0.5f) {
            float d = fan_curve_eval(curves[c], t);
            CHECK(d >= prev);
            CHECK(d >= 0.0f && d <= 100.0f);
            prev = d;
        }
    }
}

static void test_auto_target(void)
{
    fan_src_t src;

    // Rack only, NAS never seen: the NAS is ignored.
    fan_inputs_t in = rack_only(22.0f);
    CHECK(NEAR(fan_auto_target(&in, &src), 20.0f));
    CHECK(src == FAN_SRC_RACK);

    // Rack sensor failed: failsafe.
    in.rack_ok = false;
    CHECK(NEAR(fan_auto_target(&in, &src), FAN_FAILSAFE_DUTY));
    CHECK(src == FAN_SRC_FAILSAFE);

    // Hot NAS CPU wins over a cool rack.
    in = with_nas(22.0f, 85.0f, 50.0f, 2.0f);
    CHECK(NEAR(fan_auto_target(&in, &src), 80.0f));
    CHECK(src == FAN_SRC_NAS_CPU);

    // Hot NVMe wins.
    in = with_nas(22.0f, 60.0f, 70.0f, 2.0f);
    CHECK(NEAR(fan_auto_target(&in, &src), 80.0f));
    CHECK(src == FAN_SRC_NAS_NVME);

    // Everything cool: floor duty, rack keeps the tie.
    in = with_nas(20.0f, 50.0f, 40.0f, 2.0f);
    CHECK(NEAR(fan_auto_target(&in, &src), 20.0f));
    CHECK(src == FAN_SRC_RACK);

    // Feed went stale after working: failsafe, even though the last sample was cool.
    in = with_nas(20.0f, 50.0f, 40.0f, FAN_NAS_STALE_S + 1.0f);
    CHECK(!fan_nas_fresh(&in));
    CHECK(NEAR(fan_auto_target(&in, &src), FAN_FAILSAFE_DUTY));
    CHECK(src == FAN_SRC_FAILSAFE);

    // Stale feed but the rack itself is very hot: the rack still wins.
    in = with_nas(40.0f, 50.0f, 40.0f, 999.0f);
    CHECK(NEAR(fan_auto_target(&in, &src), 100.0f));
    CHECK(src == FAN_SRC_RACK);
}

static void test_critical(void)
{
    fan_inputs_t in = with_nas(22.0f, FAN_NAS_CPU_CRIT_C, 50.0f, 1.0f);
    CHECK(fan_nas_critical(&in));
    in = with_nas(22.0f, 60.0f, FAN_NAS_NVME_CRIT_C + 0.5f, 1.0f);
    CHECK(fan_nas_critical(&in));
    in = with_nas(22.0f, 80.0f, 70.0f, 1.0f);
    CHECK(!fan_nas_critical(&in));
    // Stale readings never count as critical (they are handled by failsafe).
    in = with_nas(22.0f, 99.0f, 90.0f, FAN_NAS_STALE_S + 5.0f);
    CHECK(!fan_nas_critical(&in));
    in = rack_only(22.0f);
    CHECK(!fan_nas_critical(&in));
}

static void test_slew(void)
{
    fan_slew_t s;
    fan_slew_init(&s, 20.0f, 10.0f, 1.0f);

    // Rises at 10 %/s.
    CHECK(NEAR(fan_slew_step(&s, 100.0f, 1.0f), 30.0f));
    CHECK(NEAR(fan_slew_step(&s, 100.0f, 0.5f), 35.0f));
    // Never overshoots.
    CHECK(NEAR(fan_slew_step(&s, 36.0f, 1.0f), 36.0f));
    // Falls at 1 %/s.
    CHECK(NEAR(fan_slew_step(&s, 20.0f, 1.0f), 35.0f));
    CHECK(NEAR(fan_slew_step(&s, 20.0f, 10.0f), 25.0f));
    CHECK(NEAR(fan_slew_step(&s, 20.0f, 100.0f), 20.0f));
    // Holds at target; NaN target heads for failsafe.
    CHECK(NEAR(fan_slew_step(&s, 20.0f, 1.0f), 20.0f));
    CHECK(fan_slew_step(&s, NAN, 1.0f) > 20.0f);
    // Reset jumps.
    fan_slew_reset(&s, 0.0f);
    CHECK(NEAR(s.out, 0.0f));
}

int main(void)
{
    test_curve_eval();
    test_auto_target();
    test_critical();
    test_slew();
    printf("fan_curve: %d checks passed\n", s_checks);
    return 0;
}
