#include "ssb_tx_engine.h"
#include "app_state.h"
#include "audio_dsp.h"
#include "config.h"
#include "qmx_cat.h"
#include "qmx_usb_host.h"

#include <M5Cardputer.h>
#include <SD.h>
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

// Shared 6-Stage 12 kHz Speech DSP Chain (used identically by Live Mic TX, Voice Keyer Rec, and Mic Test)
struct SsbSpeechDsp {
    Biquad   hpf1, hpf2, lpf, eq_peak, post_hpf, post_lpf;
    uint8_t  cur_eq      = 0;
    float    raw_env     = 0.0f;
    float    noise_floor = 0.0010f;
    float    gate_gain   = 1.0f;
    uint16_t gate_hold   = 0;
    float    comp_env    = 0.0f;
    float    vu_smooth   = 0.0f;

    void reset(uint8_t eq_mode) {
        cur_eq = eq_mode;
        float fc = cur_eq ? 380.0f : 300.0f;
        hpf1.set_hpf(12000.0f, fc, 0.5412f);
        hpf2.set_hpf(12000.0f, fc, 1.3066f);
        lpf.set_lpf(12000.0f, 2700.0f);
        eq_peak.set_peaking(12000.0f, 2000.0f, 4.5f, 1.1f);
        post_hpf.set_hpf(12000.0f, 300.0f, 0.7071f);
        post_lpf.set_lpf(12000.0f, 2700.0f, 0.7071f);
        raw_env     = 0.0f;
        noise_floor = 0.0010f;
        gate_gain   = 1.0f;
        gate_hold   = 3360; // Start open (280 ms) so first syllable is never clipped
        comp_env    = 0.0f;
        vu_smooth   = 0.0f;
    }

    float process_chunk(const int16_t* src, float* dst, size_t n) {
        uint8_t eq_mode   = g_app.cfg.ssb_tx_eq;
        uint8_t comp_mode = g_app.cfg.ssb_tx_comp;
        bool    gate_on   = g_app.cfg.ssb_tx_gate;
        if (eq_mode != cur_eq) {
            cur_eq = eq_mode;
            float new_fc = cur_eq ? 380.0f : 300.0f;
            hpf1.set_hpf(12000.0f, new_fc, 0.5412f);
            hpf2.set_hpf(12000.0f, new_fc, 1.3066f);
        }

        float user_gain = ((float)g_app.cfg.ssb_mic_gain / 100.0f) * 18.0f;
        float chunk_pk  = 0.0f;

        for (size_t i = 0; i < n; ++i) {
            float x = (float)src[i] * (1.0f / 32768.0f);
            float y = lpf.process(hpf2.process(hpf1.process(x)));

            if (eq_mode == 1) {
                y = eq_peak.process(y);
            }

            // Broadcast-style VOX-hangover Noise Gate (280 ms hold, smooth 1ms/100ms ramp, -16.5 dB floor)
            // Tuned for Cardputer-Adv ES8311 raw mic levels so soft consonants ("Wh-", "S", "F") never chop.
            float g_apply = 1.0f;
            if (gate_on) {
                float ax = fabsf(y);
                if (ax > raw_env) raw_env += 0.15f * (ax - raw_env);
                else              raw_env += 0.0012f * (ax - raw_env);

                // Track true room silence only (never ratchet up during speech tails!)
                if (raw_env < noise_floor) {
                    noise_floor += 0.01f * (raw_env - noise_floor);
                } else if (raw_env < noise_floor * 1.5f) {
                    noise_floor += 0.00005f * (raw_env - noise_floor);
                }
                if (noise_floor < 0.0006f) noise_floor = 0.0006f;
                if (noise_floor > 0.0045f) noise_floor = 0.0045f;

                float thr_open = noise_floor * 1.6f;
                if (raw_env >= thr_open) {
                    gate_hold = 3360; // 280 ms hangover @ 12 kHz
                } else if (gate_hold > 0) {
                    gate_hold--;
                }

                float target_g = (gate_hold > 0) ? 1.0f : 0.15f;
                if (target_g > gate_gain) gate_gain += 0.08f * (target_g - gate_gain);
                else                      gate_gain += 0.0008f * (target_g - gate_gain);
                g_apply = gate_gain;
            }

            y *= (user_gain * g_apply);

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

            y = 0.94f * tanhf(y);
            y = post_lpf.process(post_hpf.process(y));
            if (y >  0.96f) y =  0.96f;
            if (y < -0.96f) y = -0.96f;
            dst[i] = y;

            float ap = fabsf(y);
            if (ap > chunk_pk) chunk_pk = ap;
        }

        vu_smooth = 0.55f * vu_smooth + 0.45f * (chunk_pk / 0.94f);
        if (vu_smooth > 1.0f) vu_smooth = 1.0f;
        return vu_smooth;
    }
};

