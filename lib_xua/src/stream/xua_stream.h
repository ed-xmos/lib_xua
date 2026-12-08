// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_stream.h
 * @brief Frame-level views of the USB packet FIFOs.
 *
 *  - xua_out_stream: host -> device. Pops whole sample frames out of USB OUT
 *    packets, handles prefill/underflow and malformed packets.
 *  - xua_in_stream: device -> host. Pushes whole sample frames into USB IN
 *    packets whose size follows the (feedback derived) sample rate.
 *
 * Both are used by the decouple thread only and are unit tested on the host.
 */
#ifndef XUA_STREAM_H
#define XUA_STREAM_H

#include <stdint.h>
#include <stdbool.h>
#include "xua_pkt_fifo.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Wire format of a USB stream (one alternate setting). */
typedef struct
{
    uint8_t num_chans;      /**< Channels carried over USB */
    uint8_t subslot_bytes;  /**< 2, 3 or 4 */
} xua_stream_format_t;

/* ------------------------------------------------------------------ OUT */

typedef struct
{
    xua_pkt_fifo_t *fifo;
    xua_stream_format_t fmt;
    uint32_t prefill_pkts;  /**< Packets to buffer before leaving underflow */
    uint32_t max_pkts;      /**< Backlog above which the oldest packets are dropped (0 = no limit) */
    const uint8_t *rd;      /**< Read pointer inside the current packet */
    uint32_t remaining;     /**< Bytes left in the current packet */
    bool in_pkt;            /**< Currently consuming a packet */
    bool underflow;         /**< Outputting silence while (re)filling */
    uint32_t underflow_count; /**< Number of times underflow was entered (stats) */
    uint32_t trimmed_pkts;    /**< Packets dropped to bound the backlog (stats) */
} xua_out_stream_t;

/**
 * @param prefill_pkts  Packets to buffer before playback (re)starts
 * @param max_pkts      If the backlog ever exceeds this (e.g. the audio client
 *                      stalled while the host kept sending) the oldest packets
 *                      are dropped back to prefill_pkts, bounding latency.
 *                      0 = no limit.
 */
void xua_out_stream_init(xua_out_stream_t *s, xua_pkt_fifo_t *fifo, uint32_t prefill_pkts, uint32_t max_pkts);

/** Discard buffered data, switch to @p fmt and re-enter prefill. Reader side of the FIFO. */
void xua_out_stream_restart(xua_out_stream_t *s, xua_stream_format_t fmt);

/**
 * Get the next frame of samples.
 *
 * @param samples    Destination, @p n_samples entries. Channels not carried by
 *                   the current format are zeroed.
 * @param n_samples  Size of @p samples
 * @return true if real data was produced, false if silence (underflow)
 */
bool xua_out_stream_pop_frame(xua_out_stream_t *s, int32_t *samples, unsigned n_samples);

/* ------------------------------------------------------------------ IN */

typedef struct
{
    xua_pkt_fifo_t *fifo;
    xua_stream_format_t fmt;
    uint32_t frames_per_sec;    /**< 8000 (HS) or 1000 (FS) */
    uint32_t max_frames;        /**< Upper bound on frames in one packet */
    uint8_t *pkt;               /**< Start of the payload being built */
    uint8_t *wr;                /**< Write pointer within the payload */
    uint32_t frames_left;       /**< Frames still to add to this packet */
    uint32_t frames_total;      /**< Frames in this packet */
    bool     dropping;          /**< FIFO full: this packet goes to scratch */
    uint32_t speed_rem;         /**< 16.16 fractional accumulator */
    uint32_t dropped_pkts;      /**< Stats */
    uint8_t *scratch;           /**< Scratch packet used when the FIFO is full */
} xua_in_stream_t;

/**
 * @param scratch          Word aligned buffer of at least fifo->max_pkt_bytes
 * @param max_frames       Maximum frames per packet (limits packet size)
 */
void xua_in_stream_init(xua_in_stream_t *s, xua_pkt_fifo_t *fifo, uint32_t *scratch, uint32_t max_frames);

/** Abandon the packet in progress and switch to @p fmt. Writer side of the FIFO. */
void xua_in_stream_restart(xua_in_stream_t *s, xua_stream_format_t fmt, uint32_t frames_per_sec);

/**
 * Add one frame of samples.
 *
 * @param samples     Left-justified samples, at least fmt.num_chans entries
 * @param speed       Current rate in samples per USB (micro)frame, 16.16 fixed
 *                    point. Used to size the next packet once this one is full.
 */
void xua_in_stream_push_frame(xua_in_stream_t *s, const int32_t *samples, uint32_t speed);

#ifdef __cplusplus
}
#endif

#endif /* XUA_STREAM_H */
