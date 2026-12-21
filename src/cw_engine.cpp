#include "cw_engine.h"
#include "app_state.h"
#include "qmx_cat.h"
#include "qmx_usb_host.h"

#include <M5Cardputer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace {

struct MorseEntry {
    const char* code;
    char ch;
};

static const MorseEntry kMorseTable[] = {
    { ".-",     'A' }, { "-...",   'B' }, { "-.-.",   'C' }, { "-..",    'D' },
    { ".",      'E' }, { "..-.",   'F' }, { "--.",    'G' }, { "....",   'H' },
    { "..",     'I' }, { ".---",   'J' }, { "-.-",    'K' }, { ".-..",   'L' },
    { "--",     'M' }, { "-.",     'N' }, { "---",    'O' }, { ".--.",   'P' },
    { "--.-",   'Q' }, { ".-.",    'R' }, { "...",    'S' }, { "-",      'T' },
    { "..-",    'U' }, { "...-",   'V' }, { ".--",    'W' }, { "-..-",   'X' },
    { "-.--",   'Y' }, { "--..",   'Z' },
    { "-----",  '0' }, { ".----",  '1' }, { "..---",  '2' }, { "...--",  '3' },
    { "....-",  '4' }, { ".....",  '5' }, { "-....",  '6' }, { "--...",  '7' },
    { "---..",  '8' }, { "----.",  '9' },
    { "-..-.",  '/' }, { "..--..", '?' }, { ".-.-.-", '.' }, { "--..--", ',' },
    { "-....-", '-' }, { "-...-",  '=' }, { ".-.-.",  '+' }, { ".--.-.", '@' },
    { "...-.-", '#' }, // SK prosign
    { "-.--.",  '(' }, { "-.--.-", ')' }
};

static char decode_morse_symbol(const char* sym) {
    for (size_t i = 0; i < sizeof(kMorseTable) / sizeof(kMorseTable[0]); ++i) {
        if (strcmp(sym, kMorseTable[i].code) == 0) {
            return kMorseTable[i].ch;
        }
    }
    return '\0'; // Silently reject garbled/invalid Morse sequences (never print '*')
}

static const char* encode_morse_char(char c) {
    c = (char)toupper((unsigned char)c);
    for (size_t i = 0; i < sizeof(kMorseTable) / sizeof(kMorseTable[0]); ++i) {
        if (kMorseTable[i].ch == c) {
            return kMorseTable[i].code;
        }
    }
    return nullptr;
}

// Offline CW Speaker Practice Queue / State
static char              s_prac_queue[CW_TX_BUF_LEN];
static volatile bool     s_prac_pending = false;
static volatile bool     s_prac_abort   = false;
static bool              s_prac_task_started = false;

// Sleep in short slices so abort responds within ~10 ms
static bool prac_wait_ms(uint32_t ms) {
    uint32_t elapsed = 0;
    static uint8_t s_pt_div = 0;
    while (elapsed < ms) {
        if (s_prac_abort) return false;
        uint32_t step = (ms - elapsed > 10) ? 10 : (ms - elapsed);
        vTaskDelay(pdMS_TO_TICKS(step));
        elapsed += step;
        if ((++s_pt_div & 1U) == 0U) {
            bool on = g_app.cw_tone_active;
            g_app.cw_tape[g_app.cw_tape_head] = on ? 2 : 0;
            g_app.cw_tape_head = (uint8_t)((g_app.cw_tape_head + 1U) & 63U);
            if (on) {
                g_app.cw_freq_err_hz = 0.0f;
                g_app.cw_lock_ms     = millis();
            }
        }
    }
    return !s_prac_abort;
}

