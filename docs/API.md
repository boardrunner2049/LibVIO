# Using LibVIO

LibVIO connects emulated peripherals (device models) to the outside world
and to each other. This guide explains how the pieces fit together; for
every function's exact signature and behaviour, see
[`contract/api_reference.md`](../contract/api_reference.md).

## Who uses what

* A **device model** emulates one peripheral (a UART, an I2C controller, a
  DMA engine). It is a shared library the emulator loads. It calls LibVIO
  (`#include <vio/vio.h>`, link with `-lvio`) and the emulator's
  [host functions](../contract/host_api.md) (guest memory, interrupts,
  timers).
* A **slave model** emulates a chip on an SPI or I2C bus (a sensor, a flash
  chip). It is a separate shared library that implements
  [`<vio/slave.h>`](../include/vio/slave.h); the bus model's LibVIO bus
  loads it.
* The **host side** (scripts, terminals, the network) talks to models
  through pseudo-terminals, named pipes, files and TAP interfaces.

## Talking to the host

| Need | API |
|---|---|
| A serial line (UART TX/RX) | `api_pty_fd_gen`, `api_pty_write_req`, `api_pty_read_nonblock` |
| A byte stream from or to a script | `api_fifo_*` |
| Persistent storage (flash, EEPROM) | `api_file_*` |
| Ethernet frames | `api_tap_*` |
| Analog inputs | `api_adc_*` |

All reads are non-blocking, so models can poll them from MMIO callbacks or
timers without stalling the guest.

## Connecting models to each other

Models never call each other's code. They meet through LibVIO:

* **Signals**: a source sets a line's level with `api_signal_set`, the sink
  registered with `api_signal_register` gets a callback when it changes
  (e.g. GPIO pin → EXTI line).
* **DMA**: a DMA model registers per-stream handlers; a peripheral triggers
  them with `api_dma_request` or, with up to 8 bytes of data,
  `api_dma_request_data`.

Handlers are called immediately, in the caller's context, with the `opaque`
pointer given at registration. Their signatures must match exactly; never
cast a function pointer to make it fit.

### Named inputs and outputs

For connections declared by the platform, pass the device instance name
(`dev->name` in FastDyn) and a local name. A model never has to look up a
peer or parse a dependency table. The loader binds the names, and the
corresponding API gives the connection its hardware meaning. Keep numeric
signal and direct-stream calls for models that already use them.

| Domain | Publish | Receive |
| --- | --- | --- |
| Clock | `api_clock_set_frequency`, `api_clock_enable`, `api_clock_disable` | `api_clock_register` |
| Reset | `api_reset_assert`, `api_reset_release` | `api_reset_register` |
| Power | `api_power_set_state` | `api_power_register` |
| Pin | `api_signal_set_level` | `api_signal_register_input` |
| Event | `api_event_register_output`, `api_event_trigger` | `api_event_register` |
| DMA | `api_dma_register_source`, `api_dma_register_write`, `api_dma_request_source`, `api_dma_pending` | `api_dma_register_request`, `api_dma_ack`, `api_dma_ack_data` |

Each receiving model registers one callback per named input in init.
Check the return value. A nonzero registration result means the name or
type does not match the declared input. Multiple devices may subscribe to
the same output. The initial clock, reset, power and level callbacks run
after all models initialize, in provider-first order. A provider sets its
initial state in init or derives it from these callbacks. Repeated states
are suppressed. Register event and DMA outputs in init. Startup checks the
publisher name and type without emitting a pulse. Events have no initial
callback and fire on every trigger.
Dispatch is synchronous on the model thread. A callback can drive another
output. A recursive write to the output currently being delivered fails.

For example, an enabled UART can recompute its baud rate in a clock
callback. This example assumes a plain integer divisor that the UART model
updates when firmware changes its settings.

```c
typedef struct {
    const char *name;
    uint64_t input_hz;
    uint32_t divisor;
} Uart;

static void update_rate(Uart *u) {
    uint32_t rate = u->divisor ? u->input_hz / u->divisor : 0;
    api_uart_set_baudrate(u->name, rate);
}

static void clock_changed(void *opaque, uint64_t hz, bool enabled) {
    Uart *u = opaque;
    u->input_hz = enabled ? hz : 0;
    update_rate(u);
}

/* In the model's init, after allocating u and storing dev->name */
/* if (api_clock_register(u->name, "kernel", clock_changed, u)) return NULL; */
```

`api_clock_get_frequency` returns nominal Hz even with the gate closed.
`api_clock_is_enabled` reports the gate. `api_uart_get_baudrate` reports
the last rate for that UART, with zero for a stopped or unknown port.
The baud setting neither changes PTY termios nor schedules byte delivery.
Set LIBVIO_PTY_DIR to an existing absolute directory before launching the
host to isolate serial endpoints per run. The default directory is /tmp.
Pass the device name to api_pty_fd_gen. For older models that omit it,
LIBVIO_PTY_DEFAULT selects a name and defaults to usart1.

