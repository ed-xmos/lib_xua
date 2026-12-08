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