static void cw_practice_task(void* arg) {
    char msg[CW_TX_BUF_LEN];
    while (true) {
        if (!s_prac_pending) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        app_state_lock();
        strncpy(msg, s_prac_queue, sizeof(msg) - 1);
        msg[sizeof(msg) - 1] = '\0';
        s_prac_pending = false;
        s_prac_abort   = false;
        g_app.cw_practice_active = true;
        strncpy(g_app.cw_practice_msg, msg, sizeof(g_app.cw_practice_msg) - 1);
        g_app.cw_practice_msg[sizeof(g_app.cw_practice_msg) - 1] = '\0';
        g_app.ui_dirty = true;
        app_state_unlock();

        M5Cardputer.Speaker.setVolume(g_app.cfg.spk_volume);

        for (size_t i = 0; msg[i] != '\0' && !s_prac_abort; ++i) {
            uint8_t  wpm   = g_app.cfg.cw_wpm;
            if (wpm < CW_MIN_WPM) wpm = CW_MIN_WPM;
            uint32_t dit   = 1200U / (uint32_t)wpm; // Standard PARIS timing
            uint16_t pitch = g_app.cfg.cw_pitch_hz;

            char c = msg[i];
            if (c == ' ') {
                // Word gap: 7 dits total (3 already elapsed after previous char -> +4 dits)
                prac_wait_ms(dit * 4U);
                continue;
            }

            const char* code = encode_morse_char(c);
            if (!code) continue;

            for (size_t k = 0; code[k] != '\0' && !s_prac_abort; ++k) {
                uint32_t on_ms = (code[k] == '-') ? (dit * 3U) : dit;
                g_app.cw_tone_active = true;
                M5Cardputer.Speaker.tone((float)pitch);
                bool ok = prac_wait_ms(on_ms);
                M5Cardputer.Speaker.stop();
                g_app.cw_tone_active = false;
                if (!ok) break;

                // Intra-character gap: 1 dit between elements
                if (code[k + 1] != '\0') {
                    if (!prac_wait_ms(dit)) break;
                }
            }

            // Inter-character gap: 3 dits between characters
            if (!s_prac_abort && msg[i + 1] != '\0') {
                prac_wait_ms(dit * 3U);
            }
        }

        M5Cardputer.Speaker.stop();
        g_app.cw_tone_active = false;

        app_state_lock();
        g_app.cw_practice_active = false;
        g_app.cw_practice_msg[0] = '\0';
        g_app.ui_dirty = true;
        app_state_unlock();
    }
}

// 5-Channel Hann-windowed Narrow Goertzel Bank (-80, -40, 0, +40, +80 Hz)
// Fits completely inside QMX+'s 300 Hz CW filter without out-of-band noise reference clash!
static constexpr int      kCwNumChans   = 5;
static constexpr size_t   kCwWinSamples = CW_FRAME_SAMPLES * 2; // 192 samples = 16 ms @ 12 kHz
static constexpr size_t   kCwHopSamples = CW_FRAME_SAMPLES;     //  96 samples =  8 ms hop (50% overlap)
static constexpr uint32_t kFrameMs      = (kCwHopSamples * 1000U) / DSP_SAMPLE_RATE; // 8 ms
static const float kCwChanOffHz[kCwNumChans] = { -80.0f, -40.0f, 0.0f, +40.0f, +80.0f };

static float  s_coeff[kCwNumChans] = {};
static float  s_hann[kCwWinSamples];
static bool   s_hann_ready = false;

static float  s_win_buf[kCwWinSamples];
static float  s_windowed[kCwWinSamples];
static size_t s_hop_pos = 0;

// Envelope / temporal quiet-gap floor / auto-lock / glitch rejection state
static float    s_sig_ema      = 1e-4f;
static float    s_noise_ema    = 1e-4f;
static float    s_peak_ema     = 1e-3f;
static float    s_lock_err_hz  = 0.0f;
static uint8_t  s_tape_div     = 0;

static bool     s_tone_on      = false;
static uint32_t s_pend_on_ms   = 0;    // QRN <20 ms glitch rejector (requires >= 24 ms sustained tone)
static uint32_t s_on_ms        = 0;
static uint32_t s_off_ms       = 0;
static float    s_dit_ms       = 66.7f; // 18 WPM default (1200 / 18)

static char     s_cur_sym[10];
static uint8_t  s_cur_len      = 0;
static bool     s_word_spaced  = true;

