#include "qmx_cat.h"
#include "qmx_usb_host.h"
#include "ssb_tx_engine.h"
#include "time_sync.h"
#include "storage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace {

static char s_rx_line[96];
static size_t s_rx_pos = 0;

// Latest TM; & GP; responses captured from QMX+
static volatile uint32_t s_tm_seq   = 0;
static volatile int      s_tm_hh    = -1;
static volatile int      s_tm_mm    = -1;
static volatile int      s_tm_ss    = -1;
static volatile uint32_t s_gp_seq   = 0;

// Flexibly parse a UTC calendar date from QMX+ CAT "GP...;" response (firmware 1.04_004+)
// Supports YYYYMMDD (20YYMMDD), YYYY-MM-DD, YYYY/MM/DD, and DD/MM/YY / DD-MM-YY / DD.MM.YY
static bool parse_date_from_gp_frame(const char* s, int* out_y, int* out_m, int* out_d) {
    if (!s) return false;
    size_t len = strlen(s);
    // 1) Look for YYYY-MM-DD or YYYY/MM/DD
    for (size_t i = 0; i + 10 <= len; ++i) {
        if (s[i] == '2' && s[i + 1] == '0' &&
            isdigit((unsigned char)s[i + 2]) && isdigit((unsigned char)s[i + 3]) &&
            (s[i + 4] == '-' || s[i + 4] == '/') &&
            isdigit((unsigned char)s[i + 5]) && isdigit((unsigned char)s[i + 6]) &&
            (s[i + 7] == '-' || s[i + 7] == '/') &&
            isdigit((unsigned char)s[i + 8]) && isdigit((unsigned char)s[i + 9])) {
            int y = 2000 + (s[i + 2] - '0') * 10 + (s[i + 3] - '0');
            int m = (s[i + 5] - '0') * 10 + (s[i + 6] - '0');
            int d = (s[i + 8] - '0') * 10 + (s[i + 9] - '0');
            if (m >= 1 && m <= 12 && d >= 1 && d <= 31) {
                *out_y = y; *out_m = m; *out_d = d;
                return true;
            }
        }
    }
    // 2) Look for compact 8-digit 20YYMMDD
    for (size_t i = 0; i + 8 <= len; ++i) {
        if (s[i] == '2' && s[i + 1] == '0') {
            bool all_dig = true;
            for (size_t k = 0; k < 8; ++k) {
                if (!isdigit((unsigned char)s[i + k])) { all_dig = false; break; }
            }
            if (all_dig) {
                int y = 2000 + (s[i + 2] - '0') * 10 + (s[i + 3] - '0');
                int m = (s[i + 4] - '0') * 10 + (s[i + 5] - '0');
                int d = (s[i + 6] - '0') * 10 + (s[i + 7] - '0');
                if (m >= 1 && m <= 12 && d >= 1 && d <= 31) {
                    *out_y = y; *out_m = m; *out_d = d;
                    return true;
                }
            }
        }
    }
    // 3) Look for DD/MM/YY, DD-MM-YY, or DD.MM.YY
    for (size_t i = 0; i + 8 <= len; ++i) {
        if (isdigit((unsigned char)s[i]) && isdigit((unsigned char)s[i + 1]) &&
            (s[i + 2] == '/' || s[i + 2] == '-' || s[i + 2] == '.') &&
            isdigit((unsigned char)s[i + 3]) && isdigit((unsigned char)s[i + 4]) &&
            (s[i + 5] == '/' || s[i + 5] == '-' || s[i + 5] == '.') &&
            isdigit((unsigned char)s[i + 6]) && isdigit((unsigned char)s[i + 7])) {
            int d = (s[i] - '0') * 10 + (s[i + 1] - '0');
            int m = (s[i + 3] - '0') * 10 + (s[i + 4] - '0');
            int y = 2000 + (s[i + 6] - '0') * 10 + (s[i + 7] - '0');
            if (y >= 2020 && m >= 1 && m <= 12 && d >= 1 && d <= 31) {
                *out_y = y; *out_m = m; *out_d = d;
                return true;
            }
        }
    }
    return false;
}

