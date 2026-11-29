#pragma once

// Latest temperatures pushed by the NAS (POST /nas, see components/net_api).
// Written by the HTTP server task, read by the fan control loop.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Records a NAS sample, timestamped now.
void nas_input_set(float cpu_c, float nvme_c);

// Copies the latest sample. Returns false if nothing has arrived since boot;
// otherwise `age_s` is the time since that sample.
bool nas_input_get(float *cpu_c, float *nvme_c, float *age_s);

#ifdef __cplusplus
}
#endif