static void init_hann_window() {
    if (s_hann_ready) return;
    for (size_t i = 0; i < kCwWinSamples; ++i) {
        s_hann[i] = 0.5f * (1.0f - cosf(2.0f * (float)M_PI * (float)i / (float)(kCwWinSamples - 1)));
    }
    s_hann_ready = true;
}

static float goertzel_mag(const float* buf, size_t n, float coeff) {
    float q0 = 0.0f, q1 = 0.0f, q2 = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        q0 = coeff * q1 - q2 + buf[i];
        q2 = q1;
        q1 = q0;
    }
    float pwr = q1 * q1 + q2 * q2 - coeff * q1 * q2;
    if (pwr < 0.0f) pwr = 0.0f;
    return (2.0f * sqrtf(pwr)) / (float)n;
}

static void push_cw_tape(uint8_t state) {
    g_app.cw_tape[g_app.cw_tape_head] = state;
    g_app.cw_tape_head = (uint8_t)((g_app.cw_tape_head + 1U) & 63U);
}

static void append_rx_char(char c) {
    app_state_lock();
    if (g_app.cw_rx_len >= CW_RX_BUF_LEN - 1) {
        // Scroll buffer left by 32 characters
        memmove(g_app.cw_rx_text, g_app.cw_rx_text + 32, CW_RX_BUF_LEN - 32);
        g_app.cw_rx_len -= 32;
    }
    g_app.cw_rx_text[g_app.cw_rx_len++] = c;
    g_app.cw_rx_text[g_app.cw_rx_len]   = '\0';
    g_app.ui_dirty = true;
    app_state_unlock();
}

static void flush_current_char() {
    if (s_cur_len == 0) return;
    s_cur_sym[s_cur_len] = '\0';
    char ch = decode_morse_symbol(s_cur_sym);
    s_cur_len = 0;
    if (ch == '\0') {
        // Silently swallow garbled/invalid Morse sequences (never print '*')
        return;
    }
    s_word_spaced = false;
    append_rx_char(ch);
}

