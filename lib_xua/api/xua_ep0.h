// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_ep0.h
 * @brief USB Endpoint 0 for a device made of xua_usb_function_t functions.
 *
 * Request dispatch order:
 *   1. each function's request() hook (first one that handles it wins)
 *   2. BOS / MS OS 2.0 descriptor requests (if any function asked for WinUSB)
 *   3. standard requests (lib_xud USB_StandardRequests) using the descriptors
 *      built for the current bus speed
 *
 * Helpers below let function request handlers read naturally:
 *
 *     case SET_CUR:
 *         if (xua_ep0_get_data(ep0, buf, &len) != XUD_RES_OKAY) return ...;
 *         ...
 *         return xua_ep0_ack(ep0);
 *     case GET_CUR:
 *         return xua_ep0_send(ep0, buf, 4, sp->wLength);
 */
#ifndef XUA_EP0_H
#define XUA_EP0_H

#include <stdint.h>
#include <stdbool.h>
#include <xccompat.h>
#include "xua_usb_device.h"

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(__XC__)
#include "xud.h"

typedef struct xua_ep0
{
    XUD_ep ep_out;
    XUD_ep ep_in;
    XUD_BusSpeed_t speed;
    bool   configured;
} xua_ep0_t;

/** Receive the data stage of a host-to-device request. */
static inline XUD_Result_t xua_ep0_get_data(xua_ep0_t *ep0, void *buf, unsigned *len)
{
    return XUD_GetBuffer(ep0->ep_out, (unsigned char *)buf, len);
}

/** Send the data stage of a device-to-host request (truncated to wLength). */
static inline XUD_Result_t xua_ep0_send(xua_ep0_t *ep0, const void *buf, unsigned len, unsigned w_length)
{
    return XUD_DoGetRequest(ep0->ep_out, ep0->ep_in, (unsigned char *)buf, len, w_length);
}

/** Send the (zero length) status stage of a host-to-device request. */
static inline XUD_Result_t xua_ep0_ack(xua_ep0_t *ep0)
{
    return XUD_DoSetRequestStatus(ep0->ep_in);
}

static inline bool xua_ep0_is_hs(const xua_ep0_t *ep0)
{
    return ep0->speed == XUD_SPEED_HS;
}

/* Setup packet field helpers */
#define XUA_REQ_DIR_IN(sp)      ((sp)->bmRequestType.Direction == USB_BM_REQTYPE_DIRECTION_D2H)
#define XUA_REQ_TYPE(sp)        ((sp)->bmRequestType.Type)
#define XUA_REQ_RECIPIENT(sp)   ((sp)->bmRequestType.Recipient)
#define XUA_REQ_INTERFACE(sp)   ((sp)->wIndex & 0xff)
#define XUA_REQ_ENTITY(sp)      ((sp)->wIndex >> 8)

/**
 * Devices presented by Endpoint 0. The run-time device is used normally;
 * runtime_fs (if set) instead when enumerated at full-speed, e.g. a UAC1
 * fallback for a UAC2 device; the DFU-mode device once lib_dfu reports DFU
 * mode is active.
 */
typedef struct
{
    const xua_usb_device_config_t *runtime;
    const xua_usb_device_config_t *runtime_fs;  /**< NULL: use runtime at full-speed too */
    const xua_usb_device_config_t *dfu_mode;    /**< NULL if no DFU */
    unsigned dfu_interface;                     /**< lib_dfu client interface (0 if none) */
} xua_ep0_config_t;

/** Endpoint 0 task. Never returns. */
void xua_ep0_task(const xua_ep0_config_t *cfg, chanend c_ep0_out, chanend c_ep0_in);

#endif /* !__XC__ */

/** True when enumerated at high-speed (safe to call from any thread). */
#if !defined(__XC__)
bool xua_ep0_is_high_speed(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* XUA_EP0_H */
