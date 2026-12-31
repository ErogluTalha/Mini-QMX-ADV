#include "storage.h"
#include "time_sync.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <Preferences.h>
#include <SPI.h>
#include <SD.h>

namespace {

static Preferences s_prefs;
static SPIClass    s_sd_spi(FSPI);
static const char* kNvsNamespace = "qmx_ft8cw";
static const char* kAdifPath     = APP_SD_LOG_PATH;

// Debounced (lazy) NVS save state — avoids blocking SPI flash writes on rapid key presses
static bool        s_cfg_dirty    = false;
static uint32_t    s_cfg_dirty_ms = 0;

// Compact Worked-B4 cache (128 recent callsign+band pairs = ~1.8 KB RAM)
constexpr int kMaxB4 = 128;
struct B4Entry {
    char    call[12];
    uint8_t band_idx;
};
static B4Entry s_b4_cache[kMaxB4];
static int     s_b4_count = 0;
static int     s_b4_next  = 0;

// Map a frequency (MHz) to approximate QMX+ band index (0..kNumBands-1, or 0xFF if unknown)
static uint8_t freq_mhz_to_band(double mhz) {
    if (mhz >= 1.7 && mhz <= 2.1)   return 0;  // 160m
    if (mhz >= 3.4 && mhz <= 4.1)   return 1;  // 80m
    if (mhz >= 5.1 && mhz <= 5.6)   return 2;  // 60m
    if (mhz >= 6.9 && mhz <= 7.4)   return 3;  // 40m
    if (mhz >= 10.0 && mhz <= 10.2) return 4;  // 30m
    if (mhz >= 13.9 && mhz <= 14.5) return 5;  // 20m
    if (mhz >= 18.0 && mhz <= 18.2) return 6;  // 17m
    if (mhz >= 20.9 && mhz <= 21.6) return 7;  // 15m
    if (mhz >= 24.8 && mhz <= 25.0) return 8;  // 12m
    if (mhz >= 28.0 && mhz <= 29.8) return 9;  // 10m
    if (mhz >= 50.0 && mhz <= 54.0) return 10; // 6m
    return 0xFF;
}

// Extract an ADIF field like "<CALL:6>W1AW  " into out (case-insensitive tag)
static bool extract_adif_field(const char* line, const char* tag, char* out, size_t out_len) {
    out[0] = '\0';
    size_t tag_len = strlen(tag);
    const char* p = line;
    while ((p = strchr(p, '<')) != nullptr) {
        p++;
        if (strncasecmp(p, tag, tag_len) == 0 && p[tag_len] == ':') {
            int flen = atoi(p + tag_len + 1);
            const char* gt = strchr(p, '>');
            if (!gt || flen <= 0) return false;
            gt++;
            size_t take = (size_t)flen;
            size_t avail = strlen(gt);
            if (take > avail) take = avail;
            if (take >= out_len) take = out_len - 1;
            memcpy(out, gt, take);
            out[take] = '\0';
            // Trim trailing spaces
            while (take > 0 && out[take - 1] == ' ') out[--take] = '\0';
            return true;
        }
    }
    return false;
}

static void load_b4_from_sd() {
    if (!g_app.sd_mounted || !SD.exists(kAdifPath)) return;
    File f = SD.open(kAdifPath, FILE_READ);
    if (!f) return;

    char line[384];
    uint32_t total = 0;
    while (f.available()) {
        size_t n = f.readBytesUntil('\n', line, sizeof(line) - 1);
        line[n] = '\0';
        char call[16], freq[16];
        if (extract_adif_field(line, "CALL", call, sizeof(call))) {
            total++;
            uint8_t b = 0xFF;
            if (extract_adif_field(line, "FREQ", freq, sizeof(freq))) {
                b = freq_mhz_to_band(atof(freq));
            }
            storage_mark_worked(call, b);
        }
    }
    f.close();
    g_app.qso_logged_count = total;
}

} // namespace

static void ensure_adif_file_ready() {
    if (!g_app.sd_mounted) return;
    if (!SD.exists(APP_SD_DIR)) {
        SD.mkdir(APP_SD_DIR);
    }
    if (!SD.exists(kAdifPath)) {
        File f = SD.open(kAdifPath, FILE_WRITE);
        if (f) {
            f.println("Mini-QMX-ADV (Cardputer-Adv) ADIF Log");
            f.println("<ADIF_VER:5>3.1.4");
            f.println("<PROGRAMID:12>Mini-QMX-ADV");
            f.println("<EOH>");
            f.close();
        }
    }
}

void storage_init() {
    // Hold Cap LoRa SX1262 CS HIGH before mounting SD on shared SPI bus (SCK=40, MISO=39, MOSI=14)
    pinMode(CAP_LORA_CS_PIN, OUTPUT);
    digitalWrite(CAP_LORA_CS_PIN, HIGH);

    s_sd_spi.begin(SD_SPI_SCK_PIN, SD_SPI_MISO_PIN, SD_SPI_MOSI_PIN, SD_SPI_CS_PIN);
    if (SD.begin(SD_SPI_CS_PIN, s_sd_spi, 20000000)) {
        g_app.sd_mounted = true;
        if (!SD.exists(APP_SD_DIR)) {
            SD.mkdir(APP_SD_DIR);
        }
        // Seamless one-time migration of legacy root /qmx_log.adi -> /Mini-QMX-ADV/qmx_log.adi
        if (SD.exists("/qmx_log.adi") && !SD.exists(kAdifPath)) {
            if (!SD.rename("/qmx_log.adi", kAdifPath)) {
                File src = SD.open("/qmx_log.adi", FILE_READ);
                File dst = SD.open(kAdifPath, FILE_WRITE);
                if (src && dst) {
                    uint8_t buf[256];
                    while (src.available()) {
                        size_t n = src.read(buf, sizeof(buf));
                        if (n > 0) dst.write(buf, n);
                    }
                    src.close();
                    dst.close();
                    SD.remove("/qmx_log.adi");
                } else {
                    if (src) src.close();
                    if (dst) dst.close();
                }
            }
        }
        ensure_adif_file_ready();
        load_b4_from_sd();
    } else {
        g_app.sd_mounted = false;
    }
}

