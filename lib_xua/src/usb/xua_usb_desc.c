// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
#include <string.h>
#include "xua_usb_desc.h"

static const char lang_id_us_english[] = "\x09\x04";

void xua_desc_init(xua_desc_builder_t *b, uint8_t *buf, uint16_t cap,
                   const char **strings, uint8_t max_strings, bool high_speed)
{
    memset(b, 0, sizeof(*b));
    b->buf = buf;
    b->cap = cap;
    b->high_speed = high_speed;
    b->next_ep_out = 1;
    b->next_ep_in = 1;
    b->strings = strings;
    b->max_strings = max_strings;
    if (strings && max_strings)
    {
        strings[0] = lang_id_us_english;
        b->n_strings = 1;
    }
}

void xua_desc_u8(xua_desc_builder_t *b, uint8_t v)
{
    if (b->len >= b->cap)
    {
        b->overflow = true;
        return;
    }
    b->buf[b->len++] = v;
}

void xua_desc_u16(xua_desc_builder_t *b, uint16_t v)
{
    xua_desc_u8(b, (uint8_t)v);
    xua_desc_u8(b, (uint8_t)(v >> 8));
}

void xua_desc_u24(xua_desc_builder_t *b, uint32_t v)
{
    xua_desc_u16(b, (uint16_t)v);
    xua_desc_u8(b, (uint8_t)(v >> 16));
}

void xua_desc_u32(xua_desc_builder_t *b, uint32_t v)
{
    xua_desc_u16(b, (uint16_t)v);
    xua_desc_u16(b, (uint16_t)(v >> 16));
}

void xua_desc_patch_u8(xua_desc_builder_t *b, uint16_t at, uint8_t v)
{
    if (at < b->len)
    {
        b->buf[at] = v;
    }
}

void xua_desc_patch_u16(xua_desc_builder_t *b, uint16_t at, uint16_t v)
{
    xua_desc_patch_u8(b, at, (uint8_t)v);
    xua_desc_patch_u8(b, at + 1, (uint8_t)(v >> 8));
}

uint8_t xua_desc_alloc_interface(xua_desc_builder_t *b)
{
    return b->n_interfaces++;
}

uint8_t xua_desc_alloc_ep_out(xua_desc_builder_t *b)
{
    return b->next_ep_out++;
}

uint8_t xua_desc_alloc_ep_in(xua_desc_builder_t *b)
{
    return (uint8_t)(XUA_EP_DIR_IN | b->next_ep_in++);
}

uint8_t xua_desc_string(xua_desc_builder_t *b, const char *s)
{
    if (s == 0 || s[0] == '\0' || b->strings == 0)
    {
        return 0;
    }
    for (uint8_t i = 1; i < b->n_strings; i++)
    {
        if (strcmp(b->strings[i], s) == 0)
        {
            return i;
        }
    }
    if (b->n_strings >= b->max_strings)
    {
        b->overflow = true;
        return 0;
    }
    b->strings[b->n_strings] = s;
    return b->n_strings++;
}

uint8_t xua_desc_string_block(xua_desc_builder_t *b, const char *const *s, uint8_t n)
{
    if (n == 0 || b->strings == 0)
    {
        return 0;
    }
    for (uint8_t i = 0; i < n; i++)
    {
        if (s[i] == 0)
        {
            return 0;
        }
    }
    /* Reuse an identical run if one exists (keeps tables small when the same
     * names are used in both directions) */
    for (uint8_t first = 1; first + n <= b->n_strings; first++)
    {
        uint8_t k = 0;
        while (k < n && strcmp(b->strings[first + k], s[k]) == 0)
        {
            k++;
        }
        if (k == n)
        {
            return first;
        }
    }
    if (b->n_strings + n > b->max_strings)
    {
        b->overflow = true;
        return 0;
    }
    const uint8_t first = b->n_strings;
    for (uint8_t i = 0; i < n; i++)
    {
        b->strings[b->n_strings++] = s[i];
    }
    return first;
}

