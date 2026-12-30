#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

// Precision UTC clock backed by ESP32-S3 microsecond timer (esp_timer_get_time).
// Synchronized from QMX+ internal GPS/RTC (CAT "TM;" with sub-second edge lock),
// FT8/FT4 Auto-DT median offset, or manual keyboard entry + +/-0.1s fine nudge.

void     time_sync_init();

// Set UTC time of day (hh: 0..23, mm: 0..59, ss: 0..59, ms: 0..999)
void     time_sync_set_utc(int hh, int mm, int ss, int ms, bool from_qmx, bool from_cap = false);

// Fine nudge in milliseconds (e.g. +100 or -100 ms, or Auto-DT correction)
void     time_sync_nudge_ms(int32_t delta_ms);

// Snap current time to nearest slot boundary (15s for FT8, 7.5s for FT4)
void     time_sync_snap_slot(float slot_sec = 15.0f);

// Get current UTC time components
void     time_sync_get_hms(int* hh, int* mm, int* ss, int* ms);

// Total UTC seconds since midnight (0..86399)
uint32_t time_sync_utc_seconds();

// Exact fractional seconds within current FT8 (15.0s) or custom (7.5s FT4) slot
float    time_sync_slot_elapsed_sec();
float    time_sync_slot_elapsed_sec_for(float slot_sec);

// Current slot parity: 0 = Even, 1 = Odd (works for 15s FT8 and 7.5s FT4)
uint8_t  time_sync_slot_parity();
uint8_t  time_sync_slot_parity_for(float slot_sec);

// Monotonically increasing slot index
uint32_t time_sync_slot_index();
uint32_t time_sync_slot_index_for(float slot_sec);

// WSPR 2-minute window helpers (0.000 .. 119.999 s, even minute starts at 0.0 s)
float    time_sync_wspr_elapsed_sec();
uint32_t time_sync_wspr_slot_index();

// Format "HH:MM:SS" into buf (>= 9 bytes)
void     time_sync_format_hms(char* buf, size_t len);

// UTC Calendar Date (auto-synced from QMX+ GPS GP; or entered manually as YYYYMMDD;
// automatically advances across UTC midnight!)
bool     time_sync_set_date(int year, int month, int day, bool from_qmx);
bool     time_sync_set_date_str(const char* yyyymmdd, bool from_qmx);
bool     time_sync_get_date(int* year, int* month, int* day);
bool     time_sync_format_date(char* buf, size_t len); // Writes "YYYYMMDD" (>= 9 bytes)
