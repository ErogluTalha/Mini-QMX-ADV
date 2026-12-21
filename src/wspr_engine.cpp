#include "wspr_engine.h"
#include "app_state.h"
#include "qmx_cat.h"
#include "qmx_usb_host.h"
#include "time_sync.h"
#include "ui_display.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <Arduino.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace {

// Standard K1JT 162-bit WSPR-2 synchronization vector (pr3)
static const uint8_t kWsprSync[WSPR_NUM_SYMBOLS] = {
    1,1,0,0,0,0,0,0,1,0,0,0,1,1,1,0,0,0,1,0,
    0,1,0,1,1,1,1,0,0,0,0,0,0,0,1,0,0,1,0,1,
    0,0,0,0,0,0,1,0,1,1,0,0,1,1,0,1,0,0,0,1,
    1,0,1,0,0,0,0,1,1,0,1,0,1,0,1,0,1,0,0,1,
    0,0,1,0,1,1,0,0,0,1,1,0,1,0,1,0,0,0,1,0,
    0,0,0,0,1,0,0,1,0,0,1,1,1,0,1,1,0,0,1,1,
    0,1,0,0,0,1,1,1,0,0,0,0,0,1,0,1,0,0,1,1,
    0,0,0,0,0,0,0,1,1,0,1,0,1,1,0,0,0,1,1,0,0,0
};

static const uint8_t kValidWsprDbm[] = { 23, 27, 30, 33, 37 };

static const uint8_t kHop40_20[] = { 3, 4, 5 };             // 40m, 30m, 20m
static const uint8_t kHop20_10[] = { 5, 6, 7, 9 };          // 20m, 17m, 15m, 10m
static const uint8_t kHopAll6[]  = { 1, 3, 4, 5, 7, 9 };    // 80m, 40m, 30m, 20m, 15m, 10m

static void advance_wspr_hop_band() {
    uint8_t mode = g_app.cfg.wspr_hop_mode;
    const uint8_t* list = nullptr;
    size_t len = 0;
    if (mode == 1)      { list = kHop40_20; len = sizeof(kHop40_20); }
    else if (mode == 2) { list = kHop20_10; len = sizeof(kHop20_10); }
    else if (mode == 3) { list = kHopAll6;  len = sizeof(kHopAll6);  }
    else return;

    uint8_t cur = g_app.cfg.band_idx;
    size_t next_i = 0;
    for (size_t i = 0; i < len; ++i) {
        if (list[i] == cur) {
            next_i = (i + 1) % len;
            break;
        }
    }
    uint8_t next_band = list[next_i];
    if (next_band >= kNumBands) return;

    uint32_t new_freq = kBandPresets[next_band].wspr_hz;
    app_state_lock();
    g_app.cfg.band_idx  = next_band;
    g_app.radio_freq_hz = new_freq;
    g_app.ui_dirty      = true;
    app_state_unlock();

    ui_clear_waterfall();
    if (qmx_usb_is_cat_ready()) {
        qmx_cat_set_freq(new_freq);
    }

    char msg[32];
    snprintf(msg, sizeof(msg), "WSPR Hop -> %s", kBandPresets[next_band].name);
    app_set_toast(msg, 2400);
}

static uint8_t wspr_char_code(char c) {
    if (c >= '0' && c <= '9') return (uint8_t)(c - '0');
    if (c >= 'A' && c <= 'Z') return (uint8_t)(c - 'A' + 10);
    return 36; // space
}

static uint8_t parity32(uint32_t x) {
    x ^= x >> 16;
    x ^= x >> 8;
    x ^= x >> 4;
    x ^= x >> 2;
    x ^= x >> 1;
    return (uint8_t)(x & 1U);
}

static uint8_t bit_reverse8(uint8_t b) {
    b = (uint8_t)(((b & 0xF0U) >> 4) | ((b & 0x0FU) << 4));
    b = (uint8_t)(((b & 0xCCU) >> 2) | ((b & 0x33U) << 2));
    b = (uint8_t)(((b & 0xAAU) >> 1) | ((b & 0x55U) << 1));
    return b;
}