static bool     s_was_connected     = false;
static uint32_t s_last_vfo_ms       = 0;
static uint32_t s_last_meter_ms     = 0;
static volatile uint32_t s_swr_seq  = 0;
static uint32_t s_swr_checked_seq   = 0;
static uint8_t  s_ssb_swr_hits      = 0;

static void handle_cat_frame(const char* frame) {
    size_t n = strlen(frame);
    if (n < 2) return;

    // FA00014074000; -> VFO A Frequency
    if (frame[0] == 'F' && frame[1] == 'A' && n >= 13) {
        uint32_t hz = (uint32_t)strtoul(frame + 2, nullptr, 10);
        if (hz >= 100000UL && hz <= 60000000UL) {
            app_state_lock();
            g_app.radio_freq_hz = hz;
            g_app.ui_dirty = true;
            app_state_unlock();
        }
    }
    // MDx; -> Mode (1=LSB, 2=USB, 3=CW, 6=DIGI, 7=CWR)
    else if (frame[0] == 'M' && frame[1] == 'D' && n >= 3 && isdigit((unsigned char)frame[2])) {
        uint8_t md = (uint8_t)(frame[2] - '0');
        app_state_lock();
        g_app.radio_mode_code = md;
        if (md == 1 || md == 2) {
            g_app.ssb_usb = (md == 2);
        }
        app_state_unlock();
    }
    // SM...; -> QMX+ S-Meter reading (returns dB or integer value)
    else if (frame[0] == 'S' && frame[1] == 'M' && n >= 3) {
        const char* p = frame + 2;
        if (*p == '0' && n >= 6) p++; // Handle standard TS-480 "SM0xxxx" if ever returned
        int val = atoi(p);
        g_app.smeter_db    = (int16_t)val;
        g_app.smeter_valid = true;
    }
    // SWnnn; -> QMX+ TX SWR in hundredths (e.g. SW121; = 1.21:1; empty SW; on RX)
    else if (frame[0] == 'S' && frame[1] == 'W') {
        if (n >= 3 && isdigit((unsigned char)frame[2])) {
            uint16_t swr = (uint16_t)atoi(frame + 2);
            if (swr >= 100 && swr <= 9999) {
                g_app.swr_x100 = swr;
                s_swr_seq = s_swr_seq + 1;
            }
        }
    }
    // TMhhmmss; -> QMX+ Internal RTC / GPS Time
    else if (frame[0] == 'T' && frame[1] == 'M' && n >= 8) {
        if (isdigit((unsigned char)frame[2]) && isdigit((unsigned char)frame[3]) &&
            isdigit((unsigned char)frame[4]) && isdigit((unsigned char)frame[5]) &&
            isdigit((unsigned char)frame[6]) && isdigit((unsigned char)frame[7])) {
            int hh = (frame[2] - '0') * 10 + (frame[3] - '0');
            int mm = (frame[4] - '0') * 10 + (frame[5] - '0');
            int ss = (frame[6] - '0') * 10 + (frame[7] - '0');
            if (hh <= 23 && mm <= 59 && ss <= 59) {
                s_tm_hh = hh;
                s_tm_mm = mm;
                s_tm_ss = ss;
                s_tm_seq = s_tm_seq + 1;
            }
        }
    }
    // GP...; -> QMX+ GPS Position, Date & Time (firmware 1.04_004+)
    else if (frame[0] == 'G' && frame[1] == 'P' && n >= 8) {
        int y = 0, m = 0, d = 0;
        if (parse_date_from_gp_frame(frame + 2, &y, &m, &d)) {
            if (time_sync_set_date(y, m, d, true)) {
                s_gp_seq = s_gp_seq + 1;
            }
        }
    }
    // TQ0; / TQ1; -> TX status
    else if (frame[0] == 'T' && frame[1] == 'Q' && n >= 3) {
        g_app.radio_tx = (frame[2] == '1');
    }
}

