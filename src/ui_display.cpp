#include "ui_display.h"
#include "app_state.h"
#include "audio_dsp.h"
#include "time_sync.h"
#include "cw_engine.h"
#include "ft8_engine.h"
#include "wspr_engine.h"
#include "ssb_tx_engine.h"
#include "cap_gps.h"
#include "storage.h"
#include "qmx_usb_host.h"

#include <M5Cardputer.h>
#include <esp_heap_caps.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

// Reusable zero-flicker sprites
static M5Canvas s_bar_spr(&M5Cardputer.Display);  // 240 x 16 (8-bit, 3.8 KB)
static M5Canvas s_wf_spr(&M5Cardputer.Display);   // 240 x 48 (16-bit, 23.0 KB)
static M5Canvas s_dec_spr(&M5Cardputer.Display);  // 240 x 55 (8-bit, 13.2 KB)
static M5Canvas s_ov_spr(&M5Cardputer.Display);   // 220 x 100 (8-bit, 22 KB, allocated only while overlay open)
static bool      s_sprites_ok    = false;
static bool      s_ov_spr_active = false;
static UiOverlay s_last_overlay  = UiOverlay::NONE;

// Cached recent ADIF log entries for VIEW_LOG overlay & on-demand stats for QSO_STATS
constexpr int kLogViewMax = 24;
static AdifLogEntry s_log_entries[kLogViewMax];
static int          s_log_count = 0;
static uint32_t     s_log_total = 0;
static AdifStats    s_qso_stats = {};
static char         s_sel_dist_str[16] = {};

static const char* ft8_filter_name(uint8_t f) {
    switch (f) {
        case 1:  return "CQ";
        case 2:  return "NEW";
        default: return "ALL";
    }
}

static const char* cw_squelch_name(uint8_t s) {
    switch (s) {
        case 1:  return "Strict";
        case 2:  return "Sensitive";
        default: return "Normal";
    }
}

static const char* cw_view_name(uint8_t v) {
    switch (v) {
        case 1:  return "Zero-Beat";
        case 2:  return "Morse 1/3 (A-R)";
        case 3:  return "Morse 2/3 (S-Z,0-9)";
        case 4:  return "Morse 3/3 (Q-Codes)";
        default: return "Decode";
    }
}

static bool is_valid_grid4_ui(const char* s) {
    if (!s || strlen(s) != 4) return false;
    if (strcmp(s, "RR73") == 0) return false;
    char a = (char)toupper((unsigned char)s[0]);
    char b = (char)toupper((unsigned char)s[1]);
    return (a >= 'A' && a <= 'R' && b >= 'A' && b <= 'R' &&
            isdigit((unsigned char)s[2]) && isdigit((unsigned char)s[3]));
}

static bool extract_grid4_from_msg(const char* text, char* out5) {
    if (!text || !out5) return false;
    out5[0] = '\0';
    // Scan whitespace-delimited tokens from left to right; take the last valid 4-char grid
    char buf[40];
    strncpy(buf, text, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    char found[5] = {};
    char* p = buf;
    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        char* start = p;
        while (*p && *p != ' ') p++;
        if (*p) *p++ = '\0';
        if (is_valid_grid4_ui(start)) {
            memcpy(found, start, 5);
        }
    }
    if (!found[0]) return false;
    memcpy(out5, found, 5);
    return true;
}

static bool calc_grid_dist_bearing(const char* my_g, const char* dx_g, char* out, size_t out_len) {
    if (!out || out_len == 0) return false;
    out[0] = '\0';
    if (!is_valid_grid4_ui(my_g) || !is_valid_grid4_ui(dx_g)) return false;

    auto grid_to_rad = [](const char* g, double* lat_r, double* lon_r) {
        double lon = (double)(toupper((unsigned char)g[0]) - 'A') * 20.0 - 180.0 +
                     (double)(g[2] - '0') * 2.0 + 1.0;
        double lat = (double)(toupper((unsigned char)g[1]) - 'A') * 10.0 - 90.0 +
                     (double)(g[3] - '0') * 1.0 + 0.5;
        constexpr double kDeg2Rad = 3.14159265358979323846 / 180.0;
        *lat_r = lat * kDeg2Rad;
        *lon_r = lon * kDeg2Rad;
    };

    double lat1, lon1, lat2, lon2;
    grid_to_rad(my_g, &lat1, &lon1);
    grid_to_rad(dx_g, &lat2, &lon2);

    double dlat = lat2 - lat1;
    double dlon = lon2 - lon1;
    double sdlat = sin(dlat * 0.5);
    double sdlon = sin(dlon * 0.5);
    double a = sdlat * sdlat + cos(lat1) * cos(lat2) * sdlon * sdlon;
    if (a > 1.0) a = 1.0;
    double c = 2.0 * atan2(sqrt(a), sqrt(1.0 - a));
    int km = (int)(6371.0 * c + 0.5);

    if (km < 20) {
        snprintf(out, out_len, "%dkm", km);
        return true;
    }

    double y = sin(dlon) * cos(lat2);
    double x = cos(lat1) * sin(lat2) - sin(lat1) * cos(lat2) * cos(dlon);
    double brg = atan2(y, x) * (180.0 / 3.14159265358979323846);
    if (brg < 0.0) brg += 360.0;

    static const char* kCompass[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    int idx = ((int)((brg + 22.5) / 45.0)) & 7;
    snprintf(out, out_len, "%dkm %s", km, kCompass[idx]);
    return true;
}

// 256-entry RGB565 Ham Radio Waterfall Colormap (supports 4 selectable palettes)
static uint16_t s_wf_lut[256];
static uint8_t  s_wf_lut_pal = 0xFF;

static uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint16_t)(r & 0xF8) << 8) | ((uint16_t)(g & 0xFC) << 3) | (b >> 3);
}

static const char* wf_palette_name(uint8_t pal) {
    switch (pal) {
        case 0:  return "Classic";
        case 1:  return "Mono";
        case 2:  return "Green";
        default: return "Rainbow";
    }
}

static const char* wf_contrast_name(uint8_t c) {
    switch (c) {
        case 0:  return "Normal";
        case 1:  return "Sharp";
        default: return "Ultra";
    }
}

static void build_waterfall_lut(uint8_t pal) {
    s_wf_lut_pal = pal;
    for (int i = 0; i < 256; ++i) {
        uint8_t r = 0, g = 0, b = 0;
        if (pal == 0) {
            // Classic (WSJT-X high-contrast): pitch-black/midnight-navy floor -> gold -> yellow -> red -> white
            if (i < 48) {
                r = 0; g = 0; b = (uint8_t)((i * 42) / 48);
            } else if (i < 120) {
                int t = i - 48;
                r = (uint8_t)((t * 215) / 72);
                g = (uint8_t)((t * 145) / 72);
                b = (uint8_t)(42 - (t * 42) / 72);
            } else if (i < 192) {
                int t = i - 120;
                r = (uint8_t)(215 + (t * 40) / 72);
                g = (uint8_t)(145 + (t * 105) / 72);
                b = 0;
            } else if (i < 236) {
                int t = i - 192;
                r = 255;
                g = (uint8_t)(250 - (t * 210) / 44);
                b = 0;
            } else {
                int t = i - 236;
                r = 255;
                g = (uint8_t)(40 + (t * 215) / 20);
                b = (uint8_t)((t * 255) / 20);
            }
        } else if (pal == 1) {
            // Mono (High-Contrast Grayscale — razor-sharp weak FT8/FT4 traces)
            uint8_t v = (i < 20) ? 0 : (uint8_t)(((i - 20) * 255) / 235);
            r = v; g = v; b = v;
        } else if (pal == 2) {
            // Green (Phosphor Scope — ultra crisp CW & FT8 traces)
            if (i < 24) {
                r = 0; g = (uint8_t)((i * 18) / 24); b = 0;
            } else if (i < 184) {
                int t = i - 24;
                r = 0;
                g = (uint8_t)(18 + (t * 237) / 160);
                b = (uint8_t)((t * 48) / 160);
            } else {
                int t = i - 184;
                r = (uint8_t)((t * 240) / 72);
                g = 255;
                b = (uint8_t)(48 + (t * 207) / 72);
            }
        } else {
            // Rainbow (Original multi-color palette)
            if (i < 48) {
                r = 0; g = 0; b = (uint8_t)((i * 150) / 48);
            } else if (i < 112) {
                int t = i - 48;
                r = 0; g = (uint8_t)((t * 210) / 64); b = (uint8_t)(150 + (t * 105) / 64);
            } else if (i < 176) {
                int t = i - 112;
                r = (uint8_t)((t * 255) / 64); g = (uint8_t)(210 + (t * 45) / 64); b = (uint8_t)(255 - (t * 255) / 64);
            } else if (i < 232) {
                int t = i - 176;
                r = 255; g = (uint8_t)(255 - (t * 255) / 56); b = 0;
            } else {
                int t = i - 232;
                r = 255; g = (uint8_t)((t * 255) / 24); b = (uint8_t)((t * 255) / 24);
            }
        }
        s_wf_lut[i] = rgb565(r, g, b);
    }
}

// Persistent 2D waterfall intensity buffer (240 x 38 uint8_t = 9.1 KB)
static uint8_t* s_wf_pixels = nullptr;
static uint16_t s_wf_line_rgb[SCREEN_W];

static int ft8_hz_to_x(float hz) {
    float x = (hz - WF_FT8_MIN_HZ) / WF_BIN_HZ;
    if (x < 0) return 0;
    if (x >= SCREEN_W) return SCREEN_W - 1;
    return (int)x;
}

static const char* mode_short_label(OpMode m) {
    switch (m) {
        case OpMode::FT8:  return "FT8";
        case OpMode::FT4:  return "FT4";
        case OpMode::CW:   return "CW ";
        case OpMode::WSPR: return "WSP";
        case OpMode::SSB:  return g_app.ssb_usb ? "USB" : "LSB";
    }
    return "FT8";
}

// Format QMX+ S-meter dB into concise S-unit ("S1".."S9+")
static void format_smeter(int16_t db, char* out, size_t len) {
    // QMX+ S-meter typically reports dB relative to S0/noise or S-units (0..60+ dB; S9 ~ 54 dB)
    if (db <= 0) {
        snprintf(out, len, "S0");
    } else if (db < 54) {
        int s = (db / 6) + 1;
        if (s > 9) s = 9;
        snprintf(out, len, "S%d", s);
    } else {
        snprintf(out, len, "S9+");
    }
}

