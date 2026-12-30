#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "app_state.h"

// QRP Labs QMX / QMX+ CAT Protocol Engine (Kenwood TS-480 / QMX extensions)
// Uses single USB-C CDC-ACM channel provided by qmx_usb_host.

void qmx_cat_init();

// Hook passed to qmx_usb_host_init() for incoming CAT data
void qmx_cat_on_rx_bytes(const uint8_t* data, size_t len);

// Raw CAT command helper (cmd should end with ';')
bool qmx_cat_send(const char* cmd);

// Basic radio control
bool qmx_cat_set_freq(uint32_t freq_hz);
bool qmx_cat_query_freq();
bool qmx_cat_set_mode(OpMode mode);     // FT8/FT4/WSPR -> MD6;, CW -> MD3;, SSB -> MD1;/MD2;
bool qmx_cat_query_mode();
bool qmx_cat_default_ssb_is_usb(uint32_t freq_hz);
bool qmx_cat_set_ssb_sideband(bool usb);// MD2; (USB) or MD1; (LSB)
bool qmx_cat_set_ssb_tx_source(uint8_t src); // SS0;=USB, SS1;=Two-Tone, SS2;=Ext Mic
bool qmx_cat_ssb_ptt(bool on);          // Safe SSB PTT: ON=(SS0;+TX;), OFF=(RX;+SS2;)
bool qmx_cat_set_cw_wpm(uint8_t wpm);   // KSnnn;
bool qmx_cat_send_cw_text(const char* text); // KY <text>;
bool qmx_cat_abort_cw();                // KY0; / RX;

// Telemetry & SWR protection guard
bool qmx_cat_query_smeter();            // SM; -> receiver S-meter (dB)
bool qmx_cat_query_swr();               // SW; -> TX SWR in hundredths (e.g. 121 = 1.21:1)
bool qmx_cat_check_swr_guard();         // Returns true if SWR exceeded limit and aborted TX!

// Direct FSK / FT8 / FT4 / WSPR keying via QMX+ TA command (Blackman-Harris shaped pure RF carrier!)
bool qmx_cat_tx_on();                   // TX;
bool qmx_cat_set_tone(float tone_hz);   // TAxxxx.xx;
bool qmx_cat_tone_off_and_rx();         // TA0; + 8ms envelope decay + RX;

// Synchronize ESP32 clock from QMX+ internal GPS/RTC via TM; with sub-second edge lock!
bool qmx_cat_sync_time_from_qmx();

// Periodic background poll (connect setup, S-meter on RX, SWR guard on TX, VFO sync)
void qmx_cat_poll();
