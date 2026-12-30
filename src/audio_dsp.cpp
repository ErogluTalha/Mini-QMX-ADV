#include "audio_dsp.h"
#include "app_state.h"
#include "cw_engine.h"
#include "ft8_engine.h"

#include <M5Cardputer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <fft/kiss_fftr.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace {

struct Biquad {
    float b0, b1, b2, a1, a2;
    float z1 = 0.0f, z2 = 0.0f;

    void set_lpf(float fs, float fc, float q = 0.70710678f) {
        float w0 = 2.0f * (float)M_PI * fc / fs;
        float cosw = cosf(w0);
        float sinw = sinf(w0);
        float alpha = sinw / (2.0f * q);
        float a0 = 1.0f + alpha;
        b0 = ((1.0f - cosw) * 0.5f) / a0;
        b1 = (1.0f - cosw) / a0;
        b2 = ((1.0f - cosw) * 0.5f) / a0;
        a1 = (-2.0f * cosw) / a0;
        a2 = (1.0f - alpha) / a0;
        z1 = z2 = 0.0f;
    }

    inline float process(float x) {
        float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

static Biquad s_lpf48;
static Biquad s_lpf12;
static Biquad s_ssb_lpf;
static volatile uint8_t s_ssb_lpf_req = 1;
static uint8_t          s_ssb_lpf_cur = 255;
static uint8_t s_decim4_phase = 0;
static uint8_t s_decim2_phase = 0;

// 1024-pt Real FFT for live 240-px waterfall
static kiss_fftr_cfg     s_wf_fft_cfg  = nullptr;
static float*            s_wf_window   = nullptr;
static float*            s_wf_ring     = nullptr;
static kiss_fft_scalar*  s_wf_time     = nullptr;
static kiss_fft_cpx*     s_wf_freq     = nullptr;
static size_t            s_wf_hop_cnt  = 0;

// Lock-free waterfall row FIFO (8 rows x 240 bytes)
constexpr int kWfFifoLen = 8;
static uint8_t           s_wf_fifo[kWfFifoLen][SCREEN_W];
static volatile uint32_t s_wf_head = 0;
static volatile uint32_t s_wf_tail = 0;
static uint8_t           s_spec_smooth[SCREEN_W];

// Slow-decaying (~15 second) peak-hold linear energy per FT8/FT4 bin for "Find Clear TX"
static float             s_bin_peak_hold[SCREEN_W];

static float             s_buf12k[128];
static float             s_buf6k[64];

static float             s_peak_hold = 0.0f;
static uint32_t          s_peak_cnt  = 0;

// Lock-free 12 kHz RX Audio Monitor -> Cardputer-Adv ES8311 Speaker / 3.5mm Jack
// Includes smooth Digital AGC (up to +54 dB) because QMX+ 24-bit USB audio sits around -65..-20 dBFS!
constexpr size_t         kMonRingSize   = 1024; // 85 ms @ 12 kHz (2 KB)
constexpr size_t         kMonChunkLen   = 240;  // 20 ms chunks
constexpr int            kMonNumBufs    = 3;    // Triple buffer required by M5Unified playRaw
constexpr int            kMonSpkChannel = 1;    // Channel 1 (keeps ch 0 free for CW practice tone)
static int16_t           s_mon_ring[kMonRingSize];
static volatile uint32_t s_mon_head     = 0;
static volatile uint32_t s_mon_tail     = 0;
static int16_t           s_mon_bufs[kMonNumBufs][kMonChunkLen];
static int               s_mon_buf_idx  = 0;
static float             s_mon_agc_env  = 0.002f; // Running peak envelope for smooth AGC

static void rx_audio_mon_task(void* arg) {
    bool was_playing = false;
    while (true) {
        bool allow = g_app.cfg.rx_audio_mon &&
                     g_app.uac_streaming &&
                     g_app.cfg.spk_volume > 0 &&
                     !g_app.radio_tx &&
                     !g_app.ft8_tx_active &&
                     !g_app.wspr_tx_active &&
                     !g_app.ssb_tx_active &&
                     !g_app.cw_practice_active;

        if (!allow) {
            if (was_playing) {
                M5Cardputer.Speaker.stop(kMonSpkChannel);
                was_playing = false;
            }
            s_mon_tail = s_mon_head;
            vTaskDelay(pdMS_TO_TICKS(25));
            continue;
        }

        uint32_t head  = s_mon_head;
        uint32_t tail  = s_mon_tail;
        uint32_t avail = (head >= tail) ? (head - tail) : (kMonRingSize - tail + head);

        if (avail >= kMonChunkLen && M5Cardputer.Speaker.isPlaying(kMonSpkChannel) < 2) {
            // If buffer got overly full (> 3 chunks), drop oldest to keep latency low (~25 ms)
            if (avail > kMonChunkLen * 3) {
                tail = (head + kMonRingSize - kMonChunkLen * 2) % kMonRingSize;
            }
            int16_t* dst = s_mon_bufs[s_mon_buf_idx];
            s_mon_buf_idx = (s_mon_buf_idx + 1) % kMonNumBufs;
            for (size_t i = 0; i < kMonChunkLen; ++i) {
                dst[i] = s_mon_ring[tail];
                tail = (tail + 1) % kMonRingSize;
            }
            s_mon_tail = tail;

            if (!was_playing) {
                M5Cardputer.Speaker.setVolume(g_app.cfg.spk_volume);
            }
            M5Cardputer.Speaker.playRaw(dst, kMonChunkLen, DSP_SAMPLE_RATE, false, 1, kMonSpkChannel, false);
            was_playing = true;
        } else {
            vTaskDelay(pdMS_TO_TICKS(4));
        }
    }
}

// Auto-baseline waterfall noise floor tracker (prevents overly bright/washed-out waterfall on HF!)
static float             s_wf_floor_db  = -75.0f;
static bool              s_wf_floor_init = false;

static float estimate_noise_floor_db(const float* db_bins) {
    // Sample 60 evenly spaced bins and take the 25th percentile (15th lowest) -> robust noise floor!
    float samp[60];
    for (int i = 0; i < 60; ++i) {
        samp[i] = db_bins[i * 4];
    }
    // Partial selection sort for lowest 16 values
    for (int i = 0; i < 16; ++i) {
        int min_idx = i;
        for (int j = i + 1; j < 60; ++j) {
            if (samp[j] < samp[min_idx]) min_idx = j;
        }
        float tmp = samp[i];
        samp[i] = samp[min_idx];
        samp[min_idx] = tmp;
    }
    return samp[15];
}

static void compute_waterfall_frame() {
    if (!s_wf_fft_cfg || !s_wf_time || !s_wf_freq) return;

    for (int i = 0; i < WF_FFT_SIZE; ++i) {
        s_wf_time[i] = s_wf_ring[i] * s_wf_window[i];
    }
    kiss_fftr(s_wf_fft_cfg, s_wf_time, s_wf_freq);

    const OpMode mode     = g_app.cfg.mode;
    const float  gain_db  = (float)g_app.cfg.wf_gain; // 0..60 (25 = neutral dark-blue noise floor)
    const float  cw_pitch = (float)g_app.cfg.cw_pitch_hz;
    const float  norm_sq  = 4.0f / ((float)WF_FFT_SIZE * (float)WF_FFT_SIZE);

    float   db_bins[SCREEN_W];
    uint8_t row[SCREEN_W];

    // Always update the 200..3000 Hz slow-decay peak-hold tracker (used by Find Clear TX)
    for (int x = 0; x < SCREEN_W; ++x) {
        int bin = WF_FT8_MIN_BIN + x;
        if (bin > WF_FFT_SIZE / 2) bin = WF_FFT_SIZE / 2;
        float re = s_wf_freq[bin].r;
        float im = s_wf_freq[bin].i;
        float pwr = (re * re + im * im) * norm_sq;
        float prev = s_bin_peak_hold[x] * 0.9965f;
        s_bin_peak_hold[x] = (pwr > prev) ? pwr : prev;

        if (mode != OpMode::CW) {
            db_bins[x] = 10.0f * log10f(1e-12f + pwr);
        }
    }

    if (mode == OpMode::CW) {
        float f_start = cw_pitch - 700.0f;
        if (f_start < 50.0f) f_start = 50.0f;
        float hz_per_px = 1400.0f / (float)SCREEN_W;
        for (int x = 0; x < SCREEN_W; ++x) {
            float f = f_start + x * hz_per_px;
            float fbin = f / WF_BIN_HZ;
            int b0 = (int)fbin;
            float frac = fbin - (float)b0;
            if (b0 < 1) b0 = 1;
            if (b0 >= WF_FFT_SIZE / 2) b0 = WF_FFT_SIZE / 2 - 1;

            float p0 = (s_wf_freq[b0].r * s_wf_freq[b0].r + s_wf_freq[b0].i * s_wf_freq[b0].i) * norm_sq;
            float p1 = (s_wf_freq[b0 + 1].r * s_wf_freq[b0 + 1].r + s_wf_freq[b0 + 1].i * s_wf_freq[b0 + 1].i) * norm_sq;
            float pwr = p0 * (1.0f - frac) + p1 * frac;
            db_bins[x] = 10.0f * log10f(1e-12f + pwr);
        }
    }

    // Track smoothed noise floor so background stays calm dark-blue and signals pop in cyan/yellow/red!
    float cur_floor = estimate_noise_floor_db(db_bins);
    if (!s_wf_floor_init) {
        s_wf_floor_db   = cur_floor;
        s_wf_floor_init = true;
    } else {
        s_wf_floor_db = 0.92f * s_wf_floor_db + 0.08f * cur_floor;
    }

    // User wf_gain (0..60, default 25) shifts brightness by +/-15 dB relative to auto noise floor.
    // wf_contrast: 0=Normal (wide range), 1=Sharp (cuts weak noise to black, crisp FT8/CW traces), 2=Ultra (max SNR pop)
    const uint8_t contr = g_app.cfg.wf_contrast;
    const float deadzone_db = (contr == 2) ? 5.0f  : ((contr == 1) ? 2.5f : -2.5f);
    const float slope       = (contr == 2) ? 10.5f : ((contr == 1) ? 7.5f : 5.4f);
    const float user_offset_db = (gain_db - 25.0f) * 0.6f;

    for (int x = 0; x < SCREEN_W; ++x) {
        float rel_db = (db_bins[x] - s_wf_floor_db) + user_offset_db - deadzone_db;
        float v = rel_db * slope;
        if (v < 0.0f) v = 0.0f;
        if (v > 255.0f) v = 255.0f;
        row[x] = (uint8_t)v;
    }

    for (int x = 0; x < SCREEN_W; ++x) {
        s_spec_smooth[x] = (uint8_t)(((uint16_t)s_spec_smooth[x] * 3U + (uint16_t)row[x]) >> 2);
    }

    uint32_t next_head = (s_wf_head + 1) % kWfFifoLen;
    if (next_head == s_wf_tail) {
        s_wf_tail = (s_wf_tail + 1) % kWfFifoLen;
    }
    memcpy(s_wf_fifo[s_wf_head], row, SCREEN_W);
    s_wf_head = next_head;
}

} // namespace

bool audio_dsp_init() {
    s_lpf48.set_lpf(48000.0f, 3400.0f);
    s_lpf12.set_lpf(12000.0f, 2800.0f);
    audio_dsp_set_ssb_lpf(g_app.cfg.ssb_lpf_mode);
    s_ssb_lpf.set_lpf(12000.0f, (float)kSsbLpfHz[s_ssb_lpf_req]);
    s_ssb_lpf_cur = s_ssb_lpf_req;

    s_wf_fft_cfg = kiss_fftr_alloc(WF_FFT_SIZE, 0, nullptr, nullptr);
    s_wf_window  = (float*)malloc(WF_FFT_SIZE * sizeof(float));
    s_wf_ring    = (float*)calloc(WF_FFT_SIZE, sizeof(float));
    s_wf_time    = (kiss_fft_scalar*)malloc(WF_FFT_SIZE * sizeof(kiss_fft_scalar));
    s_wf_freq    = (kiss_fft_cpx*)malloc((WF_FFT_SIZE / 2 + 1) * sizeof(kiss_fft_cpx));

    if (!s_wf_fft_cfg || !s_wf_window || !s_wf_ring || !s_wf_time || !s_wf_freq) {
        return false;
    }

    for (int i = 0; i < WF_FFT_SIZE; ++i) {
        float s = sinf((float)M_PI * i / (float)WF_FFT_SIZE);
        s_wf_window[i] = s * s;
    }
    memset(s_spec_smooth, 0, sizeof(s_spec_smooth));
    memset(s_bin_peak_hold, 0, sizeof(s_bin_peak_hold));
    xTaskCreatePinnedToCore(rx_audio_mon_task, "rx_mon", 2560, nullptr, 3, nullptr, 1);
    return true;
}

void audio_dsp_on_usb_audio(const float* samples, size_t count, uint32_t sample_rate) {
    if (!samples || count == 0) return;

    // Disable waterfall FFT & decoder feeds while transmitting so TX leakage never scrolls or corrupts AGC/floor
    static bool s_was_tx = false;
    const bool is_tx = (g_app.radio_tx || g_app.ft8_tx_active || g_app.wspr_tx_active || g_app.ssb_tx_active);
    if (is_tx) {
        if (!s_was_tx) {
            s_was_tx     = true;
            s_wf_hop_cnt = 0;
            s_wf_tail    = s_wf_head;
            memset(s_spec_smooth, 0, sizeof(s_spec_smooth));
        }
        return;
    } else if (s_was_tx) {
        s_was_tx     = false;
        s_wf_hop_cnt = 0;
        s_wf_tail    = s_wf_head;
        if (s_wf_ring) memset(s_wf_ring, 0, WF_FFT_SIZE * sizeof(float));
    }

    uint8_t decim = (uint8_t)(sample_rate / DSP_SAMPLE_RATE);
    if (decim < 1) decim = 1;

    if (s_ssb_lpf_cur != s_ssb_lpf_req) {
        s_ssb_lpf_cur = s_ssb_lpf_req;
        s_ssb_lpf.set_lpf(12000.0f, (float)kSsbLpfHz[s_ssb_lpf_cur]);
    }

    size_t n12 = 0;
    size_t n6  = 0;

    for (size_t i = 0; i < count; ++i) {
        float x = samples[i];
        float ax = fabsf(x);
        if (ax > s_peak_hold) s_peak_hold = ax;
        if (++s_peak_cnt >= 1200) {
            g_app.audio_peak = s_peak_hold;
            s_peak_hold *= 0.6f;
            s_peak_cnt = 0;
        }

        float y48 = (decim > 1) ? s_lpf48.process(x) : x;
        if (++s_decim4_phase < decim) continue;
        s_decim4_phase = 0;

        if (n12 < 128) s_buf12k[n12++] = y48;

        // Push 12 kHz sample to RX Audio Monitor ring with smooth Digital AGC (+72 dB max)
        // Handles QMX+ 24-bit no-antenna floor (~-79 dBFS = 0.00011) up to strong S9+ signals!
        if (g_app.cfg.rx_audio_mon && !g_app.radio_tx && !g_app.ssb_tx_active && !g_app.cw_practice_active) {
            float mon_in = (g_app.cfg.mode == OpMode::SSB) ? s_ssb_lpf.process(y48) : y48;
            float ay = fabsf(mon_in);
            // Fast attack (~2 ms), slow release (~250 ms) @ 12 kHz
            if (ay > s_mon_agc_env) {
                s_mon_agc_env += 0.04f * (ay - s_mon_agc_env);
            } else {
                s_mon_agc_env += 0.0004f * (ay - s_mon_agc_env);
            }
            if (s_mon_agc_env < 0.00004f) s_mon_agc_env = 0.00004f; // -88 dBFS floor

            // Target ~0.55 peak; max gain 4000x (+72 dB) so even -79 dBFS hiss is clearly audible
            float gain = 0.55f / s_mon_agc_env;
            if (gain > 4000.0f) gain = 4000.0f;
            if (gain < 1.0f)    gain = 1.0f;

            float out = mon_in * gain;
            // Smooth soft limiter (prevents harsh clipping on strong clicks/QRN)
            out = out / (1.0f + 0.5f * fabsf(out));

            uint32_t next = (s_mon_head + 1) % kMonRingSize;
            if (next != s_mon_tail) {
                s_mon_ring[s_mon_head] = (int16_t)(out * 30000.0f);
                s_mon_head = next;
            }
        }

        s_wf_ring[WF_FFT_SIZE - WF_FFT_HOP + s_wf_hop_cnt] = y48;
        if (++s_wf_hop_cnt >= WF_FFT_HOP) {
            compute_waterfall_frame();
            memmove(s_wf_ring, s_wf_ring + WF_FFT_HOP, (WF_FFT_SIZE - WF_FFT_HOP) * sizeof(float));
            s_wf_hop_cnt = 0;
        }

        float y12 = s_lpf12.process(y48);
        s_decim2_phase ^= 1;
        if (s_decim2_phase == 0 && n6 < 64) {
            s_buf6k[n6++] = y12;
        }
    }

    if (g_app.cfg.mode == OpMode::CW) {
        if (n12 > 0) cw_engine_process_12k(s_buf12k, n12);
    } else if (is_ftx_mode(g_app.cfg.mode)) {
        if (n6 > 0) ft8_engine_push_6k(s_buf6k, n6);
    }
}

bool audio_dsp_pop_waterfall_row(uint8_t out_row[SCREEN_W]) {
    if (s_wf_tail == s_wf_head) return false;
    memcpy(out_row, s_wf_fifo[s_wf_tail], SCREEN_W);
    s_wf_tail = (s_wf_tail + 1) % kWfFifoLen;
    return true;
}

void audio_dsp_get_spectrum(uint8_t out_spec[SCREEN_W]) {
    memcpy(out_spec, s_spec_smooth, SCREEN_W);
}

uint16_t audio_dsp_find_clear_tx_hz(uint16_t min_hz, uint16_t max_hz) {
    // Scan a 7-bin (~82 Hz) sliding window across [min_hz .. max_hz] to find quietest slot
    // (FT8 occupies 50 Hz, FT4 occupies ~83 Hz -> 7 bins covers both cleanly with guard band!)
    int x_start = (int)((min_hz - WF_FT8_MIN_HZ) / WF_BIN_HZ);
    int x_end   = (int)((max_hz - WF_FT8_MIN_HZ) / WF_BIN_HZ);
    if (x_start < 4) x_start = 4;
    if (x_end > SCREEN_W - 8) x_end = SCREEN_W - 8;

    float best_energy = 1e30f;
    int   best_x      = (x_start + x_end) / 2;

    for (int x = x_start; x <= x_end; ++x) {
        float sum = 0.0f;
        for (int k = -1; k <= 6; ++k) {
            sum += s_bin_peak_hold[x + k];
        }
        // Slight preference for mid-passband (1000..2200 Hz) where QMX+ filter is flattest
        float hz = WF_FT8_MIN_HZ + x * WF_BIN_HZ;
        float edge_pen = (hz < 600.0f || hz > 2400.0f) ? 1.35f : 1.0f;
        float score = sum * edge_pen;
        if (score < best_energy) {
            best_energy = score;
            best_x = x;
        }
    }

    float best_hz = WF_FT8_MIN_HZ + best_x * WF_BIN_HZ;
    uint16_t snapped = (uint16_t)(((int)(best_hz + 12.5f) / 25) * 25);
    if (snapped < min_hz) snapped = min_hz;
    if (snapped > max_hz) snapped = max_hz;
    return snapped;
}

void audio_dsp_stop_rx_monitor() {
    s_mon_tail = s_mon_head;
    M5Cardputer.Speaker.stop(kMonSpkChannel);
}

void audio_dsp_set_ssb_lpf(uint8_t mode) {
    if (mode > 2) mode = 1;
    s_ssb_lpf_req = mode;
}
