// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_uac1_function.h
 * @brief USB Audio Class 1.0 function (for use with xua_usb_device.h).
 *
 * UAC1 runs at full-speed only. It can be the whole device, or the
 * full-speed fallback of a UAC2 device (see xua_ep0_config_t::runtime_fs).
 *
 * Topology (entity IDs as in previous lib_xua releases):
 *
 *   USB OUT: [IT 1 USB streaming] -> [FU 10] -> [OT 6 speaker]
 *   USB IN:  [IT 2 microphone] -> [FU 11] -> [OT 7 USB streaming]
 *
 * Sample rates are a discrete list in the format descriptors and are set
 * per endpoint. An explicit feedback endpoint (10.14) is used for
 * asynchronous OUT streams.
 */
#ifndef XUA_UAC1_FUNCTION_H
#define XUA_UAC1_FUNCTION_H

#include <stdint.h>
#include <stdbool.h>
#include "xua_usb_device.h"
#include "xua_uac_common.h"

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(__XC__)

/* Entity IDs */
#define XUA_UAC1_ID_IT_USB_OUT      (1)
#define XUA_UAC1_ID_FU_OUT          (10)
#define XUA_UAC1_ID_OT_OUT          (6)
#define XUA_UAC1_ID_IT_IN           (2)
#define XUA_UAC1_ID_FU_IN           (11)
#define XUA_UAC1_ID_OT_USB_IN       (7)

/** Max sample rates in the discrete list */
#define XUA_UAC1_MAX_RATES          (9)

typedef struct
{
    xua_uac_dir_config_t out;           /**< Host -> device */
    xua_uac_dir_config_t in;            /**< Device -> host */
    uint32_t min_rate, max_rate;        /**< Standard rates in this range are offered */
    uint32_t default_rate;
    bool     async;                     /**< Asynchronous (else synchronous) endpoints */
    bool     feedback_ep;               /**< Explicit feedback endpoint for OUT */
    const char *function_name;          /**< AC interface string */
    uint16_t vol_min, vol_max, vol_res; /**< Volume range, 1/256 dB */
} xua_uac1_config_t;

/** UAC1 function instance. */
typedef struct
{
    xua_usb_function_t fn;              /**< Must be first */
    const xua_uac1_config_t *cfg;

    /* Allocated by describe() */
    uint8_t if_control, if_out, if_in;
    uint8_t ep_out, ep_in, ep_fb;

    xua_uac_state_t st;                 /**< Streams, rate and volume state */
} xua_uac1_function_t;

/** Initialise a UAC1 function instance. */
void xua_uac1_function_init(xua_uac1_function_t *f, const xua_uac1_config_t *cfg,
                            unsigned c_stream_ctl, volatile uint32_t *vol_out, volatile uint32_t *vol_in);

/**
 * The discrete rate list advertised for @p cfg. At least three entries are
 * always listed (repeating the maximum) to avoid Windows enumeration issues.
 * @return number of entries written to @p rates
 */
unsigned xua_uac1_rate_list(const xua_uac1_config_t *cfg, uint32_t rates[XUA_UAC1_MAX_RATES]);

/** Max packet size (bytes) of a streaming endpoint for one direction/format. */
uint16_t xua_uac1_max_packet(const xua_uac1_config_t *cfg, const xua_uac_dir_config_t *dir, uint8_t subslot_bytes);

#endif /* !__XC__ */

#ifdef __cplusplus
}
#endif

#endif /* XUA_UAC1_FUNCTION_H */
