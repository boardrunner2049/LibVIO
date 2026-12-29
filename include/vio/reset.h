#pragma once
#include <stdbool.h>

/** Reset is a logical level. The receiving model owns register reset behavior. */

/** Receives initial reset state and subsequent transitions. */
typedef void (*vio_reset_fn)(void *opaque, bool asserted);

/** Hold the named reset output asserted. Returns 0 or -1 on error. */
int api_reset_assert(const char *device, const char *output);

/** Release reset. Returns 0 or -1 on error. */
int api_reset_release(const char *device, const char *output);

/** Subscribe to a declared reset input during init. NULL unsubscribes. Returns 0 or -1. */
int api_reset_register(const char *device, const char *input, vio_reset_fn cb, void *opaque);