constexpr size_t kMicChunk = 240; // 20 ms @ 12 kHz mono

enum class ReqOp : uint8_t {
    NONE = 0,
    LIVE_MIC_TX,
    LIVE_TONE_TX,
    VK_REC_CQ1,
    VK_REC_CQ2,
    VK_PLAY_CQ1,
    VK_PLAY_CQ2,
    VK_PREV_CQ1,
    VK_PREV_CQ2,
    VK_MIC_TEST
};

static volatile ReqOp s_req_op      = ReqOp::NONE;
static volatile bool  s_stop_req    = false;
static volatile bool  s_tone_mode   = false;
static bool           s_task_started = false;
static QueueHandle_t  s_mic_q       = nullptr;

// Double ping-pong buffers for asynchronous M5Unified ES8311 DMA capture (also reused for SD playback when Mic is off)
static int16_t       s_mic_buf[2][kMicChunk];
static float         s_mic_proc[kMicChunk];
static const float   s_zeros[kMicChunk] = {};

static bool is_30m_blocked(uint32_t freq_hz) {
    return (freq_hz >= 10100000UL && freq_hz <= 10150000UL);
}

static const char* vk_slot_path(uint8_t slot) {
    return (slot == 1) ? APP_SD_CQ2_PATH : APP_SD_CQ1_PATH;
}

static void mic_buf_ready_cb(void* args, void* data, size_t length) {
    (void)args;
    (void)length;
    if (!s_mic_q) return;
    uint8_t idx = (data == s_mic_buf[1]) ? 1 : 0;
    xQueueSend(s_mic_q, &idx, 0);
}

static bool switch_es8311_to_mic() {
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
    if (!M5Cardputer.Mic.begin()) {
        M5Cardputer.Mic.setBufferReleaseCallback(nullptr, nullptr);
        M5Cardputer.Speaker.begin();
        M5Cardputer.Speaker.setVolume(g_app.cfg.spk_volume);
        return false;
    }
    return true;
}

static void restore_es8311_to_speaker() {
    M5Cardputer.Mic.end();
    M5Cardputer.Mic.setBufferReleaseCallback(nullptr, nullptr);
    vTaskDelay(pdMS_TO_TICKS(20));
    M5Cardputer.Speaker.begin();
    M5Cardputer.Speaker.setVolume(g_app.cfg.spk_volume);
}