static uint32_t preset_freq_for_mode(uint8_t band_idx, OpMode mode) {
    if (band_idx >= kNumBands) band_idx = kDefaultBandIdx;
    switch (mode) {
        case OpMode::FT8:  return kBandPresets[band_idx].ft8_hz;
        case OpMode::FT4:  return kBandPresets[band_idx].ft4_hz;
        case OpMode::CW:   return kBandPresets[band_idx].cw_hz;
        case OpMode::WSPR: return kBandPresets[band_idx].wspr_hz;
        case OpMode::SSB:  return kBandPresets[band_idx].ssb_hz;
    }
    return kBandPresets[band_idx].ft8_hz;
}

} // namespace

void qmx_cat_init() {
    s_rx_pos = 0;
    s_tm_seq = 0;
    s_was_connected = false;
}

void qmx_cat_on_rx_bytes(const uint8_t* data, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        char c = (char)data[i];
        if (c == '\r' || c == '\n') continue;
        if (c == ';') {
            s_rx_line[s_rx_pos] = '\0';
            handle_cat_frame(s_rx_line);
            s_rx_pos = 0;
        } else if (s_rx_pos < sizeof(s_rx_line) - 1) {
            s_rx_line[s_rx_pos++] = c;
        } else {
            s_rx_pos = 0;
        }
    }
}

bool qmx_cat_send(const char* cmd) {
    if (!cmd || !qmx_usb_is_cat_ready()) return false;
    return qmx_usb_cdc_write(reinterpret_cast<const uint8_t*>(cmd), strlen(cmd));
}

bool qmx_cat_set_freq(uint32_t freq_hz) {
    char cmd[24];
    snprintf(cmd, sizeof(cmd), "FA%011lu;", (unsigned long)freq_hz);
    bool ok = qmx_cat_send(cmd);
    if (ok) {
        app_state_lock();
        g_app.radio_freq_hz = freq_hz;
        g_app.ui_dirty = true;
        app_state_unlock();
    }
    return ok;
}

bool qmx_cat_query_freq() {
    return qmx_cat_send("FA;");
}

bool qmx_cat_default_ssb_is_usb(uint32_t freq_hz) {
    // Standard amateur SSB convention: USB on 60m and >=10 MHz, LSB on 160m/80m/40m
    return (freq_hz >= 10000000UL || (freq_hz >= 5250000UL && freq_hz <= 5450000UL));
}

bool qmx_cat_set_ssb_sideband(bool usb) {
    g_app.ssb_usb  = usb;
    g_app.ui_dirty = true;
    return qmx_cat_send(usb ? "MD2;" : "MD1;");
}

bool qmx_cat_set_ssb_tx_source(uint8_t src) {
    char cmd[8];
    snprintf(cmd, sizeof(cmd), "SS%u;", (unsigned)(src <= 2 ? src : 0));
    return qmx_cat_send(cmd);
}

bool qmx_cat_ssb_ptt(bool on) {
    if (on) {
        g_app.swr_tripped = false;
        g_app.swr_x100    = 0;
        s_ssb_swr_hits    = 0;
        s_swr_checked_seq = s_swr_seq;
        qmx_cat_set_ssb_tx_source(0); // USB Audio source
        vTaskDelay(pdMS_TO_TICKS(20));
        bool ok = qmx_cat_send("TX;");
        if (ok) g_app.radio_tx = true;
        return ok;
    } else {
        bool ok = qmx_cat_send("RX;");
        g_app.radio_tx = false;
        s_ssb_swr_hits = 0;
        vTaskDelay(pdMS_TO_TICKS(20));
        qmx_cat_set_ssb_tx_source(2); // Restore external mic source
        return ok;
    }
}

