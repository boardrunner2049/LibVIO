/* Private routing for named outputs. Like the legacy signal and DMA
 * registries this runs synchronously on the emulator's model thread. */
#include "host.h"
#include "../adc/internal.h"
#include "../internal.h"
#include <vio/clock.h>
#include <vio/dma.h>
#include <vio/event.h>
#include <vio/power.h>
#include <vio/reset.h>
#include <vio/signals.h>

#include <stdlib.h>
#include <string.h>

typedef enum { LEVEL, CLOCK, RESET, POWER, EVENT, DMA } Kind;
typedef union {
    vio_level_fn level;
    vio_clock_fn clock;
    vio_reset_fn reset;
    vio_power_fn power;
    vio_event_fn event;
    vio_dma_request_fn dma;
} Handler;

typedef struct Output Output;
typedef struct Input Input;
typedef struct Request {
    struct Request *next;
    uint32_t address;
    int len;
    bool replied;
    uint8_t data[];
} Request;
struct Input {
    char *device, *name;
    Output *source;
    Handler handler;
    void *opaque;
    unsigned order;
    bool bound, active, active_low, pending;
    uint32_t request_id;
    Input *next, *sibling;    /* startup order, then fan-out from one output */
};

struct Output {
    char *device, *name;
    Kind kind;
    bool initialized, delivering;
    uint64_t value;            /* frequency, level, reset or supply state */
    bool enabled;              /* clock gate */
    Request *head, *tail;      /* includes the active DMA request */
    uint32_t count, depth;
    vio_dma_write_fn dma_write;
    void *write_opaque;
    bool replying;
    Input *inputs;
    Output *next;
};

static Input *inputs;
static Output *outputs;
static bool started;

static Input *input(const char *device, const char *name) {
    if (!device || !name) return NULL;
    for (Input *i = inputs; i; i = i->next)
        if (!strcmp(i->device, device) && !strcmp(i->name, name)) return i;
    return NULL;
}

static Output *output(const char *device, const char *name, Kind kind, bool create) {
    if (!device || !*device || !name || !*name) return NULL;
    for (Output *o = outputs; o; o = o->next) {
        if (!strcmp(o->device, device) && !strcmp(o->name, name))
            return o->kind == kind ? o : NULL;
    }
    if (!create || input(device, name)) return NULL;
    Output *o = calloc(1, sizeof(*o));
    if (!o) return NULL;
    o->device = strdup(device);
    o->name = strdup(name);
    if (!o->device || !o->name) {
        free(o->device);
        free(o->name);
        free(o);
        return NULL;
    }
    o->kind = kind;
    o->next = outputs;
    outputs = o;
    return o;
}

static Output *lookup(const char *device, const char *name, Kind kind) {
    Input *i = input(device, name);
    if (!i) return output(device, name, kind, false);
    return i->source->kind == kind ? i->source : NULL;
}

