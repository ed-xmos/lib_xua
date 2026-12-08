// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_uac_common.h
 * @brief Types and run-time state shared by the UAC1 and UAC2 functions.
 *
 * Both audio class versions describe streams the same way (channels, formats
 * per alternate setting, names) and do the same things when the host acts:
 * start/stop streams, change rate, change volume. Only descriptor layout and
 * request encoding differ, and those live in the per-class functions.
 */
#ifndef XUA_UAC_COMMON_H
#define XUA_UAC_COMMON_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(__XC__)

#define XUA_UAC_MAX_FORMATS     (3)
#define XUA_UAC_MAX_CHANS       (32)

/** One alternate setting of a streaming interface. */
typedef struct
{
    uint8_t subslot_bytes;      /**< 2, 3 or 4 */
    uint8_t resolution_bits;    /**< e.g. 16, 24, 32 */
} xua_uac_format_t;

/** One direction of an audio function. */
typedef struct
{
    uint8_t  chans;                     /**< 0 to omit this direction */
    uint8_t  n_formats;
    xua_uac_format_t formats[XUA_UAC_MAX_FORMATS];
    uint32_t channel_config;            /**< Spatial locations bitmap */
    uint16_t terminal_type;             /**< e.g. 0x0301 speaker, 0x0201 microphone */
    bool     volume;                    /**< Feature unit with mute + volume */
    const char *interface_name;         /**< AS interface string */
    const char *terminal_name;          /**< USB streaming (UAC1: input) terminal string */
    const char *channel_names[XUA_UAC_MAX_CHANS];   /**< Consecutive strings, may be NULL */
} xua_uac_dir_config_t;

/** Run-time state of an audio function's streams and controls. */
typedef struct
{
    unsigned c_stream_ctl;              /**< Channel end to xua_buffer_task (stream control) */
    volatile uint32_t *vol_out;         /**< Q3.29 multipliers per OUT channel */
    volatile uint32_t *vol_in;          /**< Q3.29 multipliers per IN channel */
    const xua_uac_dir_config_t *out;
    const xua_uac_dir_config_t *in;

    uint32_t sample_rate;
    uint8_t  alt_out, alt_in;
    bool     high_speed;
    int16_t  vols_out[XUA_UAC_MAX_CHANS + 1];   /**< [0] = master, 1/256 dB */
    uint8_t  mutes_out[XUA_UAC_MAX_CHANS + 1];
    int16_t  vols_in[XUA_UAC_MAX_CHANS + 1];
    uint8_t  mutes_in[XUA_UAC_MAX_CHANS + 1];
} xua_uac_state_t;

void xua_uac_state_init(xua_uac_state_t *st, const xua_uac_dir_config_t *out, const xua_uac_dir_config_t *in,
                        uint32_t default_rate, unsigned c_stream_ctl,
                        volatile uint32_t *vol_out, volatile uint32_t *vol_in);

/** Host selected alternate setting @p alt (0 = stop). Starts/stops the stream. */
void xua_uac_set_stream_alt(xua_uac_state_t *st, bool is_out, uint8_t alt);

/** Change the sample rate (if different) and let feedback settle. */
void xua_uac_set_sample_rate(xua_uac_state_t *st, uint32_t rate);

/** Set volume (1/256 dB) or mute of channel @p ch (0 = master) and apply it. */
void xua_uac_set_volume(xua_uac_state_t *st, bool is_out, unsigned ch, int16_t vol);
void xua_uac_set_mute(xua_uac_state_t *st, bool is_out, unsigned ch, bool mute);

/** USB bus reset: deselects all alternate settings (stops streams). */
void xua_uac_bus_reset(xua_uac_state_t *st, bool high_speed);

#endif /* !__XC__ */

#ifdef __cplusplus
}
#endif

#endif /* XUA_UAC_COMMON_H */
