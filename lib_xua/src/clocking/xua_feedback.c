// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
#include "xua_feedback.h"

uint32_t xua_feedback_nominal(uint32_t sample_rate, bool high_speed)
{
    const uint32_t frames_per_sec = high_speed ? 8000 : 1000;
    return (uint32_t)(((uint64_t)sample_rate << 16) / frames_per_sec);
}

void xua_feedback_reset(xua_feedback_t *fb, uint32_t sample_rate, uint32_t mclk_hz, bool high_speed)
{
    fb->sample_rate = sample_rate;
    fb->mclk_hz = mclk_hz;
    fb->high_speed = high_speed;
    fb->have_last = false;
    fb->last_ts = 0;
    fb->sof_count = 0;
    fb->accum = 0;
    fb->remainder = 0;
    fb->speed = xua_feedback_nominal(sample_rate, high_speed);
    fb->rejected = 0;
    fb->frames_per_tick_q48 = ((uint64_t)sample_rate << 48) / 100000000u;
}

bool xua_feedback_on_sof(xua_feedback_t *fb, uint16_t mclk_ts)
{
    if (!fb->have_last)
    {
        fb->last_ts = mclk_ts;
        fb->have_last = true;
        return false;
    }

    /* MCLK ticks this SOF period. 16-bit wrap is fine: < 65536 ticks per SOF
     * for MCLK < 65 MHz (HS) */
    const uint32_t count = (uint16_t)(mclk_ts - fb->last_ts);
    fb->last_ts = mclk_ts;

    /* Scale so that after dividing by MCLK and shifting we land on 16.16:
     *   HS: sum(count) * 64 * fs / mclk << 3  == fs/8000 << 16 at nominal
     *   FS: sum(count) *  8 * fs / mclk << 6  == fs/1000 << 16 at nominal */
    const uint64_t mul = fb->high_speed ? 64 : 8;
    fb->accum += (uint64_t)count * mul * fb->sample_rate;

    if (++fb->sof_count < XUA_FEEDBACK_SOF_PERIOD)
    {
        return false;
    }

    fb->sof_count = 0;
    if (fb->mclk_hz == 0)
    {
        fb->accum = 0;
        return false;
    }

    /* Carry the division remainder so no clock counts are lost over time */
    const uint64_t total = fb->accum + fb->remainder;
    uint32_t clocks = (uint32_t)(total / fb->mclk_hz);
    fb->remainder = total % fb->mclk_hz;
    fb->accum = 0;

    const uint32_t speed = fb->high_speed ? (clocks << 3) : (clocks << 6);

    /* Reject implausible measurements (e.g. MCLK not reaching the count port,
     * or MCLK changing). Real clocks are within a few hundred ppm. */
    const uint32_t nominal = xua_feedback_nominal(fb->sample_rate, fb->high_speed);
    const uint32_t tol = nominal / XUA_FEEDBACK_MAX_DEVIATION_DIV;
    if (speed < nominal - tol || speed > nominal + tol)
    {
        fb->rejected++;
        fb->remainder = 0;
        return false;
    }

    fb->speed = speed;
    return true;
}

static bool feedback_plausible(xua_feedback_t *fb, uint32_t speed)
{
    const uint32_t nominal = xua_feedback_nominal(fb->sample_rate, fb->high_speed);
    const uint32_t tol = nominal / XUA_FEEDBACK_MAX_DEVIATION_DIV;
    if (speed < nominal - tol || speed > nominal + tol)
    {
        fb->rejected++;
        return false;
    }
    return true;
}

uint64_t xua_feedback_frame_pos(const xua_feedback_t *fb, uint32_t count, uint32_t count_time, uint32_t now)
{
    /* frac = dt * fs / 100MHz, in Q16. dt is clamped first so the product
     * (< 2^16 * 2^41) cannot overflow. */
    uint32_t dt = now - count_time;
    if (dt > 0xFFFF)
    {
        dt = 0xFFFF;
    }
    uint64_t frac = ((uint64_t)dt * fb->frames_per_tick_q48) >> 32;
    if (frac > (2u << 16))
    {
        frac = 2u << 16;
    }
    return ((uint64_t)count << 16) + frac;
}

bool xua_feedback_on_sof_frames(xua_feedback_t *fb, uint64_t frame_pos_q16)
{
    if (!fb->have_last)
    {
        fb->last_pos = frame_pos_q16;
        fb->have_last = true;
        fb->sof_count = 0;
        fb->remainder = 0;
        return false;
    }
    if (++fb->sof_count < XUA_FEEDBACK_SOF_PERIOD)
    {
        return false;
    }
    fb->sof_count = 0;

    /* Q16 frames over the window / window length = Q16 frames per SOF.
     * Window edges telescope, so timestamp jitter does not accumulate. */
    const uint64_t delta = frame_pos_q16 - fb->last_pos + fb->remainder;
    fb->last_pos = frame_pos_q16;
    const uint32_t speed = (uint32_t)(delta / XUA_FEEDBACK_SOF_PERIOD);
    fb->remainder = delta % XUA_FEEDBACK_SOF_PERIOD;

    if (!feedback_plausible(fb, speed))
    {
        fb->remainder = 0;
        return false;
    }
    fb->speed = speed;
    return true;
}

unsigned xua_feedback_encode(const xua_feedback_t *fb, uint8_t out[4])
{
    uint32_t v = fb->high_speed ? fb->speed : (fb->speed >> 2);
    out[0] = (uint8_t)v;
    out[1] = (uint8_t)(v >> 8);
    out[2] = (uint8_t)(v >> 16);
    out[3] = (uint8_t)(v >> 24);
    return fb->high_speed ? 4 : 3;
}
