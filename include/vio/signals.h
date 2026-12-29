#ifndef VIO_SIGNALS_H
#define VIO_SIGNALS_H

#include <stdbool.h>

/**
 * Logical signal lines between peripheral models. Use the named level
 * functions for declared connections. The source publishes the physical
 * level and the receiver owns edge detection and trigger policy.
 */

/** Number of signal lines; valid IDs are 0 to MAX_SIGNALS - 1. */
#define MAX_SIGNALS 128

/** Called with the new `level` (true = high) of line `signal_id`. */
typedef void (*signal_handler_t)(void *opaque, int signal_id, bool level);

/**
 * Register the handler for line `signal_id`; `opaque` is passed back to it.
 * Each line has one handler: a later call replaces it.
 */
void api_signal_register(int signal_id, signal_handler_t handler, void *opaque);

/**
 * Set the level of line `signal_id`. The handler is called immediately if
 * the level changed; setting the same level again does nothing.
 */
void api_signal_set(int signal_id, bool level);

/** Receives the logical level, inverted once for an active_low input. */
typedef void (*vio_level_fn)(void *opaque, bool active);

/** Drive a named physical output. Each connected input receives its initial
 * state and changes. Returns 0 on success or -1 on error. */
int api_signal_set_level(const char *device, const char *output, bool high);

/** Subscribe to a declared level input during init. NULL unsubscribes. Returns 0 or -1. */
int api_signal_register_input(const char *device, const char *input, vio_level_fn cb, void *opaque);

#endif // VIO_SIGNALS_H
