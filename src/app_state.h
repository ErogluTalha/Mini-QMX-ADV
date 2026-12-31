#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "config.h"

enum class OpMode : uint8_t {
    FT8  = 0,
    FT4  = 1,
    CW   = 2,
    WSPR = 3,
    SSB  = 4
};

inline bool is_ftx_mode(OpMode m) {
    return (m == OpMode::FT8 || m == OpMode::FT4);
}

enum class CqModifier : uint8_t {
    NONE = 0,       // CQ <MYCALL> <MYGRID>
    DX   = 1,       // CQ DX <MYCALL> <MYGRID>
    POTA = 2,       // CQ POTA <MYCALL> <MYGRID>
    SOTA = 3        // CQ SOTA <MYCALL> <MYGRID>
};

enum class UiOverlay : uint8_t {
    NONE = 0,
    MENU,           // Main settings menu
    EDIT_CALLSIGN,  // Edit My Callsign
    EDIT_GRID,      // Edit Maidenhead Grid (4 chars)
    EDIT_TIME,      // Manual UTC HH:MM:SS entry
    EDIT_DATE,      // Manual UTC Date YYYYMMDD entry
    EDIT_SIG_REF,   // Edit POTA / SOTA reference (e.g. TR-0042, TA/MR-001)
    PROMPT_QSO_DATE,// Post-QSO UTC Date prompt when QMX+ GPS date unavailable
    SELECT_BAND,    // Quick band picker
    CW_MACROS,      // Quick CW macro picker
    CW_LOG_QSO,     // Quick manual CW / SSB QSO logger -> SD ADIF
    VOICE_KEYER,    // SSB Voice Keyer (CQ1/CQ2) & 3s Mic DSP Test
    MEM_CHANNELS,   // 8 Quick Frequency Memory Channels (M1..M8)
    VIEW_LOG,       // Scrollable SD /Mini-QMX-ADV/qmx_log.adi QSO viewer
    QSO_STATS,      // Summary of total QSOs by Mode and Band
    USB_DIAG,       // Live USB Host / QMX+ enumeration diagnostics
    HELP            // Keybindings cheat sheet
};

enum class QsoStep : uint8_t {
    IDLE = 0,
    CALL_CQ,        // CQ [MOD] <MYCALL> <MYGRID>
    REPLY_GRID,     // <THEIR> <MYCALL> <MYGRID>
    SEND_RPT,       // <THEIR> <MYCALL> <-SNR>
    SEND_RRPT,      // <THEIR> <MYCALL> R<-SNR>
    SEND_RR73,      // <THEIR> <MYCALL> RR73
    SEND_73         // <THEIR> <MYCALL> 73
};

struct Ft8DecodedMsg {
    uint32_t seq_id;        // Monotonic arrival sequence (for newest-first tie breaking)
    uint32_t timestamp_sec; // UTC seconds of day
    int8_t   snr;           // dB (-24 .. +20)
    float    dt;            // Time offset in seconds
    uint16_t freq_hz;       // Audio offset Hz (200..2800)
    char     text[36];      // Decoded FT8/FT4 message text
    bool     is_cq;         // Starts with "CQ "
    bool     is_for_me;     // Contains my callsign
    bool     is_worked_b4;  // Already logged on this band in /qmx_log.adi
    bool     is_ft4;        // True if decoded in FT4 mode
    uint8_t  slot_parity;   // 0=even, 1=odd
};

struct PendingQsoLog {
    bool     valid;
    char     dx_call[12];
    char     dx_grid[8];
    uint32_t freq_hz;
    char     mode_str[8];
    char     rst_sent[8];
    char     rst_rcvd[8];
    char     time_on[8];
};

struct MemChannel {
    uint32_t freq_hz;
    uint8_t  mode;     // OpMode
    uint8_t  ssb_usb;  // 1=USB, 0=LSB
    uint8_t  valid;    // 1=populated, 0=empty
    uint8_t  pad;
};