// Record DSP-processed 12 kHz mono PCM to SD file (NO RF TX!)
static bool run_vk_record_to_sd(SsbSpeechDsp& dsp, const char* path, uint8_t vk_state, uint32_t max_ms, const char* toast_msg) {
    if (!g_app.sd_mounted) {
        app_set_toast("No MicroSD card!", 2000);
        return false;
    }
    if (!SD.exists(APP_SD_DIR)) SD.mkdir(APP_SD_DIR);

    g_app.ssb_tx_active   = true; // Pause RX monitor & waterfall while ES8311 is in Mic mode
    g_app.ssb_vk_state    = vk_state;
    g_app.ssb_vk_start_ms = millis();
    g_app.ssb_mic_vu      = 0.0f;
    g_app.ui_dirty        = true;
    vTaskDelay(pdMS_TO_TICKS(30));

    if (!switch_es8311_to_mic()) {
        app_set_toast("ES8311 Mic Init Failed!", 2200);
        g_app.ssb_vk_state  = 0;
        g_app.ssb_tx_active = false;
        g_app.ui_dirty      = true;
        return false;
    }

    if (SD.exists(path)) SD.remove(path);
    File f = SD.open(path, FILE_WRITE);
    if (!f) {
        restore_es8311_to_speaker();
        app_set_toast("SD Write Error!", 2200);
        g_app.ssb_vk_state  = 0;
        g_app.ssb_tx_active = false;
        g_app.ui_dirty      = true;
        return false;
    }

    dsp.reset(g_app.cfg.ssb_tx_eq);
    app_set_toast(toast_msg, 1800);

    M5Cardputer.Mic.record(s_mic_buf[0], kMicChunk, 12000, false);
    M5Cardputer.Mic.record(s_mic_buf[1], kMicChunk, 12000, false);

    uint32_t t0 = millis();
    bool completed_normally = true;
    while (!s_stop_req && (millis() - t0) < max_ms) {
        uint8_t buf_idx = 0;
        if (xQueueReceive(s_mic_q, &buf_idx, pdMS_TO_TICKS(50)) == pdTRUE) {
            float vu = dsp.process_chunk(s_mic_buf[buf_idx], s_mic_proc, kMicChunk);
            M5Cardputer.Mic.record(s_mic_buf[buf_idx], kMicChunk, 12000, false);
            g_app.ssb_mic_vu = vu;

            // Convert s_mic_proc (float[240]) in-place into int16_t[240] (safe: 2*i <= 4*i)
            int16_t* pcm_out = reinterpret_cast<int16_t*>(s_mic_proc);
            for (size_t i = 0; i < kMicChunk; ++i) {
                float s = s_mic_proc[i] * 32767.0f;
                if (s >  32767.0f) s =  32767.0f;
                if (s < -32767.0f) s = -32767.0f;
                pcm_out[i] = (int16_t)s;
            }
            f.write(reinterpret_cast<const uint8_t*>(pcm_out), kMicChunk * sizeof(int16_t));
        }
    }
    if (s_stop_req) completed_normally = false;

    f.close();
    restore_es8311_to_speaker();
    g_app.ssb_mic_vu = 0.0f;
    return completed_normally;
}

