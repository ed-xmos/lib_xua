// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_stream_ctl.h
 * @brief Stream control protocol from Endpoint 0 to xua_buffer_task().
 *
 * Endpoint 0 sends one command (control token + argument words) and then
 * waits for an END token, which is sent once the whole audio path (including
 * the audio client) has applied the change.
 *
 *   SET_SAMPLE_FREQ   : word rate (XUA_AUDIO_STOP_FOR_DFU to enter DFU)
 *   STREAM_*_START    : word data_format, word num_chans, word subslot_bytes, word resolution_bits
 *   STREAM_*_STOP     : (no arguments)
 *
 * Values are unchanged from previous lib_xua releases.
 */
#ifndef XUA_STREAM_CTL_H
#define XUA_STREAM_CTL_H

#define XUA_STREAM_CTL_SET_SAMPLE_FREQ      (4)
#define XUA_STREAM_CTL_INPUT_START          (20)
#define XUA_STREAM_CTL_INPUT_STOP           (21)
#define XUA_STREAM_CTL_OUTPUT_START         (22)
#define XUA_STREAM_CTL_OUTPUT_STOP          (23)

/** Special "sample rate" meaning: stop audio, the device is entering DFU. */
#define XUA_AUDIO_STOP_FOR_DFU              (0x12345678)

#endif /* XUA_STREAM_CTL_H */
