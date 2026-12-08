// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
#include <string.h>
#include "xua_stream.h"
#include "xua_sample_codec.h"

static inline uint32_t frame_bytes(xua_stream_format_t fmt)
{
    return (uint32_t)fmt.num_chans * fmt.subslot_bytes;
}

/* ======================================================================= OUT */

void xua_out_stream_init(xua_out_stream_t *s, xua_pkt_fifo_t *fifo, uint32_t prefill_pkts, uint32_t max_pkts)
{
    memset(s, 0, sizeof(*s));
    s->fifo = fifo;
    s->prefill_pkts = prefill_pkts ? prefill_pkts : 1;
    s->max_pkts = (max_pkts && max_pkts < s->prefill_pkts) ? s->prefill_pkts : max_pkts;
    s->underflow = true;
}

void xua_out_stream_restart(xua_out_stream_t *s, xua_stream_format_t fmt)
{
    if (s->in_pkt)
    {
        xua_pkt_fifo_read_release(s->fifo);
    }
    xua_pkt_fifo_read_flush(s->fifo);
    s->fmt = fmt;
    s->in_pkt = false;
    s->remaining = 0;
    s->rd = 0;
    s->underflow = true;
}

/* Move to the next packet that contains at least one whole frame */
static bool out_next_packet(xua_out_stream_t *s)
{
    const uint32_t fb = frame_bytes(s->fmt);
    uint32_t len;
    const uint8_t *p;

    while ((p = xua_pkt_fifo_read_peek(s->fifo, &len)) != 0)
    {
        if (fb != 0 && len >= fb)
        {
            s->rd = p;
            s->remaining = len;
            s->in_pkt = true;
            return true;
        }
        /* Runt packet - not even one frame. Ignore it. */
        xua_pkt_fifo_read_release(s->fifo);
    }
    return false;
}

static inline void out_silence(int32_t *samples, unsigned n_samples)
{
    for (unsigned i = 0; i < n_samples; i++)
    {
        samples[i] = 0;
    }
}

bool xua_out_stream_pop_frame(xua_out_stream_t *s, int32_t *samples, unsigned n_samples)
{
    if (s->underflow)
    {
        if (xua_pkt_fifo_count(s->fifo) < s->prefill_pkts)
        {
            out_silence(samples, n_samples);
            return false;
        }
        s->underflow = false;
    }

    /* Between packets: keep latency bounded if a backlog has built up */
    if (!s->in_pkt && s->max_pkts && xua_pkt_fifo_count(s->fifo) > s->max_pkts)
    {
        const uint32_t before = xua_pkt_fifo_count(s->fifo);
        xua_pkt_fifo_read_trim(s->fifo, s->prefill_pkts);
        s->trimmed_pkts += before - xua_pkt_fifo_count(s->fifo);
    }

    if (!s->in_pkt && !out_next_packet(s))
    {
        s->underflow = true;
        s->underflow_count++;
        out_silence(samples, n_samples);
        return false;
    }

    const unsigned subslot = s->fmt.subslot_bytes;
    const unsigned n_usb = s->fmt.num_chans < n_samples ? s->fmt.num_chans : n_samples;
    const uint8_t *rd = s->rd;

    for (unsigned i = 0; i < n_usb; i++)
    {
        samples[i] = xua_sample_read(rd, subslot);
        rd += subslot;
    }
    for (unsigned i = n_usb; i < n_samples; i++)
    {
        samples[i] = 0;
    }

    /* Always step over the whole USB frame, even if the caller wanted fewer channels */
    const uint32_t fb = frame_bytes(s->fmt);
    s->rd += fb;
    s->remaining -= fb;

    if (s->remaining < fb)
    {
        /* Packet consumed (any partial-frame tail from a misbehaving host is dropped) */
        xua_pkt_fifo_read_release(s->fifo);
        s->in_pkt = false;
    }
    return true;
}

/* ======================================================================== IN */

void xua_in_stream_init(xua_in_stream_t *s, xua_pkt_fifo_t *fifo, uint32_t *scratch, uint32_t max_frames)
{
    memset(s, 0, sizeof(*s));
    s->fifo = fifo;
    s->scratch = (uint8_t *)scratch;
    s->max_frames = max_frames;
    s->frames_per_sec = 8000;
}

void xua_in_stream_restart(xua_in_stream_t *s, xua_stream_format_t fmt, uint32_t frames_per_sec)
{
    if (s->pkt && !s->dropping)
    {
        xua_pkt_fifo_write_abort(s->fifo);
    }
    s->pkt = 0;
    s->wr = 0;
    s->fmt = fmt;
    s->frames_per_sec = frames_per_sec;
    s->speed_rem = 0;
    s->frames_left = 0;
    s->frames_total = 0;
    s->dropping = false;
}

static void in_begin_packet(xua_in_stream_t *s, uint32_t speed)
{
    const uint32_t fb = frame_bytes(s->fmt);

    /* Packet size follows the 16.16 rate: carry the fraction to the next packet */
    s->speed_rem += speed;
    uint32_t n = s->speed_rem >> 16;
    s->speed_rem &= 0xffff;

    uint32_t max = s->max_frames;
    if (fb != 0 && (s->fifo->max_pkt_bytes / fb) < max)
    {
        max = s->fifo->max_pkt_bytes / fb;
    }
    if (n > max)
    {
        n = max;
    }
    if (n == 0)
    {
        n = 1;
    }

    s->frames_total = n;
    s->frames_left = n;

    uint8_t *p = xua_pkt_fifo_write_begin(s->fifo);
    if (p)
    {
        s->dropping = false;
    }
    else
    {
        /* No room - host is not draining. Build into scratch and discard. */
        p = s->scratch;
        s->dropping = true;
    }
    s->pkt = p;
    s->wr = p;
}

void xua_in_stream_push_frame(xua_in_stream_t *s, const int32_t *samples, uint32_t speed)
{
    if (s->pkt == 0)
    {
        in_begin_packet(s, speed);
    }

    const unsigned subslot = s->fmt.subslot_bytes;
    uint8_t *wr = s->wr;
    for (unsigned i = 0; i < s->fmt.num_chans; i++)
    {
        xua_sample_write(wr, samples[i], subslot);
        wr += subslot;
    }
    s->wr = wr;

    if (--s->frames_left == 0)
    {
        if (s->dropping)
        {
            s->dropped_pkts++;
        }
        else
        {
            xua_pkt_fifo_write_commit(s->fifo, s->frames_total * frame_bytes(s->fmt));
        }
        s->pkt = 0;
    }
}
