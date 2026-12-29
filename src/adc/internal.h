#pragma once
#include "../third_party/cjson/cJSON.h"

#include <vio/adc.h>

__attribute__((visibility("hidden")))
int vio_adc_configure(const char *device, const cJSON *inputs);
__attribute__((visibility("hidden")))
void vio_adc_clear(void);
__attribute__((visibility("hidden")))
int vio_adc_install(const char *device, uint32_t unit, uint32_t channel, const VioAdcGenerator *generator);