// ----------------------------------------------------------------------------
// 1. Top Status Bar (240 x 16)
// ----------------------------------------------------------------------------
static void draw_top_bar() {
    s_bar_spr.fillSprite(COL_TOPBAR);
    s_bar_spr.setTextSize(1);
    s_bar_spr.setTextDatum(TL_DATUM);

    OpMode   mode;
    uint32_t freq_hz;
    bool     usb_ok, cat_ok, uac_ok, tx_now, prac_now, t_sync, t_qmx, t_cap, sm_ok;
    int8_t   batt;
    int16_t  smdb;
    uint16_t swr;

    app_state_lock();
    mode     = g_app.cfg.mode;
    freq_hz  = g_app.radio_freq_hz;
    usb_ok   = g_app.usb_connected;
    cat_ok   = g_app.cat_ready;
    uac_ok   = g_app.uac_streaming;
    tx_now   = g_app.radio_tx || g_app.ft8_tx_active || g_app.wspr_tx_active || g_app.ssb_tx_active;
    prac_now = g_app.cw_practice_active;
    t_sync   = g_app.time_synced;
    t_qmx    = g_app.time_from_qmx;
    t_cap    = g_app.time_from_cap;
    batt     = g_app.battery_pct;
    smdb     = g_app.smeter_db;
    sm_ok    = g_app.smeter_valid;
    swr      = g_app.swr_x100;
    app_state_unlock();

    // Mode / TX / Practice pill (x=1..28)
    uint16_t mode_bg = (mode == OpMode::FT8)  ? 0x03EF :
                       (mode == OpMode::FT4)  ? 0x801F :
                       (mode == OpMode::CW)   ? 0x04A0 :
                       (mode == OpMode::WSPR) ? 0x6018 :
                                                (g_app.ssb_usb ? 0x0392 : 0x71D2);
    uint16_t badge_bg = tx_now ? COL_RED : (prac_now ? COL_ORANGE : mode_bg);
    const char* badge_txt = tx_now ? "TX!" : (prac_now ? "PRC" : mode_short_label(mode));
    s_bar_spr.fillRoundRect(1, 1, 25, 11, 2, badge_bg);
    s_bar_spr.setTextColor(prac_now ? COL_BG : TFT_WHITE, badge_bg);
    s_bar_spr.drawString(badge_txt, 4, 3);

    // Frequency (MHz, 4 decimals, x=29..77)
    char fbuf[16];
    snprintf(fbuf, sizeof(fbuf), "%2lu.%04lu",
             (unsigned long)(freq_hz / 1000000UL),
             (unsigned long)((freq_hz % 1000000UL) / 100UL));
    s_bar_spr.setTextColor(COL_CYAN, COL_TOPBAR);
    s_bar_spr.drawString(fbuf, 29, 3);

    // Telemetry slot (x=78..134): Live TX SWR, or QMX+ S-Meter, or USB status
    if (tx_now && swr >= 100) {
        char sbuf[12];
        snprintf(sbuf, sizeof(sbuf), "SW%u.%u", (unsigned)(swr / 100), (unsigned)((swr % 100) / 10));
        uint16_t scol = (swr >= g_app.cfg.swr_limit_x100 && g_app.cfg.swr_limit_x100 > 0) ? COL_RED :
                        (swr >= 200) ? COL_YELLOW : COL_GREEN;
        s_bar_spr.setTextColor(scol, COL_TOPBAR);
        s_bar_spr.drawString(sbuf, 78, 3);
    } else if (cat_ok && sm_ok) {
        char sbuf[12];
        char sunit[6];
        format_smeter(smdb, sunit, sizeof(sunit));
        snprintf(sbuf, sizeof(sbuf), "Q:%s", sunit);
        s_bar_spr.setTextColor(uac_ok ? COL_GREEN : COL_YELLOW, COL_TOPBAR);
        s_bar_spr.drawString(sbuf, 78, 3);
    } else {
        uint16_t usb_col = (cat_ok && uac_ok) ? COL_GREEN : (usb_ok ? COL_YELLOW : COL_RED);
        const char* usb_lbl = (cat_ok && uac_ok) ? "QMX" : (cat_ok ? "CAT" : (uac_ok ? "AUD" : "USB"));
        s_bar_spr.setTextColor(usb_col, COL_TOPBAR);
        s_bar_spr.drawString(usb_lbl, 80, 3);
    }

    // Cardputer-Adv Battery % + RX Audio indicator (x=118..162)
    if (batt >= 0) {
        char bbuf[10];
        snprintf(bbuf, sizeof(bbuf), "%3d%%%c", (int)batt, g_app.cfg.rx_audio_mon ? '*' : ' ');
        uint16_t bcol = (batt > 50) ? COL_GREEN : ((batt > 20) ? COL_YELLOW : COL_RED);
        s_bar_spr.setTextColor(bcol, COL_TOPBAR);
        s_bar_spr.drawString(bbuf, 118, 3);
    }

    // UTC Clock + Sync source ('C'=Cap GPS, 'G'=QMX GPS, 'M'=Manual/Auto-DT, '?'=Unsynced) (x=154..238)
    char tbuf[12];
    time_sync_format_hms(tbuf, sizeof(tbuf));
    char sync_ch = t_sync ? (t_cap ? 'C' : (t_qmx ? 'G' : 'M')) : '?';
    uint16_t clk_col = t_sync ? ((t_cap || t_qmx) ? COL_GREEN : COL_TEXT) : COL_YELLOW;

    char clk_full[16];
    snprintf(clk_full, sizeof(clk_full), "%s %c", tbuf, sync_ch);
    s_bar_spr.setTextColor(clk_col, COL_TOPBAR);
    s_bar_spr.drawString(clk_full, 178, 3);

    // Bottom 2-pixel progress bar
    s_bar_spr.fillRect(0, 14, SCREEN_W, 2, 0x0841);
    if (is_ftx_mode(mode)) {
        float slot_sec = (mode == OpMode::FT4) ? FT4_SLOT_TIME : FT8_SLOT_TIME;
        float frac = time_sync_slot_elapsed_sec_for(slot_sec) / slot_sec;
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;
        int w = (int)(frac * SCREEN_W);
        uint16_t pcol = tx_now ? COL_RED : (g_app.ft8_decoding ? COL_YELLOW :
                        ((mode == OpMode::FT4) ? COL_MAGENTA : COL_GREEN));
        s_bar_spr.fillRect(0, 14, w, 2, pcol);
    } else if (mode == OpMode::WSPR) {
        float frac = time_sync_wspr_elapsed_sec() / 120.0f;
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;
        int w = (int)(frac * SCREEN_W);
        s_bar_spr.fillRect(0, 14, w, 2, tx_now ? COL_RED : COL_MAGENTA);
    } else {
        int w = (int)(g_app.audio_peak * 2.5f * SCREEN_W);
        if (w > SCREEN_W) w = SCREEN_W;
        uint16_t pcol = g_app.cw_tone_active ? COL_GREEN : COL_CYAN;
        s_bar_spr.fillRect(0, 14, w, 2, pcol);
    }

    s_bar_spr.pushSprite(0, 0);
}

// ----------------------------------------------------------------------------
// 2. Live Color Waterfall + Mini Spectrum + Cursors (240 x 48 @ y=16)
// ----------------------------------------------------------------------------
static void draw_waterfall() {
    if (!s_wf_pixels) return;

    const bool tx_now = (g_app.radio_tx || g_app.ft8_tx_active || g_app.wspr_tx_active || g_app.ssb_tx_active);
    if (tx_now) {
        // Drain any leftover rows without scrolling and show clean TX-disabled waterfall pane
        uint8_t dummy[SCREEN_W];
        while (audio_dsp_pop_waterfall_row(dummy)) {}

        s_wf_spr.fillSprite(0x1000); // Very dark muted red-black
        s_wf_spr.drawFastHLine(0, 0, SCREEN_W, 0x6000);
        s_wf_spr.drawFastHLine(0, UI_WF_H - 1, SCREEN_W, COL_BORDER);

        OpMode mode = g_app.cfg.mode;
        if (mode == OpMode::SSB) {
            static float s_vu_peak = 0.0f;
            float vu = g_app.ssb_mic_vu;
            if (vu < 0.0f) vu = 0.0f;
            if (vu > 1.0f) vu = 1.0f;
            if (vu > s_vu_peak) s_vu_peak = vu;
            else { s_vu_peak -= 0.025f; if (s_vu_peak < vu) s_vu_peak = vu; }

            uint8_t vk = g_app.ssb_vk_state;
            uint32_t el_s = g_app.ssb_tx_active
                                ? ((millis() - (vk ? g_app.ssb_vk_start_ms : g_app.ssb_tx_start_ms)) / 1000UL)
                                : 0UL;
            uint16_t swr  = g_app.swr_x100;
            const char* lbl = (vk == 1) ? "REC CQ1 (NO RF)" :
                              (vk == 2) ? "REC CQ2 (NO RF)" :
                              (vk == 3) ? "TX VOICE CQ1" :
                              (vk == 4) ? "TX VOICE CQ2" :
                              (vk == 5) ? "MIC TEST REC" :
                              (vk == 6) ? "MIC TEST PLAY" :
                              (vk == 7) ? "PREV CQ1 (NO RF)" :
                              (vk == 8) ? "PREV CQ2 (NO RF)" :
                              (ssb_tx_engine_is_tone() ? "SSB 2-TONE" : "SSB MIC TX");
            char hdr[42];
            if (vk == 1 || vk == 2 || vk == 7 || vk == 8) {
                snprintf(hdr, sizeof(hdr), "%s  %lus / %us", lbl, (unsigned long)el_s, (unsigned)SSB_VK_MAX_SEC);
            } else if (vk == 5 || vk == 6) {
                snprintf(hdr, sizeof(hdr), "%s  %lus / %us", lbl, (unsigned long)el_s, (unsigned)SSB_MICTEST_SEC);
            } else if (swr >= 100) {
                snprintf(hdr, sizeof(hdr), "%s %02lu:%02lu/03:00 SW%u.%u",
                         lbl,
                         (unsigned long)(el_s / 60UL), (unsigned long)(el_s % 60UL),
                         (unsigned)(swr / 100), (unsigned)((swr % 100) / 10));
            } else {
                snprintf(hdr, sizeof(hdr), "%s  %02lu:%02lu / 03:00",
                         lbl,
                         (unsigned long)(el_s / 60UL), (unsigned long)(el_s % 60UL));
            }
            s_wf_spr.setTextSize(1);
            s_wf_spr.setTextDatum(MC_DATUM);
            s_wf_spr.setTextColor(COL_RED, 0x1000);
            s_wf_spr.drawString(hdr, SCREEN_W / 2, 10);

            // Live Mic VU Meter bar (24 segments) + white peak marker
            const int vx = 12, vy = 20, vw = 172, vh = 13;
            s_wf_spr.fillRect(vx, vy, vw, vh, 0x0800);
            s_wf_spr.drawRect(vx, vy, vw, vh, 0x6000);
            const int segs = 24;
            int lit = (int)(vu * (float)segs + 0.5f);
            if (lit > segs) lit = segs;
            int sw = (vw - 4) / segs;
            for (int i = 0; i < segs; ++i) {
                uint16_t on_c  = (i >= 18) ? COL_RED : ((i >= 12) ? COL_YELLOW : COL_GREEN);
                uint16_t off_c = (i >= 18) ? 0x2800  : 0x1880;
                s_wf_spr.fillRect(vx + 2 + i * sw, vy + 2, sw - 2, vh - 4, (i < lit) ? on_c : off_c);
            }
            int pkx = vx + 2 + (int)(s_vu_peak * (float)(vw - 6));
            s_wf_spr.fillRect(pkx, vy + 1, 2, vh - 2, TFT_WHITE);

            char mt[12];
            snprintf(mt, sizeof(mt), "%3u%%", (unsigned)g_app.cfg.ssb_mic_gain);
            s_wf_spr.setTextDatum(TL_DATUM);
            s_wf_spr.setTextColor(COL_YELLOW, 0x1000);
            s_wf_spr.drawString(mt, vx + vw + 5, vy + 3);

            char dbg_line[40];
            static const char* kCmpS[3] = { "OFF", "NRM", "DX" };
            snprintf(dbg_line, sizeof(dbg_line), "CMP:%s  EQ:%s  GT:%s  [/]:Mic",
                     kCmpS[g_app.cfg.ssb_tx_comp <= 2 ? g_app.cfg.ssb_tx_comp : 1],
                     g_app.cfg.ssb_tx_eq ? "DX" : "FLT",
                     g_app.cfg.ssb_tx_gate ? "ON" : "OFF");
            s_wf_spr.setTextDatum(MC_DATUM);
            s_wf_spr.setTextColor(COL_ORANGE, 0x1000);
            s_wf_spr.drawString(dbg_line, SCREEN_W / 2, 40);
            s_wf_spr.setTextDatum(TL_DATUM);
            s_wf_spr.pushSprite(0, UI_WF_Y);
            return;
        }

        if (is_ftx_mode(mode) || mode == OpMode::WSPR) {
            uint16_t hz = (mode == OpMode::WSPR) ? g_app.cfg.wspr_tx_hz : g_app.cfg.ft8_tx_hz;
            int tx_x = ft8_hz_to_x((float)hz);
            s_wf_spr.fillTriangle(tx_x - 3, 1, tx_x + 3, 1, tx_x, 5, COL_RED);
            s_wf_spr.drawFastVLine(tx_x, 5, UI_WF_H - 6, 0x8000);
        }

        s_wf_spr.setTextSize(1);
        s_wf_spr.setTextDatum(MC_DATUM);
        s_wf_spr.setTextColor(COL_RED, 0x1000);
        s_wf_spr.drawString("TX ACTIVE  -  WATERFALL PAUSED", SCREEN_W / 2, 18);

        char info[40];
        uint16_t swr = g_app.swr_x100;
        if (is_ftx_mode(mode)) {
            if (swr >= 100) {
                snprintf(info, sizeof(info), "Tone:%uHz   SWR:%u.%02u:1",
                         (unsigned)g_app.cfg.ft8_tx_hz, (unsigned)(swr / 100), (unsigned)(swr % 100));
            } else {
                snprintf(info, sizeof(info), "Tone:%uHz   Direct FSK TX", (unsigned)g_app.cfg.ft8_tx_hz);
            }
        } else if (mode == OpMode::WSPR) {
            snprintf(info, sizeof(info), "WSPR %uHz  %udBm", (unsigned)g_app.cfg.wspr_tx_hz, (unsigned)g_app.cfg.wspr_power_dbm);
        } else {
            snprintf(info, sizeof(info), "CW Keying  %u WPM", (unsigned)g_app.cfg.cw_wpm);
        }
        s_wf_spr.setTextColor(COL_ORANGE, 0x1000);
        s_wf_spr.drawString(info, SCREEN_W / 2, 33);
        s_wf_spr.setTextDatum(TL_DATUM);

        s_wf_spr.pushSprite(0, UI_WF_Y);
        return;
    }

    if (s_wf_lut_pal != g_app.cfg.wf_palette) {
        build_waterfall_lut(g_app.cfg.wf_palette);
    }

    uint8_t row[SCREEN_W];
    int rows_popped = 0;
    while (rows_popped < 3 && audio_dsp_pop_waterfall_row(row)) {
        memmove(s_wf_pixels + SCREEN_W, s_wf_pixels,
                (size_t)(UI_WF_ROWS - 1) * SCREEN_W * sizeof(uint8_t));
        memcpy(s_wf_pixels, row, SCREEN_W);
        rows_popped++;
    }

    s_wf_spr.fillRect(0, 0, SCREEN_W, UI_SPEC_H, COL_BG);

    uint16_t spec_bar = (s_wf_lut_pal == 0) ? 0xB420 :
                        (s_wf_lut_pal == 1) ? 0x8410 :
                        (s_wf_lut_pal == 2) ? 0x0520 : 0x05BF;
    uint16_t spec_top = (s_wf_lut_pal == 0) ? COL_YELLOW :
                        (s_wf_lut_pal == 1) ? TFT_WHITE  :
                        (s_wf_lut_pal == 2) ? COL_GREEN  : COL_CYAN;

    uint8_t spec[SCREEN_W];
    audio_dsp_get_spectrum(spec);
    for (int x = 0; x < SCREEN_W; ++x) {
        int h = (spec[x] * (UI_SPEC_H - 1)) / 255;
        if (h > 0) {
            s_wf_spr.drawFastVLine(x, UI_SPEC_H - h, h, spec_bar);
            s_wf_spr.drawPixel(x, UI_SPEC_H - h, spec_top);
        }
    }

    for (int r = 0; r < UI_WF_ROWS; ++r) {
        const uint8_t* src = s_wf_pixels + (size_t)r * SCREEN_W;
        for (int x = 0; x < SCREEN_W; ++x) {
            s_wf_line_rgb[x] = s_wf_lut[src[x]];
        }
        s_wf_spr.pushImage(0, UI_SPEC_H + r, SCREEN_W, 1, s_wf_line_rgb);
    }

    OpMode mode = g_app.cfg.mode;
    if (is_ftx_mode(mode)) {
        const int ticks[] = { 500, 1000, 1500, 2000, 2500 };
        for (int hz : ticks) {
            int x = ft8_hz_to_x((float)hz);
            s_wf_spr.drawFastVLine(x, UI_SPEC_H - 2, 3, COL_DIM);
        }

        int tx_x = ft8_hz_to_x((float)g_app.cfg.ft8_tx_hz);
        int bw_px = (mode == OpMode::FT4) ? 7 : 4; // FT4 ~83 Hz, FT8 50 Hz
        uint16_t cur_col = g_app.ft8_tx_active ? COL_RED : COL_ORANGE;
        s_wf_spr.fillTriangle(tx_x - 3, 0, tx_x + 3, 0, tx_x, 4, cur_col);
        s_wf_spr.drawFastVLine(tx_x, 4, UI_WF_H - 4, cur_col);
        s_wf_spr.drawFastVLine(tx_x + bw_px, UI_SPEC_H, 6, cur_col);

        Ft8DecodedMsg sorted_wf[FT8_MAX_HISTORY];
        int wf_cnt = ft8_engine_get_sorted_msgs(sorted_wf, FT8_MAX_HISTORY);
        if (wf_cnt > 0 && g_app.ft8_selected_idx >= 0 && g_app.ft8_selected_idx < wf_cnt) {
            int rx_x = ft8_hz_to_x((float)sorted_wf[g_app.ft8_selected_idx].freq_hz);
            s_wf_spr.fillTriangle(rx_x - 2, UI_SPEC_H - 1, rx_x + 2, UI_SPEC_H - 1, rx_x, UI_SPEC_H + 3, COL_GREEN);
        }
    } else if (mode == OpMode::WSPR) {
        // Highlight 1400..1600 Hz WSPR audio subband
        int x_lo = ft8_hz_to_x(1400.0f);
        int x_hi = ft8_hz_to_x(1600.0f);
        s_wf_spr.drawFastHLine(x_lo, 0, x_hi - x_lo + 1, COL_MAGENTA);
        s_wf_spr.drawFastVLine(x_lo, 0, UI_WF_H, 0x6018);
        s_wf_spr.drawFastVLine(x_hi, 0, UI_WF_H, 0x6018);
        int tx_x = ft8_hz_to_x((float)g_app.cfg.wspr_tx_hz);
        uint16_t cur_col = g_app.wspr_tx_active ? COL_RED : COL_MAGENTA;
        s_wf_spr.fillTriangle(tx_x - 3, 0, tx_x + 3, 0, tx_x, 4, cur_col);
        s_wf_spr.drawFastVLine(tx_x, 4, UI_WF_H - 4, cur_col);
    } else if (mode == OpMode::SSB) {
        uint8_t lpf_i = (g_app.cfg.ssb_lpf_mode <= 2) ? g_app.cfg.ssb_lpf_mode : 1;
        int x_lo = ft8_hz_to_x(300.0f);
        int x_hi = ft8_hz_to_x((float)kSsbLpfHz[lpf_i]);
        s_wf_spr.drawFastHLine(x_lo, 0, x_hi - x_lo + 1, COL_CYAN);
        s_wf_spr.drawFastVLine(x_lo, 0, UI_WF_H, 0x0392);
        s_wf_spr.drawFastVLine(x_hi, 0, UI_WF_H, 0x0392);
    } else {
        int cx = SCREEN_W / 2;
        uint16_t cw_col = g_app.cw_tone_active ? COL_GREEN : COL_YELLOW;
        s_wf_spr.drawFastVLine(cx - 10, 0, UI_WF_H, cw_col);
        s_wf_spr.drawFastVLine(cx + 10, 0, UI_WF_H, cw_col);
        s_wf_spr.drawFastHLine(cx - 10, 0, 21, cw_col);
        s_wf_spr.fillTriangle(cx - 3, 0, cx + 3, 0, cx, 4, cw_col);
    }

    s_wf_spr.drawFastHLine(0, UI_WF_H - 1, SCREEN_W, COL_BORDER);
    s_wf_spr.pushSprite(0, UI_WF_Y);
}

