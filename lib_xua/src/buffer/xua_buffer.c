// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_buffer.c
 * @brief USB audio streaming buffer.
 *
 * Replaces the historical ep_buffer.xc / decouple.xc pair. The work is split
 * into two halves, each a small state machine driven by events:
 *
 *  - USB half: the only code that touches XUD. Writes host packets into the
 *    OUT FIFO, sends IN packets out of the IN FIFO, runs the feedback
 *    calculation on SOF and receives stream control from Endpoint 0, which it
 *    forwards to the decouple half.
 *
 *  - Decouple half: serves the audio client one frame at a time. Unpacks OUT
 *    packets into frames, packs IN frames into packets and delivers control
 *    events to the client.
 *
 * The halves share only the two SPSC packet FIFOs and the published speed
 * word. Commands/acks between them go through a "link" which is a private
 * channel when each half has its own thread, or a plain function call in
 * single-thread ("lite") mode.
 */
#include <string.h>
#include <xcore/chanend.h>
#include <xcore/channel.h>
#include <xcore/parallel.h>
#include <xcore/select.h>
#include <xcore/port.h>
#include <xcore/hwtimer.h>

#include "xud.h"
#include "xua_buffer.h"
#include "xua_audio_if.h"
#include "xua_stream_ctl.h"
#include "xua_pkt_fifo.h"
#include "xua_stream.h"
#include "xua_sample_codec.h"
#include "xua_feedback.h"


/* Optional: print buffer statistics over xSCOPE when streams stop/change */
#ifndef XUA_DEBUG_STATS
#define XUA_DEBUG_STATS     (0)
#endif
#if XUA_DEBUG_STATS
#include <stdio.h>
#endif

void xua_buffer_get_stats(xua_buffer_mem_t *mem, xua_buffer_stats_t *stats, bool reset)
{
    volatile xua_buffer_status_t *st = &mem->status;
    stats->out_underflows = st->out_underflows;
    stats->out_overflows = st->out_overflows;
    stats->out_trimmed = st->out_trimmed;
    stats->in_underflows = st->in_underflows;
    stats->in_dropped = st->in_dropped;
    if (reset)
    {
        st->out_underflows = st->out_overflows = st->out_trimmed = st->in_underflows = st->in_dropped = 0;
    }
}

uint32_t xua_buffer_get_speed(const xua_buffer_mem_t *mem)
{
    return mem->status.speed;
}

/* Commands from the USB half to the decouple half */
typedef enum
{
    DEC_CMD_SET_RATE = 1,   /* a0 = rate (or XUA_AUDIO_STOP_FOR_DFU) */
    DEC_CMD_OUT_START,      /* a0 = chans, a1 = subslot, a2 = resolution bits */
    DEC_CMD_OUT_STOP,
    DEC_CMD_IN_START,       /* a0 = chans, a1 = subslot, a2 = USB frames per second */
    DEC_CMD_IN_STOP,
} dec_cmd_t;

struct usb_state;
struct dec_state;

typedef struct
{
    const xua_config_t *cfg;
    xua_buffer_mem_t *mem;
    const xua_buffer_conn_t *conn;
    xua_pkt_fifo_t out_fifo;    /* Writer: USB half, reader: decouple half */
    xua_pkt_fifo_t in_fifo;     /* Writer: decouple half, reader: USB half */
    bool single_thread;         /* Lite mode: link is a function call */
    chanend_t c_usb;            /* Link channel, USB end (two-thread mode) */
    chanend_t c_dec;            /* Link channel, decouple end (two-thread mode) */
    struct usb_state *usb;
    struct dec_state *dec;
    volatile xua_buffer_status_t *status;   /* Values shared between the halves (in mem) */
} xua_buffer_ctx_t;

/* Audio client frame counter and the reference time of the latest frame:
 * written by the decouple half, read by the USB half (frame-timing feedback). */
static inline void publish_frame(volatile xua_buffer_status_t *st)
{
    st->frame_time = get_reference_time();
    __asm__ volatile("" ::: "memory");
    st->frame_count = st->frame_count + 1;
}

