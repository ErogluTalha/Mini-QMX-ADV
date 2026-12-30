#include "qmx_usb_host.h"
#include "app_state.h"

#include <string.h>
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <usb/usb_host.h>
#include <usb/usb_types_ch9.h>
#include <usb/usb_helpers.h>

// ============================================================================
// ESP32-S3 Composite USB Host Driver for QRP Labs QMX / QMX+ / QDX
// Simultaneously claims:
//   1. USB CDC-ACM (Control + Data Bulk IN/OUT) -> Kenwood/QMX CAT control
//   2. USB UAC 1.0 (AudioStreaming Isochronous IN) -> 48 kHz 24-bit audio stream
// Requires sdkconfig.defaults:
//   CONFIG_USB_HOST_CONTROL_TRANSFER_MAX_SIZE=2048
//   CONFIG_USB_HOST_HW_BUFFER_BIAS_IN=y
// ============================================================================

namespace {

constexpr int    kUacNumXfers     = 4;
constexpr int    kUacPktsPerXfer  = 8;     // 8 ms per transfer @ 1 ms FS frame
constexpr size_t kCdcRxBufSize    = 256;
constexpr size_t kCdcTxBufSize    = 128;

constexpr uint8_t kUsbClassAudio       = 0x01;
constexpr uint8_t kUsbSubClassAudioStr = 0x02;
constexpr uint8_t kUsbClassCdcCtrl     = 0x02;
constexpr uint8_t kUsbClassCdcData     = 0x0A;
constexpr uint8_t kCsInterfaceDesc     = 0x24;
constexpr uint8_t kCsEndpointDesc      = 0x25;
constexpr uint8_t kUacFormatTypeSub    = 0x02;

struct QmxUsbDev {
    usb_host_client_handle_t client_hdl = nullptr;
    usb_device_handle_t      dev_hdl    = nullptr;
    uint8_t                  dev_addr   = 0;

    volatile bool connected     = false;
    volatile bool shutting_down = false;

    // Diagnostics
    int32_t  host_install_err = -1;
    int32_t  client_reg_err   = -1;
    volatile uint32_t new_dev_events  = 0;
    volatile uint32_t dev_gone_events = 0;
    uint16_t vid           = 0;
    uint16_t pid           = 0;
    uint16_t cfg_total_len = 0;
    int32_t  cdc_claim_err = 0;
    int32_t  uac_claim_err = 0;
    volatile uint32_t uac_pkts_ok  = 0;
    volatile uint32_t uac_pkts_err = 0;
    volatile uint32_t cat_rx_bytes = 0;
    volatile uint32_t cat_tx_bytes = 0;

    // CDC-ACM endpoints
    bool     has_cdc       = false;
    int      cdc_ctrl_intf = -1;
    int      cdc_data_intf = -1;
    uint8_t  cdc_in_ep     = 0;
    uint16_t cdc_in_mps    = 64;
    uint8_t  cdc_out_ep    = 0;
    uint16_t cdc_out_mps   = 64;

    // UAC AudioStreaming IN endpoint
    bool     has_uac        = false;
    bool     uac_has_sr_ctl = false;
    int      uac_intf       = -1;
    int      uac_alt        = 0;
    uint8_t  uac_in_ep      = 0;
    uint16_t uac_in_mps     = 0;
    uint8_t  uac_channels   = 2;
    uint8_t  uac_subframe   = 3;
    uint8_t  uac_bitres     = 24;
    uint32_t uac_samplerate = 48000;

    // UAC AudioStreaming OUT endpoint (claimed ONLY during SSB Mic TX)
    bool     has_uac_out        = false;
    bool     uac_out_has_sr_ctl = false;
    int      uac_out_intf       = -1;
    int      uac_out_alt        = 0;
    uint8_t  uac_out_ep         = 0;
    uint16_t uac_out_mps        = 0;
    uint8_t  uac_out_channels   = 2;
    uint8_t  uac_out_subframe   = 3;
    uint8_t  uac_out_bitres     = 24;
    uint32_t uac_out_samplerate = 48000;
    volatile uint32_t uac_out_pkts_ok = 0;
    bool     uac_out_claimed        = false;
    volatile int uac_out_inflight   = 0;
    int32_t  uac_out_claim_err      = 0;

    // Transfers
    usb_transfer_t* cdc_rx_xfer = nullptr;
    usb_transfer_t* cdc_tx_xfer = nullptr;
    usb_transfer_t* ctrl_xfer   = nullptr;
    usb_transfer_t* uac_xfers[kUacNumXfers]     = {};
    usb_transfer_t* uac_out_xfers[kUacNumXfers] = {};

    SemaphoreHandle_t tx_mutex        = nullptr;
    SemaphoreHandle_t tx_done         = nullptr;
    SemaphoreHandle_t uac_out_op_done = nullptr;
    volatile bool     ctrl_done_flag  = false;

