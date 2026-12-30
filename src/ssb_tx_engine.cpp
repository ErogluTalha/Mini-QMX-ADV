#include "ssb_tx_engine.h"
#include "app_state.h"
#include "audio_dsp.h"
#include "config.h"
#include "qmx_cat.h"
#include "qmx_usb_host.h"

#include <M5Cardputer.h>
#include <driver/gpio.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace {

struct Biquad {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;

    void set_hpf(float fs, float fc, float q = 0.70710678f) {
        float w0 = 2.0f * (float)M_PI * fc / fs;
        float cosw = cosf(w0);
        float sinw = sinf(w0);
        float alpha = sinw / (2.0f * q);
        float a0 = 1.0f + alpha;
        b0 = ((1.0f + cosw) * 0.5f) / a0;
        b1 = -(1.0f + cosw) / a0;
        b2 = ((1.0f + cosw) * 0.5f) / a0;
        a1 = (-2.0f * cosw) / a0;
        a2 = (1.0f - alpha) / a0;
        z1 = z2 = 0.0f;
    }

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

    void set_peaking(float fs, float f0, float gain_db, float q = 1.1f) {
        float A     = powf(10.0f, gain_db / 40.0f);
        float w0    = 2.0f * (float)M_PI * f0 / fs;
        float cosw  = cosf(w0);
        float sinw  = sinf(w0);
        float alpha = sinw / (2.0f * q);
        float a0    = 1.0f + alpha / A;
        b0 = (1.0f + alpha * A) / a0;
        b1 = (-2.0f * cosw) / a0;
        b2 = (1.0f - alpha * A) / a0;
        a1 = (-2.0f * cosw) / a0;
        a2 = (1.0f - alpha / A) / a0;
        z1 = z2 = 0.0f;
    }

