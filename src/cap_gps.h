#pragma once
#include <stdbool.h>
#include <stdint.h>

// Optional M5Stack Cardputer-Adv Cap LoRa-1262 / GNSS (ATGM336H / AT6668) UART Driver
// Pins: GPIO 15 (RX <- GPS_TX), GPIO 13 (TX -> GPS_RX), GPIO 5 (LoRa CS held HIGH).
// Auto-detects 115200 / 9600 bps NMEA ($GNRMC / $GPRMC + $GNGGA / $GPGGA) and updates
// UTC Time, UTC Date (YYYYMMDD), and 4-char Maidenhead Grid automatically!
// When gps_source == 0 (QMX+ GPS only), UART1 stays completely powered off (0 CPU/RAM).

void cap_gps_init();
void cap_gps_apply_config();
void cap_gps_poll();
bool cap_gps_force_sync_toast();
const char* cap_gps_source_label(uint8_t src);
