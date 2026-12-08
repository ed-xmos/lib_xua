// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
#include "xua_pkt_fifo.h"

/* Stop the compiler re-ordering memory accesses across publication points.
 * xcore threads on one tile share a single, uncached memory so a compiler
 * barrier is sufficient. */
#define COMPILER_BARRIER()  __asm__ volatile("" ::: "memory")

bool xua_pkt_fifo_init(xua_pkt_fifo_t *f, uint32_t *storage, uint32_t storage_words, uint32_t max_pkt_bytes)
{
    const uint32_t fp = XUA_PKT_FIFO_FOOTPRINT_WORDS(max_pkt_bytes);

    if (storage == 0 || storage_words < (2 * fp + 1))
    {
        return false;
    }

    f->buf = storage;
    f->max_pkt_bytes = max_pkt_bytes;
    f->max_fp_words = fp;
    f->wrap_words = storage_words - fp;   /* Slack of one max packet after the wrap point */
    xua_pkt_fifo_reset(f);
    return true;
}

void xua_pkt_fifo_reset(xua_pkt_fifo_t *f)
{
    f->wr = 0;
    f->wr_reserved = false;
    f->rd_pkts = 0;
    f->rd = 0;
    COMPILER_BARRIER();
    f->wr_pkts = 0;
}

static inline uint32_t advance(const xua_pkt_fifo_t *f, uint32_t idx, uint32_t len_bytes)
{
    idx += XUA_PKT_FIFO_FOOTPRINT_WORDS(len_bytes);
    return (idx >= f->wrap_words) ? 0 : idx;
}

/* Is there room to start a maximum sized packet at f->wr without the write
 * index landing on the read index (which would look like "empty")? */
static inline bool writer_has_space(const xua_pkt_fifo_t *f)
{
    const uint32_t rd = f->rd;
    const uint32_t wr = f->wr;
    const uint32_t end = wr + f->max_fp_words;

    if (wr >= rd)
    {
        /* Free space is [wr, wrap) + [0, rd). The packet always fits
         * physically (slack); if it could wrap, the wrapped index (0) must not
         * collide with rd. */
        return (end < f->wrap_words) || (rd != 0);
    }
    else
    {
        /* Free space is [wr, rd) */
        return end < rd;
    }
}

uint8_t *xua_pkt_fifo_write_begin(xua_pkt_fifo_t *f)
{
    if (!writer_has_space(f))
    {
        f->wr_reserved = false;
        return 0;
    }
    f->wr_reserved = true;
    return (uint8_t *)&f->buf[f->wr + 1];
}

void xua_pkt_fifo_write_commit(xua_pkt_fifo_t *f, uint32_t len_bytes)
{
    if (!f->wr_reserved)
    {
        return;
    }
    if (len_bytes > f->max_pkt_bytes)
    {
        len_bytes = f->max_pkt_bytes;
    }

    f->buf[f->wr] = len_bytes;
    f->wr = advance(f, f->wr, len_bytes);
    f->wr_reserved = false;

    /* Publish: header and payload must be visible before the count changes */
    COMPILER_BARRIER();
    f->wr_pkts = f->wr_pkts + 1;
}

const uint8_t *xua_pkt_fifo_read_peek(const xua_pkt_fifo_t *f, uint32_t *len_bytes)
{
    if (xua_pkt_fifo_is_empty(f))
    {
        *len_bytes = 0;
        return 0;
    }
    COMPILER_BARRIER();
    const uint32_t rd = f->rd;
    *len_bytes = f->buf[rd];
    return (const uint8_t *)&f->buf[rd + 1];
}

void xua_pkt_fifo_read_release(xua_pkt_fifo_t *f)
{
    if (xua_pkt_fifo_is_empty(f))
    {
        return;
    }
    const uint32_t rd = f->rd;
    const uint32_t next = advance(f, rd, f->buf[rd]);
    f->rd_pkts++;

    /* Publish: we have finished reading the payload before the writer may reuse it */
    COMPILER_BARRIER();
    f->rd = next;
}

void xua_pkt_fifo_read_trim(xua_pkt_fifo_t *f, uint32_t keep)
{
    while (xua_pkt_fifo_count(f) > keep)
    {
        xua_pkt_fifo_read_release(f);
    }
}