// ----------------------------------------------------------------------------
// 3. Decoder / Main Pane (240 x 55 @ y=64): FT8/FT4, CW, or WSPR Dashboard
// ----------------------------------------------------------------------------
static void draw_decoder_ftx() {
    s_dec_spr.fillSprite(COL_BG);
    s_dec_spr.setTextSize(1);
    s_dec_spr.setTextDatum(TL_DATUM);

    // Fetch priority-sorted list: 1. Calling/Replying to ME -> 2. New CQ -> 3. B4 CQ -> 4. Other
    Ft8DecodedMsg sorted[FT8_MAX_HISTORY];
    int total_sorted = ft8_engine_get_sorted_msgs(sorted, FT8_MAX_HISTORY);

    app_state_lock();
    int16_t  sel     = g_app.ft8_selected_idx;
    bool     dec     = g_app.ft8_decoding;
    bool     uac     = g_app.uac_streaming;
    bool     dt_ok   = g_app.ft8_median_dt_ok;
    float    med_dt  = g_app.ft8_median_dt;
    bool     is_ft4  = (g_app.cfg.mode == OpMode::FT4);
    uint8_t  flt     = g_app.cfg.ft8_filter;
    uint16_t raw_cnt = g_app.ft8_msg_count;
    char     my_grid[8];
    strncpy(my_grid, g_app.cfg.grid, sizeof(my_grid) - 1);
    my_grid[sizeof(my_grid) - 1] = '\0';

    Ft8DecodedMsg vis[4];
    int vis_idx[4];
    int vis_n = 0;
    s_sel_dist_str[0] = '\0';

    if (total_sorted > 0) {
        if (sel < 0) sel = 0;
        if (sel >= total_sorted) sel = total_sorted - 1;
        g_app.ft8_selected_idx = sel;

        char dx_g[5] = {};
        if (extract_grid4_from_msg(sorted[sel].text, dx_g)) {
            calc_grid_dist_bearing(my_grid, dx_g, s_sel_dist_str, sizeof(s_sel_dist_str));
        }

        int start = (sel >= 4) ? (sel - 3) : 0;
        for (int row = 0; row < 4 && (start + row) < total_sorted; ++row) {
            int rank = start + row;
            vis[vis_n]     = sorted[rank];
            vis_idx[vis_n] = rank;
            vis_n++;
        }
    }
    app_state_unlock();

    if (vis_n == 0) {
        s_dec_spr.setTextColor(COL_DIM, COL_BG);
        if (!uac) {
            s_dec_spr.drawString("Connect QMX+ via USB-C OTG", 38, 10);
            s_dec_spr.setTextColor(COL_CYAN, COL_BG);
            s_dec_spr.drawString("USB Host: CAT + 48kHz Audio", 36, 24);
            s_dec_spr.setTextColor(COL_DIM, COL_BG);
            s_dec_spr.drawString("[TAB] FT8/FT4/CW/WSPR  [`] Menu", 24, 38);
        } else if (flt > 0 && raw_cnt > 0) {
            char fm[42];
            snprintf(fm, sizeof(fm), "Filter [%s]: 0/%u shown", ft8_filter_name(flt), (unsigned)raw_cnt);
            s_dec_spr.setTextColor(COL_CYAN, COL_BG);
            s_dec_spr.drawString(fm, 42, 14);
            s_dec_spr.setTextColor(COL_YELLOW, COL_BG);
            s_dec_spr.drawString("Press [N] to switch ALL/CQ/NEW", 28, 30);
        } else {
            s_dec_spr.drawString(is_ft4 ? "Listening FT4 (7.5s slots)..." : "Listening FT8 (15s slots)...", 36, 12);
            s_dec_spr.setTextColor(COL_YELLOW, COL_BG);
            s_dec_spr.drawString("[G] GPS  [A] AutoDT  [F] ClrTX", 26, 28);
        }
    } else {
        for (int r = 0; r < vis_n; ++r) {
            int y = 2 + r * 13;
            bool is_sel = (vis_idx[r] == sel);
            uint16_t bg = is_sel ? COL_SEL_BG : COL_BG;
            if (is_sel) {
                s_dec_spr.fillRect(0, y - 1, SCREEN_W, 13, bg);
            }

            // Color priority: Calling Me (Yellow) > Worked B4 (Lavender-Gray) > New CQ (Green) > Normal (White)
            uint16_t fg = COL_TEXT;
            if (vis[r].is_for_me)         fg = COL_YELLOW;
            else if (vis[r].is_worked_b4) fg = COL_B4;
            else if (vis[r].is_cq)        fg = COL_GREEN;

            char line[44];
            snprintf(line, sizeof(line), "%+3d %4u%c%.26s",
                     (int)vis[r].snr, (unsigned)vis[r].freq_hz,
                     vis[r].is_worked_b4 ? '*' : ' ', vis[r].text);
            s_dec_spr.setTextColor(fg, bg);
            s_dec_spr.drawString(line, 2, y + 1);
        }
    }

    if (dec) {
        s_dec_spr.fillRoundRect(190, 1, 48, 11, 2, COL_YELLOW);
        s_dec_spr.setTextColor(COL_BG, COL_YELLOW);
        s_dec_spr.drawString("DECODE", 196, 3);
    } else if (flt > 0) {
        uint16_t fbg = (flt == 2) ? 0x0320 : 0x02B5;
        s_dec_spr.fillRoundRect(204, 1, 34, 11, 2, fbg);
        s_dec_spr.setTextColor(TFT_WHITE, fbg);
        s_dec_spr.drawString(ft8_filter_name(flt), 210, 3);
    }
    if (!dec && dt_ok && (med_dt > 0.25f || med_dt < -0.25f)) {
        // Gentle hint that Auto-DT [A] can tighten clock sync!
        char dtb[14];
        snprintf(dtb, sizeof(dtb), "DT%+.1f", med_dt);
        s_dec_spr.fillRoundRect(192, 42, 46, 11, 2, 0x3186);
        s_dec_spr.setTextColor(COL_YELLOW, 0x3186);
        s_dec_spr.drawString(dtb, 195, 44);
    }

    s_dec_spr.pushSprite(0, UI_DEC_Y);
}