bool qmx_cat_set_mode(OpMode mode) {
    // QMX+ CAT MD: 6 = DIGI (FT8/FT4/WSPR), 3 = CW, 2 = USB, 1 = LSB
    const char* cmd = (mode == OpMode::CW)  ? "MD3;" :
                      (mode == OpMode::SSB) ? (g_app.ssb_usb ? "MD2;" : "MD1;") :
                                              "MD6;";
    return qmx_cat_send(cmd);
}

bool qmx_cat_query_mode() {
    return qmx_cat_send("MD;");
}

bool qmx_cat_query_smeter() {
    return qmx_cat_send("SM;");
}

bool qmx_cat_query_swr() {
    return qmx_cat_send("SW;");
}

bool qmx_cat_check_swr_guard() {
    uint16_t limit = g_app.cfg.swr_limit_x100;
    uint16_t swr   = g_app.swr_x100;
    if (limit == 0 || !g_app.radio_tx || swr < 100) {
        s_ssb_swr_hits = 0;
        return false;
    }

    bool should_trip = false;
    if (g_app.cfg.mode == OpMode::SSB) {
        // Only evaluate when a fresh SW; reading arrives from QMX+
        if (s_swr_seq == s_swr_checked_seq) {
            return false;
        }
        s_swr_checked_seq = s_swr_seq;

        // Instant BS170 emergency trip on extreme SWR (>= 4.00:1)
        if (swr >= 400) {
            should_trip = true;
        } else if (swr >= limit) {
            // In SSB speech, forward power drops near 0 W between syllables, causing
            // brief false SWR bridge spikes. Ignore silent gaps and require 3 consecutive
            // high readings (~1.2 s) during active voice modulation before tripping.
            if (!ssb_tx_engine_is_tone() && g_app.ssb_mic_vu < 0.08f) {
                return false;
            }
            if (++s_ssb_swr_hits >= 3) {
                should_trip = true;
            }
        } else {
            s_ssb_swr_hits = 0;
        }
    } else {
        should_trip = (swr >= limit);
    }

    if (should_trip) {
        // HIGH SWR PROTECTION TRIP! Immediately unkey QMX+ to protect BS170 PA!
        s_ssb_swr_hits        = 0;
        g_app.swr_tripped     = true;
        g_app.ft8_tx_enabled  = false;
        g_app.wspr_tx_enabled = false;
        if (g_app.cfg.mode == OpMode::CW) {
            qmx_cat_abort_cw();
        } else if (g_app.cfg.mode == OpMode::SSB) {
            ssb_tx_engine_stop();
        } else {
            qmx_cat_tone_off_and_rx();
        }
        char warn[36];
        snprintf(warn, sizeof(warn), "HIGH SWR %u.%02u! TX STOPPED",
                 (unsigned)(swr / 100), (unsigned)(swr % 100));
        app_set_toast(warn, 4500);
        return true;
    }
    return false;
}

bool qmx_cat_set_cw_wpm(uint8_t wpm) {
    if (wpm < CW_MIN_WPM) wpm = CW_MIN_WPM;
    if (wpm > CW_MAX_WPM) wpm = CW_MAX_WPM;
    char cmd[16];
    snprintf(cmd, sizeof(cmd), "KS%03u;", (unsigned)wpm);
    return qmx_cat_send(cmd);
}