/* Consistent snapshot of (count, time) */
static inline void read_frame(volatile xua_buffer_status_t *st, uint32_t *count, uint32_t *time)
{
    uint32_t c;
    do
    {
        c = st->frame_count;
        __asm__ volatile("" ::: "memory");
        *time = st->frame_time;
        __asm__ volatile("" ::: "memory");
    } while (c != st->frame_count);
    *count = c;
}

static inline uint32_t frames_per_sec(bool hs)
{
    return hs ? 8000 : 1000;
}

/* ======================================================================
 * USB half
 * ====================================================================== */

typedef struct usb_state
{
    xua_buffer_ctx_t *ctx;
    XUD_ep ep_out, ep_in, ep_fb;

    bool out_armed;             /* OUT endpoint has a FIFO slot to write into */

    bool in_armed;              /* IN endpoint is being serviced */
    bool in_from_fifo;          /* The packet in flight is the head of the IN FIFO */
    bool in_underflow;          /* Sending zeros until the IN FIFO has filled */
    xua_stream_format_t in_fmt;

    uint32_t sample_rate;
    bool high_speed;
    xua_feedback_t fb;
    uint32_t fb_buf[1];
    unsigned fb_len;

    unsigned pending_ep0_cmd;   /* EP0 command awaiting the decouple ack (0 = none) */
#if XUA_DEBUG_STATS
    uint32_t dbg_out_pkts, dbg_out_peak, dbg_sofs;
#endif
} usb_state_t;

static void dec_on_cmd(struct dec_state *d, dec_cmd_t cmd, uint32_t a0, uint32_t a1, uint32_t a2);
#if XUA_DEBUG_STATS
static uint32_t dec_dbg_take_frames(struct dec_state *d);
#endif

static inline uint16_t port_timestamp(port_t p)
{
    uint32_t ts;
    __asm__ volatile("getts %0, res[%1]" : "=r"(ts) : "r"(p));
    return (uint16_t)ts;
}

static void publish_speed(usb_state_t *s)
{
    s->ctx->status->speed = xua_feedback_speed(&s->fb);
    s->fb_len = xua_feedback_encode(&s->fb, (uint8_t *)s->fb_buf);
}

static void feedback_restart(usb_state_t *s)
{
    const xua_config_t *cfg = s->ctx->cfg;
    xua_feedback_reset(&s->fb, s->sample_rate, xua_config_mclk_for_rate(cfg, s->sample_rate), s->high_speed);
    publish_speed(s);
}

static void out_arm(usb_state_t *s)
{
    uint8_t *p = xua_pkt_fifo_write_begin(&s->ctx->out_fifo);
    if (!p && s->out_armed)
    {
        s->ctx->status->out_overflows++;
    }
    s->out_armed = (p != 0);
    if (p)
    {
        XUD_SetReady_OutPtr(s->ep_out, (unsigned)p);
    }
    /* else: OUT FIFO full. Retried every SOF. */
}

static unsigned in_zeros_len(const usb_state_t *s)
{
    const uint32_t frames = s->sample_rate / frames_per_sec(s->high_speed);
    const uint32_t len = frames * s->in_fmt.num_chans * s->in_fmt.subslot_bytes;
    const uint32_t max = s->ctx->cfg->usb.max_pkt_bytes_in;
    return len > max ? max : len;
}

static void in_send_zeros(usb_state_t *s)
{
    XUD_SetReady_InPtr(s->ep_in, (unsigned)s->ctx->mem->in_zeros, in_zeros_len(s));
    s->in_from_fifo = false;
    s->in_armed = true;
}

/* The host has taken an IN packet: queue the next one */
static void in_send_next(usb_state_t *s)
{
    xua_pkt_fifo_t *f = &s->ctx->in_fifo;
    const xua_usb_audio_config_t *ucfg = &s->ctx->cfg->usb;

    if (s->in_from_fifo)
    {
        xua_pkt_fifo_read_release(f);
        s->in_from_fifo = false;
    }

    if (s->in_underflow && xua_pkt_fifo_count(f) >= ucfg->in_start_pkts)
    {
        s->in_underflow = false;
    }

    if (!s->in_underflow)
    {
        /* Keep latency bounded if the host stalled and a backlog built up */
        if (xua_pkt_fifo_count(f) > ucfg->in_max_pkts)
        {
            xua_pkt_fifo_read_trim(f, ucfg->in_start_pkts);
        }

        uint32_t len;
        const uint8_t *p = xua_pkt_fifo_read_peek(f, &len);
        if (p)
        {
            XUD_SetReady_InPtr(s->ep_in, (unsigned)p, len);
            s->in_from_fifo = true;
            s->in_armed = true;
            return;
        }
        s->in_underflow = true;
        s->ctx->status->in_underflows++;
    }
    in_send_zeros(s);
}

