// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
#include <stdint.h>
#include <math.h>
#include "test_harness.h"
#include "xua_feedback.h"

/* Simulate an MCLK running at mclk_actual being counted between SOFs and
 * return the converged feedback in samples per (micro)frame. */
static double simulate(uint32_t fs, uint32_t mclk_nominal, double mclk_actual, bool hs, int updates)
{
    xua_feedback_t fb;
    xua_feedback_reset(&fb, fs, mclk_nominal, hs);
    const double sof_period = hs ? 125e-6 : 1e-3;
    double t_mclk = 1234.0; /* Arbitrary phase */
    int got = 0;
    for (int i = 0; got < updates && i < 1000000; i++)
    {
        uint16_t ts = (uint16_t)(uint64_t)t_mclk;
        if (xua_feedback_on_sof(&fb, ts)) got++;
        t_mclk += mclk_actual * sof_period;
    }
    return xua_feedback_speed(&fb) / 65536.0;
}

static void test_nominal(void)
{
    CHECK_EQ(xua_feedback_nominal(48000, true), 6u << 16);
    CHECK_EQ(xua_feedback_nominal(48000, false), 48u << 16);
    CHECK_EQ(xua_feedback_nominal(44100, true), (uint32_t)(5.5125 * 65536));
}

static void test_reset_gives_nominal(void)
{
    xua_feedback_t fb;
    xua_feedback_reset(&fb, 96000, 24576000, true);
    CHECK_EQ(xua_feedback_speed(&fb), 12u << 16);
}

static void test_exact_clock_hs(void)
{
    const uint32_t rates[] = {44100, 48000, 88200, 96000, 176400, 192000};
    for (unsigned i = 0; i < 6; i++)
    {
        uint32_t mclk = (rates[i] % 48000 == 0) ? 24576000 : 22579200;
        double v = simulate(rates[i], mclk, mclk, true, 4);
        CHECK(fabs(v - rates[i] / 8000.0) < 1.0 / 8192);
    }
}

static void test_exact_clock_fs(void)
{
    double v = simulate(48000, 24576000, 24576000, false, 3);
    CHECK(fabs(v - 48.0) < 1.0 / 1024);
}

static void test_tracks_offset_clock(void)
{
    /* MCLK 100ppm fast => device consumes 100ppm more samples */
    double v = simulate(48000, 24576000, 24576000 * 1.0001, true, 6);
    CHECK(fabs(v - 6.0 * 1.0001) < 1.0 / 4096);
    v = simulate(44100, 22579200, 22579200 * 0.9998, true, 6);
    CHECK(fabs(v - 5.5125 * 0.9998) < 1.0 / 4096);
}

static void test_update_period(void)
{
    xua_feedback_t fb;
    xua_feedback_reset(&fb, 48000, 24576000, true);
    unsigned updates = 0;
    uint16_t ts = 0;
    for (int i = 0; i <= XUA_FEEDBACK_SOF_PERIOD * 3; i++)
    {
        updates += xua_feedback_on_sof(&fb, ts);
        ts += 3072;
    }
    CHECK_EQ(updates, 3); /* First SOF only primes the timestamp */
}

static void test_encode(void)
{
    xua_feedback_t fb;
    uint8_t b[4];
    xua_feedback_reset(&fb, 48000, 24576000, true);
    CHECK_EQ(xua_feedback_encode(&fb, b), 4);
    CHECK_EQ(b[0], 0); CHECK_EQ(b[1], 0); CHECK_EQ(b[2], 6); CHECK_EQ(b[3], 0);
    xua_feedback_reset(&fb, 48000, 24576000, false);
    CHECK_EQ(xua_feedback_encode(&fb, b), 3);
    /* 48.0 in 10.14 = 0x0C0000 */
    CHECK_EQ(b[0], 0x00); CHECK_EQ(b[1], 0x00); CHECK_EQ(b[2], 0x0C);
}

void run_feedback_tests(void)
{
    RUN(test_nominal);
    RUN(test_reset_gives_nominal);
    RUN(test_exact_clock_hs);
    RUN(test_exact_clock_fs);
    RUN(test_tracks_offset_clock);
    RUN(test_update_period);
    RUN(test_encode);
}