A level publisher uses the physical pin value. With `active_low=true`, the
receiver gets true when the pin is low. A receiver controlling an active-low
SPI chip select can call `api_spi_set_cs(bus, index, active ? 0 : 1)`.
The controller chooses the index.

### ADC samples and DMA request lines

`api_adc_sample(dev->name, unit, channel, bits)` advances the configured
device input once. Assign the result to the data register on conversion and use
the same result when requesting DMA. A register read should return the
latched result. In addition to the existing callback, each unit/channel
can select a fixed value, a ramp, a sine, a seeded pseudorandom input or a
repeating sequence. The generator advances by conversion count. Input
values are right-aligned counts, saturated at the chosen resolution.
Named inputs are sparse, with unsigned 32-bit unit and channel identifiers
local to the device. Missing inputs return zero, including internal channels.
The numeric registry used by `api_adc_bind_input`, `api_adc_set_generator`
and `api_adc_get_sample_bits` is separate. `api_adc_get_sample` also
returns zero when unbound. `api_adc_default_sample` always returns zero.
To reproduce an internal reference, configure a fixed generator with the
appropriate count for the board's reference voltage and resolution.

For a source-routed transfer the producer declares its queue depth with
`api_dma_register_source(dev->name, output, depth)`. A depth of one models
a single outstanding request. Each request supplies a 32-bit peripheral
address and an optional payload in guest order. The receiver uses the configured
request ID and the guest's programmed routing, performs any guest memory
access through the host API, and acknowledges its own named input. LibVIO
retains a copy until all receivers acknowledge it. Queued requests advance
in order. Acknowledging the last pending input can synchronously deliver the
next request. A full queue returns 1 without changing any stored data.
Legacy direct-stream requests accept nonnegative controller and stream IDs.
Registration is per pair. Passing NULL unregisters just that handler. Only
these direct requests have an eight-byte limit (VIO_DMA_DIRECT_MAX_BYTES). Their
`memory.log` records requests and cannot establish which bytes reached RAM.

For peripheral-to-memory transfers, copy the provided payload into guest
RAM and call `api_dma_ack`. For a memory-to-peripheral transfer back to the
requesting register, register `api_dma_register_write(dev->name, output,
callback, state)` after declaring the source in the peripheral's init
function. The DMA model selects the direction from the guest's stream
configuration. After reading guest RAM and preparing its stream state, it
calls `api_dma_ack_data(dev->name, input, bytes, length)`. The registered
callback receives the original peripheral register address and the data
in guest byte order. It applies the write directly to the requesting
instance. This avoids a nested MMIO access through the emulator.

Return 0 to accept the write. A rejection leaves the request pending.
Only one recipient may supply data for a request. Other recipients
acknowledge normally. Avoid recursively raising or acknowledging a request
on this same line from the write callback. Keep any streamed data required
after the callback in the device instance. For a trigger that drives an
unrelated destination, model the separate data path explicitly.

## SPI and I2C buses

A bus controller model creates its bus from the JSON config of its device
and keeps the pointer:

```c
typedef struct {
    I2CBus *bus;
    /* register state ... */
} I2cState;

void *my_i2c_init(const char *name, const char *config_json) {
    I2cState *s = calloc(1, sizeof(*s));
    s->bus = vio_i2c_bus_init(config_json);
    if (!s->bus) {          /* the reason has been logged */
        free(s);
        return NULL;
    }
    return s;
}
```

The config lists the slaves:

```json
{"slaves": [
    {"device": "bme280", "address": "0x76", "device_scroll": "build/bme280.so",
     "config": {"chip_id": 96}}
]}
```

Every slave needs `device` (its name), `device_scroll` (the slave model's
`.so`), and `cs_id` (SPI) or `address` (I2C; addresses above `0x7F` are
10-bit). `config` is passed to the slave. Mistakes are reported with their
location, e.g. `slaves[1].cs_id: duplicate chip select 0 (also used by
slaves[0])`, and the bus is not created.

The model then drives the bus from its register callbacks:
`api_i2c_start_transfer` / `_10bit`, `api_i2c_send`, `api_i2c_recv` and
`api_i2c_end_transfer` for I2C; `api_spi_set_cs` and `api_spi_transfer` for
SPI.

## Writing a slave model

