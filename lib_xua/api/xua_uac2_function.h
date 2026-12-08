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
#include "xua_uac_common.h"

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

#define XUA_UAC2_MAX_FORMATS        XUA_UAC_MAX_FORMATS
#define XUA_UAC2_MAX_CHANS          XUA_UAC_MAX_CHANS

/* Stream descriptions are shared with UAC1 (see xua_uac_common.h) */
typedef xua_uac_format_t xua_uac2_format_t;
typedef xua_uac_dir_config_t xua_uac2_dir_config_t;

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

    /* Allocated by describe() */
    uint8_t if_control, if_out, if_in;
    uint8_t ep_out, ep_in, ep_fb;

    xua_uac_state_t st;                 /**< Streams, rate and volume state */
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
