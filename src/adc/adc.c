#include <vio/adc.h>
#include "internal.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    adc_sample_fn cb;
    void *opaque;
    VioAdcGenerator generator;
    uint16_t *samples;
    uint32_t state;
    size_t index;
} AdcBinding;

/* One record per configured channel. The empty device name is reserved for
 * the original numeric API. A model using a named device cannot read or
 * advance another model's sample sequence, including a legacy binding. */
typedef struct Channel {
    struct Channel *next;
    uint32_t unit, channel;
    AdcBinding binding;
    char device[];
} Channel;

static Channel *channels;

static Channel **slot(const char *device, uint32_t unit, uint32_t channel) {
    Channel **p = &channels;
    while (*p && ((*p)->unit != unit || (*p)->channel != channel ||
                   strcmp((*p)->device, device))) p = &(*p)->next;
    return p;
}

static uint16_t generate(void *opaque);

static int replace(const char *device, uint32_t unit, uint32_t channel, AdcBinding next,
                   bool exclusive) {
    Channel **p = slot(device, unit, channel);
    if (*p && exclusive) return -1;
    if (!*p) {
        if (!next.cb) return 0;
        *p = calloc(1, sizeof(Channel) + strlen(device) + 1);
        if (!*p) return -1;
        (*p)->unit = unit;
        (*p)->channel = channel;
        strcpy((*p)->device, device);
    }
    Channel *current = *p;
    free(current->binding.samples);
    if (next.cb) {
        current->binding = next;
        if (next.cb == generate) current->binding.opaque = &current->binding;
    } else {
        *p = current->next;
        free(current);
    }
    return 0;
}

void api_adc_bind_input(int adc_id, int channel, adc_sample_fn cb, void *opaque) {
    if (adc_id < 0 || channel < 0) return;
    replace("", adc_id, channel, (AdcBinding){.cb = cb, .opaque = opaque}, false);
}

void vio_adc_clear(void) {
    while (channels) {
        Channel *c = channels;
        channels = c->next;
        free(c->binding.samples);
        free(c);
    }
}

uint16_t api_adc_default_sample(int adc_id, int channel) {
    (void)adc_id;
    (void)channel;
    return 0;
}

static uint16_t generate(void *opaque) {
    AdcBinding *b = opaque;
    const VioAdcGenerator *g = &b->generator;
    uint32_t span = (uint32_t)g->maximum - g->minimum;
    switch (g->kind) {
    case VIO_ADC_FIXED:
        return g->value;
    case VIO_ADC_RAMP: {
        uint32_t sample = b->state;
        b->state = sample + g->step > g->maximum ? g->minimum : sample + g->step;
        return sample;
    }
    case VIO_ADC_SINE: {
        double phase = 6.283185307179586 * b->state / g->period;
        b->state = (b->state + 1) % g->period;
        return (uint16_t)lround(g->minimum + span * (1.0 + sin(phase)) * 0.5);
    }
    case VIO_ADC_RANDOM:
        /* Per-channel reproducible samples, independent of libc rand(). */
        b->state = b->state * 1664525u + 1013904223u;
        return g->minimum + (((uint64_t)b->state * (span + 1)) >> 32);
    case VIO_ADC_SEQUENCE: {
        uint16_t sample = b->samples[b->index];
        b->index = (b->index + 1) % g->count;
        return sample;
    }
    }
    return 0;
}

int vio_adc_install(const char *device, uint32_t unit, uint32_t channel, const VioAdcGenerator *g) {
    AdcBinding next = {.cb = generate, .generator = *g};
    switch (g->kind) {
    case VIO_ADC_FIXED:
        break;
    case VIO_ADC_RAMP:
        if (!g->step || g->maximum < g->minimum) return -1;
        next.state = g->minimum;
        break;
    case VIO_ADC_SINE:
        if (g->period < 3 || g->maximum < g->minimum) return -1;
        break;
    case VIO_ADC_RANDOM:
        if (g->maximum < g->minimum) return -1;
        next.state = g->seed;
        break;
    case VIO_ADC_SEQUENCE:
        if (!g->samples || !g->count || g->count > SIZE_MAX / sizeof(uint16_t)) return -1;
        next.samples = malloc(g->count * sizeof(uint16_t));
        if (!next.samples) return -1;
        memcpy(next.samples, g->samples, g->count * sizeof(uint16_t));
        next.generator.samples = next.samples;
        break;
    default:
        return -1;
    }
    int rc = replace(device, unit, channel, next, *device != 0);
    if (rc) free(next.samples);
    return rc;
}

int api_adc_set_generator(int adc_id, int channel, const VioAdcGenerator *g) {
    if (adc_id < 0 || channel < 0) return -1;
    if (!g) {
        api_adc_bind_input(adc_id, channel, NULL, NULL);
        return 0;
    }
    return vio_adc_install("", adc_id, channel, g);
}

uint16_t api_adc_get_sample(int adc_id, int channel) {
    return api_adc_get_sample_bits(adc_id, channel, 16);
}

static uint16_t sample(const char *device, uint32_t unit, uint32_t channel, unsigned bits) {
    if (!bits || bits > 16) return 0;
    Channel *c = *slot(device, unit, channel);
    if (!c) return 0;
    uint32_t max = (1u << bits) - 1;
    uint16_t value = c->binding.cb(c->binding.opaque);
    return value > max ? max : value;
}

uint16_t api_adc_sample(const char *device, uint32_t unit, uint32_t channel, unsigned bits) {
    if (!device || !*device) return 0;
    return sample(device, unit, channel, bits);
}

uint16_t api_adc_get_sample_bits(int adc_id, int channel, unsigned bits) {
    if (adc_id < 0 || channel < 0) return 0;
    return sample("", adc_id, channel, bits);
}
