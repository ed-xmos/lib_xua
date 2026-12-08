// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_volume.h
 * @brief Host volume (1/256 dB) to linear multiplier conversion. Pure C.
 */
#ifndef XUA_VOLUME_H
#define XUA_VOLUME_H

#include <stdint.h>
#include <stdbool.h>

/** UAC "minus infinity" volume value */
#define XUA_VOLUME_NEG_INF      ((int16_t)0x8000)

/**
 * 10^(dB/20) in fixed point.
 * @param db                dB value with @p db_frac_bits fractional bits
 * @param result_frac_bits  Fractional bits of the result
 */
uint32_t xua_db_to_mult(int32_t db, int db_frac_bits, int result_frac_bits);

/**
 * Q3.29 multiplier for one channel given master and channel volume
 * (1/256 dB, XUA_VOLUME_NEG_INF = silent) and mutes.
 */
uint32_t xua_volume_mult(int16_t master_db, int16_t chan_db, bool master_mute, bool chan_mute);

#endif
