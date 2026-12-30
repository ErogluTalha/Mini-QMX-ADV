#include "cap_gps.h"
#include "app_state.h"
#include "config.h"
#include "ft8_engine.h"
#include "storage.h"
#include "time_sync.h"

#include <Arduino.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

static bool     s_uart_open     = false;
static uint32_t s_baud          = 115200UL;
static bool     s_baud_locked   = false;
static uint32_t s_baud_try_ms   = 0;
static uint32_t s_last_sync_ms  = 0;
static uint32_t s_last_fix_ms   = 0;
static bool     s_force_sync    = false;

static char     s_line[128];
static size_t   s_line_pos      = 0;

static bool verify_nmea_checksum(const char* sentence) {
    if (!sentence || sentence[0] != '$') return false;
    const char* star = strchr(sentence, '*');
    if (!star || !isxdigit((unsigned char)star[1]) || !isxdigit((unsigned char)star[2])) {
        return false;
    }
    uint8_t cs = 0;
    for (const char* p = sentence + 1; p < star; ++p) {
        cs ^= (uint8_t)(*p);
    }
    char hex[3] = { star[1], star[2], '\0' };
    uint8_t expected = (uint8_t)strtoul(hex, nullptr, 16);
    return (cs == expected);
}

static int split_csv(char* s, char* fields[], int max_fields) {
    int n = 0;
    char* p = s;
    while (n < max_fields) {
        fields[n++] = p;
        char* comma = strchr(p, ',');
        if (!comma) break;
        *comma = '\0';
        p = comma + 1;
    }
    return n;
}

// Convert NMEA ddmm.mmmm (lat) or dddmm.mmmm (lon) to signed decimal degrees
static bool parse_nmea_coord(const char* val, const char* hemi, bool is_lon, double* out_deg) {
    if (!val || !val[0] || !hemi || !hemi[0]) return false;
    double raw = atof(val);
    int deg = (int)(raw / 100.0);
    double mins = raw - (double)deg * 100.0;
    double d = (double)deg + mins / 60.0;
    char h = (char)toupper((unsigned char)hemi[0]);
    if (h == 'S' || h == 'W') d = -d;
    if (is_lon && (d < -180.0 || d > 180.0)) return false;
    if (!is_lon && (d < -90.0 || d > 90.0))  return false;
    *out_deg = d;
    return true;
}

// Convert decimal (lat, lon) to 4-char Maidenhead Grid Square (e.g. "KN41")
static bool lat_lon_to_grid4(double lat, double lon, char out_grid[5]) {
    double adj_lon = lon + 180.0;
    double adj_lat = lat + 90.0;
    if (adj_lon < 0.0 || adj_lon >= 360.0 || adj_lat < 0.0 || adj_lat >= 180.0) return false;
    int f1 = (int)(adj_lon / 20.0);
    int f2 = (int)(adj_lat / 10.0);
    int s1 = (int)(fmod(adj_lon, 20.0) / 2.0);
    int s2 = (int)(fmod(adj_lat, 10.0));
    if (f1 < 0 || f1 > 17 || f2 < 0 || f2 > 17 || s1 < 0 || s1 > 9 || s2 < 0 || s2 > 9) return false;
    out_grid[0] = (char)('A' + f1);
    out_grid[1] = (char)('A' + f2);
    out_grid[2] = (char)('0' + s1);
    out_grid[3] = (char)('0' + s2);
    out_grid[4] = '\0';
    return true;
}

static void handle_nmea_line(char* line) {
    if (!verify_nmea_checksum(line)) return;
    s_baud_locked = true;

    char* star = strchr(line, '*');
    if (star) *star = '\0';

    char* f[16];
    int nf = split_csv(line, f, 16);
    if (nf < 6) return;

    const char* hdr = f[0];
    size_t hlen = strlen(hdr);
    if (hlen < 6) return;

    // $GNGGA / $GPGGA -> Satellite count (field 7)
    if (strcmp(hdr + hlen - 3, "GGA") == 0 && nf >= 8) {
        if (f[7][0]) {
            g_app.cap_gps_sats = (uint8_t)atoi(f[7]);
        }
        return;
    }

    // $GNRMC / $GPRMC -> UTC Time (1), Status (2), Lat (3,4), Lon (5,6), Date (9)
    if (strcmp(hdr + hlen - 3, "RMC") == 0 && nf >= 10) {
        bool valid_fix = (f[2][0] == 'A' || f[2][0] == 'a');
        if (!valid_fix) {
            g_app.cap_gps_fix = false;
            return;
        }

        const char* tstr = f[1];
        const char* dstr = f[9];
        if (strlen(tstr) < 6 || strlen(dstr) < 6) return;

        int hh = (tstr[0] - '0') * 10 + (tstr[1] - '0');
        int mm = (tstr[2] - '0') * 10 + (tstr[3] - '0');
        int ss = (tstr[4] - '0') * 10 + (tstr[5] - '0');
        int ms = 0;
        const char* dot = strchr(tstr, '.');
        if (dot && isdigit((unsigned char)dot[1])) {
            ms = (dot[1] - '0') * 100;
            if (isdigit((unsigned char)dot[2])) ms += (dot[2] - '0') * 10;
            if (isdigit((unsigned char)dot[3])) ms += (dot[3] - '0');
        }

        int dd = (dstr[0] - '0') * 10 + (dstr[1] - '0');
        int mo = (dstr[2] - '0') * 10 + (dstr[3] - '0');
        int yy = 2000 + (dstr[4] - '0') * 10 + (dstr[5] - '0');

        uint32_t now = millis();
        bool was_fix = g_app.cap_gps_fix;
        g_app.cap_gps_fix = true;
        s_last_fix_ms     = now;

        // Sync UTC clock & date on first fix, forced sync, or every 30 s (skip while actively TXing)
        bool do_sync = (!was_fix || s_force_sync || (now - s_last_sync_ms) >= 30000UL);
        if (do_sync && !g_app.radio_tx && !g_app.ft8_tx_active && !g_app.wspr_tx_active && !g_app.ssb_tx_active) {
            time_sync_set_utc(hh, mm, ss, ms, false, true);
            time_sync_set_date(yy, mo, dd, false);
            s_last_sync_ms = now;

            // Compute 4-char Maidenhead Grid from lat/lon and auto-update station Grid if changed
            double lat = 0.0, lon = 0.0;
            char new_grid[5] = {};
            bool grid_ok = parse_nmea_coord(f[3], f[4], false, &lat) &&
                           parse_nmea_coord(f[5], f[6], true, &lon) &&
                           lat_lon_to_grid4(lat, lon, new_grid);

            bool grid_changed = false;
            if (grid_ok) {
                app_state_lock();
                if (strcmp(g_app.cfg.grid, new_grid) != 0) {
                    strncpy(g_app.cfg.grid, new_grid, sizeof(g_app.cfg.grid) - 1);
                    g_app.cfg.grid[sizeof(g_app.cfg.grid) - 1] = '\0';
                    grid_changed = true;
                }
                app_state_unlock();
                if (grid_changed) {
                    storage_request_save_config();
                    ft8_engine_build_tx_message();
                }
            }

            if (!was_fix || s_force_sync || grid_changed) {
                char msg[36];
                if (grid_ok) {
                    snprintf(msg, sizeof(msg), "Cap GPS %02d:%02d:%02d %s", hh, mm, ss, new_grid);
                } else {
                    snprintf(msg, sizeof(msg), "Cap GPS %02d:%02d:%02d OK", hh, mm, ss);
                }
                app_set_toast(msg, 2800);
            }
            s_force_sync = false;
        }
    }
}