/* Discard queued IN data (format/rate changed) and restart with zeros */
static void in_restart(usb_state_t *s)
{
    if (s->in_armed)
    {
        in_send_zeros(s);   /* Replaces any in-flight FIFO packet */
    }
    xua_pkt_fifo_read_flush(&s->ctx->in_fifo);
    s->in_underflow = true;
}

static void fb_arm(usb_state_t *s)
{
    XUD_SetReady_In(s->ep_fb, (unsigned char *)s->fb_buf, s->fb_len);
}

/* Link: USB half -> decouple half */
static void link_send_cmd(usb_state_t *s, dec_cmd_t cmd, uint32_t a0, uint32_t a1, uint32_t a2)
{
    xua_buffer_ctx_t *ctx = s->ctx;
    if (ctx->single_thread)
    {
        dec_on_cmd(ctx->dec, cmd, a0, a1, a2);
    }
    else
    {
        chanend_out_word(ctx->c_usb, cmd);
        chanend_out_word(ctx->c_usb, a0);
        chanend_out_word(ctx->c_usb, a1);
        chanend_out_word(ctx->c_usb, a2);
    }
}

/* The decouple half (and audio client) have applied the pending command */
static void usb_on_dec_ack(usb_state_t *s)
{
    if (s->pending_ep0_cmd == XUA_STREAM_CTL_INPUT_START)
    {
        s->in_armed = true;     /* UAC2: the IN endpoint is first serviced on stream start */
        in_restart(s);
    }
    else if (s->pending_ep0_cmd == XUA_STREAM_CTL_SET_SAMPLE_FREQ)
    {
        in_restart(s);
        feedback_restart(s);    /* MCLK only now running at the new rate */
    }

    s->pending_ep0_cmd = 0;
    chanend_out_end_token(s->ctx->conn->c_ep0);
}

/* A stream control command has arrived from Endpoint 0 */
static void usb_on_ep0_cmd(usb_state_t *s)
{
    const chanend_t c_ep0 = s->ctx->conn->c_ep0;
    const unsigned cmd = (unsigned)(uint8_t)chanend_in_control_token(c_ep0);
    dec_cmd_t dcmd;
    uint32_t a0 = 0, a1 = 0, a2 = 0;

    switch (cmd)
    {
        case XUA_STREAM_CTL_SET_SAMPLE_FREQ:
            a0 = chanend_in_word(c_ep0);
            if (a0 != XUA_AUDIO_STOP_FOR_DFU)
            {
                s->sample_rate = a0;
                feedback_restart(s);
            }
            dcmd = DEC_CMD_SET_RATE;
            break;

        case XUA_STREAM_CTL_OUTPUT_START:
        case XUA_STREAM_CTL_INPUT_START:
        {
            (void)chanend_in_word(c_ep0);   /* Data format (PCM only for now) */
            a0 = chanend_in_word(c_ep0);    /* Channels */
            a1 = chanend_in_word(c_ep0);    /* Subslot bytes */
            const uint32_t res = chanend_in_word(c_ep0);
            const bool hs = chanend_in_word(c_ep0) != 0;    /* Bus speed in use */
            if (hs != s->high_speed)
            {
                s->high_speed = hs;
                feedback_restart(s);
            }

            if (cmd == XUA_STREAM_CTL_OUTPUT_START)
            {
                if (s->ep_fb)
                {
                    fb_arm(s);              /* (Re)size feedback for the bus speed in use */
                }
                a2 = res;
                dcmd = DEC_CMD_OUT_START;
            }
            else
            {
                s->in_fmt.num_chans = (uint8_t)a0;
                s->in_fmt.subslot_bytes = (uint8_t)a1;
                a2 = frames_per_sec(hs);
                dcmd = DEC_CMD_IN_START;
            }
            break;
        }

        case XUA_STREAM_CTL_OUTPUT_STOP:
            dcmd = DEC_CMD_OUT_STOP;
            break;

        case XUA_STREAM_CTL_INPUT_STOP:
            dcmd = DEC_CMD_IN_STOP;
            break;

        default:
            /* Unknown: acknowledge immediately so EP0 does not hang */
            chanend_out_end_token(c_ep0);
            return;
    }

#if XUA_DEBUG_STATS
    /* Only print at stream stop: xSCOPE printf blocks and would disturb a start */
    if (cmd == XUA_STREAM_CTL_OUTPUT_STOP || cmd == XUA_STREAM_CTL_INPUT_STOP)
    printf("xua_buffer: ep0 cmd %u, feedback speed %08lx rejected %lu, out pkts %lu peak level %lu, frames out %lu\n",
           cmd, s->fb.speed, s->fb.rejected, s->dbg_out_pkts, s->dbg_out_peak, dec_dbg_take_frames(s->ctx->dec));
    s->dbg_out_pkts = s->dbg_out_peak = 0;
#endif
    /* Set before sending: in lite mode the ack can come back synchronously */
    s->pending_ep0_cmd = cmd;
    link_send_cmd(s, dcmd, a0, a1, a2);
}

