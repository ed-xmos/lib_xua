// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_audiohub.c
 * @brief I2S/TDM audio hub - a client of the generic xua_audio_if protocol.
 *
 * Structure:
 *   xua_audiohub_task()
 *     └─ forever: wait for streaming (optionally, low power)
 *          └─ run_rate(): configure clocks/ports for the current rate
 *               └─ run_i2s(): one iteration per sample frame until an event
 *
 * All samples are left-justified int32. I2S/TDM slots are 32 bits wide.
 */
#include <string.h>
#include <xcore/port.h>
#include <xcore/clock.h>
#include <xcore/hwtimer.h>
#include <xcore/chanend.h>
#include <xcore/assert.h>

#include "xua_audiohub.h"
#include "xua_audio_if.h"
#include "xua_stream_ctl.h"

#if defined(__XS3A__)
#include "sw_pll.h"
#endif

#define MAX_CHANS   (64)

#ifndef XUA_DEBUG_STATS
#define XUA_DEBUG_STATS     (0)
#endif
#if XUA_DEBUG_STATS
#include <stdio.h>
#endif

typedef struct
{
    const xua_config_t *cfg;
    const xua_i2s_resources_t *res;
    chanend_t c;

    unsigned slots;             /* Slots per frame (2 for I2S) */
    unsigned n_dac_lines;
    unsigned n_adc_lines;
    unsigned n_from_usb;        /* usb.chans_out */
    unsigned n_to_usb;          /* usb.chans_in */

    uint32_t rate;
    uint32_t mclk;
    unsigned dac_res;
    bool     streaming;         /* At least one USB stream active */
    bool     dfu;               /* Audio permanently stopped for DFU */

    uint32_t slips;             /* Frames where the bus timing slipped (we were late) */
#if XUA_DEBUG_STATS
    int32_t  dbg_prev[2];       /* Last two samples of channel 0 sent to the DAC */
    uint32_t dbg_jumps;         /* Discontinuities in channel 0 */
    uint32_t dbg_frames;
    int32_t  dbg_max;
    int32_t  dbg_first[8];      /* First frames of each run, for inspection */
#endif

    int32_t from_usb[MAX_CHANS];
    int32_t to_usb[2][MAX_CHANS];   /* ADC data is double buffered (port latency) */
} hub_t;

/* ---------------------------------------------------------------- helpers */

static inline uint32_t bitrev(uint32_t x)
{
    uint32_t r;
    __asm__("bitrev %0, %1" : "=r"(r) : "r"(x));
    return r;
}

static inline uint32_t port_timestamp(port_t p)
{
    uint32_t ts;
    __asm__ volatile("getts %0, res[%1]" : "=r"(ts) : "r"(p));
    return ts;
}

static inline void call_hook(XUA_HW_HOOK void (*fn)(void))
{
    if (fn)
    {
        fn();
    }
}

static void user_bm_init(const hub_t *h)
{
    if (h->cfg->user_buffer_management_init)
    {
        h->cfg->user_buffer_management_init(h->rate);
    }
}

/* ---------------------------------------------------------------- events */

/* Apply an event from the USB side. Returns true if audio must restart. */
static bool handle_event(hub_t *h, const xua_audio_event_t *evt)
{
#if XUA_DEBUG_STATS
    /* Only print when streaming stops: xSCOPE printf blocks and would disturb a start */
    if (evt->type == XUA_AUDIO_EVT_STREAM_STOP)
    printf("xua_audiohub: %lu I2S timing slips at %lu Hz, ch0 jumps %lu in %lu frames, peak %08lx, first %08lx %08lx %08lx %08lx\n",
           h->slips, h->rate, h->dbg_jumps, h->dbg_frames, h->dbg_max,
           h->dbg_first[0], h->dbg_first[1], h->dbg_first[2], h->dbg_first[3]);
    h->dbg_jumps = 0;
    h->dbg_frames = 0;
    h->dbg_max = 0;
#endif
    h->slips = 0;
    switch (evt->type)
    {
        case XUA_AUDIO_EVT_SAMPLE_RATE:
            h->rate = evt->arg0;
            return true;

        case XUA_AUDIO_EVT_STREAM_START:
            h->dac_res = evt->arg1;
            h->streaming = true;
            return h->cfg->i2s.low_power_idle;

        case XUA_AUDIO_EVT_STREAM_STOP:
            h->streaming = false;
            return h->cfg->i2s.low_power_idle;

        case XUA_AUDIO_EVT_DFU:
            h->dfu = true;
            return true;

        default:
            return false;
    }
}

