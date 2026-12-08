// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_usb_desc.h
 * @brief Run-time USB descriptor builder.
 *
 * Descriptors are generated at start-up by appending fields to a buffer,
 * rather than declared as large #if-laden static structures. Each USB
 * function (audio, DFU, HID, MIDI, vendor...) appends its own descriptors
 * and allocates its interface numbers, endpoint addresses and string indices
 * from the builder, so functions can be freely combined into composite
 * devices.
 *
 * Pure C with no hardware dependencies (unit tested on the host).
 */
#ifndef XUA_USB_DESC_H
#define XUA_USB_DESC_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Standard descriptor types */
#define XUA_DESC_DEVICE             (0x01)
#define XUA_DESC_CONFIGURATION      (0x02)
#define XUA_DESC_STRING             (0x03)
#define XUA_DESC_INTERFACE          (0x04)
#define XUA_DESC_ENDPOINT           (0x05)
#define XUA_DESC_IAD                (0x0B)
#define XUA_DESC_BOS                (0x0F)
#define XUA_DESC_CS_INTERFACE       (0x24)
#define XUA_DESC_CS_ENDPOINT        (0x25)

/* Endpoint attributes */
#define XUA_EP_ISO                  (0x01)
#define XUA_EP_BULK                 (0x02)
#define XUA_EP_INT                  (0x03)
#define XUA_EP_SYNC_ASYNC           (0x04)
#define XUA_EP_SYNC_ADAPTIVE        (0x08)
#define XUA_EP_SYNC_SYNC            (0x0C)
#define XUA_EP_USAGE_FEEDBACK       (0x10)

#define XUA_EP_DIR_IN               (0x80)

/** Max strings a device may define (including index 0, the language ID). */
#define XUA_USB_MAX_STRINGS         (32)

typedef struct
{
    uint8_t *buf;
    uint16_t cap;
    uint16_t len;
    bool     overflow;          /**< Set if anything did not fit */
    bool     high_speed;        /**< Building the high-speed variant */

    uint8_t  n_interfaces;      /**< Interface numbers allocated so far */
    uint8_t  next_ep_out;       /**< Next free OUT endpoint number */
    uint8_t  next_ep_in;        /**< Next free IN endpoint number */

    const char **strings;       /**< String table: [0] = language ID */
    uint8_t  n_strings;
    uint8_t  max_strings;
} xua_desc_builder_t;

/**
 * Start building.
 * @param strings      String table storage; strings[0] is set to the US English language ID
 * @param max_strings  Size of @p strings
 */
void xua_desc_init(xua_desc_builder_t *b, uint8_t *buf, uint16_t cap,
                   const char **strings, uint8_t max_strings, bool high_speed);

/* ---- primitive writers ---- */
void xua_desc_u8(xua_desc_builder_t *b, uint8_t v);
void xua_desc_u16(xua_desc_builder_t *b, uint16_t v);
void xua_desc_u24(xua_desc_builder_t *b, uint32_t v);
void xua_desc_u32(xua_desc_builder_t *b, uint32_t v);
/** Overwrite a previously written 16-bit field at byte offset @p at. */
void xua_desc_patch_u16(xua_desc_builder_t *b, uint16_t at, uint16_t v);
/** Overwrite a previously written byte at offset @p at. */
void xua_desc_patch_u8(xua_desc_builder_t *b, uint16_t at, uint8_t v);

/* ---- resource allocation ---- */
uint8_t xua_desc_alloc_interface(xua_desc_builder_t *b);
uint8_t xua_desc_alloc_ep_out(xua_desc_builder_t *b);           /**< Returns address, e.g. 0x01 */
uint8_t xua_desc_alloc_ep_in(xua_desc_builder_t *b);            /**< Returns address, e.g. 0x81 */
/** Add a string, returning its index (0 for NULL or ""). Identical strings share an index. */
uint8_t xua_desc_string(xua_desc_builder_t *b, const char *s);

/**
 * Add @p n strings at consecutive indices (no sharing), as required by e.g.
 * UAC2 iChannelNames. Returns the first index, or 0 if any entry is NULL.
 */
uint8_t xua_desc_string_block(xua_desc_builder_t *b, const char *const *s, uint8_t n);

/* ---- standard descriptors ---- */

/**
 * Device descriptor. Written to its own buffer (it is not part of the
 * configuration).
 */
typedef struct
{
    uint16_t bcd_usb;
    uint8_t  device_class, device_subclass, device_protocol;
    uint16_t vid, pid, bcd_device;
    uint8_t  i_manufacturer, i_product, i_serial;
} xua_device_desc_t;

void xua_desc_device(uint8_t out[18], const xua_device_desc_t *d);

/** Begin a configuration descriptor; returns its offset for xua_desc_config_end(). */
uint16_t xua_desc_config_begin(xua_desc_builder_t *b, uint8_t attributes, uint16_t max_power_ma);
/** Patch wTotalLength and bNumInterfaces. */
void xua_desc_config_end(xua_desc_builder_t *b, uint16_t at);

void xua_desc_iad(xua_desc_builder_t *b, uint8_t first_if, uint8_t count,
                  uint8_t cls, uint8_t subclass, uint8_t protocol, uint8_t i_function);

void xua_desc_interface(xua_desc_builder_t *b, uint8_t number, uint8_t alt, uint8_t n_eps,
                        uint8_t cls, uint8_t subclass, uint8_t protocol, uint8_t i_interface);

void xua_desc_endpoint(xua_desc_builder_t *b, uint8_t address, uint8_t attributes,
                       uint16_t max_packet, uint8_t interval);

/** Begin a descriptor whose bLength is patched by xua_desc_end(). Returns its offset. */
uint16_t xua_desc_begin(xua_desc_builder_t *b, uint8_t type);
void xua_desc_end(xua_desc_builder_t *b, uint16_t at);

#ifdef __cplusplus
}
#endif

#endif /* XUA_USB_DESC_H */
