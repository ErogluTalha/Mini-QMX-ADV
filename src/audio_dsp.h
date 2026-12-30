#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "config.h"

// Audio DSP Pipeline:
//   QMX+ USB UAC (48 kHz) -> Anti-aliasing 4:1 Decimator (12 kHz)
//     +-> 1024-pt Hann Real FFT -> 240-px Waterfall, Spectrum & 15s Peak-Hold Clear-TX Scanner
//     +-> CW Engine (12 kHz Goertzel narrowband Morse decoder)
//     +-> 2:1 Anti-aliasing Decimator (6 kHz) -> FT8/FT4 Engine (ft8_lib monitor)

bool audio_dsp_init();

// Hook passed to qmx_usb_host_init(); runs on USB host client task (fast & non-blocking)
void audio_dsp_on_usb_audio(const float* samples, size_t count, uint32_t sample_rate);

// Pop one newly computed 240-pixel waterfall row (values 0..255) for UI rendering.
bool audio_dsp_pop_waterfall_row(uint8_t out_row[SCREEN_W]);

// Copy the latest 240-pixel smoothed spectrum line (0..255) for the spectrum trace.
void audio_dsp_get_spectrum(uint8_t out_spec[SCREEN_W]);

// Scan the rolling 15-second peak-hold spectrum to find the quietest 50 Hz-wide TX slot (Hz).
// Returns optimal audio frequency in [min_hz .. max_hz] (rounded to nearest 25 Hz).
uint16_t audio_dsp_find_clear_tx_hz(uint16_t min_hz = 350, uint16_t max_hz = 2650);

// Immediately silence/flush RX audio monitor output (called when toggled OFF)
void audio_dsp_stop_rx_monitor();

// Set local Cardputer RX audio low-pass filter for SSB mode (0=1.8kHz, 1=2.4kHz, 2=2.8kHz)
void audio_dsp_set_ssb_lpf(uint8_t mode);
