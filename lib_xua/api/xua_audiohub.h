// Copyright 2011-2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_audiohub.h
 * @brief I2S/TDM audio hub.
 *
 * The audio hub drives (or follows) an I2S/TDM bus and exchanges one frame of
 * samples per sample period with the USB buffering using the generic
 * xua_audio_if.h protocol. It is just one possible client of that protocol.
 */
#ifndef XUA_AUDIOHUB_H
#define XUA_AUDIOHUB_H

#include <xccompat.h>

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(__XC__)
#include <stdint.h>
#include <xcore/chanend.h>
#include "xua_config.h"

/** Max data lines per direction. */
#define XUA_I2S_MAX_LINES   (8)

/** Hardware resources used by the audio hub. Port/clock IDs, e.g. XS1_PORT_1A. */
typedef struct
{
    unsigned p_mclk;                        /**< MCLK input (1-bit) - master mode only */
    unsigned p_bclk;                        /**< Bit clock (1-bit) */
    unsigned p_lrclk;                       /**< Word clock / frame sync (1-bit) */
    unsigned p_dac[XUA_I2S_MAX_LINES];      /**< Output data lines (1-bit) */
    unsigned p_adc[XUA_I2S_MAX_LINES];      /**< Input data lines (1-bit) */
    unsigned clk_bclk;                      /**< Clock block for the bit clock, e.g. XS1_CLKBLK_3 */
} xua_i2s_resources_t;

/**
 * I2S/TDM audio hub task. Never returns. Uses one hardware thread.
 *
 * @param cfg       Configuration (i2s, clock and hw sections are used)
 * @param res       Ports and clock block
 * @param c_audio   Channel end connected to xua_buffer_task() (c_audio)
 */
void xua_audiohub_task(const xua_config_t *cfg, const xua_i2s_resources_t *res, chanend_t c_audio);
#endif

/**
 * @brief   User buffer management code (legacy hook, weak default does nothing).
 *
 * Called once per sample frame with the samples received from the host and
 * the samples about to be sent to the host. May modify either in place.
 */
void UserBufferManagement(unsigned sampsFromUsbToAudio[], unsigned sampsFromAudioToUsb[]);

/** Called before the first UserBufferManagement() after each (re)start. */
void UserBufferManagementInit(unsigned sampFreq);

#ifdef __cplusplus
}
#endif

#endif /* XUA_AUDIOHUB_H */