static void process_cw_frame() {
    init_hann_window();
    for (size_t i = 0; i < kCwWinSamples; ++i) {
        s_windowed[i] = s_win_buf[i] * s_hann[i];
    }

    // Evaluate 5 narrow Hann-windowed Goertzel channels across -80..+80 Hz
    float mag[kCwNumChans];
    int   pk = 2;
    float m_peak = 0.0f;
    for (int k = 0; k < kCwNumChans; ++k) {
        mag[k] = goertzel_mag(s_windowed, kCwWinSamples, s_coeff[k]);
        if (mag[k] > m_peak) {
            m_peak = mag[k];
            pk = k;
        }
    }

    // In-band tone concentration: peak vs mean of non-adjacent channels (|k - pk| >= 2)
    // Pure CW tone concentrates sharply inside 1-2 channels; broadband QRN spreads flat across all 5
    float far_sum = 0.0f;
    int   far_cnt = 0;
    for (int k = 0; k < kCwNumChans; ++k) {
        if (abs(k - pk) >= 2) {
            far_sum += mag[k];
            far_cnt++;
        }
    }
    float m_far = (far_cnt > 0) ? (far_sum / (float)far_cnt) : 0.0f;
    float conc  = m_peak / (m_far + 1e-6f);

    // Parabolic interpolation across peak channel for smooth Zero-Beat Hz offset (-80..+80 Hz)
    float inst_err_hz = kCwChanOffHz[pk];
    if (pk > 0 && pk < kCwNumChans - 1) {
        float denom = mag[pk - 1] - 2.0f * mag[pk] + mag[pk + 1];
        if (fabsf(denom) > 1e-7f) {
            float delta = 0.5f * (mag[pk - 1] - mag[pk + 1]) / denom;
            if (delta < -0.5f) delta = -0.5f;
            if (delta >  0.5f) delta =  0.5f;
            inst_err_hz += delta * 40.0f;
        }
    }
    if (inst_err_hz < -80.0f) inst_err_hz = -80.0f;
    if (inst_err_hz >  80.0f) inst_err_hz =  80.0f;

    // Fast signal envelope (auto-locked to strongest in-band tone channel)
    s_sig_ema = 0.60f * m_peak + 0.40f * s_sig_ema;

    // Temporal quiet-gap noise floor tracker (updates during key-up / low-energy frames)
    if (!s_tone_on || m_peak < s_noise_ema * 1.4f) {
        float alpha = (m_peak < s_noise_ema) ? 0.14f : 0.04f;
        s_noise_ema = alpha * m_peak + (1.0f - alpha) * s_noise_ema;
        if (s_noise_ema < 1e-6f) s_noise_ema = 1e-6f;
    }

    // Decaying peak envelope
    if (s_sig_ema > s_peak_ema) {
        s_peak_ema = 0.35f * s_sig_ema + 0.65f * s_peak_ema;
    } else {
        s_peak_ema = 0.992f * s_peak_ema + 0.008f * s_noise_ema;
    }

    float snr_lin = s_sig_ema / (s_noise_ema + 1e-6f);
    float snr_db  = 20.0f * log10f(snr_lin + 1e-4f);
    g_app.cw_snr_db = snr_db;

    // 3-Level CW Squelch thresholds (0=Normal, 1=Strict, 2=Sensitive)
    uint8_t sql = g_app.cfg.cw_squelch;
    float snr_min   = (sql == 1) ? 3.4f : (sql == 2) ? 1.8f : 2.4f;
    float conc_min  = (sql == 1) ? 1.75f : (sql == 2) ? 1.25f : 1.45f;
    float floor_mul = (sql == 1) ? 3.5f : (sql == 2) ? 2.0f : 2.6f;
    float mid_k     = (sql == 1) ? 0.52f : (sql == 2) ? 0.36f : 0.44f;

    float floor_ref = s_noise_ema * floor_mul;
    float mid_ref   = s_noise_ema + mid_k * (s_peak_ema - s_noise_ema);
    float thresh_hi = (mid_ref > floor_ref) ? mid_ref : floor_ref;
    float thresh_lo = thresh_hi * 0.62f;

    // Require BOTH temporal SNR AND in-band spectral concentration to fire key-down
    bool raw_on = s_tone_on
        ? (s_sig_ema > thresh_lo && conc > (conc_min * 0.78f))
        : (s_sig_ema > thresh_hi && snr_lin > snr_min && conc > conc_min);

    // Update auto-tone Zero-Beat lock whenever a concentrated tone is present
    if (raw_on || (snr_lin > snr_min && conc > conc_min)) {
        s_lock_err_hz        = 0.70f * s_lock_err_hz + 0.30f * inst_err_hz;
        g_app.cw_freq_err_hz = s_lock_err_hz;
        g_app.cw_lock_ms     = millis();
    }

    // <20 ms QRN glitch rejection: require >= 24 ms (3 x 8 ms hops) before committing OFF->ON
    bool prev_tone_on = s_tone_on;
    if (raw_on) {
        if (!s_tone_on) {
            s_pend_on_ms += kFrameMs;
            if (s_pend_on_ms >= 24) {
                s_tone_on    = true;
                s_on_ms      = s_pend_on_ms;
                s_pend_on_ms = 0;
                s_off_ms     = 0;
            } else {
                // Still confirming potential tone; advance off counter only if glitch later aborts
                s_off_ms += kFrameMs;
            }
        } else {
            s_on_ms += kFrameMs;
        }
    } else {
        s_pend_on_ms = 0;
        if (s_tone_on) {
            // Transition ON -> OFF: classify dit vs dah (guaranteed >= 24 ms so <20 ms QRN rejected)
            s_tone_on = false;
            if (s_on_ms >= 24) {
                float split = s_dit_ms * 2.0f;
                if ((float)s_on_ms < split) {
                    if (s_cur_len < sizeof(s_cur_sym) - 1) s_cur_sym[s_cur_len++] = '.';
                    float d = (float)s_on_ms;
                    if (d >= 28.0f && d <= 160.0f) {
                        s_dit_ms = 0.80f * s_dit_ms + 0.20f * d;
                    }
                } else {
                    if (s_cur_len < sizeof(s_cur_sym) - 1) s_cur_sym[s_cur_len++] = '-';
                    float d = (float)s_on_ms / 3.0f;
                    if (d >= 28.0f && d <= 160.0f) {
                        s_dit_ms = 0.85f * s_dit_ms + 0.15f * d;
                    }
                }
                g_app.cw_est_wpm = 1200.0f / s_dit_ms;
            }
            s_on_ms  = 0;
            s_off_ms = kFrameMs;
        } else {
            s_off_ms += kFrameMs;
            // Inter-character gap (>= 2.2 dits) -> decode accumulated dots/dashes
            if (s_cur_len > 0 && (float)s_off_ms >= s_dit_ms * 2.2f) {
                flush_current_char();
            }
            // Inter-word gap (>= 5.5 dits) -> emit single space
            if (!s_word_spaced && (float)s_off_ms >= s_dit_ms * 5.5f) {
                s_word_spaced = true;
                append_rx_char(' ');
            }
        }
    }

    (void)prev_tone_on;
    g_app.cw_tone_active = s_tone_on;

    // Feed scrolling dot/dash timing strip at 16 ms/cell (every 2 hops -> ~1.02s visible window)
    if ((++s_tape_div & 1U) == 0U) {
        uint8_t cell = 0;
        if (s_tone_on) {
            cell = (fabsf(s_lock_err_hz) <= 15.0f) ? 2 : 1;
        }
        push_cw_tape(cell);
    }
}

} // namespace

