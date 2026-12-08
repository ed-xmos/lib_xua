// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_pkt_fifo.h
 * @brief Single-producer / single-consumer packet FIFO.
 *
 * Stores variable length packets (each preceded by a one word length header)
 * in a circular word buffer. It is designed for zero-copy use with XUD: the
 * writer is handed a pointer to contiguous space large enough for one maximum
 * sized packet, which can be given straight to XUD_SetReady_OutPtr(), and the
 * reader is handed a pointer to a whole contiguous packet which can be given
 * straight to XUD_SetReady_InPtr().
 *
 * Concurrency model:
 *  - exactly one writer thread calls the xua_pkt_fifo_write_*() functions
 *  - exactly one reader thread calls the xua_pkt_fifo_read_*() functions
 *  - each side publishes a single word (writer: packet count, reader: read
 *    position) so no locks are required on a shared-memory single tile.
 *
 * Packets never wrap: storage is sized with "slack" of one maximum packet
 * beyond the wrap point so that a packet starting anywhere before the wrap
 * point always fits contiguously.
 *
 * This module has no xcore dependencies and is unit tested on the host.
 */
#ifndef XUA_PKT_FIFO_H
#define XUA_PKT_FIFO_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Words occupied by one packet of @p bytes, including its length header. */
#define XUA_PKT_FIFO_FOOTPRINT_WORDS(bytes)   (1u + (((bytes) + 3u) >> 2))

/**
 * Number of uint32_t storage words required for a FIFO that can hold at least
 * @p n_pkts packets of up to @p max_pkt_bytes bytes each.
 * (+1 packet of slack so a packet never needs to wrap, +1 because the FIFO is
 * never allowed to become completely full.)
 */
#define XUA_PKT_FIFO_STORAGE_WORDS(n_pkts, max_pkt_bytes) \
    (((n_pkts) + 2u) * XUA_PKT_FIFO_FOOTPRINT_WORDS(max_pkt_bytes))

typedef struct
{
    uint32_t *buf;              /**< Storage, word aligned */
    uint32_t wrap_words;        /**< Packets may only start at indices below this */
    uint32_t max_pkt_bytes;     /**< Largest packet the writer may commit */
    uint32_t max_fp_words;      /**< Footprint of a maximum sized packet */

    /* Writer-private */
    uint32_t wr;                /**< Index of next packet header */
    bool     wr_reserved;       /**< write_begin() succeeded, commit pending */

    /* Reader-private */
    uint32_t rd_pkts;           /**< Packets consumed (monotonic) */

    /* Published by writer, read by reader */
    volatile uint32_t wr_pkts;  /**< Packets committed (monotonic) */

    /* Published by reader, read by writer */
    volatile uint32_t rd;       /**< Index of oldest unread packet header */
} xua_pkt_fifo_t;

/**
 * Initialise a FIFO.
 *
 * @param f              FIFO to initialise
 * @param storage        Word aligned storage
 * @param storage_words  Size of @p storage in words. Must be at least
 *                       2 * XUA_PKT_FIFO_FOOTPRINT_WORDS(max_pkt_bytes) + 1
 * @param max_pkt_bytes  Largest packet that will ever be committed
 * @return false if the storage is too small
 */
bool xua_pkt_fifo_init(xua_pkt_fifo_t *f, uint32_t *storage, uint32_t storage_words, uint32_t max_pkt_bytes);

/** Reset to empty. Only safe when neither side is mid-operation. */
void xua_pkt_fifo_reset(xua_pkt_fifo_t *f);

/* ------------------------------------------------------------------ writer */

/**
 * Reserve space for one maximum sized packet.
 * @return pointer to the (word aligned) packet payload, or NULL if there is
 *         not currently enough free space.
 */
uint8_t *xua_pkt_fifo_write_begin(xua_pkt_fifo_t *f);

/**
 * Commit the packet reserved by xua_pkt_fifo_write_begin().
 * @param len_bytes  Payload length; must be <= max_pkt_bytes.
 */
void xua_pkt_fifo_write_commit(xua_pkt_fifo_t *f, uint32_t len_bytes);

/** Abandon the reservation made by xua_pkt_fifo_write_begin(). */
static inline void xua_pkt_fifo_write_abort(xua_pkt_fifo_t *f) { f->wr_reserved = false; }

/* ------------------------------------------------------------------ reader */

/** Number of committed packets not yet released by the reader. Reader side only. */
static inline uint32_t xua_pkt_fifo_count(const xua_pkt_fifo_t *f)
{
    return f->wr_pkts - f->rd_pkts;
}

static inline bool xua_pkt_fifo_is_empty(const xua_pkt_fifo_t *f)
{
    return xua_pkt_fifo_count(f) == 0;
}

/**
 * Peek at the oldest packet.
 * @param len_bytes  Set to the packet payload length
 * @return pointer to the payload or NULL if the FIFO is empty
 */
const uint8_t *xua_pkt_fifo_read_peek(const xua_pkt_fifo_t *f, uint32_t *len_bytes);

/** Release the oldest packet (must not be empty). */
void xua_pkt_fifo_read_release(xua_pkt_fifo_t *f);

/** Discard packets (oldest first) until at most @p keep remain. Reader side only. */
void xua_pkt_fifo_read_trim(xua_pkt_fifo_t *f, uint32_t keep);

/** Discard all committed packets. Reader side only. */
static inline void xua_pkt_fifo_read_flush(xua_pkt_fifo_t *f) { xua_pkt_fifo_read_trim(f, 0); }

#ifdef __cplusplus
}
#endif

#endif /* XUA_PKT_FIFO_H */
