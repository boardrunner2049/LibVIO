#pragma once
#include <stdbool.h>
#include <stdint.h>

/**
 * DMA requests between peripheral models.
 *
 * Use named requests for declared connections. Only the receiving DMA
 * model knows the guest's current routing. The legacy direct-stream API
 * accepts nonnegative controller and stream IDs. Register NULL to remove
 * the selected handler without affecting the other kind of request.
 */
#define VIO_DMA_DIRECT_MAX_BYTES 8

/** Called for a request without payload. */
typedef void (*dma_request_handler_t)(void *opaque);

/** Called for a request carrying `len` payload bytes. */
typedef void (*dma_request_data_handler_t)(void *opaque,
                                           const uint8_t *data,
                                           int len);

/**
 * Register the handler that receives payload-free requests for
 * (controller_id, stream_id). `opaque` is
 * passed back to the handler. A later call replaces the handler.
 */
void api_dma_register_stream(int controller_id, int stream_id,
                             dma_request_handler_t handler,
                             void *opaque);

/** Trigger a payload-free request on (controller_id, stream_id). */
void api_dma_request(int controller_id, int stream_id);

/**
 * Register the handler that receives payload-carrying requests for
 * (controller_id, stream_id). `opaque` is passed back to the handler.
 */
void api_dma_register_stream_data(int controller_id, int stream_id,
                                  dma_request_data_handler_t handler,
                                  void *opaque);

/**
 * Trigger a request carrying `len` bytes (at most 8) of `data` on
 * (controller_id, stream_id). `target_addr` is the memory-mapped register
 * the data belongs to (e.g. the SPI data register); it is only used for the
 * transfer log, which is appended to `memory.log` in the current directory.
 * Returns 0 on success, -1 if the stream has no payload handler or the
 * arguments are out of range.
 */
int api_dma_request_data(int controller_id, int stream_id, uint32_t target_addr, const uint8_t *data, int len);

/**
 * Request lines are an alternative to addressing a stream directly.
 * The receiving DMA model selects a stream from the guest's programmed
 * routing and performs the transfer. Payload bytes are in guest order.
 */

/** Receives the input's request ID, peripheral address and payload.
 * Data is valid until ack. A zero length carries no data. */
typedef void (*vio_dma_request_fn)(void *opaque, uint32_t request_id,
                                   uint32_t address, const uint8_t *data, int len);

/** Declare a DMA output during init. Depth is the maximum outstanding
 * request count including the active request. Use 1 for an unbuffered line.
 * Returns 0 or -1 on error, including zero depth. */
int api_dma_register_source(const char *device, const char *output, uint32_t depth);

/** Apply a memory-to-peripheral write at the register in the original request.
 * Bytes are in guest order and valid only during this callback. Return 0 to
 * accept, or -1 to reject without consuming the data or changing state. */
typedef int (*vio_dma_write_fn)(void *opaque, uint32_t address, const uint8_t *data, int len);

/** On a requesting peripheral, register the optional memory-to-peripheral
 * callback once, after api_dma_register_source in init. This lets a DMA
 * controller return data without re-entering guest MMIO. Returns 0 or -1. */
int api_dma_register_write(const char *device, const char *output, vio_dma_write_fn cb, void *opaque);

/** Subscribe to a declared DMA input during init. NULL unsubscribes. Returns 0 or -1. */
int api_dma_register_request(const char *device, const char *input, vio_dma_request_fn cb, void *opaque);

/** Raise a named request. Copies len bytes in guest order. Returns 0 if
 * delivered or queued, 1 if full, or -1 on error. An empty payload is valid.
 * Delivery is synchronous when idle. Subsequent requests are delivered in
 * order after all recipients acknowledge the preceding request. */
int api_dma_request_source(const char *device, const char *output, uint32_t address,
                           const uint8_t *data, int len);

/** Acknowledge this input. This can deliver queued requests immediately.
 * Returns 0 or -1 if no request is pending. */
int api_dma_ack(const char *device, const char *input);

/** For memory-to-peripheral transfers, read the programmed source in guest
 * RAM, then call this instead of api_dma_ack on the controller input.
 * Synchronously submit len > 0 bytes to the requesting peripheral's write
 * callback. One receiver can return data per request. Returns 0 on acceptance.
 * On error returns -1 and leaves a pending input unacknowledged. Other
 * receivers acknowledge normally. Finish stream state before acknowledging
 * as this can deliver the next queued request immediately. */
int api_dma_ack_data(const char *device, const char *input, const uint8_t *data, int len);

/** True while any receiver of this output still owes an acknowledgement. */
bool api_dma_pending(const char *device, const char *output);