static void usb_on_sof(usb_state_t *s)
{
    const xua_buffer_conn_t *conn = s->ctx->conn;
    (void)chanend_in_word(conn->c_sof);

    const xua_usb_audio_config_t *ucfg = &s->ctx->cfg->usb;
    if (ucfg->sync_mode == XUA_SYNC_ASYNC)
    {
        bool updated = false;
        if (s->pending_ep0_cmd == XUA_STREAM_CTL_SET_SAMPLE_FREQ)
        {
            feedback_restart(s);    /* Clocks changing - hold at nominal */
        }
        else if (ucfg->feedback_source == XUA_FEEDBACK_MCLK_COUNT && conn->p_mclk_count)
        {
            updated = xua_feedback_on_sof(&s->fb, port_timestamp(conn->p_mclk_count));
        }
        else if (ucfg->feedback_source == XUA_FEEDBACK_FRAME_TIMING)
        {
            uint32_t count, time;
            const uint32_t now = get_reference_time();
            read_frame(s->ctx->status, &count, &time);
            updated = xua_feedback_on_sof_frames(&s->fb, xua_feedback_frame_pos(&s->fb, count, time, now));
        }
        if (updated)
        {
            publish_speed(s);
        }
    }

    if (s->ep_out && !s->out_armed)
    {
        out_arm(s);                 /* Recover from OUT FIFO full */
    }
#if XUA_DEBUG_STATS && XUA_DEBUG_LEVELS
    if (s->ep_out && ++s->dbg_sofs % 400 == 0)    /* Every 50ms at HS */
    {
        printf("lvl %lu armed %d\n", s->ctx->out_fifo.wr_pkts - s->ctx->out_fifo.rd_pkts, s->out_armed);
    }
#endif
}

static void usb_on_out(usb_state_t *s)
{
    unsigned len = 0;
    XUD_Result_t res;
    XUD_GetData_Select(s->ctx->conn->c_ep_out, s->ep_out, &len, &res);
    if (res == XUD_RES_WAIT && XUD_USB_ISO_MAX_TXNS_PER_MICROFRAME > 1)
    {
        return;     /* High-bandwidth: transfer not complete yet */
    }
    if (res == XUD_RES_OKAY && len > 0)
    {
        xua_pkt_fifo_write_commit(&s->ctx->out_fifo, len);
#if XUA_DEBUG_STATS
        s->dbg_out_pkts++;
        const uint32_t level = s->ctx->out_fifo.wr_pkts - s->ctx->out_fifo.rd_pkts;
        if (level > s->dbg_out_peak) s->dbg_out_peak = level;
#endif
    }
    else
    {
        xua_pkt_fifo_write_abort(&s->ctx->out_fifo);
    }
    out_arm(s);
}

