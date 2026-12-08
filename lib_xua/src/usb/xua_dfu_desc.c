// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_dfu_desc.c
 * @brief Descriptor generation for the DFU run-time function. Pure C.
 */
#include <string.h>
#include "xua_dfu_function.h"

#define DFU_CLASS               (0xFE)  /* Application specific */
#define DFU_SUBCLASS            (0x01)
#define DFU_PROTOCOL_RUNTIME    (0x01)
#define DFU_PROTOCOL_DFU_MODE   (0x02)
#define DFU_DESC_FUNCTIONAL     (0x21)
#define DFU_ATTR_CAN_DOWNLOAD   (0x01)
#define DFU_ATTR_CAN_UPLOAD     (0x02)
#define DFU_ATTR_MANIFEST_TOL   (0x04)
#define DFU_ATTR_WILL_DETACH    (0x08)

XUA_FN_REQUEST int xua_dfu_request(xua_usb_function_t *f, struct xua_ep0 *ep0, const struct USB_SetupPacket *sp);

static XUA_FN_DESCRIBE void dfu_describe(xua_usb_function_t *fn, xua_desc_builder_t *b)
{
    xua_dfu_function_t *f = (xua_dfu_function_t *)fn;

    f->interface = xua_desc_alloc_interface(b);
    xua_desc_interface(b, f->interface, 0, 0, DFU_CLASS, DFU_SUBCLASS,
                       f->dfu_mode ? DFU_PROTOCOL_DFU_MODE : DFU_PROTOCOL_RUNTIME,
                       xua_desc_string(b, f->name));

    xua_desc_u8(b, 9);
    xua_desc_u8(b, DFU_DESC_FUNCTIONAL);
    xua_desc_u8(b, DFU_ATTR_CAN_DOWNLOAD | DFU_ATTR_CAN_UPLOAD | DFU_ATTR_MANIFEST_TOL | DFU_ATTR_WILL_DETACH);
    xua_desc_u16(b, f->detach_timeout_ms);
    xua_desc_u16(b, f->transfer_size);
    xua_desc_u16(b, 0x0110);            /* bcdDFUVersion */
}

void xua_dfu_function_init(xua_dfu_function_t *f, const char *name, const char *winusb_guid,
                           unsigned c_stream_ctl, unsigned dfu_interface, bool dfu_mode)
{
    memset(f, 0, sizeof(*f));
    f->fn.winusb_guid = winusb_guid;
    f->dfu_mode = dfu_mode;
    f->fn.describe = dfu_describe;
    f->fn.request = xua_dfu_request;
    f->name = name;
    f->detach_timeout_ms = 250;
    f->transfer_size = 64;
    f->c_stream_ctl = c_stream_ctl;
    f->dfu_interface = dfu_interface;
}
