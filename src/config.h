#pragma once
#include <stdint.h>
#include <stddef.h>

// ============================================================================
// M5Stack Cardputer-Adv Hardware Configuration
// ============================================================================
#define APP_NAME            "Mini-QMX-ADV"
#define APP_VERSION         "1.5.0.3"

// Display (ST7789V2 1.14" IPS)
#define SCREEN_W            240
#define SCREEN_H            135

// Layout regions (pixels)
#define UI_TOP_H            16      // 0..15: Mode, Freq, USB/TX, Batt, UTC Clock + Slot bar
#define UI_WF_Y             16      // 16..63: Waterfall + Spectrum (48 px)
#define UI_WF_H             48
#define UI_SPEC_H           10      // Top 10 px of waterfall region = mini spectrum line
#define UI_WF_ROWS          (UI_WF_H - UI_SPEC_H) // 38 scrolling waterfall rows
#define UI_DEC_Y            64      // 64..118: Decoder / QSO area (55 px)
#define UI_DEC_H            55
#define UI_BOT_Y            119     // 119..134: TX input / Softkey status bar (16 px)
#define UI_BOT_H            16

// Cardputer-Adv MicroSD SPI Pins & Dedicated App Storage Directory
#define SD_SPI_SCK_PIN      40
#define SD_SPI_MISO_PIN     39
#define SD_SPI_MOSI_PIN     14
#define SD_SPI_CS_PIN       12

#define APP_SD_DIR          "/Mini-QMX-ADV"
#define APP_SD_LOG_PATH     "/Mini-QMX-ADV/qmx_log.adi"
#define APP_SD_LOG_TMP      "/Mini-QMX-ADV/qmx_log.tmp"
#define APP_SD_CQ1_PATH     "/Mini-QMX-ADV/cq1.pcm"
#define APP_SD_CQ2_PATH     "/Mini-QMX-ADV/cq2.pcm"
#define APP_SD_MICTEST_PATH "/Mini-QMX-ADV/mic_test.pcm"
#define APP_SD_CFG_BACKUP   "/Mini-QMX-ADV/config_backup.txt"

// Optional Cardputer-Adv Cap LoRa-1262 / GNSS (ATGM336H / AT6668) UART Pins
#define CAP_GPS_RX_PIN      15   // Cap GPS_TX -> ESP32-S3 RX
#define CAP_GPS_TX_PIN      13   // Cap GPS_RX -> ESP32-S3 TX
#define CAP_LORA_CS_PIN     5    // Hold SX1262 CS HIGH so shared SD SPI bus stays clean

// ============================================================================
// Audio & DSP Configuration
// ============================================================================
#define QMX_USB_SAMPLE_RATE 48000
#define AUDIO_DECIMATION    4
#define DSP_SAMPLE_RATE     (QMX_USB_SAMPLE_RATE / AUDIO_DECIMATION) // 12000 Hz

// Waterfall FFT (1024-pt real FFT @ 12 kHz => 11.71875 Hz/bin)
#define WF_FFT_SIZE         1024
#define WF_FFT_HOP          512
#define WF_BIN_HZ           ((float)DSP_SAMPLE_RATE / (float)WF_FFT_SIZE) // 11.71875 Hz
#define WF_FT8_MIN_BIN      17      // ~199.2 Hz
#define WF_FT8_MAX_BIN      (WF_FT8_MIN_BIN + SCREEN_W - 1) // bin 256 => ~3000 Hz
#define WF_FT8_MIN_HZ       (WF_FT8_MIN_BIN * WF_BIN_HZ)
#define WF_FT8_MAX_HZ       (WF_FT8_MAX_BIN * WF_BIN_HZ)

// FT8 / FT4 Decoder Settings (tuned for ESP32-S3FN8 512KB internal SRAM, no PSRAM)
// At 6 kHz, time_osr=2, freq_osr=1 -> ~100 KB total monitor RAM, leaving ~75 KB free heap
#define FT8_F_MIN_HZ        200.0f
#define FT8_F_MAX_HZ        2800.0f
#define FT8_TIME_OSR        2
#define FT8_FREQ_OSR        1
#ifndef FT8_SLOT_TIME
#define FT8_SLOT_TIME       (15.0f)
#endif
#ifndef FT4_SLOT_TIME
#define FT4_SLOT_TIME       (7.5f)
#endif

#define FT8_MAX_BLOCKS      86      // 86 * 0.16s = 13.76s (FT8 TX = 12.64s)
#define FT8_DECODE_TRIGGER_S 13.10f // Trigger FT8 decode right after 12.64s+0.48s TX ends
#define FT8_TONE_SPACING_HZ 6.25f
#define FT8_NUM_SYMBOLS     79

#define FT4_MAX_BLOCKS      135     // 135 * 0.048s = 6.48s (FT4 TX = 5.04s)
#define FT4_DECODE_TRIGGER_S 5.60f  // Trigger FT4 decode right after 5.04s+0.48s TX ends
#define FT4_TONE_SPACING_HZ 20.833333f
#define FT4_NUM_SYMBOLS     105
#define FT4_SYMBOL_US       48000LL // 48 ms per FT4 symbol

#define FT8_MAX_HISTORY     32      // Decoded messages kept in scrollable ring

