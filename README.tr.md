<p align="center">
  <a href="README.md">🇬🇧 English</a> &nbsp;|&nbsp; <strong>🇹🇷 Türkçe</strong> &nbsp;·&nbsp; <a href="https://github.com/ErogluTalha/Mini-QMX-ADV/wiki/Home-TR">📖 Kullanım Rehberi (Wiki)</a>
</p>

# Mini-QMX-ADV — QMX+ FT8 / FT4 / CW / WSPR / SSB App for M5Stack Cardputer-Adv

> **Not:** Bu proje yapay zekâ (AI) desteğiyle geliştirilmiştir. Tüm sürümlerin değişiklik notlarına [CHANGELOG.tr.md](CHANGELOG.tr.md) ve [Releases](https://github.com/ErogluTalha/Mini-QMX-ADV/releases) sayfasından ulaşabilirsiniz.
>
> [![Önerilen Stabil](https://img.shields.io/badge/%C3%96nerilen%20Stabil-v1.5.0.3%20%5BTested%2FStable%5D-brightgreen)](https://github.com/ErogluTalha/Mini-QMX-ADV/releases/tag/v1.5.0.3)
>
> **Sahada Kullanım İçin Önerilen (`v1.5.0.3` — `31.12.2026`):** Gerçek **QMX+ & Cardputer-Adv** donanımında **SSB Sesli Haberleşme (RX + Dahili Mikrofon TX + VOX-Hangover Gate + Voice Keyer / 5sn Mic DSP Test)**, **FT8**, **FT4**, **CW**, **WSPR-2**, **Cap LoRa+GPS** ve **`/Mini-QMX-ADV/` SD depolama** sahada canlı olarak test edilmiş ve sorunsuz çalıştığı doğrulanmıştır. Bundan sonra çıkacak yeni sürümler havada doğrulanana kadar **`Not Tested On Air`** etiketiyle işaretlenir. **TA1OWO** olarak aktif test ediyorum — havada görüşürüz, 73!

**M5Stack Cardputer-Adv** (ESP32-S3FN8 / Stamp-S3A, TCA8418 klavye, ES8311 ses, 240×135 IPS ekran) için tek USB-C kablosuyla **QRP Labs QMX / QMX+** telsizini kontrol eden; **half-duplex SSB Sesli Haberleşme (RX + 6 aşamalı DSP'li dahili ES8311 Mikrofon TX)**, canlı **Classic/Mono/Green/Rainbow waterfall**, **FT8/FT4 decode & tam Auto-QSO**, **WSPR-2 beacon & çoklu bant gezme (Band Hopping)**, **5 kanallı Goertzel CW decode / Zero-Beat / keyer / çevrimdışı pratik** ve **ADIF log/istatistik** özellikli, **M5Launcher uyumlu** standalone uygulama.

---

## Ekran Önizlemeleri *(240×135 IPS — v1.5.0)*

### Mod & Saha Ekranları
| FT8 Modu *(Classic WF + Mesafe/Yön + Filtre)* | Hibrit SSB Modu *(VFO + 24-Seg Peak-Hold S-Metre)* |
| :---: | :---: |
| ![FT8 Mode](docs/screenshots/01_ft8_qso.png) | ![SSB Mode](docs/screenshots/09_ssb_hybrid.png) |
| **CW Zero-Beat *(5-Knl Goertzel İbre + Nokta/Çizgi Şeridi)*** | **SSB Voice Keyer *(SD CQ1/CQ2 + 5sn Mic DSP Test)*** |
| ![CW Zero-Beat](docs/screenshots/12_cw_zerobeat.png) | ![Voice Keyer](docs/screenshots/11_voice_keyer.png) |
| **WSPR-2 Beacon *(TX Pause + Band Hopping + SWR)*** | **QSO İstatistik Ekranı *(FT8 / FT4 / CW / SSB + Bant)*** |
| ![WSPR Mode](docs/screenshots/03_wspr_beacon.png) | ![QSO Stats](docs/screenshots/08_qso_stats.png) |

### 5 Sekmeli Kategorili Ayarlar Menüsü (`GEN | FTx | CW | SSB | STA`)
| `GEN` *(Genel, Bellek M1–M8 & Ses)* | `SSB` *(Voice Keyer, Log, DSP & Filtreler)* |
| :---: | :---: |
| ![Menu GEN](docs/screenshots/04_menu_gen.png) | ![Menu SSB](docs/screenshots/10_menu_ssb.png) |
| **`CW` *(Makrolar, Görünüm, Squelch & Hız)*** | **`STA` *(İstasyon, Cap/QMX+ GPS & SWR Guard)*** |
| ![Menu CW](docs/screenshots/06_menu_cw.png) | ![Menu STA](docs/screenshots/07_menu_sta.png) |

---

## Öne Çıkan Özellikler

- **Tek USB-C Kablo (ESP32-S3 USB-OTG Host — Sıfır Wi-Fi/RF Gürültüsü):**
  - **USB CDC-ACM (CAT):** Frekans (`FA`), Mod (`MD6`/`MD3`/`MD2`/`MD1`), SSB TX Ses Kaynağı (`SS0`/`SS2`), CW Hız (`KS`), CW Gönderim (`KY`), GPS Saat & Tarih (`TM;` / `GP;`), S-Metre (`SM;`), canlı TX SWR (`SW;`), doğrudan saf FSK ton üretimi (`TX` + `TA` + Blackman-Harris `TA0`/`RX`).
  - **Eşzamanlı USB UAC 1.0 IN + OUT (48 kHz 24-bit):** Özel ESP32-S3 USB-OTG FIFO paylaşımı (`92 RX / 16 NPTX / 92 PTX`) ile QMX+ RX sesini 12 kHz (Waterfall + CW + **açılıp kapanabilir ES8311 Hoparlör / 3.5mm RX Ses Monitörü**) ve 6 kHz (`ft8_lib`) hatlarına böler, SSB TX sırasında Cardputer-Adv mikrofon sesini QMX+'a geri aktarır.
- **Half-Duplex SSB Sesli Haberleşme (RX + Dahili ES8311 Mikrofon TX — Harici Mikrofon Gerekmez):**
  - Cardputer-Adv dahili **ES8311 mikrofonu** (çift tamponlu ping-pong DMA) ve **hoparlör / 3.5mm** çıkışı ile güvenli half-duplex PTT (`SPACE` aç/kapa, `SS0;/TX;` → `RX;/SS2;`).
  - **6 Aşamalı Canlı Speech DSP (`12 kHz`):** 4. derece Butterworth HPF (`300/380 Hz`) + `2.7 kHz` LPF, açılır/kapanır **DX Presence EQ (`+4.5 dB @ 2 kHz`)**, **280 ms VOX-Hangover Ses Kapısı**, seçilebilir **Kompresör (`OFF / Norm 3:1 / DX 6:1`)**, yumuşak `tanhf()` Peak Limiter ve **2. aşama post-limiter `300–2700 Hz` bandpass**.
  - **Hibrit SSB Ekranı, Voice Keyer & Hızlı Log:** Canlı waterfall + büyük VFO + 24 segment Peak-Hold S-Metre + canlı TX Mic VU metre, yerel RX ses LPF (`1.8k / 2.4k / 2.8k`), kalibreli **`700 + 1900 Hz` 2-Tone PEP testi (`T`)**, **SD Voice Keyer (`CQ1`/`CQ2` max 8 sn, `1`/`2` ile TX, `K` yöneticisi) + 5 sn Mic DSP Testi (RF yayını olmadan hoparlörden geri dinleme)**, hızlı **SSB QSO Log (`Q`)**, konuşma boşluğu SWR filtresi, `180 sn` zaman aşımı ve `30m` SSB TX kilidi.
- **Özel SD Klasörü (`/Mini-QMX-ADV/`), Cap LoRa+GPS & 8 Bellek Kanalı:**
  - Tüm SD dosyaları (`qmx_log.adi`, `cq1.pcm`, `cq2.pcm`, `mic_test.pcm`, `config_backup.txt`) düzenli olarak `/Mini-QMX-ADV/` altında tutulur (eski `/qmx_log.adi` açılışta otomatik taşınır).
  - **GPS Kaynağı Seçimi (`Menü → STA → GPS Src`):** **`QMX+ GPS`** (UART kapalı), **`Cap LoRa+GPS`** (`GPIO 15/13`, `115200`/`9600` oto-baud NMEA → otomatik **UTC Saat + Tarih + Maidenhead Grid**, üst barda yeşil **`C`** ikonu) veya **`Auto (Cap/QMX)`**.
  - **8 Hızlı Bellek Kanalı (`M1–M8`):** `Menü → GEN` veya `Menü → SSB` üzerinden frekans + mod + USB/LSB kaydet/çağır.
- **Canlı Waterfall, Palet & Kontrast Ayarları:**
  - 4 renk paleti (**`Classic`** WSJT-X, **`Mono`**, **`Green`**, **`Rainbow`**) + 3 kontrast seviyesi (**`Normal`**, **`Sharp`**, **`Ultra`**) + anlık kazanç (`-`/`=`).
  - Gönderim (TX) sırasında waterfall otomatik duraklatılarak temiz **`TX ACTIVE - WATERFALL PAUSED`** (ton + canlı SWR) veya canlı **SSB Mic VU** paneli gösterilir.
- **FT8 & FT4 Decoder / Tam Auto-QSO (`ft8_lib`):**
  - Sıfır bellek parçalanmalı kalıcı havuz ile kesintisiz 15 sn (FT8) ve 7.5 sn (FT4) çözümleme.
  - **Yüksek Kapasite & Zayıf Sinyal Güçlendirmesi:** `90` aday (`60` FT4), `20` LDPC iterasyonu, slot başına `32` mesaj ve düşük seviyeli 24-bit QMX+ sesi için IMD üretmeyen yavaş 6 kHz otomatik seviye (`0..+30 dB`).
  - Her döngüde liste otomatik yenilenir ve öncelik sırasıyla dizilir: **Bana Cevap Verenler (Sarı) → Yeni CQ (Yeşil) → Worked-B4 (`*`) → Diğer**.
  - **Mesafe & Pusula Yönü:** Kendi Grid'iniz ile seçili istasyonun Grid'inden anlık mesafe ve yön (`1840km NW`).
  - **Liste Filtresi (`N`):** **`ALL` / `CQ` / `NEW`** (sadece çalışılmamış CQ'lar; sizi çağıranlar her filtrede en üstte kalır).
  - **Uyarı Bipi (`AlertBeep`):** Kanal 0'dan (RX monitör kanal 1'i kesmeden) yumuşak uyarı — sizi çağıran istasyonda tek bip, QSO tamamlandığında çift tonlu onay sesi.
  - **Auto-DT (`A`)**, **Find Clear TX (`F`)**, **Frekans Eşitle (`K`)**, **Özel CQ (`Q`: `CQ / DX / POTA / SOTA`)** ve **Worked-B4**.
- **WSPR-2 Beacon & Çoklu Bant Gezme (Band Hopping):**
  - Tam K1JT WSPR-2 (162 sembol, 1.4648 Hz aralıklı 4-FSK) kodlayıcı — gerçek beaconlarla doğrulanmış gönderim.
  - **Band Hopping (`O`):** **`OFF` / `40/30/20m` / `20/17/15/10m` / `80-10m(6B)`** presetleriyle her tamamlanan beacon sonrası otomatik sonraki banda geçer ve QMX+ VFO'sunu ayarlar.
- **CW 5 Kanallı Goertzel Decoder, Zero-Beat, Keyer & Çevrimdışı Pratik:**
  - **5 kanallı Hann-pencereli dar Goertzel bankı (`±80 Hz`)** ile parabolik oto-ton kilidi, `<20 ms` QRN parazit elemesi ve 3 kademeli **`CW Squelch`** (`Normal / Strict / Sensitive`, `Fn+S`).
  - **5 Görünümlü CW Ekranı (`Fn+C`):** Sabit sarı `TX(WPM)>` satırı + değiştirilebilir üst alan (**`Decode` → `Zero-Beat` → `Mors 1/3 (A-R)` → `Mors 2/3 (S-Z, 0-9)` → `Mors 3/3 (Q-Kodları)`**).
  - **Saha Kısayolları:** `Fn+T` Zero-Beat Auto-Tune (`FA;`), `Fn+R` son CW mesajını geri yükleme, `Fn+1..4` hızlı makrolar, **`ESC`** ile anında oto-mesaj kesme (`KY0; KY ; KD0; RX;`), açılışta Mors çağrı işareti ve CAT yokken otomatik hoparlör/3.5mm Mors pratiği.
- **5 Sekmeli Kategorili Menü, Sıralı Tuş Rehberi & Pil Tasarrufu:**
  - **`GEN | FTx | CW | SSB | STA`** sekmeli menü (**`1–5`** direkt geçiş, `,` / `/` veya `Tab`, baş↔son sarma ve gecikmeli NVS flash kaydı).
  - Alt barda her modun tüm kısayollarını 3 saniyede bir net sayfalar halinde gösteren **animasyonsuz sıralı tuş rehberi**.
  - Ekran parlaklığı (**`%25–%100`**) ve güvenli **otomatik karartma (`Auto-Dim: OFF / 30s / 60s / 120s`)**.
- **Saha Güvenliği, ADIF 3.1.4 Log, Silme & QSO İstatistikleri:**
  - Üst barda batarya %, QMX+ S-Metre (`SM;`), TX SWR (`SW;`) ve SSB konuşma-boşluğu filtreli + `>= 4.00:1` anında kesmeli ayarlanabilir **Yüksek SWR Koruması (`2.00 / 2.50 / 3.00 / OFF`)**.
  - QMX+ GPS tarih (`GP;`) + QSO sonrası tarih giriş desteği ile tam LoTW/QRZ uyumlu **`<QSO_DATE:8>`** içeren `/qmx_log.adi` kayıtları.
  - **Log Görüntüleyici** içinden güvenli 2 adımlı **`DEL`** onayıyla QSO silme + **QSO Stats** (toplam, mod ve bant bazlı özet).

---

## Donanım Bağlantısı (QMX+ ↔ Cardputer-Adv)

1. QMX+ cihazınızı kendi 9–12V beslemesiyle açın (USB üzerinden güç çekmez).
2. Cardputer-Adv USB-C portunu doğrudan **USB-C ↔ USB-C veri kablosu** (veya USB-C OTG + A-to-C kablo) ile QMX+ USB-C portuna bağlayın.
3. QMX+ menüsünde:
   - `System Config → GPS/Clock` (dahili GPS varsa saat ve tarih otomatik çekilir)
   - `Audio` çıkışı standart ses modunda (`IQ mode: OFF`) olmalıdır.
   - **USB üzerinden SSB Sesli TX** için QMX+ menüsünde `SSB → USB Audio Gain = 10` ayarı önerilir.
4. Bağlantı kurulduğunda üst çubukta yeşil **`QMX`** / **`Q:S7`** göstergesi belirir ve QMX+ saati otomatik senkronlanır.

---

## M5Launcher ile Kurulum & Tek Tıkla OTA Güncelleme

> **Hangi sürümü kurmalıyım?**
> - **Önerilen (`Tested / Stable`):** **[Mini-QMX-ADV v1.5.0.3](https://github.com/ErogluTalha/Mini-QMX-ADV/releases/tag/v1.5.0.3)** (GitHub'ın resmi **`Latest`** sürümü olarak sabitlenmiştir — gerçek QMX+ üzerinde sahada test edilip doğrulanmıştır).
> - **Gelecek Yeni Sürümler (`Not Tested On Air`):** Yeni çıkan sürümler gerçek telsizde test edilip onaylanana kadar **`[Not Tested On Air]`** / `Pre-release` olarak işaretlenir.

### Yöntem 1: M5Launcher OTA (İnternetten Tek Tıkla Güncelleme)
*(M5Launcher `v2.6.0` ve üzeri gerekir)*

Cardputer'ın MicroSD kartındaki **`config.conf`** dosyasının `"favorite"` dizisine **bir kez** ekleyin:

- **Önerilen `Tested / Stable` sürüm (`v1.5.0.3`) için:**
```json
{
  "name": "Mini-QMX-ADV Stable",
  "fid": "",
  "link": "https://raw.githubusercontent.com/ErogluTalha/Mini-QMX-ADV/main/release/v1.5.0.3/Mini-QMX-ADV_v1.5.0.3.bin"
}
```
- **Her push'ta otomatik güncellenen en son derleme (`release/latest`) için:**
```json
{
  "name": "Mini-QMX-ADV Latest",
  "fid": "",
  "link": "https://raw.githubusercontent.com/ErogluTalha/Mini-QMX-ADV/main/release/latest/Mini-QMX-ADV.bin"
}
```

Ardından **M5Launcher → OTA → Favorite List** menüsünden **Install** (veya **Download** → SD karta kaydet) seçin.

### Yöntem 2: Manuel SD Kart / USB
1. [Releases](https://github.com/ErogluTalha/Mini-QMX-ADV/releases) sayfasından önerilen **`Tested / Stable`** sürümü ([Mini-QMX-ADV v1.4.0](https://github.com/ErogluTalha/Mini-QMX-ADV/releases/tag/v1.4.0)) indirip MicroSD kartta `/apps/` klasörüne kopyalayın ve M5Launcher'dan çalıştırın.
2. Doğrudan USB ile flashlamak için:
   ```bash
   pio run -t upload
   ```

---

## Klavye Kısayolları

### Global & Ortak Kısayollar *(FT8 / FT4 / WSPR / SSB'de Tek Tuş, CW'de Birebir Aynı Harfler `Fn+` ile)*
| FT8 / FT4 / WSPR / SSB | CW Modu | İşlev |
|---|---|---|
| `TAB` | `TAB` | **FT8 → FT4 → CW → WSPR → SSB** mod geçişi *(aktif TX sırasında kilitli)* |
| `` ` `` (Esc) | `` ` `` (Esc) | TX / CW Oto-Mesaj / Pratik aktifse **ACİL DURDUR**, değilse **Ayarlar Menüsü** |
| `BtnA` (G0) | `BtnA` (G0) | QMX+ GPS Saat & Tarih senkronu (`TM;` / `GP;`) |
| `X` | `Fn + X` | **RX Decode / Ekranı Temizle** |
| `B` | `Fn + B` | Band seçici (`160m – 6m`) |
| `G` | `Fn + G` | QMX+ GPS Saat & Tarih senkronu |
| `V` | `Fn + V` | **RX Ses Monitörü** (Hoparlör / 3.5mm) Aç/Kapat |
| `L` | `Fn + L` | SD Kart **ADIF QSO Log Görüntüleyici** (`DEL`×2 ile QSO silme) |
| `W` | `Fn + W` | **Waterfall Renk Paleti** (`Classic / Mono / Green / Rainbow`) |
| `-` / `=` | `Fn + -` / `Fn + =` | Waterfall kazancı `-5` / `+5` |
| `M` | `Fn + M` | **5 Sekmeli Ayarlar Menüsü** (`1–5`, `,` / `/` veya `Tab` ile sekme değiştir) |
| `U` / `H` | `Fn + U` / `Fn + H` | **USB Diagnostics** / **Keybindings Help** |

### SSB Sesli Haberleşme Moduna Özel Tuşlar
| Tuş | İşlev |
|---|---|
| `SPACE` | **PTT Aç / Kapat** (Dahili ES8311 Mic TX: `SS0;/TX;` → `RX;/SS2;`) |
| `1` / `2` | **SD Sesli CQ1 / CQ2 Gönder** (`ESC`/`SPACE` anında keser) |
| `K` | **SSB Voice Keyer** penceresini aç (`CQ1`/`CQ2` kayıt/TX + **3 sn Mic DSP Test**) |
| `Q` | **SSB QSO Logla** (`59/59` → `/Mini-QMX-ADV/qmx_log.adi`) |
| `T` | Kalibreli **`700 + 1900 Hz` 2-Tone PEP Testi** Aç/Kapat |
| `[` / `]` | **Mic Gain** `-10%` / `+10%` (`%25 – %200`, TX sırasında canlı çalışır) |
| `,` / `/` | QMX+ VFO frekansını seçili adım kadar Aşağı / Yukarı kaydır |
| `;` / `.` | Frekans adımını değiştir (`100 Hz / 500 Hz / 1 kHz / 5 kHz / 10 kHz`) |
| `S` | Yan bant değiştir: **USB (`MD2;`) / LSB (`MD1;`)** |
| `F` | Yerel RX Ses LPF filtresi (`1.8 kHz / 2.4 kHz / 2.8 kHz`) |

### FT8 / FT4 Moduna Özel Tuşlar
| Tuş | İşlev |
|---|---|
| `;` / `.` | Çözümlenen istasyonlarda Yukarı / Aşağı seç *(alt barda mesafe & yönü gösterir)* |
| `Enter` | Seçili istasyona yanıt ver ve **Auto-QSO** başlat |
| `T` veya `C` | **CQ** gönderimini Başlat / Durdur |
| `E` | TX slotu değiştir: **EVEN / ODD** |
| `Q` | CQ tipi değiştir: **CQ / CQ DX / CQ POTA / CQ SOTA** |
| `N` | RX Liste Filtresi: **ALL / CQ / NEW** |
| `F` / `K` | **Boş Frekans Bulucu** / **TX Frekansını Seçili İstasyona Eşitle** |
| `A` | **Auto-DT** — çözümlenen medyan DT ile saati otomatik hizala |
| `,` / `/` | TX ses tonunu `-25 Hz` / `+25 Hz` kaydır |
| `S` / `[` `]` | Slot sınırına hizala / Saat `-0.10s` / `+0.10s` ince ayar |

### WSPR-2 Beacon Moduna Özel Tuşlar
| Tuş | İşlev |
|---|---|
| `T` | Çift dakika (`:00 + 1s`) WSPR beacon gönderimini Başlat / Durdur |
| `P` | WSPR güç seviyesi (`23 / 27 / 30 / 33 / 37 dBm`) |
| `O` | **Çoklu Bant Gezme (Band Hopping):** `OFF / 40-30-20m / 20-17-15-10m / 80-10m(6B)` |
| `F` veya `,` / `/` | 1400–1600 Hz içinde boş frekans bul / ±10 Hz kaydır |

### CW Moduna Özel Tuşlar
| Tuş | İşlev |
|---|---|
| Harf / Rakam + `Enter` | QMX+ bağlıysa `KY;` ile gönder, **bağlı değilse hoparlör/3.5mm'den Mors pratik sesi çal** |
| `Fn + C` | **CW Görünümü:** `Decode → Zero-Beat → Mors 1/3 → 2/3 → 3/3` |
| `Fn + T` / `Fn + R` | **Zero-Beat Auto-Tune** (`FA;`) / **Son CW Mesajını Geri Yükle** |
| `Fn + S` | Hızlı **CW Squelch** (`Normal / Strict / Sensitive`) |
| `Fn + 1..4` | Hazır CW Makroları (`CQ`, `RST 599`, `TU 73`, `DE CALL`) |
| `Fn + Q` | **CW QSO Logla** (`→ /qmx_log.adi`) |
| `Fn + ;` / `Fn + .` | CW gönderim hızını (WPM) `+2` / `-2` değiştir (`KS;`) |
| `Fn + ,` / `Fn + /` | CW decode pitch frekansını `-25 Hz` / `+25 Hz` kaydır |

---

## Derleme ve Sürüm Hiyerarşisi (PlatformIO)

```bash
pio run
```

Derleme tamamlandığında `src/config.h` içindeki `APP_VERSION` değerine göre sürümler otomatik olarak arşivlenir (eski sürümler silinmez):

```text
release/
├── latest/
│   └── Mini-QMX-ADV.bin                    # Her zaman en güncel stabil derleme (M5Launcher OTA URL)
├── v1.4.0/
│   ├── Mini-QMX-ADV_v1.4.0.bin             # Sürüme özel arşiv .bin
│   ├── src_v1.4.0.zip                      # O sürümün tam kaynak kodu yedeği
│   └── build_info.txt                      # Tarih, boyut ve SHA256
└── Mini-QMX-ADV.bin
```

Tüm sürüm notları [CHANGELOG.tr.md](CHANGELOG.tr.md) dosyasında tutulur.