    volatile bool new_dev_pending   = false;
    uint8_t       pending_dev_addr  = 0;
    volatile bool dev_gone_pending  = false;
    volatile bool uac_out_start_req = false;
    volatile bool uac_out_stop_req  = false;
    volatile bool uac_out_streaming = false;
    volatile bool uac_out_op_result = false;
};

static QmxUsbDev       s_usb;
static qmx_audio_cb_t  s_audio_cb = nullptr;
static qmx_cat_rx_cb_t s_cat_cb   = nullptr;
static float           s_pcm_scratch[512];

// Lock-free 12 kHz mono float ring buffer for UAC OUT (4x linear upsampled to 48 kHz stereo)
constexpr size_t         kUacOutRingSize = 2048; // ~170 ms @ 12 kHz (8 KB)
static float             s_uac_out_ring[kUacOutRingSize];
static volatile uint32_t s_uac_out_head  = 0;
static volatile uint32_t s_uac_out_tail  = 0;
static float             s_uac_out_prev  = 0.0f;
static float             s_uac_out_curr  = 0.0f;
static uint8_t           s_uac_out_phase = 0;

// ----------------------------------------------------------------------------
// Descriptor parser for QMX / QMX+ / QDX composite USB device (CDC-ACM + UAC 1.0)
// ----------------------------------------------------------------------------
static void parse_qmx_descriptors(const usb_config_desc_t* cfg) {
    s_usb.has_cdc        = false;
    s_usb.cdc_ctrl_intf  = -1;
    s_usb.cdc_data_intf  = -1;
    s_usb.cdc_in_ep      = 0;
    s_usb.cdc_out_ep     = 0;

    s_usb.has_uac        = false;
    s_usb.uac_has_sr_ctl = false;
    s_usb.uac_intf       = -1;
    s_usb.uac_alt        = 0;
    s_usb.uac_in_ep      = 0;
    s_usb.uac_in_mps     = 0;
    s_usb.uac_channels   = 2;
    s_usb.uac_subframe   = 3;
    s_usb.uac_bitres     = 24;
    s_usb.uac_samplerate = 48000;

    s_usb.has_uac_out        = false;
    s_usb.uac_out_has_sr_ctl = false;
    s_usb.uac_out_intf       = -1;
    s_usb.uac_out_alt        = 0;
    s_usb.uac_out_ep         = 0;
    s_usb.uac_out_mps        = 0;
    s_usb.uac_out_channels   = 2;
    s_usb.uac_out_subframe   = 3;
    s_usb.uac_out_bitres     = 24;
    s_usb.uac_out_samplerate = 48000;

    const uint8_t* p = reinterpret_cast<const uint8_t*>(cfg);
    const size_t total_len = cfg->wTotalLength;
    s_usb.cfg_total_len = (uint16_t)total_len;

    int cur_intf        = -1;
    int cur_alt         = 0;
    uint8_t cur_cls     = 0;
    uint8_t cur_sub     = 0;
    int last_uac_ep_dir = 0; // 0=none, 1=IN, 2=OUT

    uint8_t  alt_ch   = 2;
    uint8_t  alt_subf = 3;
    uint8_t  alt_bits = 24;
    uint32_t alt_rate = 48000;

    size_t off = 0;
    while (off + 2 <= total_len) {
        uint8_t bLen  = p[off];
        uint8_t bType = p[off + 1];
        if (bLen < 2 || off + bLen > total_len) break;

        if (bType == USB_B_DESCRIPTOR_TYPE_INTERFACE && bLen >= 9) {
            cur_intf = p[off + 2];
            cur_alt  = p[off + 3];
            cur_cls = p[off + 5];
            cur_sub = p[off + 6];
            last_uac_ep_dir = 0;

            if (cur_cls == kUsbClassCdcCtrl && s_usb.cdc_ctrl_intf < 0) {
                s_usb.cdc_ctrl_intf = cur_intf;
            } else if (cur_cls == kUsbClassCdcData && s_usb.cdc_data_intf < 0) {
                s_usb.cdc_data_intf = cur_intf;
            }
            alt_ch   = 2;
            alt_subf = 3;
            alt_bits = 24;
            alt_rate = 48000;
        }
        else if (bType == kCsInterfaceDesc && cur_cls == kUsbClassAudio &&
                 cur_sub == kUsbSubClassAudioStr && bLen >= 11) {
            uint8_t subtype = p[off + 2];
            if (subtype == kUacFormatTypeSub && p[off + 3] == 0x01) {
                alt_ch   = p[off + 4];
                alt_subf = p[off + 5];
                alt_bits = p[off + 6];
                uint8_t sam_type = p[off + 7];
                if (sam_type >= 1 && bLen >= 11) {
                    uint32_t first_sr = (uint32_t)p[off + 8] | ((uint32_t)p[off + 9] << 8) | ((uint32_t)p[off + 10] << 16);
                    alt_rate = first_sr;
                    for (uint8_t k = 0; k < sam_type; ++k) {
                        size_t sr_off = off + 8 + k * 3;
                        if (sr_off + 2 < off + bLen) {
                            uint32_t sr = (uint32_t)p[sr_off] | ((uint32_t)p[sr_off + 1] << 8) | ((uint32_t)p[sr_off + 2] << 16);
                            if (sr == 48000) { alt_rate = 48000; break; }
                        }
                    }
                } else if (sam_type == 0 && bLen >= 14) {
                    uint32_t max_sr = (uint32_t)p[off + 11] | ((uint32_t)p[off + 12] << 8) | ((uint32_t)p[off + 13] << 16);
                    alt_rate = (max_sr >= 48000) ? 48000 : max_sr;
                }
            }
        }
        else if (bType == USB_B_DESCRIPTOR_TYPE_ENDPOINT && bLen >= 7) {
            uint8_t  ep_addr = p[off + 2];
            uint8_t  ep_attr = p[off + 3] & 0x03;
            uint16_t ep_mps  = (uint16_t)p[off + 4] | ((uint16_t)p[off + 5] << 8);
            bool     is_in   = (ep_addr & 0x80) != 0;
            last_uac_ep_dir = 0;

            if (cur_cls == kUsbClassCdcData && cur_intf == s_usb.cdc_data_intf && ep_attr == 2) {
                if (is_in && s_usb.cdc_in_ep == 0) {
                    s_usb.cdc_in_ep  = ep_addr;
                    s_usb.cdc_in_mps = (ep_mps > 0) ? ep_mps : 64;
                } else if (!is_in && s_usb.cdc_out_ep == 0) {
                    s_usb.cdc_out_ep  = ep_addr;
                    s_usb.cdc_out_mps = (ep_mps > 0) ? ep_mps : 64;
                }
            }
            else if (cur_cls == kUsbClassAudio && cur_sub == kUsbSubClassAudioStr &&
                     cur_alt > 0 && ep_attr == 1 && is_in) {
                if (!s_usb.has_uac || (alt_rate == 48000 && s_usb.uac_samplerate != 48000)) {
                    s_usb.has_uac        = true;
                    s_usb.uac_intf       = cur_intf;
                    s_usb.uac_alt        = cur_alt;
                    s_usb.uac_in_ep      = ep_addr;
                    s_usb.uac_in_mps     = ep_mps;
                    s_usb.uac_channels   = (alt_ch >= 1 && alt_ch <= 2) ? alt_ch : 2;
                    s_usb.uac_subframe   = (alt_subf >= 2 && alt_subf <= 4) ? alt_subf : 3;
                    s_usb.uac_bitres     = alt_bits;
                    s_usb.uac_samplerate = (alt_rate >= 8000 && alt_rate <= 96000) ? alt_rate : 48000;
                    s_usb.uac_has_sr_ctl = false;
                    last_uac_ep_dir      = 1;
                }
            }
            else if (cur_cls == kUsbClassAudio && cur_sub == kUsbSubClassAudioStr &&
                     cur_alt > 0 && ep_attr == 1 && !is_in) {
                if (!s_usb.has_uac_out || (alt_rate == 48000 && s_usb.uac_out_samplerate != 48000)) {
                    s_usb.has_uac_out        = true;
                    s_usb.uac_out_intf       = cur_intf;
                    s_usb.uac_out_alt        = cur_alt;
                    s_usb.uac_out_ep         = ep_addr;
                    s_usb.uac_out_mps        = ep_mps;
                    s_usb.uac_out_channels   = (alt_ch >= 1 && alt_ch <= 2) ? alt_ch : 2;
                    s_usb.uac_out_subframe   = (alt_subf >= 2 && alt_subf <= 4) ? alt_subf : 3;
                    s_usb.uac_out_bitres     = alt_bits;
                    s_usb.uac_out_samplerate = (alt_rate >= 8000 && alt_rate <= 96000) ? alt_rate : 48000;
                    s_usb.uac_out_has_sr_ctl = false;
                    last_uac_ep_dir          = 2;
                }
            }
        }
        else if (bType == kCsEndpointDesc && last_uac_ep_dir != 0 && bLen >= 4) {
            // UAC 1.0 Class-Specific AS Isochronous Audio Data Endpoint Descriptor
            // bmAttributes bit 0 = Sampling Frequency Control supported
            if (p[off + 2] == 0x01) {
                bool sr_ctl = ((p[off + 3] & 0x01) != 0);
                if (last_uac_ep_dir == 1) s_usb.uac_has_sr_ctl     = sr_ctl;
                else                      s_usb.uac_out_has_sr_ctl = sr_ctl;
            }
        }

        off += bLen;
    }

    s_usb.has_cdc = (s_usb.cdc_data_intf >= 0 && s_usb.cdc_in_ep != 0 && s_usb.cdc_out_ep != 0);
}

// ----------------------------------------------------------------------------
// Transfer Callbacks
// ----------------------------------------------------------------------------
static void ctrl_xfer_cb(usb_transfer_t* xfer) {
    s_usb.ctrl_done_flag = true;
}

static void cdc_tx_xfer_cb(usb_transfer_t* xfer) {
    if (s_usb.tx_done) xSemaphoreGive(s_usb.tx_done);
}

static void cdc_rx_xfer_cb(usb_transfer_t* xfer) {
    if (xfer->status == USB_TRANSFER_STATUS_COMPLETED && xfer->actual_num_bytes > 0) {
        s_usb.cat_rx_bytes = s_usb.cat_rx_bytes + (uint32_t)xfer->actual_num_bytes;
        if (s_cat_cb) {
            s_cat_cb(xfer->data_buffer, xfer->actual_num_bytes);
        }
    }
    if (s_usb.connected && !s_usb.shutting_down && s_usb.dev_hdl &&
        (xfer->status == USB_TRANSFER_STATUS_COMPLETED || xfer->status == USB_TRANSFER_STATUS_TIMED_OUT)) {
        usb_host_transfer_submit(xfer);
    }
}

static void uac_rx_xfer_cb(usb_transfer_t* xfer) {
    if (!s_usb.connected || s_usb.shutting_down) return;

    const uint8_t ch   = s_usb.uac_channels;
    const uint8_t subf = s_usb.uac_subframe;
    const size_t  frame_bytes = (size_t)ch * (size_t)subf;
    const uint8_t* base = xfer->data_buffer;
    size_t offset = 0;

    for (int i = 0; i < xfer->num_isoc_packets; ++i) {
        const usb_isoc_packet_desc_t* pkt = &xfer->isoc_packet_desc[i];
        if (pkt->status == USB_TRANSFER_STATUS_COMPLETED && pkt->actual_num_bytes >= frame_bytes && frame_bytes > 0) {
            g_app.usb_audio_pkts = g_app.usb_audio_pkts + 1;
            s_usb.uac_pkts_ok    = s_usb.uac_pkts_ok + 1;
            const uint8_t* ptr = base + offset;
            size_t n_frames = pkt->actual_num_bytes / frame_bytes;
            if (n_frames > 512) n_frames = 512;

            if (subf == 3) {
                constexpr float kScale24 = 1.0f / 8388608.0f;
                for (size_t n = 0; n < n_frames; ++n) {
                    const uint8_t* s = ptr + n * frame_bytes;
                    int32_t v = (int32_t)s[0] | ((int32_t)s[1] << 8) | ((int32_t)(int8_t)s[2] << 16);
                    s_pcm_scratch[n] = (float)v * kScale24;
                }
            } else if (subf == 4) {
                constexpr float kScale32 = 1.0f / 2147483648.0f;
                for (size_t n = 0; n < n_frames; ++n) {
                    const uint8_t* s = ptr + n * frame_bytes;
                    int32_t v = (int32_t)((uint32_t)s[0] | ((uint32_t)s[1] << 8) |
                                          ((uint32_t)s[2] << 16) | ((uint32_t)s[3] << 24));
                    if (s_usb.uac_bitres <= 24 && (v <= 8388607 && v >= -8388608)) {
                        s_pcm_scratch[n] = (float)v * (1.0f / 8388608.0f);
                    } else {
                        s_pcm_scratch[n] = (float)v * kScale32;
                    }
                }
            } else {
                constexpr float kScale16 = 1.0f / 32768.0f;
                for (size_t n = 0; n < n_frames; ++n) {
                    const uint8_t* s = ptr + n * frame_bytes;
                    int16_t v = (int16_t)((uint16_t)s[0] | ((uint16_t)s[1] << 8));
                    s_pcm_scratch[n] = (float)v * kScale16;
                }
            }

            if (s_audio_cb && n_frames > 0) {
                s_audio_cb(s_pcm_scratch, n_frames, s_usb.uac_samplerate);
            }
        } else if (pkt->status != USB_TRANSFER_STATUS_COMPLETED) {
            s_usb.uac_pkts_err = s_usb.uac_pkts_err + 1;
        }
        offset += pkt->num_bytes;
    }

    if (s_usb.connected && !s_usb.shutting_down && s_usb.dev_hdl &&
        xfer->status != USB_TRANSFER_STATUS_NO_DEVICE &&
        xfer->status != USB_TRANSFER_STATUS_CANCELED) {
        usb_host_transfer_submit(xfer);
    }
}

// Fill one UAC 1.0 ISO OUT transfer from the 12 kHz mono ring via 4x linear interpolation
static void fill_uac_out_xfer(usb_transfer_t* xfer) {
    const uint8_t ch   = s_usb.uac_out_channels;
    const uint8_t subf = s_usb.uac_out_subframe;
    const size_t  frame_bytes = (size_t)ch * (size_t)subf;
    const size_t  frames_per_pkt = (s_usb.uac_out_samplerate / 1000UL); // 48 frames @ 48 kHz
    size_t pkt_bytes = frames_per_pkt * frame_bytes;
    if (s_usb.uac_out_mps > 0 && pkt_bytes > s_usb.uac_out_mps) {
        pkt_bytes = s_usb.uac_out_mps;
    }
    const size_t actual_frames = (frame_bytes > 0) ? (pkt_bytes / frame_bytes) : 0;

    uint8_t* base = xfer->data_buffer;
    size_t offset = 0;

    for (int p = 0; p < xfer->num_isoc_packets; ++p) {
        xfer->isoc_packet_desc[p].num_bytes = pkt_bytes;
        uint8_t* ptr = base + offset;

        for (size_t n = 0; n < actual_frames; ++n) {
            if (s_uac_out_phase == 0) {
                s_uac_out_prev = s_uac_out_curr;
                uint32_t tail = s_uac_out_tail;
                if (tail != s_uac_out_head) {
                    s_uac_out_curr = s_uac_out_ring[tail];
                    s_uac_out_tail = (tail + 1U) % kUacOutRingSize;
                } else {
                    s_uac_out_curr = 0.0f; // Silence on underrun
                }
            }
            float t = (float)s_uac_out_phase * 0.25f;
            float s = s_uac_out_prev + t * (s_uac_out_curr - s_uac_out_prev);
            s_uac_out_phase = (uint8_t)((s_uac_out_phase + 1U) & 3U);

            if (s >  0.98f) s =  0.98f;
            if (s < -0.98f) s = -0.98f;

            uint8_t* out = ptr + n * frame_bytes;
            if (subf == 3) {
                int32_t v = (int32_t)(s * 8388607.0f);
                for (uint8_t c = 0; c < ch; ++c) {
                    out[c * 3 + 0] = (uint8_t)(v & 0xFF);
                    out[c * 3 + 1] = (uint8_t)((v >> 8) & 0xFF);
                    out[c * 3 + 2] = (uint8_t)((v >> 16) & 0xFF);
                }
            } else if (subf == 4) {
                int32_t v = (int32_t)(s * 2147483647.0f);
                for (uint8_t c = 0; c < ch; ++c) {
                    out[c * 4 + 0] = (uint8_t)(v & 0xFF);
                    out[c * 4 + 1] = (uint8_t)((v >> 8) & 0xFF);
                    out[c * 4 + 2] = (uint8_t)((v >> 16) & 0xFF);
                    out[c * 4 + 3] = (uint8_t)((v >> 24) & 0xFF);
                }
            } else {
                int16_t v = (int16_t)(s * 32767.0f);
                for (uint8_t c = 0; c < ch; ++c) {
                    out[c * 2 + 0] = (uint8_t)(v & 0xFF);
                    out[c * 2 + 1] = (uint8_t)((v >> 8) & 0xFF);
                }
            }
        }
        offset += pkt_bytes;
    }
    xfer->num_bytes = offset;
}

static void uac_out_xfer_cb(usb_transfer_t* xfer) {
    if (s_usb.uac_out_inflight > 0) {
        s_usb.uac_out_inflight = s_usb.uac_out_inflight - 1;
    }
    if (!s_usb.uac_out_streaming || !s_usb.connected || s_usb.shutting_down || !s_usb.dev_hdl) {
        return;
    }
    for (int i = 0; i < xfer->num_isoc_packets; ++i) {
        if (xfer->isoc_packet_desc[i].status == USB_TRANSFER_STATUS_COMPLETED) {
            s_usb.uac_out_pkts_ok = s_usb.uac_out_pkts_ok + 1;
        }
    }
    if (xfer->status != USB_TRANSFER_STATUS_NO_DEVICE &&
        xfer->status != USB_TRANSFER_STATUS_CANCELED) {
        fill_uac_out_xfer(xfer);
        if (usb_host_transfer_submit(xfer) == ESP_OK) {
            s_usb.uac_out_inflight = s_usb.uac_out_inflight + 1;
        }
    }
}

static bool send_ctrl_req(uint8_t bmRequestType, uint8_t bRequest,
                          uint16_t wValue, uint16_t wIndex,
                          const uint8_t* payload, uint16_t wLength);

static bool start_uac_out_stream_internal() {
    if (s_usb.uac_out_streaming) return true;
    if (!s_usb.connected || !s_usb.dev_hdl || !s_usb.has_uac_out || s_usb.uac_out_mps == 0) {
        s_usb.uac_out_claim_err = -2;
        return false;
    }

    // Claim UAC OUT once and keep it claimed until device disconnect!
    // Releasing mid-drain causes ESP_ERR_INVALID_STATE in ESP-IDF 5.4 and breaks next PTT.
    if (!s_usb.uac_out_claimed) {
        esp_err_t e = usb_host_interface_claim(s_usb.client_hdl, s_usb.dev_hdl,
                                               s_usb.uac_out_intf, s_usb.uac_out_alt);
        s_usb.uac_out_claim_err = (int32_t)e;
        if (e != ESP_OK) {
            return false;
        }
        s_usb.uac_out_claimed = true;

        if (s_usb.uac_out_has_sr_ctl) {
            uint8_t sr_bytes[3] = {
                (uint8_t)(s_usb.uac_out_samplerate & 0xFF),
                (uint8_t)((s_usb.uac_out_samplerate >> 8) & 0xFF),
                (uint8_t)((s_usb.uac_out_samplerate >> 16) & 0xFF)
            };
            send_ctrl_req(0x22, 0x01, 0x0100, s_usb.uac_out_ep, sr_bytes, 3);
        }
    }

    // Wait briefly if any prior ISO OUT transfers are still draining on rapid re-PTT
    uint32_t w0 = millis();
    while (s_usb.uac_out_inflight > 0 && (millis() - w0) < 80) {
        usb_host_client_handle_events(s_usb.client_hdl, pdMS_TO_TICKS(10));
    }
    usb_host_endpoint_clear(s_usb.dev_hdl, s_usb.uac_out_ep);

    s_uac_out_tail  = s_uac_out_head;
    s_uac_out_prev  = 0.0f;
    s_uac_out_curr  = 0.0f;
    s_uac_out_phase = 0;
    s_usb.uac_out_pkts_ok   = 0;
    s_usb.uac_out_streaming = true;

    const size_t xfer_bytes = (size_t)kUacPktsPerXfer * (size_t)s_usb.uac_out_mps;
    int started = 0;
    for (int i = 0; i < kUacNumXfers; ++i) {
        if (!s_usb.uac_out_xfers[i]) {
            if (usb_host_transfer_alloc(xfer_bytes, kUacPktsPerXfer, &s_usb.uac_out_xfers[i]) != ESP_OK) {
                continue;
            }
        }
        usb_transfer_t* x = s_usb.uac_out_xfers[i];
        x->device_handle    = s_usb.dev_hdl;
        x->bEndpointAddress = s_usb.uac_out_ep;
        x->callback         = uac_out_xfer_cb;
        x->context          = nullptr;
        fill_uac_out_xfer(x);
        if (usb_host_transfer_submit(x) == ESP_OK) {
            s_usb.uac_out_inflight = s_usb.uac_out_inflight + 1;
            started++;
        }
    }

    if (started == 0) {
        s_usb.uac_out_streaming = false;
        s_usb.uac_out_claim_err = -3;
        return false;
    }
    s_usb.uac_out_claim_err = 0;
    return true;
}

static void stop_uac_out_stream_internal() {
    if (!s_usb.uac_out_streaming) return;

    // Stop resubmission and let in-flight ISO OUT transfers drain naturally (~32 ms).
    // Keep uac_out_intf claimed so the next PTT starts instantly and never fails claim!
    s_usb.uac_out_streaming = false;
    uint32_t t0 = millis();
    while (s_usb.uac_out_inflight > 0 && (millis() - t0) < 120) {
        usb_host_client_handle_events(s_usb.client_hdl, pdMS_TO_TICKS(10));
    }
}

// ----------------------------------------------------------------------------
// Control Transfer helper (pumps client events while waiting on client task!)
// ----------------------------------------------------------------------------
static bool send_ctrl_req(uint8_t bmRequestType, uint8_t bRequest,
                          uint16_t wValue, uint16_t wIndex,
                          const uint8_t* payload, uint16_t wLength) {
    if (!s_usb.ctrl_xfer || !s_usb.dev_hdl) return false;
    usb_setup_packet_t* setup = reinterpret_cast<usb_setup_packet_t*>(s_usb.ctrl_xfer->data_buffer);
    setup->bmRequestType = bmRequestType;
    setup->bRequest      = bRequest;
    setup->wValue        = wValue;
    setup->wIndex        = wIndex;
    setup->wLength       = wLength;
    if (payload && wLength > 0) {
        memcpy(s_usb.ctrl_xfer->data_buffer + sizeof(usb_setup_packet_t), payload, wLength);
    }
    s_usb.ctrl_xfer->device_handle    = s_usb.dev_hdl;
    s_usb.ctrl_xfer->bEndpointAddress = 0;
    s_usb.ctrl_xfer->num_bytes        = sizeof(usb_setup_packet_t) + wLength;
    s_usb.ctrl_xfer->callback         = ctrl_xfer_cb;
    s_usb.ctrl_xfer->context          = nullptr;

    s_usb.ctrl_done_flag = false;
    esp_err_t err = usb_host_transfer_submit_control(s_usb.client_hdl, s_usb.ctrl_xfer);
    if (err != ESP_OK) return false;
    uint32_t start = millis();
    while (!s_usb.ctrl_done_flag && (millis() - start) < 350) {
        usb_host_client_handle_events(s_usb.client_hdl, pdMS_TO_TICKS(10));
    }
    return s_usb.ctrl_done_flag && (s_usb.ctrl_xfer->status == USB_TRANSFER_STATUS_COMPLETED);
}

// ----------------------------------------------------------------------------
// Open & Initialize QMX+ Device
// ----------------------------------------------------------------------------
static void open_qmx_device(uint8_t dev_addr) {
    if (s_usb.dev_hdl != nullptr) return;

    if (usb_host_device_open(s_usb.client_hdl, dev_addr, &s_usb.dev_hdl) != ESP_OK) {
        return;
    }
    s_usb.dev_addr = dev_addr;

    const usb_device_desc_t* dev_desc = nullptr;
    if (usb_host_get_device_descriptor(s_usb.dev_hdl, &dev_desc) == ESP_OK && dev_desc) {
        s_usb.vid = dev_desc->idVendor;
        s_usb.pid = dev_desc->idProduct;
    }

    const usb_config_desc_t* cfg_desc = nullptr;
    if (usb_host_get_active_config_descriptor(s_usb.dev_hdl, &cfg_desc) != ESP_OK || !cfg_desc) {
        usb_host_device_close(s_usb.client_hdl, s_usb.dev_hdl);
        s_usb.dev_hdl = nullptr;
        return;
    }

    parse_qmx_descriptors(cfg_desc);
    s_usb.shutting_down = false;
    s_usb.connected     = true;
    s_usb.cdc_claim_err = 0;
    s_usb.uac_claim_err = 0;
    s_usb.uac_pkts_ok   = 0;
    s_usb.uac_pkts_err  = 0;
    s_usb.uac_out_pkts_ok = 0;
    s_usb.uac_out_claimed = false;
    s_usb.uac_out_inflight = 0;
    s_usb.uac_out_claim_err = 0;
    s_usb.uac_out_streaming = false;
    g_app.usb_connected = true;
    g_app.uac_out_ready = (s_usb.has_uac_out && s_usb.uac_out_mps > 0);

    // 1. Setup CDC-ACM for CAT
    if (s_usb.has_cdc) {
        if (s_usb.cdc_ctrl_intf >= 0) {
            usb_host_interface_claim(s_usb.client_hdl, s_usb.dev_hdl, s_usb.cdc_ctrl_intf, 0);
        }
        esp_err_t e = usb_host_interface_claim(s_usb.client_hdl, s_usb.dev_hdl, s_usb.cdc_data_intf, 0);
        s_usb.cdc_claim_err = (int32_t)e;
        if (e == ESP_OK) {
            // CDC SET_LINE_CODING: 9600 baud, 1 stop bit, no parity, 8 data bits
            uint8_t line_coding[7] = { 0x80, 0x25, 0x00, 0x00, 0x00, 0x00, 0x08 };
            uint16_t ctrl_idx = (s_usb.cdc_ctrl_intf >= 0) ? (uint16_t)s_usb.cdc_ctrl_intf : 0;
            send_ctrl_req(0x21, 0x20, 0, ctrl_idx, line_coding, sizeof(line_coding));
            // CDC SET_CONTROL_LINE_STATE: DTR=0, RTS=0
            // CRITICAL for QMX+: asserting DTR/RTS (0x0003) triggers "Key from USB DTR" / PTT
            // and locks QMX+ into continuous TX when powered on or connected in CW mode!
            send_ctrl_req(0x21, 0x22, 0x0000, ctrl_idx, nullptr, 0);

            if (!s_usb.cdc_rx_xfer) {
                usb_host_transfer_alloc(kCdcRxBufSize, 0, &s_usb.cdc_rx_xfer);
            }
            if (!s_usb.cdc_tx_xfer) {
                usb_host_transfer_alloc(kCdcTxBufSize, 0, &s_usb.cdc_tx_xfer);
            }
            if (s_usb.cdc_rx_xfer) {
                s_usb.cdc_rx_xfer->device_handle    = s_usb.dev_hdl;
                s_usb.cdc_rx_xfer->bEndpointAddress = s_usb.cdc_in_ep;
                s_usb.cdc_rx_xfer->num_bytes        = s_usb.cdc_in_mps;
                s_usb.cdc_rx_xfer->callback         = cdc_rx_xfer_cb;
                s_usb.cdc_rx_xfer->context          = nullptr;
                if (usb_host_transfer_submit(s_usb.cdc_rx_xfer) == ESP_OK) {
                    g_app.cat_ready = true;
                }
            }
        }
    }

    // 2. Setup UAC AudioStreaming IN (48 kHz 24-bit)
    if (s_usb.has_uac && s_usb.uac_in_mps > 0) {
        esp_err_t e = usb_host_interface_claim(s_usb.client_hdl, s_usb.dev_hdl,
                                               s_usb.uac_intf, s_usb.uac_alt);
        s_usb.uac_claim_err = (int32_t)e;
        if (e == ESP_OK) {
            // Only send UAC 1.0 SET_CUR sample rate if endpoint explicitly supports it
            if (s_usb.uac_has_sr_ctl) {
                uint8_t sr_bytes[3] = {
                    (uint8_t)(s_usb.uac_samplerate & 0xFF),
                    (uint8_t)((s_usb.uac_samplerate >> 8) & 0xFF),
                    (uint8_t)((s_usb.uac_samplerate >> 16) & 0xFF)
                };
                send_ctrl_req(0x22, 0x01, 0x0100, s_usb.uac_in_ep, sr_bytes, 3);
            }

            const size_t xfer_bytes = (size_t)kUacPktsPerXfer * (size_t)s_usb.uac_in_mps;
            int started = 0;
            for (int i = 0; i < kUacNumXfers; ++i) {
                if (s_usb.uac_xfers[i]) {
                    usb_host_transfer_free(s_usb.uac_xfers[i]);
                    s_usb.uac_xfers[i] = nullptr;
                }
                if (usb_host_transfer_alloc(xfer_bytes, kUacPktsPerXfer, &s_usb.uac_xfers[i]) == ESP_OK) {
                    usb_transfer_t* x = s_usb.uac_xfers[i];
                    x->device_handle    = s_usb.dev_hdl;
                    x->bEndpointAddress = s_usb.uac_in_ep;
                    x->num_bytes        = xfer_bytes;
                    x->callback         = uac_rx_xfer_cb;
                    x->context          = nullptr;
                    for (int p = 0; p < kUacPktsPerXfer; ++p) {
                        x->isoc_packet_desc[p].num_bytes = s_usb.uac_in_mps;
                    }
                    if (usb_host_transfer_submit(x) == ESP_OK) {
                        started++;
                    }
                }
            }
            if (started > 0) {
                g_app.uac_streaming = true;
            }
        }
    }

    if (g_app.cat_ready && g_app.uac_streaming) {
        app_set_toast("QMX+ USB CAT+AUDIO OK!", 3000);
    } else if (g_app.cat_ready) {
        app_set_toast("QMX+ CAT OK (No UAC)", 3000);
    } else if (g_app.uac_streaming) {
        app_set_toast("QMX+ AUDIO OK (No CAT)", 3000);
    } else {
        app_set_toast("USB Enum: Check USB Diag", 3000);
    }
}

static void close_qmx_device() {
    if (!s_usb.dev_hdl) return;

    s_usb.shutting_down = true;
    s_usb.connected     = false;
    g_app.usb_connected = false;
    g_app.cat_ready     = false;
    g_app.uac_streaming = false;
    g_app.uac_out_ready = false;
    g_app.radio_tx      = false;
    s_usb.uac_out_streaming = false;

    if (s_usb.has_uac_out && s_usb.uac_out_ep != 0) {
        usb_host_endpoint_halt(s_usb.dev_hdl, s_usb.uac_out_ep);
        usb_host_endpoint_flush(s_usb.dev_hdl, s_usb.uac_out_ep);
    }

    if (s_usb.has_cdc) {
        usb_host_endpoint_halt(s_usb.dev_hdl, s_usb.cdc_in_ep);
        usb_host_endpoint_flush(s_usb.dev_hdl, s_usb.cdc_in_ep);
        usb_host_endpoint_halt(s_usb.dev_hdl, s_usb.cdc_out_ep);
        usb_host_endpoint_flush(s_usb.dev_hdl, s_usb.cdc_out_ep);
    }
    if (s_usb.has_uac) {
        usb_host_endpoint_halt(s_usb.dev_hdl, s_usb.uac_in_ep);
        usb_host_endpoint_flush(s_usb.dev_hdl, s_usb.uac_in_ep);
    }

    for (int i = 0; i < 10; ++i) {
        usb_host_client_handle_events(s_usb.client_hdl, pdMS_TO_TICKS(15));
    }

    if (s_usb.has_cdc) {
        if (s_usb.cdc_ctrl_intf >= 0) {
            usb_host_interface_release(s_usb.client_hdl, s_usb.dev_hdl, s_usb.cdc_ctrl_intf);
        }
        if (s_usb.cdc_data_intf >= 0) {
            usb_host_interface_release(s_usb.client_hdl, s_usb.dev_hdl, s_usb.cdc_data_intf);
        }
    }
    if (s_usb.has_uac && s_usb.uac_intf >= 0) {
        usb_host_interface_release(s_usb.client_hdl, s_usb.dev_hdl, s_usb.uac_intf);
    }
    if (s_usb.uac_out_claimed && s_usb.uac_out_intf >= 0) {
        usb_host_interface_release(s_usb.client_hdl, s_usb.dev_hdl, s_usb.uac_out_intf);
        s_usb.uac_out_claimed  = false;
        s_usb.uac_out_inflight = 0;
    }
    for (int i = 0; i < kUacNumXfers; ++i) {
        if (s_usb.uac_out_xfers[i]) {
            usb_host_transfer_free(s_usb.uac_out_xfers[i]);
            s_usb.uac_out_xfers[i] = nullptr;
        }
    }

    usb_host_device_close(s_usb.client_hdl, s_usb.dev_hdl);
    s_usb.dev_hdl = nullptr;
    app_set_toast("QMX+ USB Disconnected", 2500);
}

static void client_event_cb(const usb_host_client_event_msg_t* event_msg, void* arg) {
    switch (event_msg->event) {
        case USB_HOST_CLIENT_EVENT_NEW_DEV:
            s_usb.new_dev_events   = s_usb.new_dev_events + 1;
            s_usb.pending_dev_addr = event_msg->new_dev.address;
            s_usb.new_dev_pending  = true;
            break;
        case USB_HOST_CLIENT_EVENT_DEV_GONE:
            s_usb.dev_gone_events  = s_usb.dev_gone_events + 1;
            s_usb.dev_gone_pending = true;
            break;
        default:
            break;
    }
}

static void usb_host_daemon_task(void* arg) {
    while (true) {
        uint32_t event_flags = 0;
        usb_host_lib_handle_events(pdMS_TO_TICKS(100), &event_flags);
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            usb_host_device_free_all();
        }
    }
}

