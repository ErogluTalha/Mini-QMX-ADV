#include <Arduino.h>
#include <M5Cardputer.h>
#include <esp_heap_caps.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

#include "config.h"
#include "app_state.h"
#include "storage.h"
#include "time_sync.h"
#include "qmx_usb_host.h"
#include "qmx_cat.h"
#include "audio_dsp.h"
#include "cw_engine.h"
#include "ft8_engine.h"
#include "wspr_engine.h"
#include "ssb_tx_engine.h"
#include "cap_gps.h"
#include "ui_display.h"

AppState g_app = {};

void app_set_toast(const char* msg, uint32_t duration_ms) {
    if (!msg) return;
    app_state_lock();
    strncpy(g_app.sync_status, msg, sizeof(g_app.sync_status) - 1);
    g_app.sync_status[sizeof(g_app.sync_status) - 1] = '\0';
    g_app.status_expire_ms = millis() + duration_ms;
    g_app.ui_dirty = true;
    app_state_unlock();
}

namespace {

static uint32_t get_band_freq(uint8_t b, OpMode mode) {
    if (b >= kNumBands) b = kDefaultBandIdx;
    switch (mode) {
        case OpMode::FT8:  return kBandPresets[b].ft8_hz;
        case OpMode::FT4:  return kBandPresets[b].ft4_hz;
        case OpMode::CW:   return kBandPresets[b].cw_hz;
        case OpMode::WSPR: return kBandPresets[b].wspr_hz;
        case OpMode::SSB:  return kBandPresets[b].ssb_hz;
    }
    return kBandPresets[b].ft8_hz;
}

static void apply_band_and_mode(bool send_cat) {
    app_state_lock();
    uint8_t b    = g_app.cfg.band_idx;
    OpMode  mode = g_app.cfg.mode;
    uint32_t f   = get_band_freq(b, mode);
    g_app.radio_freq_hz = f;
    g_app.ui_dirty = true;
    app_state_unlock();

    ui_clear_waterfall();
    // Always clear previous FT8/FT4 message list on mode or band change so FT8 & FT4 never mix!
    ft8_engine_clear_messages();
    if (!is_ftx_mode(mode)) {
        ft8_engine_stop_tx();
    } else {
        ft8_engine_stop_tx();
        ft8_engine_reconfigure_protocol(mode);
    }
    if (mode != OpMode::WSPR) {
        wspr_engine_stop_tx();
    }
    ssb_tx_engine_stop();
    if (mode == OpMode::CW) {
        cw_engine_reset();
    } else {
        cw_engine_stop_practice();
    }
    if (mode == OpMode::SSB) {
        g_app.ssb_usb = qmx_cat_default_ssb_is_usb(f);
        audio_dsp_set_ssb_lpf(g_app.cfg.ssb_lpf_mode);
    }

    if (send_cat && qmx_usb_is_cat_ready()) {
        qmx_cat_set_mode(mode);
        delay(20);
        qmx_cat_set_freq(f);
        if (mode == OpMode::CW) {
            delay(20);
            qmx_cat_set_cw_wpm(g_app.cfg.cw_wpm);
        }
    }
    storage_save_config(&g_app.cfg);
}

static void cycle_mode() {
    app_state_lock();
    uint8_t next = ((uint8_t)g_app.cfg.mode + 1U) % 5U;
    g_app.cfg.mode = (OpMode)next;
    OpMode m = g_app.cfg.mode;
    app_state_unlock();

    apply_band_and_mode(true);
    const char* msg = (m == OpMode::FT8)  ? "Mode: FT8 (15s DIGI)" :
                      (m == OpMode::FT4)  ? "Mode: FT4 (7.5s DIGI)" :
                      (m == OpMode::CW)   ? "Mode: CW (Morse)" :
                      (m == OpMode::WSPR) ? "Mode: WSPR-2 Beacon" :
                                            "Mode: SSB (Mic PTT)";
    app_set_toast(msg, 1800);
}

static void open_edit_overlay(UiOverlay ov, const char* initial) {
    app_state_lock();
    g_app.overlay = ov;
    strncpy(g_app.edit_buf, initial, sizeof(g_app.edit_buf) - 1);
    g_app.edit_buf[sizeof(g_app.edit_buf) - 1] = '\0';
    g_app.edit_len = (uint8_t)strlen(g_app.edit_buf);
    g_app.ui_dirty = true;
    app_state_unlock();
}

static void open_qso_log_overlay(bool is_ssb) {
    app_state_lock();
    g_app.cw_log_call[0] = '\0';
    strcpy(g_app.cw_log_rst_s, is_ssb ? "59" : "599");
    strcpy(g_app.cw_log_rst_r, is_ssb ? "59" : "599");
    g_app.cw_log_field   = 0;
    g_app.qso_log_is_ssb = is_ssb;
    g_app.overlay        = UiOverlay::CW_LOG_QSO;
    g_app.ui_dirty       = true;
    app_state_unlock();
}

static void sync_gps_now() {
    if (!cap_gps_force_sync_toast()) {
        qmx_cat_sync_time_from_qmx();
    }
}

static void open_view_log_overlay() {
    ui_refresh_log_cache();
    app_state_lock();
    g_app.menu_cursor     = 0;
    g_app.log_del_confirm = -1;
    g_app.overlay         = UiOverlay::VIEW_LOG;
    g_app.ui_dirty        = true;
    app_state_unlock();
}

static void open_qso_stats_overlay() {
    ui_refresh_stats_cache();
    app_state_lock();
    g_app.overlay  = UiOverlay::QSO_STATS;
    g_app.ui_dirty = true;
    app_state_unlock();
}

static void cycle_ft8_filter() {
    g_app.cfg.ft8_filter   = (uint8_t)((g_app.cfg.ft8_filter + 1U) % 3U);
    g_app.ft8_selected_idx = 0;
    storage_request_save_config();
    static const char* kNames[3] = { "RX Filter: ALL Stations", "RX Filter: CQ Only", "RX Filter: NEW CQ Only" };
    app_set_toast(kNames[g_app.cfg.ft8_filter], 1800);
}

static void cycle_cw_view() {
    g_app.cfg.cw_view = (uint8_t)((g_app.cfg.cw_view + 1U) % 5U);
    storage_request_save_config();
    static const char* kNames[5] = {
        "CW View: Decode",
        "CW View: Zero-Beat",
        "CW View: Morse 1/3 (A-R)",
        "CW View: Morse 2/3 (S-Z,0-9)",
        "CW View: Morse 3/3 (Q-Codes)"
    };
    app_set_toast(kNames[g_app.cfg.cw_view], 1800);
}

static void cycle_cw_squelch() {
    g_app.cfg.cw_squelch = (uint8_t)((g_app.cfg.cw_squelch + 1U) % 3U);
    storage_request_save_config();
    static const char* kNames[3] = {
        "CW Squelch: Normal",
        "CW Squelch: Strict (Anti-QRN)",
        "CW Squelch: Sensitive (DX)"
    };
    app_set_toast(kNames[g_app.cfg.cw_squelch], 1800);
}

static void commit_edit_overlay() {
    UiOverlay ov = g_app.overlay;
    char buf[24];
    strncpy(buf, g_app.edit_buf, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';

    if (ov == UiOverlay::EDIT_CALLSIGN && strlen(buf) >= 3) {
        for (size_t i = 0; buf[i]; ++i) buf[i] = (char)toupper((unsigned char)buf[i]);
        app_state_lock();
        strncpy(g_app.cfg.callsign, buf, sizeof(g_app.cfg.callsign) - 1);
        g_app.cfg.callsign[sizeof(g_app.cfg.callsign) - 1] = '\0';
        app_state_unlock();
        storage_save_config(&g_app.cfg);
        ft8_engine_build_tx_message();
        app_set_toast("Callsign Saved!", 1800);
    } else if (ov == UiOverlay::EDIT_GRID && strlen(buf) >= 4) {
        buf[0] = (char)toupper((unsigned char)buf[0]);
        buf[1] = (char)toupper((unsigned char)buf[1]);
        buf[4] = '\0';
        app_state_lock();
        strncpy(g_app.cfg.grid, buf, sizeof(g_app.cfg.grid) - 1);
        g_app.cfg.grid[sizeof(g_app.cfg.grid) - 1] = '\0';
        app_state_unlock();
        storage_save_config(&g_app.cfg);
        ft8_engine_build_tx_message();
        app_set_toast("Grid Saved!", 1800);
    } else if (ov == UiOverlay::EDIT_TIME && strlen(buf) == 6) {
        int hh = (buf[0] - '0') * 10 + (buf[1] - '0');
        int mm = (buf[2] - '0') * 10 + (buf[3] - '0');
        int ss = (buf[4] - '0') * 10 + (buf[5] - '0');
        if (hh >= 0 && hh <= 23 && mm >= 0 && mm <= 59 && ss >= 0 && ss <= 59) {
            time_sync_set_utc(hh, mm, ss, 0, false);
            app_set_toast("Manual UTC Set!", 2000);
        } else {
            app_set_toast("Invalid HHMMSS!", 2000);
        }
    } else if (ov == UiOverlay::EDIT_SIG_REF) {
        for (size_t i = 0; buf[i]; ++i) buf[i] = (char)toupper((unsigned char)buf[i]);
        app_state_lock();
        strncpy(g_app.cfg.sig_ref, buf, sizeof(g_app.cfg.sig_ref) - 1);
        g_app.cfg.sig_ref[sizeof(g_app.cfg.sig_ref) - 1] = '\0';
        app_state_unlock();
        storage_save_config(&g_app.cfg);
        app_set_toast(g_app.cfg.sig_ref[0] ? "Act Ref Saved!" : "Act Ref Cleared", 1800);
    } else if (ov == UiOverlay::EDIT_DATE || ov == UiOverlay::PROMPT_QSO_DATE) {
        if (strlen(buf) == 8 && time_sync_set_date_str(buf, false)) {
            storage_save_config(&g_app.cfg);
            g_app.overlay  = UiOverlay::NONE;
            g_app.ui_dirty = true;
            if (ov == UiOverlay::PROMPT_QSO_DATE) {
                storage_flush_pending_qso(true);
            } else {
                char dt[28];
                snprintf(dt, sizeof(dt), "UTC Date: %s", buf);
                app_set_toast(dt, 2000);
            }
            return;
        } else {
            app_set_toast("Invalid YYYYMMDD!", 2000);
            return; // Keep overlay open so user can fix the typo
        }
    }
    g_app.overlay  = UiOverlay::NONE;
    g_app.ui_dirty = true;
}

static void toggle_rx_audio() {
    g_app.cfg.rx_audio_mon = !g_app.cfg.rx_audio_mon;
    if (!g_app.cfg.rx_audio_mon) {
        audio_dsp_stop_rx_monitor();
    }
    storage_request_save_config();
    app_set_toast(g_app.cfg.rx_audio_mon ? "RX Audio: ON (Spk/3.5mm)" : "RX Audio: OFF (Muted)", 1800);
}

static void cycle_wf_palette() {
    g_app.cfg.wf_palette = (uint8_t)((g_app.cfg.wf_palette + 1U) % 4U);
    storage_request_save_config();
    static const char* kNames[4] = { "WF: Classic (WSJT-X)", "WF: Mono (B&W)", "WF: Green (Phosphor)", "WF: Rainbow" };
    app_set_toast(kNames[g_app.cfg.wf_palette], 1800);
}

static void cycle_wf_contrast() {
    g_app.cfg.wf_contrast = (uint8_t)((g_app.cfg.wf_contrast + 1U) % 3U);
    storage_request_save_config();
    static const char* kNames[3] = { "WF Contrast: Normal", "WF Contrast: Sharp", "WF Contrast: Ultra" };
    app_set_toast(kNames[g_app.cfg.wf_contrast], 1800);
}

static void handle_menu_select() {
    uint8_t tab = (g_app.menu_tab < 5U) ? g_app.menu_tab : 0U;
    int8_t  cur = g_app.menu_cursor;

    if (tab == 0) {
        // GEN: Band, Mode, Memory Channels, WF Color, WF Contr, Bright, Auto-Dim, RX Audio, Spk Vol, AlertBeep, Help
        switch (cur) {
            case 0:
                g_app.overlay     = UiOverlay::SELECT_BAND;
                g_app.menu_cursor = (int8_t)g_app.cfg.band_idx;
                break;
            case 1:
                g_app.overlay = UiOverlay::NONE;
                cycle_mode();
                break;
            case 2:
                g_app.overlay     = UiOverlay::MEM_CHANNELS;
                g_app.menu_cursor = 0;
                break;
            case 3:
                cycle_wf_palette();
                break;
            case 4:
                cycle_wf_contrast();
                break;
            case 5: {
                uint8_t b = g_app.cfg.disp_brightness;
                uint8_t nb = (b < 40) ? 50 : (b < 65) ? 75 : (b < 90) ? 100 : 25;
                g_app.cfg.disp_brightness = nb;
                g_app.disp_dimmed         = false;
                ui_apply_brightness();
                storage_save_config(&g_app.cfg);
                char bt[24];
                snprintf(bt, sizeof(bt), "Brightness: %u%%", (unsigned)nb);
                app_set_toast(bt, 1500);
                break;
            }
            case 6: {
                uint8_t d = g_app.cfg.auto_dim_sec;
                uint8_t nd = (d == 0) ? 30 : (d == 30) ? 60 : (d == 60) ? 120 : 0;
                g_app.cfg.auto_dim_sec = nd;
                storage_save_config(&g_app.cfg);
                char dt[24];
                if (nd > 0) snprintf(dt, sizeof(dt), "Auto-Dim: %us Idle", (unsigned)nd);
                else        snprintf(dt, sizeof(dt), "Auto-Dim: OFF");
                app_set_toast(dt, 1600);
                break;
            }
            case 7:
                toggle_rx_audio();
                break;
            case 8: {
                if (g_app.cfg.spk_volume < 32)       g_app.cfg.spk_volume = 64;
                else if (g_app.cfg.spk_volume < 96)  g_app.cfg.spk_volume = 128;
                else if (g_app.cfg.spk_volume < 160) g_app.cfg.spk_volume = 192;
                else if (g_app.cfg.spk_volume < 224) g_app.cfg.spk_volume = 255;
                else                                 g_app.cfg.spk_volume = 0;
                M5Cardputer.Speaker.setVolume(g_app.cfg.spk_volume);
                storage_save_config(&g_app.cfg);
                cw_engine_beep(70);
                char vt[28];
                snprintf(vt, sizeof(vt), "Spk Vol: %u%%", (unsigned)((g_app.cfg.spk_volume * 100U + 127U) / 255U));
                app_set_toast(vt, 1500);
                break;
            }
            case 9:
                g_app.cfg.alert_beep = !g_app.cfg.alert_beep;
                storage_save_config(&g_app.cfg);
                if (g_app.cfg.alert_beep) cw_engine_alert_beep(false);
                app_set_toast(g_app.cfg.alert_beep ? "Alert Beep: ON" : "Alert Beep: OFF", 1600);
                break;
            case 10:
                g_app.overlay = UiOverlay::HELP;
                break;
            default:
                g_app.overlay = UiOverlay::NONE;
                break;
        }
    } else if (tab == 1) {
        // FTx: CQ Type, FTx Slot, Hold TX, Auto-Retry, Auto QSO, RX Filter, Auto-DT, WSPR Hop
        switch (cur) {
            case 0:
                ft8_engine_cycle_cq_modifier();
                break;
            case 1:
                g_app.cfg.ft8_tx_even = !g_app.cfg.ft8_tx_even;
                storage_save_config(&g_app.cfg);
                app_set_toast(g_app.cfg.ft8_tx_even ? "Slot: EVEN" : "Slot: ODD", 1600);
                break;
            case 2:
                g_app.cfg.ft8_hold_tx = !g_app.cfg.ft8_hold_tx;
                storage_save_config(&g_app.cfg);
                app_set_toast(g_app.cfg.ft8_hold_tx ? "Hold TX: ON (Split)" : "Hold TX: OFF (Follow RX)", 1800);
                break;
            case 3: {
                uint8_t r = g_app.cfg.ft8_retry_max;
                uint8_t nr = (r == 3) ? 5 : (r == 5) ? 8 : (r == 8) ? 0 : 3;
                g_app.cfg.ft8_retry_max = nr;
                storage_save_config(&g_app.cfg);
                char rt[28];
                if (nr > 0) snprintf(rt, sizeof(rt), "Auto-Retry: %u Cycles", (unsigned)nr);
                else        snprintf(rt, sizeof(rt), "Auto-Retry: OFF (Inf)");
                app_set_toast(rt, 1800);
                break;
            }
            case 4:
                g_app.cfg.ft8_auto_seq = !g_app.cfg.ft8_auto_seq;
                storage_save_config(&g_app.cfg);
                app_set_toast(g_app.cfg.ft8_auto_seq ? "Auto-QSO: ON" : "Auto-QSO: OFF", 1600);
                break;
            case 5:
                cycle_ft8_filter();
                break;
            case 6:
                g_app.overlay = UiOverlay::NONE;
                ft8_engine_apply_auto_dt();
                break;
            case 7:
                wspr_engine_cycle_hop();
                storage_save_config(&g_app.cfg);
                break;
            default:
                g_app.overlay = UiOverlay::NONE;
                break;
        }
    } else if (tab == 2) {
        // CW: CW Macros, Log CW QSO, CW View, CW Squelch, CW Speed, CW Pitch
        switch (cur) {
            case 0:
                g_app.overlay     = UiOverlay::CW_MACROS;
                g_app.menu_cursor = 0;
                break;
            case 1:
                open_qso_log_overlay(false);
                break;
            case 2:
                cycle_cw_view();
                break;
            case 3:
                cycle_cw_squelch();
                break;
            case 4: {
                uint8_t w = g_app.cfg.cw_wpm + 2;
                if (w > CW_MAX_WPM) w = CW_MIN_WPM;
                g_app.cfg.cw_wpm = w;
                qmx_cat_set_cw_wpm(w);
                storage_save_config(&g_app.cfg);
                char wt[28];
                snprintf(wt, sizeof(wt), "CW TX Speed: %u WPM", (unsigned)w);
                app_set_toast(wt, 1500);
                break;
            }
            case 5: {
                uint16_t p = g_app.cfg.cw_pitch_hz + 50;
                if (p > CW_MAX_PITCH_HZ) p = CW_MIN_PITCH_HZ;
                g_app.cfg.cw_pitch_hz = p;
                cw_engine_set_pitch(p);
                storage_save_config(&g_app.cfg);
                cw_engine_beep(65);
                char pt[28];
                snprintf(pt, sizeof(pt), "CW Pitch: %u Hz", (unsigned)p);
                app_set_toast(pt, 1500);
                break;
            }
            default:
                g_app.overlay = UiOverlay::NONE;
                break;
        }
    } else if (tab == 3) {
        // SSB: Voice Keyer, Log SSB QSO, Memory Channels, Sideband, Tune Step, RX Filter, Mic Gain, TX Comp, TX EQ, TX Gate
        static const char* kStepLbls[5] = { "100Hz", "500Hz", "1kHz", "5kHz", "10kHz" };
        static const char* kLpfLbls[3]  = { "1.8 kHz", "2.4 kHz", "2.8 kHz" };
        switch (cur) {
            case 0:
                g_app.overlay     = UiOverlay::VOICE_KEYER;
                g_app.menu_cursor = 0;
                break;
            case 1:
                open_qso_log_overlay(true);
                break;
            case 2:
                g_app.overlay     = UiOverlay::MEM_CHANNELS;
                g_app.menu_cursor = 0;
                break;
            case 3: {
                bool next_usb = !g_app.ssb_usb;
                qmx_cat_set_ssb_sideband(next_usb);
                app_set_toast(next_usb ? "Sideband: USB (MD2)" : "Sideband: LSB (MD1)", 1600);
                break;
            }
            case 4: {
                uint8_t sidx = (g_app.cfg.ssb_step_idx <= 4) ? g_app.cfg.ssb_step_idx : 2;
                g_app.cfg.ssb_step_idx = (uint8_t)((sidx + 1U) % 5U);
                storage_save_config(&g_app.cfg);
                char st[24];
                snprintf(st, sizeof(st), "SSB Step: %s", kStepLbls[g_app.cfg.ssb_step_idx]);
                app_set_toast(st, 1500);
                break;
            }
            case 5: {
                uint8_t nf = (uint8_t)((g_app.cfg.ssb_lpf_mode + 1U) % 3U);
                g_app.cfg.ssb_lpf_mode = nf;
                audio_dsp_set_ssb_lpf(nf);
                storage_save_config(&g_app.cfg);
                char ft[28];
                snprintf(ft, sizeof(ft), "SSB LPF: %s", kLpfLbls[nf]);
                app_set_toast(ft, 1600);
                break;
            }
            case 6: {
                uint8_t ng = (uint8_t)(g_app.cfg.ssb_mic_gain + 25U);
                if (ng > SSB_MIC_GAIN_MAX) ng = SSB_MIC_GAIN_MIN;
                g_app.cfg.ssb_mic_gain = ng;
                storage_save_config(&g_app.cfg);
                char mt[24];
                snprintf(mt, sizeof(mt), "Mic Gain: %u%%", (unsigned)ng);
                app_set_toast(mt, 1500);
                break;
            }
            case 7: {
                g_app.cfg.ssb_tx_comp = (uint8_t)((g_app.cfg.ssb_tx_comp + 1U) % 3U);
                storage_save_config(&g_app.cfg);
                static const char* kCT[3] = { "SSB Comp: OFF", "SSB Comp: Norm (3:1)", "SSB Comp: DX (6:1)" };
                app_set_toast(kCT[g_app.cfg.ssb_tx_comp], 1800);
                break;
            }
            case 8: {
                g_app.cfg.ssb_tx_eq = g_app.cfg.ssb_tx_eq ? 0 : 1;
                storage_save_config(&g_app.cfg);
                app_set_toast(g_app.cfg.ssb_tx_eq ? "SSB TX EQ: DX (+4.5dB)" : "SSB TX EQ: Flat", 1800);
                break;
            }
            case 9: {
                g_app.cfg.ssb_tx_gate = !g_app.cfg.ssb_tx_gate;
                storage_save_config(&g_app.cfg);
                app_set_toast(g_app.cfg.ssb_tx_gate ? "SSB Gate: Adapt ON" : "SSB Gate: OFF", 1600);
                break;
            }
            default:
                g_app.overlay = UiOverlay::NONE;
                break;
        }
    } else {
        // STA: Callsign, Grid, Act Mode, My Ref, GPS Source, Sync GPS, Set UTC Time, UTC Date, SWR Guard, View Log, QSO Stats, SD Restore, USB Diag
        switch (cur) {
            case 0: open_edit_overlay(UiOverlay::EDIT_CALLSIGN, g_app.cfg.callsign); break;
            case 1: open_edit_overlay(UiOverlay::EDIT_GRID, g_app.cfg.grid); break;
            case 2: {
                g_app.cfg.sig_mode = (uint8_t)((g_app.cfg.sig_mode + 1U) % 3U);
                storage_save_config(&g_app.cfg);
                static const char* kSigToast[3] = { "Act Mode: OFF", "Act Mode: POTA (ADIF)", "Act Mode: SOTA (ADIF)" };
                app_set_toast(kSigToast[g_app.cfg.sig_mode], 1800);
                break;
            }
            case 3: open_edit_overlay(UiOverlay::EDIT_SIG_REF, g_app.cfg.sig_ref); break;
            case 4: {
                g_app.cfg.gps_source = (uint8_t)((g_app.cfg.gps_source + 1U) % 3U);
                cap_gps_apply_config();
                storage_save_config(&g_app.cfg);
                char gt[32];
                snprintf(gt, sizeof(gt), "GPS Src: %s", cap_gps_source_label(g_app.cfg.gps_source));
                app_set_toast(gt, 2000);
                break;
            }
            case 5:
                g_app.overlay = UiOverlay::NONE;
                sync_gps_now();
                break;
            case 6: {
                int hh, mm, ss, ms;
                time_sync_get_hms(&hh, &mm, &ss, &ms);
                char tbuf[8];
                snprintf(tbuf, sizeof(tbuf), "%02d%02d%02d", hh, mm, ss);
                open_edit_overlay(UiOverlay::EDIT_TIME, tbuf);
                break;
            }
            case 7: {
                char dbuf[10] = {};
                if (!time_sync_format_date(dbuf, sizeof(dbuf))) {
                    strncpy(dbuf, g_app.cfg.qso_date, sizeof(dbuf) - 1);
                }
                open_edit_overlay(UiOverlay::EDIT_DATE, dbuf);
                break;
            }
            case 8: {
                // Cycle SWR Guard: 2.00 -> 2.50 -> 3.00 -> OFF -> 2.00
                uint16_t lim = g_app.cfg.swr_limit_x100;
                uint16_t nxt = (lim == 200) ? 250 : (lim == 250) ? 300 : (lim == 300) ? 0 : 200;
                g_app.cfg.swr_limit_x100 = nxt;
                storage_save_config(&g_app.cfg);
                char st[28];
                if (nxt > 0) snprintf(st, sizeof(st), "SWR Guard: %u.%02u:1", (unsigned)(nxt / 100), (unsigned)(nxt % 100));
                else         snprintf(st, sizeof(st), "SWR Guard: OFF");
                app_set_toast(st, 1800);
                break;
            }
            case 9:
                open_view_log_overlay();
                break;
            case 10:
                open_qso_stats_overlay();
                break;
            case 11: {
                if (storage_restore_config_from_sd(&g_app.cfg)) {
                    M5Cardputer.Speaker.setVolume(g_app.cfg.spk_volume);
                    ui_apply_brightness();
                    cap_gps_apply_config();
                    cw_engine_set_pitch(g_app.cfg.cw_pitch_hz);
                    audio_dsp_set_ssb_lpf(g_app.cfg.ssb_lpf_mode);
                    ft8_engine_build_tx_message();
                    apply_band_and_mode(true);
                    g_app.overlay = UiOverlay::NONE;
                    app_set_toast("SD Backup Restored!", 2200);
                } else {
                    app_set_toast("No SD Backup Found!", 2000);
                }
                break;
            }
            case 12:
                g_app.overlay = UiOverlay::USB_DIAG;
                break;
            default:
                g_app.overlay = UiOverlay::NONE;
                break;
        }
    }
    g_app.ui_dirty = true;
}

static void handle_cw_log_input(const Keyboard_Class::KeysState& st, char first_ch) {
    if (st.tab || first_ch == '.') {
        g_app.cw_log_field = (uint8_t)((g_app.cw_log_field + 1U) % 3U);
        g_app.ui_dirty = true;
        return;
    }
    if (first_ch == ';') {
        g_app.cw_log_field = (uint8_t)((g_app.cw_log_field + 2U) % 3U);
        g_app.ui_dirty = true;
        return;
    }
    if (st.enter) {
        if (strlen(g_app.cw_log_call) >= 3) {
            g_app.overlay = UiOverlay::NONE;
            storage_log_qso_adif(g_app.cw_log_call, "", g_app.radio_freq_hz,
                                 g_app.qso_log_is_ssb ? "SSB" : "CW",
                                 g_app.cw_log_rst_s, g_app.cw_log_rst_r);
        } else {
            app_set_toast("Enter DX Callsign!", 1600);
        }
        g_app.ui_dirty = true;
        return;
    }

    char*  target = (g_app.cw_log_field == 0) ? g_app.cw_log_call :
                    (g_app.cw_log_field == 1) ? g_app.cw_log_rst_s : g_app.cw_log_rst_r;
    size_t maxlen = (g_app.cw_log_field == 0) ? 10 : 4;
    size_t len    = strlen(target);

    if (st.del && len > 0) {
        target[len - 1] = '\0';
        g_app.ui_dirty = true;
        return;
    }
    for (char c : st.word) {
        if (len >= maxlen) break;
        if (g_app.cw_log_field == 0) {
            if (isalnum((unsigned char)c) || c == '/') {
                target[len++] = (char)toupper((unsigned char)c);
                target[len]   = '\0';
            }
        } else {
            if (isdigit((unsigned char)c) || c == 'N') {
                target[len++] = (char)toupper((unsigned char)c);
                target[len]   = '\0';
            }
        }
    }
    g_app.ui_dirty = true;
}

static void handle_keyboard() {
    M5Cardputer.update();

    // Physical BtnA (G0) -> Wake display if dimmed, else Quick QMX+ GPS Time Sync!
    if (M5Cardputer.BtnA.wasPressed()) {
        g_app.last_activity_ms = millis();
        if (g_app.disp_dimmed) {
            g_app.disp_dimmed = false;
            ui_apply_brightness();
            return;
        }
        sync_gps_now();
        return;
    }

    if (!M5Cardputer.Keyboard.isChange() || !M5Cardputer.Keyboard.isPressed()) {
        return;
    }

    // Wake backlight safely on first keypress (consume wake key so it never triggers unintended TX!)
    g_app.last_activity_ms = millis();
    if (g_app.disp_dimmed) {
        g_app.disp_dimmed = false;
        ui_apply_brightness();
        return;
    }

    auto st = M5Cardputer.Keyboard.keysState();
    bool fn = st.fn;
    char first_ch = st.word.empty() ? 0 : st.word[0];
    bool is_esc   = (first_ch == '`' || first_ch == '~' || (fn && first_ch == '`'));

    // --- Modal Overlay Input Handling ---
    if (g_app.overlay != UiOverlay::NONE) {
        if (is_esc) {
            if (g_app.overlay == UiOverlay::VOICE_KEYER && g_app.ssb_vk_state != 0) {
                ssb_vk_stop();
                app_set_toast("Voice Keyer Stopped", 1500);
                g_app.ui_dirty = true;
                return;
            }
            bool was_qso_date = (g_app.overlay == UiOverlay::PROMPT_QSO_DATE);
            bool was_menu     = (g_app.overlay == UiOverlay::MENU);
            g_app.overlay  = UiOverlay::NONE;
            g_app.ui_dirty = true;
            if (was_menu) {
                storage_flush_save(&g_app.cfg);
            }
            if (was_qso_date) {
                storage_flush_pending_qso(false); // Still log QSO even if date skipped
            }
            return;
        }

        if (g_app.overlay == UiOverlay::QSO_STATS) {
            char lc = (char)tolower((unsigned char)first_ch);
            if (lc == 'l') {
                open_view_log_overlay();
            } else if (st.enter || first_ch != 0) {
                g_app.overlay  = UiOverlay::NONE;
                g_app.ui_dirty = true;
            }
            return;
        }

        if (g_app.overlay == UiOverlay::HELP || g_app.overlay == UiOverlay::USB_DIAG) {
            if (st.enter || first_ch != 0) {
                g_app.overlay  = UiOverlay::NONE;
                g_app.ui_dirty = true;
            }
            return;
        }

        if (g_app.overlay == UiOverlay::CW_LOG_QSO) {
            handle_cw_log_input(st, first_ch);
            return;
        }

        if (g_app.overlay == UiOverlay::EDIT_CALLSIGN ||
            g_app.overlay == UiOverlay::EDIT_GRID ||
            g_app.overlay == UiOverlay::EDIT_TIME ||
            g_app.overlay == UiOverlay::EDIT_DATE ||
            g_app.overlay == UiOverlay::EDIT_SIG_REF ||
            g_app.overlay == UiOverlay::PROMPT_QSO_DATE) {
            if (st.enter) {
                commit_edit_overlay();
                return;
            }
            if (st.del && g_app.edit_len > 0) {
                g_app.edit_buf[--g_app.edit_len] = '\0';
                g_app.ui_dirty = true;
                return;
            }
            for (char c : st.word) {
                if (g_app.overlay == UiOverlay::EDIT_TIME) {
                    if (isdigit((unsigned char)c) && g_app.edit_len < 6) {
                        g_app.edit_buf[g_app.edit_len++] = c;
                        g_app.edit_buf[g_app.edit_len]   = '\0';
                    }
                } else if (g_app.overlay == UiOverlay::EDIT_DATE ||
                           g_app.overlay == UiOverlay::PROMPT_QSO_DATE) {
                    if (isdigit((unsigned char)c) && g_app.edit_len < 8) {
                        g_app.edit_buf[g_app.edit_len++] = c;
                        g_app.edit_buf[g_app.edit_len]   = '\0';
                    }
                } else if (g_app.overlay == UiOverlay::EDIT_GRID) {
                    if (isalnum((unsigned char)c) && g_app.edit_len < 4) {
                        g_app.edit_buf[g_app.edit_len++] = (char)toupper((unsigned char)c);
                        g_app.edit_buf[g_app.edit_len]   = '\0';
                    }
                } else if (g_app.overlay == UiOverlay::EDIT_SIG_REF) {
                    if ((isalnum((unsigned char)c) || c == '/' || c == '-') && g_app.edit_len < 15) {
                        g_app.edit_buf[g_app.edit_len++] = (char)toupper((unsigned char)c);
                        g_app.edit_buf[g_app.edit_len]   = '\0';
                    }
                } else {
                    if ((isalnum((unsigned char)c) || c == '/') && g_app.edit_len < 10) {
                        g_app.edit_buf[g_app.edit_len++] = (char)toupper((unsigned char)c);
                        g_app.edit_buf[g_app.edit_len]   = '\0';
                    }
                }
            }
            g_app.ui_dirty = true;
            return;
        }

        // Category tab switching inside MENU: 1..5 direct jump, , (left), / or Tab (right)
        if (g_app.overlay == UiOverlay::MENU) {
            if (first_ch >= '1' && first_ch <= '5') {
                g_app.menu_tab    = (uint8_t)(first_ch - '1');
                g_app.menu_cursor = 0;
                g_app.ui_dirty    = true;
                return;
            }
            if (first_ch == ',') {
                g_app.menu_tab    = (uint8_t)((g_app.menu_tab + 4U) % 5U);
                g_app.menu_cursor = 0;
                g_app.ui_dirty    = true;
                return;
            }
            if (first_ch == '/' || st.tab) {
                g_app.menu_tab    = (uint8_t)((g_app.menu_tab + 1U) % 5U);
                g_app.menu_cursor = 0;
                g_app.ui_dirty    = true;
                return;
            }
        }

        // Scrollable list overlays with wrap-around: MENU, SELECT_BAND, CW_MACROS, VOICE_KEYER, MEM_CHANNELS, VIEW_LOG
        if (first_ch == ';' || first_ch == '.') {
            int max_items = 0;
            if (g_app.overlay == UiOverlay::MENU)             max_items = ui_menu_tab_item_count(g_app.menu_tab);
            else if (g_app.overlay == UiOverlay::SELECT_BAND) max_items = (int)kNumBands;
            else if (g_app.overlay == UiOverlay::CW_MACROS)   max_items = 4;
            else if (g_app.overlay == UiOverlay::VOICE_KEYER) max_items = 3;
            else if (g_app.overlay == UiOverlay::MEM_CHANNELS)max_items = NUM_MEM_CHANNELS;
            else if (g_app.overlay == UiOverlay::VIEW_LOG)    max_items = ui_log_view_count();

            if (max_items > 0) {
                if (first_ch == ';') {
                    g_app.menu_cursor = (g_app.menu_cursor <= 0)
                                            ? (int8_t)(max_items - 1)
                                            : (int8_t)(g_app.menu_cursor - 1);
                } else {
                    g_app.menu_cursor = (g_app.menu_cursor + 1 >= max_items)
                                            ? 0
                                            : (int8_t)(g_app.menu_cursor + 1);
                }
            }
            g_app.log_del_confirm = -1;
            g_app.ui_dirty = true;
            return;
        }
        if (g_app.overlay == UiOverlay::VOICE_KEYER) {
            char lc = (char)tolower((unsigned char)first_ch);
            if (lc == ' ' && g_app.ssb_vk_state != 0) {
                ssb_vk_stop();
                app_set_toast("Voice Keyer Stopped", 1500);
                g_app.ui_dirty = true;
                return;
            }
            if (lc == 'r' && (g_app.menu_cursor == 0 || g_app.menu_cursor == 1)) {
                ssb_vk_start_record((uint8_t)g_app.menu_cursor);
                g_app.ui_dirty = true;
                return;
            }
            if (lc == 'p' && (g_app.menu_cursor == 0 || g_app.menu_cursor == 1)) {
                ssb_vk_start_preview((uint8_t)g_app.menu_cursor);
                g_app.ui_dirty = true;
                return;
            }
            if (st.del && (g_app.menu_cursor == 0 || g_app.menu_cursor == 1)) {
                if (ssb_vk_delete((uint8_t)g_app.menu_cursor)) {
                    app_set_toast(g_app.menu_cursor == 1 ? "CQ2 Deleted" : "CQ1 Deleted", 1600);
                } else {
                    app_set_toast("Slot Already Empty", 1400);
                }
                g_app.ui_dirty = true;
                return;
            }
            if (st.enter) {
                if (g_app.menu_cursor == 0 || g_app.menu_cursor == 1) {
                    uint8_t slot = (uint8_t)g_app.menu_cursor;
                    g_app.overlay = UiOverlay::NONE;
                    if (g_app.cfg.mode != OpMode::SSB) {
                        g_app.cfg.mode = OpMode::SSB;
                        apply_band_and_mode(true);
                    }
                    ssb_vk_start_play(slot);
                } else {
                    ssb_vk_start_mic_test();
                }
                g_app.ui_dirty = true;
                return;
            }
            return;
        }
        if (g_app.overlay == UiOverlay::MEM_CHANNELS) {
            char lc = (char)tolower((unsigned char)first_ch);
            int idx = g_app.menu_cursor;
            if (idx < 0 || idx >= NUM_MEM_CHANNELS) idx = 0;
            if (lc == 's') {
                MemChannel& mc = g_app.cfg.mem[idx];
                mc.freq_hz = g_app.radio_freq_hz;
                mc.mode    = (uint8_t)g_app.cfg.mode;
                mc.ssb_usb = g_app.ssb_usb ? 1 : 0;
                mc.valid   = 1;
                storage_save_config(&g_app.cfg);
                char mt[32];
                snprintf(mt, sizeof(mt), "Saved M%d: %lu.%03lu",
                         idx + 1, (unsigned long)(mc.freq_hz / 1000000UL),
                         (unsigned long)((mc.freq_hz % 1000000UL) / 1000UL));
                app_set_toast(mt, 1800);
                g_app.ui_dirty = true;
                return;
            }
            if (st.del) {
                memset(&g_app.cfg.mem[idx], 0, sizeof(MemChannel));
                storage_save_config(&g_app.cfg);
                char mt[24];
                snprintf(mt, sizeof(mt), "Cleared M%d", idx + 1);
                app_set_toast(mt, 1500);
                g_app.ui_dirty = true;
                return;
            }
            if (st.enter) {
                const MemChannel mc = g_app.cfg.mem[idx];
                if (!mc.valid) {
                    app_set_toast("Slot Empty! Press S to Save", 1800);
                    return;
                }
                g_app.overlay = UiOverlay::NONE;
                OpMode target_mode = (mc.mode <= (uint8_t)OpMode::SSB) ? (OpMode)mc.mode : OpMode::SSB;
                g_app.cfg.mode = target_mode;
                apply_band_and_mode(false);
                g_app.radio_freq_hz = mc.freq_hz;
                if (target_mode == OpMode::SSB) {
                    g_app.ssb_usb = (mc.ssb_usb != 0);
                }
                if (qmx_usb_is_cat_ready()) {
                    qmx_cat_set_mode(target_mode);
                    delay(20);
                    qmx_cat_set_freq(mc.freq_hz);
                    if (target_mode == OpMode::CW) {
                        delay(20);
                        qmx_cat_set_cw_wpm(g_app.cfg.cw_wpm);
                    }
                }
                storage_request_save_config();
                char mt[32];
                snprintf(mt, sizeof(mt), "Loaded M%d (%lu.%03lu)",
                         idx + 1, (unsigned long)(mc.freq_hz / 1000000UL),
                         (unsigned long)((mc.freq_hz % 1000000UL) / 1000UL));
                app_set_toast(mt, 1800);
                g_app.ui_dirty = true;
                return;
            }
            return;
        }
        if (st.del && g_app.overlay == UiOverlay::VIEW_LOG && g_app.qso_logged_count > 0) {
            int cur = g_app.menu_cursor;
            if (g_app.log_del_confirm == cur) {
                char del_call[12] = {};
                g_app.log_del_confirm = -1;
                if (storage_delete_qso_by_newest_idx(cur, del_call, sizeof(del_call))) {
                    ui_refresh_log_cache();
                    if (g_app.menu_cursor > 0 && g_app.menu_cursor >= (int)g_app.qso_logged_count) {
                        g_app.menu_cursor--;
                    }
                    char dm[32];
                    snprintf(dm, sizeof(dm), "Deleted QSO: %s", del_call[0] ? del_call : "OK");
                    app_set_toast(dm, 2000);
                } else {
                    app_set_toast("Delete Failed!", 1800);
                }
            } else {
                g_app.log_del_confirm = (int8_t)cur;
                app_set_toast("Press DEL again to delete!", 2200);
            }
            g_app.ui_dirty = true;
            return;
        }
        if (st.enter) {
            g_app.log_del_confirm = -1;
            if (g_app.overlay == UiOverlay::MENU) {
                handle_menu_select();
            } else if (g_app.overlay == UiOverlay::SELECT_BAND) {
                if (g_app.menu_cursor >= 0 && g_app.menu_cursor < (int)kNumBands) {
                    g_app.cfg.band_idx = (uint8_t)g_app.menu_cursor;
                    g_app.overlay = UiOverlay::NONE;
                    apply_band_and_mode(true);
                    char t[28];
                    snprintf(t, sizeof(t), "Band: %s", kBandPresets[g_app.cfg.band_idx].name);
                    app_set_toast(t, 1800);
                }
            } else if (g_app.overlay == UiOverlay::CW_MACROS) {
                uint8_t idx = (uint8_t)g_app.menu_cursor;
                g_app.overlay = UiOverlay::NONE;
                if (g_app.cfg.mode != OpMode::CW) {
                    g_app.cfg.mode = OpMode::CW;
                    apply_band_and_mode(true);
                }
                cw_engine_send_macro(idx);
            } else if (g_app.overlay == UiOverlay::VIEW_LOG) {
                g_app.overlay  = UiOverlay::NONE;
                g_app.ui_dirty = true;
            }
            return;
        }
        return;
    }

    // --- Main Screen Global Shortcuts ---
    if (st.tab) {
        if (g_app.ssb_tx_active || g_app.ft8_tx_active || g_app.wspr_tx_active) return;
        cycle_mode();
        return;
    }

    if (is_esc) {
        bool cw_tx_busy = (g_app.cfg.mode == OpMode::CW &&
                           g_app.cw_tx_end_ms != 0 &&
                           (int32_t)(g_app.cw_tx_end_ms - millis()) > 0);
        if (g_app.ft8_tx_enabled || g_app.ft8_tx_active ||
            g_app.wspr_tx_enabled || g_app.wspr_tx_active ||
            g_app.ssb_tx_active || cw_tx_busy ||
            g_app.radio_tx || g_app.cw_practice_active) {
            if (g_app.ssb_tx_active) {
                ssb_tx_engine_stop();
                app_set_toast("SSB TX Stopped", 1500);
            } else if (g_app.cw_practice_active) {
                cw_engine_stop_practice();
                app_set_toast("CW Practice Stopped", 1500);
            } else if (g_app.wspr_tx_enabled || g_app.wspr_tx_active) {
                wspr_engine_stop_tx();
            } else if (is_ftx_mode(g_app.cfg.mode)) {
                ft8_engine_stop_tx();
            } else {
                qmx_cat_abort_cw();
                app_set_toast("CW TX Aborted", 1600);
            }
        } else {
            g_app.overlay     = UiOverlay::MENU;
            g_app.menu_cursor = 0;
            g_app.ui_dirty    = true;
        }
        return;
    }

    // --- Shared Cross-Mode Shortcuts ---
    // FT8 / FT4 / WSPR: single key (e.g. X, B, G, V, L, W, -, =, M, U, H) OR Fn+<key>
    // CW mode (typing): exact same letters via Fn+<key> (e.g. Fn+X, Fn+B, Fn+G, Fn+V, Fn+L, Fn+W)
    auto handle_shared_key = [&](char c) -> bool {
        if (c == 'x') {
            if (is_ftx_mode(g_app.cfg.mode)) {
                ft8_engine_clear_messages();
                app_set_toast("RX Cleared", 1200);
            } else if (g_app.cfg.mode == OpMode::CW) {
                cw_engine_clear_rx();
                app_set_toast("CW RX Cleared", 1200);
            } else {
                ui_clear_waterfall();
                app_set_toast("Waterfall Cleared", 1200);
            }
        } else if (c == 'b') {
            g_app.overlay     = UiOverlay::SELECT_BAND;
            g_app.menu_cursor = (int8_t)g_app.cfg.band_idx;
        } else if (c == 'g') {
            sync_gps_now();
        } else if (c == 'v') {
            toggle_rx_audio();
        } else if (c == 'l') {
            open_view_log_overlay();
        } else if (c == 'w') {
            cycle_wf_palette();
        } else if (c == '-') {
            if (g_app.cfg.wf_gain >= 5) g_app.cfg.wf_gain -= 5;
            storage_request_save_config();
            char gt[24];
            snprintf(gt, sizeof(gt), "WF Gain: %u", (unsigned)g_app.cfg.wf_gain);
            app_set_toast(gt, 1200);
        } else if (c == '=') {
            if (g_app.cfg.wf_gain <= 55) g_app.cfg.wf_gain += 5;
            storage_request_save_config();
            char gt[24];
            snprintf(gt, sizeof(gt), "WF Gain: %u", (unsigned)g_app.cfg.wf_gain);
            app_set_toast(gt, 1200);
        } else if (c == 'm') {
            g_app.overlay     = UiOverlay::MENU;
            g_app.menu_cursor = 0;
        } else if (c == 'u') {
            g_app.overlay = UiOverlay::USB_DIAG;
        } else if (c == 'h' || c == '?') {
            g_app.overlay = UiOverlay::HELP;
        } else {
            return false;
        }
        g_app.ui_dirty = true;
        return true;
    };

    if (fn) {
        char c = (char)tolower((unsigned char)first_ch);
        if (handle_shared_key(c)) return;
        if (g_app.cfg.mode != OpMode::CW) return;
    }

    // --- FT8 & FT4 Mode Keybindings ---
    if (is_ftx_mode(g_app.cfg.mode)) {
        if (st.enter) {
            ft8_engine_reply_selected();
            return;
        }
        char c = (char)tolower((unsigned char)first_ch);
        if (handle_shared_key(c)) return;
        switch (c) {
            case 't':
            case 'c':
                ft8_engine_toggle_tx();
                break;
            case 'e':
                g_app.cfg.ft8_tx_even = !g_app.cfg.ft8_tx_even;
                storage_request_save_config();
                app_set_toast(g_app.cfg.ft8_tx_even ? "TX Slot: EVEN" : "TX Slot: ODD", 1800);
                break;
            case 'q':
                ft8_engine_cycle_cq_modifier();
                break;
            case 'n':
                cycle_ft8_filter();
                break;
            case 'k': {
                uint16_t hz = 0;
                if (ft8_engine_match_selected_tx_hz(&hz)) {
                    storage_request_save_config();
                    char mt[28];
                    snprintf(mt, sizeof(mt), "TX -> %u Hz (Match)", (unsigned)hz);
                    app_set_toast(mt, 1600);
                } else {
                    app_set_toast("No decoded station!", 1500);
                }
                break;
            }
            case 'a':
                ft8_engine_apply_auto_dt();
                break;
            case 'f': {
                uint16_t best_hz = audio_dsp_find_clear_tx_hz(350, 2650);
                g_app.cfg.ft8_tx_hz = best_hz;
                storage_request_save_config();
                char ft[28];
                snprintf(ft, sizeof(ft), "Clear TX -> %u Hz", (unsigned)best_hz);
                app_set_toast(ft, 1800);
                break;
            }
            case 's': {
                float slot_s = (g_app.cfg.mode == OpMode::FT4) ? FT4_SLOT_TIME : FT8_SLOT_TIME;
                time_sync_snap_slot(slot_s);
                app_set_toast(g_app.cfg.mode == OpMode::FT4 ? "Clock Snapped 7.5s" : "Clock Snapped 15s", 1800);
                break;
            }
            case '[':
                time_sync_nudge_ms(-100);
                app_set_toast("Clock -0.10s", 1200);
                break;
            case ']':
                time_sync_nudge_ms(+100);
                app_set_toast("Clock +0.10s", 1200);
                break;
            case ';':
                if (g_app.ft8_selected_idx > 0) g_app.ft8_selected_idx--;
                break;
            case '.':
                if (g_app.ft8_selected_idx + 1 < (int)g_app.ft8_msg_count) g_app.ft8_selected_idx++;
                break;
            case ',':
                if (g_app.cfg.ft8_tx_hz > 250) g_app.cfg.ft8_tx_hz -= 25;
                storage_request_save_config();
                break;
            case '/':
                if (g_app.cfg.ft8_tx_hz < 2750) g_app.cfg.ft8_tx_hz += 25;
                storage_request_save_config();
                break;
            default:
                break;
        }
        g_app.ui_dirty = true;
        return;
    }

    // --- WSPR Mode Keybindings ---
    if (g_app.cfg.mode == OpMode::WSPR) {
        char c = (char)tolower((unsigned char)first_ch);
        if (handle_shared_key(c)) return;
        switch (c) {
            case 't':
                wspr_engine_toggle_tx();
                break;
            case 'p':
                wspr_engine_cycle_power();
                storage_request_save_config();
                break;
            case 'o':
                wspr_engine_cycle_hop();
                storage_request_save_config();
                break;
            case 'f': {
                uint16_t best = audio_dsp_find_clear_tx_hz(1410, 1590);
                g_app.cfg.wspr_tx_hz = best;
                storage_request_save_config();
                char wt[28];
                snprintf(wt, sizeof(wt), "WSPR Clear -> %u Hz", (unsigned)best);
                app_set_toast(wt, 1800);
                break;
            }
            case ',':
                if (g_app.cfg.wspr_tx_hz > 1405) g_app.cfg.wspr_tx_hz -= 10;
                storage_request_save_config();
                break;
            case '/':
                if (g_app.cfg.wspr_tx_hz < 1595) g_app.cfg.wspr_tx_hz += 10;
                storage_request_save_config();
                break;
            default:
                break;
        }
        g_app.ui_dirty = true;
        return;
    }

    // --- SSB Mode Keybindings (Toggle PTT via SPACE, live Mic Gain via [/]) ---
    if (g_app.cfg.mode == OpMode::SSB) {
        char c = (char)tolower((unsigned char)first_ch);
        if (c == ' ') {
            ssb_tx_engine_toggle();
            g_app.ui_dirty = true;
            return;
        }
        if (c == 't') {
            ssb_tx_engine_toggle_tone();
            g_app.ui_dirty = true;
            return;
        }
        if (c == '[') {
            uint8_t ng = (g_app.cfg.ssb_mic_gain >= SSB_MIC_GAIN_MIN + 10)
                             ? (uint8_t)(g_app.cfg.ssb_mic_gain - 10)
                             : SSB_MIC_GAIN_MIN;
            g_app.cfg.ssb_mic_gain = ng;
            storage_request_save_config();
            char mt[24];
            snprintf(mt, sizeof(mt), "Mic Gain: %u%%", (unsigned)ng);
            app_set_toast(mt, 1400);
            g_app.ui_dirty = true;
            return;
        }
        if (c == ']') {
            uint8_t ng = (g_app.cfg.ssb_mic_gain + 10 <= SSB_MIC_GAIN_MAX)
                             ? (uint8_t)(g_app.cfg.ssb_mic_gain + 10)
                             : SSB_MIC_GAIN_MAX;
            g_app.cfg.ssb_mic_gain = ng;
            storage_request_save_config();
            char mt[24];
            snprintf(mt, sizeof(mt), "Mic Gain: %u%%", (unsigned)ng);
            app_set_toast(mt, 1400);
            g_app.ui_dirty = true;
            return;
        }
        // Ignore retuning/band/sideband keys while actively transmitting!
        if (g_app.ssb_tx_active) return;

        if (handle_shared_key(c)) return;
        static const char* kStepLbls[5] = { "100Hz", "500Hz", "1kHz", "5kHz", "10kHz" };
        static const char* kLpfLbls[3]  = { "1.8 kHz", "2.4 kHz", "2.8 kHz" };
        uint8_t sidx = (g_app.cfg.ssb_step_idx <= 4) ? g_app.cfg.ssb_step_idx : 2;
        uint32_t step = kSsbStepsHz[sidx];
        switch (c) {
            case ',': {
                uint32_t f = (g_app.radio_freq_hz > 1800000UL + step) ? (g_app.radio_freq_hz - step) : 1800000UL;
                g_app.radio_freq_hz = f;
                qmx_cat_set_freq(f);
                break;
            }
            case '/': {
                uint32_t f = (g_app.radio_freq_hz + step <= 54000000UL) ? (g_app.radio_freq_hz + step) : 54000000UL;
                g_app.radio_freq_hz = f;
                qmx_cat_set_freq(f);
                break;
            }
            case ';': {
                g_app.cfg.ssb_step_idx = (uint8_t)((sidx + 1U) % 5U);
                storage_request_save_config();
                char st[24];
                snprintf(st, sizeof(st), "Step: %s", kStepLbls[g_app.cfg.ssb_step_idx]);
                app_set_toast(st, 1400);
                break;
            }
            case '.': {
                g_app.cfg.ssb_step_idx = (uint8_t)((sidx + 4U) % 5U);
                storage_request_save_config();
                char st[24];
                snprintf(st, sizeof(st), "Step: %s", kStepLbls[g_app.cfg.ssb_step_idx]);
                app_set_toast(st, 1400);
                break;
            }
            case 's': {
                bool next_usb = !g_app.ssb_usb;
                qmx_cat_set_ssb_sideband(next_usb);
                app_set_toast(next_usb ? "Sideband: USB (MD2)" : "Sideband: LSB (MD1)", 1600);
                break;
            }
            case 'f': {
                uint8_t nf = (uint8_t)((g_app.cfg.ssb_lpf_mode + 1U) % 3U);
                g_app.cfg.ssb_lpf_mode = nf;
                audio_dsp_set_ssb_lpf(nf);
                storage_request_save_config();
                char ft[28];
                snprintf(ft, sizeof(ft), "SSB LPF: %s", kLpfLbls[nf]);
                app_set_toast(ft, 1600);
                break;
            }
            case 'k':
                g_app.overlay     = UiOverlay::VOICE_KEYER;
                g_app.menu_cursor = 0;
                break;
            case 'q':
                open_qso_log_overlay(true);
                break;
            case '1':
                ssb_vk_start_play(0);
                break;
            case '2':
                ssb_vk_start_play(1);
                break;
            default:
                break;
        }
        g_app.ui_dirty = true;
        return;
    }

    // --- CW Mode-Specific Fn Keybindings ---
    if (fn) {
        char c = (char)tolower((unsigned char)first_ch);
        if (c >= '1' && c <= '4') {
            cw_engine_send_macro((uint8_t)(c - '1'));
        } else if (c == 'c') {
            cycle_cw_view();
        } else if (c == 's') {
            cycle_cw_squelch();
        } else if (c == 'r') {
            char last_tx[CW_TX_BUF_LEN];
            if (cw_engine_get_last_tx(last_tx, sizeof(last_tx))) {
                app_state_lock();
                strncpy(g_app.cw_tx_input, last_tx, CW_TX_BUF_LEN - 1);
                g_app.cw_tx_input[CW_TX_BUF_LEN - 1] = '\0';
                g_app.cw_tx_len = (uint16_t)strlen(g_app.cw_tx_input);
                app_state_unlock();
                app_set_toast("Recalled Last CW TX", 1600);
            } else {
                app_set_toast("No previous CW TX", 1500);
            }
        } else if (c == 't') {
            if (!qmx_usb_is_cat_ready()) {
                app_set_toast("QMX+ not connected!", 1800);
            } else if (g_app.cw_lock_ms == 0 || (millis() - g_app.cw_lock_ms) > 1800UL) {
                app_set_toast("No CW Signal Lock", 1600);
            } else {
                int err_hz = (int)lroundf(g_app.cw_freq_err_hz);
                if (err_hz > 80)  err_hz = 80;
                if (err_hz < -80) err_hz = -80;
                if (err_hz >= -5 && err_hz <= 5) {
                    app_set_toast("Already Zero-Beat!", 1500);
                } else {
                    int32_t new_hz = (int32_t)g_app.radio_freq_hz + err_hz;
                    if (new_hz > 100000) {
                        g_app.radio_freq_hz = (uint32_t)new_hz;
                        qmx_cat_set_freq(g_app.radio_freq_hz);
                        char zt[32];
                        snprintf(zt, sizeof(zt), "Zero-Beat: %+dHz -> LOCK", err_hz);
                        app_set_toast(zt, 1800);
                    }
                }
            }
        } else if (c == 'q') {
            open_qso_log_overlay(false);
        } else if (c == ';') {
            if (g_app.cfg.cw_wpm + 2 <= CW_MAX_WPM) {
                g_app.cfg.cw_wpm += 2;
                qmx_cat_set_cw_wpm(g_app.cfg.cw_wpm);
                storage_request_save_config();
            }
            char wt[28];
            snprintf(wt, sizeof(wt), "CW TX Speed: %u WPM", (unsigned)g_app.cfg.cw_wpm);
            app_set_toast(wt, 1500);
        } else if (c == '.') {
            if (g_app.cfg.cw_wpm >= CW_MIN_WPM + 2) {
                g_app.cfg.cw_wpm -= 2;
                qmx_cat_set_cw_wpm(g_app.cfg.cw_wpm);
                storage_request_save_config();
            }
            char wt[28];
            snprintf(wt, sizeof(wt), "CW TX Speed: %u WPM", (unsigned)g_app.cfg.cw_wpm);
            app_set_toast(wt, 1500);
        } else if (c == ',') {
            if (g_app.cfg.cw_pitch_hz >= CW_MIN_PITCH_HZ + 25) {
                g_app.cfg.cw_pitch_hz -= 25;
                cw_engine_set_pitch(g_app.cfg.cw_pitch_hz);
                storage_request_save_config();
            }
            char pt[28];
            snprintf(pt, sizeof(pt), "CW Pitch: %u Hz", (unsigned)g_app.cfg.cw_pitch_hz);
            app_set_toast(pt, 1500);
        } else if (c == '/') {
            if (g_app.cfg.cw_pitch_hz + 25 <= CW_MAX_PITCH_HZ) {
                g_app.cfg.cw_pitch_hz += 25;
                cw_engine_set_pitch(g_app.cfg.cw_pitch_hz);
                storage_request_save_config();
            }
            char pt[28];
            snprintf(pt, sizeof(pt), "CW Pitch: %u Hz", (unsigned)g_app.cfg.cw_pitch_hz);
            app_set_toast(pt, 1500);
        }
        g_app.ui_dirty = true;
        return;
    }

    // Normal CW Keyboard Typing -> TX Buffer -> Enter sends via QMX+ KY; or Speaker Practice
    if (st.enter) {
        if (g_app.cw_tx_len > 0) {
            if (cw_engine_send_text(g_app.cw_tx_input)) {
                g_app.cw_tx_len = 0;
                g_app.cw_tx_input[0] = '\0';
            }
        }
        g_app.ui_dirty = true;
        return;
    }
    if (st.del && g_app.cw_tx_len > 0) {
        g_app.cw_tx_input[--g_app.cw_tx_len] = '\0';
        g_app.ui_dirty = true;
        return;
    }
    for (char c : st.word) {
        if (g_app.cw_tx_len < CW_TX_BUF_LEN - 1 && isprint((unsigned char)c)) {
            g_app.cw_tx_input[g_app.cw_tx_len++] = (char)toupper((unsigned char)c);
            g_app.cw_tx_input[g_app.cw_tx_len]   = '\0';
        }
    }
    g_app.ui_dirty = true;
}

static void cat_poll_task(void* arg) {
    while (true) {
        qmx_cat_poll();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

} // namespace

void setup() {
    auto cfg = M5.config();
    cfg.internal_spk = true;  // ES8311 speaker / 3.5mm jack for RX monitor & CW practice
    cfg.internal_mic = true;  // Enable ES8311 mic config for Cardputer-Adv SSB PTT
    M5Cardputer.begin(cfg, true); // Cardputer-Adv TCA8418 I2C keyboard
    // ES8311 is half-duplex: keep Speaker active by default until SSB PTT is toggled ON
    M5Cardputer.Mic.end();
    M5Cardputer.Speaker.begin();

    g_app.mutex            = xSemaphoreCreateMutex();
    g_app.log_del_confirm  = -1;
    g_app.menu_tab         = 0;
    g_app.disp_dimmed      = false;
    g_app.last_activity_ms = millis();
    g_app.battery_pct      = (int8_t)M5Cardputer.Power.getBatteryLevel();

    time_sync_init();
    storage_init();
    storage_load_config(&g_app.cfg);
    M5Cardputer.Speaker.setVolume(g_app.cfg.spk_volume);

    g_app.radio_freq_hz = get_band_freq(g_app.cfg.band_idx, g_app.cfg.mode);
    g_app.ssb_usb       = qmx_cat_default_ssb_is_usb(g_app.radio_freq_hz);

    M5Cardputer.Display.setRotation(1);
    M5Cardputer.Display.fillScreen(COL_BG);
    ui_apply_brightness();

    M5Cardputer.Display.setTextDatum(MC_DATUM);
    M5Cardputer.Display.setTextSize(2);
    M5Cardputer.Display.setTextColor(COL_CYAN, COL_BG);
    M5Cardputer.Display.drawString(APP_NAME, SCREEN_W / 2, 36);
    M5Cardputer.Display.setTextSize(1);
    M5Cardputer.Display.setTextColor(COL_TEXT, COL_BG);
    M5Cardputer.Display.drawString("FT8/FT4/CW/WSPR/SSB  v" APP_VERSION, SCREEN_W / 2, 62);

    // Play the user's callsign in Morse code FIRST, completely isolated from USB Host & CAT init
    cw_engine_play_splash_callsign(g_app.cfg.callsign);

    // Flush any splash-skip key state so it never leaks into the main screen / CW input
    M5Cardputer.update();
    delay(40);
    M5Cardputer.update();

    M5Cardputer.Display.fillRect(0, 74, SCREEN_W, 56, COL_BG);
    M5Cardputer.Display.setTextDatum(MC_DATUM);
    M5Cardputer.Display.setTextSize(1);
    M5Cardputer.Display.setTextColor(COL_GREEN, COL_BG);
    M5Cardputer.Display.drawString("Init USB Host, DSP & Engines...", SCREEN_W / 2, 86);

    // Allocation order matters on 320 KB internal DRAM (no PSRAM):
    // 1. USB Host first (clean DMA RAM)
    // 2. FT8/FT4 monitor next (single ~72 KB contiguous waterfall buffer BEFORE UI sprites fragment heap!)
    // 3. Audio DSP FFT + UI sprites + remaining lightweight engines
    qmx_cat_init();
    bool usb_ok  = qmx_usb_host_init(audio_dsp_on_usb_audio, qmx_cat_on_rx_bytes);
    bool ft8_ok  = ft8_engine_init();
    bool dsp_ok  = audio_dsp_init();
    ui_init();
    cw_engine_init();
    wspr_engine_init();
    ssb_tx_engine_init();
    cap_gps_init();

    xTaskCreatePinnedToCore(cat_poll_task, "qmx_cat", 3072, nullptr, 1, nullptr, 1);

    char heap_info[40];
    snprintf(heap_info, sizeof(heap_info), "Ready! RAM:%uK Blk:%uK",
             (unsigned)(ESP.getFreeHeap() / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) / 1024));
    M5Cardputer.Display.setTextDatum(MC_DATUM);
    M5Cardputer.Display.setTextSize(1);
    M5Cardputer.Display.setTextColor(COL_DIM, COL_BG);
    M5Cardputer.Display.drawString(heap_info, SCREEN_W / 2, 122);
    M5Cardputer.Display.fillScreen(COL_BG);

    if (!ft8_ok) {
        app_set_toast("WARN: FTx Low RAM!", 4000);
    } else if (!dsp_ok) {
        app_set_toast("WARN: DSP Init Err!", 4000);
    } else if (!usb_ok) {
        app_set_toast("WARN: USB Host Err!", 4000);
    } else {
        app_set_toast(APP_NAME " v" APP_VERSION " Ready", 2800);
    }
}

void loop() {
    handle_keyboard();
    cap_gps_poll();
    storage_poll_save(&g_app.cfg);

    static uint32_t last_frame_ms = 0;
    static uint32_t last_batt_ms  = 0;
    uint32_t now = millis();

    // Auto-dimmer for portable battery saving (never dims while actively transmitting)
    if (g_app.cfg.auto_dim_sec > 0 && !g_app.disp_dimmed && !g_app.radio_tx && !g_app.ssb_tx_active) {
        if ((now - g_app.last_activity_ms) >= (uint32_t)g_app.cfg.auto_dim_sec * 1000UL) {
            g_app.disp_dimmed = true;
            ui_apply_brightness();
        }
    }

    // Update Cardputer-Adv battery % every 5 seconds
    if ((now - last_batt_ms) >= 5000) {
        last_batt_ms = now;
        g_app.battery_pct = (int8_t)M5Cardputer.Power.getBatteryLevel();
    }

    if ((now - last_frame_ms) >= 50) { // ~20 FPS smooth waterfall & clock
        last_frame_ms = now;
        ui_render_frame();
    }
    delay(5);
}
