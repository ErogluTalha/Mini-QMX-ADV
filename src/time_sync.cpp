#include "time_sync.h"
#include "app_state.h"

#include <stdio.h>
#include <esp_timer.h>

namespace {

static volatile int64_t s_offset_us = 0;
static constexpr int64_t kDayUs     = 86400LL * 1000000LL;
static constexpr int64_t kSlot15Us  = 15LL * 1000000LL;
static constexpr int64_t kSlot120Us = 120LL * 1000000LL;

// UTC Calendar Date state (auto-increments if UTC clock crosses 23:59:59 -> 00:00:00)
static int      s_date_y        = 0;
static int      s_date_m        = 0;
static int      s_date_d        = 0;
static bool     s_date_valid    = false;
static int64_t  s_date_day_base = 0;

static bool is_leap_year(int y) {
    return ((y % 4 == 0) && (y % 100 != 0)) || (y % 400 == 0);
}

static int days_in_month(int y, int m) {
    static const int kDim[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m < 1 || m > 12) return 30;
    if (m == 2 && is_leap_year(y)) return 29;
    return kDim[m - 1];
}

static bool is_valid_ymd(int y, int m, int d) {
    return (y >= 2020 && y <= 2099 && m >= 1 && m <= 12 && d >= 1 && d <= days_in_month(y, m));
}

static void add_days_ymd(int* y, int* m, int* d, int delta_days) {
    while (delta_days > 0) {
        (*d)++;
        if (*d > days_in_month(*y, *m)) {
            *d = 1;
            (*m)++;
            if (*m > 12) {
                *m = 1;
                (*y)++;
            }
        }
        delta_days--;
    }
}

static int64_t utc_day_number() {
    int64_t t = esp_timer_get_time() + s_offset_us;
    if (t >= 0) return t / kDayUs;
    return -(((-t) + kDayUs - 1) / kDayUs);
}

static int64_t now_utc_us() {
    int64_t t = esp_timer_get_time() + s_offset_us;
    t %= kDayUs;
    if (t < 0) t += kDayUs;
    return t;
}

static int64_t slot_us_from_sec(float slot_sec) {
    if (slot_sec < 1.0f) slot_sec = 7.5f;
    return (int64_t)(slot_sec * 1000000.0f + 0.5f);
}

} // namespace

void time_sync_init() {
    s_offset_us = -esp_timer_get_time();
}

void time_sync_set_utc(int hh, int mm, int ss, int ms, bool from_qmx, bool from_cap) {
    if (hh < 0) hh = 0; if (hh > 23) hh = 23;
    if (mm < 0) mm = 0; if (mm > 59) mm = 59;
    if (ss < 0) ss = 0; if (ss > 59) ss = 59;
    if (ms < 0) ms = 0; if (ms > 999) ms = 999;

    int64_t target_us = ((int64_t)hh * 3600LL + (int64_t)mm * 60LL + (int64_t)ss) * 1000000LL
                        + (int64_t)ms * 1000LL;
    s_offset_us = target_us - esp_timer_get_time();
    if (s_date_valid) {
        s_date_day_base = utc_day_number();
    }

    app_state_lock();
    g_app.time_synced   = true;
    g_app.time_from_qmx = from_qmx;
    g_app.time_from_cap = from_cap;
    app_state_unlock();
}

void time_sync_nudge_ms(int32_t delta_ms) {
    s_offset_us += (int64_t)delta_ms * 1000LL;
    app_state_lock();
    g_app.time_synced = true;
    app_state_unlock();
}

void time_sync_snap_slot(float slot_sec) {
    int64_t slot_us = slot_us_from_sec(slot_sec);
    int64_t cur = now_utc_us();
    int64_t rem = cur % slot_us;
    if (rem >= (slot_us / 2)) {
        s_offset_us += (slot_us - rem);
    } else {
        s_offset_us -= rem;
    }
    app_state_lock();
    g_app.time_synced   = true;
    g_app.time_from_qmx = false;
    g_app.time_from_cap = false;
    app_state_unlock();
}

void time_sync_get_hms(int* hh, int* mm, int* ss, int* ms) {
    int64_t t = now_utc_us();
    int64_t total_ms = t / 1000LL;
    int64_t total_s  = total_ms / 1000LL;
    if (ms) *ms = (int)(total_ms % 1000LL);
    if (ss) *ss = (int)(total_s % 60LL);
    if (mm) *mm = (int)((total_s / 60LL) % 60LL);
    if (hh) *hh = (int)((total_s / 3600LL) % 24LL);
}