void xua_desc_device(uint8_t out[18], const xua_device_desc_t *d)
{
    out[0] = 18;
    out[1] = XUA_DESC_DEVICE;
    out[2] = (uint8_t)d->bcd_usb;
    out[3] = (uint8_t)(d->bcd_usb >> 8);
    out[4] = d->device_class;
    out[5] = d->device_subclass;
    out[6] = d->device_protocol;
    out[7] = 64;                    /* bMaxPacketSize0 */
    out[8] = (uint8_t)d->vid;
    out[9] = (uint8_t)(d->vid >> 8);
    out[10] = (uint8_t)d->pid;
    out[11] = (uint8_t)(d->pid >> 8);
    out[12] = (uint8_t)d->bcd_device;
    out[13] = (uint8_t)(d->bcd_device >> 8);
    out[14] = d->i_manufacturer;
    out[15] = d->i_product;
    out[16] = d->i_serial;
    out[17] = 1;                    /* bNumConfigurations */
}

uint16_t xua_desc_config_begin(xua_desc_builder_t *b, uint8_t attributes, uint16_t max_power_ma)
{
    const uint16_t at = b->len;
    xua_desc_u8(b, 9);
    xua_desc_u8(b, XUA_DESC_CONFIGURATION);
    xua_desc_u16(b, 0);             /* wTotalLength - patched */
    xua_desc_u8(b, 0);              /* bNumInterfaces - patched */
    xua_desc_u8(b, 1);              /* bConfigurationValue */
    xua_desc_u8(b, 0);              /* iConfiguration */
    xua_desc_u8(b, attributes);
    xua_desc_u8(b, (uint8_t)(max_power_ma / 2));
    return at;
}

void xua_desc_config_end(xua_desc_builder_t *b, uint16_t at)
{
    xua_desc_patch_u16(b, at + 2, (uint16_t)(b->len - at));
    xua_desc_patch_u8(b, at + 4, b->n_interfaces);
}

void xua_desc_iad(xua_desc_builder_t *b, uint8_t first_if, uint8_t count,
                  uint8_t cls, uint8_t subclass, uint8_t protocol, uint8_t i_function)
{
    xua_desc_u8(b, 8);
    xua_desc_u8(b, XUA_DESC_IAD);
    xua_desc_u8(b, first_if);
    xua_desc_u8(b, count);
    xua_desc_u8(b, cls);
    xua_desc_u8(b, subclass);
    xua_desc_u8(b, protocol);
    xua_desc_u8(b, i_function);
}

void xua_desc_interface(xua_desc_builder_t *b, uint8_t number, uint8_t alt, uint8_t n_eps,
                        uint8_t cls, uint8_t subclass, uint8_t protocol, uint8_t i_interface)
{
    xua_desc_u8(b, 9);
    xua_desc_u8(b, XUA_DESC_INTERFACE);
    xua_desc_u8(b, number);
    xua_desc_u8(b, alt);
    xua_desc_u8(b, n_eps);
    xua_desc_u8(b, cls);
    xua_desc_u8(b, subclass);
    xua_desc_u8(b, protocol);
    xua_desc_u8(b, i_interface);
}

void xua_desc_endpoint(xua_desc_builder_t *b, uint8_t address, uint8_t attributes,
                       uint16_t max_packet, uint8_t interval)
{
    xua_desc_u8(b, 7);
    xua_desc_u8(b, XUA_DESC_ENDPOINT);
    xua_desc_u8(b, address);
    xua_desc_u8(b, attributes);
    xua_desc_u16(b, max_packet);
    xua_desc_u8(b, interval);
}

uint16_t xua_desc_begin(xua_desc_builder_t *b, uint8_t type)
{
    const uint16_t at = b->len;
    xua_desc_u8(b, 0);              /* bLength - patched */
    xua_desc_u8(b, type);
    return at;
}

void xua_desc_end(xua_desc_builder_t *b, uint16_t at)
{
    xua_desc_patch_u8(b, at, (uint8_t)(b->len - at));
}
