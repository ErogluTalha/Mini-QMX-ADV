#pragma once
#include <stdbool.h>
#include <stdint.h>

// Cardputer-Adv Onboard ES8311 Microphone -> QMX+ UAC 1.0 OUT SSB Voice TX Engine
// Includes 6-stage Speech DSP, 700+1900 Hz Two-Tone PEP test, SD Voice Keyer (CQ1/CQ2),
// and 3-second local Mic DSP Test (record + speaker playback, zero RF TX).

void  ssb_tx_engine_init();
bool  ssb_tx_engine_start();
void  ssb_tx_engine_stop();
void  ssb_tx_engine_toggle();
void  ssb_tx_engine_toggle_tone();
bool  ssb_tx_engine_is_active();
bool  ssb_tx_engine_is_tone();

// Voice Keyer (slot 0 = CQ1, slot 1 = CQ2) & 5s Mic DSP Test
bool  ssb_vk_start_record(uint8_t slot);
bool  ssb_vk_start_play(uint8_t slot);
bool  ssb_vk_start_preview(uint8_t slot);
bool  ssb_vk_start_mic_test();
void  ssb_vk_stop();
bool  ssb_vk_delete(uint8_t slot);
float ssb_vk_get_duration_sec(uint8_t slot);
bool  ssb_vk_is_active();
