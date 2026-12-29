#pragma once

/** Supply state is distinct from clock gating and reset. Models decide which registers survive. */

/** States of a power domain. */
typedef enum { VIO_POWER_OFF, VIO_POWER_RETENTION, VIO_POWER_ON } VioPowerState;

/** Receives initial supply state and subsequent transitions. */
typedef void (*vio_power_fn)(void *opaque, VioPowerState state);

/** Set the state of a power output. Returns 0 or -1 on error. */
int api_power_set_state(const char *device, const char *output, VioPowerState state);

/** Read a power input or output, defaulting to VIO_POWER_OFF. */
VioPowerState api_power_get_state(const char *device, const char *name);

/** Subscribe to a declared power input during init. NULL unsubscribes. Returns 0 or -1. */
int api_power_register(const char *device, const char *input, vio_power_fn cb, void *opaque);
