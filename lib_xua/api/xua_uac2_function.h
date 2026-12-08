// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_uac2_function.h
 * @brief USB Audio Class 2.0 function (for use with xua_usb_device.h).
 *
 * Topology (entity IDs as in previous lib_xua releases so host side tools
 * keep working):
 *
 *   [Clock source 41] -> [Clock selector 40] -> clocks every terminal
 *
 *   USB OUT: [IT 2 USB streaming] -> [FU 10] -> [OT 20 speaker]
 *   USB IN:  [IT 1 microphone]    -> [FU 11] -> [OT 22 USB streaming]
 *
 * One AudioControl interface, one AudioStreaming interface per direction
 * with one alternate setting per entry in the format lists, and an explicit
 * feedback endpoint for asynchronous OUT streams.
 */
#ifndef XUA_UAC2_FUNCTION_H
#define XUA_UAC2_FUNCTION_H

#include <stdint.h>
#include <stdbool.h>
#include "xua_usb_device.h"

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(__XC__)

/* Entity IDs */
#define XUA_UAC2_ID_IT_USB_OUT      (2)
#define XUA_UAC2_ID_FU_OUT          (10)
#define XUA_UAC2_ID_OT_OUT          (20)
#define XUA_UAC2_ID_IT_IN           (1)
#define XUA_UAC2_ID_FU_IN           (11)
#define XUA_UAC2_ID_OT_USB_IN       (22)
#define XUA_UAC2_ID_CLKSEL          (40)
#define XUA_UAC2_ID_CLKSRC_INT      (41)

#define XUA_UAC2_MAX_FORMATS        (3)
#define XUA_UAC2_MAX_CHANS          (32)

/** One alternate setting of a streaming interface. */
typedef struct
{
    uint8_t subslot_bytes;      /**< 2, 3 or 4 */
    uint8_t resolution_bits;    /**< e.g. 16, 24, 32 */
} xua_uac2_format_t;

/** One direction of the audio function. */
typedef struct
{
    uint8_t  chans;                     /**< 0 to omit this direction */
    uint8_t  n_formats;
    xua_uac2_format_t formats[XUA_UAC2_MAX_FORMATS];
    uint32_t channel_config;            /**< bmChannelConfig (spatial locations) */
    uint16_t terminal_type;             /**< e.g. 0x0301 speaker, 0x0201 microphone */
    bool     volume;                    /**< Feature unit with mute + volume */
    const char *interface_name;         /**< AS interface string */
    const char *terminal_name;          /**< USB streaming terminal string */
    const char *channel_names[XUA_UAC2_MAX_CHANS];  /**< Consecutive strings, may be NULL */
} xua_uac2_dir_config_t;

typedef struct
{
    xua_uac2_dir_config_t out;          /**< Host -> device */
    xua_uac2_dir_config_t in;           /**< Device -> host */
    uint32_t min_rate, max_rate;        /**< Supported range */
    uint32_t max_rate_fs;               /**< Max rate at full-speed */
    uint32_t default_rate;
    bool     async;                     /**< Asynchronous (else synchronous) endpoints */
    bool     feedback_ep;               /**< Explicit feedback endpoint for OUT */
    const char *function_name;          /**< AC interface string */
    const char *clock_selector_name;
    const char *clock_source_name;
    uint16_t vol_min, vol_max, vol_res; /**< Volume range, 1/256 dB */
} xua_uac2_config_t;

/** UAC2 function instance. */
typedef struct
{
    xua_usb_function_t fn;              /**< Must be first */
    const xua_uac2_config_t *cfg;
    unsigned c_stream_ctl;              /**< Channel end to xua_buffer_task (stream control) */
    volatile uint32_t *vol_out;         /**< Q3.29 multipliers per OUT channel */
    volatile uint32_t *vol_in;          /**< Q3.29 multipliers per IN channel */

    /* Allocated by describe() */
    uint8_t if_control, if_out, if_in;
    uint8_t ep_out, ep_in, ep_fb;

    /* Run-time state */
    uint32_t sample_rate;
    uint8_t  alt_out, alt_in;
    bool     high_speed;
    int16_t  vols_out[XUA_UAC2_MAX_CHANS + 1];  /**< [0] = master, 1/256 dB */
    uint8_t  mutes_out[XUA_UAC2_MAX_CHANS + 1];
    int16_t  vols_in[XUA_UAC2_MAX_CHANS + 1];
    uint8_t  mutes_in[XUA_UAC2_MAX_CHANS + 1];
} xua_uac2_function_t;

/** Initialise a UAC2 function instance. */
void xua_uac2_function_init(xua_uac2_function_t *f, const xua_uac2_config_t *cfg,
                            unsigned c_stream_ctl, volatile uint32_t *vol_out, volatile uint32_t *vol_in);

/** Max packet size (bytes) of a streaming endpoint for one direction/format. */
uint16_t xua_uac2_max_packet(const xua_uac2_config_t *cfg, const xua_uac2_dir_config_t *dir,
                             uint8_t subslot_bytes, bool high_speed);

#endif /* !__XC__ */

#ifdef __cplusplus
}
#endif

#endif /* XUA_UAC2_FUNCTION_H */
