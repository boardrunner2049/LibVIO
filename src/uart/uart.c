#include <vio/uart.h>
#include "../internal.h"

#include <stdlib.h>
#include <string.h>

typedef struct Uart {
    char *device;
    uint32_t baud;
    struct Uart *next;
} Uart;
static Uart *uarts;

int api_uart_set_baudrate(const char *device, uint32_t baud) {
    if (!device || !*device) return -1;
    Uart *u = uarts;
    while (u && strcmp(device, u->device)) u = u->next;
    if (!u) {
        u = calloc(1, sizeof(*u));
        if (!u) return -1;
        u->device = strdup(device);
        if (!u->device) {
            free(u);
            return -1;
        }
        u->next = uarts;
        uarts = u;
    }
    if (u->baud != baud) VIO_DEBUG("uart", "%s: %u baud", device, baud);
    u->baud = baud;
    return 0;
}

uint32_t api_uart_get_baudrate(const char *device) {
    for (Uart *u = uarts; device && u; u = u->next)
        if (!strcmp(device, u->device)) return u->baud;
    return 0;
}

void vio_uart_clear(void) {
    while (uarts) {
        Uart *u = uarts;
        uarts = u->next;
        free(u->device);
        free(u);
    }
}