void storage_load_config(StationConfig* cfg) {
    strcpy(cfg->callsign, "TA1QMX");
    strcpy(cfg->grid, "KN41");
    cfg->qso_date[0]    = '\0';
    cfg->band_idx       = kDefaultBandIdx;
    cfg->mode           = OpMode::FT8;
    cfg->ft8_tx_hz      = 1500;
    cfg->cw_pitch_hz     = CW_DEFAULT_PITCH_HZ;
    cfg->cw_wpm          = CW_DEFAULT_WPM;
    cfg->cw_squelch      = 0;  // 0=Normal, 1=Strict, 2=Sensitive
    cfg->cw_view         = 0;  // 0=Decode, 1=Zero-Beat, 2..4=Morse Cheat Sheets 1..3
    cfg->ssb_step_idx    = 2;  // 1 kHz default SSB tuning step
    cfg->ssb_lpf_mode    = 1;  // 2.4 kHz default local RX audio LPF
    cfg->ssb_mic_gain    = SSB_MIC_GAIN_DEF;
    cfg->ssb_tx_comp     = 1;    // 0=OFF, 1=Norm, 2=DX
    cfg->ssb_tx_eq       = 0;    // 0=Flat, 1=DX (+4.5dB @ 2kHz)
    cfg->ssb_tx_gate     = true; // Noise gate ON by default
    cfg->wf_gain        = 25;
    cfg->wf_palette     = 0;  // 0=Classic (WSJT-X dark/gold), 1=Mono, 2=Green, 3=Rainbow
    cfg->wf_contrast    = 1;  // 0=Normal, 1=Sharp, 2=Ultra
    cfg->spk_volume     = 160;
    cfg->swr_limit_x100 = SWR_DEFAULT_LIMIT_X100;
    cfg->cq_modifier    = (uint8_t)CqModifier::NONE;
    cfg->wspr_power_dbm  = WSPR_DEFAULT_DBM;
    cfg->wspr_tx_hz      = WSPR_DEFAULT_HZ;
    cfg->wspr_hop_mode   = 0;
    cfg->ft8_filter      = 0;
    cfg->disp_brightness = 75;
    cfg->auto_dim_sec    = 0;
    cfg->ft8_auto_seq    = true;
    cfg->ft8_tx_even     = true;
    cfg->ft8_hold_tx     = true; // Default split-safe: keep TX freq locked on reply
    cfg->ft8_retry_max   = 5;    // Auto-stop TX after 5 cycles without reply (3/5/8/0=OFF)
    cfg->rx_audio_mon    = true;
    cfg->alert_beep      = true;
    cfg->gps_source      = 0; // 0=QMX+ GPS, 1=Cap GPS, 2=Auto
    cfg->sig_mode        = 0; // 0=OFF, 1=POTA, 2=SOTA
    cfg->sig_ref[0]      = '\0';
    memset(cfg->mem, 0, sizeof(cfg->mem));

    if (!s_prefs.begin(kNvsNamespace, true)) return;

    String call = s_prefs.getString("call", "TA1QMX");
    String grid = s_prefs.getString("grid", "KN41");
    String dt   = s_prefs.getString("date", "");
    strncpy(cfg->callsign, call.c_str(), sizeof(cfg->callsign) - 1);
    cfg->callsign[sizeof(cfg->callsign) - 1] = '\0';
    strncpy(cfg->grid, grid.c_str(), sizeof(cfg->grid) - 1);
    cfg->grid[sizeof(cfg->grid) - 1] = '\0';
    strncpy(cfg->qso_date, dt.c_str(), sizeof(cfg->qso_date) - 1);
    cfg->qso_date[sizeof(cfg->qso_date) - 1] = '\0';

    uint8_t b = s_prefs.getUChar("band", kDefaultBandIdx);
    cfg->band_idx = (b < kNumBands) ? b : kDefaultBandIdx;

    uint8_t m = s_prefs.getUChar("mode", 0);
    cfg->mode = (m <= (uint8_t)OpMode::SSB) ? (OpMode)m : OpMode::FT8;

    cfg->ft8_tx_hz = s_prefs.getUShort("ft8hz", 1500);
    if (cfg->ft8_tx_hz < 250 || cfg->ft8_tx_hz > 2750) cfg->ft8_tx_hz = 1500;

    cfg->cw_pitch_hz = s_prefs.getUShort("cwpitch", CW_DEFAULT_PITCH_HZ);
    if (cfg->cw_pitch_hz < CW_MIN_PITCH_HZ || cfg->cw_pitch_hz > CW_MAX_PITCH_HZ) {
        cfg->cw_pitch_hz = CW_DEFAULT_PITCH_HZ;
    }

    cfg->cw_wpm = s_prefs.getUChar("cwwpm", CW_DEFAULT_WPM);
    if (cfg->cw_wpm < CW_MIN_WPM || cfg->cw_wpm > CW_MAX_WPM) cfg->cw_wpm = CW_DEFAULT_WPM;

    cfg->cw_squelch = s_prefs.getUChar("cwsql", 0);
    if (cfg->cw_squelch > 2) cfg->cw_squelch = 0;

    cfg->cw_view = s_prefs.getUChar("cwview", 0);
    if (cfg->cw_view > 4) cfg->cw_view = 0;

    cfg->ssb_step_idx = s_prefs.getUChar("ssbstep", 2);
    if (cfg->ssb_step_idx > 4) cfg->ssb_step_idx = 2;

    cfg->ssb_lpf_mode = s_prefs.getUChar("ssblpf", 1);
    if (cfg->ssb_lpf_mode > 2) cfg->ssb_lpf_mode = 1;

    cfg->ssb_mic_gain = s_prefs.getUChar("micgn", SSB_MIC_GAIN_DEF);
    if (cfg->ssb_mic_gain < SSB_MIC_GAIN_MIN || cfg->ssb_mic_gain > SSB_MIC_GAIN_MAX) {
        cfg->ssb_mic_gain = SSB_MIC_GAIN_DEF;
    }

    cfg->ssb_tx_comp = s_prefs.getUChar("ssbcmp", 1);
    if (cfg->ssb_tx_comp > 2) cfg->ssb_tx_comp = 1;

    cfg->ssb_tx_eq = s_prefs.getUChar("ssbeq", 0);
    if (cfg->ssb_tx_eq > 1) cfg->ssb_tx_eq = 0;

    cfg->ssb_tx_gate = s_prefs.getBool("ssbgat", true);

    cfg->wf_gain = s_prefs.getUChar("wfgain", 25);
    if (cfg->wf_gain > 60) cfg->wf_gain = 25;

    cfg->wf_palette = s_prefs.getUChar("wfpal", 0);
    if (cfg->wf_palette > 3) cfg->wf_palette = 0;

    cfg->wf_contrast = s_prefs.getUChar("wfcon", 1);
    if (cfg->wf_contrast > 2) cfg->wf_contrast = 1;

    cfg->spk_volume     = s_prefs.getUChar("spkvol", 160);
    cfg->swr_limit_x100 = s_prefs.getUShort("swrlim", SWR_DEFAULT_LIMIT_X100);
    cfg->cq_modifier    = s_prefs.getUChar("cqmod", 0);
    if (cfg->cq_modifier > 3) cfg->cq_modifier = 0;

    cfg->wspr_power_dbm = s_prefs.getUChar("wsprdbm", WSPR_DEFAULT_DBM);
    cfg->wspr_tx_hz     = s_prefs.getUShort("wsprhz", WSPR_DEFAULT_HZ);
    if (cfg->wspr_tx_hz < 1400 || cfg->wspr_tx_hz > 1600) cfg->wspr_tx_hz = WSPR_DEFAULT_HZ;

    cfg->wspr_hop_mode = s_prefs.getUChar("whop", 0);
    if (cfg->wspr_hop_mode > 3) cfg->wspr_hop_mode = 0;

    cfg->ft8_filter = s_prefs.getUChar("ftxflt", 0);
    if (cfg->ft8_filter > 2) cfg->ft8_filter = 0;

    cfg->disp_brightness = s_prefs.getUChar("bright", 75);
    if (cfg->disp_brightness < 25 || cfg->disp_brightness > 100) cfg->disp_brightness = 75;

    cfg->auto_dim_sec = s_prefs.getUChar("adim", 0);
    if (cfg->auto_dim_sec != 0 && cfg->auto_dim_sec != 30 &&
        cfg->auto_dim_sec != 60 && cfg->auto_dim_sec != 120) {
        cfg->auto_dim_sec = 0;
    }

    cfg->ft8_auto_seq  = s_prefs.getBool("autoseq", true);
    cfg->ft8_tx_even   = s_prefs.getBool("even", true);
    cfg->ft8_hold_tx   = s_prefs.getBool("holdtx", true);
    cfg->ft8_retry_max = s_prefs.getUChar("ftxret", 5);
    if (cfg->ft8_retry_max != 0 && cfg->ft8_retry_max != 3 &&
        cfg->ft8_retry_max != 5 && cfg->ft8_retry_max != 8) {
        cfg->ft8_retry_max = 5;
    }
    cfg->rx_audio_mon  = s_prefs.getBool("rxaud", true);
    cfg->alert_beep    = s_prefs.getBool("abeep", true);
    cfg->gps_source    = s_prefs.getUChar("gpssrc", 0);
    if (cfg->gps_source > 2) cfg->gps_source = 0;
    cfg->sig_mode      = s_prefs.getUChar("sigmod", 0);
    if (cfg->sig_mode > 2) cfg->sig_mode = 0;
    String sref = s_prefs.getString("sigref", "");
    strncpy(cfg->sig_ref, sref.c_str(), sizeof(cfg->sig_ref) - 1);
    cfg->sig_ref[sizeof(cfg->sig_ref) - 1] = '\0';

    if (s_prefs.getBytesLength("memch") == sizeof(cfg->mem)) {
        s_prefs.getBytes("memch", cfg->mem, sizeof(cfg->mem));
        for (int i = 0; i < NUM_MEM_CHANNELS; ++i) {
            if (cfg->mem[i].valid && (cfg->mem[i].freq_hz < 1800000UL || cfg->mem[i].freq_hz > 54000000UL ||
                                      cfg->mem[i].mode > (uint8_t)OpMode::SSB)) {
                memset(&cfg->mem[i], 0, sizeof(MemChannel));
            }
        }
    }

    s_prefs.end();
}

