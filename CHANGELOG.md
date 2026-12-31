<p align="center">
  <strong>🇬🇧 English</strong> &nbsp;|&nbsp; <a href="CHANGELOG.tr.md">🇹🇷 Türkçe</a> &nbsp;·&nbsp; <a href="README.md">← Home</a>
</p>

# Changelog

This project uses a 4-digit version scheme: **`vMAJOR.MAJOR_UPDATE.FEATURE.BUGFIX`**
- **2nd digit** (`v1.X.0`): Major Update | **3rd digit** (`v1.3.Y`): Feature Addition | **4th digit** (`v1.3.0.Z`): Bugfix / Minor Change
Each release's compiled M5Launcher `.bin`, source snapshot, and `SHA256` checksum are archived permanently under `release/v<VERSION>/` without overwriting previous versions.

---

## [v1.5.1.1] - 2026-12-31
### Fixed (TQSL / LoTW ADIF 3.1.4 `<BAND>` Field & FT4 `<SUBMODE>`)
- **Added Required `<BAND>` Field to ADIF QSO Records ([src/storage.cpp](src/storage.cpp)):**
  - Automatically writes standard ADIF 3.1.4 `<BAND:N>` (e.g. `<BAND:3>40m`, `<BAND:3>20m`) derived from QSO frequency so **TQSL (LoTW)**, QRZ, and POTA/SOTA sign and import logs cleanly without `Invalid BAND ()` errors.
  - Omits empty `<GRIDSQUARE:0>` tags when the DX grid is unknown, and writes ADIF 3.1.4 compliant `<MODE:4>MFSK <SUBMODE:3>FT4` for FT4 QSOs (with backward-compatible Log Viewer & QSO Stats parsing).

---

