#pragma once
#include <stdbool.h>
#include <stdint.h>

/**
 * Use the device instance name and a local output or declared input name.
 * The frequency and the gate are independent. Publishers initialize both
 * during init. The gate defaults to disabled. Mutators return 0 or -1 on
 * error. Callbacks are synchronous after all models finish initialization.
 */

/** Receives nominal Hz and gate state initially and when either changes. */
typedef void (*vio_clock_fn)(void *opaque, uint64_t hz, bool enabled);

/** Set the nominal output frequency, retaining the current gate state. */
int api_clock_set_frequency(const char *device, const char *output, uint64_t hz);

/** Open the clock gate without changing the frequency. */
int api_clock_enable(const char *device, const char *output);

/** Close the clock gate without changing the frequency. */
int api_clock_disable(const char *device, const char *output);

/** Return nominal Hz on the given input or output, or 0 if unknown. */
uint64_t api_clock_get_frequency(const char *device, const char *name);

/** Return true when the gate on this input or output is open. */
bool api_clock_is_enabled(const char *device, const char *name);

/** Subscribe to a clock input during init. Pass NULL to unsubscribe. */
int api_clock_register(const char *device, const char *input, vio_clock_fn cb, void *opaque);