static void write_sd_config_backup(const StationConfig* cfg) {
    if (!g_app.sd_mounted || !cfg || g_app.radio_tx || g_app.ssb_tx_active) return;
    if (!SD.exists(APP_SD_DIR)) SD.mkdir(APP_SD_DIR);
    File f = SD.open(APP_SD_CFG_BACKUP, FILE_WRITE);
    if (!f) return;
    f.printf("# Mini-QMX-ADV v%s Settings Backup\n", APP_VERSION);
    f.printf("callsign=%s\ngrid=%s\nqso_date=%s\nband_idx=%u\nmode=%u\n",
             cfg->callsign, cfg->grid, cfg->qso_date, (unsigned)cfg->band_idx, (unsigned)cfg->mode);
    f.printf("ft8_tx_hz=%u\nft8_auto_seq=%u\nft8_tx_even=%u\nft8_hold_tx=%u\nft8_retry_max=%u\nft8_filter=%u\ncq_modifier=%u\n",
             (unsigned)cfg->ft8_tx_hz, cfg->ft8_auto_seq ? 1U : 0U, cfg->ft8_tx_even ? 1U : 0U,
             cfg->ft8_hold_tx ? 1U : 0U, (unsigned)cfg->ft8_retry_max,
             (unsigned)cfg->ft8_filter, (unsigned)cfg->cq_modifier);
    f.printf("cw_wpm=%u\ncw_pitch=%u\ncw_squelch=%u\ncw_view=%u\n",
             (unsigned)cfg->cw_wpm, (unsigned)cfg->cw_pitch_hz,
             (unsigned)cfg->cw_squelch, (unsigned)cfg->cw_view);
    f.printf("ssb_step_idx=%u\nssb_lpf_mode=%u\nssb_mic_gain=%u\nssb_tx_comp=%u\nssb_tx_eq=%u\nssb_tx_gate=%u\n",
             (unsigned)cfg->ssb_step_idx, (unsigned)cfg->ssb_lpf_mode,
             (unsigned)cfg->ssb_mic_gain, (unsigned)cfg->ssb_tx_comp,
             (unsigned)cfg->ssb_tx_eq, cfg->ssb_tx_gate ? 1U : 0U);
    f.printf("wf_gain=%u\nwf_palette=%u\nwf_contrast=%u\nspk_volume=%u\ndisp_brightness=%u\nauto_dim_sec=%u\nrx_audio_mon=%u\nalert_beep=%u\n",
             (unsigned)cfg->wf_gain, (unsigned)cfg->wf_palette, (unsigned)cfg->wf_contrast,
             (unsigned)cfg->spk_volume, (unsigned)cfg->disp_brightness, (unsigned)cfg->auto_dim_sec,
             cfg->rx_audio_mon ? 1U : 0U, cfg->alert_beep ? 1U : 0U);
    f.printf("wspr_power_dbm=%u\nwspr_tx_hz=%u\nwspr_hop_mode=%u\n",
             (unsigned)cfg->wspr_power_dbm, (unsigned)cfg->wspr_tx_hz, (unsigned)cfg->wspr_hop_mode);
    f.printf("gps_source=%u\nswr_limit=%u\nsig_mode=%u\nsig_ref=%s\n",
             (unsigned)cfg->gps_source, (unsigned)cfg->swr_limit_x100,
             (unsigned)cfg->sig_mode, cfg->sig_ref);
    for (int i = 0; i < NUM_MEM_CHANNELS; ++i) {
        if (cfg->mem[i].valid) {
            f.printf("mem%d=%lu,%u,%u\n", i + 1, (unsigned long)cfg->mem[i].freq_hz,
                     (unsigned)cfg->mem[i].mode, (unsigned)cfg->mem[i].ssb_usb);
        }
    }
    f.close();
}