static void qmx_usb_client_task(void* arg) {
    usb_host_client_config_t client_cfg = {
        .is_synchronous = false,
        .max_num_event_msg = 8,
        .async = {
            .client_event_callback = client_event_cb,
            .callback_arg = nullptr
        }
    };

    esp_err_t cerr = usb_host_client_register(&client_cfg, &s_usb.client_hdl);
    s_usb.client_reg_err = (int32_t)cerr;
    if (cerr != ESP_OK) {
        vTaskDelete(nullptr);
        return;
    }

    usb_host_transfer_alloc(64, 0, &s_usb.ctrl_xfer);

    // Fallback scan for any device already attached at boot before client registered
    uint32_t last_scan_ms = millis();

    while (true) {
        usb_host_client_handle_events(s_usb.client_hdl, pdMS_TO_TICKS(20));

        if (s_usb.dev_gone_pending) {
            s_usb.dev_gone_pending = false;
            close_qmx_device();
        }
        if (s_usb.uac_out_stop_req) {
            s_usb.uac_out_stop_req = false;
            stop_uac_out_stream_internal();
            s_usb.uac_out_op_result = true;
            if (s_usb.uac_out_op_done) xSemaphoreGive(s_usb.uac_out_op_done);
        }
        if (s_usb.uac_out_start_req) {
            s_usb.uac_out_start_req = false;
            s_usb.uac_out_op_result = start_uac_out_stream_internal();
            if (s_usb.uac_out_op_done) xSemaphoreGive(s_usb.uac_out_op_done);
        }
        if (s_usb.new_dev_pending) {
            s_usb.new_dev_pending = false;
            uint8_t addr = s_usb.pending_dev_addr;
            open_qmx_device(addr);
        }
        // Periodic fallback check if connected == false (catches already-plugged devices)
        if (!s_usb.connected && !s_usb.dev_hdl && (millis() - last_scan_ms) >= 1000) {
            last_scan_ms = millis();
            uint8_t dev_addrs[4];
            int num_devs = 0;
            if (usb_host_device_addr_list_fill(4, dev_addrs, &num_devs) == ESP_OK && num_devs > 0) {
                open_qmx_device(dev_addrs[0]);
            }
        }
    }
}

} // namespace

