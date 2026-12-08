# lib_xua C rewrite: architecture

This branch (`feature/c_rewrite`) replaces the XC implementation of lib_xua
with C built on lib_xcore. Existing applications that configure lib_xua
through `xua_conf.h` build unchanged; new applications can instead pass a
configuration struct and call the C tasks directly.

## Threads and data flow

```
 USB tile                                                    Audio tile
 ────────────────────────────────────────────────────────    ─────────────────────
 XUD_Main ── EP0 ──► xua_ep0_task ── stream ctl ──┐
          ── audio OUT/IN, feedback, SOF ──► xua_buffer_task      xua_audiohub_task
                                    ┌──────────────┴───────────┐  (I2S/TDM, or any
                                    │ USB half      decouple half│   other client)
                                    │  OUT ─► [OUT FIFO] ─► frames ─┼──► xua_audio_exchange()
                                    │  IN  ◄─ [IN  FIFO] ◄─ frames ─┼──◄
                                    └──────────────────────────────┘
```

* **xua_buffer_task** (`src/buffer/xua_buffer.c`) owns the audio streaming
  endpoints. It is two small event-driven state machines ("halves"):
  * the *USB half* is the only code that touches XUD. It writes host packets
    straight into the OUT FIFO (zero copy), sends IN packets straight out of
    the IN FIFO, runs the feedback calculation on SOF and receives stream
    control from Endpoint 0;
  * the *decouple half* serves the audio client one sample frame at a time,
    unpacking OUT packets and packing IN packets, and delivers control events
    (rate change, stream start/stop, DFU) to the client.

  The halves share only the two FIFOs and one published "speed" word;
  commands travel as messages. By default each half has its own thread. With
  `usb.single_thread_buffer` (or `-DXUA_BUFFER_SINGLE_THREAD=1`) both run in
  one thread ("lite" mode), saving a thread for low channel count / low rate
  designs. On the XK-EVK-XU316 (2 in / 2 out) lite mode is clean up to
  96 kHz; at 176.4/192 kHz it misses I2S deadlines (the audio hub detects
  this and re-aligns the bus, so audio glitches but recovers).

  There are no interrupts, no shared-flag polling and no `#if`s in the data
  path: everything that varies is in `xua_config_t`.

## No globals

The C tasks keep no global or static mutable state, so they are re-entrant
and several instances can run side by side (e.g. two audio functions):

* per-thread state lives on the stack of the (never returning) task;
* values shared between threads are `volatile` members of a caller-owned
  instance struct (`xua_buffer_mem_t::status`), each a single word written
  by exactly one thread; the FIFOs publish one word per side;
* information that crosses tasks travels in messages - e.g. the USB bus
  speed is part of the stream start command rather than a global read by
  the buffer.

Only the legacy define-driven glue (`src/legacy`) keeps file-scope state
(one configuration per tile, the buffer memory and volume tables used by
the stock `main.xc`). lib_dfu's mode state and the weak user hooks
(`UserHostActive()` etc.) are outside this scheme.

* **FIFOs** (`src/fifo/xua_pkt_fifo.c`) are lock-free single-producer /
  single-consumer packet queues. Each side publishes exactly one word. Packets
  never wrap, so XUD can read/write them in place.

* **Streams** (`src/stream/xua_stream.c`) turn packets into frames:
  prefill/underflow, malformed packets, 2/3/4-byte subslots, and IN packet
  sizing from the measured rate.

* **Feedback** (`src/clocking/xua_feedback.c`) computes the asynchronous
  feedback value either by counting MCLK on the USB tile
  (`XUA_FEEDBACK_MCLK_COUNT`) or by timing the audio client's frame exchanges
  against the 100 MHz reference clock (`XUA_FEEDBACK_FRAME_TIMING`, default).
  Frame timing needs no MCLK wiring to the USB tile and works with any audio
  client. Implausible measurements (> 1% from nominal) are rejected.

## Generic audio client API

`api/xua_audio_if.h`. Anything that runs at the sample rate can replace the
I2S audio hub:

