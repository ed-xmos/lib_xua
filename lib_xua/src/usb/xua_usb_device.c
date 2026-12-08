// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
#include <string.h>
#include "xua_usb_device.h"

bool xua_usb_build_descriptors(const xua_usb_device_config_t *dev, bool high_speed,
                               uint8_t *cfg_buf, uint16_t cfg_cap,
                               xua_usb_descriptors_t *out)
{
    xua_desc_builder_t b;
    memset(out, 0, sizeof(*out));
    xua_desc_init(&b, cfg_buf, cfg_cap, out->strings, XUA_USB_MAX_STRINGS, high_speed);

    /* Device-level strings first so they get the lowest indices */
    const uint8_t i_manufacturer = xua_desc_string(&b, dev->manufacturer);
    const uint8_t i_product = xua_desc_string(&b, dev->product);
    const uint8_t i_serial = xua_desc_string(&b, dev->serial);

    const uint8_t attributes = 0x80 | (dev->self_powered ? 0x40 : 0);
    const uint16_t cfg = xua_desc_config_begin(&b, attributes, dev->max_power_ma);

    for (uint8_t i = 0; i < dev->n_functions; i++)
    {
        xua_usb_function_t *f = dev->functions[i];
        const uint8_t first = b.n_interfaces;
        f->describe(f, &b);
        f->first_interface = first;
        f->n_interfaces = (uint8_t)(b.n_interfaces - first);
    }
    xua_desc_config_end(&b, cfg);

    /* Miscellaneous class / IAD: correct for any composite (and for UAC2) */
    const xua_device_desc_t d = {
        .bcd_usb = dev->bos ? 0x0201 : 0x0200,
        .device_class = 0xEF,
        .device_subclass = 0x02,
        .device_protocol = 0x01,
        .vid = dev->vid,
        .pid = dev->pid,
        .bcd_device = dev->bcd_device,
        .i_manufacturer = i_manufacturer,
        .i_product = i_product,
        .i_serial = i_serial,
    };
    xua_desc_device(out->device, &d);

    out->config = cfg_buf;
    out->config_len = b.len;
    out->n_strings = b.n_strings;
    return !b.overflow;
}