static void usb_on_in(usb_state_t *s)
{
    XUD_Result_t res;
    XUD_SetData_Select(s->ctx->conn->c_ep_in, s->ep_in, &res);
    if (res == XUD_RES_WAIT && XUD_USB_ISO_MAX_TXNS_PER_MICROFRAME > 1)
    {
        return;
    }
    in_send_next(s);
}

static void usb_on_fb(usb_state_t *s)
{
    XUD_Result_t res;
    XUD_SetData_Select(s->ctx->conn->c_ep_fb, s->ep_fb, &res);
    fb_arm(s);
}

static void usb_init(usb_state_t *s, xua_buffer_ctx_t *ctx)
{
    const xua_config_t *cfg = ctx->cfg;
    const xua_buffer_conn_t *conn = ctx->conn;
    memset(s, 0, sizeof(*s));
    s->ctx = ctx;
    ctx->usb = s;

    s->ep_out = conn->c_ep_out ? XUD_InitEp(conn->c_ep_out) : 0;
    s->ep_in  = conn->c_ep_in  ? XUD_InitEp(conn->c_ep_in)  : 0;
    s->ep_fb  = conn->c_ep_fb  ? XUD_InitEp(conn->c_ep_fb)  : 0;

    s->sample_rate = cfg->clock.default_rate;
    s->high_speed = cfg->usb.high_speed && !cfg->usb.uac1;
    s->in_fmt.num_chans = cfg->usb.chans_in;
    s->in_fmt.subslot_bytes = 4;
    s->in_underflow = true;
    feedback_restart(s);
}

/* Arm endpoints. Called once both halves are initialised. */
static void usb_start(usb_state_t *s)
{
    if (s->ep_out)
    {
        out_arm(s);
    }
    /* IN and feedback endpoints are armed when their stream starts */
}

/* ======================================================================
 * Decouple half
 * ====================================================================== */

typedef struct dec_state
{
    xua_buffer_ctx_t *ctx;
    xua_out_stream_t out;
    xua_in_stream_t in;
    bool out_active;
    bool in_active;
    bool any_active;            /* As last reported to the client */
    uint32_t dac_res_bits;

    bool evt_pending;           /* Event to deliver on the next client request */
    xua_audio_event_t evt;
    bool awaiting_client_ack;   /* Event delivered, waiting for the client's END */
    bool busy;                  /* Command in progress */
#if XUA_DEBUG_STATS
    uint32_t dbg_frames_out;    /* Frames popped from the OUT stream */
#endif
} dec_state_t;

#if XUA_DEBUG_STATS
static uint32_t dec_dbg_take_frames(struct dec_state *d)
{
    const uint32_t n = d->dbg_frames_out;
    d->dbg_frames_out = 0;
    return n;
}
#endif

/* Link: decouple half -> USB half */
static void link_send_ack(dec_state_t *d)
{
    d->busy = false;
    if (d->ctx->single_thread)
    {
        usb_on_dec_ack(d->ctx->usb);
    }
    else
    {
        chanend_out_word(d->ctx->c_dec, 0);
    }
}

static void dec_raise(dec_state_t *d, xua_audio_evt_type_t type, uint32_t a0, uint32_t a1)
{
    d->evt.type = type;
    d->evt.arg0 = a0;
    d->evt.arg1 = a1;
    d->evt_pending = true;
}

/* Tell the client if "any stream active" changed, otherwise ack straight away */
static void dec_report_stats(dec_state_t *d)
{
    volatile xua_buffer_status_t *st = d->ctx->status;
    st->out_underflows += d->out.underflow_count;
    st->out_trimmed += d->out.trimmed_pkts;
    d->out.trimmed_pkts = 0;
    st->in_dropped += d->in.dropped_pkts;
    d->out.underflow_count = 0;
    d->in.dropped_pkts = 0;
#if XUA_DEBUG_STATS
    if (st->out_underflows || st->out_overflows || st->out_trimmed || st->in_underflows || st->in_dropped)
    printf("xua_buffer: out underflow %lu overflow %lu trimmed %lu, in underflow %lu dropped %lu\n",
           st->out_underflows, st->out_overflows, st->out_trimmed, st->in_underflows, st->in_dropped);
    st->out_underflows = st->out_overflows = st->out_trimmed = st->in_underflows = st->in_dropped = 0;
#endif
}

