#include <vio/dma.h>
#include "../internal.h"

#include <stdio.h>
#include <stdlib.h>

/* The direct-stream API predates named DMA lines. A controller/stream pair
 * can have a different listener for each kind of request. */
typedef struct Stream {
    int controller, id;
    dma_request_handler_t request;
    void *opaque;
    dma_request_data_handler_t payload;
    void *payload_opaque;
    struct Stream *next;
} Stream;

static Stream *streams;
static bool memory_log_initialized;

static Stream **find_stream(int controller, int id, bool create) {
    if (controller < 0 || id < 0) return NULL;
    Stream **slot = &streams;
    while (*slot) {
        if ((*slot)->controller == controller && (*slot)->id == id) return slot;
        slot = &(*slot)->next;
    }
    if (!create) return NULL;
    *slot = calloc(1, sizeof(**slot));
    if (!*slot) {
        VIO_ERROR("dma", "Cannot allocate DMA%d stream %d", controller, id);
        return NULL;
    }
    (*slot)->controller = controller;
    (*slot)->id = id;
    return slot;
}

static void remove_stream(Stream **slot) {
    Stream *s = *slot;
    *slot = s->next;
    free(s);
}

void vio_dma_clear(void) {
    while (streams) remove_stream(&streams);
    memory_log_initialized = false;
}

void api_dma_register_stream(int controller_id, int stream_id,
                             dma_request_handler_t handler, void *opaque) {
    Stream **slot = find_stream(controller_id, stream_id, handler != NULL);
    if (!slot) return;
    (*slot)->request = handler;
    (*slot)->opaque = opaque;
    if (!handler && !(*slot)->payload) remove_stream(slot);
}

void api_dma_request(int controller_id, int stream_id) {
    Stream **slot = find_stream(controller_id, stream_id, false);
    if (slot && (*slot)->request) (*slot)->request((*slot)->opaque);
}

void api_dma_register_stream_data(int controller_id, int stream_id,
                                  dma_request_data_handler_t handler, void *opaque) {
    Stream **slot = find_stream(controller_id, stream_id, handler != NULL);
    if (!slot) return;
    (*slot)->payload = handler;
    (*slot)->payload_opaque = opaque;
    if (!handler && !(*slot)->request) remove_stream(slot);
}

int api_dma_request_data(int controller_id, int stream_id, uint32_t target_addr,
                         const uint8_t *data, int len) {
    if (len < 0 || len > VIO_DMA_DIRECT_MAX_BYTES || (len && !data)) return -1;
    Stream **slot = find_stream(controller_id, stream_id, false);
    if (!slot || !(*slot)->payload) return -1;

    char bytes[VIO_DMA_DIRECT_MAX_BYTES * 3 + 1] = "";
    for (int i = 0; i < len; i++) snprintf(bytes + i * 3, 4, " %02X", data[i]);
    char message[128 + sizeof(bytes)];
    snprintf(message, sizeof(message),
             "DMA%d Stream%d (Periph: 0x%08X) Transferred %d bytes. First %d bytes:%s",
             controller_id, stream_id, target_addr, len, len, bytes);
    FILE *f = fopen("memory.log", memory_log_initialized ? "a" : "w");
    if (f) {
        memory_log_initialized = true;
        fprintf(f, "%s\n", message);
        fclose(f);
    }
    (*slot)->payload((*slot)->payload_opaque, data, len);
    VIO_DEBUG("dma", "%s", message);
    return 0;
}