bool qmx_usb_host_init(qmx_audio_cb_t audio_cb, qmx_cat_rx_cb_t cat_rx_cb) {
    s_audio_cb = audio_cb;
    s_cat_cb   = cat_rx_cb;

    s_usb.tx_mutex        = xSemaphoreCreateMutex();
    s_usb.tx_done         = xSemaphoreCreateBinary();
    s_usb.uac_out_op_done = xSemaphoreCreateBinary();

    usb_host_config_t host_cfg = {};
    host_cfg.skip_phy_setup = false;
    host_cfg.intr_flags     = ESP_INTR_FLAG_LEVEL1;

    esp_err_t err = usb_host_install(&host_cfg);
    s_usb.host_install_err = (int32_t)err;
    if (err != ESP_OK) {
        return false;
    }

    xTaskCreatePinnedToCore(usb_host_daemon_task, "usb_daemon", 3072, nullptr, 6, nullptr, 0);
    xTaskCreatePinnedToCore(qmx_usb_client_task,  "qmx_usb",    4096, nullptr, 5, nullptr, 0);
    return true;
}

bool qmx_usb_cdc_write(const uint8_t* data, size_t len) {
    if (!s_usb.connected || s_usb.shutting_down || !g_app.cat_ready || !s_usb.cdc_tx_xfer || !s_usb.dev_hdl) {
        return false;
    }
    if (!data || len == 0) return true;
    if (len > kCdcTxBufSize) len = kCdcTxBufSize;

    if (xSemaphoreTake(s_usb.tx_mutex, pdMS_TO_TICKS(200)) != pdTRUE) {
        return false;
    }

    memcpy(s_usb.cdc_tx_xfer->data_buffer, data, len);
    s_usb.cdc_tx_xfer->device_handle    = s_usb.dev_hdl;
    s_usb.cdc_tx_xfer->bEndpointAddress = s_usb.cdc_out_ep;
    s_usb.cdc_tx_xfer->num_bytes        = len;
    s_usb.cdc_tx_xfer->callback         = cdc_tx_xfer_cb;
    s_usb.cdc_tx_xfer->context          = nullptr;

    xSemaphoreTake(s_usb.tx_done, 0);
    esp_err_t err = usb_host_transfer_submit(s_usb.cdc_tx_xfer);
    bool ok = false;
    if (err == ESP_OK) {
        ok = (xSemaphoreTake(s_usb.tx_done, pdMS_TO_TICKS(150)) == pdTRUE) &&
             (s_usb.cdc_tx_xfer->status == USB_TRANSFER_STATUS_COMPLETED);
        if (ok) {
            s_usb.cat_tx_bytes = s_usb.cat_tx_bytes + (uint32_t)len;
        }
    }

    xSemaphoreGive(s_usb.tx_mutex);
    return ok;
}