static void draw_decoder_cw() {
    s_dec_spr.fillSprite(COL_BG);
    s_dec_spr.setTextSize(1);
    s_dec_spr.setTextDatum(TL_DATUM);

    char rx_copy[CW_RX_BUF_LEN];
    char tx_copy[CW_TX_BUF_LEN];
    uint8_t tape_copy[64];
    uint16_t rx_len, tx_len, pitch;
    float est_wpm, snr, err_hz;
    uint32_t lock_ms;
    uint8_t view, tape_head;
    bool tone, sm_ok;
    int16_t smdb;

    app_state_lock();
    rx_len    = g_app.cw_rx_len;
    memcpy(rx_copy, g_app.cw_rx_text, rx_len + 1);
    tx_len    = g_app.cw_tx_len;
    memcpy(tx_copy, g_app.cw_tx_input, tx_len + 1);
    memcpy(tape_copy, g_app.cw_tape, sizeof(tape_copy));
    tape_head = g_app.cw_tape_head;
    pitch     = g_app.cfg.cw_pitch_hz;
    view      = g_app.cfg.cw_view;
    est_wpm   = g_app.cw_est_wpm;
    snr       = g_app.cw_snr_db;
    err_hz    = g_app.cw_freq_err_hz;
    lock_ms   = g_app.cw_lock_ms;
    tone      = g_app.cw_tone_active;
    sm_ok     = g_app.smeter_valid;
    smdb      = g_app.smeter_db;
    app_state_unlock();

    if (view == 0) {
        // View 0: Classic CW RX Decoder
        char hdr[48];
        if (sm_ok) {
            char sunit[6];
            format_smeter(smdb, sunit, sizeof(sunit));
            snprintf(hdr, sizeof(hdr), "CW RX:%2.0fW P:%uHz %s SNR:%+2.0fdB", est_wpm, (unsigned)pitch, sunit, snr);
        } else {
            snprintf(hdr, sizeof(hdr), "CW RX:%2.0fW Pitch:%uHz SNR:%+2.0fdB", est_wpm, (unsigned)pitch, snr);
        }
        s_dec_spr.setTextColor(COL_CYAN, COL_BG);
        s_dec_spr.drawString(hdr, 2, 1);

        s_dec_spr.fillCircle(232, 5, 3, tone ? COL_GREEN : 0x2104);
        s_dec_spr.drawFastHLine(0, 11, SCREEN_W, 0x2104);

        constexpr int kCols = 39;
        constexpr int kLines = 3;
        int max_chars = kCols * kLines;
        const char* start_ptr = (rx_len > max_chars) ? (rx_copy + rx_len - max_chars) : rx_copy;
        int rem = (int)strlen(start_ptr);

        s_dec_spr.setTextColor(COL_GREEN, COL_BG);
        if (rem == 0) {
            s_dec_spr.setTextColor(COL_DIM, COL_BG);
            s_dec_spr.drawString("Listening CW... Type + Enter", 28, 17);
            s_dec_spr.drawString("[Fn+C] View [Fn+Q] Log [Fn+X] Clr", 18, 29);
        } else {
            for (int line = 0; line < kLines && rem > 0; ++line) {
                char row[kCols + 1];
                int take = (rem > kCols) ? kCols : rem;
                memcpy(row, start_ptr, take);
                row[take] = '\0';
                s_dec_spr.drawString(row, 2, 14 + line * 10);
                start_ptr += take;
                rem -= take;
            }
        }
    } else if (view == 1) {
        // View 1: Live Zero-Beat Alignment Needle (-80..+80 Hz) + Scrolling Dot/Dash Strip + 4-Macro Summary
        bool locked = (lock_ms != 0 && (millis() - lock_ms) < 2000UL);
        bool in_zb  = (locked && fabsf(err_hz) <= 15.0f);

        s_dec_spr.setTextColor(COL_CYAN, COL_BG);
        s_dec_spr.drawString("ZERO-BEAT", 2, 1);

        if (locked) {
            int ei = (int)roundf(err_hz);
            char eb[16];
            uint16_t ecol = in_zb ? COL_GREEN : (fabsf(err_hz) <= 40.0f ? COL_YELLOW : COL_ORANGE);
            snprintf(eb, sizeof(eb), "%+3dHz %s", ei, in_zb ? "OK" : (ei > 0 ? "HI" : "LO"));
            s_dec_spr.setTextColor(ecol, COL_BG);
            s_dec_spr.drawString(eb, 66, 1);
        } else {
            s_dec_spr.setTextColor(COL_DIM, COL_BG);
            s_dec_spr.drawString("WAIT TONE", 66, 1);
        }

        char pb[14];
        snprintf(pb, sizeof(pb), "P:%uHz", (unsigned)pitch);
        s_dec_spr.setTextColor(COL_TEXT, COL_BG);
        s_dec_spr.drawString(pb, 172, 1);
        s_dec_spr.fillCircle(232, 5, 3, tone ? (in_zb ? COL_GREEN : COL_YELLOW) : 0x2104);

        // Zero-Beat Scale Bar (-80..+80 Hz across x=22..218, center cx=120)
        constexpr int kBarX = 22, kBarW = 196, kBarY = 14, kBarH = 8, kCx = 120;
        s_dec_spr.setTextColor(COL_DIM, COL_BG);
        s_dec_spr.drawString("-80", 1, 14);
        s_dec_spr.drawString("+80", 221, 14);

        s_dec_spr.fillRect(kBarX, kBarY, kBarW, kBarH, 0x0841);
        // Green +/-15 Hz target window (15 * 98 / 80 = 18 px each side)
        s_dec_spr.fillRect(kCx - 18, kBarY + 1, 37, kBarH - 2, 0x0320);
        s_dec_spr.drawRect(kBarX, kBarY, kBarW, kBarH, COL_BORDER);
        // Tick marks at -40, 0, +40 Hz
        s_dec_spr.drawFastVLine(kCx - 49, kBarY + 1, kBarH - 2, COL_DIM);
        s_dec_spr.drawFastVLine(kCx + 49, kBarY + 1, kBarH - 2, COL_DIM);
        s_dec_spr.drawFastVLine(kCx,      kBarY - 1, kBarH + 2, COL_GREEN);

        if (locked) {
            int nx = kCx + (int)roundf(err_hz * 98.0f / 80.0f);
            if (nx < kBarX + 2) nx = kBarX + 2;
            if (nx > kBarX + kBarW - 3) nx = kBarX + kBarW - 3;
            uint16_t ncol = in_zb ? COL_GREEN : (fabsf(err_hz) <= 40.0f ? COL_YELLOW : COL_ORANGE);
            s_dec_spr.fillRect(nx - 1, kBarY - 1, 3, kBarH + 2, ncol);
            s_dec_spr.fillTriangle(nx - 3, kBarY - 3, nx + 3, kBarY - 3, nx, kBarY, ncol);
        }

        // Live Scrolling Dot/Dash Timing Strip (58 newest 16ms cells = ~0.93s history)
        s_dec_spr.fillRect(4, 25, 232, 8, 0x0841);
        s_dec_spr.drawRect(4, 25, 232, 8, 0x2104);
        for (int i = 0; i < 58; ++i) {
            uint8_t idx = (uint8_t)((tape_head - 58 + i + 64) & 63U);
            uint8_t v = tape_copy[idx];
            if (v > 0) {
                uint16_t col = (v >= 2) ? COL_GREEN : COL_YELLOW;
                s_dec_spr.fillRect(4 + i * 4, 26, 3, 6, col);
            }
        }

        // Compact 4-Macro Summary
        s_dec_spr.setTextColor(COL_CYAN, COL_BG);
        s_dec_spr.drawString("F1:CQ  F2:599  F3:TU73  F4:DE CALL", 16, 35);
    } else if (view == 2) {
        // View 2: Morse Cheat Sheet 1/3 (A-R)
        s_dec_spr.setTextColor(COL_CYAN, COL_BG);
        s_dec_spr.drawString("MORSE 1/3 (A-R)", 2, 1);
        s_dec_spr.setTextColor(COL_DIM, COL_BG);
        s_dec_spr.drawString("[Fn+C] Next", 172, 1);
        s_dec_spr.drawFastHLine(0, 10, SCREEN_W, 0x2104);

        static const char* kLet1[18] = {
            "A","B","C","D","E","F",
            "G","H","I","J","K","L",
            "M","N","O","P","Q","R"
        };
        static const char* kCod1[18] = {
            ".-",   "-...", "-.-.", "-..",  ".",    "..-.",
            "--.",  "....", "..",   ".---", "-.-",  ".-..",
            "--",   "-.",   "---",  ".--.", "--.-", ".-."
        };
        for (int i = 0; i < 18; ++i) {
            int col = i % 6;
            int row = i / 6;
            int x = 2 + col * 40;
            int y = 13 + row * 10;
            s_dec_spr.setTextColor(COL_YELLOW, COL_BG);
            s_dec_spr.drawString(kLet1[i], x, y);
            s_dec_spr.setTextColor(COL_GREEN, COL_BG);
            s_dec_spr.drawString(kCod1[i], x + 7, y);
        }
    } else if (view == 3) {
        // View 3: Morse Cheat Sheet 2/3 (S-Z, 0-9)
        s_dec_spr.setTextColor(COL_CYAN, COL_BG);
        s_dec_spr.drawString("MORSE 2/3 (S-Z, 0-9)", 2, 1);
        s_dec_spr.setTextColor(COL_DIM, COL_BG);
        s_dec_spr.drawString("[Fn+C] Next", 172, 1);
        s_dec_spr.drawFastHLine(0, 10, SCREEN_W, 0x2104);

        static const char* kLet2[18] = {
            "S","T","U","V","W","X",
            "Y","Z","0","1","2","3",
            "4","5","6","7","8","9"
        };
        static const char* kCod2[18] = {
            "...",   "-",     "..-",   "...-",  ".--",   "-..-",
            "-.--",  "--..",  "-----", ".----", "..---", "...--",
            "....-", ".....", "-....", "--...", "---..", "----."
        };
        for (int i = 0; i < 18; ++i) {
            int col = i % 6;
            int row = i / 6;
            int x = 1 + col * 40;
            int y = 13 + row * 10;
            s_dec_spr.setTextColor(COL_YELLOW, COL_BG);
            s_dec_spr.drawString(kLet2[i], x, y);
            s_dec_spr.setTextColor(COL_GREEN, COL_BG);
            s_dec_spr.drawString(kCod2[i], x + 7, y);
        }
    } else {
        // View 4: Morse Cheat Sheet 3/3 (Q-Codes & Common CW Abbreviations)
        s_dec_spr.setTextColor(COL_CYAN, COL_BG);
        s_dec_spr.drawString("MORSE 3/3 (Q-CODES)", 2, 1);
        s_dec_spr.setTextColor(COL_DIM, COL_BG);
        s_dec_spr.drawString("[Fn+C] Dec", 176, 1);
        s_dec_spr.drawFastHLine(0, 10, SCREEN_W, 0x2104);

        struct QRow { const char* code; const char* desc; };
        static const QRow kQCodes[9] = {
            { "QTH", "Loc"  }, { "QRM", "Intf" }, { "QRN", "Stat" },
            { "QSB", "Fade" }, { "QSL", "Cfm"  }, { "QRZ", "Who?" },
            { "RST", "Rpt"  }, { "PSE", "Plz"  }, { "TU73","Thx"  }
        };
        for (int i = 0; i < 9; ++i) {
            int col = i % 3;
            int row = i / 3;
            int x = 3 + col * 80;
            int y = 13 + row * 10;
            s_dec_spr.setTextColor(COL_YELLOW, COL_BG);
            s_dec_spr.drawString(kQCodes[i].code, x, y);
            s_dec_spr.setTextColor(COL_GREEN, COL_BG);
            s_dec_spr.drawString(kQCodes[i].desc, x + 28, y);
        }
    }

    // Fixed yellow TX input bar at bottom of CW pane across ALL CW views
    s_dec_spr.fillRect(0, 44, SCREEN_W, 11, 0x10A4);
    char tx_disp[44];
    const char* tx_tail = (tx_len > 28) ? (tx_copy + tx_len - 28) : tx_copy;
    snprintf(tx_disp, sizeof(tx_disp), "TX(%uW)> %s_", (unsigned)g_app.cfg.cw_wpm, tx_tail);
    s_dec_spr.setTextColor(COL_YELLOW, 0x10A4);
    s_dec_spr.drawString(tx_disp, 2, 46);

    s_dec_spr.pushSprite(0, UI_DEC_Y);
}

static void draw_decoder_wspr() {
    s_dec_spr.fillSprite(COL_BG);
    s_dec_spr.setTextSize(1);
    s_dec_spr.setTextDatum(TL_DATUM);

    char call[12], grid[8];
    uint8_t dbm, sym, hop;
    uint16_t tx_hz, swr;
    uint32_t dial_hz, sent;
    bool armed, active;

    app_state_lock();
    strncpy(call, g_app.cfg.callsign, sizeof(call) - 1); call[sizeof(call) - 1] = '\0';
    strncpy(grid, g_app.cfg.grid, sizeof(grid) - 1);     grid[sizeof(grid) - 1] = '\0';
    dbm     = g_app.cfg.wspr_power_dbm;
    hop     = g_app.cfg.wspr_hop_mode;
    tx_hz   = g_app.cfg.wspr_tx_hz;
    dial_hz = g_app.radio_freq_hz;
    armed   = g_app.wspr_tx_enabled;
    active  = g_app.wspr_tx_active;
    sym     = g_app.wspr_tx_symbol;
    sent    = g_app.wspr_tx_count;
    swr     = g_app.swr_x100;
    app_state_unlock();

    char whdr[44];
    snprintf(whdr, sizeof(whdr), "WSPR-2 BEACON   Hop:%s", wspr_engine_hop_label(hop));
    s_dec_spr.setTextColor(COL_MAGENTA, COL_BG);
    s_dec_spr.drawString(whdr, 4, 2);
    s_dec_spr.drawFastHLine(0, 12, SCREEN_W, 0x2104);

    char l1[44], l2[44], l3[44];
    snprintf(l1, sizeof(l1), "Msg : %s  %s  %u dBm", call, grid, (unsigned)dbm);
    uint32_t rf_hz = dial_hz + tx_hz;
    snprintf(l2, sizeof(l2), "Freq: %2lu.%06lu MHz (%uHz)",
             (unsigned long)(rf_hz / 1000000UL), (unsigned long)(rf_hz % 1000000UL), (unsigned)tx_hz);

    s_dec_spr.setTextColor(COL_TEXT, COL_BG);
    s_dec_spr.drawString(l1, 4, 16);
    s_dec_spr.setTextColor(COL_CYAN, COL_BG);
    s_dec_spr.drawString(l2, 4, 28);

    if (active) {
        snprintf(l3, sizeof(l3), "TX SYM %3u/162  SWR:%u.%02u  Sent:%lu",
                 (unsigned)sym + 1, (unsigned)(swr / 100), (unsigned)(swr % 100), (unsigned long)sent);
        s_dec_spr.setTextColor(COL_RED, COL_BG);
    } else if (armed) {
        int rem = 120 - (int)time_sync_wspr_elapsed_sec();
        if (rem < 0) rem = 0;
        snprintf(l3, sizeof(l3), "ARMED: TX in %3ds  (Sent:%lu)", rem, (unsigned long)sent);
        s_dec_spr.setTextColor(COL_ORANGE, COL_BG);
    } else {
        snprintf(l3, sizeof(l3), "IDLE (Sent:%lu)  [T] Arm [P] Pwr", (unsigned long)sent);
        s_dec_spr.setTextColor(COL_GREEN, COL_BG);
    }
    s_dec_spr.drawString(l3, 4, 42);

    s_dec_spr.pushSprite(0, UI_DEC_Y);
}