static int connect_input(const char *device, const cJSON *item, unsigned order) {
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(item, "type");
    const cJSON *src = cJSON_GetObjectItemCaseSensitive(item, "source");
    const cJSON *low = cJSON_GetObjectItemCaseSensitive(item, "active_low");
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(item, "request_id");
    if (!cJSON_IsString(type) || !cJSON_IsString(src) || !item->string || !*item->string ||
        input(device, item->string)) return -1;
    Kind kind;
    if (!strcmp(type->valuestring, "level")) kind = LEVEL;
    else if (!strcmp(type->valuestring, "clock")) kind = CLOCK;
    else if (!strcmp(type->valuestring, "reset")) kind = RESET;
    else if (!strcmp(type->valuestring, "power")) kind = POWER;
    else if (!strcmp(type->valuestring, "event")) kind = EVENT;
    else if (!strcmp(type->valuestring, "dma")) kind = DMA;
    else return -1;

    if (low && (kind != LEVEL || !cJSON_IsBool(low))) return -1;
    if (id && (kind != DMA || !cJSON_IsNumber(id) ||
               !(id->valuedouble >= 0 && id->valuedouble <= UINT32_MAX) ||
               (uint32_t)id->valuedouble != id->valuedouble)) return -1;

    /* The host already checked names, endpoint ownership and graph cycles. */
    const char *dot = strchr(src->valuestring, '.');
    if (!dot || dot == src->valuestring || !dot[1] || strchr(dot + 1, '.')) return -1;
    char *provider = strndup(src->valuestring, dot - src->valuestring);
    if (!provider) return -1;
    Output *o = output(provider, dot + 1, kind, true);
    free(provider);
    if (!o) return -1;

    Input *i = calloc(1, sizeof(*i));
    if (!i) return -1;
    i->device = strdup(device);
    i->name = strdup(item->string);
    if (!i->device || !i->name) {
        free(i->device);
        free(i->name);
        free(i);
        return -1;
    }
    i->source = o;
    i->order = order;
    i->active_low = cJSON_IsTrue(low);
    i->request_id = id ? (uint32_t)id->valuedouble : 0;
    Input **pos = &inputs;
    while (*pos && (*pos)->order <= order) pos = &(*pos)->next;
    i->next = *pos;
    *pos = i;
    pos = &o->inputs;
    while (*pos && (*pos)->order <= order) pos = &(*pos)->sibling;
    i->sibling = *pos;
    *pos = i;
    return 0;
}

int vio_host_configure_v1(const char *device, const char *config_json, unsigned order) {
    if (!device || !*device || !order || !config_json || started) return -1;
    cJSON *config = cJSON_Parse(config_json);
    const cJSON *deps = cJSON_GetObjectItemCaseSensitive(config, "dependencies");
    const cJSON *adc = cJSON_GetObjectItemCaseSensitive(config, "adc");
    int result = -1;
    if (!cJSON_IsObject(config) || (deps && !cJSON_IsObject(deps))) goto done;
    const cJSON *item;
    cJSON_ArrayForEach(item, deps) {
        if (connect_input(device, item, order)) {
            VIO_ERROR("config", "%s.dependencies.%s: invalid input", device, item->string);
            goto done;
        }
    }
    result = vio_adc_configure(device, cJSON_GetObjectItemCaseSensitive(adc, "inputs"));
done:
    cJSON_Delete(config);
    return result;
}

/* An initial notification can itself drive a downstream output. During
 * startup those inputs are still inactive, so they see only the final state. */
static void notify(Input *i) {
    if (!i->active || !i->bound) return;
    Output *o = i->source;
    switch (o->kind) {
    case CLOCK: i->handler.clock(i->opaque, o->value, o->enabled); break;
    case POWER: i->handler.power(i->opaque, (VioPowerState)o->value); break;
    case RESET: i->handler.reset(i->opaque, o->value != 0); break;
    case LEVEL: i->handler.level(i->opaque, (o->value != 0) != i->active_low); break;
    case EVENT: case DMA: break;  /* never replay a pulse */
    }
}

int vio_host_start_v1(void) {
    if (started) return -1;
    for (Input *i = inputs; i; i = i->next) {
        Output *o = i->source;
        if (!i->bound) {
            VIO_ERROR("config", "%s.%s: no model registered this input", i->device, i->name);
            return -1;
        }
        if (!o->initialized && (o->kind == EVENT || o->kind == DMA)) {
            VIO_ERROR("config", "%s.%s: no model registered output %s.%s",
                      i->device, i->name, o->device, o->name);
            return -1;
        }
    }
    /* A persistent output may be initialized by an earlier callback. */
    for (Input *i = inputs; i; i = i->next) {
        Output *o = i->source;
        if (!o->initialized) {
            VIO_ERROR("config", "%s.%s: no initial state for %s.%s",
                      i->device, i->name, o->device, o->name);
            return -1;
        }
        i->active = true;
        o->delivering = true;
        notify(i);
        o->delivering = false;
    }
    started = true;
    return 0;
}

static int subscribe(const char *device, const char *name, Kind kind,
                     Handler handler, bool bound, void *opaque) {
    Input *i = input(device, name);
    if (!i || i->source->kind != kind || i->source->delivering ||
        i->source->replying || i->pending) return -1;
    i->handler = handler;
    i->bound = bound;
    i->opaque = opaque;
    if (i->active && bound) {
        i->source->delivering = true;
        notify(i);
        i->source->delivering = false;
    }
    return 0;
}