bool     qmx_usb_is_connected()       { return s_usb.connected; }
bool     qmx_usb_is_cat_ready()       { return g_app.cat_ready; }
bool     qmx_usb_is_uac_streaming()   { return g_app.uac_streaming; }
bool     qmx_usb_is_uac_out_ready()   { return g_app.uac_out_ready; }

bool qmx_usb_uac_out_start() {
    if (s_usb.uac_out_streaming) return true;
    if (!g_app.uac_out_ready || !s_usb.connected || !s_usb.uac_out_op_done) return false;
    xSemaphoreTake(s_usb.uac_out_op_done, 0);
    s_usb.uac_out_op_result = false;
    s_usb.uac_out_start_req = true;
    if (xSemaphoreTake(s_usb.uac_out_op_done, pdMS_TO_TICKS(1500)) != pdTRUE) {
        return false;
    }
    return s_usb.uac_out_op_result;
}

void qmx_usb_uac_out_stop() {
    if (!s_usb.uac_out_streaming) return;
    if (!s_usb.uac_out_op_done) return;
    xSemaphoreTake(s_usb.uac_out_op_done, 0);
    s_usb.uac_out_stop_req = true;
    xSemaphoreTake(s_usb.uac_out_op_done, pdMS_TO_TICKS(1500));
}

