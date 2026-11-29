#include "nas_input.h"

#include "freertos/FreeRTOS.h"
#include "esp_timer.h"

static struct {
    portMUX_TYPE lock;
    bool    seen;
    float   cpu_c;
    float   nvme_c;
    int64_t at_us;
} s_nas = {
    .lock = portMUX_INITIALIZER_UNLOCKED,
};

void nas_input_set(float cpu_c, float nvme_c)
{
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&s_nas.lock);
    s_nas.cpu_c = cpu_c;
    s_nas.nvme_c = nvme_c;
    s_nas.at_us = now;
    s_nas.seen = true;
    portEXIT_CRITICAL(&s_nas.lock);
}

bool nas_input_get(float *cpu_c, float *nvme_c, float *age_s)
{
    portENTER_CRITICAL(&s_nas.lock);
    bool seen = s_nas.seen;
    float cpu = s_nas.cpu_c;
    float nvme = s_nas.nvme_c;
    int64_t at = s_nas.at_us;
    portEXIT_CRITICAL(&s_nas.lock);

    if (!seen) {
        return false;
    }
    if (cpu_c) *cpu_c = cpu;
    if (nvme_c) *nvme_c = nvme;
    if (age_s) *age_s = (float)((double)(esp_timer_get_time() - at) / 1e6);
    return true;
}