static int publish(Output *o, uint64_t value, bool enabled) {
    if (!o || o->delivering) return -1;
    if (o->initialized && o->value == value && o->enabled == enabled) return 0;
    o->initialized = true;
    o->value = value;
    o->enabled = enabled;
    o->delivering = true;
    for (Input *i = o->inputs; i; i = i->sibling) notify(i);
    o->delivering = false;
    return 0;
}

int api_clock_register(const char *device, const char *name, vio_clock_fn cb, void *opaque) {
    return subscribe(device, name, CLOCK, (Handler){.clock = cb}, cb != NULL, opaque);
}

int api_clock_set_frequency(const char *device, const char *name, uint64_t hz) {
    Output *o = output(device, name, CLOCK, true);
    return publish(o, hz, o && o->enabled);
}

int api_clock_enable(const char *device, const char *name) {
    Output *o = output(device, name, CLOCK, true);
    return publish(o, o ? o->value : 0, true);
}

int api_clock_disable(const char *device, const char *name) {
    Output *o = output(device, name, CLOCK, true);
    return publish(o, o ? o->value : 0, false);
}

uint64_t api_clock_get_frequency(const char *device, const char *name) {
    Output *o = lookup(device, name, CLOCK);
    return o ? o->value : 0;
}

bool api_clock_is_enabled(const char *device, const char *name) {
    Output *o = lookup(device, name, CLOCK);
    return o && o->enabled;
}

int api_reset_register(const char *device, const char *name, vio_reset_fn cb, void *opaque) {
    return subscribe(device, name, RESET, (Handler){.reset = cb}, cb != NULL, opaque);
}

int api_reset_assert(const char *device, const char *name) {
    return publish(output(device, name, RESET, true), true, false);
}

int api_reset_release(const char *device, const char *name) {
    return publish(output(device, name, RESET, true), false, false);
}

int api_power_register(const char *device, const char *name, vio_power_fn cb, void *opaque) {
    return subscribe(device, name, POWER, (Handler){.power = cb}, cb != NULL, opaque);
}

int api_power_set_state(const char *device, const char *name, VioPowerState state) {
    if (state < VIO_POWER_OFF || state > VIO_POWER_ON) return -1;
    return publish(output(device, name, POWER, true), state, false);
}

VioPowerState api_power_get_state(const char *device, const char *name) {
    Output *o = lookup(device, name, POWER);
    return o ? (VioPowerState)o->value : VIO_POWER_OFF;
}

int api_signal_register_input(const char *device, const char *name, vio_level_fn cb, void *opaque) {
    return subscribe(device, name, LEVEL, (Handler){.level = cb}, cb != NULL, opaque);
}

int api_signal_set_level(const char *device, const char *name, bool high) {
    return publish(output(device, name, LEVEL, true), high, false);
}

int api_event_register(const char *device, const char *name, vio_event_fn cb, void *opaque) {
    return subscribe(device, name, EVENT, (Handler){.event = cb}, cb != NULL, opaque);
}

int api_event_register_output(const char *device, const char *name) {
    if (started) return -1;
    Output *o = output(device, name, EVENT, true);
    if (!o || o->initialized) return -1;
    o->initialized = true;
    return 0;
}

int api_event_trigger(const char *device, const char *name) {
    Output *o = output(device, name, EVENT, false);
    if (!started || !o || o->delivering) return -1;
    o->delivering = true;
    int result = -1;
    for (Input *i = o->inputs; i; i = i->sibling) {
        if (!i->bound) continue;
        i->handler.event(i->opaque);
        result = 0;
    }
    o->delivering = false;
    return result;
}

int api_dma_register_request(const char *device, const char *name,
                             vio_dma_request_fn cb, void *opaque) {
    return subscribe(device, name, DMA, (Handler){.dma = cb}, cb != NULL, opaque);
}