void cw_engine_set_pitch(uint16_t pitch_hz) {
    if (pitch_hz < CW_MIN_PITCH_HZ) pitch_hz = CW_MIN_PITCH_HZ;
    if (pitch_hz > CW_MAX_PITCH_HZ) pitch_hz = CW_MAX_PITCH_HZ;
    for (int k = 0; k < kCwNumChans; ++k) {
        float f = (float)pitch_hz + kCwChanOffHz[k];
        if (f < 100.0f) f = 100.0f;
        s_coeff[k] = 2.0f * cosf(2.0f * (float)M_PI * f / (float)DSP_SAMPLE_RATE);
    }
}

void cw_engine_init() {
    init_hann_window();
    cw_engine_set_pitch(g_app.cfg.cw_pitch_hz);
    cw_engine_reset();
    if (!s_prac_task_started) {
        s_prac_task_started = true;
        xTaskCreatePinnedToCore(cw_practice_task, "cw_prac", 3072, nullptr, 2, nullptr, 1);
    }
}

void cw_engine_reset() {
    memset(s_win_buf, 0, sizeof(s_win_buf));
    s_hop_pos     = 0;
    s_sig_ema     = 1e-4f;
    s_noise_ema   = 1e-4f;
    s_peak_ema    = 1e-3f;
    s_lock_err_hz = 0.0f;
    s_tape_div    = 0;
    s_tone_on     = false;
    s_pend_on_ms  = 0;
    s_on_ms       = 0;
    s_off_ms      = 0;
    s_dit_ms      = 1200.0f / (float)g_app.cfg.cw_wpm;
    s_cur_len     = 0;
    s_word_spaced = true;
    g_app.cw_est_wpm     = (float)g_app.cfg.cw_wpm;
    g_app.cw_tone_active = false;
    g_app.cw_freq_err_hz = 0.0f;
    g_app.cw_lock_ms     = 0;
    memset(g_app.cw_tape, 0, sizeof(g_app.cw_tape));
    g_app.cw_tape_head   = 0;
}

void cw_engine_process_12k(const float* samples, size_t count) {
    if (g_app.radio_tx || g_app.cw_practice_active) {
        // Don't decode while QMX+ is keying or local practice speaker is active
        if (!g_app.cw_practice_active) {
            s_tone_on    = false;
            s_pend_on_ms = 0;
            g_app.cw_tone_active = false;
        }
        return;
    }
    for (size_t i = 0; i < count; ++i) {
        s_win_buf[kCwHopSamples + s_hop_pos++] = samples[i];
        if (s_hop_pos >= kCwHopSamples) {
            process_cw_frame();
            // 50% overlap slide: shift newest 96 samples into the first half of the 192-sample window
            memmove(s_win_buf, s_win_buf + kCwHopSamples, kCwHopSamples * sizeof(float));
            s_hop_pos = 0;
        }
    }
}