int32_t qmx_usb_get_uac_out_err() {
    return s_usb.uac_out_claim_err;
}

void qmx_usb_uac_out_write_12k(const float* samples, size_t count) {
    if (!samples || count == 0) return;
    for (size_t i = 0; i < count; ++i) {
        uint32_t next = (s_uac_out_head + 1U) % kUacOutRingSize;
        if (next == s_uac_out_tail) break; // Drop newest gently if full
        s_uac_out_ring[s_uac_out_head] = samples[i];
        s_uac_out_head = next;
    }
}

uint32_t qmx_usb_get_sample_rate()    { return s_usb.uac_samplerate; }
uint8_t  qmx_usb_get_subframe_bytes() { return s_usb.uac_subframe; }
uint8_t  qmx_usb_get_channels()       { return s_usb.uac_channels; }

void qmx_usb_get_diag(QmxUsbDiag* out) {
    if (!out) return;
    out->host_install_err = s_usb.host_install_err;
    out->client_reg_err   = s_usb.client_reg_err;
    out->new_dev_events   = s_usb.new_dev_events;
    out->dev_gone_events  = s_usb.dev_gone_events;
    out->vid              = s_usb.vid;
    out->pid              = s_usb.pid;
    out->cfg_total_len    = s_usb.cfg_total_len;
    out->cdc_ctrl_intf    = (int8_t)s_usb.cdc_ctrl_intf;
    out->cdc_data_intf    = (int8_t)s_usb.cdc_data_intf;
    out->cdc_in_ep        = s_usb.cdc_in_ep;
    out->cdc_out_ep       = s_usb.cdc_out_ep;
    out->cdc_claim_err    = s_usb.cdc_claim_err;
    out->uac_intf         = (int8_t)s_usb.uac_intf;
    out->uac_alt          = (int8_t)s_usb.uac_alt;
    out->uac_in_ep        = s_usb.uac_in_ep;
    out->uac_in_mps       = s_usb.uac_in_mps;
    out->uac_channels     = s_usb.uac_channels;
    out->uac_subframe     = s_usb.uac_subframe;
    out->uac_bitres       = s_usb.uac_bitres;
    out->uac_samplerate   = s_usb.uac_samplerate;
    out->uac_claim_err    = s_usb.uac_claim_err;
    out->uac_pkts_ok      = s_usb.uac_pkts_ok;
    out->uac_pkts_err     = s_usb.uac_pkts_err;
    out->uac_out_ready    = g_app.uac_out_ready;
    out->uac_out_ep       = s_usb.uac_out_ep;
    out->uac_out_mps      = s_usb.uac_out_mps;
    out->uac_out_pkts_ok  = s_usb.uac_out_pkts_ok;
    out->cat_rx_bytes     = s_usb.cat_rx_bytes;
    out->cat_tx_bytes     = s_usb.cat_tx_bytes;
    out->connected        = s_usb.connected;
    out->cat_ready        = g_app.cat_ready;
    out->uac_streaming    = g_app.uac_streaming;
}
