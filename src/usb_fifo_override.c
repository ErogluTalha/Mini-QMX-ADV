// ============================================================================
// ESP32-S3 USB-OTG Custom FIFO Split for Simultaneous QMX+ UAC IN + UAC OUT
//
// ESP32-S3 has 200 usable 32-bit FIFO lines (800 bytes) shared across:
//   RX FIFO   : all IN packets  (UAC ISO IN 48kHz 24-bit stereo = 288 B/ms)
//   NPTX FIFO : Control + Bulk OUT (CDC CAT commands, 64 B MPS)
//   PTX FIFO  : Periodic OUT (UAC ISO OUT 48kHz 24-bit stereo = 288 B/ms)
//
// Default ESP-IDF BIAS_IN/BIAS_PTX profiles starve one direction to <=128 B!
// Link-time wrapper (--wrap=usb_dwc_hal_set_fifo_bias) splits 200 lines evenly:
//   RX   =  92 lines (360 B usable after 2 status quadlets) -> fits 288-294 B/ms
//   NPTX =  16 lines ( 64 B)                               -> fits CDC Bulk OUT
//   PTX  =  92 lines (368 B)                               -> fits 288-294 B/ms
// ============================================================================
#include <stddef.h>
#include <stdint.h>
#include "hal/usb_dwc_hal.h"
#include "hal/usb_dwc_ll.h"
#include "hal/assert.h"

extern void __real_usb_dwc_hal_set_fifo_bias(usb_dwc_hal_context_t *hal, const usb_hal_fifo_bias_t fifo_bias);

void __wrap_usb_dwc_hal_set_fifo_bias(usb_dwc_hal_context_t *hal, const usb_hal_fifo_bias_t fifo_bias)
{
    HAL_ASSERT(hal && hal->channels.hdls);
    const uint16_t fifo_size_lines = hal->constant_config.fifo_size;

    if (fifo_size_lines >= 196 && fifo_size_lines <= 256) {
        usb_dwc_hal_fifo_config_t fifo_config;
        fifo_config.nptx_fifo_lines = 16;  // 64 bytes for Ctrl/CDC Bulk OUT
        fifo_config.ptx_fifo_lines  = 92;  // 368 bytes for UAC ISO OUT (48kHz 24-bit stereo)
        fifo_config.rx_fifo_lines   = fifo_size_lines - fifo_config.nptx_fifo_lines - fifo_config.ptx_fifo_lines;

        for (int i = 0; i < hal->constant_config.chan_num_total; i++) {
            if (hal->channels.hdls[i] != NULL) {
                HAL_ASSERT(!hal->channels.hdls[i]->flags.active);
            }
        }

        usb_dwc_ll_grxfsiz_set_fifo_size(hal->dev, fifo_config.rx_fifo_lines);
        usb_dwc_ll_gnptxfsiz_set_fifo_size(hal->dev, fifo_config.rx_fifo_lines, fifo_config.nptx_fifo_lines);
        usb_dwc_ll_hptxfsiz_set_ptx_fifo_size(hal->dev,
                                              fifo_config.rx_fifo_lines + fifo_config.nptx_fifo_lines,
                                              fifo_config.ptx_fifo_lines);

        usb_dwc_ll_grstctl_flush_nptx_fifo(hal->dev);
        usb_dwc_ll_grstctl_flush_ptx_fifo(hal->dev);
        usb_dwc_ll_grstctl_flush_rx_fifo(hal->dev);

        hal->fifo_config = fifo_config;
        hal->flags.fifo_sizes_set = 1;
        return;
    }

    __real_usb_dwc_hal_set_fifo_bias(hal, fifo_bias);
}