void cw_engine_clear_rx() {
    app_state_lock();
    g_app.cw_rx_len = 0;
    g_app.cw_rx_text[0] = '\0';
    g_app.ui_dirty = true;
    app_state_unlock();
}

static char     s_last_cw_tx[CW_TX_BUF_LEN] = {};

static bool cw_engine_send_text_save(const char* text) {
    strncpy(s_last_cw_tx, text, sizeof(s_last_cw_tx) - 1);
    s_last_cw_tx[sizeof(s_last_cw_tx) - 1] = '\0';
    return true;
}

bool cw_engine_get_last_tx(char* out, size_t len) {
    if (!out || len == 0 || s_last_cw_tx[0] == '\0') return false;
    strncpy(out, s_last_cw_tx, len - 1);
    out[len - 1] = '\0';
    return true;
}

bool cw_engine_send_text(const char* text) {
    if (!text || text[0] == '\0') return false;

    // If QMX+ CAT is connected -> transmit RF via QMX+ internal CW keyer (KY;)
    if (qmx_usb_is_cat_ready()) {
        if (!qmx_cat_send_cw_text(text)) {
            app_set_toast("QMX+ CAT TX Error!", 2000);
            return false;
        }
        cw_engine_send_text_save(text);
        app_set_toast("CW TX -> QMX+", 1500);
        return true;
    }

    // No CAT connected -> play audible Morse practice out of Cardputer-Adv speaker / 3.5mm jack!
    if (g_app.cfg.spk_volume == 0) {
        app_set_toast("Speaker Muted (Menu->SpkVol)", 2200);
        return false;
    }

    cw_engine_stop_practice();
    app_state_lock();
    strncpy(s_prac_queue, text, sizeof(s_prac_queue) - 1);
    s_prac_queue[sizeof(s_prac_queue) - 1] = '\0';
    s_prac_abort   = false;
    s_prac_pending = true;
    app_state_unlock();
    cw_engine_send_text_save(text);

    char toast[36];
    snprintf(toast, sizeof(toast), "CW Practice (%uHz %uWPM)",
             (unsigned)g_app.cfg.cw_pitch_hz, (unsigned)g_app.cfg.cw_wpm);
    app_set_toast(toast, 1800);
    return true;
}

void cw_engine_stop_practice() {
    if (g_app.cw_practice_active || s_prac_pending) {
        s_prac_abort   = true;
        s_prac_pending = false;
        M5Cardputer.Speaker.stop();
        g_app.cw_tone_active = false;
    }
}

bool cw_engine_is_practicing() {
    return g_app.cw_practice_active;
}

void cw_engine_beep(uint16_t duration_ms) {
    if (g_app.cfg.spk_volume == 0 || g_app.ssb_tx_active) return;
    M5Cardputer.Speaker.setVolume(g_app.cfg.spk_volume);
    M5Cardputer.Speaker.tone((float)g_app.cfg.cw_pitch_hz, duration_ms);
}

void cw_engine_alert_beep(bool qso_done) {
    if (!g_app.cfg.alert_beep || g_app.cfg.spk_volume == 0) return;
    if (g_app.radio_tx || g_app.ssb_tx_active || g_app.cw_practice_active) return;
    M5Cardputer.Speaker.setVolume(g_app.cfg.spk_volume);
    if (qso_done) {
        // Non-blocking 2-note celebratory chime on virtual ch 0 (mixes cleanly with RX monitor ch 1)
        M5Cardputer.Speaker.tone(880.0f, 65, 0, true);
        M5Cardputer.Speaker.tone(1320.0f, 95, 0, false);
    } else {
        // Crisp single attention beep on virtual ch 0
        M5Cardputer.Speaker.tone(1100.0f, 75, 0, true);
    }
}