static void dec_stream_state_changed(dec_state_t *d)
{
    dec_report_stats(d);
    const bool any = d->out_active || d->in_active;
    if (any == d->any_active)
    {
        link_send_ack(d);
        return;
    }
    d->any_active = any;
    if (any)
    {
        dec_raise(d, XUA_AUDIO_EVT_STREAM_START, 0 /* DSD off */, d->dac_res_bits);
    }
    else
    {
        dec_raise(d, XUA_AUDIO_EVT_STREAM_STOP, 0, 0);
    }
}

static uint32_t max_frames_per_pkt(const xua_config_t *cfg, uint32_t fps)
{
    return (cfg->clock.max_rate + fps - 1) / fps + 1;
}

static void dec_on_cmd(dec_state_t *d, dec_cmd_t cmd, uint32_t a0, uint32_t a1, uint32_t a2)
{
    d->busy = true;

    switch (cmd)
    {
        case DEC_CMD_SET_RATE:
            dec_report_stats(d);
            xua_out_stream_restart(&d->out, d->out.fmt);
            xua_in_stream_restart(&d->in, d->in.fmt, d->in.frames_per_sec);
            if (a0 == XUA_AUDIO_STOP_FOR_DFU)
            {
                dec_raise(d, XUA_AUDIO_EVT_DFU, 0, 0);
            }
            else
            {
                dec_raise(d, XUA_AUDIO_EVT_SAMPLE_RATE, a0, 0);
            }
            break;

        case DEC_CMD_OUT_START:
        {
            const xua_stream_format_t fmt = {(uint8_t)a0, (uint8_t)a1};
            xua_out_stream_restart(&d->out, fmt);
            d->dac_res_bits = a2;
            d->out_active = true;
            dec_stream_state_changed(d);
            break;
        }

        case DEC_CMD_IN_START:
        {
            const xua_stream_format_t fmt = {(uint8_t)a0, (uint8_t)a1};
            d->in.max_frames = max_frames_per_pkt(d->ctx->cfg, a2);
            xua_in_stream_restart(&d->in, fmt, a2);
            d->in_active = true;
            dec_stream_state_changed(d);
            break;
        }

        case DEC_CMD_OUT_STOP:
            d->out_active = false;
            dec_stream_state_changed(d);
            break;

        case DEC_CMD_IN_STOP:
            d->in_active = false;
            dec_stream_state_changed(d);
            break;

        default:
            link_send_ack(d);
            break;
    }
}

/* Two-thread mode: read a command from the link channel */
static void dec_on_link(dec_state_t *d)
{
    const chanend_t c = d->ctx->c_dec;
    const dec_cmd_t cmd = (dec_cmd_t)chanend_in_word(c);
    const uint32_t a0 = chanend_in_word(c);
    const uint32_t a1 = chanend_in_word(c);
    const uint32_t a2 = chanend_in_word(c);
    dec_on_cmd(d, cmd, a0, a1, a2);
}

/* Host -> device: next frame from the OUT stream (silence if not streaming) */
static void dec_next_out_frame(dec_state_t *d, int32_t *frame, unsigned n)
{
    const xua_buffer_mem_t *mem = d->ctx->mem;

    if (!d->out_active)
    {
        memset(frame, 0, n * sizeof(int32_t));
        return;
    }
#if XUA_DEBUG_STATS
    d->dbg_frames_out += xua_out_stream_pop_frame(&d->out, frame, n);
#else
    xua_out_stream_pop_frame(&d->out, frame, n);
#endif
    if (d->ctx->cfg->usb.volume_out)
    {
        for (unsigned i = 0; i < n; i++)
        {
            frame[i] = xua_apply_volume(frame[i], mem->vol_out[i]);
        }
    }
}

