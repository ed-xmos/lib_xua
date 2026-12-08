// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_audio_if.h
 * @brief Generic synchronous sample exchange between the USB audio buffering
 *        and an audio producer/consumer.
 *
 * The USB side (xua_buffer_task) acts as the server. Any task that runs at the
 * audio sample rate can be the client: the built-in I2S/TDM audio hub, a TDM
 * driver from lib_i2s, a DSP pipeline, a test generator...
 *
 * Once per sample frame the client calls xua_audio_exchange() (or the
 * split-phase request/receive/send functions). The host's samples
 * (host -> device) are returned and the client's samples (device -> host)
 * are sent. Occasionally an event is returned instead (rate change, streams
 * starting/stopping); the client reconfigures (e.g. sets up new clocks) and
 * then calls xua_audio_event_done() before exchanging again.
 *
 * The USB side never blocks the client for longer than one round trip, and
 * keeps the host streams running (with silence / dropped data) if the client
 * is late or stops polling for a while.
 *
 * Wire protocol (one channel, client <-> server):
 *   client: word REQ
 *   server: either  word x n_from_host      -> client: word x n_to_host
 *           or      CT <event>, word arg0, word arg1
 *                                           -> client: CT_END when ready
 */
#ifndef XUA_AUDIO_IF_H
#define XUA_AUDIO_IF_H

#include <stdint.h>
#include <xccompat.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Events delivered to the audio client. */
typedef enum
{
    XUA_AUDIO_EVT_NONE          = 0,
    XUA_AUDIO_EVT_SAMPLE_RATE   = 4,  /**< arg0 = new sample rate (Hz) */
    XUA_AUDIO_EVT_STREAM_START  = 5,  /**< First stream started. arg0 = DSD mode, arg1 = DAC resolution (bits) */
    XUA_AUDIO_EVT_STREAM_STOP   = 6,  /**< Last stream stopped */
    XUA_AUDIO_EVT_DFU           = 7,  /**< Device entering DFU - stop audio for good */
} xua_audio_evt_type_t;

typedef struct
{
    xua_audio_evt_type_t type;
    uint32_t arg0;
    uint32_t arg1;
} xua_audio_event_t;

#if !defined(__XC__)
#include <stdbool.h>
#include <xcore/chanend.h>

/**
 * Exchange one frame of samples with the USB buffering.
 *
 * @param c            Channel end connected to xua_buffer_task()
 * @param to_host      @p n_to_host left-justified samples for the host
 * @param n_to_host    Must equal the configured usb.chans_in
 * @param from_host    Receives @p n_from_host samples from the host
 * @param n_from_host  Must equal the configured usb.chans_out
 * @param evt          Filled in when the return value is false
 * @return true if samples were exchanged, false if an event arrived instead
 *         (to_host is then not sent)
 */
bool xua_audio_exchange(chanend_t c,
                        const int32_t *to_host, unsigned n_to_host,
                        int32_t *from_host, unsigned n_from_host,
                        xua_audio_event_t *evt);

/* Split-phase form, e.g. to process samples between receive and send:
 *   xua_audio_request(c);
 *   if (xua_audio_receive(c, from_host, n, &evt)) {
 *       ...process...
 *       xua_audio_send(c, to_host, m);
 *   } else { ...handle evt...; xua_audio_event_done(c); }
 */
void xua_audio_request(chanend_t c);
bool xua_audio_receive(chanend_t c, int32_t *from_host, unsigned n_from_host, xua_audio_event_t *evt);
void xua_audio_send(chanend_t c, const int32_t *to_host, unsigned n_to_host);

/** Acknowledge an event once the client is ready to continue exchanging. */
void xua_audio_event_done(chanend_t c);

#endif /* !__XC__ */

#ifdef __cplusplus
}
#endif

#endif /* XUA_AUDIO_IF_H */