bool qmx_cat_send_cw_text(const char* text) {
    if (g_app.cfg.mode == OpMode::SSB) return false; // Prevent CW keying while in SSB mode
    if (!text || text[0] == '\0' || !qmx_usb_is_cat_ready()) return false;

    char clean[64];
    size_t out = 0;
    for (size_t i = 0; text[i] && out < sizeof(clean) - 1; ++i) {
        char c = (char)toupper((unsigned char)text[i]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == ' ' || c == '/' || c == '?' || c == '.' || c == ',' || c == '-' || c == '=' || c == '+') {
            clean[out++] = c;
        }
    }
    clean[out] = '\0';
    if (out == 0) return false;

    g_app.swr_tripped = false;

    size_t pos = 0;
    bool all_ok = true;
    while (pos < out) {
        char chunk[25];
        size_t n = out - pos;
        if (n > 24) n = 24;
        memcpy(chunk, clean + pos, n);
        chunk[n] = '\0';

        char cmd[32];
        snprintf(cmd, sizeof(cmd), "KY %s;", chunk);
        if (!qmx_cat_send(cmd)) {
            all_ok = false;
            break;
        }
        pos += n;
        if (pos < out) vTaskDelay(pdMS_TO_TICKS(25));
    }
    if (all_ok) {
        uint8_t wpm = g_app.cfg.cw_wpm;
        if (wpm < CW_MIN_WPM) wpm = CW_MIN_WPM;
        uint32_t dit_ms = 1200UL / (uint32_t)wpm;
        uint32_t est_ms = (uint32_t)out * 14UL * dit_ms + 1500UL;
        uint32_t now    = millis();
        uint32_t base   = (g_app.cw_tx_end_ms != 0 && (int32_t)(g_app.cw_tx_end_ms - now) > 0)
                              ? g_app.cw_tx_end_ms
                              : now;
        g_app.cw_tx_end_ms = base + est_ms;
    }
    return all_ok;
}

bool qmx_cat_abort_cw() {
    g_app.cw_tx_end_ms = 0;
    qmx_cat_send("KY0;");
    vTaskDelay(pdMS_TO_TICKS(5));
    qmx_cat_send("KY ;");
    vTaskDelay(pdMS_TO_TICKS(5));
    qmx_cat_send("KD0;");
    vTaskDelay(pdMS_TO_TICKS(5));
    bool ok = qmx_cat_send("RX;");
    g_app.radio_tx = false;
    return ok;
}

bool qmx_cat_tx_on() {
    if (g_app.cfg.mode == OpMode::SSB) return false; // Prevent FSK keying while in SSB mode
    g_app.swr_tripped = false;
    g_app.swr_x100    = 0;
    bool ok = qmx_cat_send("TX;");
    if (ok) g_app.radio_tx = true;
    return ok;
}

bool qmx_cat_set_tone(float tone_hz) {
    if (g_app.cfg.mode == OpMode::SSB) return false; // Prevent FSK keying while in SSB mode
    char cmd[24];
    snprintf(cmd, sizeof(cmd), "TA%.2f;", tone_hz);
    return qmx_cat_send(cmd);
}

bool qmx_cat_tone_off_and_rx() {
    // Per QRP Labs QMX manual: send TA0; then wait >=5ms for Blackman-Harris key-up decay, then RX;
    qmx_cat_send("TA0;");
    vTaskDelay(pdMS_TO_TICKS(8));
    bool ok = qmx_cat_send("RX;");
    g_app.radio_tx = false;
    return ok;
}

