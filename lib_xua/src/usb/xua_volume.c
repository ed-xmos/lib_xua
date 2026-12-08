// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
#include "xua_volume.h"

/* Chebyshev polynomial for 10^x on [-1,1], Q28 (from the original dbcalc.xc) */
#define COEF_PREC   (28)
#define CALC_PREC   (28)
static const uint32_t coef[14] = {2407, 13778, 64588, 308051, 1346110, 5261991, 18277531, 55564576,
                                  144789513, 314406484, 546179875, 711608713, 618095479, 268435456};

static inline int32_t mul_q28(int32_t a, int32_t b)
{
    return (int32_t)(((int64_t)a * b) >> CALC_PREC);
}

uint32_t xua_db_to_mult(int32_t db, int db_frac_bits, int result_frac_bits)
{
    if (db == 0)
    {
        return 1u << result_frac_bits;      /* Exactly 0 dB */
    }

    /* x = db/20 in Q28 (scale before dividing to keep precision without overflow) */
    int32_t x = (int32_t)((uint32_t)db << (CALC_PREC - 4 - 1 - db_frac_bits));
    x = x / 10;
    x = (int32_t)((uint32_t)x << 4);

    /* Split into integer power of ten and fractional part in [-1,1] */
    const uint32_t mask = ~((1u << CALC_PREC) - 1);
    int32_t pow10 = 0;
    if (x < 0)
    {
        const int32_t ip = (int32_t)((uint32_t)(-x) & mask);
        x += ip;
        for (int32_t i = 0, n = ip >> CALC_PREC; i < n; i++)
        {
            pow10 = (i == 0 ? (1 << CALC_PREC) : pow10) / 10;
        }
    }
    else
    {
        const int32_t ip = (int32_t)((uint32_t)x & mask);
        x -= ip;
        for (int32_t i = 0, n = ip >> CALC_PREC; i < n; i++)
        {
            pow10 = (i == 0 ? (1 << CALC_PREC) : pow10) * 10;
        }
    }

    int32_t val = 0;
    for (int i = 0; i < 14; i++)
    {
        val = mul_q28(x, val) + (int32_t)(coef[i] >> (COEF_PREC - CALC_PREC));
    }
    if (pow10)
    {
        val = mul_q28(pow10, val);
    }

    const uint32_t ret = (uint32_t)val;
    return (result_frac_bits > CALC_PREC) ? ret << (result_frac_bits - CALC_PREC)
                                          : ret >> (CALC_PREC - result_frac_bits);
}

uint32_t xua_volume_mult(int16_t master_db, int16_t chan_db, bool master_mute, bool chan_mute)
{
    if (master_mute || chan_mute || master_db == XUA_VOLUME_NEG_INF || chan_db == XUA_VOLUME_NEG_INF)
    {
        return 0;
    }
    const uint32_t m = xua_db_to_mult(master_db, 8, 29);
    const uint32_t c = xua_db_to_mult(chan_db, 8, 29);
    return (uint32_t)(((uint64_t)m * c) >> 29);
}
