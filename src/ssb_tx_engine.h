#pragma once
#include <stdbool.h>

// Cardputer-Adv ES8311 Onboard Microphone -> QMX+ SSB Voice TX Engine
// Half-duplex: cleanly stops ES8311 Speaker before starting Mic, restores Speaker on stop.
// Uses double-buffered ping-pong DMA callback so zero audio frames are duplicated or shredded.
// Also provides a calibrated 700 + 1900 Hz Two-Tone SSB test signal (T key) over USB UAC OUT.

void ssb_tx_engine_init();
void ssb_tx_engine_toggle();
void ssb_tx_engine_toggle_tone();
bool ssb_tx_engine_start();
void ssb_tx_engine_stop();
bool ssb_tx_engine_is_active();
bool ssb_tx_engine_is_tone();
