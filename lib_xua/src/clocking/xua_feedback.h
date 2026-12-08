// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_feedback.h
 * @brief Asynchronous-mode USB feedback calculation.
 *
 * The device sample clock (MCLK) is counted between USB start-of-frame (SOF)
 * events using a 16-bit port timestamp. Every XUA_FEEDBACK_SOF_PERIOD SOFs the
 * average rate is converted to samples-per-(micro)frame in 16.16 fixed point.
 *
 * Pure C, unit tested on the host.
 */
#ifndef XUA_FEEDBACK_H
#define XUA_FEEDBACK_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** SOF intervals averaged per feedback update (16ms at HS, 128ms at FS). */
#define XUA_FEEDBACK_SOF_PERIOD     (128)

typedef struct
{
    uint32_t sample_rate;   /**< Nominal sample rate (Hz) */
    uint32_t mclk_hz;       /**< Nominal MCLK (Hz) */
    bool     high_speed;    /**< HS (8000 SOF/s) or FS (1000 SOF/s) */
    bool     have_last;     /**< last_ts is valid */
    uint16_t last_ts;
    uint32_t sof_count;
    uint64_t accum;
    uint64_t remainder;
    uint32_t speed;         /**< Latest rate, samples per (micro)frame, 16.16 */
} xua_feedback_t;

/** (Re)start feedback for a new rate / MCLK / bus speed. Sets speed to nominal. */
void xua_feedback_reset(xua_feedback_t *fb, uint32_t sample_rate, uint32_t mclk_hz, bool high_speed);

/** Nominal samples per (micro)frame in 16.16 for the given rate and bus speed. */
uint32_t xua_feedback_nominal(uint32_t sample_rate, bool high_speed);

/**
 * Process one SOF.
 * @param mclk_ts  16-bit MCLK port timestamp captured at this SOF
 * @return true if fb->speed was updated
 */
bool xua_feedback_on_sof(xua_feedback_t *fb, uint16_t mclk_ts);

/** Current rate as 16.16 samples per (micro)frame. */
static inline uint32_t xua_feedback_speed(const xua_feedback_t *fb) { return fb->speed; }

/**
 * Encode the value sent on the feedback endpoint.
 * HS: 16.16 in 4 bytes. FS: 10.14 in 3 bytes.
 * @param out   4 byte buffer
 * @return number of bytes to send
 */
unsigned xua_feedback_encode(const xua_feedback_t *fb, uint8_t out[4]);

#ifdef __cplusplus
}
#endif

#endif /* XUA_FEEDBACK_H */