bool storage_restore_config_from_sd(StationConfig* cfg) {
    if (!cfg || !g_app.sd_mounted || !SD.exists(APP_SD_CFG_BACKUP)) return false;
    File f = SD.open(APP_SD_CFG_BACKUP, FILE_READ);
    if (!f) return false;

    int applied = 0;
    char line[96];
    while (f.available()) {
        size_t n = f.readBytesUntil('\n', line, sizeof(line) - 1);
        line[n] = '\0';
        while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == '\n' || line[n - 1] == ' ')) line[--n] = '\0';
        if (n == 0 || line[0] == '#') continue;

        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char* key = line;
        const char* val = eq + 1;

        if (strcmp(key, "callsign") == 0 && strlen(val) >= 3) {
            strncpy(cfg->callsign, val, sizeof(cfg->callsign) - 1);
            cfg->callsign[sizeof(cfg->callsign) - 1] = '\0';
            applied++;
        } else if (strcmp(key, "grid") == 0 && strlen(val) >= 4) {
            strncpy(cfg->grid, val, sizeof(cfg->grid) - 1);
            cfg->grid[sizeof(cfg->grid) - 1] = '\0';
            applied++;
        } else if (strcmp(key, "qso_date") == 0 && strlen(val) == 8) {
            strncpy(cfg->qso_date, val, sizeof(cfg->qso_date) - 1);
            cfg->qso_date[sizeof(cfg->qso_date) - 1] = '\0';
            applied++;
        } else if (strcmp(key, "band_idx") == 0) {
            int v = atoi(val); if (v >= 0 && v < (int)kNumBands) { cfg->band_idx = (uint8_t)v; applied++; }
        } else if (strcmp(key, "mode") == 0) {
            int v = atoi(val); if (v >= 0 && v <= (int)OpMode::SSB) { cfg->mode = (OpMode)v; applied++; }
        } else if (strcmp(key, "ft8_tx_hz") == 0) {
            int v = atoi(val); if (v >= 250 && v <= 2750) { cfg->ft8_tx_hz = (uint16_t)v; applied++; }
        } else if (strcmp(key, "ft8_auto_seq") == 0) {
            cfg->ft8_auto_seq = (atoi(val) != 0); applied++;
        } else if (strcmp(key, "ft8_tx_even") == 0) {
            cfg->ft8_tx_even = (atoi(val) != 0); applied++;
        } else if (strcmp(key, "ft8_hold_tx") == 0) {
            cfg->ft8_hold_tx = (atoi(val) != 0); applied++;
        } else if (strcmp(key, "ft8_retry_max") == 0) {
            int v = atoi(val); if (v == 0 || v == 3 || v == 5 || v == 8) { cfg->ft8_retry_max = (uint8_t)v; applied++; }
        } else if (strcmp(key, "ft8_filter") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 2) { cfg->ft8_filter = (uint8_t)v; applied++; }
        } else if (strcmp(key, "cq_modifier") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 3) { cfg->cq_modifier = (uint8_t)v; applied++; }
        } else if (strcmp(key, "cw_wpm") == 0) {
            int v = atoi(val); if (v >= CW_MIN_WPM && v <= CW_MAX_WPM) { cfg->cw_wpm = (uint8_t)v; applied++; }
        } else if (strcmp(key, "cw_pitch") == 0) {
            int v = atoi(val); if (v >= CW_MIN_PITCH_HZ && v <= CW_MAX_PITCH_HZ) { cfg->cw_pitch_hz = (uint16_t)v; applied++; }
        } else if (strcmp(key, "cw_squelch") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 2) { cfg->cw_squelch = (uint8_t)v; applied++; }
        } else if (strcmp(key, "cw_view") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 4) { cfg->cw_view = (uint8_t)v; applied++; }
        } else if (strcmp(key, "ssb_step_idx") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 4) { cfg->ssb_step_idx = (uint8_t)v; applied++; }
        } else if (strcmp(key, "ssb_lpf_mode") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 2) { cfg->ssb_lpf_mode = (uint8_t)v; applied++; }
        } else if (strcmp(key, "ssb_mic_gain") == 0) {
            int v = atoi(val); if (v >= SSB_MIC_GAIN_MIN && v <= SSB_MIC_GAIN_MAX) { cfg->ssb_mic_gain = (uint8_t)v; applied++; }
        } else if (strcmp(key, "ssb_tx_comp") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 2) { cfg->ssb_tx_comp = (uint8_t)v; applied++; }
        } else if (strcmp(key, "ssb_tx_eq") == 0) {
            cfg->ssb_tx_eq = (atoi(val) != 0) ? 1 : 0; applied++;
        } else if (strcmp(key, "ssb_tx_gate") == 0) {
            cfg->ssb_tx_gate = (atoi(val) != 0); applied++;
        } else if (strcmp(key, "wf_gain") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 60) { cfg->wf_gain = (uint8_t)v; applied++; }
        } else if (strcmp(key, "wf_palette") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 3) { cfg->wf_palette = (uint8_t)v; applied++; }
        } else if (strcmp(key, "wf_contrast") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 2) { cfg->wf_contrast = (uint8_t)v; applied++; }
        } else if (strcmp(key, "spk_volume") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 255) { cfg->spk_volume = (uint8_t)v; applied++; }
        } else if (strcmp(key, "disp_brightness") == 0) {
            int v = atoi(val); if (v >= 25 && v <= 100) { cfg->disp_brightness = (uint8_t)v; applied++; }
        } else if (strcmp(key, "auto_dim_sec") == 0) {
            int v = atoi(val); if (v == 0 || v == 30 || v == 60 || v == 120) { cfg->auto_dim_sec = (uint8_t)v; applied++; }
        } else if (strcmp(key, "rx_audio_mon") == 0) {
            cfg->rx_audio_mon = (atoi(val) != 0); applied++;
        } else if (strcmp(key, "alert_beep") == 0) {
            cfg->alert_beep = (atoi(val) != 0); applied++;
        } else if (strcmp(key, "wspr_power_dbm") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 60) { cfg->wspr_power_dbm = (uint8_t)v; applied++; }
        } else if (strcmp(key, "wspr_tx_hz") == 0) {
            int v = atoi(val); if (v >= 1400 && v <= 1600) { cfg->wspr_tx_hz = (uint16_t)v; applied++; }
        } else if (strcmp(key, "wspr_hop_mode") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 3) { cfg->wspr_hop_mode = (uint8_t)v; applied++; }
        } else if (strcmp(key, "gps_source") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 2) { cfg->gps_source = (uint8_t)v; applied++; }
        } else if (strcmp(key, "swr_limit") == 0) {
            int v = atoi(val); if (v == 0 || (v >= 150 && v <= 500)) { cfg->swr_limit_x100 = (uint16_t)v; applied++; }
        } else if (strcmp(key, "sig_mode") == 0) {
            int v = atoi(val); if (v >= 0 && v <= 2) { cfg->sig_mode = (uint8_t)v; applied++; }
        } else if (strcmp(key, "sig_ref") == 0) {
            strncpy(cfg->sig_ref, val, sizeof(cfg->sig_ref) - 1);
            cfg->sig_ref[sizeof(cfg->sig_ref) - 1] = '\0';
            applied++;
        } else if (strncmp(key, "mem", 3) == 0 && key[3] >= '1' && key[3] <= '8' && key[4] == '\0') {
            int idx = key[3] - '1';
            unsigned long fhz = 0;
            unsigned m = 0, usb = 1;
            if (sscanf(val, "%lu,%u,%u", &fhz, &m, &usb) == 3 &&
                fhz >= 1800000UL && fhz <= 54000000UL && m <= (unsigned)OpMode::SSB) {
                cfg->mem[idx].freq_hz = (uint32_t)fhz;
                cfg->mem[idx].mode    = (uint8_t)m;
                cfg->mem[idx].ssb_usb = (uint8_t)(usb ? 1 : 0);
                cfg->mem[idx].valid   = 1;
                applied++;
            }
        }
    }
    f.close();

    if (applied == 0) return false;
    storage_save_config(cfg);
    return true;
}