static void test_rejects_implausible(void)
{
    /* Dead MCLK (timestamps never change) must not drive the rate to zero */
    xua_feedback_t fb;
    xua_feedback_reset(&fb, 48000, 24576000, true);
    for (int i = 0; i < XUA_FEEDBACK_SOF_PERIOD * 4; i++)
        xua_feedback_on_sof(&fb, 1234);
    CHECK_EQ(xua_feedback_speed(&fb), 6u << 16);
    CHECK(fb.rejected >= 3);

    /* 2% and 0.2% fast are rejected (0.2% is a typical window disturbed by a
     * restart), 0.05% fast is accepted */
    CHECK(fabs(simulate(48000, 24576000, 24576000 * 1.02, true, 4) - 6.0) < 1e-9);
    CHECK(fabs(simulate(48000, 24576000, 24576000 * 1.002, true, 4) - 6.0) < 1e-9);
    CHECK(fabs(simulate(48000, 24576000, 24576000 * 1.0005, true, 4) - 6.0 * 1.0005) < 1.0 / 4096);
}

void run_feedback_tests2(void)
{
    RUN(test_rejects_implausible);
}

/* Client exchanging frames at fs_actual, timestamped with a 100MHz timer
 * plus +/- jitter; SOFs every 125us of host time. */
static double simulate_frames(uint32_t fs, double fs_actual, double jitter_ticks, int updates)
{
    xua_feedback_t fb;
    xua_feedback_reset(&fb, fs, 0, true);
    const double frame_ticks = 1e8 / fs_actual;
    double t = 5e8;           /* Arbitrary start (timer wraps are exercised below) */
    double next_frame = t;
    uint32_t count = 0, count_time = 0;
    uint32_t rng = 1;
    int got = 0;
    while (got < updates)
    {
        double next_sof = t + 12500.0;
        while (next_frame < next_sof)
        {
            rng = rng * 1103515245u + 12345u;
            double j = ((int)((rng >> 8) % 2001) - 1000) / 1000.0 * jitter_ticks;
            count++;
            count_time = (uint32_t)(uint64_t)(next_frame + j);
            next_frame += frame_ticks;
        }
        t = next_sof;
        uint64_t pos = xua_feedback_frame_pos(&fb, count, count_time, (uint32_t)(uint64_t)t);
        got += xua_feedback_on_sof_frames(&fb, pos);
    }
    return xua_feedback_speed(&fb) / 65536.0;
}

static void test_frame_timing_feedback(void)
{
    /* Exact, offset and jittered clients; 44.1k exercises fractional packets */
    CHECK(fabs(simulate_frames(48000, 48000, 0, 4) - 6.0) < 1.0 / 16384);
    CHECK(fabs(simulate_frames(48000, 48000 * 1.0002, 50, 8) - 6.0 * 1.0002) < 1.0 / 4096);
    CHECK(fabs(simulate_frames(44100, 44100 * 0.9999, 50, 8) - 5.5125 * 0.9999) < 1.0 / 4096);
    /* 1us jitter at 192k = 0.19 frame per window edge: <= 2*0.19/128 per update */
    CHECK(fabs(simulate_frames(192000, 192000, 100, 8) - 24.0) < 0.4 / 128);
}

static void test_frame_timing_stalled_client(void)
{
    xua_feedback_t fb;
    xua_feedback_reset(&fb, 48000, 0, true);
    uint32_t now = 0xFFFF0000u; /* Wraps */
    for (int i = 0; i < XUA_FEEDBACK_SOF_PERIOD * 4; i++)
    {
        now += 12500;
        xua_feedback_on_sof_frames(&fb, xua_feedback_frame_pos(&fb, 1000, 0xFFFF0000u, now));
    }
    CHECK_EQ(xua_feedback_speed(&fb), 6u << 16); /* Nominal kept */
    CHECK(fb.rejected >= 3);
}

static void test_frame_pos_interpolation(void)
{
    xua_feedback_t fb;
    xua_feedback_reset(&fb, 48000, 0, true);
    /* Half a frame after frame 10 (1041.67 ticks) */
    const uint64_t pos = xua_feedback_frame_pos(&fb, 10, 5000, 5000 + 1042);
    CHECK(pos > (10u << 16) + 32700 && pos < (10u << 16) + 32800);
    /* Clamped to 2 frames when the client stalls */
    CHECK_EQ(xua_feedback_frame_pos(&fb, 10, 0, 1000000), (12u << 16));
}

void run_feedback_tests3(void)
{
    RUN(test_frame_pos_interpolation);
    RUN(test_frame_timing_feedback);
    RUN(test_frame_timing_stalled_client);
}
