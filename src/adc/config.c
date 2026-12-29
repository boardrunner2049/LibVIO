#include "internal.h"
#include "../internal.h"
#include <vio/adc.h>

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

static bool number(const cJSON *item, uint32_t max, uint32_t *out) {
    if (!cJSON_IsNumber(item) || !(item->valuedouble >= 0 && item->valuedouble <= max)
        || item->valuedouble != (uint32_t)item->valuedouble) return false;
    *out = (uint32_t)item->valuedouble;
    return true;
}

static int install(const char *device, const cJSON *item) {
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(item, "generator");
    uint32_t unit, channel;
    if (!cJSON_IsString(type) ||
        !number(cJSON_GetObjectItemCaseSensitive(item, "unit"), UINT32_MAX, &unit) ||
        !number(cJSON_GetObjectItemCaseSensitive(item, "channel"), UINT32_MAX, &channel)) return -1;

    VioAdcGenerator g = {0};
    const char *kind = type->valuestring;
    const char *parameter;
    if (!strcmp(kind, "fixed")) {
        g.kind = VIO_ADC_FIXED;
        parameter = "value";
    } else if (!strcmp(kind, "ramp")) {
        g.kind = VIO_ADC_RAMP;
        parameter = "step";
    } else if (!strcmp(kind, "sine")) {
        g.kind = VIO_ADC_SINE;
        parameter = "period";
    } else if (!strcmp(kind, "random")) {
        g.kind = VIO_ADC_RANDOM;
        parameter = "seed";
    } else if (!strcmp(kind, "sequence")) {
        g.kind = VIO_ADC_SEQUENCE;
        parameter = "samples";
    } else {
        return -1;
    }

    bool bounded = g.kind != VIO_ADC_FIXED && g.kind != VIO_ADC_SEQUENCE;
    const cJSON *field;
    cJSON_ArrayForEach(field, item) {
        const char *key = field->string;
        if (!strcmp(key, "unit") || !strcmp(key, "channel") ||
            !strcmp(key, "generator") || !strcmp(key, parameter)) continue;
        if (bounded && (!strcmp(key, "minimum") || !strcmp(key, "maximum"))) continue;
        return -1;
    }
    if (bounded) {
        uint32_t min, max;
        if (!number(cJSON_GetObjectItemCaseSensitive(item, "minimum"), UINT16_MAX, &min) ||
            !number(cJSON_GetObjectItemCaseSensitive(item, "maximum"), UINT16_MAX, &max))
            return -1;
        g.minimum = min;
        g.maximum = max;
    }

    const cJSON *arg = cJSON_GetObjectItemCaseSensitive(item, parameter);
    uint16_t *samples = NULL;
    uint32_t n;
    if (g.kind == VIO_ADC_SEQUENCE) {
        if (!cJSON_IsArray(arg) || !cJSON_GetArraySize(arg)) return -1;
        g.count = cJSON_GetArraySize(arg);
        samples = calloc(g.count, sizeof(*samples));
        if (!samples) return -1;
        size_t i = 0;
        cJSON_ArrayForEach(field, arg) {
            if (!number(field, UINT16_MAX, &n)) {
                free(samples);
                return -1;
            }
            samples[i++] = n;
        }
        g.samples = samples;
    } else {
        bool wide = g.kind == VIO_ADC_SINE || g.kind == VIO_ADC_RANDOM;
        if (!number(arg, wide ? UINT32_MAX : UINT16_MAX, &n)) return -1;
        if (g.kind == VIO_ADC_FIXED) g.value = n;
        if (g.kind == VIO_ADC_RAMP) g.step = n;
        if (g.kind == VIO_ADC_SINE) g.period = n;
        if (g.kind == VIO_ADC_RANDOM) g.seed = n;
    }
    int result = vio_adc_install(device, unit, channel, &g);
    free(samples);
    return result;
}

int vio_adc_configure(const char *device, const cJSON *inputs) {
    if (!inputs) return 0;
    if (!cJSON_IsArray(inputs)) return -1;
    const cJSON *input;
    int i = 0;
    cJSON_ArrayForEach(input, inputs) {
        if (!cJSON_IsObject(input) || install(device, input)) {
            VIO_ERROR("adc", "%s.adc.inputs[%d]: invalid or duplicate ADC input", device, i);
            return -1;
        }
        ++i;
    }
    return 0;
}