// Local speaker playback of 5s Mic DSP Test or CQ1/CQ2 Preview (NO RF TX!)
static void run_vk_play_speaker(const char* path, uint8_t vk_state, const char* toast_msg) {
    File f = SD.open(path, FILE_READ);
    if (!f) {
        g_app.ssb_vk_state  = 0;
        g_app.ssb_tx_active = false;
        g_app.ui_dirty      = true;
        return;
    }

    g_app.ssb_tx_active   = true; // Pause RX monitor & waterfall while speaker plays PCM
    g_app.ssb_vk_state    = vk_state;
    g_app.ssb_vk_start_ms = millis();
    g_app.ui_dirty        = true;
    audio_dsp_stop_rx_monitor();
    M5Cardputer.Speaker.setVolume(g_app.cfg.spk_volume > 0 ? g_app.cfg.spk_volume : 180);
    app_set_toast(toast_msg, 3500);

    int bidx = 0;
    while (!s_stop_req && f.available() >= (int)(kMicChunk * sizeof(int16_t))) {
        while (!s_stop_req && M5Cardputer.Speaker.isPlaying(0) >= 2) {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
        if (s_stop_req) break;
        int16_t* dst = s_mic_buf[bidx];
        bidx ^= 1;
        size_t got = f.read(reinterpret_cast<uint8_t*>(dst), kMicChunk * sizeof(int16_t));
        if (got < kMicChunk * sizeof(int16_t)) break;

        float pk = 0.0f;
        for (size_t i = 0; i < kMicChunk; ++i) {
            float a = fabsf((float)dst[i]) * (1.0f / 32768.0f);
            if (a > pk) pk = a;
        }
        g_app.ssb_mic_vu = pk;
        M5Cardputer.Speaker.playRaw(dst, kMicChunk, 12000, false, 1, 0, false);
    }
    while (!s_stop_req && M5Cardputer.Speaker.isPlaying(0) > 0) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    M5Cardputer.Speaker.stop(0);
    f.close();
    g_app.ssb_vk_state  = 0;
    g_app.ssb_tx_active = false;
    g_app.ssb_mic_vu    = 0.0f;
    g_app.ui_dirty      = true;
}

// Transmit recorded CQ1/CQ2 PCM file over QMX+ UAC OUT (Real SSB RF TX!)
static void run_vk_play_tx(uint8_t slot) {
    const char* path = vk_slot_path(slot);
    if (!g_app.sd_mounted || !SD.exists(path)) {
        app_set_toast(slot == 1 ? "CQ2 Empty! Press R to Rec" : "CQ1 Empty! Press R to Rec", 2200);
        return;
    }
    if (g_app.cfg.mode != OpMode::SSB || is_30m_blocked(g_app.radio_freq_hz) ||
        !qmx_usb_is_cat_ready() || !qmx_usb_is_uac_out_ready()) {
        app_set_toast("QMX+ SSB TX Not Ready!", 2200);
        return;
    }

    File f = SD.open(path, FILE_READ);
    if (!f || f.size() < kMicChunk * sizeof(int16_t)) {
        if (f) f.close();
        app_set_toast("CQ Recording Empty!", 2000);
        return;
    }

    g_app.ssb_tx_active   = true;
    g_app.ssb_tx_start_ms = millis();
    g_app.ssb_vk_state    = (slot == 1) ? 4 : 3;
    g_app.ssb_vk_start_ms = millis();
    g_app.ssb_mic_vu      = 0.0f;
    g_app.ui_dirty        = true;
    audio_dsp_stop_rx_monitor();
    vTaskDelay(pdMS_TO_TICKS(30));

    if (!qmx_usb_uac_out_start()) {
        f.close();
        char emsg[32];
        snprintf(emsg, sizeof(emsg), "UAC OUT Err: %ld", (long)qmx_usb_get_uac_out_err());
        app_set_toast(emsg, 2500);
        g_app.ssb_vk_state  = 0;
        g_app.ssb_tx_active = false;
        g_app.ui_dirty      = true;
        return;
    }

    qmx_usb_uac_out_write_12k(s_zeros, kMicChunk);
    qmx_cat_ssb_ptt(true);
    app_set_toast(slot == 1 ? "TX Voice CQ2 (SPC/ESC Stop)" : "TX Voice CQ1 (SPC/ESC Stop)", 1800);

    TickType_t last_wake = xTaskGetTickCount();
    while (!s_stop_req && !g_app.swr_tripped && qmx_usb_is_cat_ready() && g_app.cfg.mode == OpMode::SSB) {
        size_t got = f.read(reinterpret_cast<uint8_t*>(s_mic_buf[0]), kMicChunk * sizeof(int16_t));
        if (got < kMicChunk * sizeof(int16_t)) break;

        float pk = 0.0f;
        for (size_t i = 0; i < kMicChunk; ++i) {
            float v = (float)s_mic_buf[0][i] * (1.0f / 32768.0f);
            s_mic_proc[i] = v;
            float a = fabsf(v);
            if (a > pk) pk = a;
        }
        g_app.ssb_mic_vu = pk;
        qmx_usb_uac_out_write_12k(s_mic_proc, kMicChunk);
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(20));
    }

    f.close();
    qmx_usb_uac_out_write_12k(s_zeros, kMicChunk);
    qmx_cat_ssb_ptt(false);
    qmx_usb_uac_out_stop();

    g_app.ssb_vk_state  = 0;
    g_app.ssb_tx_active = false;
    g_app.ssb_mic_vu    = 0.0f;
    g_app.ui_dirty      = true;
}