```c
int32_t from_host[N_OUT], to_host[N_IN];
xua_audio_event_t evt;

for (;;) {
    wait_for_next_sample_period();
    if (!xua_audio_exchange(c_audio, to_host, N_IN, from_host, N_OUT, &evt)) {
        if (evt.type == XUA_AUDIO_EVT_SAMPLE_RATE) reconfigure_clocks(evt.arg0);
        xua_audio_event_done(c_audio);     /* tell USB we are ready again */
        continue;
    }
    process(from_host, to_host);
}
```

A split-phase form (`xua_audio_request` / `_receive` / `_send`) lets a
client do work between receiving and sending in the same frame (this is how
the audio hub runs `UserBufferManagement()`).

## Configuration

`api/xua_config.h` – `xua_config_t` holds every run-time switch (channel
counts, buffering, sync mode and feedback source, sample rates and MCLKs,
I2S format, hardware callbacks). Callbacks are tagged with `fptrgroup`
attributes so stack usage stays computable.

`src/legacy/xua_config_from_defines.c` is the *only* place the C code reads
the historical `xua_conf.h` defines. Applications can adjust the result by
implementing `xua_user_config(xua_config_t *)`.

## USB device, descriptors and Endpoint 0

Descriptors are built at run time instead of being declared as large static
structures full of `#if`s.

* `api/xua_usb_desc.h` – a small builder: append fields, patch lengths, and
  allocate interface numbers, endpoint addresses and string indices.
* `api/xua_usb_device.h` – a device is a **list of functions**. Each
  `xua_usb_function_t` provides `describe()` (append its descriptors) and
  `request()` (handle control requests for its interfaces/entities). A
  function may declare a WinUSB GUID; BOS and MS OS 2.0 descriptors are then
  generated automatically.
* `api/xua_uac2_function.h`, `api/xua_uac1_function.h`,
  `api/xua_dfu_function.h` – the UAC2 and UAC1 audio functions and DFU. The
  two audio classes share stream/rate/volume handling
  (`api/xua_uac_common.h`) and differ only in descriptors and request
  encoding.
* `api/xua_ep0.h` – `xua_ep0_task()` presents the run-time device (or an
  optional different device at full-speed, e.g. UAC2 with a UAC1 fallback,
  or the DFU-mode device), offers each request to its functions,
  then BOS/MS OS, then lib_xud's standard request handler. Helpers such as
  `xua_ep0_get_data()`, `xua_ep0_send()` and `xua_ep0_ack()` keep handlers
  short.

A composite device is formed by adding a function:

```c
static xua_usb_function_t *const fns[] = { &audio.fn, &dfu.fn, &my_vendor_fn };
```

The host unit tests build the XK-EVK-XU316 2AMi2o2 (UAC2) and 1AMi2o2 (UAC1)
configurations and compare them field by field with the descriptors read
from the original XC firmware; they are identical.

## Top level

`src/core/main.xc` is now topology only (which task runs on which tile, and
the channels between them) because multi-tile `par` must be written in XC.
Applications wanting a different topology define `EXCLUDE_USB_AUDIO_MAIN`
and call the C tasks themselves.

## I2S robustness

The audio hub checks the frame clock port timestamp every frame. If it was
late (e.g. while handling a control event) the buffered ports will have
underrun and restarted on different bit clock edges, misaligning data and
frame clock. It therefore clears and re-aligns all ports with timed outputs
after any event and on any detected slip. Build with `-DXUA_DEBUG_STATS=1`
to print slip and FIFO under/overflow counts over xSCOPE at each stream
event.

## Tests

`tests/host_unit_tests` – plain C, built with the host compiler under
ASan/UBSan (`make -C tests/host_unit_tests`): FIFO (including a two-thread
SPSC soak), stream framing, feedback (MCLK and frame timing, jitter,
rejection), volume maths, descriptors.

`tests/hw_smoke/run_smoke.sh [card] [chans] [--loopback]` – plays and records
on real hardware at every rate and format, checks the volume controls and the
host's view of the feedback, and with an analog loopback measures THD+N
(XK-EVK-XU316: about -71 dB at every rate).

## Not (yet) carried over

These give a build error if enabled: mixer, MIDI, HID, S/PDIF, ADAT, PDM
microphones, DSD, synchronous/adaptive modes, `AUD_TO_USB_RATIO`,
16-bit I2S slots, `XUA_USB_EN=0`, configurations without both IN and OUT
channels, user vendor request hooks (add a function instead).
