// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_usb_device.h
 * @brief Composable USB device: a device is a list of functions.
 *
 * A function (UAC2 audio, DFU, HID, MIDI, a vendor interface...) supplies:
 *   - describe(): append its descriptors, allocating interface numbers,
 *                 endpoint addresses and strings from the builder
 *   - request():  handle control requests addressed to its interfaces,
 *                 entities or endpoints (return XUA_REQ_NOT_HANDLED if not
 *                 for it)
 *   - bus_reset(): optional
 *
 * Endpoint 0 builds the descriptors for the bus speed in use and offers each
 * request to the functions in turn. Adding a function to a device is one
 * line; nothing in the core needs to change.
 *
 * Example: a composite audio + DFU + vendor control device
 *
 *     static xua_uac2_function_t audio;    // configured with xua_uac2_config_t
 *     static xua_dfu_function_t dfu;
 *     static my_vendor_function_t vendor;  // your own xua_usb_function_t
 *     static xua_usb_function_t *const fns[] = { &audio.fn, &dfu.fn, &vendor.fn };
 *     static const xua_usb_device_config_t dev = {
 *         .vid = 0x20B1, .pid = 0x0018, .manufacturer = "XMOS", .product = "My device",
 *         .functions = fns, .n_functions = 3, ... };
 */
#ifndef XUA_USB_DEVICE_H
#define XUA_USB_DEVICE_H

#include <stdint.h>
#include <stdbool.h>
#include "xua_fptrgroup.h"

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(__XC__)

#include "xua_usb_desc.h"

struct USB_SetupPacket;
struct xua_ep0;

/** request() return value when the request was not for this function. */
#define XUA_REQ_NOT_HANDLED     (-1000)

#define XUA_FN_DESCRIBE         XUA_FPTRGROUP("xua_fn_describe")
#define XUA_FN_REQUEST          XUA_FPTRGROUP("xua_fn_request")
#define XUA_FN_BUS_RESET        XUA_FPTRGROUP("xua_fn_bus_reset")

typedef struct xua_usb_function xua_usb_function_t;

struct xua_usb_function
{
    /** Append descriptors for the current bus speed (b->high_speed). */
    XUA_FN_DESCRIBE void (*describe)(xua_usb_function_t *f, xua_desc_builder_t *b);

    /**
     * Handle a control request. Returns an XUD_Result_t if handled, or
     * XUA_REQ_NOT_HANDLED. May be NULL.
     */
    XUA_FN_REQUEST int (*request)(xua_usb_function_t *f, struct xua_ep0 *ep0,
                                  const struct USB_SetupPacket *sp);

    /** USB bus reset / speed change. May be NULL. */
    XUA_FN_BUS_RESET void (*bus_reset)(xua_usb_function_t *f, bool high_speed);

    /** If set, Windows binds WinUSB to this function's first interface with
     *  this DeviceInterfaceGUID (via MS OS 2.0 descriptors), e.g. for DFU. */
    const char *winusb_guid;

    /* Filled in by describe() */
    uint8_t first_interface;
    uint8_t n_interfaces;
};

/** Device level configuration. */
typedef struct
{
    uint16_t vid;
    uint16_t pid;
    uint16_t bcd_device;
    const char *manufacturer;
    const char *product;
    const char *serial;                     /**< NULL or "" for none */
    bool     self_powered;
    uint16_t max_power_ma;
    bool     misc_class;                    /**< Device class EF/02/01 (IAD); else 0/0/0 */
    uint8_t  msos_vendor_code;              /**< bRequest for MS OS 2.0 descriptor requests */
    xua_usb_function_t *const *functions;
    uint8_t  n_functions;
} xua_usb_device_config_t;

#define XUA_USB_MAX_MSOS_FUNCTIONS  (4)
#define XUA_USB_MAX_MSOS_BYTES      (18 + XUA_USB_MAX_MSOS_FUNCTIONS * 160)

/** XUD reads control transfer buffers a word at a time: keep them aligned. */
#define XUA_USB_ALIGNED     __attribute__((aligned(4)))

/** The complete descriptor set for one bus speed. */
typedef struct
{
    uint8_t  device[18] XUA_USB_ALIGNED;
    uint8_t *config;
    uint16_t config_len;
    const char *strings[XUA_USB_MAX_STRINGS];   /**< [0] = language ID */
    uint8_t  n_strings;
    uint8_t  bos[33] XUA_USB_ALIGNED;                           /**< BOS with MS OS 2.0 platform capability */
    uint16_t bos_len;                           /**< 0 if no function needs WinUSB */
    uint8_t  msos[XUA_USB_MAX_MSOS_BYTES] XUA_USB_ALIGNED;      /**< MS OS 2.0 descriptor set */
    uint16_t msos_len;
} xua_usb_descriptors_t;

/**
 * Build device and configuration descriptors for one bus speed.
 *
 * @param cfg_buf  Storage for the configuration descriptor (word aligned)
 * @return false if @p cfg_buf or the string table was too small
 */
bool xua_usb_build_descriptors(const xua_usb_device_config_t *dev, bool high_speed,
                               uint8_t *cfg_buf, uint16_t cfg_cap,
                               xua_usb_descriptors_t *out);

#endif /* !__XC__ */

#ifdef __cplusplus
}
#endif

#endif /* XUA_USB_DEVICE_H */
