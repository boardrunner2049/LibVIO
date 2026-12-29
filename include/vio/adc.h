#pragma once
#include <stdint.h>
#include <stddef.h>

/**
 * ADC inputs.
 *
 * For adc.inputs in a device configuration, use api_adc_sample with
 * dev->name once per conversion. Reuse that value for the data register
 * and any DMA request. Unit and channel IDs are local to the device.
 * The numeric APIs below use a separate legacy registry.
 */

/** Read the next configured sample in right-aligned counts, saturated to
 * 1..16 bits. Missing inputs and invalid resolutions return zero without
 * advancing any source. Configure internal analog sources explicitly. */
uint16_t api_adc_sample(const char *device, uint32_t unit, uint32_t channel, unsigned bits);

/** Called for the next sample of one channel, in right-aligned counts. */
typedef uint16_t (*adc_sample_fn)(void *opaque);

/**
 * Bind a host-side sample source to (adc_id, channel). `cb` is called with
 * `opaque` for every sample. Replaces any generator. NULL unbinds the input.
 */
void api_adc_bind_input(int adc_id, int channel, adc_sample_fn cb, void *opaque);

/**
 * Return the next sample for (adc_id, channel) or zero if unbound.
 * Internal reference and temperature channels require an explicit source.
 */
uint16_t api_adc_get_sample(int adc_id, int channel);

/**
 * Compatibility entry point. Return zero for any unit and channel,
 * ignoring any bound source.
 */
uint16_t api_adc_default_sample(int adc_id, int channel);

/** Available generator kinds. Each advances once per conversion. */
typedef enum {
    VIO_ADC_FIXED, VIO_ADC_RAMP, VIO_ADC_SINE, VIO_ADC_RANDOM, VIO_ADC_SEQUENCE
} VioAdcKind;

/**
 * Fixed uses value. Ramp uses inclusive minimum and maximum and a positive
 * step, wrapping to minimum. Sine uses the bounds and period in samples.
 * Random uses the bounds and a seed. Sequence repeats count values.
 * @signature typedef struct { VioAdcKind kind; uint16_t value, minimum, maximum, step; uint32_t period, seed; const uint16_t *samples; size_t count; } VioAdcGenerator;
 */
typedef struct {
    VioAdcKind kind;
    uint16_t value, minimum, maximum, step;
    uint32_t period, seed;
    const uint16_t *samples;
    size_t count;
} VioAdcGenerator;

/** Install a copy in the numeric registry, replacing any previous source.
 * NULL removes the binding.
 * Returns 0 or -1 on invalid arguments or allocation failure. */
int api_adc_set_generator(int adc_id, int channel, const VioAdcGenerator *generator);

/** Sample the numeric registry at 1..16 bits with saturation.
 * An unbound source or invalid resolution returns zero. */
uint16_t api_adc_get_sample_bits(int adc_id, int channel, unsigned bits);
