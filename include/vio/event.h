#pragma once

/** Discrete occurrences. Each trigger is delivered once per input, without replay. */

/** Called synchronously on each occurrence. */
typedef void (*vio_event_fn)(void *opaque);

/** Declare an event output during init without firing it. Returns 0 or -1. */
int api_event_register_output(const char *device, const char *output);

/** Subscribe to a declared event input during init. NULL unsubscribes. Returns 0 or -1. */
int api_event_register(const char *device, const char *input, vio_event_fn cb, void *opaque);

/** Emit an event after initialization. Returns 0 on delivery or -1 on error. */
int api_event_trigger(const char *device, const char *output);
