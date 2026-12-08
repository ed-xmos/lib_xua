// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_dfu_function.h
 * @brief USB DFU 1.1 run-time interface (for use with xua_usb_device.h).
 *
 * Requests are passed to lib_dfu. Before the first DFU class request the
 * audio path is told to stop (XUA_AUDIO_STOP_FOR_DFU) so flash can be used.
 */
#ifndef XUA_DFU_FUNCTION_H
#define XUA_DFU_FUNCTION_H

#include <stdint.h>
#include <stdbool.h>
#include "xua_usb_device.h"

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(__XC__)

typedef struct
{
    xua_usb_function_t fn;          /**< Must be first */
    const char *name;               /**< Interface string */
    uint16_t detach_timeout_ms;
    uint16_t transfer_size;
    unsigned c_stream_ctl;          /**< To stop audio before DFU (0 if none) */
    unsigned dfu_interface;         /**< lib_dfu client interface (XC interface passed as resource) */
    bool     dfu_mode;              /**< Describe as the DFU-mode (not run-time) interface */
    uint8_t  interface;             /**< Allocated by describe() */
    bool     audio_stopped;
} xua_dfu_function_t;

/**
 * @param winusb_guid  DeviceInterfaceGUID so Windows binds WinUSB (NULL for none)
 * @param dfu_mode     true for the instance used once the device has entered DFU mode
 */
void xua_dfu_function_init(xua_dfu_function_t *f, const char *name, const char *winusb_guid,
                           unsigned c_stream_ctl, unsigned dfu_interface, bool dfu_mode);

#endif /* !__XC__ */

#ifdef __cplusplus
}
#endif

#endif /* XUA_DFU_FUNCTION_H */
