// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
#include <string.h>
#include "xua_usb_device.h"

/* ------------------------------------------------ MS OS 2.0 descriptors */

#define MSOS_SET_HEADER         (0x00)
#define MSOS_SUBSET_CONFIG      (0x01)
#define MSOS_SUBSET_FUNCTION    (0x02)
#define MSOS_COMPATIBLE_ID      (0x03)
#define MSOS_REG_PROPERTY       (0x04)
#define MSOS_WINDOWS_8_1        (0x06030000)
#define MSOS_GUID_CHARS         (38)    /* "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" */

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }

/* WinUSB compatible ID + DeviceInterfaceGUIDs property: 152 bytes */
static uint16_t msos_winusb(uint8_t *p, const char *guid)
{
    static const char name[] = "DeviceInterfaceGUIDs";
    uint8_t *q = p;

    put16(q, 20); put16(q + 2, MSOS_COMPATIBLE_ID);
    memset(q + 4, 0, 16);
    memcpy(q + 4, "WINUSB", 6);
    q += 20;

    const uint16_t name_len = (uint16_t)(sizeof(name) * 2);           /* UTF-16 incl. NUL */
    const uint16_t data_len = (MSOS_GUID_CHARS + 2) * 2;              /* REG_MULTI_SZ: 2 NULs */
    put16(q, (uint16_t)(10 + name_len + data_len));
    put16(q + 2, MSOS_REG_PROPERTY);
    put16(q + 4, 7);                                                  /* REG_MULTI_SZ */
    put16(q + 6, name_len);
    q += 8;
    for (unsigned i = 0; i < sizeof(name); i++, q += 2) { q[0] = (uint8_t)name[i]; q[1] = 0; }
    put16(q, data_len);
    q += 2;
    memset(q, 0, data_len);
    for (unsigned i = 0; i < MSOS_GUID_CHARS && guid[i]; i++) { q[2 * i] = (uint8_t)guid[i]; }
    q += data_len;
    return (uint16_t)(q - p);
}

static void build_msos(const xua_usb_device_config_t *dev, xua_usb_descriptors_t *out, uint8_t n_interfaces)
{
    unsigned n_winusb = 0;
    for (uint8_t i = 0; i < dev->n_functions; i++)
    {
        n_winusb += dev->functions[i]->winusb_guid != 0;
    }
    if (n_winusb == 0 || n_winusb > XUA_USB_MAX_MSOS_FUNCTIONS)
    {
        return;
    }

    uint8_t *p = out->msos;
    put16(p, 10); put16(p + 2, MSOS_SET_HEADER); put32(p + 4, MSOS_WINDOWS_8_1);
    uint8_t *q = p + 10;

    if (n_interfaces == 1)
    {
        /* Single interface device: features apply to the whole device */
        for (uint8_t i = 0; i < dev->n_functions; i++)
        {
            if (dev->functions[i]->winusb_guid)
            {
                q += msos_winusb(q, dev->functions[i]->winusb_guid);
                break;
            }
        }
    }
    else
    {
        uint8_t *cfg = q;
        put16(cfg, 8); put16(cfg + 2, MSOS_SUBSET_CONFIG); cfg[4] = 0; cfg[5] = 0;
        q += 8;
        for (uint8_t i = 0; i < dev->n_functions; i++)
        {
            const xua_usb_function_t *f = dev->functions[i];
            if (!f->winusb_guid)
            {
                continue;
            }
            uint8_t *fn = q;
            q += 8;
            q += msos_winusb(q, f->winusb_guid);
            put16(fn, 8); put16(fn + 2, MSOS_SUBSET_FUNCTION);
            fn[4] = f->first_interface; fn[5] = 0;
            put16(fn + 6, (uint16_t)(q - fn));
        }
        put16(cfg + 6, (uint16_t)(q - cfg));
    }
    out->msos_len = (uint16_t)(q - p);
    put16(p + 8, out->msos_len);

    /* BOS: header + MS OS 2.0 platform capability */
    static const uint8_t msos_uuid[16] = {0xDF, 0x60, 0xDD, 0xD8, 0x89, 0x45, 0xC7, 0x4C,
                                          0x9C, 0xD2, 0x65, 0x9D, 0x9E, 0x64, 0x8A, 0x9F};
    uint8_t *b = out->bos;
    b[0] = 5; b[1] = 0x0F; put16(b + 2, 33); b[4] = 1;
    b += 5;
    b[0] = 28; b[1] = 0x10; b[2] = 0x05; b[3] = 0;     /* Device capability: platform */
    memcpy(b + 4, msos_uuid, 16);
    put32(b + 20, MSOS_WINDOWS_8_1);
    put16(b + 24, out->msos_len);
    b[26] = dev->msos_vendor_code;
    b[27] = 0;                                          /* bAltEnumCode */
    out->bos_len = 33;
}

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

    build_msos(dev, out, b.n_interfaces);

    /* Miscellaneous class / IAD for composites (and UAC2); else per interface */
    const xua_device_desc_t d = {
        .bcd_usb = out->bos_len ? 0x0201 : 0x0200,
        .device_class = dev->misc_class ? 0xEF : 0,
        .device_subclass = dev->misc_class ? 0x02 : 0,
        .device_protocol = dev->misc_class ? 0x01 : 0,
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