// ----------------------------------------------------------------------------
// 3c. SSB Fixed Hybrid Panel (240 x 55 @ y=64)
// ----------------------------------------------------------------------------
static void draw_decoder_ssb() {
    static float s_ssb_sm_smooth = 0.0f;
    static float s_ssb_sm_peak   = 0.0f;

    uint32_t freq_hz;
    uint8_t  band_idx, sidx, lpf_i;
    int16_t  smdb;
    bool     cat_ok, sm_ok, spk_on;

    app_state_lock();
    freq_hz  = g_app.radio_freq_hz;
    band_idx = (g_app.cfg.band_idx < kNumBands) ? g_app.cfg.band_idx : kDefaultBandIdx;
    sidx     = (g_app.cfg.ssb_step_idx <= 4) ? g_app.cfg.ssb_step_idx : 2;
    lpf_i    = (g_app.cfg.ssb_lpf_mode <= 2) ? g_app.cfg.ssb_lpf_mode : 1;
    smdb     = g_app.smeter_db;
    sm_ok    = g_app.smeter_valid;
    cat_ok   = g_app.cat_ready;
    spk_on   = g_app.cfg.rx_audio_mon;
    app_state_unlock();

    // Fallback smoothly to live audio peak when QMX+ S-meter isn't ready
    float raw_db = (cat_ok && sm_ok) ? (float)smdb : (g_app.audio_peak * 64.0f);
    if (raw_db < 0.0f) raw_db = 0.0f;
    if (raw_db > 74.0f) raw_db = 74.0f;
    s_ssb_sm_smooth = 0.65f * s_ssb_sm_smooth + 0.35f * raw_db;
    if (s_ssb_sm_smooth > s_ssb_sm_peak) {
        s_ssb_sm_peak = s_ssb_sm_smooth;
    } else {
        s_ssb_sm_peak -= 0.35f;
        if (s_ssb_sm_peak < s_ssb_sm_smooth) s_ssb_sm_peak = s_ssb_sm_smooth;
    }

    s_dec_spr.fillSprite(0x0021);
    s_dec_spr.drawFastHLine(0, 0, SCREEN_W, COL_BORDER);

    // Row 1: Large VFO frequency + TX/RX pill + Step badge
    uint32_t mhz = freq_hz / 1000000UL;
    uint32_t khz = (freq_hz % 1000000UL) / 1000UL;
    uint32_t h10 = (freq_hz % 1000UL) / 10UL;
    char vfo[16];
    snprintf(vfo, sizeof(vfo), "%2lu.%03lu.%02lu",
             (unsigned long)mhz, (unsigned long)khz, (unsigned long)h10);
    s_dec_spr.setTextDatum(TL_DATUM);
    s_dec_spr.setTextSize(2);
    s_dec_spr.setTextColor(COL_CYAN, 0x0021);
    s_dec_spr.drawString(vfo, 4, 4);

    s_dec_spr.setTextSize(1);
    s_dec_spr.setTextColor(COL_DIM, 0x0021);
    s_dec_spr.drawString("MHz", 115, 11);

    // TX MIC / SSB RX / RX ONLY badge
    bool tx_mic = g_app.ssb_tx_active;
    bool tx_rdy = g_app.uac_out_ready;
    uint16_t b_bg = tx_mic ? COL_RED : (tx_rdy ? 0x0320 : 0x0260);
    uint16_t b_fg = tx_mic ? TFT_WHITE : COL_GREEN;
    const char* b_txt = tx_mic ? (ssb_tx_engine_is_tone() ? "2-TONE" : "TX MIC") : (tx_rdy ? "SSB RX" : "RX ONLY");
    s_dec_spr.fillRoundRect(142, 4, 50, 12, 2, b_bg);
    s_dec_spr.setTextDatum(MC_DATUM);
    s_dec_spr.setTextColor(b_fg, b_bg);
    s_dec_spr.drawString(b_txt, 167, 10);

    // Step badge
    static const char* kStepShort[5] = { "100H", "500H", "1kHz", "5kHz", "10kH" };
    s_dec_spr.fillRoundRect(196, 4, 40, 12, 2, 0x2124);
    s_dec_spr.setTextColor(COL_YELLOW, 0x2124);
    s_dec_spr.drawString(kStepShort[sidx], 216, 10);

    // Row 2: Band, Local LPF, Mic Gain, Speaker status
    static const char* kLpfShort[3] = { "1.8k", "2.4k", "2.8k" };
    char mid_line[42];
    snprintf(mid_line, sizeof(mid_line), "%-3s FLT:%s MIC:%3u%% SPK:%s",
             kBandPresets[band_idx].name,
             kLpfShort[lpf_i],
             (unsigned)g_app.cfg.ssb_mic_gain,
             spk_on ? "ON" : "OFF");
    s_dec_spr.setTextDatum(TL_DATUM);
    s_dec_spr.setTextColor(COL_TEXT, 0x0021);
    s_dec_spr.drawString(mid_line, 4, 24);

    // Row 3: 24-segment color S-Meter with white Peak Hold marker
    s_dec_spr.setTextColor(COL_DIM, 0x0021);
    s_dec_spr.drawString("S", 4, 40);

    const int mx = 14, my = 38, mw = 186, mh = 13;
    s_dec_spr.fillRect(mx, my, mw, mh, 0x0841);
    s_dec_spr.drawRect(mx, my, mw, mh, COL_BORDER);

    const int segs = 24;
    int lit = (int)((s_ssb_sm_smooth / 74.0f) * (float)segs + 0.5f);
    if (lit > segs) lit = segs;
    const int sw = (mw - 4) / segs; // 7 px per segment
    for (int i = 0; i < segs; ++i) {
        int sx = mx + 3 + i * sw;
        uint16_t on_col  = (i >= 17) ? COL_RED    : ((i >= 11) ? COL_YELLOW : COL_GREEN);
        uint16_t off_col = (i >= 17) ? 0x2800     : 0x10A2;
        s_dec_spr.fillRect(sx, my + 2, sw - 2, mh - 4, (i < lit) ? on_col : off_col);
    }

    int px = mx + 2 + (int)((s_ssb_sm_peak / 74.0f) * (float)(mw - 6));
    if (px < mx + 2) px = mx + 2;
    if (px > mx + mw - 4) px = mx + mw - 4;
    s_dec_spr.fillRect(px, my + 1, 2, mh - 2, TFT_WHITE);

    char sunit[8];
    format_smeter((int16_t)s_ssb_sm_smooth, sunit, sizeof(sunit));
    s_dec_spr.setTextColor((s_ssb_sm_smooth >= 54.0f) ? COL_RED : COL_GREEN, 0x0021);
    s_dec_spr.drawString(sunit, 205, 40);

    s_dec_spr.pushSprite(0, UI_DEC_Y);
}

// ----------------------------------------------------------------------------
// 4. Bottom Status / TX Softkey Bar (240 x 16 @ y=119)
// ----------------------------------------------------------------------------
static void draw_bottom_bar() {
    s_bar_spr.fillSprite(COL_BOTBAR);
    s_bar_spr.drawFastHLine(0, 0, SCREEN_W, COL_BORDER);
    s_bar_spr.setTextSize(1);
    s_bar_spr.setTextDatum(TL_DATUM);

    uint32_t now = millis();
    bool show_toast = (g_app.sync_status[0] != '\0' && now < g_app.status_expire_ms);

    if (show_toast) {
        uint16_t bg = g_app.swr_tripped ? COL_RED : 0x0320;
        s_bar_spr.fillRect(0, 1, SCREEN_W, 15, bg);
        s_bar_spr.setTextColor(TFT_WHITE, bg);
        s_bar_spr.drawString(g_app.sync_status, 4, 4);
    } else if (is_ftx_mode(g_app.cfg.mode)) {
        if (g_app.ft8_tx_active) {
            s_bar_spr.fillRect(0, 1, SCREEN_W, 15, 0x6000);
            char buf[44];
            snprintf(buf, sizeof(buf), "TX %3u/%u %.25s",
                     (unsigned)g_app.ft8_tx_symbol + 1,
                     (unsigned)(g_app.ft8_tx_total_sym ? g_app.ft8_tx_total_sym : 79),
                     g_app.ft8_tx_msg);
            s_bar_spr.setTextColor(TFT_WHITE, 0x6000);
            s_bar_spr.drawString(buf, 3, 4);
        } else if (g_app.ft8_tx_enabled) {
            char buf[44];
            snprintf(buf, sizeof(buf), "%c%c %u: %.26s",
                     g_app.cfg.ft8_tx_even ? 'E' : 'O',
                     g_app.cfg.ft8_auto_seq ? 'A' : 'M',
                     (unsigned)g_app.cfg.ft8_tx_hz, g_app.ft8_tx_msg);
            s_bar_spr.setTextColor(COL_ORANGE, COL_BOTBAR);
            s_bar_spr.drawString(buf, 3, 4);
        } else {
            // Animation-free rotating keybar pages (3s per page) so every shortcut stays visible.
            // Resets immediately to Page 1 whenever station selection changes so distance shows right away.
            static int16_t  s_last_ftx_sel  = -1;
            static uint32_t s_ftx_page_base = 0;
            if (g_app.ft8_selected_idx != s_last_ftx_sel) {
                s_last_ftx_sel  = g_app.ft8_selected_idx;
                s_ftx_page_base = now;
            }
            uint8_t page = (uint8_t)(((now - s_ftx_page_base) / 3000UL) % 3UL);
            char buf[44];
            if (page == 0) {
                if (s_sel_dist_str[0] != '\0') {
                    snprintf(buf, sizeof(buf), "1/3 %uHz %-10s ENT:Rep T:CQ",
                             (unsigned)g_app.cfg.ft8_tx_hz, s_sel_dist_str);
                    s_bar_spr.setTextColor(COL_CYAN, COL_BOTBAR);
                } else {
                    snprintf(buf, sizeof(buf), "1/3 %uHz %s ENT:Rep T:CQ N:%s",
                             (unsigned)g_app.cfg.ft8_tx_hz,
                             g_app.cfg.ft8_auto_seq ? "AUTO" : "MAN ",
                             ft8_filter_name(g_app.cfg.ft8_filter));
                    s_bar_spr.setTextColor(g_app.cfg.ft8_auto_seq ? COL_DIM : COL_ORANGE, COL_BOTBAR);
                }
            } else if (page == 1) {
                snprintf(buf, sizeof(buf), "2/3 E:Ev Q:Md F:Cl K:Mt A:DT ,//:Hz");
                s_bar_spr.setTextColor(COL_DIM, COL_BOTBAR);
            } else {
                snprintf(buf, sizeof(buf), "3/3 X:Cl B:Bn G:GP V:Au L:Lg W:WF");
                s_bar_spr.setTextColor(COL_DIM, COL_BOTBAR);
            }
            s_bar_spr.drawString(buf, 2, 4);
        }
    } else if (g_app.cfg.mode == OpMode::WSPR) {
        uint8_t page = (uint8_t)((now / 3000UL) % 2UL);
        s_bar_spr.setTextColor(COL_DIM, COL_BOTBAR);
        if (page == 0) {
            s_bar_spr.drawString("1/2 T:Arm P:dBm O:Hop F:Clr ,//:Hz", 3, 4);
        } else {
            s_bar_spr.drawString("2/2 B:Bnd G:GPS V:Aud L:Log W:WF", 3, 4);
        }
    } else if (g_app.cfg.mode == OpMode::SSB) {
        if (g_app.ssb_tx_active) {
            s_bar_spr.fillRect(0, 1, SCREEN_W, 15, 0x6000);
            s_bar_spr.setTextColor(TFT_WHITE, 0x6000);
            s_bar_spr.drawString("TX ACTIVE [SPC/ESC]:STOP [/]:MIC", 3, 4);
        } else {
            uint8_t page = (uint8_t)((now / 3000UL) % 3UL);
            s_bar_spr.setTextColor(COL_DIM, COL_BOTBAR);
            if (page == 0) {
                s_bar_spr.drawString("1/3 SPC:PTT 1/2:CQ K:VK Q:Log", 3, 4);
            } else if (page == 1) {
                s_bar_spr.drawString("2/3 T:Ton ,//:Tn ;/.:Stp S:SB", 3, 4);
            } else {
                s_bar_spr.drawString("3/3 F:Flt [/]:Mic B:Bn L:Lg", 3, 4);
            }
        }
    } else {
        if (g_app.cw_practice_active) {
            s_bar_spr.fillRect(0, 1, SCREEN_W, 15, 0x4200);
            char buf[44];
            snprintf(buf, sizeof(buf), "PRAC %uHz: %.26s",
                     (unsigned)g_app.cfg.cw_pitch_hz, g_app.cw_practice_msg);
            s_bar_spr.setTextColor(COL_YELLOW, 0x4200);
            s_bar_spr.drawString(buf, 3, 4);
        } else {
            uint8_t page = (uint8_t)((now / 3000UL) % 3UL);
            if (page == 0) {
                if (!g_app.cat_ready) {
                    s_bar_spr.setTextColor(COL_CYAN, COL_BOTBAR);
                    s_bar_spr.drawString("1/3 ENT:Prac Fn+C:Vw 1..4:M Q:Log", 3, 4);
                } else {
                    s_bar_spr.setTextColor(COL_DIM, COL_BOTBAR);
                    s_bar_spr.drawString("1/3 ENT:TX Fn+C:View 1..4:M Q:Log", 3, 4);
                }
            } else if (page == 1) {
                s_bar_spr.setTextColor(COL_DIM, COL_BOTBAR);
                s_bar_spr.drawString("2/3 Fn+ T:ZB R:Rc S:Sq ;/.:WPM", 3, 4);
            } else {
                s_bar_spr.setTextColor(COL_DIM, COL_BOTBAR);
                s_bar_spr.drawString("3/3 Fn+ V:Au L:Lg B:Bn G:GP W:WF", 3, 4);
            }
        }
    }

    s_bar_spr.pushSprite(0, UI_BOT_Y);
}