static void run_wspr_tx() {
    if (!qmx_usb_is_cat_ready()) {
        app_set_toast("WSPR: No QMX+ CAT!", 2000);
        g_app.wspr_tx_enabled = false;
        return;
    }

    char     call[12], grid[8];
    uint8_t  dbm;
    uint16_t base_hz;

    app_state_lock();
    strncpy(call, g_app.cfg.callsign, sizeof(call) - 1);
    call[sizeof(call) - 1] = '\0';
    strncpy(grid, g_app.cfg.grid, sizeof(grid) - 1);
    grid[sizeof(grid) - 1] = '\0';
    dbm     = g_app.cfg.wspr_power_dbm;
    base_hz = g_app.cfg.wspr_tx_hz;
    app_state_unlock();

    uint8_t symbols[WSPR_NUM_SYMBOLS];
    if (!wspr_encode(call, grid, dbm, symbols)) {
        app_set_toast("WSPR: Invalid Call/Grid!", 2500);
        g_app.wspr_tx_enabled = false;
        return;
    }

    // Standard WSPR-2 starts at +1.0 second past the even minute
    while (time_sync_wspr_elapsed_sec() < 1.0f &&
           g_app.wspr_tx_enabled && g_app.cfg.mode == OpMode::WSPR) {
        vTaskDelay(pdMS_TO_TICKS(15));
    }
    if (!g_app.wspr_tx_enabled || g_app.cfg.mode != OpMode::WSPR) return;

    g_app.wspr_tx_active = true;
    g_app.wspr_tx_symbol = 0;
    g_app.ui_dirty       = true;

    qmx_cat_tx_on();
    vTaskDelay(pdMS_TO_TICKS(5));

    const int64_t t_start_us = esp_timer_get_time();
    bool completed = true;

    for (int sym = 0; sym < WSPR_NUM_SYMBOLS; ++sym) {
        if (!g_app.wspr_tx_enabled || g_app.swr_tripped ||
            !qmx_usb_is_cat_ready() || g_app.cfg.mode != OpMode::WSPR) {
            completed = false;
            break;
        }
        g_app.wspr_tx_symbol = (uint8_t)sym;
        float tone_hz = (float)base_hz + (float)symbols[sym] * WSPR_TONE_SPACING_HZ;
        qmx_cat_set_tone(tone_hz);

        int64_t target_us = t_start_us + (int64_t)(sym + 1) * WSPR_SYMBOL_US;
        while (true) {
            if (!g_app.wspr_tx_enabled || g_app.swr_tripped || g_app.cfg.mode != OpMode::WSPR) {
                completed = false;
                break;
            }
            int64_t rem = target_us - esp_timer_get_time();
            if (rem <= 0) break;
            if (rem > 25000) {
                vTaskDelay(pdMS_TO_TICKS(20));
            } else if (rem > 2000) {
                vTaskDelay(1);
            } else {
                delayMicroseconds((uint32_t)rem);
                break;
            }
        }
        if (!completed) break;
    }

    qmx_cat_tone_off_and_rx();

    app_state_lock();
    g_app.wspr_tx_active = false;
    g_app.wspr_tx_symbol = 0;
    if (completed) {
        g_app.wspr_tx_count++;
    }
    g_app.ui_dirty = true;
    app_state_unlock();

    if (completed) {
        if (g_app.wspr_tx_enabled && g_app.cfg.wspr_hop_mode > 0) {
            advance_wspr_hop_band();
        } else {
            app_set_toast("WSPR Beacon Complete!", 2500);
        }
    }
}

static void wspr_task(void* arg) {
    uint32_t last_tx_slot = 0xFFFFFFFFU;
    while (true) {
        if (g_app.cfg.mode != OpMode::WSPR || !g_app.wspr_tx_enabled) {
            vTaskDelay(pdMS_TO_TICKS(60));
            continue;
        }

        uint32_t slot = time_sync_wspr_slot_index();
        float elapsed = time_sync_wspr_elapsed_sec();
        if (slot != last_tx_slot && elapsed < 2.0f) {
            last_tx_slot = slot;
            run_wspr_tx();
        } else {
            vTaskDelay(pdMS_TO_TICKS(40));
        }
    }
}

} // namespace