struct StationConfig {
    char     callsign[12];    // e.g. "TA1ABC"
    char     grid[8];         // e.g. "KN41"
    char     qso_date[10];    // Last known UTC date "YYYYMMDD" (NVS persisted)
    uint8_t  band_idx;        // Index into kBandPresets
    OpMode   mode;            // FT8, FT4, CW, WSPR, or SSB
    uint16_t ft8_tx_hz;       // FT8/FT4 TX audio tone offset (default 1500 Hz)
    uint16_t cw_pitch_hz;     // CW filter pitch (default 700 Hz)
    uint8_t  cw_wpm;          // CW keyer WPM (default 18)
    uint8_t  cw_squelch;      // CW decoder squelch: 0=Normal, 1=Strict, 2=Sensitive
    uint8_t  cw_view;         // CW screen view: 0=Decode, 1=Zero-Beat, 2..4=Morse Cheat Sheets 1..3
    uint8_t  ssb_step_idx;    // SSB tuning step index (0=100Hz..4=10kHz, default 2=1kHz)
    uint8_t  ssb_lpf_mode;    // Local RX audio LPF (0=1.8k, 1=2.4k, 2=2.8k)
    uint8_t  ssb_mic_gain;    // Cardputer ES8311 mic gain % (25..200, default 100)
    uint8_t  ssb_tx_comp;     // SSB TX speech compressor: 0=OFF, 1=Norm, 2=DX
    uint8_t  ssb_tx_eq;       // SSB TX EQ: 0=Flat, 1=DX (+4.5dB @ 2kHz)
    bool     ssb_tx_gate;     // SSB TX noise gate: true=ON, false=OFF
    uint8_t  wf_gain;         // Waterfall gain offset (0..60, default 25)
    uint8_t  wf_palette;      // 0=Classic(WSJT-X), 1=Mono, 2=Green, 3=Rainbow
    uint8_t  wf_contrast;     // 0=Normal, 1=Sharp (default), 2=Ultra
    uint8_t  spk_volume;      // Speaker volume for offline CW practice (0..255)
    uint16_t swr_limit_x100;  // SWR abort guard in hundredths (250=2.50:1, 0=OFF)
    uint8_t  cq_modifier;     // CqModifier (0=CQ, 1=DX, 2=POTA, 3=SOTA)
    uint8_t  wspr_power_dbm;  // WSPR TX power dBm (23, 27, 30, 33, 37)
    uint16_t wspr_tx_hz;      // WSPR TX audio offset (1400..1600 Hz, default 1500)
    uint8_t  wspr_hop_mode;   // 0=OFF, 1=40/30/20m, 2=20/17/15/10m, 3=80-10m(6B)
    uint8_t  ft8_filter;      // 0=ALL, 1=CQ, 2=NEW (unworked CQ + replies to me)
    uint8_t  disp_brightness; // Backlight % (25, 50, 75, 100)
    uint8_t  auto_dim_sec;    // Auto-dim idle timeout seconds (0=OFF, 30, 60, 120)
    bool     ft8_auto_seq;    // Auto advance QSO stages
    bool     ft8_tx_even;     // true=Even, false=Odd
    bool     ft8_hold_tx;     // true=Keep TX freq locked (split), false=Follow RX freq on reply
    uint8_t  ft8_retry_max;   // Auto-stop TX after N cycles without reply (3, 5, 8, 0=OFF)
    bool     rx_audio_mon;    // Route QMX+ USB RX audio to Cardputer-Adv speaker / 3.5mm jack
    bool     alert_beep;      // Soft speaker chime on Calling-Me / QSO-Done
    uint8_t  gps_source;      // 0=QMX+ GPS, 1=Cap LoRa+GPS, 2=Auto (Cap -> QMX+)
    uint8_t  sig_mode;        // 0=OFF, 1=POTA, 2=SOTA (writes <MY_SIG> & <MY_SIG_INFO> to ADIF)
    char     sig_ref[16];     // e.g. "TR-0042" or "TA/MR-001"
    MemChannel mem[NUM_MEM_CHANNELS];
};

struct AppState {
    SemaphoreHandle_t mutex;

    StationConfig cfg;

    // Radio / USB Host & Hardware Telemetry
    volatile bool     usb_connected;
    volatile bool     cat_ready;
    volatile bool     uac_streaming;
    volatile uint32_t usb_audio_pkts;
    volatile float    audio_peak;       // 0.0 .. 1.0 input level meter
    volatile bool     radio_tx;         // Active PTT state
    uint32_t          radio_freq_hz;    // Current QMX+ VFO A frequency
    uint8_t           radio_mode_code;  // QMX MD code (3=CW, 6=DIGI)
    int8_t            battery_pct;      // Cardputer-Adv battery % (0..100, -1=unknown)
    volatile int16_t  smeter_db;        // QMX+ S-meter reading from SM;
    volatile bool     smeter_valid;
    volatile bool     ssb_usb;          // true=USB (MD2;), false=LSB (MD1;)
    volatile bool     uac_out_ready;    // True when QMX+ UAC 1.0 AudioStreaming OUT ep found
    volatile bool     ssb_tx_active;    // Active Cardputer Mic -> QMX+ SSB voice TX
    volatile float    ssb_mic_vu;       // Live processed mic level (0.0 .. 1.0)
    uint32_t          ssb_tx_start_ms;  // millis() when SSB TX started (180s watchdog)
    volatile uint8_t  ssb_vk_state;     // 0=Idle, 1=Rec1, 2=Rec2, 3=Play1, 4=Play2, 5=TestRec, 6=TestPlay, 7=Prev1, 8=Prev2
    uint32_t          ssb_vk_start_ms;  // millis() when Voice Keyer op started
    volatile uint16_t swr_x100;         // QMX+ TX SWR in hundredths from SW; (121=1.21)
    volatile bool     swr_tripped;      // Set true if SWR guard aborted TX