// ----------------------------------------------------------------------------
// 5. Double-Buffered Zero-Flicker Modal Overlays
// ----------------------------------------------------------------------------
static void draw_overlay_contents(LovyanGFX& d, int ox, int oy, int ow, int oh) {
    d.fillRoundRect(ox, oy, ow, oh, 4, 0x0861);
    d.drawRoundRect(ox, oy, ow, oh, 4, COL_CYAN);
    d.setTextSize(1);
    d.setTextDatum(TL_DATUM);

    if (g_app.overlay == UiOverlay::MENU) {
        // 5-Tab Categorized Menu: [GEN] [FTx] [CW] [SSB] [STA]
        uint8_t tab = (g_app.menu_tab < 5U) ? g_app.menu_tab : 0U;
        static const char* kTabLabels[5] = { "GEN", "FTx", "CW", "SSB", "STA" };
        const int tw = 40;
        for (int t = 0; t < 5; ++t) {
            int tx = ox + 6 + t * (tw + 2);
            bool active = (t == (int)tab);
            uint16_t tbg = active ? COL_CYAN : 0x18E3;
            uint16_t tfg = active ? COL_BG   : COL_TEXT;
            d.fillRoundRect(tx, oy + 3, tw, 13, 2, tbg);
            d.setTextDatum(MC_DATUM);
            d.setTextColor(tfg, tbg);
            d.drawString(kTabLabels[t], tx + tw / 2, oy + 9);
        }
        d.setTextDatum(TL_DATUM);
        d.drawFastHLine(ox + 4, oy + 18, ow - 8, COL_BORDER);

        char items[14][34];
        int total = ui_menu_tab_item_count(tab);
        if (tab == 0) {
            // GEN: General / Memory / Display / Audio / Help
            snprintf(items[0], 34, "Band     : %s", kBandPresets[g_app.cfg.band_idx].name);
            snprintf(items[1], 34, "Mode     : %s", mode_short_label(g_app.cfg.mode));
            snprintf(items[2], 34, "Memory Channels (M1-M8)");
            snprintf(items[3], 34, "WF Color : %s", wf_palette_name(g_app.cfg.wf_palette));
            snprintf(items[4], 34, "WF Contr : %s (G:%u)", wf_contrast_name(g_app.cfg.wf_contrast), (unsigned)g_app.cfg.wf_gain);
            snprintf(items[5], 34, "Bright   : %u%%", (unsigned)g_app.cfg.disp_brightness);
            if (g_app.cfg.auto_dim_sec > 0) snprintf(items[6], 34, "Auto-Dim : %us Idle", (unsigned)g_app.cfg.auto_dim_sec);
            else                            snprintf(items[6], 34, "Auto-Dim : OFF");
            snprintf(items[7], 34, "RX Audio : %s (Spk/3.5mm)", g_app.cfg.rx_audio_mon ? "ON" : "OFF");
            snprintf(items[8], 34, "Spk Vol  : %u%% (RX/Prac)", (unsigned)((g_app.cfg.spk_volume * 100U + 127U) / 255U));
            snprintf(items[9], 34, "AlertBeep: %s (CQ/73)", g_app.cfg.alert_beep ? "ON" : "OFF");
            snprintf(items[10], 34, "Keybindings Help");
        } else if (tab == 1) {
            // FTx: FT8 / FT4 / WSPR
            const char* mod_s = ft8_engine_cq_mod_str(g_app.cfg.cq_modifier);
            snprintf(items[0], 34, "CQ Type  : CQ %s", mod_s[0] ? mod_s : "(Std)");
            snprintf(items[1], 34, "FTx Slot : %s", g_app.cfg.ft8_tx_even ? "EVEN" : "ODD");
            snprintf(items[2], 34, "Hold TX  : %s", g_app.cfg.ft8_hold_tx ? "ON (Split)" : "OFF (Follow)");
            if (g_app.cfg.ft8_retry_max > 0) snprintf(items[3], 34, "Auto-Rtry: %u Cycles", (unsigned)g_app.cfg.ft8_retry_max);
            else                             snprintf(items[3], 34, "Auto-Rtry: OFF (Inf)");
            snprintf(items[4], 34, "Auto QSO : %s", g_app.cfg.ft8_auto_seq ? "ON" : "OFF");
            snprintf(items[5], 34, "RX Filter: %s (ALL/CQ/NEW)", ft8_filter_name(g_app.cfg.ft8_filter));
            snprintf(items[6], 34, "Auto-DT Clock Sync");
            snprintf(items[7], 34, "WSPR Hop : %s", wspr_engine_hop_label(g_app.cfg.wspr_hop_mode));
        } else if (tab == 2) {
            // CW: Morse Keyer / Views / Squelch / Macros
            snprintf(items[0], 34, "CW Macros (1-4)");
            snprintf(items[1], 34, "Log CW QSO (-> SD ADIF)");
            snprintf(items[2], 34, "CW View  : %s", cw_view_name(g_app.cfg.cw_view));
            snprintf(items[3], 34, "CW Squelch: %s", cw_squelch_name(g_app.cfg.cw_squelch));
            snprintf(items[4], 34, "CW Speed : %u WPM", (unsigned)g_app.cfg.cw_wpm);
            snprintf(items[5], 34, "CW Pitch : %u Hz", (unsigned)g_app.cfg.cw_pitch_hz);
        } else if (tab == 3) {
            // SSB: Voice Keyer, Log, Memory & Dedicated Voice RX/TX Settings
            static const char* kStepLbl[5] = { "100Hz", "500Hz", "1kHz", "5kHz", "10kHz" };
            static const char* kLpfLbl[3]  = { "1.8k LPF", "2.4k LPF", "2.8k LPF" };
            static const char* kCmpLbl[3]  = { "OFF", "Norm (3:1)", "DX (6:1)" };
            uint8_t sidx = (g_app.cfg.ssb_step_idx <= 4) ? g_app.cfg.ssb_step_idx : 2;
            uint8_t lidx = (g_app.cfg.ssb_lpf_mode <= 2) ? g_app.cfg.ssb_lpf_mode : 1;
            uint8_t cidx = (g_app.cfg.ssb_tx_comp <= 2) ? g_app.cfg.ssb_tx_comp : 1;
            snprintf(items[0], 34, "Voice Keyer (CQ1/CQ2/Test)");
            snprintf(items[1], 34, "Log SSB QSO (-> SD ADIF)");
            snprintf(items[2], 34, "Memory Channels (M1-M8)");
            snprintf(items[3], 34, "Sideband : %s", g_app.ssb_usb ? "USB (MD2)" : "LSB (MD1)");
            snprintf(items[4], 34, "Tune Step: %s", kStepLbl[sidx]);
            snprintf(items[5], 34, "RX Filter: %s", kLpfLbl[lidx]);
            snprintf(items[6], 34, "Mic Gain : %u%%", (unsigned)g_app.cfg.ssb_mic_gain);
            snprintf(items[7], 34, "TX Comp  : %s", kCmpLbl[cidx]);
            snprintf(items[8], 34, "TX EQ    : %s", g_app.cfg.ssb_tx_eq ? "DX (+4.5dB)" : "Flat");
            snprintf(items[9], 34, "TX Gate  : %s", g_app.cfg.ssb_tx_gate ? "Adapt ON" : "OFF");
        } else {
            // STA: Station / POTA-SOTA / GPS Source / Clock / Protection / Log / Stats / SD Restore / USB Diag
            char dstr[10] = {};
            bool has_dt = time_sync_format_date(dstr, sizeof(dstr));
            static const char* kSigNames[3] = { "OFF", "POTA", "SOTA" };
            uint8_t sm = (g_app.cfg.sig_mode <= 2) ? g_app.cfg.sig_mode : 0;
            snprintf(items[0], 34, "Callsign : %s", g_app.cfg.callsign);
            snprintf(items[1], 34, "Grid     : %s", g_app.cfg.grid);
            snprintf(items[2], 34, "Act Mode : %s (ADIF SIG)", kSigNames[sm]);
            snprintf(items[3], 34, "My Ref   : %s", g_app.cfg.sig_ref[0] ? g_app.cfg.sig_ref : "(None)");
            snprintf(items[4], 34, "GPS Src  : %s", cap_gps_source_label(g_app.cfg.gps_source));
            snprintf(items[5], 34, "Sync GPS Time & Date");
            snprintf(items[6], 34, "Set UTC Time Manually");
            snprintf(items[7], 34, "UTC Date : %s%s",
                     has_dt ? dstr : (g_app.cfg.qso_date[0] ? g_app.cfg.qso_date : "Not Set"),
                     g_app.time_from_cap ? " CAP" : (g_app.date_from_qmx ? " GPS" : (g_app.date_synced ? " OK" : "")));
            if (g_app.cfg.swr_limit_x100 > 0) {
                snprintf(items[8], 34, "SWR Guard: %u.%02u:1",
                         (unsigned)(g_app.cfg.swr_limit_x100 / 100),
                         (unsigned)(g_app.cfg.swr_limit_x100 % 100));
            } else {
                snprintf(items[8], 34, "SWR Guard: OFF");
            }
            snprintf(items[9],  34, "View QSO Log (%lu)", (unsigned long)g_app.qso_logged_count);
            snprintf(items[10], 34, "QSO Stats (Band/Mode)");
            snprintf(items[11], 34, "SD Restore (Backup)");
            snprintf(items[12], 34, "USB Host Diagnostics");
        }

        int cur = g_app.menu_cursor;
        if (cur < 0) cur = 0;
        if (cur >= total) cur = total - 1;
        g_app.menu_cursor = cur;

        int top = (cur >= 5) ? (cur - 4) : 0;
        for (int i = 0; i < 5 && (top + i) < total; ++i) {
            int idx = top + i;
            int y = oy + 21 + i * 12;
            bool sel = (idx == cur);
            if (sel) d.fillRect(ox + 4, y - 1, ow - 8, 11, COL_SEL_BG);
            d.setTextColor(sel ? COL_YELLOW : COL_TEXT, sel ? COL_SEL_BG : 0x0861);
            d.drawString(items[idx], ox + 10, y + 1);
        }

        d.drawFastHLine(ox + 4, oy + 84, ow - 8, COL_BORDER);
        d.setTextColor(COL_DIM, 0x0861);
        d.drawString("[1-5/,//]Tab [;/.]Up/Dn [ENT]", ox + 12, oy + 87);
    }
    else if (g_app.overlay == UiOverlay::SELECT_BAND) {
        d.setTextColor(COL_CYAN, 0x0861);
        d.drawString("SELECT BAND (QMX+ 160m-6m)", ox + 8, oy + 5);
        d.drawFastHLine(ox + 4, oy + 15, ow - 8, COL_BORDER);

        int cur = g_app.menu_cursor;
        if (cur < 0) cur = 0;
        if (cur >= (int)kNumBands) cur = (int)kNumBands - 1;
        g_app.menu_cursor = cur;

        int top = (cur >= 6) ? (cur - 5) : 0;
        for (int i = 0; i < 6 && (top + i) < (int)kNumBands; ++i) {
            int idx = top + i;
            int y = oy + 20 + i * 13;
            bool sel = (idx == cur);
            if (sel) d.fillRect(ox + 4, y - 1, ow - 8, 12, COL_SEL_BG);
            char row[38];
            uint32_t f = (g_app.cfg.mode == OpMode::FT8)  ? kBandPresets[idx].ft8_hz :
                         (g_app.cfg.mode == OpMode::FT4)  ? kBandPresets[idx].ft4_hz :
                         (g_app.cfg.mode == OpMode::WSPR) ? kBandPresets[idx].wspr_hz :
                         (g_app.cfg.mode == OpMode::SSB)  ? kBandPresets[idx].ssb_hz :
                                                            kBandPresets[idx].cw_hz;
            snprintf(row, sizeof(row), "%-4s  %2lu.%04lu MHz (%s)",
                     kBandPresets[idx].name,
                     (unsigned long)(f / 1000000UL),
                     (unsigned long)((f % 1000000UL) / 100UL),
                     mode_short_label(g_app.cfg.mode));
            d.setTextColor(sel ? COL_YELLOW : COL_TEXT, sel ? COL_SEL_BG : 0x0861);
            d.drawString(row, ox + 10, y + 1);
        }
    }
    else if (g_app.overlay == UiOverlay::EDIT_CALLSIGN ||
             g_app.overlay == UiOverlay::EDIT_GRID ||
             g_app.overlay == UiOverlay::EDIT_TIME ||
             g_app.overlay == UiOverlay::EDIT_DATE ||
             g_app.overlay == UiOverlay::EDIT_SIG_REF ||
             g_app.overlay == UiOverlay::PROMPT_QSO_DATE) {
        const char* title = (g_app.overlay == UiOverlay::EDIT_CALLSIGN)   ? "EDIT CALLSIGN (e.g. TA1ABC)" :
                            (g_app.overlay == UiOverlay::EDIT_GRID)       ? "EDIT GRID SQUARE (4 chars)" :
                            (g_app.overlay == UiOverlay::EDIT_TIME)       ? "SET UTC TIME (HHMMSS)" :
                            (g_app.overlay == UiOverlay::EDIT_DATE)       ? "SET UTC DATE (YYYYMMDD)" :
                            (g_app.overlay == UiOverlay::EDIT_SIG_REF)    ? "MY POTA/SOTA REF (e.g. TR-0042)" :
                                                                            "QSO DATE (YYYYMMDD) -> ADIF";
        d.setTextColor(g_app.overlay == UiOverlay::PROMPT_QSO_DATE ? COL_YELLOW : COL_CYAN, 0x0861);
        d.drawString(title, ox + 8, oy + 6);
        d.drawFastHLine(ox + 4, oy + 17, ow - 8, COL_BORDER);

        if (g_app.overlay == UiOverlay::PROMPT_QSO_DATE && g_app.pending_qso.valid) {
            char qinfo[38];
            snprintf(qinfo, sizeof(qinfo), "Log: %s (%s) %.4sZ",
                     g_app.pending_qso.dx_call, g_app.pending_qso.mode_str, g_app.pending_qso.time_on);
            d.setTextColor(COL_GREEN, 0x0861);
            d.drawString(qinfo, ox + 10, oy + 21);
        }

        int box_y = (g_app.overlay == UiOverlay::PROMPT_QSO_DATE) ? (oy + 35) : (oy + 34);
        d.fillRect(ox + 16, box_y, ow - 32, 22, COL_BG);
        d.drawRect(ox + 16, box_y, ow - 32, 22, COL_YELLOW);
        d.setTextSize(2);
        d.setTextColor(COL_YELLOW, COL_BG);
        char show[28];
        snprintf(show, sizeof(show), "%s_", g_app.edit_buf);
        d.drawString(show, ox + 22, box_y + 4);

        d.setTextSize(1);
        d.setTextColor(COL_DIM, 0x0861);
        if (g_app.overlay == UiOverlay::PROMPT_QSO_DATE) {
            d.drawString("[ENT] Save ADIF   [`] Skip Date", ox + 14, oy + 78);
        } else {
            d.drawString("[Enter] Save   [Esc/`] Cancel", ox + 22, oy + 78);
        }
    }
    else if (g_app.overlay == UiOverlay::CW_LOG_QSO) {
        d.setTextColor(COL_CYAN, 0x0861);
        d.drawString(g_app.qso_log_is_ssb ? "LOG SSB QSO -> /Mini-QMX-ADV"
                                          : "LOG CW QSO  -> /Mini-QMX-ADV", ox + 8, oy + 5);
        d.drawFastHLine(ox + 4, oy + 15, ow - 8, COL_BORDER);

        const char* labels[3] = { "DX Call :", "RST Snt :", "RST Rcv :" };
        const char* vals[3]   = { g_app.cw_log_call, g_app.cw_log_rst_s, g_app.cw_log_rst_r };
        for (int i = 0; i < 3; ++i) {
            int y = oy + 22 + i * 18;
            bool act = (g_app.cw_log_field == i);
            d.setTextColor(act ? COL_YELLOW : COL_TEXT, 0x0861);
            d.drawString(labels[i], ox + 10, y + 2);
            d.fillRect(ox + 72, y, 134, 14, COL_BG);
            d.drawRect(ox + 72, y, 134, 14, act ? COL_YELLOW : COL_BORDER);
            char vbuf[16];
            snprintf(vbuf, sizeof(vbuf), "%s%s", vals[i], act ? "_" : "");
            d.setTextColor(act ? COL_YELLOW : COL_GREEN, COL_BG);
            d.drawString(vbuf, ox + 76, y + 3);
        }
        d.setTextColor(COL_DIM, 0x0861);
        d.drawString("[TAB] Next  [ENT] Save  [`] Esc", ox + 16, oy + 83);
    }
    else if (g_app.overlay == UiOverlay::VOICE_KEYER) {
        d.setTextColor(COL_CYAN, 0x0861);
        d.drawString("SSB VOICE KEYER (/Mini-QMX-ADV)", ox + 8, oy + 5);
        d.drawFastHLine(ox + 4, oy + 15, ow - 8, COL_BORDER);

        int cur = g_app.menu_cursor;
        if (cur < 0) cur = 0;
        if (cur > 2) cur = 2;
        g_app.menu_cursor = cur;

        float d1 = ssb_vk_get_duration_sec(0);
        float d2 = ssb_vk_get_duration_sec(1);
        char rows[3][36];
        if (d1 > 0.05f) snprintf(rows[0], 36, "1: CQ1 (%.1fs) [ENT:TX P:Prev]", d1);
        else            snprintf(rows[0], 36, "1: CQ1 (Empty) [R:Record]");
        if (d2 > 0.05f) snprintf(rows[1], 36, "2: CQ2 (%.1fs) [ENT:TX P:Prev]", d2);
        else            snprintf(rows[1], 36, "2: CQ2 (Empty) [R:Record]");
        snprintf(rows[2], 36, "3: Mic DSP Test (5s -> Spk)");

        for (int i = 0; i < 3; ++i) {
            int y = oy + 21 + i * 16;
            bool sel = (i == cur);
            if (sel) d.fillRect(ox + 4, y - 2, ow - 8, 14, COL_SEL_BG);
            d.setTextColor(sel ? COL_YELLOW : COL_GREEN, sel ? COL_SEL_BG : 0x0861);
            d.drawString(rows[i], ox + 8, y);
        }

        uint8_t vk = g_app.ssb_vk_state;
        if (vk != 0) {
            const char* st_txt = (vk == 1) ? "REC CQ1 (NO RF) - SPC Stop" :
                                 (vk == 2) ? "REC CQ2 (NO RF) - SPC Stop" :
                                 (vk == 3) ? "TX CQ1 ACTIVE - SPC Stop" :
                                 (vk == 4) ? "TX CQ2 ACTIVE - SPC Stop" :
                                 (vk == 5) ? "MIC TEST: SPEAK NOW (5s)..." :
                                 (vk == 6) ? "PLAYING BACK MIC DSP TEST..." :
                                 (vk == 7) ? "PREVIEW CQ1 (NO RF) - SPC Stop" :
                                             "PREVIEW CQ2 (NO RF) - SPC Stop";
            d.fillRect(ox + 4, oy + 69, ow - 8, 12, (vk == 3 || vk == 4) ? 0x6000 : 0x0320);
            d.setTextColor(TFT_WHITE, (vk == 3 || vk == 4) ? 0x6000 : 0x0320);
            d.drawString(st_txt, ox + 10, oy + 71);
        } else {
            d.setTextColor(COL_DIM, 0x0861);
            d.drawString("SD 12kHz DSP PCM (No RF on Prev/Rec)", ox + 6, oy + 71);
        }
        d.drawFastHLine(ox + 4, oy + 84, ow - 8, COL_BORDER);
        d.setTextColor(COL_DIM, 0x0861);
        d.drawString("[ENT]TX/Tst [P]Prev [R]Rec [DEL]", ox + 6, oy + 87);
    }
    else if (g_app.overlay == UiOverlay::MEM_CHANNELS) {
        d.setTextColor(COL_CYAN, 0x0861);
        d.drawString("MEMORY CHANNELS (M1 - M8)", ox + 8, oy + 5);
        d.drawFastHLine(ox + 4, oy + 15, ow - 8, COL_BORDER);

        int cur = g_app.menu_cursor;
        if (cur < 0) cur = 0;
        if (cur >= NUM_MEM_CHANNELS) cur = NUM_MEM_CHANNELS - 1;
        g_app.menu_cursor = cur;

        int top = (cur >= 5) ? (cur - 4) : 0;
        for (int i = 0; i < 5 && (top + i) < NUM_MEM_CHANNELS; ++i) {
            int idx = top + i;
            int y = oy + 19 + i * 13;
            bool sel = (idx == cur);
            if (sel) d.fillRect(ox + 4, y - 1, ow - 8, 12, COL_SEL_BG);
            const MemChannel& mc = g_app.cfg.mem[idx];
            char row[38];
            if (mc.valid) {
                OpMode mm = (mc.mode <= (uint8_t)OpMode::SSB) ? (OpMode)mc.mode : OpMode::FT8;
                const char* ml = (mm == OpMode::SSB) ? (mc.ssb_usb ? "USB" : "LSB") : mode_short_label(mm);
                snprintf(row, sizeof(row), "M%d: %2lu.%04lu MHz  %-4s",
                         idx + 1,
                         (unsigned long)(mc.freq_hz / 1000000UL),
                         (unsigned long)((mc.freq_hz % 1000000UL) / 100UL),
                         ml);
            } else {
                snprintf(row, sizeof(row), "M%d: --- (Empty)", idx + 1);
            }
            d.setTextColor(sel ? COL_YELLOW : (mc.valid ? COL_GREEN : COL_DIM),
                           sel ? COL_SEL_BG : 0x0861);
            d.drawString(row, ox + 10, y + 1);
        }
        d.drawFastHLine(ox + 4, oy + 84, ow - 8, COL_BORDER);
        d.setTextColor(COL_DIM, 0x0861);
        d.drawString("[ENT]Load  [S]Save  [DEL]Clear", ox + 12, oy + 87);
    }
    else if (g_app.overlay == UiOverlay::VIEW_LOG) {
        char hdr[38];
        snprintf(hdr, sizeof(hdr), "ADIF LOG  (Total: %lu QSOs)", (unsigned long)s_log_total);
        d.setTextColor(COL_CYAN, 0x0861);
        d.drawString(hdr, ox + 8, oy + 5);
        d.drawFastHLine(ox + 4, oy + 15, ow - 8, COL_BORDER);

        if (!g_app.sd_mounted) {
            d.setTextColor(COL_YELLOW, 0x0861);
            d.drawString("No MicroSD card mounted!", ox + 36, oy + 44);
        } else if (s_log_count == 0) {
            d.setTextColor(COL_DIM, 0x0861);
            d.drawString("No QSOs in /qmx_log.adi yet.", ox + 24, oy + 44);
        } else {
            int cur = g_app.menu_cursor;
            if (cur < 0) cur = 0;
            if (cur >= s_log_count) cur = s_log_count - 1;
            g_app.menu_cursor = cur;

            int top = (cur >= 5) ? (cur - 4) : 0;
            for (int i = 0; i < 5 && (top + i) < s_log_count; ++i) {
                int idx = top + i;
                int y = oy + 19 + i * 13;
                bool sel = (idx == cur);
                bool del_arm = (sel && g_app.log_del_confirm == cur);
                uint16_t row_bg = del_arm ? 0x6000 : (sel ? COL_SEL_BG : 0x0861);
                if (sel) d.fillRect(ox + 4, y - 1, ow - 8, 12, row_bg);
                const auto& e = s_log_entries[idx];
                char row[40];
                if (strlen(e.qso_date) == 8) {
                    snprintf(row, sizeof(row), "%-7s %-3s %-6s %.2s/%.2s %.4s",
                             e.call, e.mode, e.freq_mhz, e.qso_date + 4, e.qso_date + 6, e.time_on);
                } else {
                    snprintf(row, sizeof(row), "%-8s %-3s %-6s %s %.4s",
                             e.call, e.mode, e.freq_mhz, e.rst_sent, e.time_on);
                }
                d.setTextColor(del_arm ? TFT_WHITE : (sel ? COL_YELLOW : COL_GREEN), row_bg);
                d.drawString(row, ox + 6, y + 1);
            }

            d.drawFastHLine(ox + 4, oy + 84, ow - 8, COL_BORDER);
            if (g_app.log_del_confirm == cur) {
                char cf[38];
                snprintf(cf, sizeof(cf), "DEL %s? [DEL]Yes [;/.]No", s_log_entries[cur].call);
                d.fillRect(ox + 4, oy + 85, ow - 8, 12, 0x6000);
                d.setTextColor(COL_YELLOW, 0x6000);
                d.drawString(cf, ox + 8, oy + 87);
            } else {
                d.setTextColor(COL_DIM, 0x0861);
                d.drawString("[DEL] Delete QSO   [ENT/`] Close", ox + 12, oy + 87);
            }
        }
    }
    else if (g_app.overlay == UiOverlay::QSO_STATS) {
        char hdr[38];
        snprintf(hdr, sizeof(hdr), "QSO STATS   Total: %lu", (unsigned long)s_qso_stats.total);
        d.setTextColor(COL_CYAN, 0x0861);
        d.drawString(hdr, ox + 8, oy + 5);
        d.drawFastHLine(ox + 4, oy + 15, ow - 8, COL_BORDER);

        if (!g_app.sd_mounted) {
            d.setTextColor(COL_ORANGE, 0x0861);
            d.drawString("No MicroSD card mounted.", ox + 28, oy + 42);
        } else if (s_qso_stats.total == 0) {
            d.setTextColor(COL_DIM, 0x0861);
            d.drawString("No QSOs logged in /qmx_log.adi", ox + 16, oy + 42);
        } else {
            char mline[40];
            snprintf(mline, sizeof(mline), "FT8:%lu FT4:%lu CW:%lu SSB:%lu",
                     (unsigned long)s_qso_stats.ft8, (unsigned long)s_qso_stats.ft4,
                     (unsigned long)s_qso_stats.cw,  (unsigned long)s_qso_stats.ssb);
            d.setTextColor(COL_YELLOW, 0x0861);
            d.drawString(mline, ox + 8, oy + 20);
            d.drawFastHLine(ox + 4, oy + 31, ow - 8, COL_BORDER);

            // Up to 9 active bands arranged in a crisp 3x3 grid
            int shown = 0;
            for (size_t b = 0; b < kNumBands && shown < 9; ++b) {
                if (s_qso_stats.band_counts[b] == 0) continue;
                int col = shown % 3;
                int row = shown / 3;
                char cell[16];
                snprintf(cell, sizeof(cell), "%-4s:%u", kBandPresets[b].name, (unsigned)s_qso_stats.band_counts[b]);
                d.setTextColor(COL_GREEN, 0x0861);
                d.drawString(cell, ox + 10 + col * 68, oy + 36 + row * 15);
                shown++;
            }
        }
        d.drawFastHLine(ox + 4, oy + 84, ow - 8, COL_BORDER);
        d.setTextColor(COL_DIM, 0x0861);
        d.drawString("[L] View Log    [ENT/`] Close", ox + 18, oy + 87);
    }
    else if (g_app.overlay == UiOverlay::CW_MACROS) {
        d.setTextColor(COL_CYAN, 0x0861);
        d.drawString("CW QUICK MACROS (Enter to TX)", ox + 8, oy + 5);
        d.drawFastHLine(ox + 4, oy + 15, ow - 8, COL_BORDER);
        int cur = g_app.menu_cursor;
        if (cur < 0) cur = 0;
        if (cur > 3) cur = 3;
        g_app.menu_cursor = cur;
        for (int i = 0; i < 4; ++i) {
            char mbuf[44];
            cw_engine_format_macro((uint8_t)i, mbuf, sizeof(mbuf));
            int y = oy + 22 + i * 16;
            bool sel = (i == cur);
            if (sel) d.fillRect(ox + 4, y - 2, ow - 8, 14, COL_SEL_BG);
            char row[48];
            snprintf(row, sizeof(row), "%d: %.29s", i + 1, mbuf);
            d.setTextColor(sel ? COL_YELLOW : COL_GREEN, sel ? COL_SEL_BG : 0x0861);
            d.drawString(row, ox + 8, y);
        }
    }
    else if (g_app.overlay == UiOverlay::USB_DIAG) {
        QmxUsbDiag dg;
        qmx_usb_get_diag(&dg);
        d.setTextColor(COL_CYAN, 0x0861);
        d.drawString("USB HOST DIAG  ([Esc/`] Close)", ox + 8, oy + 4);
        d.drawFastHLine(ox + 4, oy + 14, ow - 8, COL_BORDER);

        char l1[40], l2[40], l3[40], l4[40], l5[40], l6[40];
        snprintf(l1, sizeof(l1), "Host:%ld Cli:%ld Ev:%lu/%lu",
                 (long)dg.host_install_err, (long)dg.client_reg_err,
                 (unsigned long)dg.new_dev_events, (unsigned long)dg.dev_gone_events);
        snprintf(l2, sizeof(l2), "Dev:%04X:%04X CfgLen:%uB",
                 (unsigned)dg.vid, (unsigned)dg.pid, (unsigned)dg.cfg_total_len);
        snprintf(l3, sizeof(l3), "CDC:%s I:%d/%d EP:%02X/%02X E:%ld",
                 dg.cat_ready ? "OK" : "--", (int)dg.cdc_ctrl_intf, (int)dg.cdc_data_intf,
                 (unsigned)dg.cdc_in_ep, (unsigned)dg.cdc_out_ep, (long)dg.cdc_claim_err);
        snprintf(l4, sizeof(l4), "UAC:%s/%s I:%d A:%d E:%02X/%02X",
                 dg.uac_streaming ? "IN" : "--",
                 dg.uac_out_ready ? "OT" : "--",
                 (int)dg.uac_intf, (int)dg.uac_alt,
                 (unsigned)dg.uac_in_ep, (unsigned)dg.uac_out_ep);
        snprintf(l5, sizeof(l5), "Aud:%luHz %ub %uch Pk:%lu/%lu",
                 (unsigned long)dg.uac_samplerate, (unsigned)dg.uac_bitres,
                 (unsigned)dg.uac_channels, (unsigned long)dg.uac_pkts_ok,
                 (unsigned long)dg.uac_pkts_err);
        snprintf(l6, sizeof(l6), "CAT:%lu/%lu %uK/%uK",
                 (unsigned long)dg.cat_rx_bytes, (unsigned long)dg.cat_tx_bytes,
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024),
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) / 1024));

        d.setTextColor(dg.host_install_err == 0 ? COL_GREEN : COL_RED, 0x0861);
        d.drawString(l1, ox + 6, oy + 18);
        d.setTextColor(dg.connected ? COL_YELLOW : COL_DIM, 0x0861);
        d.drawString(l2, ox + 6, oy + 31);
        d.setTextColor(dg.cat_ready ? COL_GREEN : COL_TEXT, 0x0861);
        d.drawString(l3, ox + 6, oy + 44);
        d.setTextColor(dg.uac_streaming ? COL_GREEN : COL_TEXT, 0x0861);
        d.drawString(l4, ox + 6, oy + 57);
        d.setTextColor(COL_CYAN, 0x0861);
        d.drawString(l5, ox + 6, oy + 70);
        d.setTextColor(COL_TEXT, 0x0861);
        d.drawString(l6, ox + 6, oy + 83);
    }
    else if (g_app.overlay == UiOverlay::HELP) {
        d.setTextColor(COL_CYAN, 0x0861);
        d.drawString("KEYBINDINGS  ([Esc/`] Close)", ox + 8, oy + 4);
        d.drawFastHLine(ox + 4, oy + 14, ow - 8, COL_BORDER);
        d.setTextColor(COL_TEXT, 0x0861);
        d.drawString("TAB:Mode `:Menu/Stop BtnA:GPS", ox + 6, oy + 17);
        d.setTextColor(COL_CYAN, 0x0861);
        d.drawString("All(CW:Fn+): X:Cl B:Bn G:GP V:Au", ox + 6, oy + 27);
        d.drawString("All(CW:Fn+): L:Lg W:WF -/=:Gn H", ox + 6, oy + 37);
        d.setTextColor(COL_TEXT, 0x0861);
        d.drawString("FTx: T:CQ ENT:Rep E:Ev Q:Mod", ox + 6, oy + 47);
        d.drawString("FTx: N:Flt F:Clr K:Mtch A:DT", ox + 6, oy + 57);
        d.drawString("CW : Fn+ C:Vw T:ZB R:Rec S:Sq", ox + 6, oy + 67);
        d.drawString("WSPR: T:Arm P:dBm O:Hop F:Clr", ox + 6, oy + 77);
        d.setTextColor(COL_GREEN, 0x0861);
        d.drawString("SSB: SPC:PTT 1/2:CQ K:VK Q:Log", ox + 6, oy + 87);
    }
}