void storage_save_config(const StationConfig* cfg) {
    s_cfg_dirty = false;
    if (!s_prefs.begin(kNvsNamespace, false)) return;
    s_prefs.putString("call", cfg->callsign);
    s_prefs.putString("grid", cfg->grid);
    s_prefs.putString("date", cfg->qso_date);
    s_prefs.putUChar("band", cfg->band_idx);
    s_prefs.putUChar("mode", (uint8_t)cfg->mode);
    s_prefs.putUShort("ft8hz", cfg->ft8_tx_hz);
    s_prefs.putUShort("cwpitch", cfg->cw_pitch_hz);
    s_prefs.putUChar("cwwpm", cfg->cw_wpm);
    s_prefs.putUChar("cwsql", cfg->cw_squelch);
    s_prefs.putUChar("cwview", cfg->cw_view);
    s_prefs.putUChar("ssbstep", cfg->ssb_step_idx);
    s_prefs.putUChar("ssblpf", cfg->ssb_lpf_mode);
    s_prefs.putUChar("micgn", cfg->ssb_mic_gain);
    s_prefs.putUChar("ssbcmp", cfg->ssb_tx_comp);
    s_prefs.putUChar("ssbeq", cfg->ssb_tx_eq);
    s_prefs.putBool("ssbgat", cfg->ssb_tx_gate);
    s_prefs.putUChar("wfgain", cfg->wf_gain);
    s_prefs.putUChar("wfpal", cfg->wf_palette);
    s_prefs.putUChar("wfcon", cfg->wf_contrast);
    s_prefs.putUChar("spkvol", cfg->spk_volume);
    s_prefs.putUShort("swrlim", cfg->swr_limit_x100);
    s_prefs.putUChar("cqmod", cfg->cq_modifier);
    s_prefs.putUChar("wsprdbm", cfg->wspr_power_dbm);
    s_prefs.putUShort("wsprhz", cfg->wspr_tx_hz);
    s_prefs.putUChar("whop", cfg->wspr_hop_mode);
    s_prefs.putUChar("ftxflt", cfg->ft8_filter);
    s_prefs.putUChar("bright", cfg->disp_brightness);
    s_prefs.putUChar("adim", cfg->auto_dim_sec);
    s_prefs.putBool("autoseq", cfg->ft8_auto_seq);
    s_prefs.putBool("even", cfg->ft8_tx_even);
    s_prefs.putBool("holdtx", cfg->ft8_hold_tx);
    s_prefs.putUChar("ftxret", cfg->ft8_retry_max);
    s_prefs.putBool("rxaud", cfg->rx_audio_mon);
    s_prefs.putBool("abeep", cfg->alert_beep);
    s_prefs.putUChar("gpssrc", cfg->gps_source);
    s_prefs.putUChar("sigmod", cfg->sig_mode);
    s_prefs.putString("sigref", cfg->sig_ref);
    s_prefs.putBytes("memch", cfg->mem, sizeof(cfg->mem));
    s_prefs.end();
    write_sd_config_backup(cfg);
}