## [v1.5.1] - 2026-12-31
### Added (Voice Keyer Preview, SD Settings Restore, POTA/SOTA ADIF & FT8 Hold TX / Auto-Retry)
- **Voice Keyer Local Preview (`P` in `K` Overlay) ([src/ssb_tx_engine.h](src/ssb_tx_engine.h), [src/ssb_tx_engine.cpp](src/ssb_tx_engine.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - Press **`P`** on `CQ1` or `CQ2` in the Voice Keyer overlay to listen to the DSP-processed recording through the Cardputer speaker / 3.5mm jack with **zero RF TX** before transmitting on air (`SPACE`/`ESC` aborts immediately).
- **One-Click SD Config Restore (`Menu → STA → SD Restore`) ([src/storage.h](src/storage.h), [src/storage.cpp](src/storage.cpp), [src/main.cpp](src/main.cpp)):**
  - Expanded `/Mini-QMX-ADV/config_backup.txt` to back up all station, DSP, UI, POTA/SOTA, FT8, WSPR, and `M1–M8` memory settings.
  - Added **`SD Restore (Backup)`** in `Menu → STA` to restore settings cleanly from SD into NVS and apply them immediately on any fresh or reset Cardputer-Adv.
- **POTA / SOTA ADIF Tagging (`Menu → STA → Act Mode` & `My Ref`) ([src/app_state.h](src/app_state.h), [src/storage.cpp](src/storage.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - Configure `Act Mode: OFF / POTA / SOTA` and `My Ref:` (e.g. `TR-0042`, `TA/MR-001`); when active, every logged QSO across FT8, FT4, CW, and SSB automatically includes `<MY_SIG:4>POTA/SOTA` and `<MY_SIG_INFO:N>...` for direct upload without manual editing.
- **FT8 / FT4 `Hold TX Freq` & Configurable `Auto-Retry` Limit (`Menu → FTx`) ([src/ft8_engine.cpp](src/ft8_engine.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - **`Hold TX` (`ON (Split)` default / `OFF (Follow RX)`):** Keeps your TX tone locked on your clear frequency when replying (`ON`), or automatically follows the selected station's RX frequency (`OFF`).
  - **`Auto-Retry` (`3 / 5 / 8 / OFF`, default `5` cycles):** Automatically stops TX and notifies `"TX Auto-Stopped (No Reply)"` when no response is received after the chosen number of cycles.

---

## [v1.5.0.3] - 2026-12-31
> **On-Air Hardware Verification (`31.12.2026`):** Field-tested on real **QMX+ & Cardputer-Adv** hardware across **FT8/FT4 decode**, **`/Mini-QMX-ADV/` SD ADIF logging**, **SSB Voice Keyer / 5s Mic DSP Test**, **VOX-Hangover Noise Gate**, **Cap LoRa+GPS**, and **Memory Channels** — verified stable and promoted (along with `v1.5.0`–`v1.5.0.2`) to recommended **`Tested / Stable`** release.

### Fixed (SSB Speech Noise Gate Syllable Chopping & 5s Mic DSP Test)
- **Upgraded SSB Adaptive Noise Gate to VOX-Hangover Voice Gate ([src/ssb_tx_engine.cpp](src/ssb_tx_engine.cpp)):**
  - Replaced the fast-closing zero-hold gate (which ratcheted `noise_floor` up during speech tails and chopped soft consonants like `"Wh-"` in `"Oscar Whiskey Oscar"`) with a **280 ms hangover hold timer**, ES8311-calibrated noise floor cap (`0.0006–0.0045`), ultra-slow silence-only adaptation, smooth `1 ms / 100 ms` gain ramp, and a natural `-16.5 dB` (`0.15`) closed floor.
- **Extended Mic DSP Test (Parrot) to 5 Seconds ([src/config.h](src/config.h), [src/ui_display.cpp](src/ui_display.cpp), [src/ssb_tx_engine.cpp](src/ssb_tx_engine.cpp)):**
  - Increased `SSB_MICTEST_SEC` from `3 s → 5 s` (with `SPACE` to stop early anytime) so full phonetic callsigns record cleanly without clipping the end.

---

## [v1.5.0.2] - 2026-12-31
### Fixed (FatFS Long File Names for `/Mini-QMX-ADV/` SD Directory & ADIF Logging)
- **Enabled FatFS Long File Names (`CONFIG_FATFS_LFN_HEAP=y`) ([sdkconfig.defaults](sdkconfig.defaults), [sdkconfig.cardputer-adv](sdkconfig.cardputer-adv)):**
  - ESP-IDF defaulted to `CONFIG_FATFS_LFN_NONE=y` (strict 8.3 filenames only), which silently rejected `SD.mkdir("/Mini-QMX-ADV")` (12 chars) and blocked writing `qmx_log.adi`, `config_backup.txt`, and Voice Keyer `.pcm` files.
- **Hardened SD Initialization & ADIF Log Creation ([src/storage.cpp](src/storage.cpp)):**
  - Holds Cap LoRa SX1262 CS (`GPIO 5`) `HIGH` before `SD.begin()` so the shared SPI bus mounts cleanly even with Cap LoRa+GPS attached.
  - Added copy-and-remove fallback for legacy `/qmx_log.adi` migration, pre-creates `/Mini-QMX-ADV/qmx_log.adi` with the ADIF 3.1.4 `<EOH>` header on first boot, and ensures `/Mini-QMX-ADV` exists before every QSO write.

---

## [v1.5.0.1] - 2026-12-31
### Fixed (`WARN: FTx Low RAM!` Boot Allocation & Contiguous DRAM Optimization)
- **Fixed `WARN: FTx Low RAM!` & FT8/FT4 Decoder Startup Failure ([src/main.cpp](src/main.cpp), [lib/ft8_lib/common/monitor.c](lib/ft8_lib/common/monitor.c)):**
  - Moved `ft8_engine_init()` ahead of `ui_init()` (49 KB display sprites) and `audio_dsp_init()` (18 KB FFT buffers), and allocated `wf.mag` first inside `monitor_init()`, guaranteeing a clean unfragmented contiguous DRAM block on ESP32-S3FN8 (no PSRAM).
  - Capped FT8 `monitor_init()` waterfall allocation from `93` blocks to `86` blocks (`FT8_DECODE_TRIGGER_S = 13.10 s` only uses 82 blocks), reclaiming **5.8 KB** of contiguous DRAM with zero decode impact.
- **Reclaimed ~10 KB Additional Static & Heap DRAM ([src/qmx_usb_host.cpp](src/qmx_usb_host.cpp), [src/ssb_tx_engine.cpp](src/ssb_tx_engine.cpp), [src/ft8_engine.cpp](src/ft8_engine.cpp)):**
  - Sized `kUacOutRingSize` (`2048 → 1024`, `-4 KB` static DRAM) and `kFt8RingSize` (`2048 → 1024`, `-4 KB` heap DRAM), moved `s_zeros` to Flash `.rodata` (`-960 B`), and reused `s_mic_buf` / in-place `s_mic_proc` conversion for SD Voice Keyer streaming (`-960 B`).
  - Added largest contiguous free block (`FreeK/MaxBlkK`) readout to `USB_DIAG` ([src/ui_display.cpp](src/ui_display.cpp)) and the boot splash screen.

---

## [v1.5.0] - 2026-12-30
### Added (SD `/Mini-QMX-ADV/` Folder, SSB Voice Keyer, Cap LoRa+GPS, Memory Channels & SSB QSO Log)
- **Dedicated SD Card App Directory (`/Mini-QMX-ADV/`) ([src/config.h](src/config.h), [src/storage.cpp](src/storage.cpp)):**
  - All SD storage files are now cleanly organized under `/Mini-QMX-ADV/`: `qmx_log.adi`, `cq1.pcm`, `cq2.pcm`, `mic_test.pcm`, and human-readable `config_backup.txt`.
  - Automatically migrates any existing root `/qmx_log.adi` into `/Mini-QMX-ADV/qmx_log.adi` on boot with zero data loss.
- **SSB Voice Keyer (CQ1 / CQ2) & 3-Second Mic DSP Test ([src/ssb_tx_engine.h](src/ssb_tx_engine.h), [src/ssb_tx_engine.cpp](src/ssb_tx_engine.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - Record up to 8 s DSP-processed 12 kHz mono CQ messages (`CQ1` / `CQ2`) directly to SD card (zero RF TX during recording, zero extra RAM), and transmit on air with **`1`** / **`2`** in SSB mode (or via **`K`** Voice Keyer overlay; `ESC`/`SPACE` aborts instantly).
  - Built-in **3-Second Mic DSP Test** records through the full 6-stage Speech DSP and plays back immediately through the speaker / 3.5mm jack without keying QMX+.
- **Cardputer-Adv Cap LoRa+GPS vs QMX+ GPS Selector (`Menu → STA → GPS Src`) ([src/cap_gps.h](src/cap_gps.h), [src/cap_gps.cpp](src/cap_gps.cpp), [src/time_sync.cpp](src/time_sync.cpp), [src/qmx_cat.cpp](src/qmx_cat.cpp)):**
  - Choose between **`QMX+ GPS`** (UART1 powered off, zero overhead), **`Cap LoRa+GPS`** (`GPIO 15` RX / `GPIO 13` TX, `LoRa CS=GPIO 5 HIGH`, `115200`/`9600` auto-baud NMEA `$GNRMC`/`$GPRMC`), or **`Auto (Cap/QMX)`**.
  - Valid Cap GNSS fix automatically updates **UTC Time**, **UTC Date**, and **4-char Maidenhead Grid**, displaying a green **`C`** clock badge in the top bar.
- **8 Quick Frequency Memory Channels (`M1–M8`) ([src/app_state.h](src/app_state.h), [src/storage.cpp](src/storage.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - Accessible from `Menu → GEN` and `Menu → SSB`; stores frequency, mode, and USB/LSB sideband in NVS (`Enter` load, `S` save current, `DEL` clear).
- **SSB Quick QSO Logging & Stats (`Q` in SSB / `Menu → SSB`) ([src/ui_display.cpp](src/ui_display.cpp), [src/storage.cpp](src/storage.cpp), [src/main.cpp](src/main.cpp)):**
  - Shared quick QSO logger supports SSB (`59/59`, `SSB` ADIF mode) alongside CW (`599/599`); `QSO Stats` now displays dedicated **`FT8 / FT4 / CW / SSB`** totals.

---

## [v1.4.0] - 2026-12-30
> **On-Air Hardware Verification (`30.12.2026`):** Field-tested on air on real **QMX+ & Cardputer-Adv** hardware across **SSB Voice (RX + Onboard Mic TX)**, **FT8**, **FT4**, **CW**, and **WSPR-2** — verified stable and promoted to recommended **`Tested / Stable`** release.

### Added (SSB Voice RX/TX, 6-Stage Speech DSP, 5-Tab Menu & FT8 Decode Boost)
- **Full Half-Duplex SSB Voice Mode over Single USB-C Cable ([src/ssb_tx_engine.cpp](src/ssb_tx_engine.cpp), [src/usb_fifo_override.c](src/usb_fifo_override.c), [src/qmx_usb_host.cpp](src/qmx_usb_host.cpp), [src/qmx_cat.cpp](src/qmx_cat.cpp)):**
  - Custom ESP32-S3 USB-OTG FIFO split (`92 RX / 16 NPTX / 92 PTX` via `--wrap=usb_dwc_hal_set_fifo_bias`) enables simultaneous **CDC CAT + UAC 1.0 IN + UAC 1.0 OUT** (48 kHz 24-bit stereo) over one USB-C cable.
  - Uses Cardputer-Adv's built-in **ES8311 microphone** (ping-pong DMA callback) and **speaker / 3.5mm jack** with safe half-duplex switching (`SPACE` toggle PTT, `SS0;/TX;` → `RX;/SS2;`), live Mic Gain (`[`/`]`, `25%–200%`), calibrated **`700 + 1900 Hz` 2-Tone PEP test (`T`)**, `180 s` timeout, and `30m` SSB TX block.
  - **6-Stage Real-Time Speech DSP (`12 kHz`):** 4th-order Butterworth HPF (`300/380 Hz`) + `2.7 kHz` LPF, toggleable **DX Presence EQ (`+4.5 dB @ 2 kHz`)**, **Adaptive Room-Noise Gate**, selectable **Speech Compressor (`OFF / Norm 3:1 / DX 6:1`)**, smooth `tanhf()` peak limiter, and **2nd-stage post-limiter `300–2700 Hz` bandpass**.
  - **Fixed Hybrid SSB Screen & Dedicated 5th `[SSB]` Menu Tab ([src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):** Live waterfall + large VFO + 24-segment Peak-Hold S-Meter + live TX Mic VU meter; expanded menu to **`GEN | FTx | CW | SSB | STA`** (`1–5` direct jump) with 7 dedicated SSB controls (`Sideband`, `Tune Step`, `RX Filter`, `Mic Gain`, `TX Comp`, `TX EQ`, `TX Gate`).
- **FT8 / FT4 Decode Capacity & Weak-Signal Boost ([platformio.ini](platformio.ini), [src/ft8_engine.cpp](src/ft8_engine.cpp)):**
  - Raised `FT8_MAX_CANDIDATES` (`40 → 90`, `60` on FT4), `FT8_LDPC_ITERATIONS` (`12 → 20`), and `FT8_MAX_DECODED_MSGS` (`24 → 32`).
  - Added IMD-free slow auto-leveling (`0..+30 dB`, fast attack / ~2 s release) on the 6 kHz FT8 input so low-level 24-bit QMX+ USB audio sits cleanly inside `ft8_lib`'s 8-bit waterfall range without clipping strong signals.

### Fixed & Hardened
- **CW `ESC` Auto-Message Abort ([src/qmx_cat.cpp](src/qmx_cat.cpp), [src/main.cpp](src/main.cpp), [src/app_state.h](src/app_state.h)):** Tracks queued QMX+ `KY` CW auto-message duration (`cw_tx_end_ms`) so pressing `ESC` immediately aborts the transmission (`KY0;`, `KY ;`, `KD0;`, `RX;`) instead of opening the menu.
- **SSB Speech-Gap SWR Debounce ([src/qmx_cat.cpp](src/qmx_cat.cpp)):** Filters brief false SWR bridge spikes during zero-power SSB speech gaps (requires 3 consecutive high readings during voice modulation) while keeping instant BS170 emergency trip at `>= 4.00:1`.
- **General Stability & Cleanup ([src/cw_engine.cpp](src/cw_engine.cpp), [src/ft8_engine.cpp](src/ft8_engine.cpp), [src/wspr_engine.cpp](src/wspr_engine.cpp), [src/storage.cpp](src/storage.cpp), [src/qmx_usb_host.cpp](src/qmx_usb_host.cpp)):** Moved `AlertBeep` to speaker ch 0 (eliminating RX monitor ch 1 clash), blocked speaker beeps/Tab/NVS/auto-dim during active TX, freed `uac_out_xfers` on USB disconnect, and unified ADIF read buffers to `288` bytes.

---

## [v1.3.1.3] - 2026-12-19
### Added & Improved (Zero-Load Ergonomics & Field UX Pack)
- **Debounced (Lazy) NVS Flash Saving ([src/storage.h](src/storage.h), [src/storage.cpp](src/storage.cpp), [src/main.cpp](src/main.cpp)):**
  - Rapid adjustments (`, / /`, `- / =`, `Fn+; / .`, `Fn+, / /`, palette/contrast/filter/squelch/RX Audio toggles) mark settings dirty and flush once after 2 s idle instead of writing all 26 NVS keys on every keypress (also flushed immediately on menu `Esc`). Eliminates micro-stutters and reduces SPI flash wear.
- **Menu & List Navigation Polish ([src/main.cpp](src/main.cpp), [src/ui_display.h](src/ui_display.h), [src/ui_display.cpp](src/ui_display.cpp)):**
  - Added top↔bottom wrap-around for `;` / `.` across `MENU`, `SELECT_BAND`, `CW_MACROS`, and `VIEW_LOG`.
  - Added direct **`1–4`** tab jumping inside `MENU` (**`GEN | FTx | CW | STA`**).
- **CW Field Speed Shortcuts ([src/cw_engine.h](src/cw_engine.h), [src/cw_engine.cpp](src/cw_engine.cpp), [src/main.cpp](src/main.cpp)):**
  - **`Fn+T` (Zero-Beat Auto-Tune):** When locked onto a CW signal, nudges QMX+ VFO via `FA;` by the measured error to center the signal in one keypress.
  - **`Fn+R` (Recall Last CW TX):** Restores the last transmitted CW message into the **`TX(WPM)>`** prompt without auto-sending (edit if needed, then press `Enter`).
  - **`Fn+S`:** Quick **`CW Squelch`** toggle (`Normal / Strict / Sensitive`) without opening the menu.
- **FT8/FT4 Capture-Start DT Accuracy Fix & `K` Match Shortcut ([src/ft8_engine.h](src/ft8_engine.h), [src/ft8_engine.cpp](src/ft8_engine.cpp), [src/main.cpp](src/main.cpp)):**
  - Flushes stale ring-buffer samples on slot boundaries and compensates DT using `s_cap_start_s` (actual elapsed start time of the first audio block), preventing false `-0.8..-1.0s` DT offsets after busy decodes or mid-slot GPS syncs.
  - Added **`K`** shortcut to snap FT8/FT4 TX audio offset to the currently selected decoded station's frequency (`TX -> xxxx Hz (Match)`).
- **Help & Keybar Updates ([src/ui_display.cpp](src/ui_display.cpp)):** Added the new shortcuts to `HELP` and rotating bottom keybar pages while keeping the 4-region main layout completely unchanged.

---

## [v1.3.1.2] - 2026-12-19
> **On-Air Hardware Verification (`19.12.2026`):** Field-tested on real **QMX+ & Cardputer-Adv** hardware — verified stable and promoted to recommended `Tested / Stable` release.

### Fixed (Isolate Startup Morse Splash from USB Host / CAT Initialization)
- **Splash Runs Before USB Host & CAT ([src/main.cpp](src/main.cpp)):**
  - Moved `cw_engine_play_splash_callsign()` to run completely **before** `qmx_usb_host_init()` and `cat_poll_task`, and flushed keyboard state after splash so USB Host/CAT never enumerates or sends CW commands while the startup Morse intro is playing.
- **Simplified Initial CW CAT Connect ([src/qmx_cat.cpp](src/qmx_cat.cpp)):**
  - Increased initial command spacing (`40 ms`) and kept clean `RX;` unkey on connect (reserving `KD0;` for `ESC` CW abort only).

---

## [v1.3.1.1] - 2026-12-19
### Fixed (QMX+ CW Stuck-TX on Power-On / USB Connect)
- **De-asserted USB CDC DTR/RTS on Connect ([src/qmx_usb_host.cpp](src/qmx_usb_host.cpp)):**
  - Changed `SET_CONTROL_LINE_STATE` from `DTR=1, RTS=1` (`0x0003`) to **`DTR=0, RTS=0` (`0x0000`)** so QMX+ `Key from USB DTR` / PTT never locks the radio into continuous TX when powered on or connected in CW mode.
- **Hardened CAT Connect & CW Abort Safety ([src/qmx_cat.cpp](src/qmx_cat.cpp)):**
  - Increased cold-boot CAT settle delay (`250 ms` → `400 ms`), added explicit **`KD0;`** + **`RX;`** safety unkey on connect in CW mode, sent `KS` only in CW mode, and enhanced `ESC` CW abort with **`KY0;`** + **`KD0;`** + **`RX;`**.

---

## [v1.3.1] - 2026-12-18
### Added & Improved (5-Channel Hann Goertzel CW DSP, Zero-Beat Needle & Morse Cheat Sheets)
- **Upgraded CW Decoder DSP ([src/cw_engine.cpp](src/cw_engine.cpp)):**
  - Removed the `±260 Hz` out-of-band noise reference that clashed with QMX+'s 300 Hz CW filter.
  - Replaced it with a **5-channel Hann-windowed narrow Goertzel filter bank** (`-80 / -40 / 0 / +40 / +80 Hz`, 16 ms window / 8 ms hop) with parabolic auto-tone lock and live Hz error tracking for the Zero-Beat meter.
  - Added in-band spectral tone concentration, temporal quiet-gap noise floor tracking, and **`<20 ms` QRN glitch rejection**; invalid/garbled Morse sequences are silently discarded (never printing `'*'`).
  - Added 3-level NVS-persisted **`CW Squelch`** (`Normal` / `Strict` / `Sensitive`) under `Menu → CW`.
- **Multi-View CW Screen (`Fn+C` & `Menu → CW → CW View`) ([src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - Keeps the yellow `TX(18W)>` input bar permanently fixed at the bottom while cycling the upper `240×44` pane across 5 views: **`Decode` → `Zero-Beat` → `Morse 1/3 (A-R)` → `Morse 2/3 (S-Z, 0-9)` → `Morse 3/3 (Q-Codes)`**.
  - **Zero-Beat View:** Live `-80..+80 Hz` frequency alignment needle (green inside `±15 Hz`), live scrolling dot/dash timing strip, and compact 4-macro reference.
  - Updated CW bottom keybar and `Keybindings Help` with **`Fn+C`**, and updated `CMakeLists.txt` project metadata to `Mini-QMX-ADV`.

---

## [v1.3.0.2] - 2026-12-16
> **On-Air Hardware Verification (`17.12.2026`):** Field-tested on real **QMX+ & Cardputer-Adv** hardware — verified stable and promoted to recommended `Tested / Stable` release.

### Improved (Single-Key FTx/WSPR + Matching `Fn+` Keys in CW)
- **Natural & Consistent Cross-Mode Shortcuts ([src/main.cpp](src/main.cpp), [src/ui_display.cpp](src/ui_display.cpp)):**
  - Shared actions (`X`: Clear RX, `B`: Band, `G`: GPS, `V`: RX Audio, `L`: Log, `W`: Waterfall Palette, `-`/`=`: Gain, `M`: Menu, `U`: USB Diag, `H`: Help) work as direct single keys (and optionally `Fn+`) in **FT8, FT4, and WSPR**, and use the exact same letters via **`Fn + <KEY>`** in typing-oriented **CW** mode.
  - Updated bottom keybar pages and `Keybindings Help` (`All(CW:Fn+)`) to reflect this layout.

---

## [v1.3.0.1] - 2026-12-16
### Improved (Unified `Fn+` Shortcut Standard & Menu Layout)
- **Unified Cross-Mode `Fn+` Shortcuts ([src/main.cpp](src/main.cpp), [src/ui_display.cpp](src/ui_display.cpp)):**
  - Standardized all shared actions across `FT8`, `FT4`, `CW`, and `WSPR`:
    - **`Fn+X`:** Clear RX Decode / Screen *(also clears decoded CW text immediately)*
    - **`Fn+B`:** Band Picker, **`Fn+G`:** GPS Time/Date Sync, **`Fn+V`:** Toggle RX Audio Monitor
    - **`Fn+L`:** View QSO Log, **`Fn+W`:** Waterfall Palette, **`Fn+-` / `Fn+=`:** Waterfall Gain
    - **`Fn+M`:** Settings Menu, **`Fn+U`:** USB Diagnostics, **`Fn+H`:** Keybindings Help
  - Reassigned CW manual QSO logging to **`Fn+Q`** so `Fn+L` (View Log) and `Fn+V` (RX Audio) remain consistent in every mode.
- **Menu & Help Screen Organization ([src/ui_display.cpp](src/ui_display.cpp)):**
  - Moved `Keybindings Help` from the `CW` tab into the **`GEN`** tab and refreshed the Help overlay and bottom keybar legends.

---

## [v1.3.0] - 2026-12-16
### Major Feature Release (Categorized Menu, Field QoL Bundle & Paged Keybar)
- **4-Tab Categorized Settings Menu ([src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - Replaced the long single list with 4 clean tabs: **`GEN` | `FTx` | `CW` | `STA`** (switch tabs instantly with `,` / `/` or `Tab`).
- **Animation-Free Rotating Bottom Keybar ([src/ui_display.cpp](src/ui_display.cpp)):**
  - Displays all mode shortcuts in crisp 3-second rotating pages (`FT8/FT4`, `CW`, `WSPR`) so no shortcut is hidden; changing station selection in FTx snaps immediately back to Page 1 to show distance & bearing.
- **Distance & Compass Azimuth + FT8/FT4 RX List Filter ([src/ui_display.cpp](src/ui_display.cpp), [src/ft8_engine.cpp](src/ft8_engine.cpp)):**
  - Real-time great-circle distance & bearing from your Maidenhead Grid to the selected station's Grid (e.g., **`1840km NW`**).
  - **`N`** key (or `Menu → FTx → RX Filter`) cycles **`ALL` / `CQ` / `NEW`** (unworked CQs only; stations calling you always remain pinned on top).
- **Attention & QSO-Done Alert Beep ([src/cw_engine.cpp](src/cw_engine.cpp), [src/ft8_engine.cpp](src/ft8_engine.cpp)):**
  - Controlled via `Menu → GEN → AlertBeep` on virtual speaker channel 1 (mixes cleanly without disturbing RX audio): single beep when someone calls you, two-tone chime on completed QSO.
- **WSPR-2 Multi-Band Hopping ([src/wspr_engine.cpp](src/wspr_engine.cpp)):**
  - Press **`O`** in WSPR mode (or `Menu → FTx → WSPR Hop`) to select **`OFF` / `40/30/20m` / `20/17/15/10m` / `80-10m(6B)`**; automatically advances to the next band and retunes QMX+ after each completed beacon.
- **Display Brightness & Auto-Dimmer ([src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - `Menu → GEN → Bright` (`25% / 50% / 75% / 100%`) and `Auto-Dim` (`OFF / 30s / 60s / 120s`); never dims during TX, and the first keypress safely wakes the backlight without triggering unintended TX.
- **QSO Statistics Overlay ([src/storage.cpp](src/storage.cpp), [src/ui_display.cpp](src/ui_display.cpp)):**
  - `Menu → STA → QSO Stats` displays total QSOs, mode breakdown (`FT8 / FT4 / CW`), and per-band counts directly from `/qmx_log.adi` with zero persistent heap cost (`L` jumps straight to the log viewer).

---

## [v1.2.4.6] - 2026-12-16
> **On-Air Hardware Verification (`16.12.2026`):** Verified stable on real **QMX+ & Cardputer-Adv** hardware.

### Added & Improved (CW TX WPM/Pitch Visual Feedback & Safe QSO Deletion)
- **CW TX Speed (WPM) & Pitch Feedback ([src/main.cpp](src/main.cpp), [src/ui_display.cpp](src/ui_display.cpp)):**
  - CW TX prompt line now permanently displays active TX speed: **`TX(18W)> ...`**.
  - Adjusting WPM (`Fn+;` / `Fn+.`) or Pitch (`Fn+,` / `Fn+/`) now shows instant bottom-bar toasts (`CW TX Speed: XX WPM`, `CW Pitch: XXX Hz`).
- **Safe QSO Deletion from ADIF Log Viewer ([src/storage.cpp](src/storage.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - Added 2-step **`DEL`** confirmation inside `View QSO Log`: first `DEL` highlights the row in red (`DEL <CALL>? [DEL]Yes [;/.]No`), second `DEL` atomically removes the entry from `/qmx_log.adi` and rebuilds the Worked-B4 cache (`;`/`.` or `Enter` cancels).

---

## [v1.2.4.5] - 2026-12-15
> **Hardware Verification (`16.12.2026`):** Live-tested on real **QMX+ & Cardputer-Adv** hardware across **FT8**, **FT4**, **CW**, and **WSPR-2** (including real beacon spots) — verified stable and solid.

### Added (Startup Morse Callsign Splash Reveal)
- **Progressive Big-Font Callsign & Morse Intro ([src/cw_engine.cpp](src/cw_engine.cpp), [src/main.cpp](src/main.cpp)):**
  - On startup, plays your configured callsign (`Menu → Callsign`) in Morse via the Cardputer-Adv speaker / 3.5mm output (min. 22 WPM), progressively revealing each letter in large font as its Morse finishes.
  - Press any key or `BtnA` anytime to skip immediately (skipped silently when `Spk Vol: 0%`).

---

## [v1.2.4.4] - 2026-12-15
### Changed (Project Rename — `Mini-QMX-ADV`)
- **Renamed Project & App to `Mini-QMX-ADV`:**
  - Updated splash screen (`APP_NAME`), Settings Menu title (`MINI-QMX-ADV`), ready toast, and ADIF header (`<PROGRAMID:12>Mini-QMX-ADV`) ([src/config.h](src/config.h), [src/main.cpp](src/main.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/storage.cpp](src/storage.cpp)).
  - Updated M5Launcher build outputs and GitHub Release asset naming to `Mini-QMX-ADV_v<VERSION>.bin` / `Mini-QMX-ADV.bin` ([scripts/post_build_m5launcher.py](scripts/post_build_m5launcher.py), [.github/workflows/build.yml](.github/workflows/build.yml)).

---

## [v1.2.4.3] - 2026-12-15
### Fixed & Improved (FT8/FT4 Decode Stall & Waterfall Palettes/Contrast)
- **Permanent Fix for FT8/FT4 Decode Stall Requiring Reboot ([lib/ft8_lib/common/monitor.c](lib/ft8_lib/common/monitor.c), [src/ft8_engine.cpp](src/ft8_engine.cpp), [src/time_sync.cpp](src/time_sync.cpp)):**
  - **Zero-fragmentation permanent FTx pool (`monitor_reconfigure`):** Replaced repeated ~78 KB `malloc/free` cycles on FT8 ↔ FT4 mode switches with a single permanent allocation reconfigured in-place.
  - **Fixed negative-offset slot lock:** `time_sync_slot_index_for()` no longer clamps negative time offsets to `0`, and `ftx_task()` resets cleanly on GPS `TM;` / `Auto-DT` clock jumps.
- **Waterfall Color Palettes & Contrast ([src/ui_display.cpp](src/ui_display.cpp), [src/audio_dsp.cpp](src/audio_dsp.cpp), [src/main.cpp](src/main.cpp), [src/storage.cpp](src/storage.cpp)):**
  - Added 4 selectable palettes (**`Classic`** default WSJT-X dark/gold, **`Mono`**, **`Green`**, **`Rainbow`**) and 3 contrast curves (**`Normal`**, **`Sharp`** default, **`Ultra`**), plus live `WF Gain` toast.

---

## [v1.2.4.2] - 2026-12-15
### Fixed & Added (FT8/FT4 Auto-QSO, Cycle Auto-Clear, TX Waterfall & ADIF Date)
- **ADIF `<QSO_DATE:8>` Support via QMX+ GPS `GP;` & Post-QSO Date Prompt ([src/qmx_cat.cpp](src/qmx_cat.cpp), [src/time_sync.cpp](src/time_sync.cpp), [src/storage.cpp](src/storage.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - Writes standard ADIF 3.1.4 `<QSO_DATE:8>YYYYMMDD` (LoTW / QRZ / ClubLog / eQSL compliant) and displays `MM/DD` in `View QSO Log`.
  - Queries QMX+ GPS date (`GP;`, firmware 1.04_004+) during time sync with automatic UTC midnight rollover; falls back to an automatic post-QSO `QSO DATE (YYYYMMDD) -> ADIF` prompt or `Menu → UTC Date`.
- **Auto-QSO Full-Automatic Sequencing Fixes ([src/ft8_engine.cpp](src/ft8_engine.cpp), [src/config.h](src/config.h), [src/ui_display.cpp](src/ui_display.cpp)):**
  - Fixed 3-token directed CQ parsing (`CQ DX <CALL>`, `CQ POTA <CALL>`), compound prefix callsign matching (`TA2/DL1ABC`), and `ft8_lib` hash table seeding for non-standard Type-4 callsigns.
  - Added TX slot deadline guard (`0.32s` before TX start), auto-stop after `RR73`/`73`, duplicate ADIF log prevention, and `AUTO`/`MAN` indicator on the bottom bar.
- **Per-Cycle RX List Auto-Clear & TX Waterfall Pause ([src/ft8_engine.cpp](src/ft8_engine.cpp), [src/audio_dsp.cpp](src/audio_dsp.cpp), [src/ui_display.cpp](src/ui_display.cpp)):**
  - Cleanly refreshes the decoded list each FT8/FT4 cycle and pauses waterfall DSP during TX with a dedicated `TX ACTIVE - WATERFALL PAUSED` banner (tone + live SWR).

---

## [v1.2.4.1] - 2026-12-15
### Fixed (FT8/FT4 Field Test Hotfix)
- **Fixed Auto-QSO Report Advancement ([src/ft8_engine.cpp](src/ft8_engine.cpp)):** Properly advances through `R-xx → RR73 → 73` on incoming reports and when pressing `Enter` on a station replying to you.
- **Priority-Sorted RX List ([src/ft8_engine.cpp](src/ft8_engine.cpp), [src/ui_display.cpp](src/ui_display.cpp)):** Sorts decoded messages as **1) Calling/Replying to Me (Yellow)** → **2) New CQ (Green)** → **3) Worked-B4 CQ (`*`)** → **4) Other**.
- **Auto-Clear on Mode/Band Switch & Auto-Baseline Waterfall ([src/main.cpp](src/main.cpp), [src/audio_dsp.cpp](src/audio_dsp.cpp)):** Clears stale FT8/FT4 messages when switching modes/bands and tracks the 25th-percentile noise floor per frame.

---

## [v1.2.4] - 2026-12-15
### Improved
- **RX Audio Monitor AGC Gain Boosted to `+72 dB` ([src/audio_dsp.cpp](src/audio_dsp.cpp)):** Lowered noise floor threshold to `-88 dBFS` and increased max gain to `4000×` (`+72 dB`) so even antenna-disconnected `-79 dBFS` QMX+ audio is clearly audible while strong signals compress smoothly.

---

## [v1.2.3] - 2026-12-15
### Improved
- **RX Audio Monitor Digital AGC (+54 dB) & Soft Limiter ([src/audio_dsp.cpp](src/audio_dsp.cpp), [src/ui_display.cpp](src/ui_display.cpp)):** Added fast-attack/slow-release digital AGC, removed redundant I2C `setVolume()` calls per audio packet, and added live peak audio dB (`Pk:-xxdB`) to USB Diagnostics.

---

## [v1.2.2] - 2026-12-15
### Added
- **Live RX Audio Monitor — Speaker / 3.5mm Jack ([src/audio_dsp.cpp](src/audio_dsp.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):** Routes decimated 12 kHz QMX+ USB RX audio to the Cardputer-Adv ES8311 speaker / 3.5mm jack (~25 ms latency) with NVS-persisted toggle and auto-mute during TX / CW practice.

---

## [v1.2.1] - 2026-12-14
### Fixed (Direct QMX+ USB-C Host Connection!)
- **Solved QMX+ Composite USB-C Enumeration ([platformio.ini](platformio.ini), [sdkconfig.defaults](sdkconfig.defaults), [src/qmx_usb_host.cpp](src/qmx_usb_host.cpp)):**
  - Switched to hybrid **Arduino + ESP-IDF 5.4** build with custom `sdkconfig.defaults`: `CONFIG_USB_HOST_CONTROL_TRANSFER_MAX_SIZE=2048` (fixes >256 B composite CDC+UAC descriptor truncation), `CONFIG_USB_HOST_HW_BUFFER_BIAS_IN=y`, `CONFIG_ESP_CONSOLE_SECONDARY_NONE=y`, and QMX+ STM32F446-friendly reset timings.
  - Added startup scan for already-attached USB devices and conditional UAC `SET_CUR`.
### Added
- **Live USB Host Diagnostics Overlay (`USB Host Diagnostics`):** Real-time 4 Hz view of USB Host status, `VID:PID`, config descriptor size, CDC/UAC endpoints, audio packet counters, and CAT RX/TX byte counters.

---

## [v1.2.0] - 2026-12-14
### Added
- **Field Safety & Telemetry ([src/qmx_cat.cpp](src/qmx_cat.cpp), [src/ui_display.cpp](src/ui_display.cpp)):** Battery %, live QMX+ S-Meter (`SM;`), live TX SWR (`SW;`), and configurable BS170 High-SWR Protection Guard (`2.00 / 2.50 / 3.00 / OFF`).
- **CW Manual Logging & ADIF Log Viewer ([src/storage.cpp](src/storage.cpp), [src/ui_display.cpp](src/ui_display.cpp)):** Manual CW QSO logger and scrollable `/qmx_log.adi` viewer.
- **FT8/FT4 Enhancements & WSPR-2 Beacon Mode ([src/ft8_engine.cpp](src/ft8_engine.cpp), [src/wspr_engine.cpp](src/wspr_engine.cpp), [src/audio_dsp.cpp](src/audio_dsp.cpp)):** Added Auto-DT clock sync, Find Clear TX (`F`), Directed CQ (`Q`), Worked-B4 dupe cache, FT4 (7.5 s), and complete K1JT WSPR-2 beacon mode across all 11 QMX+ bands (160m–6m).

---

## [v1.1.1] - 2026-12-14
### Fixed
- **Zero-Flicker Menu & Overlays ([src/ui_display.cpp](src/ui_display.cpp)):** Dirty-flag rendering with temporary 8-bit double-buffered `220×100` overlay sprite (freed immediately on close).
- **Automated Version Archive ([scripts/post_build_m5launcher.py](scripts/post_build_m5launcher.py)):** Automatic archiving of versioned `.bin`, `build_info.txt`, and `release/latest/`.

---

## [v1.1.0] - 2026-12-14
### Added
- **Offline CW Speaker Practice Mode ([src/cw_engine.cpp](src/cw_engine.cpp), [src/main.cpp](src/main.cpp)):** Plays typed CW text and macros through the Cardputer-Adv ES8311 speaker / 3.5mm jack with standard PARIS timing whenever QMX+ CAT is disconnected, plus `Spk Vol` (`0–100%`) control and instant `` ` `` abort.

---

## [v1.0.0] - 2026-12-14
### Initial Release
- **Single USB-C QMX+ Host Driver ([src/qmx_usb_host.cpp](src/qmx_usb_host.cpp), [src/qmx_cat.cpp](src/qmx_cat.cpp)):** Simultaneous USB CDC-ACM (CAT) and USB UAC 1.0 (48 kHz 24-bit Audio IN), direct-FSK FT8 (`TA;`), CW keyer (`KY;`/`KS;`), and GPS/RTC edge-locked time sync (`TM;`).
- **FT8 & CW DSP Engines ([src/ft8_engine.cpp](src/ft8_engine.cpp), [src/cw_engine.cpp](src/cw_engine.cpp), [src/audio_dsp.cpp](src/audio_dsp.cpp)):** Real-time `ft8_lib` decoder/Auto-QSO tuned for PSRAM-less ESP32-S3FN8, Goertzel adaptive CW decoder (8–40 WPM), and 1024-pt live color waterfall/spectrum.
- **M5Launcher & Storage ([src/storage.cpp](src/storage.cpp), [partitions_m5launcher.csv](partitions_m5launcher.csv)):** Persistent NVS config and MicroSD `/qmx_log.adi` ADIF QSO logging.