/* Exchange frames at a slow fixed rate without any I/O: used while idle
 * (low power, DFU) so that USB control requests still complete.
 * Returns once an event requires audio to restart. */
static void run_idle(hub_t *h, uint32_t poll_hz)
{
    const uint32_t period = XS1_TIMER_HZ / poll_hz;
    hwtimer_t t = hwtimer_alloc();
    uint32_t next = hwtimer_get_time(t);
    xua_audio_event_t evt;

    memset(h->to_usb, 0, sizeof(h->to_usb));
    for (;;)
    {
        if (!xua_audio_exchange(h->c, h->to_usb[0], h->n_to_usb, h->from_usb, h->n_from_usb, &evt))
        {
            const bool restart = handle_event(h, &evt);
            xua_audio_event_done(h->c);
            if (restart && !h->dfu)
            {
                break;
            }
        }
        next += period;
        hwtimer_wait_until(t, next);
    }
    hwtimer_free(t);
}

/* ---------------------------------------------------------------- ports */

static void ports_enable(const hub_t *h)
{
    const xua_i2s_resources_t *r = h->res;
    const bool master = h->cfg->i2s.master;

    if (master)
    {
        port_enable(r->p_mclk);
    }
    port_start_buffered(r->p_bclk, 32);
    port_start_buffered(r->p_lrclk, 32);
    for (unsigned i = 0; i < h->n_dac_lines; i++)
    {
        port_start_buffered(r->p_dac[i], 32);
    }
    for (unsigned i = 0; i < h->n_adc_lines; i++)
    {
        port_start_buffered(r->p_adc[i], 32);
    }
    clock_enable(r->clk_bclk);

#if defined(__XS3A__)
    if (master)
    {
        /* Increase drive strength of clock outputs to 8mA */
        port_write_control_word(r->p_bclk, 0x200006);
        port_write_control_word(r->p_lrclk, 0x200006);
    }
#endif
}

/* Clock the bus for the current rate. @p divide is MCLK / BCLK. */
static void ports_configure(const hub_t *h, unsigned divide)
{
    const xua_i2s_resources_t *r = h->res;
    const xclock_t clk = r->clk_bclk;

    /* Note: blocks until the clock source is low. */
    clock_stop(clk);

    port_clear_buffer(r->p_lrclk);
    port_clear_buffer(r->p_bclk);
    for (unsigned i = 0; i < h->n_dac_lines; i++)
    {
        port_clear_buffer(r->p_dac[i]);
    }
    for (unsigned i = 0; i < h->n_adc_lines; i++)
    {
        port_clear_buffer(r->p_adc[i]);
    }

    if (h->cfg->i2s.master)
    {
        /* BCLK = MCLK / divide, driven out of p_bclk */
        clock_set_source_port(clk, r->p_mclk);
        clock_set_divide(clk, divide / 2);
        port_set_clock(r->p_bclk, clk);
        port_set_out_clock(r->p_bclk);
        port_set_clock(r->p_lrclk, clk);
    }
    else
    {
        /* Clock from the external BCLK */
        clock_set_source_port(clk, r->p_bclk);
        port_set_clock(r->p_lrclk, clk);
    }

    for (unsigned i = 0; i < h->n_dac_lines; i++)
    {
        port_set_clock(r->p_dac[i], clk);
    }
    for (unsigned i = 0; i < h->n_adc_lines; i++)
    {
        port_set_clock(r->p_adc[i], clk);
        if (h->cfg->i2s.format == XUA_PCM_TDM)
        {
            /* Sample on the falling edge for extra timing margin at high BCLK rates */
            port_set_sample_falling_edge(r->p_adc[i]);
        }
    }

    clock_start(clk);
}

