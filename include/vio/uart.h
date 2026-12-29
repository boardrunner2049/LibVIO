#pragma once
#include <stdint.h>

/**
 * UART line rate. The controller model computes baud from its input clock
 * and programmed divisors. The PTY and byte transport are independent.
 */

/** Record the rate for this device name. Zero means stopped. Returns 0 or -1 on error. */
int api_uart_set_baudrate(const char *device, uint32_t baud);

/** Return this device's last rate in baud, or zero if unknown or stopped. */
uint32_t api_uart_get_baudrate(const char *device);