/* Device -> host: queue a frame into the IN stream */
static void dec_put_in_frame(dec_state_t *d, int32_t *frame, unsigned n)
{
    const xua_buffer_mem_t *mem = d->ctx->mem;

    if (!d->in_active)
    {
        return;
    }
    if (d->ctx->cfg->usb.volume_in)
    {
        for (unsigned i = 0; i < n; i++)
        {
            frame[i] = xua_apply_volume(frame[i], mem->vol_in[i]);
        }
    }
    xua_in_stream_push_frame(&d->in, frame, d->ctx->status->speed);
}

/* One request from the audio client */
static void dec_on_client(dec_state_t *d)
{
    const xua_config_t *cfg = d->ctx->cfg;
    const chanend_t c_audio = d->ctx->conn->c_audio;
    const unsigned n_in = cfg->usb.chans_in;
    const unsigned n_out = cfg->usb.chans_out;
    int32_t *frame_in = d->ctx->mem->frame_in;
    int32_t *frame_out = d->ctx->mem->frame_out;

    if (d->awaiting_client_ack)
    {
        /* Client has finished handling the event */
        chanend_check_end_token(c_audio);
        d->awaiting_client_ack = false;
        if (d->evt.type == XUA_AUDIO_EVT_STREAM_START && d->out_active)
        {
            /* Nothing was consumed while the client reconfigured, but the host
             * kept sending: discard that backlog so playback starts from a
             * clean prefill rather than carrying the extra latency for the
             * whole stream. */
            xua_out_stream_restart(&d->out, d->out.fmt);
        }
        link_send_ack(d);
        return;
    }

    (void)chanend_in_word(c_audio);     /* Request */
    publish_frame(d->ctx->status);

    if (d->evt_pending)
    {
        chanend_out_control_token(c_audio, (uint8_t)d->evt.type);
        chanend_out_word(c_audio, d->evt.arg0);
        chanend_out_word(c_audio, d->evt.arg1);
        d->evt_pending = false;
        d->awaiting_client_ack = true;
        return;
    }

    dec_next_out_frame(d, frame_out, n_out);
    for (unsigned i = 0; i < n_out; i++)
    {
        chanend_out_word(c_audio, (uint32_t)frame_out[i]);
    }

    /* The client replies straight away with its samples */
    for (unsigned i = 0; i < n_in; i++)
    {
        frame_in[i] = (int32_t)chanend_in_word(c_audio);
    }
    dec_put_in_frame(d, frame_in, n_in);
}

static void dec_init(dec_state_t *d, xua_buffer_ctx_t *ctx)
{
    const xua_config_t *cfg = ctx->cfg;
    memset(d, 0, sizeof(*d));
    d->ctx = ctx;
    ctx->dec = d;

    xua_out_stream_init(&d->out, &ctx->out_fifo, cfg->usb.out_prefill_pkts, cfg->usb.out_max_pkts);
    xua_in_stream_init(&d->in, &ctx->in_fifo, ctx->mem->in_scratch, 1);

    const uint32_t fps = frames_per_sec(cfg->usb.high_speed && !cfg->usb.uac1);
    const xua_stream_format_t out_fmt = {cfg->usb.chans_out, 4};
    const xua_stream_format_t in_fmt = {cfg->usb.chans_in, 4};
    xua_out_stream_restart(&d->out, out_fmt);
    d->in.max_frames = max_frames_per_pkt(cfg, fps);
    xua_in_stream_restart(&d->in, in_fmt, fps);

}

/* ======================================================================
 * Threads
 * ====================================================================== */

DECLARE_JOB(usb_thread, (xua_buffer_ctx_t *));
void usb_thread(xua_buffer_ctx_t *ctx)
{
    usb_state_t s;
    usb_init(&s, ctx);
    usb_start(&s);

    const xua_buffer_conn_t *conn = ctx->conn;

    SELECT_RES(
        CASE_THEN(conn->c_ep0, on_ep0),
        CASE_THEN(conn->c_sof, on_sof),
        CASE_GUARD_THEN(conn->c_ep_out, s.ep_out != 0, on_out),
        CASE_GUARD_THEN(conn->c_ep_in, s.ep_in != 0, on_in),
        CASE_GUARD_THEN(conn->c_ep_fb, s.ep_fb != 0, on_fb),
        CASE_THEN(ctx->c_usb, on_link))
    {
    on_ep0:  usb_on_ep0_cmd(&s); continue;
    on_sof:  usb_on_sof(&s);     continue;
    on_out:  usb_on_out(&s);     continue;
    on_in:   usb_on_in(&s);      continue;
    on_fb:   usb_on_fb(&s);      continue;
    on_link: (void)chanend_in_word(ctx->c_usb); usb_on_dec_ack(&s); continue;
    }
}