void cw_engine_play_splash_callsign(const char* callsign) {
    if (!callsign || !callsign[0] || g_app.cfg.spk_volume == 0) {
        delay(650);
        return;
    }

    // Use a crisp, pleasant startup speed (at least 22 WPM so 6-char callsign takes ~2.2s)
    uint8_t  wpm   = (g_app.cfg.cw_wpm > 22) ? g_app.cfg.cw_wpm : 22;
    uint32_t dit   = 1200U / (uint32_t)wpm;
    uint16_t pitch = g_app.cfg.cw_pitch_hz;
    size_t   clen  = strlen(callsign);
    uint8_t  tsize = (clen <= 7) ? 3 : 2; // Large centered callsign (3x for <=7 chars, 2x for longer)

    auto wait_or_skip = [](uint32_t ms) -> bool {
        uint32_t t0 = millis();
        while ((millis() - t0) < ms) {
            M5Cardputer.update();
            if (M5Cardputer.BtnA.wasPressed() ||
                (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed())) {
                return false;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
        }
        return true;
    };

    char revealed[16] = {};
    size_t rev_len = 0;

    auto draw_splash_state = [&](bool key_down) {
        M5Cardputer.Display.fillRect(0, 74, SCREEN_W, 40, COL_BG);
        if (rev_len > 0) {
            M5Cardputer.Display.setTextDatum(MC_DATUM);
            M5Cardputer.Display.setTextSize(tsize);
            M5Cardputer.Display.setTextColor(COL_YELLOW, COL_BG);
            M5Cardputer.Display.drawString(revealed, SCREEN_W / 2, 90);
            M5Cardputer.Display.setTextSize(1);
        }
        // Subtle live keying LED below the callsign
        M5Cardputer.Display.fillCircle(SCREEN_W / 2, 110, 3, key_down ? COL_GREEN : 0x2104);
    };

    // Keep rx_audio_mon_task muted while splash Morse plays on speaker ch 0
    g_app.cw_practice_active = true;
    M5Cardputer.Speaker.setVolume(g_app.cfg.spk_volume);

    // Clear init text line before progressive callsign reveal begins
    draw_splash_state(false);
    bool ok = wait_or_skip(120);

    for (size_t i = 0; ok && callsign[i] != '\0'; ++i) {
        const char* code = encode_morse_char(callsign[i]);
        if (!code) continue;

        for (size_t k = 0; ok && code[k] != '\0'; ++k) {
            uint32_t on_ms = (code[k] == '-') ? (dit * 3U) : dit;
            draw_splash_state(true);
            M5Cardputer.Speaker.tone((float)pitch);
            ok = wait_or_skip(on_ms);
            M5Cardputer.Speaker.stop();
            draw_splash_state(false);
            if (!ok) break;

            if (code[k + 1] != '\0') {
                ok = wait_or_skip(dit);
            }
        }

        // Reveal this character right after its Morse sequence finishes!
        if (ok && rev_len < sizeof(revealed) - 1) {
            revealed[rev_len++] = callsign[i];
            revealed[rev_len]   = '\0';
            draw_splash_state(false);
        }

        if (ok && callsign[i + 1] != '\0') {
            ok = wait_or_skip(dit * 3U);
        }
    }

    M5Cardputer.Speaker.stop();
    g_app.cw_practice_active = false;
    if (ok) wait_or_skip(450);
}

void cw_engine_format_macro(uint8_t idx, char* out_buf, size_t len) {
    char call[12];
    app_state_lock();
    strncpy(call, g_app.cfg.callsign, sizeof(call) - 1);
    call[sizeof(call) - 1] = '\0';
    app_state_unlock();

    switch (idx) {
        case 0: snprintf(out_buf, len, "CQ CQ DE %s %s K", call, call); break;
        case 1: snprintf(out_buf, len, "UR RST 599 599 BK"); break;
        case 2: snprintf(out_buf, len, "TU 73 DE %s SK", call); break;
        case 3: snprintf(out_buf, len, "DE %s %s K", call, call); break;
        default: out_buf[0] = '\0'; break;
    }
}

bool cw_engine_send_macro(uint8_t idx) {
    char buf[48];
    cw_engine_format_macro(idx, buf, sizeof(buf));
    return cw_engine_send_text(buf);
}
