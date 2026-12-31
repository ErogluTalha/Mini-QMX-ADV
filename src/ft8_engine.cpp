#include "ft8_engine.h"
#include "qmx_cat.h"
#include "qmx_usb_host.h"
#include "time_sync.h"
#include "storage.h"
#include "cw_engine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <Arduino.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <common/monitor.h>
#include <ft8/decode.h>
#include <ft8/encode.h>
#include <ft8/message.h>
#include <ft8/constants.h>

namespace {

// 6 kHz lock-free audio ring buffer (1024 floats = 4 KB = 171 ms headroom)
constexpr size_t kFt8RingSize = 1024;
static float*            s_ring6k     = nullptr;
static volatile uint32_t s_ring_head  = 0;
static volatile uint32_t s_ring_tail  = 0;

// ft8_lib monitor & frame accumulator (6000 Hz -> 960 samples/block FT8, 288 samples/block FT4)
constexpr int            kFt8SampleRate = 6000;
constexpr int            kMaxBlockSize  = 960;
static monitor_t         s_mon;
static bool              s_mon_ready    = false;
static ftx_protocol_t    s_mon_proto    = FTX_PROTOCOL_FT8;
static volatile bool     s_reconfig_req = false;
static ftx_protocol_t    s_target_proto = FTX_PROTOCOL_FT8;

static float             s_frame_buf[kMaxBlockSize];
static int               s_frame_pos    = 0;
static float             s_cap_start_s  = 0.0f;
static bool              s_cap_started  = false;

// Compact 64-entry callsign hash table for ft8_lib non-standard callsigns
constexpr int kHashTableSize = 64;
struct HashEntry {
    uint32_t n22;
    char     call[12];
};
static HashEntry s_hash_tbl[kHashTableSize];
static int       s_hash_next = 0;

static void hash_save(const char* callsign, uint32_t n22) {
    if (!callsign || !callsign[0]) return;
    for (int i = 0; i < kHashTableSize; ++i) {
        if (s_hash_tbl[i].n22 == n22 && strcmp(s_hash_tbl[i].call, callsign) == 0) {
            return;
        }
    }
    s_hash_tbl[s_hash_next].n22 = n22;
    strncpy(s_hash_tbl[s_hash_next].call, callsign, sizeof(s_hash_tbl[0].call) - 1);
    s_hash_tbl[s_hash_next].call[sizeof(s_hash_tbl[0].call) - 1] = '\0';
    s_hash_next = (s_hash_next + 1) % kHashTableSize;
}

static bool hash_lookup(ftx_callsign_hash_type_t type, uint32_t hash, char* callsign) {
    for (int i = 0; i < kHashTableSize; ++i) {
        if (!s_hash_tbl[i].call[0]) continue;
        uint32_t v = s_hash_tbl[i].n22;
        bool match = false;
        if (type == FTX_CALLSIGN_HASH_22_BITS)      match = (v == hash);
        else if (type == FTX_CALLSIGN_HASH_12_BITS) match = ((v >> 10) == hash);
        else if (type == FTX_CALLSIGN_HASH_10_BITS) match = ((v >> 12) == hash);
        if (match) {
            strcpy(callsign, s_hash_tbl[i].call);
            return true;
        }
    }
    return false;
}

static ftx_callsign_hash_interface_t s_hash_if = {
    .lookup_hash = hash_lookup,
    .save_hash   = hash_save
};

static bool init_monitor_for_proto(ftx_protocol_t proto) {
    monitor_config_t cfg = {
        .f_min       = FT8_F_MIN_HZ,
        .f_max       = FT8_F_MAX_HZ,
        .sample_rate = kFt8SampleRate,
        .time_osr    = FT8_TIME_OSR,
        .freq_osr    = FT8_FREQ_OSR,
        .protocol    = proto
    };

    // Reuse permanently pre-allocated FT8-sized pool in-place (ZERO malloc/free -> zero heap fragmentation!)
    if (s_mon_ready && monitor_reconfigure(&s_mon, &cfg)) {
        s_mon_proto = proto;
        s_frame_pos = 0;
        return true;
    }

    // First-time boot allocation: ALWAYS allocate using FT8 (largest buffer ~78KB) so FT8 <-> FT4
    // can switch in-place forever without ever failing malloc() due to heap fragmentation!
    if (s_mon_ready) {
        monitor_free(&s_mon);
        s_mon_ready = false;
    }
    monitor_config_t ft8_cfg = cfg;
    ft8_cfg.protocol = FTX_PROTOCOL_FT8;
    monitor_init(&s_mon, &ft8_cfg);
    s_mon_ready = (s_mon.wf.mag != nullptr && s_mon.fft_cfg != nullptr &&
                   s_mon.window != nullptr && s_mon.last_frame != nullptr &&
                   s_mon.timedata != nullptr && s_mon.freqdata != nullptr);
    s_mon_proto = FTX_PROTOCOL_FT8;
    s_frame_pos = 0;

    if (s_mon_ready && proto != FTX_PROTOCOL_FT8) {
        if (monitor_reconfigure(&s_mon, &cfg)) {
            s_mon_proto = proto;
        }
    }
    return s_mon_ready;
}

static int split_tokens(const char* text, char tok[4][16]) {
    int count = 0;
    const char* p = text;
    while (*p && count < 4) {
        while (*p == ' ') p++;
        if (!*p) break;
        int len = 0;
        while (*p && *p != ' ' && len < 15) {
            tok[count][len++] = (char)toupper((unsigned char)*p++);
        }
        tok[count][len] = '\0';
        count++;
    }
    return count;
}

static uint32_t          s_msg_seq    = 0;

static void strip_call(const char* in, char* out, size_t out_len) {
    out[0] = '\0';
    if (!in) return;
    size_t j = 0;
    for (size_t i = 0; in[i] && j < out_len - 1; ++i) {
        char c = in[i];
        if (c == '<' || c == '>' || c == ' ') continue;
        out[j++] = (char)toupper((unsigned char)c);
    }
    out[j] = '\0';
}

// Extract the primary base callsign from a compound call (e.g. "DL1ABC/P" -> "DL1ABC", "TA2/DL1ABC" -> "DL1ABC")
static void extract_base_call(const char* stripped, char* out, size_t out_len) {
    out[0] = '\0';
    if (!stripped || !stripped[0]) return;
    const char* slash = strchr(stripped, '/');
    if (!slash) {
        strncpy(out, stripped, out_len - 1);
        out[out_len - 1] = '\0';
        return;
    }
    size_t len1 = (size_t)(slash - stripped);
    const char* part2 = slash + 1;
    size_t len2 = strlen(part2);
    const char* best = (len2 > len1) ? part2 : stripped;
    size_t best_len  = (len2 > len1) ? len2 : len1;
    if (best_len >= out_len) best_len = out_len - 1;
    memcpy(out, best, best_len);
    out[best_len] = '\0';
}

// Match two callsigns ignoring < > brackets, case, and optional prefix/suffix (e.g. TA2/DL1ABC or DL1ABC/P)
static bool calls_match(const char* a, const char* b) {
    char ca[16], cb[16];
    strip_call(a, ca, sizeof(ca));
    strip_call(b, cb, sizeof(cb));
    if (!ca[0] || !cb[0]) return false;
    if (strcmp(ca, cb) == 0) return true;
    char ba[16], bb[16];
    extract_base_call(ca, ba, sizeof(ba));
    extract_base_call(cb, bb, sizeof(bb));
    return (ba[0] && bb[0] && strcmp(ba, bb) == 0);
}

// Register a callsign in ft8_lib's hash table so Type-4 non-standard replies resolve <CALL> instead of <...>
static void seed_callsign_hash(const char* call) {
    char clean[16];
    strip_call(call, clean, sizeof(clean));
    if (strlen(clean) < 3) return;
    char dummy[32];
    snprintf(dummy, sizeof(dummy), "CQ %s KN41", clean);
    ftx_message_t tmp;
    ftx_message_init(&tmp);
    ftx_message_encode(&tmp, &s_hash_if, dummy);
}

static bool is_grid4(const char* s) {
    return strlen(s) == 4 &&
           s[0] >= 'A' && s[0] <= 'R' &&
           s[1] >= 'A' && s[1] <= 'R' &&
           isdigit((unsigned char)s[2]) &&
           isdigit((unsigned char)s[3]);
}

static bool is_snr_token(const char* s, bool* has_r, int8_t* val) {
    if (!s || !s[0]) return false;
    const char* p = s;
    bool r = false;
    if (*p == 'R' || *p == 'r') { r = true; p++; }
    if ((*p == '+' || *p == '-') && isdigit((unsigned char)p[1]) &&
        (p[2] == '\0' || (isdigit((unsigned char)p[2]) && p[3] == '\0'))) {
        int v = atoi(p);
        if (has_r) *has_r = r;
        if (val)   *val   = (int8_t)v;
        return true;
    }
    return false;
}

static bool is_rst3_token(const char* s) {
    return s && strlen(s) == 3 &&
           s[0] >= '1' && s[0] <= '5' &&
           s[1] >= '1' && s[1] <= '9' &&
           s[2] >= '1' && s[2] <= '9';
}

// Parse CQ messages cleanly, handling both "CQ CALL GRID" and directed "CQ DX CALL [GRID]" / "CQ POTA CALL"
static void parse_cq_tokens(char tok[4][16], int n, char* out_call, size_t call_len,
                            char* out_grid, size_t grid_len) {
    if (out_call && call_len > 0) out_call[0] = '\0';
    if (out_grid && grid_len > 0) out_grid[0] = '\0';
    if (n < 2) return;

    const char* raw_call = "";
    const char* raw_grid = "";
    if (n >= 4) {
        // "CQ DX DL1ABC JO31" or "CQ POTA W1AW FN31"
        raw_call = tok[2];
        raw_grid = is_grid4(tok[3]) ? tok[3] : "";
    } else if (n == 3) {
        if (is_grid4(tok[2])) {
            // Standard "CQ DL1ABC JO31"
            raw_call = tok[1];
            raw_grid = tok[2];
        } else {
            // Directed CQ without grid: "CQ DX DL1ABC" or "CQ EU TA2/W1AW"
            raw_call = tok[2];
        }
    } else {
        // "CQ DL1ABC"
        raw_call = tok[1];
    }

    if (out_call && call_len > 0) strip_call(raw_call, out_call, call_len);
    if (out_grid && grid_len > 0 && raw_grid[0]) {
        strncpy(out_grid, raw_grid, grid_len - 1);
        out_grid[grid_len - 1] = '\0';
    }
}

// Determine the proper QSO reply step for an incoming message directed to us
static bool classify_reply_step(const char* extra, bool r_prefix, QsoStep cur_step,
                                QsoStep* next_step, bool* is_rpt_out, int8_t* rpt_val_out,
                                bool* log_out, char* grid_out, size_t grid_len) {
    bool   has_r  = r_prefix;
    int8_t rpt    = 0;
    bool   is_rpt = is_snr_token(extra, &has_r, &rpt);
    if (r_prefix) has_r = true;

    if (is_rpt_out)  *is_rpt_out  = is_rpt;
    if (rpt_val_out) *rpt_val_out = rpt;
    if (log_out)     *log_out     = false;

    if (strcmp(extra, "RR73") == 0 || strcmp(extra, "RRR") == 0) {
        *next_step = QsoStep::SEND_73;
        if (log_out) *log_out = true;
        return true;
    }
    if (strcmp(extra, "73") == 0) {
        *next_step = QsoStep::IDLE;
        if (log_out) *log_out = true;
        return true;
    }
    if (is_rpt && has_r) {
        *next_step = QsoStep::SEND_RR73;
        if (log_out) *log_out = true;
        return true;
    }
    if (is_rpt && !has_r) {
        *next_step = QsoStep::SEND_RRPT;
        return true;
    }
    if (is_rst3_token(extra)) {
        // Contest-style 599 / R 599 exchange
        if (has_r) {
            *next_step = QsoStep::SEND_RR73;
            if (log_out) *log_out = true;
        } else {
            *next_step = QsoStep::SEND_RRPT;
        }
        return true;
    }
    if (is_grid4(extra)) {
        if (grid_out && grid_len > 0) {
            strncpy(grid_out, extra, grid_len - 1);
            grid_out[grid_len - 1] = '\0';
        }
        if (has_r) {
            *next_step = QsoStep::SEND_RR73;
            if (log_out) *log_out = true;
        } else {
            *next_step = QsoStep::SEND_RPT;
        }
        return true;
    }
    // Two-token call "<MY> <DX>" with no extra (e.g. non-standard callsign reply)
    if (extra[0] == '\0') {
        if (cur_step == QsoStep::SEND_RPT || cur_step == QsoStep::SEND_RRPT) {
            *next_step = QsoStep::SEND_RR73;
            if (log_out) *log_out = true;
        } else {
            *next_step = QsoStep::SEND_RPT;
        }
        return true;
    }
    // Fallback for any other direct message addressed to MYCALL so Auto-QSO never stalls
    *next_step = (cur_step == QsoStep::REPLY_GRID) ? QsoStep::SEND_RRPT : QsoStep::SEND_RPT;
    return true;
}

static int msg_priority(const Ft8DecodedMsg& m) {
    if (m.is_for_me) return 3;                      // Highest: calling or replying to ME
    if (m.is_cq && !m.is_worked_b4) return 2;       // Next: fresh CQ calls
    if (m.is_cq && m.is_worked_b4)  return 1;       // Next: Worked-B4 CQ calls
    return 0;                                       // Lowest: other QSO traffic
}

// Extract transmitting station's callsign from a decoded FT8/FT4 message for Worked-B4 lookup
static void extract_sender_call(const char* text, char* out_call, size_t out_len) {
    out_call[0] = '\0';
    char tok[4][16];
    int n = split_tokens(text, tok);
    if (n < 2) return;
    if (strcmp(tok[0], "CQ") == 0) {
        parse_cq_tokens(tok, n, out_call, out_len, nullptr, 0);
    } else {
        strip_call(tok[1], out_call, out_len);
    }
}

// Auto-QSO state progression when a decoded message is addressed to MYCALL
static void handle_qso_auto_advance(const Ft8DecodedMsg& m) {
    if (!m.is_for_me || !g_app.cfg.ft8_auto_seq) return;

    char tok[4][16];
    int n = split_tokens(m.text, tok);
    if (n < 2) return;

    char mycall[12];
    QsoStep cur_step;
    app_state_lock();
    strncpy(mycall, g_app.cfg.callsign, sizeof(mycall) - 1);
    mycall[sizeof(mycall) - 1] = '\0';
    cur_step = g_app.qso_step;
    app_state_unlock();

    // tok[0] must be addressed to MYCALL (ignoring < > brackets & prefix/suffix)
    if (!calls_match(tok[0], mycall)) return;

    char their[12];
    strip_call(tok[1], their, sizeof(their));
    if (!their[0] || strcmp(their, "...") == 0) return;

    // Handle optional separate "R" token (e.g. "TA1ABC W1AW R FN31" -> extra="FN31", r_prefix=true)
    bool r_prefix = false;
    const char* extra = "";
    if (n >= 4 && strcmp(tok[2], "R") == 0) {
        r_prefix = true;
        extra = tok[3];
    } else if (n >= 3) {
        extra = tok[2];
    }

    QsoStep next_step = QsoStep::IDLE;
    bool    is_rpt    = false;
    int8_t  rpt_val   = 0;
    bool    log_now   = false;
    char    new_grid[8] = {};

    if (!classify_reply_step(extra, r_prefix, cur_step, &next_step, &is_rpt, &rpt_val,
                             &log_now, new_grid, sizeof(new_grid))) {
        return;
    }

    bool advanced   = false;
    bool do_log     = false;
    char log_call[12] = {};
    char log_grid[8]  = {};
    int8_t log_rx = 0, log_tx = 0;

    app_state_lock();
    bool same_dx = (g_app.dx_call[0] != '\0' && calls_match(g_app.dx_call, their));
    // Advance if:
    //  - Reply is from our active/recent DX partner (even if we just finished sending RR73 & went IDLE), OR
    //  - TX is armed and we are calling CQ or still waiting for an initial reply (REPLY_GRID / empty dx_call)
    bool accept = same_dx ||
                  (g_app.ft8_tx_enabled &&
                   (g_app.qso_step == QsoStep::CALL_CQ ||
                    g_app.qso_step == QsoStep::REPLY_GRID ||
                    g_app.dx_call[0] == '\0'));

    if (accept) {
        if (!same_dx) {
            g_app.qso_logged = false;
            g_app.dx_grid[0] = '\0';
        }
        strncpy(g_app.dx_call, their, sizeof(g_app.dx_call) - 1);
        g_app.dx_call[sizeof(g_app.dx_call) - 1] = '\0';
        if (new_grid[0]) {
            strncpy(g_app.dx_grid, new_grid, sizeof(g_app.dx_grid) - 1);
            g_app.dx_grid[sizeof(g_app.dx_grid) - 1] = '\0';
        }
        g_app.dx_snr_rx = m.snr;
        if (is_rpt) g_app.dx_snr_tx = rpt_val;

        if (log_now && !g_app.qso_logged) {
            g_app.qso_logged = true;
            do_log = true;
            strncpy(log_call, g_app.dx_call, sizeof(log_call) - 1);
            strncpy(log_grid, g_app.dx_grid, sizeof(log_grid) - 1);
            log_rx = g_app.dx_snr_rx;
            log_tx = g_app.dx_snr_tx;
        }

        // Transmit in the OPPOSITE parity slot from the one we just decoded them in
        g_app.cfg.ft8_tx_even  = (m.slot_parity == 1);
        g_app.ft8_tx_cycles    = 0;
        g_app.qso_step         = next_step;
        g_app.ft8_tx_enabled   = (next_step != QsoStep::IDLE);
        g_app.ft8_selected_idx = 0; // Highlight calling station at top of priority list
        if (next_step == QsoStep::IDLE) {
            g_app.dx_call[0] = '\0';
        }
        advanced = true;
    }
    app_state_unlock();

    if (!advanced) return;

    seed_callsign_hash(their);
    ft8_engine_build_tx_message();

    char toast[36];
    if (next_step == QsoStep::IDLE) {
        snprintf(toast, sizeof(toast), "QSO Done: %s 73!", their);
    } else {
        snprintf(toast, sizeof(toast), "AUTO-> %.27s", g_app.ft8_tx_msg);
    }
    app_set_toast(toast, 2600);

    if (do_log && log_call[0]) {
        const char* mode_str = m.is_ft4 ? "FT4" : "FT8";
        storage_log_qso_adif(log_call, log_grid, g_app.radio_freq_hz,
                             mode_str, log_rx, log_tx);
    }
    if (do_log || next_step == QsoStep::IDLE) {
        cw_engine_alert_beep(true);
    }
}

static void push_decoded_msg(const Ft8DecodedMsg& m) {
    app_state_lock();
    Ft8DecodedMsg copy = m;
    copy.seq_id = ++s_msg_seq;
    g_app.ft8_msgs[g_app.ft8_msg_head] = copy;
    g_app.ft8_msg_head = (g_app.ft8_msg_head + 1) % FT8_MAX_HISTORY;
    if (g_app.ft8_msg_count < FT8_MAX_HISTORY) g_app.ft8_msg_count++;
    g_app.ft8_decoded_total++;
    if (copy.is_for_me) {
        g_app.ft8_selected_idx = 0; // Jump selection to top when someone calls/replies to us
    }
    g_app.ui_dirty = true;
    app_state_unlock();

    handle_qso_auto_advance(copy);
}

static float compute_median(float* arr, int n) {
    // Simple insertion sort for small n (<= FT8_MAX_DECODED_MSGS)
    for (int i = 1; i < n; ++i) {
        float key = arr[i];
        int j = i - 1;
        while (j >= 0 && arr[j] > key) {
            arr[j + 1] = arr[j];
            j--;
        }
        arr[j + 1] = key;
    }
    if (n & 1) return arr[n / 2];
    return 0.5f * (arr[n / 2 - 1] + arr[n / 2]);
}

// Run ft8_lib decode on the accumulated FT8 or FT4 slot waterfall
static void run_ftx_decode(uint8_t slot_parity) {
    int min_blocks = (s_mon_proto == FTX_PROTOCOL_FT4) ? 40 : 25;
    if (!s_mon_ready || s_mon.wf.num_blocks < min_blocks) return;

    g_app.ft8_decoding = true;
    g_app.ui_dirty = true;

    static ftx_candidate_t candidates[FT8_MAX_CANDIDATES];
    static uint16_t seen_hashes[FT8_MAX_DECODED_MSGS];
    static float    slot_dts[FT8_MAX_DECODED_MSGS];
    int seen_cnt = 0;

    bool     is_ft4  = (s_mon_proto == FTX_PROTOCOL_FT4);
    int      cand_cap = is_ft4 ? 60 : FT8_MAX_CANDIDATES;
    if (cand_cap > FT8_MAX_CANDIDATES) cand_cap = FT8_MAX_CANDIDATES;
    int num_cands = ftx_find_candidates(&s_mon.wf, cand_cap, candidates, 10);

    char mycall[12];
    uint8_t cur_band;
    app_state_lock();
    strncpy(mycall, g_app.cfg.callsign, sizeof(mycall) - 1);
    mycall[sizeof(mycall) - 1] = '\0';
    cur_band = g_app.cfg.band_idx;
    app_state_unlock();

    uint32_t utc_now = time_sync_utc_seconds();
    float    slot_s  = is_ft4 ? FT4_SLOT_TIME : FT8_SLOT_TIME;
    bool     cleared_cycle = false;
    bool     any_for_me    = false;
    uint32_t qso_before    = g_app.qso_logged_count;

    for (int i = 0; i < num_cands && seen_cnt < FT8_MAX_DECODED_MSGS; ++i) {
        // Guard TX slot deadline: if armed for the next slot and we already crossed into it
        // within 160 ms of the +0.48s TX start, stop decoding tail noise candidates immediately!
        if (g_app.ft8_tx_enabled) {
            uint8_t my_p  = g_app.cfg.ft8_tx_even ? 0 : 1;
            uint8_t cur_p = time_sync_slot_parity_for(slot_s);
            if (cur_p == my_p && time_sync_slot_elapsed_sec_for(slot_s) >= 0.32f) {
                break;
            }
        }

        const ftx_candidate_t* cand = &candidates[i];
        ftx_message_t message;
        ftx_decode_status_t status;
        if (!ftx_decode_candidate(&s_mon.wf, cand, FT8_LDPC_ITERATIONS, &message, &status)) {
            continue;
        }

        bool dup = false;
        for (int j = 0; j < seen_cnt; ++j) {
            if (seen_hashes[j] == message.hash) { dup = true; break; }
        }
        if (dup) continue;
        seen_hashes[seen_cnt] = message.hash;

        char text[FTX_MAX_MESSAGE_LENGTH + 2];
        ftx_message_offsets_t offsets;
        if (ftx_message_decode(&message, &s_hash_if, text, &offsets) != FTX_MESSAGE_RC_OK) {
            continue;
        }

        // Auto-clear previous cycle's decoded list seamlessly on the first fresh decode
        if (!cleared_cycle) {
            app_state_lock();
            g_app.ft8_msg_count    = 0;
            g_app.ft8_msg_head     = 0;
            g_app.ft8_selected_idx = 0;
            app_state_unlock();
            cleared_cycle = true;
        }

        float freq_hz = (s_mon.min_bin + cand->freq_offset + (float)cand->freq_sub / s_mon.wf.freq_osr) / s_mon.symbol_period;
        float dt_sec  = s_cap_start_s + (cand->time_offset + (float)cand->time_sub / s_mon.wf.time_osr) * s_mon.symbol_period - 0.5f;
        int snr_db    = (int)(cand->score * 0.5f - 24.0f);
        if (snr_db < -24) snr_db = -24;
        if (snr_db > +20) snr_db = +20;

        slot_dts[seen_cnt++] = dt_sec;

        char sender[12];
        extract_sender_call(text, sender, sizeof(sender));

        char tok_chk[4][16];
        int  ntok_chk = split_tokens(text, tok_chk);
        bool to_me    = (ntok_chk >= 2 && mycall[0] != '\0' && calls_match(tok_chk[0], mycall));

        Ft8DecodedMsg m = {};
        m.timestamp_sec = utc_now;
        m.snr           = (int8_t)snr_db;
        m.dt            = dt_sec;
        m.freq_hz       = (uint16_t)freq_hz;
        m.slot_parity   = slot_parity;
        m.is_ft4        = is_ft4;
        strncpy(m.text, text, sizeof(m.text) - 1);
        m.text[sizeof(m.text) - 1] = '\0';
        m.is_cq        = (strncmp(m.text, "CQ ", 3) == 0);
        m.is_for_me    = to_me || (mycall[0] != '\0' && strstr(m.text, mycall) != nullptr && !m.is_cq);
        m.is_worked_b4 = (sender[0] != '\0' && storage_is_worked_b4(sender, cur_band));
        if (m.is_for_me) any_for_me = true;

        push_decoded_msg(m);

        if ((i & 3) == 3) vTaskDelay(1);
    }

    // If this RX cycle had 0 decodes, still clear previous cycle's stale list!
    if (!cleared_cycle) {
        app_state_lock();
        g_app.ft8_msg_count    = 0;
        g_app.ft8_msg_head     = 0;
        g_app.ft8_selected_idx = 0;
        app_state_unlock();
    }

    // Update Auto-DT median offset for GPS-free clock synchronization
    if (seen_cnt > 0) {
        float med = compute_median(slot_dts, seen_cnt);
        app_state_lock();
        g_app.ft8_median_dt    = med;
        g_app.ft8_median_dt_ok = true;
        app_state_unlock();
    }

    // Play a single gentle attention beep if someone called/replied to us (and QSO-done chime didn't just play)
    if (any_for_me && g_app.qso_logged_count == qso_before) {
        cw_engine_alert_beep(false);
    }

    g_app.ft8_decoding = false;
    g_app.ui_dirty = true;
}

// Execute a full FT8 (79 sym @ 160ms) or FT4 (105 sym @ 48ms) TX via QMX+ CAT TA;
static void run_ftx_tx(bool is_ft4) {
    if (!qmx_usb_is_cat_ready()) {
        app_set_toast("TX Failed: No QMX+ CAT", 2000);
        g_app.ft8_tx_enabled = false;
        return;
    }

    char tx_text[36];
    float base_hz = 1500.0f;
    app_state_lock();
    strncpy(tx_text, g_app.ft8_tx_msg, sizeof(tx_text) - 1);
    tx_text[sizeof(tx_text) - 1] = '\0';
    base_hz = (float)g_app.cfg.ft8_tx_hz;
    app_state_unlock();

    if (tx_text[0] == '\0') return;

    ftx_message_t msg;
    ftx_message_init(&msg);
    if (ftx_message_encode(&msg, &s_hash_if, tx_text) != FTX_MESSAGE_RC_OK) {
        app_set_toast("FTx Encode Error!", 2200);
        g_app.ft8_tx_enabled = false;
        return;
    }

    uint8_t tones[FT4_NN]; // 105 >= 79
    int     num_sym;
    int64_t sym_us;
    float   tone_spacing;
    float   slot_sec;

    if (is_ft4) {
        ft4_encode(msg.payload, tones);
        num_sym      = FT4_NN;
        sym_us       = FT4_SYMBOL_US;
        tone_spacing = FT4_TONE_SPACING_HZ;
        slot_sec     = FT4_SLOT_TIME;
    } else {
        ft8_encode(msg.payload, tones);
        num_sym      = FT8_NN;
        sym_us       = 160000LL;
        tone_spacing = FT8_TONE_SPACING_HZ;
        slot_sec     = FT8_SLOT_TIME;
    }

    // Wait until standard TX start offset (+0.48s into the slot)
    while (time_sync_slot_elapsed_sec_for(slot_sec) < 0.48f &&
           g_app.ft8_tx_enabled && is_ftx_mode(g_app.cfg.mode)) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    if (!g_app.ft8_tx_enabled || !is_ftx_mode(g_app.cfg.mode)) return;

    g_app.ft8_tx_active    = true;
    g_app.ft8_tx_symbol    = 0;
    g_app.ft8_tx_total_sym = (uint8_t)num_sym;
    g_app.ui_dirty         = true;

    qmx_cat_tx_on();
    vTaskDelay(pdMS_TO_TICKS(5));

    const int64_t t_start_us = esp_timer_get_time();
    for (int sym = 0; sym < num_sym; ++sym) {
        if (!g_app.ft8_tx_enabled || g_app.swr_tripped ||
            !qmx_usb_is_cat_ready() || !is_ftx_mode(g_app.cfg.mode)) {
            break;
        }
        g_app.ft8_tx_symbol = (uint8_t)sym;
        float tone_hz = base_hz + (float)tones[sym] * tone_spacing;
        qmx_cat_set_tone(tone_hz);

        int64_t target_us = t_start_us + (int64_t)(sym + 1) * sym_us;
        while (true) {
            if (g_app.swr_tripped || !g_app.ft8_tx_enabled) break;
            int64_t rem = target_us - esp_timer_get_time();
            if (rem <= 0) break;
            if (rem > 12000) {
                vTaskDelay(pdMS_TO_TICKS((rem - 4000) / 1000));
            } else if (rem > 1000) {
                vTaskDelay(1);
            } else {
                delayMicroseconds((uint32_t)rem);
                break;
            }
        }
    }

    qmx_cat_tone_off_and_rx();

    bool retry_stopped = false;
    app_state_lock();
    g_app.ft8_tx_active = false;
    g_app.ft8_tx_symbol = 0;
    g_app.ft8_tx_cycles++;
    if (g_app.qso_step == QsoStep::SEND_73) {
        g_app.qso_step       = QsoStep::IDLE;
        g_app.ft8_tx_enabled = false;
        g_app.dx_call[0]     = '\0';
    } else if (g_app.qso_step == QsoStep::SEND_RR73) {
        // Standard WSJT-X behavior: stop TX after sending RR73 once; keep dx_call so if DX
        // missed our RR73 and repeats R-xx, Auto-QSO will automatically re-send RR73!
        g_app.qso_step       = QsoStep::IDLE;
        g_app.ft8_tx_enabled = false;
    } else if (g_app.cfg.ft8_retry_max > 0 && g_app.ft8_tx_cycles >= g_app.cfg.ft8_retry_max) {
        g_app.ft8_tx_enabled = false;
        g_app.qso_step       = QsoStep::IDLE;
        retry_stopped        = true;
    }
    g_app.ui_dirty = true;
    app_state_unlock();
    if (retry_stopped) {
        app_set_toast("TX Auto-Stopped (No Reply)", 2200);
    }
}

// Background FT8/FT4 DSP + Slot Scheduler Task (Core 0)
static void ftx_task(void* arg) {
    uint32_t last_slot    = 0xFFFFFFFFU;
    bool     decoded_this = false;
    bool     tx_done_this = false;

    // If a TX slot just ended cleanly, ensure s_frame_pos/monitor are fresh for the upcoming RX slot
    // Also detect any backward/forward clock jump (e.g. GPS TM; or Auto-DT) inside the same slot
    float prev_elapsed = -1.0f;

    while (true) {
        // Handle safe protocol switch (FT8 <-> FT4) on this task's thread
        if (s_reconfig_req) {
            s_reconfig_req = false;
            ftx_protocol_t target = s_target_proto;
            if (target != s_mon_proto || !s_mon_ready) {
                init_monitor_for_proto(target);
            } else if (s_mon_ready) {
                monitor_reset(&s_mon);
            }
            s_ring_tail   = s_ring_head;
            s_frame_pos   = 0;
            s_cap_start_s = 0.0f;
            s_cap_started = false;
            last_slot     = 0xFFFFFFFFU;
            prev_elapsed  = -1.0f;
            decoded_this  = false;
            tx_done_this  = false;
        }

        OpMode cur_mode = g_app.cfg.mode;
        if (!is_ftx_mode(cur_mode)) {
            s_ring_tail = s_ring_head;
            s_frame_pos = 0;
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        bool  is_ft4      = (cur_mode == OpMode::FT4);
        float slot_sec    = is_ft4 ? FT4_SLOT_TIME : FT8_SLOT_TIME;
        float dec_trig_s  = is_ft4 ? FT4_DECODE_TRIGGER_S : FT8_DECODE_TRIGGER_S;
        int   max_blocks  = is_ft4 ? FT4_MAX_BLOCKS : FT8_MAX_BLOCKS;
        int   block_size  = s_mon_ready ? s_mon.block_size : (is_ft4 ? 288 : 960);

        uint32_t cur_slot    = time_sync_slot_index_for(slot_sec);
        uint8_t  slot_parity = time_sync_slot_parity_for(slot_sec);
        float    elapsed     = time_sync_slot_elapsed_sec_for(slot_sec);

        if (cur_slot != last_slot || (prev_elapsed >= 0.0f && elapsed + 1.0f < prev_elapsed)) {
            last_slot     = cur_slot;
            decoded_this  = false;
            tx_done_this  = false;
            s_ring_tail   = s_ring_head;
            s_frame_pos   = 0;
            s_cap_start_s = 0.0f;
            s_cap_started = false;
            if (s_mon_ready) monitor_reset(&s_mon);
            g_app.ui_dirty = true;
        }
        prev_elapsed = elapsed;

        uint8_t my_parity = g_app.cfg.ft8_tx_even ? 0 : 1;
        float   tx_win_s  = is_ft4 ? 1.2f : 2.0f;
        if (g_app.ft8_tx_enabled && !tx_done_this && slot_parity == my_parity && elapsed < tx_win_s) {
            tx_done_this = true;
            run_ftx_tx(is_ft4);
            s_ring_tail = s_ring_head;
            s_frame_pos = 0;
            continue;
        }

        bool got_data = false;
        while (s_ring_tail != s_ring_head) {
            float sample = s_ring6k[s_ring_tail];
            s_ring_tail = (s_ring_tail + 1) % kFt8RingSize;
            got_data = true;

            if (!decoded_this && !g_app.ft8_tx_active && s_mon_ready && s_mon.wf.num_blocks < max_blocks) {
                s_frame_buf[s_frame_pos++] = sample;
                if (s_frame_pos >= block_size) {
                    if (!s_cap_started) {
                        s_cap_started = true;
                        float cur_el = time_sync_slot_elapsed_sec_for(slot_sec);
                        float block_dur = (float)block_size / (float)kFt8SampleRate;
                        float st = (cur_el > block_dur) ? (cur_el - block_dur) : 0.0f;
                        if (st > 3.0f) st = 3.0f;
                        s_cap_start_s = st;
                    }
                    monitor_process(&s_mon, s_frame_buf);
                    s_frame_pos = 0;
                }
            }
        }

        if (!decoded_this && !tx_done_this && elapsed >= dec_trig_s) {
            decoded_this = true;
            run_ftx_decode(slot_parity);
            if (s_mon_ready) monitor_reset(&s_mon);
            s_frame_pos   = 0;
            s_cap_start_s = 0.0f;
            s_cap_started = false;
        }

        if (!got_data) {
            vTaskDelay(pdMS_TO_TICKS(8));
        }
    }
}

} // namespace

bool ft8_engine_init() {
    s_ring6k = (float*)calloc(kFt8RingSize, sizeof(float));
    if (!s_ring6k) return false;

    ftx_protocol_t init_proto = (g_app.cfg.mode == OpMode::FT4)
                                    ? FTX_PROTOCOL_FT4
                                    : FTX_PROTOCOL_FT8;
    if (!init_monitor_for_proto(init_proto)) return false;

    seed_callsign_hash(g_app.cfg.callsign);
    ft8_engine_build_tx_message();
    xTaskCreatePinnedToCore(ftx_task, "ftx_dsp", 8192, nullptr, 2, nullptr, 0);
    return true;
}

void ft8_engine_reconfigure_protocol(OpMode mode) {
    if (!is_ftx_mode(mode)) return;
    s_target_proto = (mode == OpMode::FT4) ? FTX_PROTOCOL_FT4 : FTX_PROTOCOL_FT8;
    s_reconfig_req = true;
}

void ft8_engine_push_6k(const float* samples, size_t count) {
    if (!s_ring6k || !samples) return;
    // Slow, IMD-free auto-leveling (0..+30 dB) so quiet 24-bit QMX+ USB audio
    // sits squarely inside ft8_lib's 8-bit (-120..0 dBFS) waterfall window without clipping.
    static float s_env6k = 0.01f;
    for (size_t i = 0; i < count; ++i) {
        float x  = samples[i];
        float ax = fabsf(x);
        if (ax > s_env6k) s_env6k += 0.05f * (ax - s_env6k);      // Fast attack prevents strong-signal clip
        else              s_env6k += 0.00008f * (ax - s_env6k);   // ~2 s release keeps gain flat across symbols
        if (s_env6k < 0.0005f) s_env6k = 0.0005f;

        float g = 0.25f / s_env6k;
        if (g < 1.0f)  g = 1.0f;
        if (g > 32.0f) g = 32.0f;

        float y = x * g;
        if (y >  0.98f) y =  0.98f;
        if (y < -0.98f) y = -0.98f;

        uint32_t next = (s_ring_head + 1) % kFt8RingSize;
        if (next != s_ring_tail) {
            s_ring6k[s_ring_head] = y;
            s_ring_head = next;
        }
    }
}

const char* ft8_engine_cq_mod_str(uint8_t mod) {
    switch ((CqModifier)mod) {
        case CqModifier::DX:   return "DX";
        case CqModifier::POTA: return "POTA";
        case CqModifier::SOTA: return "SOTA";
        case CqModifier::NONE:
        default:               return "";
    }
}

void ft8_engine_cycle_cq_modifier() {
    app_state_lock();
    g_app.cfg.cq_modifier = (uint8_t)((g_app.cfg.cq_modifier + 1) % 4);
    uint8_t m = g_app.cfg.cq_modifier;
    app_state_unlock();

    storage_save_config(&g_app.cfg);
    ft8_engine_build_tx_message();

    char toast[28];
    const char* s = ft8_engine_cq_mod_str(m);
    if (s[0]) snprintf(toast, sizeof(toast), "CQ Type: CQ %s", s);
    else      snprintf(toast, sizeof(toast), "CQ Type: Standard CQ");
    app_set_toast(toast, 1800);
}

void ft8_engine_build_tx_message() {
    app_state_lock();
    const char* my   = g_app.cfg.callsign;
    const char* grid = g_app.cfg.grid;
    const char* dx   = g_app.dx_call;
    const char* mod  = ft8_engine_cq_mod_str(g_app.cfg.cq_modifier);
    int8_t      snr  = g_app.dx_snr_rx;

    switch (g_app.qso_step) {
        case QsoStep::IDLE:
        case QsoStep::CALL_CQ:
            if (mod[0] != '\0') {
                snprintf(g_app.ft8_tx_msg, sizeof(g_app.ft8_tx_msg), "CQ %s %s %s", mod, my, grid);
            } else {
                snprintf(g_app.ft8_tx_msg, sizeof(g_app.ft8_tx_msg), "CQ %s %s", my, grid);
            }
            break;
        case QsoStep::REPLY_GRID:
            snprintf(g_app.ft8_tx_msg, sizeof(g_app.ft8_tx_msg), "%s %s %s", dx, my, grid);
            break;
        case QsoStep::SEND_RPT:
            snprintf(g_app.ft8_tx_msg, sizeof(g_app.ft8_tx_msg), "%s %s %+03d", dx, my, (int)snr);
            break;
        case QsoStep::SEND_RRPT:
            snprintf(g_app.ft8_tx_msg, sizeof(g_app.ft8_tx_msg), "%s %s R%+03d", dx, my, (int)snr);
            break;
        case QsoStep::SEND_RR73:
            snprintf(g_app.ft8_tx_msg, sizeof(g_app.ft8_tx_msg), "%s %s RR73", dx, my);
            break;
        case QsoStep::SEND_73:
            snprintf(g_app.ft8_tx_msg, sizeof(g_app.ft8_tx_msg), "%s %s 73", dx, my);
            break;
    }
    g_app.ui_dirty = true;
    char my_copy[12], dx_copy[12];
    strncpy(my_copy, my, sizeof(my_copy) - 1); my_copy[sizeof(my_copy) - 1] = '\0';
    strncpy(dx_copy, dx, sizeof(dx_copy) - 1); dx_copy[sizeof(dx_copy) - 1] = '\0';
    app_state_unlock();
    seed_callsign_hash(my_copy);
    if (dx_copy[0]) seed_callsign_hash(dx_copy);
}

void ft8_engine_start_cq() {
    app_state_lock();
    g_app.dx_call[0]     = '\0';
    g_app.dx_grid[0]     = '\0';
    g_app.qso_logged     = false;
    g_app.qso_step       = QsoStep::CALL_CQ;
    g_app.ft8_tx_cycles  = 0;
    g_app.swr_tripped    = false;
    g_app.ft8_tx_enabled = true;
    app_state_unlock();
    ft8_engine_build_tx_message();
    app_set_toast(g_app.cfg.ft8_tx_even ? "CQ Armed (EVEN)" : "CQ Armed (ODD)", 2000);
}

int ft8_engine_get_sorted_msgs(Ft8DecodedMsg* out_msgs, int max_out) {
    if (!out_msgs || max_out <= 0) return 0;

    Ft8DecodedMsg tmp[FT8_MAX_HISTORY];
    int count = 0;

    app_state_lock();
    uint8_t flt = g_app.cfg.ft8_filter;
    int raw_count = (int)g_app.ft8_msg_count;
    if (raw_count > FT8_MAX_HISTORY) raw_count = FT8_MAX_HISTORY;
    int head = (int)g_app.ft8_msg_head;
    for (int i = 0; i < raw_count; ++i) {
        int ring_i = (head - 1 - i + FT8_MAX_HISTORY * 2) % FT8_MAX_HISTORY;
        const Ft8DecodedMsg& m = g_app.ft8_msgs[ring_i];
        // Filter modes: 0=ALL, 1=CQ (or calling me), 2=NEW (unworked CQ or calling me)
        if (flt == 1 && !m.is_for_me && !m.is_cq) continue;
        if (flt == 2 && !m.is_for_me && (!m.is_cq || m.is_worked_b4)) continue;
        tmp[count++] = m;
    }
    app_state_unlock();

    // Insertion sort by: higher priority first, then newer seq_id first
    for (int i = 1; i < count; ++i) {
        Ft8DecodedMsg key = tmp[i];
        int key_p = msg_priority(key);
        int j = i - 1;
        while (j >= 0) {
            int jp = msg_priority(tmp[j]);
            bool move = (jp < key_p) || (jp == key_p && tmp[j].seq_id < key.seq_id);
            if (!move) break;
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = key;
    }

    int n = (count < max_out) ? count : max_out;
    for (int i = 0; i < n; ++i) {
        out_msgs[i] = tmp[i];
    }
    return n;
}

void ft8_engine_reply_selected() {
    Ft8DecodedMsg sorted[FT8_MAX_HISTORY];
    int total = ft8_engine_get_sorted_msgs(sorted, FT8_MAX_HISTORY);
    int16_t sel_idx = g_app.ft8_selected_idx;

    if (total <= 0 || sel_idx < 0 || sel_idx >= total) {
        app_set_toast("No decoded station!", 1800);
        return;
    }

    const Ft8DecodedMsg& sel = sorted[sel_idx];

    char tok[4][16];
    int n = split_tokens(sel.text, tok);
    if (n < 2) return;

    char mycall[12];
    app_state_lock();
    strncpy(mycall, g_app.cfg.callsign, sizeof(mycall) - 1);
    mycall[sizeof(mycall) - 1] = '\0';
    app_state_unlock();

    char their[12] = {};
    char grid[8]   = {};
    QsoStep step   = QsoStep::REPLY_GRID;
    bool is_rpt    = false;
    int8_t rpt_val = 0;
    bool log_now   = false;

    if (strcmp(tok[0], "CQ") == 0) {
        parse_cq_tokens(tok, n, their, sizeof(their), grid, sizeof(grid));
        step = QsoStep::REPLY_GRID;
    } else if (calls_match(tok[0], mycall)) {
        // Replying directly to a station calling or sending a report to US!
        strip_call(tok[1], their, sizeof(their));
        bool r_prefix = false;
        const char* extra = "";
        if (n >= 4 && strcmp(tok[2], "R") == 0) { r_prefix = true; extra = tok[3]; }
        else if (n >= 3) { extra = tok[2]; }
        if (!classify_reply_step(extra, r_prefix, g_app.qso_step, &step, &is_rpt, &rpt_val,
                                 &log_now, grid, sizeof(grid))) {
            step = QsoStep::SEND_RPT;
        }
    } else {
        strip_call(tok[1], their, sizeof(their));
        if (n >= 3 && is_grid4(tok[2])) strncpy(grid, tok[2], sizeof(grid) - 1);
        step = QsoStep::REPLY_GRID;
    }
    if (!their[0] || strcmp(their, "...") == 0) return;

    bool do_log = false;
    app_state_lock();
    bool same_dx = (g_app.dx_call[0] != '\0' && calls_match(g_app.dx_call, their));
    if (!same_dx || step == QsoStep::REPLY_GRID) {
        g_app.qso_logged = false;
    }
    strncpy(g_app.dx_call, their, sizeof(g_app.dx_call) - 1);
    g_app.dx_call[sizeof(g_app.dx_call) - 1] = '\0';
    if (grid[0]) {
        strncpy(g_app.dx_grid, grid, sizeof(g_app.dx_grid) - 1);
        g_app.dx_grid[sizeof(g_app.dx_grid) - 1] = '\0';
    } else if (step == QsoStep::REPLY_GRID) {
        g_app.dx_grid[0] = '\0';
    }
    g_app.dx_snr_rx = sel.snr;
    if (is_rpt) g_app.dx_snr_tx = rpt_val;
    g_app.cfg.ft8_tx_even = (sel.slot_parity == 1);
    if (!g_app.cfg.ft8_hold_tx) {
        uint16_t hz = sel.freq_hz;
        if (hz < 250)  hz = 250;
        if (hz > 2750) hz = 2750;
        g_app.cfg.ft8_tx_hz = hz;
    }
    g_app.qso_step        = step;
    g_app.ft8_tx_cycles   = 0;
    g_app.swr_tripped     = false;
    g_app.ft8_tx_enabled  = (step != QsoStep::IDLE);
    if (log_now && !g_app.qso_logged) {
        g_app.qso_logged = true;
        do_log = true;
    }
    app_state_unlock();

    ft8_engine_build_tx_message();
    if (do_log) {
        storage_log_qso_adif(g_app.dx_call, g_app.dx_grid, g_app.radio_freq_hz,
                             sel.is_ft4 ? "FT4" : "FT8", g_app.dx_snr_rx, g_app.dx_snr_tx);
    }

    char toast[36];
    snprintf(toast, sizeof(toast), "TX(%c%s): %.23s",
             g_app.cfg.ft8_tx_even ? 'E' : 'O',
             g_app.cfg.ft8_auto_seq ? ",A" : ",M",
             g_app.ft8_tx_msg);
    app_set_toast(toast, 2400);
}

void ft8_engine_toggle_tx() {
    if (g_app.ft8_tx_enabled) {
        ft8_engine_stop_tx();
    } else {
        ft8_engine_start_cq();
    }
}

void ft8_engine_stop_tx() {
    bool was_armed  = g_app.ft8_tx_enabled;
    bool was_active = g_app.ft8_tx_active;
    app_state_lock();
    g_app.ft8_tx_enabled = false;
    g_app.qso_step       = QsoStep::IDLE;
    g_app.dx_call[0]     = '\0';
    g_app.ui_dirty       = true;
    app_state_unlock();
    if (was_active) {
        qmx_cat_tone_off_and_rx();
    }
    if (was_armed || was_active) {
        app_set_toast("TX Stopped", 1500);
    }
}

void ft8_engine_clear_messages() {
    app_state_lock();
    g_app.ft8_msg_count    = 0;
    g_app.ft8_msg_head     = 0;
    g_app.ft8_selected_idx = 0;
    g_app.ft8_median_dt_ok = false;
    g_app.ui_dirty         = true;
    app_state_unlock();
}

bool ft8_engine_apply_auto_dt() {
    app_state_lock();
    bool  ok  = g_app.ft8_median_dt_ok;
    float med = g_app.ft8_median_dt;
    app_state_unlock();

    if (!ok) {
        app_set_toast("Auto-DT: Wait for decode", 2000);
        return false;
    }

    // Clamp single correction to +/-2.5s for safety
    if (med > 2.5f) med = 2.5f;
    if (med < -2.5f) med = -2.5f;

    // Positive DT means signals arrived late relative to our clock -> our clock is EARLY -> nudge back (-med)
    // Wait: in ft8_lib, dt = (t_offset * 0.16) - 0.5; if our clock started late, signal appears earlier -> dt < 0 -> shift clock forward (-dt > 0)!
    int32_t delta_ms = (int32_t)(-med * 1000.0f);
    time_sync_nudge_ms(delta_ms);

    app_state_lock();
    g_app.ft8_median_dt_ok = false; // Require fresh decode before applying again
    g_app.time_from_qmx    = false;
    app_state_unlock();

    char toast[36];
    snprintf(toast, sizeof(toast), "Auto-DT Sync: %+.2fs", -med);
    app_set_toast(toast, 2500);
    return true;
}

bool ft8_engine_match_selected_tx_hz(uint16_t* out_hz) {
    Ft8DecodedMsg sorted[FT8_MAX_HISTORY];
    int total = ft8_engine_get_sorted_msgs(sorted, FT8_MAX_HISTORY);
    int16_t sel_idx = g_app.ft8_selected_idx;
    if (total <= 0 || sel_idx < 0 || sel_idx >= total) {
        return false;
    }
    uint16_t hz = sorted[sel_idx].freq_hz;
    if (hz < 250)  hz = 250;
    if (hz > 2750) hz = 2750;
    app_state_lock();
    g_app.cfg.ft8_tx_hz = hz;
    g_app.ui_dirty      = true;
    app_state_unlock();
    if (out_hz) *out_hz = hz;
    return true;
}