/* Frame clock value for slot @p slot */
static inline uint32_t lrclk_word(const hub_t *h, unsigned slot)
{
    if (h->cfg->i2s.format == XUA_PCM_TDM)
    {
        return (slot == h->slots - 1) ? 0x80000000 : 0;  /* One bit pulse before slot 0 */
    }
    return (slot == 0) ? 0x80000000 : 0x7fffffff;       /* I2S: one bit delayed LR */
}

/* Discard anything queued in the frame clock and data ports */
static void ports_clear(const hub_t *h)
{
    const xua_i2s_resources_t *r = h->res;
    port_clear_buffer(r->p_lrclk);
    for (unsigned i = 0; i < h->n_dac_lines; i++)
    {
        port_clear_buffer(r->p_dac[i]);
    }
    for (unsigned i = 0; i < h->n_adc_lines; i++)
    {
        port_clear_buffer(r->p_adc[i]);
    }
}

/* Align data and frame clock ports to a common start time. Every port's
 * next word starts on the same bit clock edge, so frames are aligned no
 * matter what state the ports were left in. */
static void ports_sync_master(const hub_t *h)
{
    const xua_i2s_resources_t *r = h->res;

    ports_clear(h);
    port_out(r->p_lrclk, 0);
    const uint32_t t0 = port_timestamp(r->p_lrclk) + 100;

    for (unsigned i = 0; i < h->n_dac_lines; i++)
    {
        port_out_at_time(r->p_dac[i], t0, 0);
    }
    port_out_at_time(r->p_lrclk, t0, (h->cfg->i2s.format == XUA_PCM_TDM) ? 0x80000000 : 0x7fffffff);
    for (unsigned i = 0; i < h->n_adc_lines; i++)
    {
        port_set_trigger_time(r->p_adc[i], t0 - 1);
    }
}

static void ports_sync_slave(const hub_t *h)
{
    const xua_i2s_resources_t *r = h->res;

    ports_clear(h);
    /* Find a frame boundary: LRCLK 0 (I2S left) or rising edge (TDM) */
    (void)port_in_when_pinseq(r->p_lrclk, PORT_UNBUFFERED, 0);
    (void)port_in_when_pinseq(r->p_lrclk, PORT_UNBUFFERED, 1);
    (void)port_in_when_pinseq(r->p_lrclk, PORT_UNBUFFERED, 0);
    (void)port_in_when_pinseq(r->p_lrclk, PORT_UNBUFFERED, 1);
    if (h->cfg->i2s.format == XUA_PCM_TDM)
    {
        (void)port_in_when_pinseq(r->p_lrclk, PORT_UNBUFFERED, 0);
        (void)port_in_when_pinseq(r->p_lrclk, PORT_UNBUFFERED, 1);
    }
    else
    {
        (void)port_in_when_pinseq(r->p_lrclk, PORT_UNBUFFERED, 0);
    }
    const uint32_t t0 = port_timestamp(r->p_lrclk) + (h->slots * 32) - 32 + 1;

    for (unsigned i = 0; i < h->n_dac_lines; i++)
    {
        port_out_at_time(r->p_dac[i], t0, 0);
    }
    for (unsigned i = 0; i < h->n_adc_lines; i++)
    {
        port_set_trigger_time(r->p_adc[i], t0 - 1);
    }
    port_set_trigger_time(r->p_lrclk, t0 - 1);
}

/* Slave: check the incoming frame clock is where we expect it */
static inline bool lrclk_in_sync(const hub_t *h, unsigned slot)
{
    const uint32_t v = port_in(h->res->p_lrclk);
    if (h->cfg->i2s.format == XUA_PCM_TDM)
    {
        return (slot != 1) || ((v & 0xc0000000) == 0x80000000);
    }
    return v == ((slot == 0) ? 0x80000000 : 0x7fffffff);
}

