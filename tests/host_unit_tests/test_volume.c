// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
#include <math.h>
#include "test_harness.h"
#include "xua_volume.h"

static void test_db_to_mult_accuracy(void)
{
    /* Whole UAC range in 0.5 dB steps */
    for (int db256 = -127 * 256; db256 <= 6 * 256; db256 += 128)
    {
        const double want = pow(10.0, db256 / 256.0 / 20.0);
        const double have = xua_db_to_mult(db256, 8, 29) / (double)(1u << 29);
        /* 0.01 dB where resolution allows; a few Q28 LSBs at very low levels */
        const bool ok = (db256 > -80 * 256) ? fabs(20 * log10(have / want)) < 0.01
                                            : fabs(have - want) < 8.0 / (1u << 28);
        CHECK(ok);
        if (!ok) { printf("    db=%f want %.9f have %.9f\n", db256 / 256.0, want, have); break; }
    }
    CHECK_EQ(xua_db_to_mult(0, 8, 29), 1u << 29);
}

static void test_volume_mult(void)
{
    CHECK_EQ(xua_volume_mult(0, 0, false, false), 1u << 29);
    CHECK_EQ(xua_volume_mult(0, 0, true, false), 0);
    CHECK_EQ(xua_volume_mult(0, 0, false, true), 0);
    CHECK_EQ(xua_volume_mult(XUA_VOLUME_NEG_INF, 0, false, false), 0);
    /* -6 dB master and -6 dB channel ~= -12 dB */
    const double v = xua_volume_mult(-6 * 256, -6 * 256, false, false) / (double)(1u << 29);
    CHECK(fabs(20 * log10(v) + 12.0) < 0.02);
}

void run_volume_tests(void)
{
    RUN(test_db_to_mult_accuracy);
    RUN(test_volume_mult);
}