int api_dma_register_source(const char *device, const char *name, uint32_t depth) {
    if (started || !depth) return -1;
    Output *o = output(device, name, DMA, true);
    if (!o || o->initialized) return -1;
    o->depth = depth;
    o->initialized = true;
    return 0;
}

int api_dma_register_write(const char *device, const char *name, vio_dma_write_fn cb, void *opaque) {
    Output *o = output(device, name, DMA, false);
    if (started || !o || !o->initialized || !cb || o->dma_write) return -1;
    o->dma_write = cb;
    o->write_opaque = opaque;
    return 0;
}

static bool awaiting_ack(const Output *o) {
    for (Input *i = o->inputs; i; i = i->sibling)
        if (i->pending) return true;
    return false;
}

bool api_dma_pending(const char *device, const char *name) {
    Output *o = output(device, name, DMA, false);
    return o && (o->count > 1 || awaiting_ack(o));
}

static void pop_request(Output *o) {
    Request *r = o->head;
    o->head = r->next;
    if (!o->head) o->tail = NULL;
    --o->count;
    free(r);
}

static void dispatch_requests(Output *o) {
    /* A handler can acknowledge synchronously. Never free the active
     * payload or recursively enter the next callback during fan-out. */
    o->delivering = true;
    while (o->head) {
        Request *r = o->head;
        for (Input *i = o->inputs; i; i = i->sibling) i->pending = i->bound;
        for (Input *i = o->inputs; i; i = i->sibling) {
            if (i->bound)
                i->handler.dma(i->opaque, i->request_id, r->address, r->len ? r->data : NULL, r->len);
        }
        if (awaiting_ack(o)) break;
        pop_request(o);
    }
    o->delivering = false;
}

static void complete(Input *i) {
    i->pending = false;
    Output *o = i->source;
    if (!o->delivering && !awaiting_ack(o)) {
        pop_request(o);
        dispatch_requests(o);
    }
}

int api_dma_ack(const char *device, const char *name) {
    Input *i = input(device, name);
    if (!i || !i->pending || i->source->replying) return -1;
    complete(i);
    return 0;
}

int api_dma_ack_data(const char *device, const char *name, const uint8_t *data, int len) {
    Input *i = input(device, name);
    if (!i || !i->pending || !data || len <= 0) return -1;
    Output *o = i->source;
    if (!o->dma_write || o->replying || o->head->replied) return -1;
    /* Pin this request even if the controller deferred its acknowledgement
     * until after the request callback returned. */
    o->replying = true;
    int rc = o->dma_write(o->write_opaque, o->head->address, data, len);
    o->replying = false;
    if (rc) return -1;
    o->head->replied = true;
    complete(i);
    return 0;
}

int api_dma_request_source(const char *device, const char *name, uint32_t address,
                           const uint8_t *data, int len) {
    Output *o = output(device, name, DMA, false);
    if (!started || !o || !o->initialized || o->delivering || o->replying ||
        len < 0 || (len && !data))
        return -1;
    if (o->count == o->depth) return 1;
    Input *i = o->inputs;
    while (i && !i->bound) i = i->sibling;
    if (!i) return -1;
    Request *r = malloc(sizeof(*r) + (size_t)len);
    if (!r) return -1;
    r->next = NULL;
    r->replied = false;
    r->address = address;
    r->len = len;
    if (len) memcpy(r->data, data, len);
    if (o->tail) o->tail->next = r;
    else o->head = r;
    o->tail = r;
    if (++o->count == 1) dispatch_requests(o);
    return 0;
}

/* Also release standalone registrations on dlclose. */
__attribute__((destructor))
void vio_host_finish_v1(void) {
    while (inputs) {
        Input *i = inputs;
        inputs = i->next;
        free(i->name);
        free(i->device);
        free(i);
    }
    while (outputs) {
        Output *o = outputs;
        outputs = o->next;
        while (o->head) pop_request(o);
        free(o->device);
        free(o->name);
        free(o);
    }
    vio_signals_clear();
    vio_dma_clear();
    vio_uart_clear();
    vio_adc_clear();
    started = false;
}
