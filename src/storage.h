#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "app_state.h"

// Persistent configuration (ESP32 NVS Preferences), Cardputer-Adv MicroSD ADIF QSO Logger,
// Worked-B4 Dupe Cache, and Recent ADIF Log Viewer.

struct AdifLogEntry {
    char call[12];
    char mode[6];
    char freq_mhz[10];
    char rst_sent[6];
    char rst_rcvd[6];
    char qso_date[10];
    char time_on[8];
};

struct AdifStats {
    uint32_t total;
    uint32_t ft8;
    uint32_t ft4;
    uint32_t cw;
    uint32_t ssb;
    uint32_t other;
    uint16_t band_counts[kNumBands];
};

void storage_init();
void storage_load_config(StationConfig* cfg);
void storage_save_config(const StationConfig* cfg);
void storage_request_save_config();
void storage_poll_save(const StationConfig* cfg);
void storage_flush_save(const StationConfig* cfg);
bool storage_restore_config_from_sd(StationConfig* cfg);

// Append completed QSO (FT8/FT4/CW) to /qmx_log.adi on MicroSD card & update B4 cache
bool storage_log_qso_adif(const char* dx_call, const char* dx_grid,
                          uint32_t freq_hz, const char* mode_str,
                          const char* rst_sent, const char* rst_rcvd);

// Convenience overload for numeric dB FT8/FT4 reports
bool storage_log_qso_adif(const char* dx_call, const char* dx_grid,
                          uint32_t freq_hz, const char* mode_str,
                          int8_t rst_sent, int8_t rst_rcvd);

// Commit queued pending QSO after user enters/confirms UTC date in PROMPT_QSO_DATE overlay
bool storage_flush_pending_qso(bool use_date);

// Worked-B4 dupe cache (checked per band against /qmx_log.adi + current session)
bool storage_is_worked_b4(const char* call, uint8_t band_idx);
void storage_mark_worked(const char* call, uint8_t band_idx);

// Load most recent QSOs (newest first) from /qmx_log.adi for the Log Viewer overlay
int  storage_load_recent_qsos(AdifLogEntry* out_entries, int max_entries, uint32_t* total_out);

// Safely delete a single QSO from /qmx_log.adi by newest-first index (0 = most recent) and rebuild B4 cache
bool storage_delete_qso_by_newest_idx(int newest_idx, char* deleted_call_out, size_t out_len);

// Compute total QSOs, mode breakdown (FT8/FT4/CW), and per-band counts from /qmx_log.adi (zero heap!)
bool storage_compute_qso_stats(AdifStats* out);