/* ---------------------------------------------------------------- main loop */

/* Clock the bus at the current rate, exchanging samples, until an event
 * requires a restart. */
static void run_i2s(hub_t *h)
{
    const xua_i2s_resources_t *r = h->res;
    const unsigned slots = h->slots;
    const unsigned mask = slots - 1;
    const bool master = h->cfg->i2s.master;
    XUA_UBM_HOOK void (*const ubm)(unsigned *, unsigned *) = h->cfg->user_buffer_management;
    xua_audio_event_t evt;
    unsigned cur = 0;   /* to_usb buffer being filled for the current frame */

    memset(h->to_usb, 0, sizeof(h->to_usb));
    user_bm_init(h);

    /* Prime the first frame before the bus starts */
    if (!xua_audio_exchange(h->c, h->to_usb[cur], h->n_to_usb, h->from_usb, h->n_from_usb, &evt))
    {
        if (handle_event(h, &evt))
        {
            xua_audio_event_done(h->c);
            return;
        }
        xua_audio_event_done(h->c);
    }

    for (;;)    /* Re-align after any event or timing slip (and slave sync errors) */
    {
        if (master)
        {
            ports_sync_master(h);
        }
        else
        {
            ports_sync_slave(h);
        }

        bool in_sync = true;
        bool first_frame = true;
        uint16_t last_ts = 0;
        while (in_sync)
        {
            for (unsigned slot = 0; slot < slots; slot++)
            {
                /* ADC data lags the DAC by two slots: route it to the right frame */
                const unsigned ch = (slot - 2) & mask;
                const unsigned buf = (slot >= 2) ? !cur : cur;
                for (unsigned l = 0; l < h->n_adc_lines; l++)
                {
                    h->to_usb[buf][ch + l * slots] = (int32_t)bitrev(port_in(r->p_adc[l]));
                }

                if (master)
                {
                    port_out(r->p_lrclk, lrclk_word(h, slot));
                    if (slot == 0)
                    {
                        /* One frame of bit clocks between frame starts, or we were late */
                        const uint16_t ts = (uint16_t)port_timestamp(r->p_lrclk);
                        if (!first_frame && (uint16_t)(ts - last_ts) != (uint16_t)(32 * slots))
                        {
                            /* We were late and the ports underran: each port restarts on
                             * its own clock edge, misaligning the frame. Re-align now. */
                            h->slips++;
                            in_sync = false;
                        }
                        last_ts = ts;
                        first_frame = false;
                    }
                }
                else
                {
                    in_sync &= lrclk_in_sync(h, slot);
                }

                for (unsigned l = 0; l < h->n_dac_lines; l++)
                {
                    port_out(r->p_dac[l], bitrev((uint32_t)h->from_usb[slot + l * slots]));
                }
            }

            /* End of frame: swap samples with USB */
            xua_audio_request(h->c);
            if (!xua_audio_receive(h->c, h->from_usb, h->n_from_usb, &evt))
            {
                if (handle_event(h, &evt))
                {
                    /* Leave clocks low so the clock block can be stopped */
                    if (master)
                    {
                        port_out(r->p_lrclk, 0);
                        port_out(r->p_bclk, 0);
                    }
                    xua_audio_event_done(h->c);
                    return;
                }
                xua_audio_event_done(h->c);
                in_sync = false;    /* Handling the event made us late: re-align the bus */
                continue;
            }
            if (ubm)
            {
                ubm((unsigned *)h->from_usb, (unsigned *)h->to_usb[cur]);
            }
#if XUA_DEBUG_STATS
            {
                /* Second difference of a sine tone is small; a jump means corrupt data */
                const int64_t d2 = (int64_t)h->from_usb[0] - 2 * (int64_t)h->dbg_prev[0] + h->dbg_prev[1];
                if (h->from_usb[0] != 0 && h->dbg_prev[1] != 0 && (d2 > 50000000 || d2 < -50000000))
                {
                    h->dbg_jumps++;
                }
                if (h->dbg_frames < 4) h->dbg_first[h->dbg_frames] = h->from_usb[0];
                if (h->from_usb[0] > h->dbg_max) h->dbg_max = h->from_usb[0];
                h->dbg_frames++;
                h->dbg_prev[1] = h->dbg_prev[0];
                h->dbg_prev[0] = h->from_usb[0];
            }
#endif
            xua_audio_send(h->c, h->to_usb[cur], h->n_to_usb);
            cur = !cur;
        }
    }
}