    inline float process(float x) {
        float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

constexpr size_t kMicChunk = 240; // 20 ms @ 12 kHz mono

static volatile bool s_start_req  = false;
static volatile bool s_stop_req   = false;
static volatile bool s_tone_mode  = false;
static bool          s_task_started = false;
static QueueHandle_t s_mic_q      = nullptr;

// Double ping-pong buffers for asynchronous M5Unified ES8311 DMA capture
static int16_t s_mic_buf[2][kMicChunk];
static float   s_mic_proc[kMicChunk];
static float   s_zeros[kMicChunk] = {};

static bool is_30m_blocked(uint32_t freq_hz) {
    return (freq_hz >= 10100000UL && freq_hz <= 10150000UL);
}

static void mic_buf_ready_cb(void* args, void* data, size_t length) {
    (void)args;
    (void)length;
    if (!s_mic_q) return;
    uint8_t idx = (data == s_mic_buf[1]) ? 1 : 0;
    xQueueSend(s_mic_q, &idx, 0);
}

static void ssb_tx_task(void* arg) {
    (void)arg;
    Biquad hpf1;
    Biquad hpf2;
    Biquad lpf;
    Biquad eq_peak;
    Biquad post_hpf;
    Biquad post_lpf;

    while (true) {
        if (!s_start_req) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        s_start_req = false;
        s_stop_req  = false;

        if (g_app.cfg.mode != OpMode::SSB ||
            is_30m_blocked(g_app.radio_freq_hz) ||
            !qmx_usb_is_cat_ready() ||
            !qmx_usb_is_uac_out_ready()) {
            s_tone_mode = false;
            continue;
        }

        const bool use_mic_hw = !s_tone_mode;

        // 1. Mark active so rx_audio_mon_task & waterfall immediately yield
        g_app.ssb_tx_active   = true;
        g_app.ssb_tx_start_ms = millis();
        g_app.ssb_mic_vu      = 0.0f;
        g_app.ui_dirty        = true;
        vTaskDelay(pdMS_TO_TICKS(30));

        // 2. If starting directly in Mic mode, switch ES8311 half-duplex: Speaker OFF -> Mic ON
        bool mic_running = false;
        if (use_mic_hw) {
            audio_dsp_stop_rx_monitor();
            M5Cardputer.Speaker.stop();
            M5Cardputer.Speaker.end();
            vTaskDelay(pdMS_TO_TICKS(30));
            gpio_reset_pin(GPIO_NUM_43);
            gpio_reset_pin(GPIO_NUM_46);
            vTaskDelay(pdMS_TO_TICKS(10));

            if (s_mic_q) xQueueReset(s_mic_q);
            auto mcfg = M5Cardputer.Mic.config();
            mcfg.sample_rate = 12000;
            mcfg.stereo      = false;
            M5Cardputer.Mic.config(mcfg);
            M5Cardputer.Mic.setBufferReleaseCallback(nullptr, mic_buf_ready_cb);
            mic_running = M5Cardputer.Mic.begin();
            if (!mic_running) {
                app_set_toast("ES8311 Mic Init Failed!", 2500);
                M5Cardputer.Mic.setBufferReleaseCallback(nullptr, nullptr);
                M5Cardputer.Speaker.begin();
                M5Cardputer.Speaker.setVolume(g_app.cfg.spk_volume);
                g_app.ssb_tx_active = false;
                g_app.ssb_mic_vu    = 0.0f;
                s_tone_mode         = false;
                g_app.ui_dirty      = true;
                continue;
            }
        } else {
            audio_dsp_stop_rx_monitor();
        }

        // 3. Start QMX+ UAC 1.0 ISO OUT, pre-fill silence, then assert SS0; + TX;
        bool uac_ok = qmx_usb_uac_out_start();
        if (!uac_ok) {
            char emsg[32];
            snprintf(emsg, sizeof(emsg), "UAC OUT Err: %ld", (long)qmx_usb_get_uac_out_err());
            app_set_toast(emsg, 2800);
            if (mic_running) {
                M5Cardputer.Mic.end();
                M5Cardputer.Mic.setBufferReleaseCallback(nullptr, nullptr);
                vTaskDelay(pdMS_TO_TICKS(20));
                M5Cardputer.Speaker.begin();
                M5Cardputer.Speaker.setVolume(g_app.cfg.spk_volume);
            }
            g_app.ssb_tx_active = false;
            g_app.ssb_mic_vu    = 0.0f;
            s_tone_mode         = false;
            g_app.ui_dirty      = true;
            continue;
        }

        qmx_usb_uac_out_write_12k(s_zeros, kMicChunk);
        qmx_cat_ssb_ptt(true);
        app_set_toast(s_tone_mode ? "2-TONE TX 700+1900Hz (T/ESC)" : "SSB MIC TX ON (SPC/ESC Stop)", 1800);

        // 4. Configure speech bandpass (4th-order HPF 300/380 Hz + 2700 Hz LPF @ 12 kHz),
        //    DX peaking EQ, post-limiter bandpass & Two-Tone state
        uint8_t cur_eq = g_app.cfg.ssb_tx_eq;
        float hpf_fc = cur_eq ? 380.0f : 300.0f;
        hpf1.set_hpf(12000.0f, hpf_fc, 0.5412f);
        hpf2.set_hpf(12000.0f, hpf_fc, 1.3066f);
        lpf.set_lpf(12000.0f, 2700.0f);
        eq_peak.set_peaking(12000.0f, 2000.0f, 4.5f, 1.1f);
        post_hpf.set_hpf(12000.0f, 300.0f, 0.7071f);
        post_lpf.set_lpf(12000.0f, 2700.0f, 0.7071f);
        float raw_env     = 0.0f;
        float noise_floor = 0.002f;
        float comp_env    = 0.0f;
        float vu_smooth   = 0.0f;

        float ph1 = 0.0f, ph2 = 0.0f;
        const float dph1 = 2.0f * (float)M_PI * 700.0f  / 12000.0f;
        const float dph2 = 2.0f * (float)M_PI * 1900.0f / 12000.0f;
        TickType_t last_wake = xTaskGetTickCount();

        // Prime both ping-pong DMA buffers before entering the loop
        if (mic_running) {
            M5Cardputer.Mic.record(s_mic_buf[0], kMicChunk, 12000, false);
            M5Cardputer.Mic.record(s_mic_buf[1], kMicChunk, 12000, false);
        }

        // 5. Zero-gap streaming loop (Exact 20 ms chunks -> UAC OUT ring)
        while (!s_stop_req) {
            if (g_app.cfg.mode != OpMode::SSB ||
                !qmx_usb_is_cat_ready() ||
                g_app.swr_tripped) {
                break;
            }
            if ((millis() - g_app.ssb_tx_start_ms) >= SSB_TX_TIMEOUT_MS) {
                app_set_toast("SSB TX 180s Timeout!", 3000);
                break;
            }

            if (s_tone_mode) {
                // Calibrated 700 + 1900 Hz Two-Tone SSB Test Signal (0.90 full-scale PEP!)
                for (size_t i = 0; i < kMicChunk; ++i) {
                    s_mic_proc[i] = 0.45f * sinf(ph1) + 0.45f * sinf(ph2);
                    ph1 += dph1;
                    ph2 += dph2;
                    if (ph1 >= 2.0f * (float)M_PI) ph1 -= 2.0f * (float)M_PI;
                    if (ph2 >= 2.0f * (float)M_PI) ph2 -= 2.0f * (float)M_PI;
                }
                g_app.ssb_mic_vu = 0.92f;
                qmx_usb_uac_out_write_12k(s_mic_proc, kMicChunk);

                // Drain any pending mic buffer callbacks so DMA stays alive when toggling back to Mic
                if (mic_running && s_mic_q) {
                    uint8_t idx = 0;
                    while (xQueueReceive(s_mic_q, &idx, 0) == pdTRUE) {
                        M5Cardputer.Mic.record(s_mic_buf[idx], kMicChunk, 12000, false);
                    }
                }
                vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(20));
            } else if (mic_running && s_mic_q) {
                uint8_t buf_idx = 0;
                if (xQueueReceive(s_mic_q, &buf_idx, pdMS_TO_TICKS(50)) == pdTRUE) {
                    const int16_t* src = s_mic_buf[buf_idx];
                    uint8_t eq_mode   = g_app.cfg.ssb_tx_eq;
                    uint8_t comp_mode = g_app.cfg.ssb_tx_comp;
                    bool    gate_on   = g_app.cfg.ssb_tx_gate;
                    if (eq_mode != cur_eq) {
                        cur_eq = eq_mode;
                        float new_fc = cur_eq ? 380.0f : 300.0f;
                        hpf1.set_hpf(12000.0f, new_fc, 0.5412f);
                        hpf2.set_hpf(12000.0f, new_fc, 1.3066f);
                    }

                    // Clean linear pre-gain (25%=4.5x, 100%=18x, 200%=36x)
                    float user_gain = ((float)g_app.cfg.ssb_mic_gain / 100.0f) * 18.0f;
                    float chunk_pk  = 0.0f;

                    for (size_t i = 0; i < kMicChunk; ++i) {
                        float x = (float)src[i] * (1.0f / 32768.0f);
                        // 4th-order Butterworth HPF (24 dB/oct) + 2700 Hz LPF
                        float y = lpf.process(hpf2.process(hpf1.process(x)));

                        // Optional DX TX EQ (+4.5 dB presence around 2 kHz + 380 Hz bass cut)
                        if (eq_mode == 1) {
                            y = eq_peak.process(y);
                        }

                        // Optional adaptive room-noise gate (pre-gain envelope)
                        float gate_gain = 1.0f;
                        if (gate_on) {
                            float ax = fabsf(y);
                            if (ax > raw_env) raw_env += 0.12f * (ax - raw_env);
                            else              raw_env += 0.0015f * (ax - raw_env);

                            // Adapt noise floor down quickly on silence, up slowly only near floor
                            if (raw_env < noise_floor) {
                                noise_floor += 0.02f * (raw_env - noise_floor);
                            } else if (raw_env < noise_floor * 2.2f) {
                                noise_floor += 0.0004f * (raw_env - noise_floor);
                            }
                            if (noise_floor < 0.0012f) noise_floor = 0.0012f;
                            if (noise_floor > 0.012f)  noise_floor = 0.012f;

                            float thr_lo = noise_floor * 1.8f;
                            float thr_hi = noise_floor * 3.8f;
                            if (raw_env < thr_lo) {
                                gate_gain = 0.04f;
                            } else if (raw_env < thr_hi) {
                                float t = (raw_env - thr_lo) / (thr_hi - thr_lo);
                                gate_gain = 0.04f + t * 0.96f;
                            }
                        }

                        y *= (user_gain * gate_gain);

                        // Selectable Speech Compression (0=OFF, 1=Norm 3:1, 2=DX 6:1 + 1.65x makeup)
                        float comp_g = 1.0f;
                        if (comp_mode > 0) {
                            float ay = fabsf(y);
                            if (ay > comp_env) comp_env += 0.15f * (ay - comp_env);
                            else               comp_env += 0.0015f * (ay - comp_env);

                            if (comp_mode == 1) {
                                if (comp_env > 0.45f) {
                                    float target = 0.45f + (comp_env - 0.45f) * 0.35f;
                                    comp_g = target / comp_env;
                                }
                            } else {
                                if (comp_env > 0.28f) {
                                    float target = 0.28f + (comp_env - 0.28f) * 0.16f;
                                    comp_g = (target / comp_env) * 1.65f;
                                } else {
                                    comp_g = 1.65f;
                                }
                            }
                        }
                        y *= comp_g;

                        // Smooth peak limiter -> full-scale QMX+ PEP without hard clipping
                        y = 0.94f * tanhf(y);

                        // 2nd-stage post-limiter bandpass (300-2700 Hz) to strip >2.7 kHz harmonics
                        y = post_lpf.process(post_hpf.process(y));
                        if (y > 0.96f)  y = 0.96f;
                        if (y < -0.96f) y = -0.96f;
                        s_mic_proc[i] = y;

                        float ap = fabsf(y);
                        if (ap > chunk_pk) chunk_pk = ap;
                    }

                    // Immediately re-queue this DMA buffer so capture stays gap-free
                    M5Cardputer.Mic.record(s_mic_buf[buf_idx], kMicChunk, 12000, false);

                    vu_smooth = 0.55f * vu_smooth + 0.45f * (chunk_pk / 0.94f);
                    if (vu_smooth > 1.0f) vu_smooth = 1.0f;
                    g_app.ssb_mic_vu = vu_smooth;

                    qmx_usb_uac_out_write_12k(s_mic_proc, kMicChunk);
                    last_wake = xTaskGetTickCount();
                }
            } else {
                // Started directly in 2-Tone mode and user pressed T -> stop cleanly
                break;
            }
        }

        // 6. Guaranteed safe cleanup -> RX; -> SS2; -> UAC OUT stop -> Mic OFF -> Speaker ON
        qmx_usb_uac_out_write_12k(s_zeros, kMicChunk);
        qmx_cat_ssb_ptt(false);
        qmx_usb_uac_out_stop();

        if (mic_running) {
            M5Cardputer.Mic.end();
            M5Cardputer.Mic.setBufferReleaseCallback(nullptr, nullptr);
            vTaskDelay(pdMS_TO_TICKS(20));
            M5Cardputer.Speaker.begin();
            M5Cardputer.Speaker.setVolume(g_app.cfg.spk_volume);
        }

        s_tone_mode         = false;
        g_app.ssb_tx_active = false;
        g_app.ssb_mic_vu    = 0.0f;
        g_app.ui_dirty      = true;
    }
}

} // namespace