static void draw_overlay() {
    const int ox = 10, oy = 18, ow = 220, oh = 100;

    if (!s_ov_spr_active) {
        s_ov_spr.setColorDepth(8);
        s_ov_spr_active = (s_ov_spr.createSprite(ow, oh) != nullptr);
    }

    if (s_ov_spr_active) {
        s_ov_spr.fillSprite(COL_BG);
        draw_overlay_contents(s_ov_spr, 0, 0, ow, oh);
        s_ov_spr.pushSprite(ox, oy);
    } else {
        M5Cardputer.Display.startWrite();
        draw_overlay_contents(M5Cardputer.Display, ox, oy, ow, oh);
        M5Cardputer.Display.endWrite();
    }
}

} // namespace

void ui_init() {
    build_waterfall_lut(g_app.cfg.wf_palette);

    M5Cardputer.Display.setRotation(1);
    M5Cardputer.Display.fillScreen(COL_BG);
    ui_apply_brightness();

    s_wf_pixels = (uint8_t*)calloc((size_t)SCREEN_W * (size_t)UI_WF_ROWS, sizeof(uint8_t));

    s_bar_spr.setColorDepth(8);
    s_wf_spr.setColorDepth(16);
    s_dec_spr.setColorDepth(8);

    bool ok1 = s_bar_spr.createSprite(SCREEN_W, UI_TOP_H);
    bool ok2 = s_wf_spr.createSprite(SCREEN_W, UI_WF_H);
    bool ok3 = s_dec_spr.createSprite(SCREEN_W, UI_DEC_H);
    s_sprites_ok = (ok1 && ok2 && ok3 && s_wf_pixels != nullptr);
}