void storage_request_save_config() {
    s_cfg_dirty    = true;
    s_cfg_dirty_ms = millis();
}

void storage_poll_save(const StationConfig* cfg) {
    if (!s_cfg_dirty || !cfg || g_app.radio_tx || g_app.ssb_tx_active) return;
    if ((millis() - s_cfg_dirty_ms) >= 2000UL) {
        s_cfg_dirty = false;
        storage_save_config(cfg);
    }
}

void storage_flush_save(const StationConfig* cfg) {
    if (!s_cfg_dirty || !cfg) return;
    s_cfg_dirty = false;
    storage_save_config(cfg);
}

void storage_mark_worked(const char* call, uint8_t band_idx) {
    if (!call || !call[0]) return;
    char upper[12];
    size_t i = 0;
    for (; call[i] && i < sizeof(upper) - 1; ++i) {
        upper[i] = (char)toupper((unsigned char)call[i]);
    }
    upper[i] = '\0';

    for (int k = 0; k < s_b4_count; ++k) {
        if (s_b4_cache[k].band_idx == band_idx && strcmp(s_b4_cache[k].call, upper) == 0) {
            return;
        }
    }
    strncpy(s_b4_cache[s_b4_next].call, upper, sizeof(s_b4_cache[0].call) - 1);
    s_b4_cache[s_b4_next].call[sizeof(s_b4_cache[0].call) - 1] = '\0';
    s_b4_cache[s_b4_next].band_idx = band_idx;
    s_b4_next = (s_b4_next + 1) % kMaxB4;
    if (s_b4_count < kMaxB4) s_b4_count++;
}

bool storage_is_worked_b4(const char* call, uint8_t band_idx) {
    if (!call || !call[0]) return false;
    for (int k = 0; k < s_b4_count; ++k) {
        if ((s_b4_cache[k].band_idx == band_idx || s_b4_cache[k].band_idx == 0xFF) &&
            strcasecmp(s_b4_cache[k].call, call) == 0) {
            return true;
        }
    }
    return false;
}

static bool write_adif_record_to_sd(const char* dx_call, const char* dx_grid,
                                    uint32_t freq_hz, const char* mode_str,
                                    const char* rst_sent, const char* rst_rcvd,
                                    const char* qso_date, const char* time_on) {
    if (!g_app.sd_mounted) {
        app_set_toast("QSO Saved (RAM, No SD)", 2200);
        return false;
    }

    if (!SD.exists(APP_SD_DIR)) {
        SD.mkdir(APP_SD_DIR);
    }
    bool need_header = !SD.exists(kAdifPath);
    File f = SD.open(kAdifPath, FILE_APPEND);
    if (!f) {
        app_set_toast("SD Log Write Err", 2000);
        return false;
    }

    if (need_header) {
        f.println("Mini-QMX-ADV (Cardputer-Adv) ADIF Log");
        f.println("<ADIF_VER:5>3.1.4");
        f.println("<PROGRAMID:12>Mini-QMX-ADV");
        f.println("<EOH>");
    }

    char freq_mhz[16];
    snprintf(freq_mhz, sizeof(freq_mhz), "%.6f", (double)freq_hz / 1e6);

    uint8_t bidx = freq_mhz_to_band((double)freq_hz / 1e6);
    if (bidx >= kNumBands) bidx = (g_app.cfg.band_idx < kNumBands) ? g_app.cfg.band_idx : kDefaultBandIdx;
    const char* band_s = kBandPresets[bidx].name;

    const char* grid_s = dx_grid ? dx_grid : "";
    char grid_field[28] = {};
    if (grid_s[0] != '\0') {
        snprintf(grid_field, sizeof(grid_field), "<GRIDSQUARE:%u>%s ", (unsigned)strlen(grid_s), grid_s);
    }

    // ADIF 3.1.4 / TQSL (LoTW): FT4 is <MODE:4>MFSK <SUBMODE:3>FT4
    char mode_field[36];
    if (mode_str && strcmp(mode_str, "FT4") == 0) {
        snprintf(mode_field, sizeof(mode_field), "<MODE:4>MFSK <SUBMODE:3>FT4");
    } else {
        const char* ms = (mode_str && mode_str[0]) ? mode_str : "FT8";
        snprintf(mode_field, sizeof(mode_field), "<MODE:%u>%s", (unsigned)strlen(ms), ms);
    }

    const char* rs     = rst_sent ? rst_sent : "599";
    const char* rr     = rst_rcvd ? rst_rcvd : "599";
    const char* t_on   = (time_on && time_on[0]) ? time_on : "000000";

    char date_field[24] = {};
    if (qso_date && strlen(qso_date) == 8) {
        snprintf(date_field, sizeof(date_field), "<QSO_DATE:8>%s ", qso_date);
    }

    char sig_field[52] = {};
    if ((g_app.cfg.sig_mode == 1 || g_app.cfg.sig_mode == 2) && g_app.cfg.sig_ref[0] != '\0') {
        const char* sig_name = (g_app.cfg.sig_mode == 1) ? "POTA" : "SOTA";
        snprintf(sig_field, sizeof(sig_field), "<MY_SIG:4>%s <MY_SIG_INFO:%u>%s ",
                 sig_name, (unsigned)strlen(g_app.cfg.sig_ref), g_app.cfg.sig_ref);
    }

    char line[384];
    snprintf(line, sizeof(line),
             "<CALL:%u>%s %s<BAND:%u>%s <FREQ:%u>%s %s "
             "<RST_SENT:%u>%s <RST_RCVD:%u>%s %s<TIME_ON:6>%s "
             "<STATION_CALLSIGN:%u>%s <MY_GRIDSQUARE:%u>%s %s<EOR>",
             (unsigned)strlen(dx_call), dx_call,
             grid_field,
             (unsigned)strlen(band_s), band_s,
             (unsigned)strlen(freq_mhz), freq_mhz,
             mode_field,
             (unsigned)strlen(rs), rs,
             (unsigned)strlen(rr), rr,
             date_field,
             t_on,
             (unsigned)strlen(g_app.cfg.callsign), g_app.cfg.callsign,
             (unsigned)strlen(g_app.cfg.grid), g_app.cfg.grid,
             sig_field);

    f.println(line);
    f.close();

    char toast[36];
    if (qso_date && strlen(qso_date) == 8) {
        snprintf(toast, sizeof(toast), "Log %s %s ->SD", dx_call, qso_date);
    } else {
        snprintf(toast, sizeof(toast), "Logged %s (%s) -> SD!", dx_call, mode_str);
    }
    app_set_toast(toast, 2500);
    return true;
}

