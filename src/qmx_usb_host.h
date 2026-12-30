#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

// Callback invoked from USB Host client task when decoded 48 kHz mono audio samples arrive.
// Samples are normalized floats in [-1.0f, +1.0f].
typedef void (*qmx_audio_cb_t)(const float* samples, size_t count, uint32_t sample_rate);

// Callback invoked when raw CAT bytes arrive on the QMX+ USB CDC-ACM Bulk IN endpoint.
typedef void (*qmx_cat_rx_cb_t)(const uint8_t* data, size_t len);

// Live USB Host diagnostics snapshot (displayed in Menu -> USB Diag)
struct QmxUsbDiag {
    int32_t  host_install_err;
    int32_t  client_reg_err;
    uint32_t new_dev_events;
    uint32_t dev_gone_events;
    uint16_t vid;
    uint16_t pid;
    uint16_t cfg_total_len;
    int8_t   cdc_ctrl_intf;
    int8_t   cdc_data_intf;
    uint8_t  cdc_in_ep;
    uint8_t  cdc_out_ep;
    int32_t  cdc_claim_err;
    int8_t   uac_intf;
    int8_t   uac_alt;
    uint8_t  uac_in_ep;
    uint16_t uac_in_mps;
    uint8_t  uac_channels;
    uint8_t  uac_subframe;
    uint8_t  uac_bitres;
    uint32_t uac_samplerate;
    int32_t  uac_claim_err;
    uint32_t uac_pkts_ok;
    uint32_t uac_pkts_err;
    bool     uac_out_ready;
    uint8_t  uac_out_ep;
    uint16_t uac_out_mps;
    uint32_t uac_out_pkts_ok;
    uint32_t cat_rx_bytes;
    uint32_t cat_tx_bytes;
    bool     connected;
    bool     cat_ready;
    bool     uac_streaming;
};

// Initialize ESP32-S3 USB-OTG Host stack and spawn daemon + composite QMX+ client tasks.
bool qmx_usb_host_init(qmx_audio_cb_t audio_cb, qmx_cat_rx_cb_t cat_rx_cb);

// Send bytes over QMX+ USB CDC-ACM Bulk OUT endpoint.
bool qmx_usb_cdc_write(const uint8_t* data, size_t len);

// Connection / stream telemetry & live diagnostics
bool     qmx_usb_is_connected();
bool     qmx_usb_is_cat_ready();
bool     qmx_usb_is_uac_streaming();
bool     qmx_usb_is_uac_out_ready();
bool     qmx_usb_uac_out_start();
void     qmx_usb_uac_out_stop();
int32_t  qmx_usb_get_uac_out_err();
void     qmx_usb_uac_out_write_12k(const float* samples, size_t count);
uint32_t qmx_usb_get_sample_rate();
uint8_t  qmx_usb_get_subframe_bytes();
uint8_t  qmx_usb_get_channels();
void     qmx_usb_get_diag(QmxUsbDiag* out);