bool qmx_cat_sync_time_from_qmx() {
    if (!qmx_usb_is_cat_ready()) {
        app_set_toast("QMX+ not connected!", 2000);
        return false;
    }

    uint32_t seq0 = s_tm_seq;
    qmx_cat_send("TM;");
    uint32_t t0 = millis();
    while (s_tm_seq == seq0 && (millis() - t0) < 400) {
        vTaskDelay(pdMS_TO_TICKS(15));
    }
    if (s_tm_seq == seq0 || s_tm_hh < 0) {
        app_set_toast("QMX+ TM; no reply", 2200);
        return false;
    }

    int init_hh = s_tm_hh;
    int init_mm = s_tm_mm;
    int init_ss = s_tm_ss;

    uint32_t edge_start = millis();
    bool edge_locked = false;
    while ((millis() - edge_start) < 1400) {
        uint32_t prev_seq = s_tm_seq;
        qmx_cat_send("TM;");
        uint32_t w = millis();
        while (s_tm_seq == prev_seq && (millis() - w) < 120) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        if (s_tm_seq != prev_seq && (s_tm_ss != init_ss || s_tm_mm != init_mm || s_tm_hh != init_hh)) {
            time_sync_set_utc(s_tm_hh, s_tm_mm, s_tm_ss, 20, true);
            edge_locked = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }

    if (!edge_locked) {
        time_sync_set_utc(init_hh, init_mm, init_ss, 500, true);
    }

    // Also query QMX+ GPS Date via GP; (supported on QMX/QMX+ firmware 1.04_004+; harmlessly ignored on older fw)
    uint32_t gp0 = s_gp_seq;
    qmx_cat_send("GP;");
    uint32_t gp_t0 = millis();
    while (s_gp_seq == gp0 && (millis() - gp_t0) < 250) {
        vTaskDelay(pdMS_TO_TICKS(15));
    }
    bool got_date = (s_gp_seq != gp0);
    if (got_date) {
        storage_save_config(&g_app.cfg);
    }

    char msg[36];
    if (got_date && g_app.cfg.qso_date[0]) {
        snprintf(msg, sizeof(msg), "GPS %02d:%02d:%02d %s",
                 s_tm_hh, s_tm_mm, s_tm_ss, g_app.cfg.qso_date);
    } else {
        snprintf(msg, sizeof(msg), "QMX GPS %02d:%02d:%02d%s",
                 s_tm_hh, s_tm_mm, s_tm_ss, edge_locked ? " LOCK" : "");
    }
    app_set_toast(msg, 3000);
    return true;
}

void qmx_cat_poll() {
    bool connected = qmx_usb_is_cat_ready();
    if (connected && !s_was_connected) {
        s_was_connected = true;
        vTaskDelay(pdMS_TO_TICKS(400));
        g_app.radio_tx = false;
        app_state_lock();
        OpMode mode     = g_app.cfg.mode;
        uint8_t band    = g_app.cfg.band_idx;
        uint8_t wpm     = g_app.cfg.cw_wpm;
        app_state_unlock();

        uint32_t freq = preset_freq_for_mode(band, mode);
        if (mode == OpMode::SSB) {
            g_app.ssb_usb = qmx_cat_default_ssb_is_usb(freq);
        }
        qmx_cat_set_mode(mode);
        vTaskDelay(pdMS_TO_TICKS(40));
        qmx_cat_send("RX;");
        vTaskDelay(pdMS_TO_TICKS(30));
        qmx_cat_set_freq(freq);
        vTaskDelay(pdMS_TO_TICKS(40));
        if (mode == OpMode::CW) {
            qmx_cat_set_cw_wpm(wpm);
            vTaskDelay(pdMS_TO_TICKS(40));
        }
        if (g_app.cfg.gps_source == 0 ||
            (g_app.cfg.gps_source == 2 && !g_app.cap_gps_fix)) {
            qmx_cat_sync_time_from_qmx();
        }
        s_last_vfo_ms   = millis();
        s_last_meter_ms = millis();
    } else if (!connected && s_was_connected) {
        s_was_connected    = false;
        g_app.smeter_valid = false;
        g_app.swr_x100     = 0;
    }

    if (!connected) return;

    uint32_t now = millis();
    if (g_app.radio_tx) {
        // Active TX: poll SWR every 400 ms and enforce BS170 protection guard!
        if ((now - s_last_meter_ms) >= 400) {
            s_last_meter_ms = now;
            qmx_cat_query_swr();
            qmx_cat_check_swr_guard();
        }
    } else {
        // RX: poll S-meter (300 ms in SSB for smooth meter, 500 ms otherwise) and VFO every 3s
        uint32_t sm_interval = (g_app.cfg.mode == OpMode::SSB) ? 300UL : 500UL;
        if ((now - s_last_meter_ms) >= sm_interval) {
            s_last_meter_ms = now;
            qmx_cat_query_smeter();
        }
        if ((now - s_last_vfo_ms) >= 3000) {
            s_last_vfo_ms = now;
            qmx_cat_query_freq();
        }
    }
}
