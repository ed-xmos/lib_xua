// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_sample_codec.h
 * @brief Conversion between USB audio wire format (little-endian, 2/3/4 byte
 *        subslots) and left-justified 32-bit samples, plus volume scaling.
 *
 * All samples inside lib_xua are left-justified signed 32-bit integers, i.e.
 * a 16-bit USB sample 0x1234 becomes 0x12340000.
 */
#ifndef XUA_SAMPLE_CODEC_H
#define XUA_SAMPLE_CODEC_H

#include <stdint.h>

/** Volume multiplier representing unity gain (Q3.29). */
#define XUA_VOLUME_UNITY    (0x20000000u)

/** Read one sample of @p subslot bytes from @p p (no alignment assumed beyond the subslot). */
static inline int32_t xua_sample_read(const uint8_t *p, unsigned subslot)
{
    switch (subslot)
    {
        case 4:  return *(const int32_t *)p;
        case 2:  return (int32_t)((uint32_t)*(const uint16_t *)p << 16);
        case 3:  return (int32_t)(((uint32_t)p[0] << 8) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 24));
        default: return 0;
    }
}

/** Write one left-justified sample as @p subslot bytes at @p p. */
static inline void xua_sample_write(uint8_t *p, int32_t sample, unsigned subslot)
{
    const uint32_t s = (uint32_t)sample;
    switch (subslot)
    {
        case 4:  *(uint32_t *)p = s; break;
        case 2:  *(uint16_t *)p = (uint16_t)(s >> 16); break;
        case 3:  p[0] = (uint8_t)(s >> 8); p[1] = (uint8_t)(s >> 16); p[2] = (uint8_t)(s >> 24); break;
        default: break;
    }
}

/**
 * Scale a sample by a Q3.29 multiplier (XUA_VOLUME_UNITY == 0 dB).
 * Matches the historical lib_xua macs()-based implementation.
 */
static inline int32_t xua_apply_volume(int32_t sample, uint32_t mult)
{
    return (int32_t)(((int64_t)sample * (int64_t)(int32_t)mult) >> 29);
}

#endif /* XUA_SAMPLE_CODEC_H */