static void ssb_tx_task(void* arg) {
    (void)arg;
    SsbSpeechDsp dsp;

    while (true) {
        ReqOp op = s_req_op;
        if (op == ReqOp::NONE) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        s_req_op   = ReqOp::NONE;
        s_stop_req = false;

        if (op == ReqOp::VK_REC_CQ1 || op == ReqOp::VK_REC_CQ2) {
            uint8_t slot = (op == ReqOp::VK_REC_CQ2) ? 1 : 0;
            run_vk_record_to_sd(dsp, vk_slot_path(slot), slot == 1 ? 2 : 1,
                                (uint32_t)SSB_VK_MAX_SEC * 1000UL,
                                slot == 1 ? "REC CQ2 (Max 8s, SPC Stop)" : "REC CQ1 (Max 8s, SPC Stop)");
            g_app.ssb_vk_state  = 0;
            g_app.ssb_tx_active = false;
            g_app.ui_dirty      = true;
            app_set_toast(slot == 1 ? "CQ2 Saved to SD!" : "CQ1 Saved to SD!", 1800);
            continue;
        }

        if (op == ReqOp::VK_MIC_TEST) {
            bool ok = run_vk_record_to_sd(dsp, APP_SD_MICTEST_PATH, 5,
                                          (uint32_t)SSB_MICTEST_SEC * 1000UL,
                                          "MIC TEST: Speak (5s)...");
            if (ok && !s_stop_req) {
                run_vk_play_speaker(APP_SD_MICTEST_PATH, 6, "Playing Back Mic DSP Test...");
            } else {
                g_app.ssb_vk_state  = 0;
                g_app.ssb_tx_active = false;
                g_app.ui_dirty      = true;
            }
            continue;
        }

        if (op == ReqOp::VK_PREV_CQ1 || op == ReqOp::VK_PREV_CQ2) {
            uint8_t slot = (op == ReqOp::VK_PREV_CQ2) ? 1 : 0;
            run_vk_play_speaker(vk_slot_path(slot), slot == 1 ? 8 : 7,
                                slot == 1 ? "Preview CQ2 (Spk, No RF)" : "Preview CQ1 (Spk, No RF)");
            continue;
        }

        if (op == ReqOp::VK_PLAY_CQ1 || op == ReqOp::VK_PLAY_CQ2) {
            run_vk_play_tx(op == ReqOp::VK_PLAY_CQ2 ? 1 : 0);
            continue;
        }

        // --- Live Mic TX or 2-Tone Test ---
        s_tone_mode = (op == ReqOp::LIVE_TONE_TX);
        if (g_app.cfg.mode != OpMode::SSB ||
            is_30m_blocked(g_app.radio_freq_hz) ||
            !qmx_usb_is_cat_ready() ||
            !qmx_usb_is_uac_out_ready()) {
            s_tone_mode = false;
            continue;
        }

        const bool use_mic_hw = !s_tone_mode;
        g_app.ssb_tx_active   = true;
        g_app.ssb_tx_start_ms = millis();
        g_app.ssb_mic_vu      = 0.0f;
        g_app.ui_dirty        = true;
        vTaskDelay(pdMS_TO_TICKS(30));

        bool mic_running = false;
        if (use_mic_hw) {
            mic_running = switch_es8311_to_mic();
            if (!mic_running) {
                app_set_toast("ES8311 Mic Init Failed!", 2500);
                g_app.ssb_tx_active = false;
                g_app.ssb_mic_vu    = 0.0f;
                s_tone_mode         = false;
                g_app.ui_dirty      = true;
                continue;
            }
        } else {
            audio_dsp_stop_rx_monitor();
        }

        if (!qmx_usb_uac_out_start()) {
            char emsg[32];
            snprintf(emsg, sizeof(emsg), "UAC OUT Err: %ld", (long)qmx_usb_get_uac_out_err());
            app_set_toast(emsg, 2800);
            if (mic_running) restore_es8311_to_speaker();
            g_app.ssb_tx_active = false;
            g_app.ssb_mic_vu    = 0.0f;
            s_tone_mode         = false;
            g_app.ui_dirty      = true;
            continue;
        }

        qmx_usb_uac_out_write_12k(s_zeros, kMicChunk);
        qmx_cat_ssb_ptt(true);
        app_set_toast(s_tone_mode ? "2-TONE TX 700+1900Hz (T/ESC)" : "SSB MIC TX ON (SPC/ESC Stop)", 1800);

        dsp.reset(g_app.cfg.ssb_tx_eq);
        float ph1 = 0.0f, ph2 = 0.0f;
        const float dph1 = 2.0f * (float)M_PI * 700.0f  / 12000.0f;
        const float dph2 = 2.0f * (float)M_PI * 1900.0f / 12000.0f;
        TickType_t last_wake = xTaskGetTickCount();

        if (mic_running) {
            M5Cardputer.Mic.record(s_mic_buf[0], kMicChunk, 12000, false);
            M5Cardputer.Mic.record(s_mic_buf[1], kMicChunk, 12000, false);
        }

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
                for (size_t i = 0; i < kMicChunk; ++i) {
                    s_mic_proc[i] = 0.45f * sinf(ph1) + 0.45f * sinf(ph2);
                    ph1 += dph1;
                    ph2 += dph2;
                    if (ph1 >= 2.0f * (float)M_PI) ph1 -= 2.0f * (float)M_PI;
                    if (ph2 >= 2.0f * (float)M_PI) ph2 -= 2.0f * (float)M_PI;
                }
                g_app.ssb_mic_vu = 0.92f;
                qmx_usb_uac_out_write_12k(s_mic_proc, kMicChunk);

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
                    float vu = dsp.process_chunk(s_mic_buf[buf_idx], s_mic_proc, kMicChunk);
                    M5Cardputer.Mic.record(s_mic_buf[buf_idx], kMicChunk, 12000, false);
                    g_app.ssb_mic_vu = vu;
                    qmx_usb_uac_out_write_12k(s_mic_proc, kMicChunk);
                    last_wake = xTaskGetTickCount();
                }
            } else {
                break;
            }
        }

        qmx_usb_uac_out_write_12k(s_zeros, kMicChunk);
        qmx_cat_ssb_ptt(false);
        qmx_usb_uac_out_stop();

        if (mic_running) restore_es8311_to_speaker();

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
        xTaskCreatePinnedToCore(ssb_tx_task, "ssb_tx", 4096, nullptr, 3, nullptr, 1);
    }
}