void ui_clear_waterfall() {
    if (s_wf_pixels) {
        memset(s_wf_pixels, 0, (size_t)SCREEN_W * (size_t)UI_WF_ROWS * sizeof(uint8_t));
    }
}

void ui_refresh_log_cache() {
    s_log_count = storage_load_recent_qsos(s_log_entries, kLogViewMax, &s_log_total);
    g_app.qso_logged_count = s_log_total;
}

void ui_refresh_stats_cache() {
    storage_compute_qso_stats(&s_qso_stats);
    if (s_qso_stats.total > 0) {
        g_app.qso_logged_count = s_qso_stats.total;
    }
}

void ui_apply_brightness() {
    if (g_app.disp_dimmed) {
        M5Cardputer.Display.setBrightness(18);
        return;
    }
    uint8_t pct = g_app.cfg.disp_brightness;
    if (pct < 25)  pct = 25;
    if (pct > 100) pct = 100;
    uint8_t lvl = (uint8_t)((pct * 255U + 50U) / 100U);
    M5Cardputer.Display.setBrightness(lvl);
}

int ui_menu_tab_item_count(uint8_t tab) {
    switch ((tab < 5U) ? tab : 0U) {
        case 0:  return 11; // GEN
        case 1:  return 8;  // FTx
        case 2:  return 6;  // CW
        case 3:  return 10; // SSB
        default: return 13; // STA
    }
}

int ui_log_view_count() {
    return s_log_count;
}

void ui_render_frame() {
    if (!s_sprites_ok) return;

    draw_top_bar();
    if (g_app.overlay == UiOverlay::NONE) {
        if (s_ov_spr_active) {
            s_ov_spr.deleteSprite();
            s_ov_spr_active = false;
        }
        s_last_overlay = UiOverlay::NONE;

        draw_waterfall();
        if (is_ftx_mode(g_app.cfg.mode)) {
            draw_decoder_ftx();
        } else if (g_app.cfg.mode == OpMode::WSPR) {
            draw_decoder_wspr();
        } else if (g_app.cfg.mode == OpMode::SSB) {
            draw_decoder_ssb();
        } else {
            draw_decoder_cw();
        }
    } else {
        uint8_t dummy[SCREEN_W];
        while (audio_dsp_pop_waterfall_row(dummy)) {}

        // Live refresh USB_DIAG (4 Hz) or VOICE_KEYER while recording/playing
        static uint32_t s_last_diag_ms = 0;
        bool live_tick = ((g_app.overlay == UiOverlay::USB_DIAG ||
                           (g_app.overlay == UiOverlay::VOICE_KEYER && g_app.ssb_vk_state != 0)) &&
                          (millis() - s_last_diag_ms) >= 250);
        if (live_tick) s_last_diag_ms = millis();

        if (g_app.overlay != s_last_overlay || g_app.ui_dirty || live_tick) {
            s_last_overlay = g_app.overlay;
            g_app.ui_dirty = false;
            draw_overlay();
        }
    }
    draw_bottom_bar();
}
