// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_legacy_tasks.c
 * @brief Entry points used by the stock main.xc: bind the xua_conf.h port,
 *        tile and size defines to the C tasks.
 */
#define __ASSEMBLER__ /* platform.h: port defines only */
#include <platform.h>
#undef __ASSEMBLER__
#include <xcore/port.h>
#include <xcore/clock.h>

#include "xua.h"
#include "xua_config.h"
#include "xua_buffer.h"
#include "xua_audiohub.h"
#include "packet_sizes.h"
#include "uac_hwresources.h"
#include "xud.h"
#include "xua_legacy_tasks.h"

/* Only used by the stock main.xc: not needed when the application has its own */
#ifndef EXCLUDE_USB_AUDIO_MAIN

/* ---------------------------------------------------------------- USB tile */

#if XUA_USB_EN

/* Volume multipliers - written by Endpoint 0 */
unsigned int multOut[NUM_USB_CHAN_OUT + 1];
unsigned int multIn[NUM_USB_CHAN_IN + 1];

#define PKT_OUT     XUA_MAX(MAX_PACKETSIZE_OUT_HS, MAX_PACKETSIZE_OUT_FS)
#define PKT_IN      XUA_MAX(MAX_PACKETSIZE_IN_HS, MAX_PACKETSIZE_IN_FS)

static uint32_t out_fifo[XUA_BUFFER_FIFO_WORDS(PKT_OUT)];
static uint32_t in_fifo[XUA_BUFFER_FIFO_WORDS(PKT_IN)];
static uint32_t in_zeros[(PKT_IN + 3) / 4];
static uint32_t in_scratch[(PKT_IN + 3) / 4];
static int32_t frame_out[NUM_USB_CHAN_OUT + 1];
static int32_t frame_in[NUM_USB_CHAN_IN + 1];

static xua_buffer_mem_t buffer_mem = {
    out_fifo, XUA_BUFFER_FIFO_WORDS(PKT_OUT),
    in_fifo, XUA_BUFFER_FIFO_WORDS(PKT_IN),
    in_zeros, in_scratch, frame_out, frame_in,
    (volatile uint32_t *)multOut, (volatile uint32_t *)multIn,
};

void xua_legacy_buffer(chanend c_ep_out, chanend c_ep_in, NULLABLE_RESOURCE(chanend, c_ep_fb),
                       chanend c_sof, chanend c_ep0, chanend c_audio)
{
    const xua_config_t *cfg = xua_config_get();

    port_t p_count = 0;
#if defined(PORT_MCLK_IN_USB) && defined(PORT_MCLK_COUNT)
    if (cfg->usb.feedback_source == XUA_FEEDBACK_MCLK_COUNT)
    {
        /* A port clocked from MCLK: its timestamp at each SOF measures the
         * device sample clock against USB time for async feedback. */
        const port_t p_mclk = PORT_MCLK_IN_USB;
        const xclock_t clk = CLKBLK_MCLK;
        p_count = PORT_MCLK_COUNT;

        port_enable(p_mclk);
        port_enable(p_count);
        clock_enable(clk);
        clock_set_source_port(clk, p_mclk);
        port_set_clock(p_count, clk);
        clock_start(clk);
    }
#endif

    const xua_buffer_conn_t conn = {
        .c_ep_out = c_ep_out,
        .c_ep_in = c_ep_in,
        .c_ep_fb = c_ep_fb,
        .c_sof = c_sof,
        .c_ep0 = c_ep0,
        .c_audio = c_audio,
        .p_mclk_count = p_count,
    };
    xua_buffer_task(cfg, &buffer_mem, &conn);
}
#endif /* XUA_USB_EN */

/* ---------------------------------------------------------------- audio tile */

void xua_legacy_audiohub(chanend c_audio)
{
    static const xua_i2s_resources_t res = {
        .p_mclk = PORT_MCLK_IN,
        .p_bclk = PORT_I2S_BCLK,
        .p_lrclk = PORT_I2S_LRCLK,
        .p_dac = {
#if I2S_WIRES_DAC > 0
            PORT_I2S_DAC0,
#endif
#if I2S_WIRES_DAC > 1
            PORT_I2S_DAC1,
#endif
#if I2S_WIRES_DAC > 2
            PORT_I2S_DAC2,
#endif
#if I2S_WIRES_DAC > 3
            PORT_I2S_DAC3,
#endif
#if I2S_WIRES_DAC > 4
#error "More than 4 DAC data lines: extend xua_legacy_audiohub()"
#endif
        },
        .p_adc = {
#if I2S_WIRES_ADC > 0
            PORT_I2S_ADC0,
#endif
#if I2S_WIRES_ADC > 1
            PORT_I2S_ADC1,
#endif
#if I2S_WIRES_ADC > 2
            PORT_I2S_ADC2,
#endif
#if I2S_WIRES_ADC > 3
            PORT_I2S_ADC3,
#endif
#if I2S_WIRES_ADC > 4
#error "More than 4 ADC data lines: extend xua_legacy_audiohub()"
#endif
        },
        .clk_bclk = CLKBLK_I2S_BIT,
    };

    xua_audiohub_task(xua_config_get(), &res, c_audio);
}

#endif /* EXCLUDE_USB_AUDIO_MAIN */