bool storage_flush_pending_qso(bool use_date) {
    PendingQsoLog p = {};
    app_state_lock();
    if (!g_app.pending_qso.valid) {
        app_state_unlock();
        return false;
    }
    p = g_app.pending_qso;
    g_app.pending_qso.valid = false;
    app_state_unlock();

    char dstr[10] = {};
    if (use_date) {
        if (!time_sync_format_date(dstr, sizeof(dstr))) {
            strncpy(dstr, g_app.cfg.qso_date, sizeof(dstr) - 1);
            dstr[sizeof(dstr) - 1] = '\0';
        }
    }
    return write_adif_record_to_sd(p.dx_call, p.dx_grid, p.freq_hz, p.mode_str,
                                   p.rst_sent, p.rst_rcvd, dstr, p.time_on);
}

bool storage_log_qso_adif(const char* dx_call, const char* dx_grid,
                          uint32_t freq_hz, const char* mode_str,
                          const char* rst_sent, const char* rst_rcvd) {
    if (!dx_call || !dx_call[0]) return false;

    g_app.qso_logged_count++;
    uint8_t b = freq_mhz_to_band((double)freq_hz / 1e6);
    if (b == 0xFF) b = g_app.cfg.band_idx;
    storage_mark_worked(dx_call, b);

    int hh, mm, ss, ms;
    time_sync_get_hms(&hh, &mm, &ss, &ms);
    char time_on[8];
    snprintf(time_on, sizeof(time_on), "%02d%02d%02d", hh, mm, ss);

    char dstr[10] = {};
    if (g_app.date_synced && time_sync_format_date(dstr, sizeof(dstr))) {
        return write_adif_record_to_sd(dx_call, dx_grid, freq_hz, mode_str,
                                       rst_sent, rst_rcvd, dstr, time_on);
    }

    // QMX+ GPS did not supply a date yet and user has not entered today's UTC date:
    // Queue this QSO and pop up the Post-QSO Date Entry overlay!
    if (g_app.pending_qso.valid) {
        storage_flush_pending_qso(false);
    }

    app_state_lock();
    PendingQsoLog& p = g_app.pending_qso;
    memset(&p, 0, sizeof(p));
    p.valid   = true;
    p.freq_hz = freq_hz;
    strncpy(p.dx_call,  dx_call,                    sizeof(p.dx_call)  - 1);
    strncpy(p.dx_grid,  dx_grid ? dx_grid : "",     sizeof(p.dx_grid)  - 1);
    strncpy(p.mode_str, mode_str ? mode_str : "FT8",sizeof(p.mode_str) - 1);
    strncpy(p.rst_sent, rst_sent ? rst_sent : "599",sizeof(p.rst_sent) - 1);
    strncpy(p.rst_rcvd, rst_rcvd ? rst_rcvd : "599",sizeof(p.rst_rcvd) - 1);
    strncpy(p.time_on,  time_on,                    sizeof(p.time_on)  - 1);

    // Pre-fill edit buffer with last known NVS date (if any) for quick 1-key Enter confirmation
    strncpy(g_app.edit_buf, g_app.cfg.qso_date, sizeof(g_app.edit_buf) - 1);
    g_app.edit_buf[sizeof(g_app.edit_buf) - 1] = '\0';
    g_app.edit_len = (uint8_t)strlen(g_app.edit_buf);
    g_app.overlay  = UiOverlay::PROMPT_QSO_DATE;
    g_app.ui_dirty = true;
    app_state_unlock();
    return true;
}

bool storage_log_qso_adif(const char* dx_call, const char* dx_grid,
                          uint32_t freq_hz, const char* mode_str,
                          int8_t rst_sent, int8_t rst_rcvd) {
    char rs[8], rr[8];
    snprintf(rs, sizeof(rs), "%+03d", (int)rst_sent);
    snprintf(rr, sizeof(rr), "%+03d", (int)rst_rcvd);
    return storage_log_qso_adif(dx_call, dx_grid, freq_hz, mode_str, rs, rr);
}