    // Clock / Time & Date Sync
    bool              time_synced;      // True after QMX GPS TM;, Cap GPS, or manual/Auto-DT set
    bool              time_from_qmx;    // True if last sync came from QMX+ TM;
    bool              time_from_cap;    // True if last sync came from Cap LoRa+GPS GNSS
    volatile bool     cap_gps_fix;      // True when Cap GNSS has a valid NMEA RMC fix
    volatile uint8_t  cap_gps_sats;     // Satellites in use from Cap GNSS GGA (if present)
    bool              date_synced;      // True after QMX+ GPS GP; or user date confirm this session
    bool              date_from_qmx;    // True if date came from QMX+ GPS GP;
    char              sync_status[36];  // Short toast/status string
    uint32_t          status_expire_ms; // millis() when toast disappears

    // FT8 / FT4 state
    volatile bool     ft8_decoding;
    volatile bool     ft8_tx_enabled;   // Armed for TX on matching slot
    volatile bool     ft8_tx_active;    // Currently transmitting symbols
    uint8_t           ft8_tx_symbol;    // Current symbol progress during TX
    uint8_t           ft8_tx_total_sym; // 79 (FT8) or 105 (FT4)
    QsoStep           qso_step;
    char              dx_call[12];
    char              dx_grid[8];
    int8_t            dx_snr_rx;        // SNR we received from DX
    int8_t            dx_snr_tx;        // SNR DX sent to us
    char              ft8_tx_msg[36];   // Next / current TX message
    uint8_t           ft8_tx_cycles;    // Watchdog counter (stops after 6 repeats)
    bool              qso_logged;       // True once active QSO has been written to ADIF
    uint32_t          ft8_decoded_total;
    float             ft8_median_dt;    // Median DT of latest decode slot (for Auto-DT)
    bool              ft8_median_dt_ok;

    // FT8/FT4 Decoded message ring
    Ft8DecodedMsg     ft8_msgs[FT8_MAX_HISTORY];
    uint16_t          ft8_msg_count;    // Total stored (<= FT8_MAX_HISTORY)
    uint16_t          ft8_msg_head;     // Next write index
    int16_t           ft8_selected_idx; // Selected index from newest (0=newest)

    // WSPR Beacon state
    volatile bool     wspr_tx_enabled;  // Armed to TX on next even minute (:00 + 1s)
    volatile bool     wspr_tx_active;   // Currently transmitting 162 WSPR symbols
    uint8_t           wspr_tx_symbol;   // 0..161
    uint32_t          wspr_tx_count;    // Completed WSPR beacons this session

    // CW state
    char              cw_rx_text[CW_RX_BUF_LEN];
    uint16_t          cw_rx_len;
    char              cw_tx_input[CW_TX_BUF_LEN];
    uint16_t          cw_tx_len;
    volatile bool     cw_tone_active;     // Real-time CW carrier detector indicator
    volatile bool     cw_practice_active; // Playing offline Morse audio via speaker
    uint32_t          cw_tx_end_ms;       // Estimated end millis() of queued QMX+ KY CW auto-message (0=idle)
    char              cw_practice_msg[40];// Currently playing practice text
    float             cw_est_wpm;         // Estimated RX WPM
    float             cw_snr_db;          // Estimated CW tone SNR
    volatile float    cw_freq_err_hz;     // Measured CW tone offset from pitch (-80..+80 Hz) for Zero-Beat
    volatile uint32_t cw_lock_ms;         // millis() of last valid CW tone lock
    uint8_t           cw_tape[64];        // Rolling 16 ms key-down timing strip (0=off, 1=on, 2=zero-beat on)
    uint8_t           cw_tape_head;       // Next write index into cw_tape

    // CW / SSB Manual Log Dialog state
    char              cw_log_call[12];
    char              cw_log_rst_s[6];
    char              cw_log_rst_r[6];
    uint8_t           cw_log_field;     // 0=Call, 1=RST Sent, 2=RST Rcvd
    bool              qso_log_is_ssb;   // true=logging SSB QSO (59/59), false=CW QSO (599/599)

    // Storage
    bool              sd_mounted;
    uint32_t          qso_logged_count;
    PendingQsoLog     pending_qso;

    // UI state
    UiOverlay         overlay;
    uint8_t           menu_tab;         // 0=GEN, 1=FTx, 2=CW, 3=SSB, 4=STA
    int8_t            menu_cursor;
    int8_t            log_del_confirm;  // >=0 when awaiting 2nd DEL press to confirm QSO delete in VIEW_LOG
    bool              disp_dimmed;      // True when auto-dimmer lowered backlight
    uint32_t          last_activity_ms; // millis() of last user key / BtnA press
    char              edit_buf[24];
    uint8_t           edit_len;
    bool              ui_dirty;
};

extern AppState g_app;

inline void app_state_lock() {
    if (g_app.mutex) xSemaphoreTake(g_app.mutex, portMAX_DELAY);
}

inline void app_state_unlock() {
    if (g_app.mutex) xSemaphoreGive(g_app.mutex);
}

void app_set_toast(const char* msg, uint32_t duration_ms = 2500);