```c
#include <vio/slave.h>
#include <stdlib.h>

const int vio_slave_abi = VIO_SLAVE_ABI_VERSION;

typedef struct { uint8_t reg, regs[256]; int have_reg; } Bme280;

void *vio_i2c_slave_init(const char *name, const char *config_json) {
    (void)name; (void)config_json;          /* parse settings here if any */
    Bme280 *s = calloc(1, sizeof(*s));
    if (s) s->regs[0xD0] = 0x60;            /* chip ID */
    return s;
}

int vio_i2c_slave_event(void *ctx, enum i2c_event event) {
    if (event == I2C_START_SEND) ((Bme280 *)ctx)->have_reg = 0;
    return 0;                               /* ACK */
}

int vio_i2c_slave_send(void *ctx, uint8_t data) {
    Bme280 *s = ctx;
    if (!s->have_reg) { s->reg = data; s->have_reg = 1; }
    else s->regs[s->reg++] = data;
    return 0;
}

uint8_t vio_i2c_slave_recv(void *ctx) {
    Bme280 *s = ctx;
    return s->regs[s->reg++];
}

void vio_slave_free(void *ctx) { free(ctx); }
```

Because all state lives in `ctx`, the same `.so` can be attached several
times (two sensors at different addresses, or on two buses).

## Logging

LibVIO reports problems on stderr as `vio.<subsystem>|LEVEL|  message`. An
emulator can route them into its own log with `vio_set_logger` and filter
them with `vio_set_log_level`.

## The model contract

`contract/` describes the functions a device model can call, for tools that
write device models, for example to put into an LLM prompt. How to write a
model (rules, examples, prompts) is up to those tools.

* `api_reference.md`: every public LibVIO function, generated from the
  header comments by `scripts/gen_api_reference.py` (a test fails when it
  is out of date). Each header's section starts with `<!-- for: model -->`,
  `<!-- for: slave -->` or `<!-- for: host -->`: whether device models,
  slave models or the emulator loading them use it, so a tool can give a
  prompt only the sections it needs. The text before the first section
  applies to all; a new header needs its audience in the script
* `api_summary.md`: the same text with one line per function, the form
  tools put into prompts (same sections and audience tags)
* `host_api.md`: the emulator's host functions models may call, one line
  per function; text between the HTML comments `<!-- vio -->` and
  `<!-- /vio -->` applies only when LibVIO is available, so a tool that
  writes models without it (e.g. an ablation) drops that text, markers
  included
* `VERSION`: the contract version, to record with each generated model

It is installed to `share/vio/contract/`; find it with
`pkg-config --variable=contractdir vio`, or `VIO_CONTRACT_DIR` after
`find_package(vio)` in CMake.

## Documenting the API

The header comments are the API documentation: `scripts/gen_api_reference.py`
turns them into `contract/api_reference.md` and `contract/api_summary.md`,
which tools put into LLM prompts. Keep them in this form, so the generated
files stay correct and read the same everywhere.

**Structure** (the generator relies on it):

* The first `/** ... */` comment in a header, followed by a blank line,
  introduces the header: one or two sentences on what it is for, with an
  example use ("Serial ports as host pseudo-terminals, e.g. for a UART's TX
  and RX lines.").
* Every public declaration has a `/** ... */` comment directly above it,
  with no blank line in between. A declaration without one is internal and
  is left out of the contract.
* A macro that callers use like a function adds `@signature <declaration>`
  as the last line of its comment; the contract shows that declaration
  instead of the macro.
* A new header needs a section title and an audience (`model`, `slave` or
  `host`) in `HEADERS` in the script, which refuses to run without them.
* Run `scripts/gen_api_reference.py` after changing a comment; the
  `api_reference_up_to_date` test fails until you do.

**Wording:**

* A function you call starts with what it does, in the imperative: "Write
  one byte to the pseudo-terminal.", "Return the file's size in bytes."
* A function or callback type that a model *implements* (handlers, the
  slave functions) starts with "Called": "Called with the new `level` of
  line `signal_id`.", "Called when the bus is freed, to release `ctx`."
* A type or constant is described with a noun phrase: "An SPI bus.",
  "Number of signal lines".
* Name parameters in backticks when their meaning is not obvious from their
  name and type; `fd`, `bus` and `ctx` need no explanation.
* Always state the return value and how errors are reported: "Returns the
  file descriptor, or -1 on error." A variant may say "Like `x()`, but ..."
  and give only the difference.
* Refer to other functions as `` `name()` ``, in backticks.
* Describe only what a caller needs: blocking or not, limits, who owns what.
  Leave out how it is implemented.
* Wrap at 80 columns, with ` * ` at the start of each line (an example that
  cannot be broken, such as a JSON config, may be longer).

```c
/**
 * Read one byte into `*buff` without blocking. Returns 1 if a byte was read,
 * 0 if none is available, -1 on error.
 */
int api_pty_read_nonblock(int fd, uint8_t *buff);

/** Called with the new `level` (true = high) of line `signal_id`. */
typedef void (*signal_handler_t)(void *opaque, int signal_id, bool level);
```
