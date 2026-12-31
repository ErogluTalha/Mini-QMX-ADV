<p align="center">
  <strong>🇬🇧 English</strong> &nbsp;|&nbsp; <a href="README.tr.md">🇹🇷 Türkçe</a> &nbsp;·&nbsp; <a href="https://github.com/ErogluTalha/Mini-QMX-ADV/wiki">📖 User Guide Wiki</a>
</p>

# Mini-QMX-ADV — QMX+ FT8 / FT4 / CW / WSPR / SSB App for M5Stack Cardputer-Adv

> **Note:** This project was developed with AI assistance. Full release notes for every version are available in [CHANGELOG.md](CHANGELOG.md) and on the [Releases](https://github.com/ErogluTalha/Mini-QMX-ADV/releases) page.
>
> [![Recommended Stable](https://img.shields.io/badge/Recommended%20Stable-v1.5.0.3%20%5BTested%2FStable%5D-brightgreen)](https://github.com/ErogluTalha/Mini-QMX-ADV/releases/tag/v1.5.0.3)
>
> **Recommended for On-Air Use (`v1.5.0.3` — `31.12.2026`):** Live-tested on air on real **QMX+ & Cardputer-Adv** hardware across **SSB Voice (RX + Onboard Mic TX + VOX-Hangover Gate + Voice Keyer / 5s Mic DSP Test)**, **FT8**, **FT4**, **CW**, **WSPR-2**, **Cap LoRa+GPS**, and **`/Mini-QMX-ADV/` SD storage** — verified rock-solid. Future releases will be tagged **`Not Tested On Air`** until field-verified. Actively testing on air as **TA1OWO** — see you on the air, 73!

A standalone, **M5Launcher-compatible** amateur radio transceiver controller for the **M5Stack Cardputer-Adv** (ESP32-S3FN8 / Stamp-S3A, TCA8418 keyboard, ES8311 audio, 240×135 IPS display) connected to a **QRP Labs QMX / QMX+** over a **single USB-C cable**. Features **half-duplex SSB Voice (RX + onboard ES8311 Mic TX with 6-stage Speech DSP)**, a live **Classic/Mono/Green/Rainbow waterfall**, **FT8/FT4 decoder & full Auto-QSO**, **WSPR-2 beacon & multi-band hopping**, **CW 5-channel Goertzel decoder / Zero-Beat / keyer / offline practice**, and **ADIF 3.1.4 logging & statistics** — with zero Wi-Fi RF noise.

---

## Screen Previews *(240×135 IPS — v1.5.0)*

### Mode & Field Views
| FT8 Mode *(Classic WF + Distance/Azimuth + Filter)* | SSB Hybrid Mode *(VFO + 24-Seg Peak-Hold S-Meter)* |
| :---: | :---: |
| ![FT8 Mode](docs/screenshots/01_ft8_qso.png) | ![SSB Mode](docs/screenshots/09_ssb_hybrid.png) |
| **CW Zero-Beat *(5-Ch Goertzel Needle + Dot/Dash Tape)*** | **SSB Voice Keyer *(SD CQ1/CQ2 + 5s Mic DSP Test)*** |
| ![CW Zero-Beat](docs/screenshots/12_cw_zerobeat.png) | ![Voice Keyer](docs/screenshots/11_voice_keyer.png) |
| **WSPR-2 Beacon *(TX Pause + Band Hopping + SWR)*** | **QSO Statistics *(FT8 / FT4 / CW / SSB + Bands)*** |
| ![WSPR Mode](docs/screenshots/03_wspr_beacon.png) | ![QSO Stats](docs/screenshots/08_qso_stats.png) |

### 5-Tab Categorized Settings Menu (`GEN | FTx | CW | SSB | STA`)
| `GEN` *(General, Memory M1–M8 & Audio)* | `SSB` *(Voice Keyer, Log, DSP & Filters)* |
| :---: | :---: |
| ![Menu GEN](docs/screenshots/04_menu_gen.png) | ![Menu SSB](docs/screenshots/10_menu_ssb.png) |
| **`CW` *(Macros, View, Squelch & Speed)*** | **`STA` *(Station, Cap/QMX+ GPS & SWR Guard)*** |
| ![Menu CW](docs/screenshots/06_menu_cw.png) | ![Menu STA](docs/screenshots/07_menu_sta.png) |

---

## Key Features

- **Single USB-C Cable (ESP32-S3 USB-OTG Host — Zero Wi-Fi/RF Noise):**
  - **USB CDC-ACM (CAT):** Frequency (`FA`), Mode (`MD6`/`MD3`/`MD2`/`MD1`), SSB TX Source (`SS0`/`SS2`), CW Speed (`KS`), CW Keying (`KY`), GPS Time & Date (`TM;` / `GP;`), S-Meter (`SM;`), live TX SWR (`SW;`), and pure direct-FSK tone synthesis (`TX` + `TA` + Blackman-Harris `TA0`/`RX`).
  - **Simultaneous USB UAC 1.0 IN + OUT (48 kHz 24-bit):** Custom ESP32-S3 USB-OTG FIFO split (`92 RX / 16 NPTX / 92 PTX`) streams live QMX+ RX audio into 12 kHz (Waterfall + CW + **toggleable ES8311 Speaker / 3.5mm RX Audio Monitor**) and 6 kHz (`ft8_lib`) DSP pipelines, and transmits Cardputer-Adv microphone audio back to QMX+ during SSB Voice TX.
- **Half-Duplex SSB Voice Mode (RX + Onboard ES8311 Mic TX — No External Mic Needed):**
  - Uses Cardputer-Adv's built-in **ES8311 microphone** (double-buffered ping-pong DMA) and **speaker / 3.5mm jack** with safe half-duplex PTT (`SPACE` toggle, `SS0;/TX;` → `RX;/SS2;`).
  - **6-Stage Real-Time Speech DSP (`12 kHz`):** 4th-order Butterworth HPF (`300/380 Hz`) + `2.7 kHz` LPF, toggleable **DX Presence EQ (`+4.5 dB @ 2 kHz`)**, **280 ms VOX-Hangover Noise Gate**, selectable **Speech Compressor (`OFF / Norm 3:1 / DX 6:1`)**, smooth `tanhf()` peak limiter, and **2nd-stage post-limiter `300–2700 Hz` bandpass**.
  - **Fixed Hybrid SSB Screen, Voice Keyer & Quick Log:** Live waterfall + large VFO + 24-segment Peak-Hold S-Meter + live TX Mic VU meter, local RX audio LPF (`1.8k / 2.4k / 2.8k`), calibrated **`700 + 1900 Hz` 2-Tone PEP test (`T`)**, **SD Voice Keyer (`CQ1`/`CQ2` up to 8 s, `1`/`2` TX, `K` manager) + 5 s Mic DSP Test (speaker playback, zero RF TX)**, quick **SSB QSO Logger (`Q`)**, speech-gap SWR debounce, `180 s` TX watchdog, and `30m` SSB TX block.
- **Dedicated SD Folder (`/Mini-QMX-ADV/`), Cap LoRa+GPS & 8 Memory Channels:**
  - All app storage (`qmx_log.adi`, `cq1.pcm`, `cq2.pcm`, `mic_test.pcm`, `config_backup.txt`) lives cleanly under `/Mini-QMX-ADV/` (legacy root `/qmx_log.adi` auto-migrates on boot).
  - **GPS Source Selector (`Menu → STA → GPS Src`):** Choose **`QMX+ GPS`** (UART off), **`Cap LoRa+GPS`** (`GPIO 15/13`, `115200`/`9600` auto-baud NMEA → auto **UTC Time + Date + Maidenhead Grid**, green **`C`** badge), or **`Auto (Cap/QMX)`**.
  - **8 Quick Memory Channels (`M1–M8`):** Save/load frequency + mode + USB/LSB from `Menu → GEN` or `Menu → SSB`.
- **Live Waterfall, Palettes & Contrast Control:**
  - 4 selectable palettes (**`Classic`** WSJT-X, **`Mono`**, **`Green`**, **`Rainbow`**) + 3 contrast levels (**`Normal`**, **`Sharp`**, **`Ultra`**) + instant gain (`-`/`=`).
  - Automatically pauses waterfall rendering during TX with a clean **`TX ACTIVE - WATERFALL PAUSED`** (tone + live SWR) or live **SSB Mic VU** status panel.
- **FT8 & FT4 Decoder / Full Auto-QSO (`ft8_lib`):**
  - Zero-fragmentation permanent memory pool for uninterrupted 15 s (FT8) and 7.5 s (FT4) decoding inside ESP32-S3 internal SRAM (no PSRAM required).
  - **High-Capacity Weak-Signal Tuning:** `90` candidates (`60` FT4), `20` LDPC iterations, `32` decoded messages per slot, and IMD-free slow auto-leveling (`0..+30 dB`) on the 6 kHz input for low-level 24-bit QMX+ audio.
  - Auto-clears each cycle and priority-sorts stations: **Calling/Replying to Me (Yellow) → New CQ (Green) → Worked-B4 (`*`) → Other**.
  - **Distance & Compass Azimuth:** Real-time great-circle distance and bearing from your Grid to the selected station's Grid (`1840km NW`).
  - **RX List Filter (`N`):** **`ALL` / `CQ` / `NEW`** (unworked CQs only; stations calling you always stay pinned on top).
  - **Alert Beep (`AlertBeep`):** Soft virtual-channel chime on ch 0 (mixes cleanly with RX monitor on ch 1) — single attention beep when someone calls you, two-tone chime when a QSO completes.
  - **Auto-DT (`A`)**, **Find Clear TX (`F`)**, **Match TX Freq (`K`)**, **Directed CQ (`Q`: `CQ / DX / POTA / SOTA`)**, and **Worked-B4**.
- **WSPR-2 Beacon & Multi-Band Hopping:**
  - Complete K1JT WSPR-2 encoder (162 symbols, 1.4648 Hz 4-FSK) — verified with real-world WSPR beacon spots.
  - **Band Hopping (`O`):** **`OFF` / `40/30/20m` / `20/17/15/10m` / `80-10m(6B)`** automatically advances to the next band and retunes QMX+ after each completed beacon.
- **CW 5-Channel Goertzel Decoder, Zero-Beat, Keyer & Offline Practice:**
  - **5-channel Hann-windowed narrow Goertzel bank (`±80 Hz`)** with parabolic auto-tone lock, `<20 ms` QRN glitch rejection, and 3-level **`CW Squelch`** (`Normal / Strict / Sensitive`, `Fn+S`).
  - **5-View CW Screen (`Fn+C`):** Fixed yellow `TX(WPM)>` bar + switchable upper pane (**`Decode` → `Zero-Beat` → `Morse 1/3 (A-R)` → `Morse 2/3 (S-Z, 0-9)` → `Morse 3/3 (Q-Codes)`**).
  - **Field Speed Shortcuts:** `Fn+T` Zero-Beat Auto-Tune (`FA;`), `Fn+R` recall last CW TX, `Fn+1..4` quick macros, instant **`ESC`** auto-message abort (`KY0; KY ; KD0; RX;`), startup Morse callsign reveal, and automatic offline speaker/3.5mm Morse practice when CAT is disconnected.
- **5-Tab Categorized Menu, Paged Keybar & Battery Saver:**
  - **`GEN | FTx | CW | SSB | STA`** tabbed menu (jump directly with **`1–5`**, or switch with `,` / `/` / `Tab`, with wrap-around scrolling and debounced NVS flash saving).
  - Animation-free rotating bottom keybar cycling every 3 seconds so every shortcut in the active mode stays visible.
  - Display brightness (**`25%–100%`**) and safe **Auto-Dim (`OFF / 30s / 60s / 120s`)** — never dims during TX, and the first keypress safely wakes the backlight without triggering accidental TX.
- **Field Protection, ADIF 3.1.4 Logging, Safe Delete & QSO Stats:**
  - Top bar shows Cardputer battery %, QMX+ S-Meter (`SM;`), live TX SWR (`SW;`), and configurable **High-SWR Protection Guard (`2.00 / 2.50 / 3.00 / OFF`)** with SSB speech-gap spike debounce and instant `>= 4.00:1` BS170 emergency trip.
  - LoTW/QRZ-compliant `/qmx_log.adi` logging with **`<QSO_DATE:8>`** via QMX+ GPS (`GP;`) or automatic post-QSO date prompt.
  - Built-in **ADIF Log Viewer** with safe 2-press **`DEL`** confirmation + **QSO Stats** (total, mode, and per-band counts).

---

## Hardware Setup (QMX+ ↔ Cardputer-Adv)

1. Power your QMX+ from its normal 9–12V supply (QMX+ does not draw power over USB).
2. Connect Cardputer-Adv USB-C directly to QMX+ USB-C using a **USB-C ↔ USB-C data cable** (or USB-C OTG adapter + A-to-C cable).
3. In the QMX+ menu:
   - `System Config → GPS/Clock` (if internal GPS is installed, time & date sync automatically)
   - Ensure `Audio` output is standard audio mode (`IQ mode: OFF`).
   - For **SSB Voice TX over USB**, set `SSB → USB Audio Gain = 10` on QMX+ for crisp full-PEP modulation.
4. Once connected, green **`QMX`** / **`Q:S7`** appears in the top bar and QMX+ time syncs automatically.

---

## Installation with M5Launcher & One-Click OTA Updates

> **Which version should I install?**
> - **Recommended (`Tested / Stable`):** Download **[Mini-QMX-ADV v1.5.0.3](https://github.com/ErogluTalha/Mini-QMX-ADV/releases/tag/v1.5.0.3)** (pinned as GitHub's official **`Latest`** release — field-tested on air on real QMX+ hardware).
> - **Future Development Builds (`Not Tested On Air`):** New releases are tagged **`[Not Tested On Air]`** / `Pre-release` until field-verified on real QMX+ hardware.

### Method 1: M5Launcher OTA (Direct Wireless Updates from GitHub)
*(Requires M5Launcher `v2.6.0` or newer)*

Add this entry **once** inside the `"favorite"` array of **`config.conf`** on your Cardputer's MicroSD card:

- **For the recommended `Tested / Stable` build (`v1.5.0.3`):**
```json
{
  "name": "Mini-QMX-ADV Stable",
  "fid": "",
  "link": "https://raw.githubusercontent.com/ErogluTalha/Mini-QMX-ADV/main/release/v1.5.0.3/Mini-QMX-ADV_v1.5.0.3.bin"
}
```
- **For automatic newest build updates (`release/latest`, auto-updates on every push):**
```json
{
  "name": "Mini-QMX-ADV Latest",
  "fid": "",
  "link": "https://raw.githubusercontent.com/ErogluTalha/Mini-QMX-ADV/main/release/latest/Mini-QMX-ADV.bin"
}
```

Then open **M5Launcher → OTA → Favorite List** and select **Install** (or **Download** to save to SD).

### Method 2: Manual SD Card / USB Flash
1. Download the recommended **`Tested / Stable`** binary ([Mini-QMX-ADV v1.4.0](https://github.com/ErogluTalha/Mini-QMX-ADV/releases/tag/v1.4.0)) from [Releases](https://github.com/ErogluTalha/Mini-QMX-ADV/releases), copy it to `/apps/` on your MicroSD card, and launch it via M5Launcher.
2. Or flash directly over USB:
   ```bash
   pio run -t upload
   ```

---

## Keybindings

### Global & Shared Shortcuts *(Single Key in FT8/FT4/WSPR/SSB; Matching `Fn+` Keys in CW)*
| FT8 / FT4 / WSPR / SSB | CW Mode | Action |
|---|---|---|
| `TAB` | `TAB` | Cycle mode: **FT8 → FT4 → CW → WSPR → SSB** *(locked while TX is active)* |
| `` ` `` (Esc) | `` ` `` (Esc) | **ABORT TX / CW Auto-Msg / Practice** if active, otherwise open **Settings Menu** |
| `BtnA` (G0) | `BtnA` (G0) | Sync QMX+ GPS Time & Date (`TM;` / `GP;`) |
| `X` | `Fn + X` | **Clear RX Decode / Screen** |
| `B` | `Fn + B` | Band Picker (`160m – 6m`) |
| `G` | `Fn + G` | Sync QMX+ GPS Time & Date |
| `V` | `Fn + V` | Toggle **RX Audio Monitor** (Speaker / 3.5mm) |
| `L` | `Fn + L` | **ADIF QSO Log Viewer** (`DEL`×2 to delete selected QSO) |
| `W` | `Fn + W` | Cycle **Waterfall Palette** (`Classic / Mono / Green / Rainbow`) |
| `-` / `=` | `Fn + -` / `Fn + =` | Waterfall Gain `-5` / `+5` |
| `M` | `Fn + M` | **5-Tab Settings Menu** (`1–5`, `,` / `/` or `Tab` switches tabs) |
| `U` / `H` | `Fn + U` / `Fn + H` | **USB Diagnostics** / **Keybindings Help** |

### SSB Voice Mode-Specific Keys
| Key | Action |
|---|---|
| `SPACE` | **Toggle PTT** (ES8311 Mic TX ON / OFF via `SS0;/TX;` → `RX;/SS2;`) |
| `1` / `2` | **Transmit SD Voice CQ1 / CQ2** (`ESC`/`SPACE` stops instantly) |
| `K` | Open **SSB Voice Keyer** (`CQ1`/`CQ2` record/TX + **3 s Mic DSP Test**) |
| `Q` | **Log SSB QSO** (`59/59` → `/Mini-QMX-ADV/qmx_log.adi`) |
| `T` | Toggle calibrated **`700 + 1900 Hz` 2-Tone PEP Test** |
| `[` / `]` | Adjust **Mic Gain** `-10%` / `+10%` (`25% – 200%`, works live during TX) |
| `,` / `/` | Tune QMX+ VFO Down / Up by selected step |
| `;` / `.` | Cycle tuning step (`100 Hz / 500 Hz / 1 kHz / 5 kHz / 10 kHz`) |
| `S` | Toggle Sideband: **USB (`MD2;`) / LSB (`MD1;`)** |
| `F` | Cycle local RX Audio LPF (`1.8 kHz / 2.4 kHz / 2.8 kHz`) |

### FT8 / FT4 Mode-Specific Keys
| Key | Action |
|---|---|
| `;` / `.` | Select decoded station Up / Down *(shows distance & azimuth on bottom bar)* |
| `Enter` | Reply to selected station & start **Auto-QSO** |
| `T` or `C` | Toggle **CQ** TX Armed / Off |
| `E` | Toggle TX slot: **EVEN / ODD** |
| `Q` | Cycle CQ modifier: **CQ / CQ DX / CQ POTA / CQ SOTA** |
| `N` | Cycle RX List Filter: **ALL / CQ / NEW** |
| `F` / `K` | **Find Clear TX** / **Match TX Freq** to selected station |
| `A` | **Auto-DT** — align clock using decoded median DT |
| `,` / `/` | Shift TX tone `-25 Hz` / `+25 Hz` |
| `S` / `[` `]` | Snap clock to slot boundary / Nudge `-0.10s` / `+0.10s` |

### WSPR-2 Beacon Mode-Specific Keys
| Key | Action |
|---|---|
| `T` | Arm / Disarm even-minute (`:00 + 1s`) WSPR beacon TX |
| `P` | Cycle WSPR power (`23 / 27 / 30 / 33 / 37 dBm`) |
| `O` | Cycle **Multi-Band Hopping:** `OFF / 40-30-20m / 20-17-15-10m / 80-10m(6B)` |
| `F` or `,` / `/` | Find clear frequency in 1400–1600 Hz / Shift ±10 Hz |

### CW Mode-Specific Keys
| Key | Action |
|---|---|
| Letters / Numbers + `Enter` | Send via QMX+ `KY;` if connected, **or play offline Morse practice via speaker/3.5mm** |
| `Fn + C` | Cycle **CW View:** `Decode → Zero-Beat → Morse 1/3 → 2/3 → 3/3` |
| `Fn + T` / `Fn + R` | **Zero-Beat Auto-Tune** (`FA;`) / **Recall Last CW TX** into prompt |
| `Fn + S` | Quick **CW Squelch** (`Normal / Strict / Sensitive`) |
| `Fn + 1..4` | Quick CW Macros (`CQ`, `RST 599`, `TU 73`, `DE CALL`) |
| `Fn + Q` | **Log CW QSO** (`→ /qmx_log.adi`) |
| `Fn + ;` / `Fn + .` | Adjust CW TX speed `+2` / `-2 WPM` (`KS;`) |
| `Fn + ,` / `Fn + /` | Adjust CW decode pitch `-25 Hz` / `+25 Hz` |

---

## Building & Version Archive (PlatformIO)

```bash
pio run
```

Each build automatically archives versioned artifacts based on `APP_VERSION` in `src/config.h` (previous releases are never overwritten):

```text
release/
├── latest/
│   └── Mini-QMX-ADV.bin                    # Always the latest stable build (M5Launcher OTA URL)
├── v1.4.0/
│   ├── Mini-QMX-ADV_v1.4.0.bin             # Versioned archive .bin
│   ├── src_v1.4.0.zip                      # Full source snapshot for that release
│   └── build_info.txt                      # Build date, size, and SHA256
└── Mini-QMX-ADV.bin
```

Full release history is maintained in [CHANGELOG.md](CHANGELOG.md).