int storage_load_recent_qsos(AdifLogEntry* out_entries, int max_entries, uint32_t* total_out) {
    if (total_out) *total_out = 0;
    if (!out_entries || max_entries <= 0 || !g_app.sd_mounted || !SD.exists(kAdifPath)) {
        return 0;
    }

    File f = SD.open(kAdifPath, FILE_READ);
    if (!f) return 0;

    // Circular buffer of the last max_entries QSOs from the file
    int ring_head  = 0;
    int ring_count = 0;
    uint32_t total = 0;

    // Allocate temporary ring matching max_entries (max ~24 entries = ~1 KB)
    AdifLogEntry* ring = (AdifLogEntry*)calloc((size_t)max_entries, sizeof(AdifLogEntry));
    if (!ring) { f.close(); return 0; }

    char line[384];
    while (f.available()) {
        size_t n = f.readBytesUntil('\n', line, sizeof(line) - 1);
        line[n] = '\0';

        AdifLogEntry e = {};
        if (!extract_adif_field(line, "CALL", e.call, sizeof(e.call))) continue;
        extract_adif_field(line, "MODE",     e.mode,     sizeof(e.mode));
        if (strcmp(e.mode, "MFSK") == 0) {
            char sub[8] = {};
            if (extract_adif_field(line, "SUBMODE", sub, sizeof(sub)) && sub[0]) {
                strncpy(e.mode, sub, sizeof(e.mode) - 1);
                e.mode[sizeof(e.mode) - 1] = '\0';
            }
        }
        extract_adif_field(line, "FREQ",     e.freq_mhz, sizeof(e.freq_mhz));
        extract_adif_field(line, "RST_SENT", e.rst_sent, sizeof(e.rst_sent));
        extract_adif_field(line, "RST_RCVD", e.rst_rcvd, sizeof(e.rst_rcvd));
        extract_adif_field(line, "QSO_DATE", e.qso_date, sizeof(e.qso_date));
        extract_adif_field(line, "TIME_ON",  e.time_on,  sizeof(e.time_on));

        // Trim frequency string to 6 chars (e.g. "14.074")
        e.freq_mhz[6] = '\0';

        ring[ring_head] = e;
        ring_head = (ring_head + 1) % max_entries;
        if (ring_count < max_entries) ring_count++;
        total++;
    }
    f.close();

    // Output newest first
    for (int i = 0; i < ring_count; ++i) {
        int idx = (ring_head - 1 - i + max_entries * 2) % max_entries;
        out_entries[i] = ring[idx];
    }
    free(ring);

    if (total_out) *total_out = total;
    return ring_count;
}

bool storage_delete_qso_by_newest_idx(int newest_idx, char* deleted_call_out, size_t out_len) {
    if (deleted_call_out && out_len > 0) deleted_call_out[0] = '\0';
    if (newest_idx < 0 || !g_app.sd_mounted || !SD.exists(kAdifPath)) return false;

    // Pass 1: Count total QSO records in /qmx_log.adi
    uint32_t total = 0;
    {
        File f = SD.open(kAdifPath, FILE_READ);
        if (!f) return false;
        char line[384];
        while (f.available()) {
            size_t n = f.readBytesUntil('\n', line, sizeof(line) - 1);
            line[n] = '\0';
            char call[16];
            if (extract_adif_field(line, "CALL", call, sizeof(call))) {
                total++;
            }
        }
        f.close();
    }
    if (total == 0 || (uint32_t)newest_idx >= total) return false;

    uint32_t target_idx = total - 1U - (uint32_t)newest_idx;
    static const char* kTmpPath = APP_SD_LOG_TMP;
    if (SD.exists(kTmpPath)) SD.remove(kTmpPath);

    File src = SD.open(kAdifPath, FILE_READ);
    File dst = SD.open(kTmpPath, FILE_WRITE);
    if (!src || !dst) {
        if (src) src.close();
        if (dst) dst.close();
        if (SD.exists(kTmpPath)) SD.remove(kTmpPath);
        return false;
    }

    char line[384];
    uint32_t qso_idx = 0;
    bool deleted = false;
    while (src.available()) {
        size_t n = src.readBytesUntil('\n', line, sizeof(line) - 1);
        line[n] = '\0';
        // Strip trailing CR if present
        while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == '\n')) line[--n] = '\0';

        char call[16];
        if (extract_adif_field(line, "CALL", call, sizeof(call))) {
            if (qso_idx == target_idx) {
                deleted = true;
                if (deleted_call_out && out_len > 0) {
                    strncpy(deleted_call_out, call, out_len - 1);
                    deleted_call_out[out_len - 1] = '\0';
                }
                qso_idx++;
                continue; // Skip deleted QSO line
            }
            qso_idx++;
        }
        dst.println(line);
    }
    src.close();
    dst.close();

    if (!deleted) {
        SD.remove(kTmpPath);
        return false;
    }

    SD.remove(kAdifPath);
    if (!SD.rename(kTmpPath, kAdifPath)) {
        return false;
    }

    // Rebuild Worked-B4 cache & total counter cleanly from updated ADIF file
    s_b4_count = 0;
    s_b4_next  = 0;
    g_app.qso_logged_count = 0;
    load_b4_from_sd();
    return true;
}

bool storage_compute_qso_stats(AdifStats* out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!g_app.sd_mounted || !SD.exists(kAdifPath)) return false;

    File f = SD.open(kAdifPath, FILE_READ);
    if (!f) return false;

    char line[384];
    while (f.available()) {
        size_t n = f.readBytesUntil('\n', line, sizeof(line) - 1);
        line[n] = '\0';

        char call[16];
        if (!extract_adif_field(line, "CALL", call, sizeof(call))) continue;
        out->total++;

        char mode[10] = {};
        if (extract_adif_field(line, "MODE", mode, sizeof(mode))) {
            char sub[10] = {};
            if (strcmp(mode, "MFSK") == 0 && extract_adif_field(line, "SUBMODE", sub, sizeof(sub)) && strcmp(sub, "FT4") == 0) {
                out->ft4++;
            } else if (strcmp(mode, "FT8") == 0)      out->ft8++;
            else if (strcmp(mode, "FT4") == 0)        out->ft4++;
            else if (strcmp(mode, "CW") == 0)         out->cw++;
            else if (strcmp(mode, "SSB") == 0 || strcmp(mode, "USB") == 0 || strcmp(mode, "LSB") == 0) out->ssb++;
            else                                      out->other++;
        } else {
            out->other++;
        }

        char freq_s[16] = {};
        if (extract_adif_field(line, "FREQ", freq_s, sizeof(freq_s))) {
            uint8_t b = freq_mhz_to_band(atof(freq_s));
            if (b < kNumBands) out->band_counts[b]++;
        }
    }
    f.close();
    return true;
}