bool ssb_tx_engine_start() {
    if (g_app.ssb_tx_active || s_req_op != ReqOp::NONE) return true;
    if (g_app.cfg.mode != OpMode::SSB) return false;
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
    s_stop_req = false;
    s_req_op   = ReqOp::LIVE_MIC_TX;
    return true;
}

void ssb_tx_engine_stop() {
    s_req_op = ReqOp::NONE;
    if (g_app.ssb_tx_active || g_app.ssb_vk_state != 0) {
        s_stop_req = true;
    } else {
        s_tone_mode = false;
    }
}

void ssb_tx_engine_toggle() {
    if (g_app.ssb_tx_active || s_req_op != ReqOp::NONE) {
        ssb_tx_engine_stop();
    } else {
        ssb_tx_engine_start();
    }
}

void ssb_tx_engine_toggle_tone() {
    if (!g_app.ssb_tx_active && s_req_op == ReqOp::NONE) {
        if (g_app.cfg.mode != OpMode::SSB) return;
        if (is_30m_blocked(g_app.radio_freq_hz)) {
            app_set_toast("30m SSB TX Blocked!", 2500);
            return;
        }
        if (!qmx_usb_is_cat_ready() || !qmx_usb_is_uac_out_ready()) {
            app_set_toast("QMX+ UAC OUT Not Ready!", 2200);
            return;
        }
        s_stop_req = false;
        s_req_op   = ReqOp::LIVE_TONE_TX;
    } else if (s_tone_mode) {
        ssb_tx_engine_stop();
    } else if (g_app.ssb_vk_state == 0) {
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

bool ssb_vk_start_record(uint8_t slot) {
    if (g_app.ssb_tx_active || s_req_op != ReqOp::NONE) return false;
    if (!g_app.sd_mounted) {
        app_set_toast("No MicroSD card!", 2000);
        return false;
    }
    s_stop_req = false;
    s_req_op   = (slot == 1) ? ReqOp::VK_REC_CQ2 : ReqOp::VK_REC_CQ1;
    return true;
}

bool ssb_vk_start_play(uint8_t slot) {
    if (g_app.ssb_tx_active || s_req_op != ReqOp::NONE) return false;
    if (!g_app.sd_mounted || !SD.exists(vk_slot_path(slot))) {
        app_set_toast(slot == 1 ? "CQ2 Empty! Press R to Rec" : "CQ1 Empty! Press R to Rec", 2200);
        return false;
    }
    if (g_app.cfg.mode != OpMode::SSB) return false;
    if (is_30m_blocked(g_app.radio_freq_hz)) {
        app_set_toast("30m SSB TX Blocked!", 2500);
        return false;
    }
    if (!qmx_usb_is_cat_ready() || !qmx_usb_is_uac_out_ready()) {
        app_set_toast("QMX+ SSB TX Not Ready!", 2200);
        return false;
    }
    s_stop_req = false;
    s_req_op   = (slot == 1) ? ReqOp::VK_PLAY_CQ2 : ReqOp::VK_PLAY_CQ1;
    return true;
}

bool ssb_vk_start_preview(uint8_t slot) {
    if (g_app.ssb_tx_active || s_req_op != ReqOp::NONE) return false;
    if (!g_app.sd_mounted || !SD.exists(vk_slot_path(slot))) {
        app_set_toast(slot == 1 ? "CQ2 Empty! Press R to Rec" : "CQ1 Empty! Press R to Rec", 2200);
        return false;
    }
    s_stop_req = false;
    s_req_op   = (slot == 1) ? ReqOp::VK_PREV_CQ2 : ReqOp::VK_PREV_CQ1;
    return true;
}

bool ssb_vk_start_mic_test() {
    if (g_app.ssb_tx_active || s_req_op != ReqOp::NONE) return false;
    if (!g_app.sd_mounted) {
        app_set_toast("No MicroSD card!", 2000);
        return false;
    }
    s_stop_req = false;
    s_req_op   = ReqOp::VK_MIC_TEST;
    return true;
}

void ssb_vk_stop() {
    ssb_tx_engine_stop();
}

bool ssb_vk_delete(uint8_t slot) {
    if (!g_app.sd_mounted) return false;
    const char* path = vk_slot_path(slot);
    if (SD.exists(path)) {
        return SD.remove(path);
    }
    return false;
}

float ssb_vk_get_duration_sec(uint8_t slot) {
    if (!g_app.sd_mounted) return 0.0f;
    const char* path = vk_slot_path(slot);
    if (!SD.exists(path)) return 0.0f;
    File f = SD.open(path, FILE_READ);
    if (!f) return 0.0f;
    size_t sz = f.size();
    f.close();
    return (float)sz / 24000.0f; // 12000 Hz * 2 bytes/sample
}

bool ssb_vk_is_active() {
    return (g_app.ssb_vk_state != 0);
}