DECLARE_JOB(decouple_thread, (xua_buffer_ctx_t *));
void decouple_thread(xua_buffer_ctx_t *ctx)
{
    dec_state_t d;
    dec_init(&d, ctx);

    SELECT_RES(
        CASE_THEN(ctx->conn->c_audio, on_client),
        CASE_GUARD_THEN(ctx->c_dec, !d.busy, on_link))
    {
    on_client: dec_on_client(&d); continue;
    on_link:   dec_on_link(&d);   continue;
    }
}

/* Lite mode: everything in one thread. The audio client is served from the
 * same event loop as XUD, so the worst-case reply time to the client is one
 * USB event handler - fine for a few channels at 48kHz, not for 8ch/192kHz. */
static void lite_thread(xua_buffer_ctx_t *ctx)
{
    usb_state_t s;
    dec_state_t d;
    dec_init(&d, ctx);
    usb_init(&s, ctx);
    usb_start(&s);

    const xua_buffer_conn_t *conn = ctx->conn;

    /* Ordered: service the audio client first whenever it is ready */
    SELECT_RES_ORDERED(
        CASE_THEN(conn->c_audio, on_client),
        CASE_GUARD_THEN(conn->c_ep_out, s.ep_out != 0, on_out),
        CASE_GUARD_THEN(conn->c_ep_in, s.ep_in != 0, on_in),
        CASE_GUARD_THEN(conn->c_ep_fb, s.ep_fb != 0, on_fb),
        CASE_THEN(conn->c_sof, on_sof),
        CASE_GUARD_THEN(conn->c_ep0, !d.busy, on_ep0))
    {
    on_client: dec_on_client(&d);   continue;
    on_ep0:    usb_on_ep0_cmd(&s);  continue;
    on_sof:    usb_on_sof(&s);      continue;
    on_out:    usb_on_out(&s);      continue;
    on_in:     usb_on_in(&s);       continue;
    on_fb:     usb_on_fb(&s);       continue;
    }
}

void xua_buffer_task(const xua_config_t *cfg, xua_buffer_mem_t *mem, const xua_buffer_conn_t *conn)
{
    /* All state lives on this (never returning) task's stack or in mem:
     * no globals, so several buffer instances can coexist */
    xua_buffer_ctx_t ctx;

    memset(&ctx, 0, sizeof(ctx));
    ctx.cfg = cfg;
    ctx.mem = mem;
    ctx.conn = conn;
    ctx.single_thread = cfg->usb.single_thread_buffer;
    ctx.status = &mem->status;
    memset((void *)&mem->status, 0, sizeof(mem->status));

    xua_pkt_fifo_init(&ctx.out_fifo, mem->out_fifo, mem->out_fifo_words, cfg->usb.max_pkt_bytes_out);
    xua_pkt_fifo_init(&ctx.in_fifo, mem->in_fifo, mem->in_fifo_words, cfg->usb.max_pkt_bytes_in);

    memset(mem->in_zeros, 0, cfg->usb.max_pkt_bytes_in);
    for (unsigned i = 0; i < cfg->usb.chans_out; i++)
    {
        mem->vol_out[i] = XUA_VOLUME_UNITY;
    }
    for (unsigned i = 0; i < cfg->usb.chans_in; i++)
    {
        mem->vol_in[i] = XUA_VOLUME_UNITY;
    }

    if (ctx.single_thread)
    {
        lite_thread(&ctx);
    }
    else
    {
        channel_t c = chan_alloc();
        ctx.c_usb = c.end_a;
        ctx.c_dec = c.end_b;

        PAR_JOBS(
            PJOB(usb_thread, (&ctx)),
            PJOB(decouple_thread, (&ctx)));
    }
}