uint32_t time_sync_utc_seconds() {
    return (uint32_t)(now_utc_us() / 1000000LL);
}

float time_sync_slot_elapsed_sec_for(float slot_sec) {
    int64_t slot_us = slot_us_from_sec(slot_sec);
    int64_t rem_us = now_utc_us() % slot_us;
    return (float)rem_us * 1e-6f;
}

float time_sync_slot_elapsed_sec() {
    return time_sync_slot_elapsed_sec_for(15.0f);
}

uint8_t time_sync_slot_parity_for(float slot_sec) {
    int64_t slot_us = slot_us_from_sec(slot_sec);
    int64_t idx = now_utc_us() / slot_us;
    return (uint8_t)(idx & 1LL);
}

uint8_t time_sync_slot_parity() {
    return time_sync_slot_parity_for(15.0f);
}

uint32_t time_sync_slot_index_for(float slot_sec) {
    int64_t slot_us = slot_us_from_sec(slot_sec);
    int64_t t = esp_timer_get_time() + s_offset_us;
    // Shift negative values up by whole days so slot index ALWAYS advances cleanly
    if (t < 0) {
        int64_t days = ((-t) / kDayUs) + 1;
        t += days * kDayUs;
    }
    return (uint32_t)(t / slot_us);
}

uint32_t time_sync_slot_index() {
    return time_sync_slot_index_for(15.0f);
}

float time_sync_wspr_elapsed_sec() {
    int64_t rem_us = now_utc_us() % kSlot120Us;
    return (float)rem_us * 1e-6f;
}

uint32_t time_sync_wspr_slot_index() {
    int64_t t = esp_timer_get_time() + s_offset_us;
    if (t < 0) {
        int64_t days = ((-t) / kDayUs) + 1;
        t += days * kDayUs;
    }
    return (uint32_t)(t / kSlot120Us);
}

void time_sync_format_hms(char* buf, size_t len) {
    int hh, mm, ss, ms;
    time_sync_get_hms(&hh, &mm, &ss, &ms);
    snprintf(buf, len, "%02d:%02d:%02d", hh, mm, ss);
}

bool time_sync_set_date(int year, int month, int day, bool from_qmx) {
    if (!is_valid_ymd(year, month, day)) return false;

    app_state_lock();
    s_date_y        = year;
    s_date_m        = month;
    s_date_d        = day;
    s_date_valid    = true;
    s_date_day_base = utc_day_number();
    snprintf(g_app.cfg.qso_date, sizeof(g_app.cfg.qso_date), "%04d%02d%02d", year, month, day);
    g_app.date_synced   = true;
    g_app.date_from_qmx = from_qmx;
    g_app.ui_dirty      = true;
    app_state_unlock();
    return true;
}

bool time_sync_set_date_str(const char* yyyymmdd, bool from_qmx) {
    if (!yyyymmdd) return false;
    for (int i = 0; i < 8; ++i) {
        if (yyyymmdd[i] < '0' || yyyymmdd[i] > '9') return false;
    }
    int y = (yyyymmdd[0] - '0') * 1000 + (yyyymmdd[1] - '0') * 100 +
            (yyyymmdd[2] - '0') * 10   + (yyyymmdd[3] - '0');
    int m = (yyyymmdd[4] - '0') * 10   + (yyyymmdd[5] - '0');
    int d = (yyyymmdd[6] - '0') * 10   + (yyyymmdd[7] - '0');
    return time_sync_set_date(y, m, d, from_qmx);
}

bool time_sync_get_date(int* year, int* month, int* day) {
    if (!s_date_valid) return false;
    int y = s_date_y, m = s_date_m, d = s_date_d;
    int64_t delta = utc_day_number() - s_date_day_base;
    if (delta > 0 && delta < 366) {
        add_days_ymd(&y, &m, &d, (int)delta);
    }
    if (year)  *year  = y;
    if (month) *month = m;
    if (day)   *day   = d;
    return true;
}

bool time_sync_format_date(char* buf, size_t len) {
    if (!buf || len < 9) return false;
    int y, m, d;
    if (!time_sync_get_date(&y, &m, &d)) {
        buf[0] = '\0';
        return false;
    }
    snprintf(buf, len, "%04d%02d%02d", y, m, d);
    return true;
}