/* Configure clocks and hardware for h->rate, then run until restart */
static void run_rate(hub_t *h)
{
    const xua_config_t *cfg = h->cfg;
    const unsigned bits_per_frame = 32 * h->slots;

    h->mclk = xua_config_mclk_for_rate(cfg, h->rate);
    const unsigned divide = h->mclk / (h->rate * bits_per_frame);

    if (cfg->i2s.master)
    {
        xassert(divide > 0 && "BCLK rate unachievable");
        xassert((h->mclk % (h->rate * bits_per_frame)) == 0 && "MCLK not an integer multiple of BCLK");
        xassert((divide == 1 || (divide & 1) == 0) && "Odd MCLK/BCLK divide");
    }

    ports_configure(h, divide);

    call_hook(cfg->hw.mute);
#if defined(__XS3A__)
    if (cfg->clock.mclk_from_app_pll)
    {
        sw_pll_fixed_clock(h->mclk);
    }
#endif
    if (cfg->hw.config)
    {
        cfg->hw.config(h->rate, h->mclk, 0, h->dac_res, 24);
    }
    call_hook(cfg->hw.unmute);

    run_i2s(h);
}

void xua_audiohub_task(const xua_config_t *cfg, const xua_i2s_resources_t *res, chanend_t c_audio)
{
    hub_t hub;          /* On this never-returning task's stack: no globals */
    hub_t *h = &hub;

    memset(h, 0, sizeof(*h));
    h->cfg = cfg;
    h->res = res;
    h->c = c_audio;
    h->slots = cfg->i2s.slots_per_frame ? cfg->i2s.slots_per_frame : 2;
    h->n_dac_lines = cfg->i2s.dac_chans / h->slots;
    h->n_adc_lines = cfg->i2s.adc_chans / h->slots;
    h->n_from_usb = cfg->usb.chans_out;
    h->n_to_usb = cfg->usb.chans_in;
    h->rate = cfg->clock.default_rate;
    h->dac_res = 24;

    xassert(cfg->i2s.slot_bits == 32 && "Only 32-bit slots supported");
    xassert((h->slots & (h->slots - 1)) == 0 && "Slots per frame must be a power of 2");
    xassert(h->n_dac_lines <= XUA_I2S_MAX_LINES && h->n_adc_lines <= XUA_I2S_MAX_LINES);
    xassert(h->n_from_usb <= MAX_CHANS && h->n_to_usb <= MAX_CHANS);
    xassert(h->n_dac_lines * h->slots <= MAX_CHANS && h->n_adc_lines * h->slots <= MAX_CHANS);

    ports_enable(h);
    call_hook(cfg->hw.init);

    for (;;)
    {
        if (h->dfu)
        {
            run_idle(h, 1000);      /* Never returns once in DFU */
        }
        if (cfg->i2s.low_power_idle && !h->streaming)
        {
            call_hook(cfg->hw.shutdown);
            run_idle(h, 1000);
            call_hook(cfg->hw.init);
            continue;
        }
        run_rate(h);
    }
}

/* Weak defaults for the legacy hooks */
__attribute__((weak)) void UserBufferManagementInit(unsigned sampFreq)
{
    (void)sampFreq;
}

__attribute__((weak)) void UserBufferManagement(unsigned sampsFromUsbToAudio[], unsigned sampsFromAudioToUsb[])
{
    (void)sampsFromUsbToAudio;
    (void)sampsFromAudioToUsb;
}