// WSPR-2 Beacon Settings (162 4-FSK symbols @ 1.46484375 Hz, 682.667 ms/sym, 2-min slot)
#define WSPR_NUM_SYMBOLS    162
#define WSPR_TONE_SPACING_HZ 1.46484375f
#define WSPR_SYMBOL_US      682667LL // 8192 / 12000 s
#define WSPR_DEFAULT_HZ     1500     // Center of 1400..1600 Hz WSPR audio passband
#define WSPR_DEFAULT_DBM    37       // 37 dBm = 5W (QMX+ nominal)

// CW Decoder / Keyer Settings
#define CW_DEFAULT_PITCH_HZ 700
#define CW_MIN_PITCH_HZ     400
#define CW_MAX_PITCH_HZ     1000
#define CW_DEFAULT_WPM      18
#define CW_MIN_WPM          8
#define CW_MAX_WPM          40
#define CW_FRAME_SAMPLES    96      // 8 ms frame @ 12000 Hz
#define CW_RX_BUF_LEN       256     // Decoded CW character ring buffer
#define CW_TX_BUF_LEN       128     // Typed CW message buffer

// QMX+ SWR Protection Guard
#define SWR_DEFAULT_LIMIT_X100 250  // 2.50:1 default BS170 protection trip

// QMX+ USB Identifiers (primary STM32 VID:PID; dynamic class matching also enabled)
#define QMX_USB_VID         0x0483
#define QMX_USB_PID         0x5740

// ============================================================================
// Standard QMX+ Band Presets (160m - 6m): FT8, FT4, CW, and WSPR dial freqs
// ============================================================================
struct BandPreset {
    const char* name;
    uint32_t ft8_hz;
    uint32_t ft4_hz;
    uint32_t cw_hz;
    uint32_t wspr_hz;
    uint32_t ssb_hz;
};

static const BandPreset kBandPresets[] = {
    { "160m",  1840000UL,  1840000UL,  1836000UL,  1836600UL,  1845000UL },
    { "80m",   3573000UL,  3575500UL,  3560000UL,  3568600UL,  3700000UL },
    { "60m",   5357000UL,  5357000UL,  5351500UL,  5287200UL,  5357000UL },
    { "40m",   7074000UL,  7047500UL,  7030000UL,  7038600UL,  7115000UL },
    { "30m",  10136000UL, 10140000UL, 10116000UL, 10138700UL, 10130000UL },
    { "20m",  14074000UL, 14080000UL, 14060000UL, 14095600UL, 14200000UL },
    { "17m",  18100000UL, 18104000UL, 18086000UL, 18104600UL, 18130000UL },
    { "15m",  21074000UL, 21140000UL, 21060000UL, 21094600UL, 21200000UL },
    { "12m",  24915000UL, 24919000UL, 24906000UL, 24924600UL, 24940000UL },
    { "10m",  28074000UL, 28180000UL, 28060000UL, 28124600UL, 28400000UL },
    { "6m",   50313000UL, 50318000UL, 50090000UL, 50293000UL, 50150000UL },
};
static constexpr size_t kNumBands = sizeof(kBandPresets) / sizeof(kBandPresets[0]);
static constexpr size_t kDefaultBandIdx = 5; // 20m

// SSB tuning steps and local Cardputer RX audio LPF cutoffs
static constexpr uint32_t kSsbStepsHz[5] = { 100UL, 500UL, 1000UL, 5000UL, 10000UL };
static constexpr uint16_t kSsbLpfHz[3]   = { 1800U, 2400U, 2800U };

// SSB Mic TX safety, Voice Keyer, Memory Channels & gain bounds
#define SSB_TX_TIMEOUT_MS   180000UL // 180 s auto-RX watchdog
#define SSB_MIC_GAIN_MIN    25
#define SSB_MIC_GAIN_MAX    200
#define SSB_MIC_GAIN_DEF    100
#define SSB_VK_MAX_SEC      8        // Max Voice Keyer CQ recording length (seconds)
#define SSB_MICTEST_SEC     5        // 5-second Mic DSP Test record-and-playback (SPACE stops early)
#define NUM_MEM_CHANNELS    8        // 8 quick frequency memory slots (M1..M8)

// RGB565 UI Color Palette (Ham Radio Dark Theme)
#define COL_BG          0x0000  // Pure black
#define COL_TOPBAR      0x10A4  // Deep slate navy
#define COL_BOTBAR      0x1082  // Dark charcoal
#define COL_BORDER      0x39E7  // Muted gray
#define COL_TEXT        0xEF7D  // Crisp off-white
#define COL_DIM         0x8410  // Dim gray
#define COL_B4          0x94B2  // Muted lavender-gray (Worked B4 dupe)
#define COL_CYAN        0x07FF  // Highlight cyan
#define COL_GREEN       0x07E0  // CQ / RX / Connected
#define COL_YELLOW      0xFFE0  // Cursor / Warning / Calling me
#define COL_ORANGE      0xFD20  // Active QSO / Notice / Practice
#define COL_MAGENTA     0xF81F  // FT4 / WSPR accent
#define COL_RED         0xF800  // TX / High SWR Alert
#define COL_SEL_BG      0x19E9  // Selected row highlight