static void open_uart(uint32_t baud) {
    if (s_uart_open) {
        Serial1.end();
    }
    pinMode(CAP_LORA_CS_PIN, OUTPUT);
    digitalWrite(CAP_LORA_CS_PIN, HIGH); // Keep SX1262 deselected on shared SPI bus
    Serial1.setRxBufferSize(512);
    Serial1.begin(baud, SERIAL_8N1, CAP_GPS_RX_PIN, CAP_GPS_TX_PIN);
    s_baud        = baud;
    s_uart_open   = true;
    s_baud_try_ms = millis();
    s_line_pos    = 0;
}

static void close_uart() {
    if (s_uart_open) {
        Serial1.end();
        s_uart_open = false;
    }
    s_baud_locked      = false;
    g_app.cap_gps_fix  = false;
    g_app.cap_gps_sats = 0;
}

} // namespace

void cap_gps_init() {
    cap_gps_apply_config();
}

void cap_gps_apply_config() {
    if (g_app.cfg.gps_source == 0) {
        close_uart();
    } else if (!s_uart_open) {
        s_baud_locked = false;
        open_uart(115200UL);
    }
}

void cap_gps_poll() {
    if (g_app.cfg.gps_source == 0) {
        if (s_uart_open) close_uart();
        return;
    }
    if (!s_uart_open) {
        open_uart(115200UL);
    }

    // Drain up to 256 bytes per loop tick so UI stays snappy
    int budget = 256;
    while (budget-- > 0 && Serial1.available() > 0) {
        int ch = Serial1.read();
        if (ch < 0) break;
        char c = (char)ch;
        if (c == '$') {
            s_line[0] = '$';
            s_line_pos = 1;
        } else if (c == '\r' || c == '\n') {
            if (s_line_pos > 6) {
                s_line[s_line_pos] = '\0';
                handle_nmea_line(s_line);
            }
            s_line_pos = 0;
        } else if (s_line_pos > 0 && s_line_pos < sizeof(s_line) - 1) {
            s_line[s_line_pos++] = c;
        }
    }

    uint32_t now = millis();
    // Auto-detect baud rate (115200 <-> 9600) every 4 s until a valid NMEA sentence locks
    if (!s_baud_locked && (now - s_baud_try_ms) >= 4000UL) {
        open_uart((s_baud == 115200UL) ? 9600UL : 115200UL);
    }
    // Clear fix indicator if no valid RMC arrived for 6 seconds
    if (g_app.cap_gps_fix && (now - s_last_fix_ms) >= 6000UL) {
        g_app.cap_gps_fix = false;
    }
}

bool cap_gps_force_sync_toast() {
    if (g_app.cfg.gps_source == 0) return false;
    s_force_sync = true;
    if (g_app.cap_gps_fix) {
        char msg[36];
        snprintf(msg, sizeof(msg), "Cap GPS Sync (%u Sats %s)",
                 (unsigned)g_app.cap_gps_sats, g_app.cfg.grid);
        app_set_toast(msg, 2200);
        return true;
    }
    if (g_app.cfg.gps_source == 1) {
        char msg[36];
        snprintf(msg, sizeof(msg), "Cap GPS: Waiting Fix (%lu)", (unsigned long)s_baud);
        app_set_toast(msg, 2200);
        return true;
    }
    return false; // Auto mode without Cap fix -> let caller fall back to QMX+ GPS
}

const char* cap_gps_source_label(uint8_t src) {
    switch (src) {
        case 1:  return "Cap LoRa+GPS";
        case 2:  return "Auto(Cap/QMX)";
        default: return "QMX+ GPS";
    }
}
