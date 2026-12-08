// Copyright 2011-2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_buffer.h
 * @brief USB audio streaming buffer.
 *
 * xua_buffer_task() owns the USB audio streaming endpoints and the FIFOs
 * between USB and the audio clock domain. It runs two hardware threads:
 *
 *   USB endpoint thread             decouple thread
 *   -------------------             ---------------
 *   XUD audio OUT  ──packets──▶ [OUT FIFO] ──frames──▶ ┐
 *   XUD audio IN   ◀─packets─── [IN  FIFO] ◀─frames─── ├─ xua_audio_exchange() client
 *   XUD feedback, SOF, EP0 cmds  ──cmds──▶ forwards ──▶ ┘   (audio hub, or anything else)
 *
 * All memory is supplied by the caller (see XUA_BUFFER_MEM_DECLARE) so the
 * implementation carries no compile-time size assumptions.
 */
#ifndef XUA_BUFFER_H
#define XUA_BUFFER_H

#if !defined(__XC__)   /* C/C++ only */

#include <stdint.h>
#include <stdbool.h>
#include <xccompat.h>
#include "xua_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Packets of storage in each FIFO. */
#define XUA_BUFFER_FIFO_PKTS    (5)

/* Words for one FIFO holding XUA_BUFFER_FIFO_PKTS packets of max_bytes */
#define XUA_BUFFER_FIFO_WORDS(max_bytes)  ((XUA_BUFFER_FIFO_PKTS + 2) * (1 + (((max_bytes) + 3) / 4)))

/** Memory used by xua_buffer_task(). Normally declared with XUA_BUFFER_MEM_DECLARE. */
typedef struct
{
    uint32_t *out_fifo;         /**< OUT FIFO storage */
    uint32_t  out_fifo_words;
    uint32_t *in_fifo;          /**< IN FIFO storage */
    uint32_t  in_fifo_words;
    uint32_t *in_zeros;         /**< Zero packet sent while IN underflows (max_pkt_bytes_in) */
    uint32_t *in_scratch;       /**< Scratch packet used when the IN FIFO is full (max_pkt_bytes_in) */
    int32_t  *frame_out;        /**< One frame host -> device (chans_out) */
    int32_t  *frame_in;         /**< One frame device -> host (chans_in) */
    volatile uint32_t *vol_out; /**< Q3.29 multipliers per OUT channel (chans_out), written by EP0 */
    volatile uint32_t *vol_in;  /**< Q3.29 multipliers per IN channel (chans_in), written by EP0 */
} xua_buffer_mem_t;

/**
 * Declare statically allocated memory for xua_buffer_task().
 * @param name       Name of the resulting xua_buffer_mem_t
 * @param chans_out  Max OUT channels
 * @param chans_in   Max IN channels
 * @param pkt_out    Max OUT packet bytes
 * @param pkt_in     Max IN packet bytes
 */
#define XUA_BUFFER_MEM_DECLARE(name, chans_out, chans_in, pkt_out, pkt_in)                  \
    static uint32_t name##_out_fifo[XUA_BUFFER_FIFO_WORDS(pkt_out)];                        \
    static uint32_t name##_in_fifo[XUA_BUFFER_FIFO_WORDS(pkt_in)];                          \
    static uint32_t name##_in_zeros[((pkt_in) + 3) / 4];                                    \
    static uint32_t name##_in_scratch[((pkt_in) + 3) / 4];                                  \
    static int32_t  name##_frame_out[(chans_out) ? (chans_out) : 1];                        \
    static int32_t  name##_frame_in[(chans_in) ? (chans_in) : 1];                           \
    uint32_t name##_vol_out[(chans_out) + 1];                                               \
    uint32_t name##_vol_in[(chans_in) + 1];                                                 \
    xua_buffer_mem_t name = {                                                               \
        name##_out_fifo, XUA_BUFFER_FIFO_WORDS(pkt_out),                                    \
        name##_in_fifo, XUA_BUFFER_FIFO_WORDS(pkt_in),                                      \
        name##_in_zeros, name##_in_scratch, name##_frame_out, name##_frame_in,              \
        name##_vol_out, name##_vol_in }

/** Endpoint/channel connections for xua_buffer_task(). Unused entries are 0. */
typedef struct
{
    chanend c_ep_out;           /**< XUD audio OUT endpoint */
    chanend c_ep_in;            /**< XUD audio IN endpoint */
    chanend c_ep_fb;            /**< XUD feedback IN endpoint (async OUT only) */
    chanend c_sof;              /**< XUD start-of-frame */
    chanend c_ep0;              /**< Stream control from Endpoint 0 */
    chanend c_audio;            /**< xua_audio_exchange() client (may be on another tile) */
    unsigned p_mclk_count;      /**< Port clocked by MCLK, used to time SOFs (async mode) */
} xua_buffer_conn_t;

/**
 * USB audio streaming buffer. Never returns. Uses two hardware threads, or
 * one if cfg->usb.single_thread_buffer is set.
 */
void xua_buffer_task(const xua_config_t *cfg, xua_buffer_mem_t *mem, const xua_buffer_conn_t *conn);

/** Glitch counters since the last reset. */
typedef struct
{
    uint32_t out_underflows;    /**< OUT FIFO ran dry while streaming (host late / device fast) */
    uint32_t out_overflows;     /**< OUT FIFO full, host packets dropped */
    uint32_t in_underflows;     /**< IN FIFO empty, zeros sent to host */
    uint32_t in_dropped;        /**< IN FIFO full, device packets dropped */
} xua_buffer_stats_t;

/** Read (and optionally reset) the counters. Counts are updated on stream events. */
void xua_buffer_get_stats(xua_buffer_stats_t *stats, bool reset);

/** Current USB rate (samples per (micro)frame, 16.16). Thread-safe read. */
uint32_t xua_buffer_get_speed(void);

#ifdef __cplusplus
}
#endif

#endif /* !__XC__ */

#endif /* XUA_BUFFER_H */