bool wspr_encode(const char* callsign, const char* grid4, uint8_t power_dbm, uint8_t out_symbols[WSPR_NUM_SYMBOLS]) {
    if (!callsign || !grid4 || !out_symbols) return false;

    // Normalize callsign (strip any /P or /M suffix for standard WSPR Type 1 beacon)
    char raw[8] = {};
    size_t rlen = 0;
    for (size_t i = 0; callsign[i] && callsign[i] != '/' && rlen < 6; ++i) {
        if (isalnum((unsigned char)callsign[i])) {
            raw[rlen++] = (char)toupper((unsigned char)callsign[i]);
        }
    }
    if (rlen < 3) return false;

    // Align single numeral to index 2 of 6-char call field (standard K1JT WSPR rule)
    char c[6] = { ' ', ' ', ' ', ' ', ' ', ' ' };
    if (isdigit((unsigned char)raw[1])) {
        // e.g. "W1AW" -> " W1AW "
        for (size_t i = 0; i < rlen && (i + 1) < 6; ++i) c[i + 1] = raw[i];
    } else if (rlen >= 3 && isdigit((unsigned char)raw[2])) {
        // e.g. "TA1QMX" -> "TA1QMX"
        for (size_t i = 0; i < rlen && i < 6; ++i) c[i] = raw[i];
    } else {
        return false;
    }

    // Validate 4-char Maidenhead grid
    char g[4];
    for (int i = 0; i < 4; ++i) g[i] = (char)toupper((unsigned char)grid4[i]);
    if (g[0] < 'A' || g[0] > 'R' || g[1] < 'A' || g[1] > 'R' ||
        !isdigit((unsigned char)g[2]) || !isdigit((unsigned char)g[3])) {
        return false;
    }

    // Pack 28-bit Callsign N
    uint32_t N = wspr_char_code(c[0]);
    N = N * 36U + wspr_char_code(c[1]);
    N = N * 10U + (uint32_t)(c[2] - '0');
    N = 27U * N + (uint32_t)(wspr_char_code(c[3]) - 10U);
    N = 27U * N + (uint32_t)(wspr_char_code(c[4]) - 10U);
    N = 27U * N + (uint32_t)(wspr_char_code(c[5]) - 10U);

    // Pack 22-bit Grid + Power M
    uint32_t M1 = (uint32_t)(179 - 10 * (g[0] - 'A') - (g[2] - '0')) * 180U
                  + (uint32_t)(10 * (g[1] - 'A') + (g[3] - '0'));
    if (power_dbm > 60) power_dbm = 37;
    uint32_t M = M1 * 128U + (uint32_t)power_dbm + 64U;

    // Pack 50 message bits (28 N + 22 M) + 31 trailing zero bits into 11 bytes (81 bits MSB-first)
    uint8_t msg[11] = {};
    // N occupies bits 0..27, M occupies bits 28..49
    msg[0] = (uint8_t)((N >> 20) & 0xFFU);
    msg[1] = (uint8_t)((N >> 12) & 0xFFU);
    msg[2] = (uint8_t)((N >> 4)  & 0xFFU);
    msg[3] = (uint8_t)(((N & 0x0FU) << 4) | ((M >> 18) & 0x0FU));
    msg[4] = (uint8_t)((M >> 10) & 0xFFU);
    msg[5] = (uint8_t)((M >> 2)  & 0xFFU);
    msg[6] = (uint8_t)((M & 0x03U) << 6);

    // Rate 1/2 K=32 Convolutional Encoder (Layland-Lushbaugh polynomials)
    uint8_t conv[WSPR_NUM_SYMBOLS];
    uint32_t reg = 0;
    int out_idx = 0;
    for (int bit_i = 0; bit_i < 81; ++bit_i) {
        uint8_t bit = (msg[bit_i >> 3] >> (7 - (bit_i & 7))) & 1U;
        reg = (reg << 1) | bit;
        conv[out_idx++] = parity32(reg & 0xF2D05351UL);
        conv[out_idx++] = parity32(reg & 0xE4613C47UL);
    }

    // Bit-reversal Interleaver
    uint8_t interleaved[WSPR_NUM_SYMBOLS];
    int p = 0;
    for (int i = 0; i < 256 && p < WSPR_NUM_SYMBOLS; ++i) {
        uint8_t j = bit_reverse8((uint8_t)i);
        if (j < WSPR_NUM_SYMBOLS) {
            interleaved[j] = conv[p++];
        }
    }

    // Merge with 162-bit sync vector -> 4-FSK symbols (0..3)
    for (int i = 0; i < WSPR_NUM_SYMBOLS; ++i) {
        out_symbols[i] = (uint8_t)(kWsprSync[i] + 2U * interleaved[i]);
    }
    return true;
}

bool wspr_engine_init() {
    xTaskCreatePinnedToCore(wspr_task, "wspr_tx", 3072, nullptr, 2, nullptr, 0);
    return true;
}

void wspr_engine_toggle_tx() {
    if (g_app.wspr_tx_enabled) {
        wspr_engine_stop_tx();
    } else {
        g_app.swr_tripped     = false;
        g_app.wspr_tx_enabled = true;
        g_app.ui_dirty        = true;
        app_set_toast("WSPR Armed (Next Even Min)", 2200);
    }
}

void wspr_engine_stop_tx() {
    bool was_armed  = g_app.wspr_tx_enabled;
    bool was_active = g_app.wspr_tx_active;
    g_app.wspr_tx_enabled = false;
    g_app.ui_dirty        = true;
    if (was_active) {
        qmx_cat_tone_off_and_rx();
    }
    if (was_armed || was_active) {
        app_set_toast("WSPR Stopped", 1500);
    }
}

void wspr_engine_cycle_power() {
    uint8_t cur = g_app.cfg.wspr_power_dbm;
    size_t idx = 0;
    for (size_t i = 0; i < sizeof(kValidWsprDbm); ++i) {
        if (kValidWsprDbm[i] == cur) { idx = (i + 1) % sizeof(kValidWsprDbm); break; }
    }
    g_app.cfg.wspr_power_dbm = kValidWsprDbm[idx];
    char t[28];
    snprintf(t, sizeof(t), "WSPR Power: %u dBm", (unsigned)g_app.cfg.wspr_power_dbm);
    app_set_toast(t, 1600);
}

const char* wspr_engine_hop_label(uint8_t hop_mode) {
    switch (hop_mode) {
        case 1:  return "40/30/20m";
        case 2:  return "20/17/15/10m";
        case 3:  return "80-10m(6B)";
        default: return "OFF";
    }
}

void wspr_engine_cycle_hop() {
    g_app.cfg.wspr_hop_mode = (uint8_t)((g_app.cfg.wspr_hop_mode + 1U) % 4U);
    char t[32];
    snprintf(t, sizeof(t), "WSPR Hop: %s", wspr_engine_hop_label(g_app.cfg.wspr_hop_mode));
    app_set_toast(t, 1800);
}