void ssb_tx_engine_init() {
    if (!s_mic_q) {
        s_mic_q = xQueueCreate(4, sizeof(uint8_t));
    }
    if (!s_task_started) {
        s_task_started = true;
        xTaskCreatePinnedToCore(ssb_tx_task, "ssb_tx", 3072, nullptr, 3, nullptr, 1);
    }
}

bool ssb_tx_engine_start() {
    if (g_app.ssb_tx_active || s_start_req) return true;

    if (g_app.cfg.mode != OpMode::SSB) {
        return false;
    }
    if (is_30m_blocked(g_app.radio_freq_hz)) {
        app_set_toast("30m SSB TX Blocked!", 2500);
        return false;
    }
    if (!qmx_usb_is_cat_ready()) {
        app_set_toast("QMX+ Not Connected!", 2200);
        return false;
    }
    if (!qmx_usb_is_uac_out_ready()) {
        app_set_toast("QMX+ UAC OUT Missing!", 2500);
        return false;
    }

    s_stop_req  = false;
    s_start_req = true;
    return true;
}

void ssb_tx_engine_stop() {
    s_start_req = false;
    if (g_app.ssb_tx_active) {
        s_stop_req = true;
    } else {
        s_tone_mode = false;
    }
}

void ssb_tx_engine_toggle() {
    if (g_app.ssb_tx_active || s_start_req) {
        ssb_tx_engine_stop();
    } else {
        s_tone_mode = false;
        ssb_tx_engine_start();
    }
}

void ssb_tx_engine_toggle_tone() {
    if (!g_app.ssb_tx_active && !s_start_req) {
        s_tone_mode = true;
        ssb_tx_engine_start();
    } else if (s_tone_mode) {
        ssb_tx_engine_stop();
    } else {
        s_tone_mode = true;
        app_set_toast("2-TONE TX 700+1900Hz", 1600);
    }
}

bool ssb_tx_engine_is_active() {
    return g_app.ssb_tx_active;
}

bool ssb_tx_engine_is_tone() {
    return g_app.ssb_tx_active && s_tone_mode;
}
