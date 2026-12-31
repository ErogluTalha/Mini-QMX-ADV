<p align="center">
  <a href="CHANGELOG.md">🇬🇧 English</a> &nbsp;|&nbsp; <strong>🇹🇷 Türkçe</strong> &nbsp;·&nbsp; <a href="README.tr.md">← Ana Sayfa</a>
</p>

# Değişiklik Geçmişi (Changelog)

Bu proje 4 haneli sürüm şemasını izler: **`vANA.BÜYÜK_GÜNCELLEME.ÖZELLİK.BUGFIX`**
- **2. hane** (`v1.X.0`): Büyük Güncelleme | **3. hane** (`v1.3.Y`): Özellik Ekleme | **4. hane** (`v1.3.0.Z`): Bugfix / Minor Change
Her sürümün derlenmiş M5Launcher `.bin` dosyası ve `SHA256` bilgisi `release/v<SÜRÜM>/` klasöründe ayrı olarak saklanır; eski sürümler silinmez.

---

## [v1.5.1.1] - 2026-12-31
### Düzeltildi (TQSL / LoTW ADIF 3.1.4 `<BAND>` Alanı & FT4 `<SUBMODE>`)
- **ADIF QSO Kayıtlarına Zorunlu `<BAND>` Alanı Eklendi ([src/storage.cpp](src/storage.cpp)):**
  - QSO frekansından otomatik türetilen standart ADIF 3.1.4 `<BAND:N>` alanı (örn. `<BAND:3>40m`, `<BAND:3>20m`) eklendi; **TQSL (LoTW)**, QRZ ve POTA/SOTA imzalama/yükleme sırasında `Invalid BAND ()` hatası tamamen giderildi.
  - DX grid bilinmiyorsa boş `<GRIDSQUARE:0>` etiketi yazılmıyor; FT4 QSO'ları tam ADIF 3.1.4 uyumlu `<MODE:4>MFSK <SUBMODE:3>FT4` formatında kaydediliyor (Log Görüntüleyici ve QSO Stats geriye dönük uyumlu).

---

## [v1.5.1] - 2026-12-31
### Eklendi (Voice Keyer Ön Dinleme, SD Ayar Geri Yükleme, POTA/SOTA ADIF & FT8 Hold TX / Auto-Retry)
- **Voice Keyer Ön Dinleme (`K` Ekranında `P` Tuşu) ([src/ssb_tx_engine.h](src/ssb_tx_engine.h), [src/ssb_tx_engine.cpp](src/ssb_tx_engine.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - Voice Keyer penceresinde `CQ1` veya `CQ2` seçiliyken **`P`** tuşuna basarak DSP'den geçmiş kaydı havaya basmadan (**sıfır RF TX**) doğrudan Cardputer hoparlörü / 3.5mm'den ön dinleyebilirsin (`SPACE`/`ESC` anında keser).
- **Tek Tuşla SD'den Ayar Geri Yükleme (`Menü → STA → SD Restore`) ([src/storage.h](src/storage.h), [src/storage.cpp](src/storage.cpp), [src/main.cpp](src/main.cpp)):**
  - `/Mini-QMX-ADV/config_backup.txt` tüm istasyon, DSP, UI, POTA/SOTA, FT8, WSPR ve `M1–M8` bellek ayarlarını kapsayacak şekilde genişletildi.
  - `Menü → STA` içindeki **`SD Restore (Backup)`** ile sıfırlanan veya yeni bir Cardputer-Adv'a tüm ayarlar tek tuşla geri yüklenip NVS'e kaydedilir ve anında uygulanır.
- **POTA / SOTA ADIF Desteği (`Menü → STA → Act Mode` & `My Ref`) ([src/app_state.h](src/app_state.h), [src/storage.cpp](src/storage.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - `Act Mode: OFF / POTA / SOTA` ve `My Ref:` (örn. `TR-0042`, `TA/MR-001`) ayarlanabilir; aktifken FT8, FT4, CW ve SSB modlarında kaydedilen tüm QSO'lara `<MY_SIG:4>POTA/SOTA` ve `<MY_SIG_INFO:N>...` alanları otomatik eklenir.
- **FT8 / FT4 `Hold TX Freq` & Ayarlanabilir `Auto-Retry` Limiti (`Menü → FTx`) ([src/ft8_engine.cpp](src/ft8_engine.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - **`Hold TX` (`ON (Split)` varsayılan / `OFF (Follow RX)`):** Cevap verirken TX tonunu seçtiğin temiz frekansta kilitli tutar (`ON`) veya otomatik olarak istasyonun RX frekansına geçirir (`OFF`).
  - **`Auto-Retry` (`3 / 5 / 8 / OFF`, varsayılan `5` döngü):** Belirlenen döngü boyunca cevap gelmezse TX'i otomatik durdurup `"TX Auto-Stopped (No Reply)"` uyarısı verir.

---

## [v1.5.0.3] - 2026-12-31
> **Saha & Donanım Doğrulaması (`31.12.2026`):** Gerçek **QMX+ & Cardputer-Adv** üzerinde **FT8/FT4 çözümleme**, **`/Mini-QMX-ADV/` SD ADIF loglama**, **SSB Voice Keyer / 5 sn Mic DSP Testi**, **VOX-Hangover Noise Gate**, **Cap LoRa+GPS** ve **Bellek Kanalları** sahada canlı test edilmiş ve (`v1.5.0`–`v1.5.0.2` ile birlikte) önerilen **`Tested / Stable`** sürüm olarak doğrulanmıştır.

### Düzeltildi (SSB Noise Gate Hece Kesilmesi & 5 sn Mic DSP Testi)
- **SSB Adaptif Noise Gate, VOX-Hangover Ses Kapısına Yükseltildi ([src/ssb_tx_engine.cpp](src/ssb_tx_engine.cpp)):**
  - Konuşma sonrasında `noise_floor` eşiğini yukarı çekip yumuşak ünsüzleri/kelimeleri (ör. *"Oscar Whiskey Oscar"* derken *"Whiskey"*) kesen sıfır-beklemeli kapı yerine; **280 ms hangover tutma süresi**, ES8311 mikrofon seviyesine kalibre gürültü tabanı (`0.0006–0.0045`), sadece gerçek sessizlikte yavaş adaptasyon, yumuşak `1 ms / 100 ms` geçiş ve doğal `-16.5 dB` (`0.15`) taban eklendi.
- **Mic DSP Testi (Parrot) 5 Saniyeye Çıkarıldı ([src/config.h](src/config.h), [src/ui_display.cpp](src/ui_display.cpp), [src/ssb_tx_engine.cpp](src/ssb_tx_engine.cpp)):**
  - `SSB_MICTEST_SEC` süresi `3 sn → 5 sn` yapıldı (`SPACE` ile istenirse erken durdurulabilir); tam çağrı işareti fonetik testi kesilmeden kaydedilir.

---

## [v1.5.0.2] - 2026-12-31
### Düzeltildi (`/Mini-QMX-ADV/` SD Klasörü & ADIF Log Kaydı için FatFS Uzun Dosya Adı Desteği)
- **FatFS Uzun Dosya Adı (LFN) Desteği Açıldı (`CONFIG_FATFS_LFN_HEAP=y`) ([sdkconfig.defaults](sdkconfig.defaults), [sdkconfig.cardputer-adv](sdkconfig.cardputer-adv)):**
  - ESP-IDF varsayılan olarak `CONFIG_FATFS_LFN_NONE=y` (sadece 8.3 kısa dosya adları) ile derlendiği için `SD.mkdir("/Mini-QMX-ADV")` (12 karakter) sessizce başarısız oluyor; `qmx_log.adi`, `config_backup.txt` ve Voice Keyer `.pcm` dosyaları oluşturulamıyordu.
- **SD Başlatma & ADIF Log Yazımı Sağlamlaştırıldı ([src/storage.cpp](src/storage.cpp)):**
  - Ortak SPI hattında Cap LoRa+GPS takılıyken SD montajının etkilenmemesi için `SD.begin()` öncesinde Cap LoRa SX1262 CS (`GPIO 5`) pini `HIGH` seviyesine çekiliyor.
  - Eski `/qmx_log.adi` taşımasına kopyala+sil yedeği eklendi; ilk açılışta `/Mini-QMX-ADV/qmx_log.adi` dosyası ADIF 3.1.4 `<EOH>` başlığı ile otomatik oluşturuluyor ve her QSO yazımında klasör varlığı garanti altına alınıyor.

---

## [v1.5.0.1] - 2026-12-31
### Düzeltildi (`WARN: FTx Low RAM!` Açılış Bellek Hatası & Bitişik DRAM Optimizasyonu)
- **`WARN: FTx Low RAM!` & FT8/FT4 Çözümleme Başlatma Hatası Düzeltildi ([src/main.cpp](src/main.cpp), [lib/ft8_lib/common/monitor.c](lib/ft8_lib/common/monitor.c)):**
  - `ft8_engine_init()` açılışta `ui_init()` (49 KB ekran sprite'ları) ve `audio_dsp_init()` (18 KB FFT tamponları) öncesine alındı; `monitor_init()` içinde en büyük bitişik blok olan `wf.mag` ilk sırada ayrılarak PSRAM'siz ESP32-S3FN8'de heap parçalanması giderildi.
  - FT8 `monitor_init()` blok sayısı `93 → 86` olarak sınırlandı (`FT8_DECODE_TRIGGER_S = 13.10 sn` en fazla 82 blok kullanır); çözümleme kalitesinden hiç ödün vermeden **5.8 KB** bitişik DRAM geri kazanıldı.
- **~10 KB Ek Statik & Heap DRAM Geri Kazanıldı ([src/qmx_usb_host.cpp](src/qmx_usb_host.cpp), [src/ssb_tx_engine.cpp](src/ssb_tx_engine.cpp), [src/ft8_engine.cpp](src/ft8_engine.cpp)):**
  - `kUacOutRingSize` (`2048 → 1024`, `-4 KB` statik DRAM) ve `kFt8RingSize` (`2048 → 1024`, `-4 KB` heap DRAM) optimize edildi, `s_zeros` Flash `.rodata`'ya taşındı (`-960 B`) ve SD Voice Keyer akışı için ayrı `s_vk_pcm` yerine mevcut `s_mic_buf` / yerinde `s_mic_proc` dönüşümü kullanıldı (`-960 B`).
  - `USB_DIAG` ekranına ([src/ui_display.cpp](src/ui_display.cpp)) ve açılış ekranına toplam boş RAM yanında en büyük bitişik blok (`FreeK/MaxBlkK`) göstergesi eklendi.

---

## [v1.5.0] - 2026-12-30
### Eklendi (SD `/Mini-QMX-ADV/` Klasörü, SSB Voice Keyer, Cap LoRa+GPS, Bellek Kanalları & SSB QSO Log)
- **Özel SD Kart Uygulama Klasörü (`/Mini-QMX-ADV/`) ([src/config.h](src/config.h), [src/storage.cpp](src/storage.cpp)):**
  - Tüm SD dosyaları artık `/Mini-QMX-ADV/` altında toplanır: `qmx_log.adi`, `cq1.pcm`, `cq2.pcm`, `mic_test.pcm` ve okunabilir `config_backup.txt`.
  - Kök dizinde eski `/qmx_log.adi` varsa açılışta veri kaybı olmadan otomatik olarak `/Mini-QMX-ADV/qmx_log.adi` içine taşınır.
- **SSB Voice Keyer (CQ1 / CQ2) & 3 sn Mic DSP Testi ([src/ssb_tx_engine.h](src/ssb_tx_engine.h), [src/ssb_tx_engine.cpp](src/ssb_tx_engine.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - 6 aşamalı Speech DSP'den geçmiş en fazla 8 sn'lik `CQ1` ve `CQ2` sesli çağrı kayıtlarını SD karta kaydeder (kayıtta RF yayını yapılmaz, ek RAM harcamaz) ve SSB ekranında **`1`** / **`2`** tuşlarıyla (veya **`K`** penceresinden) tek tuşla QMX+'tan gönderir (`ESC`/`SPACE` anında keser).
  - Dahili **3 Saniyelik Mic DSP Testi**, kendi sesini DSP'den geçirip RF yayını yapmadan hemen hoparlör/kulaklıktan geri dinlemeni sağlar.
- **Cardputer-Adv Cap LoRa+GPS vs QMX+ GPS Seçimi (`Menü → STA → GPS Src`) ([src/cap_gps.h](src/cap_gps.h), [src/cap_gps.cpp](src/cap_gps.cpp), [src/time_sync.cpp](src/time_sync.cpp), [src/qmx_cat.cpp](src/qmx_cat.cpp)):**
  - **`QMX+ GPS`** (UART1 tamamen kapalı, sıfır yük), **`Cap LoRa+GPS`** (`GPIO 15` RX / `GPIO 13` TX, `LoRa CS=GPIO 5 HIGH`, `115200`/`9600` oto-baud NMEA `$GNRMC`/`$GPRMC`) veya **`Auto (Cap/QMX)`** seçilebilir.
  - Cap GNSS fix aldığında **UTC Saat**, **UTC Tarih** ve **4 haneli Maidenhead Grid** otomatik güncellenir; üst saat çubuğunda yeşil **`C`** ikonu görünür.
- **8 Hızlı Frekans Bellek Kanalı (`M1–M8`) ([src/app_state.h](src/app_state.h), [src/storage.cpp](src/storage.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - `Menü → GEN` ve `Menü → SSB` içinden erişilir; her kanal frekans + mod + USB/LSB bilgisini NVS'de saklar (`Enter` yükle, `S` kaydet, `DEL` sil).
- **SSB Hızlı QSO Loglama & İstatistikler (`Q` / `Menü → SSB`) ([src/ui_display.cpp](src/ui_display.cpp), [src/storage.cpp](src/storage.cpp), [src/main.cpp](src/main.cpp)):**
  - Ortak hızlı QSO log ekranı artık SSB (`59/59`, `SSB` ADIF modu) için de çalışır; `QSO Stats` ekranı **`FT8 / FT4 / CW / SSB`** sayaçlarını birlikte gösterir.

---

## [v1.4.0] - 2026-12-30
> **Saha & Donanım Doğrulaması (`30.12.2026`):** Gerçek **QMX+ & Cardputer-Adv** üzerinde **SSB Sesli Haberleşme (RX + Dahili Mikrofon TX)**, **FT8**, **FT4**, **CW** ve **WSPR-2** modlarında sahada canlı test edilmiş ve önerilen **`Tested / Stable`** sürüm olarak doğrulanmıştır.

### Eklendi (SSB Sesli Haberleşme RX/TX, 6 Aşamalı Speech DSP, 5 Sekmeli Menü & FT8 Çözümleme Güçlendirmesi)
- **Tek USB-C Kablo ile Half-Duplex SSB Sesli Haberleşme ([src/ssb_tx_engine.cpp](src/ssb_tx_engine.cpp), [src/usb_fifo_override.c](src/usb_fifo_override.c), [src/qmx_usb_host.cpp](src/qmx_usb_host.cpp), [src/qmx_cat.cpp](src/qmx_cat.cpp)):**
  - Özel ESP32-S3 USB-OTG FIFO paylaşımı (`92 RX / 16 NPTX / 92 PTX`, `--wrap=usb_dwc_hal_set_fifo_bias`) ile tek USB-C kablosu üzerinden eşzamanlı **CDC CAT + UAC 1.0 IN + UAC 1.0 OUT** (48 kHz 24-bit stereo).
  - Harici mikrofon gerekmeden Cardputer-Adv dahili **ES8311 mikrofonu** (ping-pong DMA) ve **hoparlör / 3.5mm** çıkışı ile güvenli half-duplex PTT (`SPACE` aç/kapa, `SS0;/TX;` → `RX;/SS2;`), canlı Mic Gain (`[`/`]`, `%25–%200`), kalibreli **`700 + 1900 Hz` 2-Tone PEP testi (`T`)**, `180 sn` zaman aşımı ve `30m` SSB TX kilidi.
  - **6 Aşamalı Canlı Speech DSP (`12 kHz`):** 4. derece Butterworth HPF (`300/380 Hz`) + `2.7 kHz` LPF, açılır/kapanır **DX Presence EQ (`+4.5 dB @ 2 kHz`)**, **Adaptif Oda Gürültüsü Kapısı**, seçilebilir **Kompresör (`OFF / Norm 3:1 / DX 6:1`)**, yumuşak `tanhf()` Peak Limiter ve **2. aşama post-limiter `300–2700 Hz` bandpass**.
  - **Hibrit SSB Ekranı & 5. Özel `[SSB]` Menü Sekmesi ([src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):** Canlı waterfall + büyük VFO + 24 segment Peak-Hold S-Metre + canlı TX Mic VU metre; menü **`GEN | FTx | CW | SSB | STA`** (`1–5` direkt geçiş) olarak genişletildi ve 7 özel SSB ayarı (`Sideband`, `Tune Step`, `RX Filter`, `Mic Gain`, `TX Comp`, `TX EQ`, `TX Gate`) eklendi.
- **FT8 / FT4 Çözümleme Kapasitesi & Zayıf Sinyal İyileştirmesi ([platformio.ini](platformio.ini), [src/ft8_engine.cpp](src/ft8_engine.cpp)):**
  - `FT8_MAX_CANDIDATES` (`40 → 90`, FT4'te `60`), `FT8_LDPC_ITERATIONS` (`12 → 20`) ve `FT8_MAX_DECODED_MSGS` (`24 → 32`) artırıldı.
  - 6 kHz FT8 girişine IMD üretmeyen yavaş otomatik seviye (`0..+30 dB`, hızlı attack / ~2 sn release) eklendi; zayıf 24-bit QMX+ sesi `ft8_lib` penceresinin ortasına taşınır, güçlü sinyaller kırpılmaz.

### Düzeltildi & Sağlamlaştırıldı
- **CW `ESC` Oto-Mesaj Kesme Düzeltmesi ([src/qmx_cat.cpp](src/qmx_cat.cpp), [src/main.cpp](src/main.cpp), [src/app_state.h](src/app_state.h)):** QMX+ `KY` oto-mesaj/makro süresi takip edilerek (`cw_tx_end_ms`) gönderim sırasında `ESC` basıldığında menü açmak yerine anında `KY0;`, `KY ;`, `KD0;`, `RX;` ile yayını keser.
- **SSB Konuşma Boşluğu SWR Koruması ([src/qmx_cat.cpp](src/qmx_cat.cpp)):** Hece arasındaki sıfır-güç sahte SWR sıçramalarını eler (aktif konuşmada ardışık 3 yüksek okuma gerekir), `>= 4.00:1` acil BS170 korumasını ise anında tetikler.
- **Genel Kararlılık & Temizlik ([src/cw_engine.cpp](src/cw_engine.cpp), [src/ft8_engine.cpp](src/ft8_engine.cpp), [src/wspr_engine.cpp](src/wspr_engine.cpp), [src/storage.cpp](src/storage.cpp), [src/qmx_usb_host.cpp](src/qmx_usb_host.cpp)):** `AlertBeep` hoparlör kanal 0'a alındı (RX monitör kanal 1 çakışması giderildi), aktif TX sırasında hoparlör bip/`Tab`/NVS/Auto-Dim kilitlendi, USB kopuşunda `uac_out_xfers` temizlendi ve ADIF okuma tamponları `288` bayta eşitlendi.

---

## [v1.3.1.3] - 2026-12-19
### Eklendi & İyileştirildi (Sıfır Ek Yük Ergonomi & Kullanım Kolaylığı Paketi)
- **Gecikmeli (Debounced) NVS Flash Kaydı ([src/storage.h](src/storage.h), [src/storage.cpp](src/storage.cpp), [src/main.cpp](src/main.cpp)):**
  - Hızlı ayar tuşlamalarında (`, / /`, `- / =`, `Fn+; / .`, `Fn+, / /`, palet/kontrast/filtre/squelch/RX Audio vb.) her basışta 26 NVS anahtarını SPI flash'a yazmak yerine 2 sn bekleyip tek seferde kaydeder; takılmaları önler ve flash ömrünü korur (menü `Esc` ile kapanırken bekleyen ayarlar anında yazılır).
- **Menü & Liste Gezinme Konforu ([src/main.cpp](src/main.cpp), [src/ui_display.h](src/ui_display.h), [src/ui_display.cpp](src/ui_display.cpp)):**
  - `MENU`, `SELECT_BAND`, `CW_MACROS` ve `VIEW_LOG` listelerinde `;` / `.` ile baş↔son döngüsel sarma (wrap-around) eklendi.
  - `MENU` açıkken **`1–4`** tuşlarıyla doğrudan **`GEN | FTx | CW | STA`** sekmesine tek tuşla geçiş eklendi.
- **CW Saha Hızı Kısayolları ([src/cw_engine.h](src/cw_engine.h), [src/cw_engine.cpp](src/cw_engine.cpp), [src/main.cpp](src/main.cpp)):**
  - **`Fn+T` (Zero-Beat Auto-Tune):** Geçerli CW kilidi varken ölçülen frekans sapmasını `FA;` ile QMX+ VFO'suna uygulayıp sinyali tek tuşla merkeze hizalar.
  - **`Fn+R` (Son CW Mesajını Geri Yükle):** Gönderilen son CW mesajını otomatik yollamadan **`TX(WPM)>`** satırına geri doldurur (`Enter` ile gönderilir, öncesinde düzenlenebilir).
  - **`Fn+S`:** Menüye girmeden hızlı **`CW Squelch`** (`Normal / Strict / Sensitive`) geçişi.
- **FT8/FT4 DT Doğruluk Düzeltmesi & `K` Kısayolu ([src/ft8_engine.h](src/ft8_engine.h), [src/ft8_engine.cpp](src/ft8_engine.cpp), [src/main.cpp](src/main.cpp)):**
  - Slot başlangıcında ses tamponu temizlenip ilk bloğun slot içi başlangıç zamanı (`s_cap_start_s`) DT hesabına eklenerek geç kayıt kaynaklı sahte `-0.8..-1.0s` DT sapması giderildi.
  - **`K`** kısayolu ile FT8/FT4 TX ton frekansı tek tuşla seçili istasyonun frekansına eşitlenebilir (`TX -> xxxx Hz (Match)`).
- **Yardım & Alt Çubuk Güncellemesi ([src/ui_display.cpp](src/ui_display.cpp)):** Ana ekranın 4 bölge düzeni değiştirilmeden yeni kısayollar `HELP` ve dönen alt çubuk sayfalarına eklendi.

---

## [v1.3.1.2] - 2026-12-19
> **Saha & Donanım Doğrulaması (`19.12.2026`):** Gerçek **QMX+ & Cardputer-Adv** üzerinde sahada test edilmiş ve önerilen **`Tested / Stable`** sürüm olarak doğrulanmıştır.

### Düzeltildi (Açılış Mors Ekranı USB Host / CAT Başlatmasından Ayrıldı)
- **Açılış Mors Ekranı USB Host & CAT Öncesine Alındı ([src/main.cpp](src/main.cpp)):**
  - `cw_engine_play_splash_callsign()` çağrısı `qmx_usb_host_init()` ve `cat_poll_task` başlatılmadan tamamen **önce** çalışacak şekilde taşındı ve açılış sonrası klavye durumu temizlendi; böylece açılış Mors introsu çalarken USB Host/CAT bağlantısı kurulmaz ve hiçbir CW komutu gönderilmez.
- **İlk CW CAT Bağlantı Sırası Sadeleştirildi ([src/qmx_cat.cpp](src/qmx_cat.cpp)):**
  - İlk bağlantı komut aralıkları artırıldı (`40 ms`) ve bağlantıda yalnızca temiz `RX;` gönderimi bırakıldı (`KD0;` sadece `ESC` ile CW iptalinde tutuluyor).

---

## [v1.3.1.1] - 2026-12-19
### Düzeltildi (CW Modunda QMX+ Açılışında Gönderimde Takılı Kalma)
- **USB CDC Bağlantısında DTR/RTS Kapatıldı ([src/qmx_usb_host.cpp](src/qmx_usb_host.cpp)):**
  - `SET_CONTROL_LINE_STATE` komutu `DTR=1, RTS=1` (`0x0003`) yerine **`DTR=0, RTS=0` (`0x0000`)** olarak değiştirildi; böylece CW modunda QMX+ açıldığında veya USB bağlandığında `Key from USB DTR` / PTT yüzünden telsizin sürekli gönderimde (TX) kilitlenmesi önlendi.
- **Güçlendirilmiş CAT Bağlantı & CW İptal Güvenliği ([src/qmx_cat.cpp](src/qmx_cat.cpp)):**
  - Soğuk açılış CAT bekleme süresi artırıldı (`250 ms` → `400 ms`), CW modunda bağlantı anında açık **`KD0;`** + **`RX;`** güvenlik komutu eklendi, `KS` yalnızca CW modunda gönderilir hale getirildi ve `ESC` CW iptaline **`KY0;`** + **`KD0;`** + **`RX;`** sırası eklendi.

---

## [v1.3.1] - 2026-12-18
### Eklendi & İyileştirildi (5 Kanallı Hann Goertzel CW DSP, Zero-Beat İbresi & Mors Kopya Sayfaları)
- **Geliştirilmiş CW Çözücü DSP ([src/cw_engine.cpp](src/cw_engine.cpp)):**
  - QMX+ 300 Hz CW filtresiyle çakışan `±260 Hz` dış-bant gürültü referansı kaldırıldı.
  - Yerine **`-80 / -40 / 0 / +40 / +80 Hz`** aralığında **5 kanallı Hann-pencereli dar Goertzel bankı** (16 ms pencere / 8 ms adım) ile parabolik oto-ton kilidi eklendi; ölçülen Hz sapması canlı olarak Zero-Beat ibresine aktarılır.
  - Bant-içi ton yoğunluğu, zamansal sessiz-aralık gürültü tabanı takibi ve **`<20 ms` QRN parazit elemesi** eklendi; geçersiz/bozuk Mors dizileri sessizce yutulur (ekrana asla `'*'` basılmaz).
  - `Menü → CW` altına 3 kademeli, NVS kayıtlı **`CW Squelch`** (`Normal` / `Strict` / `Sensitive`) eklendi.
- **Çoklu Görünümlü CW Ekranı (`Fn+C` & `Menü → CW → CW View`) ([src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - Alttaki sarı `TX(18W)>` yazım satırı sabit kalırken üstteki `240×44` alan 5 görünüm arasında döner: **`Decode` → `Zero-Beat` → `Mors 1/3 (A-R)` → `Mors 2/3 (S-Z, 0-9)` → `Mors 3/3 (Q-Kodları)`**.
  - **Zero-Beat Ekranı:** Canlı `-80..+80 Hz` frekans hizalama ibresi (`±15 Hz` içinde yeşil), canlı akan nokta/çizgi zamanlama şeridi ve 4 makro özeti.
  - CW alt bar tuş rehberi ile `Keybindings Help` ekranı **`Fn+C`** ile güncellendi ve `CMakeLists.txt` proje adı `Mini-QMX-ADV` yapıldı.

---

## [v1.3.0.2] - 2026-12-16
> **Saha & Donanım Doğrulaması (`17.12.2026`):** Gerçek **QMX+ & Cardputer-Adv** üzerinde sahada test edilmiş ve önerilen **`Tested / Stable`** sürüm olarak doğrulanmıştır.

### İyileştirildi (FTx/WSPR Tek Tuş + CW'de Aynı Harfler `Fn+`)
- **Doğal & Tutarlı Kısayol Kullanımı ([src/main.cpp](src/main.cpp), [src/ui_display.cpp](src/ui_display.cpp)):**
  - Ortak işlemler (`X`: Temizle, `B`: Bant, `G`: GPS, `V`: RX Ses, `L`: Log, `W`: Waterfall Palet, `-`/`=`: Kazanç, `M`: Menü, `U`: USB Diag, `H`: Yardım) **FT8, FT4 ve WSPR**'da tek tuşla (ve istenirse `Fn+` ile), yazı yazılan **CW** modunda ise birebir aynı harflerle **`Fn + <TUŞ>`** olarak çalışır.
  - Alt bar sayfaları ve `Keybindings Help` (`All(CW:Fn+)`) bu ergonomik düzene göre güncellendi.

---

## [v1.3.0.1] - 2026-12-16
### İyileştirildi (Ortak `Fn+` Kısayol Standardı & Menü Düzeni)
- **Tüm Modlarda Ortak `Fn+` Kısayol Standardı ([src/main.cpp](src/main.cpp), [src/ui_display.cpp](src/ui_display.cpp)):**
  - `FT8`, `FT4`, `CW` ve `WSPR` modlarının tamamında ortak işlemler aynı **`Fn+`** kombinasyonlarına bağlandı:
    - **`Fn+X`:** RX Decode / Ekranı Temizle *(CW ekranındaki çözümlenen Mors metnini de anında siler)*
    - **`Fn+B`:** Bant Seçimi, **`Fn+G`:** GPS Saat/Tarih Senkronu, **`Fn+V`:** RX Ses Monitörü Aç/Kapat
    - **`Fn+L`:** QSO Log Listesi, **`Fn+W`:** Waterfall Renk Paleti, **`Fn+-` / `Fn+=`:** Waterfall Kazancı
    - **`Fn+M`:** Menü, **`Fn+U`:** USB Diagnostics, **`Fn+H`:** Keybindings Help
  - CW modunda QSO kaydetme kısayolu **`Fn+Q`** olarak netleştirildi (böylece `Fn+L` her modda Log Listesi, `Fn+V` her modda RX Ses olarak tutarlı çalışır).
- **Menü & Yardım Ekranı Düzeni ([src/ui_display.cpp](src/ui_display.cpp)):**
  - `Keybindings Help` seçeneği `CW` sekmesinden **`GEN`** sekmesine taşındı ve yardım ekranı ile alt bardaki sıralı tuş sayfaları yeni ortak `Fn+` düzenine göre güncellendi.

---

## [v1.3.0] - 2026-12-16
### Yeni Büyük Sürüm (Kategorili Menü, Saha QoL Paketi & Sıralı Tuş Rehberi)
- **4 Sekmeli Kategorili Ayarlar Menüsü ([src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - Uzun tek liste yerine **`GEN` | `FTx` | `CW` | `STA`** olmak üzere 4 kategoriye ayrıldı; menü içinde **`,` / `/` (veya `Tab`)** ile sekmeler arasında anlık geçiş yapılır.
- **Animasyonsuz Sıralı Alt Tuş Rehberi ([src/ui_display.cpp](src/ui_display.cpp)):**
  - Her modun (`FT8/FT4`: `1/4–4/4`, `CW`: `1/3–3/3`, `WSPR`: `1/2–2/2`) tüm kısayol tuşları alt barda 3 saniyede bir net sayfalar halinde sırayla gösterilir; istasyon seçimi değiştiğinde anında `1/4` mesafe sayfasına döner.
- **Mesafe & Pusula Yönü + FT8/FT4 Liste Filtresi ([src/ui_display.cpp](src/ui_display.cpp), [src/ft8_engine.cpp](src/ft8_engine.cpp)):**
  - Kendi Grid'iniz ile seçili istasyonun Grid'inden anlık mesafe ve pusula yönü hesabı (ör. **`1840km NW`**).
  - **`N`** tuşu (veya `Menü → FTx → RX Filter`) ile **`ALL` / `CQ` / `NEW`** (sadece daha önce çalışılmamış CQ'lar) filtresi; sizi çağıran istasyonlar her filtrede en üstte korunur.
- **"Beni Çağıran Var / QSO Bitti" Uyarı Bipi ([src/cw_engine.cpp](src/cw_engine.cpp), [src/ft8_engine.cpp](src/ft8_engine.cpp)):**
  - `Menü → GEN → AlertBeep` ile kontrol edilen, RX sesini bozmayan sanal hoparlör kanalı üzerinden sizi çağıran istasyonda tek kısa bip, tamamlanan QSO'da çift tonlu onay sesi.
- **WSPR-2 Çoklu Bant Gezme / Band Hopping ([src/wspr_engine.cpp](src/wspr_engine.cpp)):**
  - WSPR modunda **`O`** tuşu (veya `Menü → FTx → WSPR Hop`) ile **`OFF` / `40/30/20m` / `20/17/15/10m` / `80-10m(6B)`** çoklu bant beacon döngüsü; her tamamlanan beacon sonrası otomatik sonraki banda geçer ve QMX+ VFO'sunu ayarlar.
- **Ekran Parlaklığı & Otomatik Karartma ([src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - `Menü → GEN → Bright` (`%25 / %50 / %75 / %100`) ve `Auto-Dim` (`OFF / 30s / 60s / 120s`); TX sırasında asla kararmaz ve karardığında ilk tuş basışı yanlışlıkla TX başlatmadan yalnızca ekranı uyandırır.
- **QSO İstatistik Ekranı ([src/storage.cpp](src/storage.cpp), [src/ui_display.cpp](src/ui_display.cpp)):**
  - `Menü → STA → QSO Stats` üzerinden SD karttaki `/qmx_log.adi` dosyasının toplam QSO, mod (`FT8 / FT4 / CW`) ve bant bazlı özeti (`L` tuşu ile doğrudan log listesine geçiş).

---

## [v1.2.4.6] - 2026-12-16
> **Donanım Doğrulaması (`16.12.2026`):** Gerçek **QMX+ & Cardputer-Adv** üzerinde test edilmiş ve stabil çalıştığı doğrulanmıştır.

### Eklendi & İyileştirildi (CW TX WPM/Pitch Geri Bildirimi & Log'dan QSO Silme)
- **CW Gönderim Hızı (WPM) & Ton (Pitch) Görsel Geri Bildirimi ([src/main.cpp](src/main.cpp), [src/ui_display.cpp](src/ui_display.cpp)):**
  - CW ekranındaki sarı gönderim satırında mevcut TX hızı artık her zaman görünür: **`TX(18W)> ...`**.
  - `Fn+;` / `Fn+.` ile CW gönderim hızı değiştirildiğinde alt barda anlık **`CW TX Speed: XX WPM`**, `Fn+,` / `Fn+/` ile CW tonu değiştirildiğinde **`CW Pitch: XXX Hz`** bildirimi gösterilir.
- **ADIF QSO Log Ekranından Güvenli QSO Silme ([src/storage.cpp](src/storage.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - `View QSO Log` ekranında (`L` / CW'de `Fn+V` / `Menü → View QSO Log`) seçili kaydı silmek için güvenli 2 adımlı **`DEL`** onayı eklendi: ilk `DEL` basışında satır kırmızıya dönerek **`DEL <CALL>? [DEL]Yes [;/.]No`** uyarısı çıkar, ikinci `DEL` basışında kayıt SD karttaki `/qmx_log.adi` dosyasından atomik olarak silinir ve Worked-B4 (daha önce çalışılan istasyon) listesi otomatik yenilenir (`;`/`.` veya `Enter` iptal eder).

---

## [v1.2.4.5] - 2026-12-15
> **Donanım Doğrulaması (`16.12.2026`):** Gerçek **QMX+ & Cardputer-Adv** üzerinde **FT8**, **FT4**, **CW** ve **WSPR-2** (beacon alımı dahil) bölümleri tek tek test edilmiş ve sorunsuz/sağlam çalıştığı doğrulanmıştır.

### Eklendi (Açılışta Mors Çağrı İşareti Girişi)
- **Açılış Ekranında Harf Harf Beliren Büyük Çağrı İşareti & Mors Girişi ([src/cw_engine.cpp](src/cw_engine.cpp), [src/main.cpp](src/main.cpp)):**
  - Uygulama açılış ekranında (`Mini-QMX-ADV`), kullanıcının kayıtlı çağrı işareti (`Menü → Callsign`) Cardputer-Adv hoparlöründen / 3.5mm çıkışından seçili CW tonunda (min. 22 WPM) Mors kodu olarak çalınır; her harfin Mors'u bittikçe o harf ekranda büyük puntoda belirerek çağrı işaretini oluşturur.
  - Çağrı işareti tamamlandığında otomatik olarak ana ekrana geçer; aceleniz varsa herhangi bir tuşa veya `BtnA`'ya basarak anında atlayabilirsiniz (`Spk Vol: 0%` ise sessiz geçer).

---

## [v1.2.4.4] - 2026-12-15
### Değiştirildi (Proje Yeniden Adlandırma — `Mini-QMX-ADV`)
- **Proje ve Uygulama Adı `Mini-QMX-ADV` Olarak Güncellendi:**
  - Açılış ekranı (`APP_NAME`), Ayarlar Menüsü başlığı (`MINI-QMX-ADV`), hazır bildirimi ve ADIF log başlığı (`<PROGRAMID:12>Mini-QMX-ADV`) güncellendi ([src/config.h](src/config.h), [src/main.cpp](src/main.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/storage.cpp](src/storage.cpp)).
  - M5Launcher derleme ve GitHub Release dosya adları `Mini-QMX-ADV_v<SÜRÜM>.bin` / `Mini-QMX-ADV.bin` olarak güncellendi ([scripts/post_build_m5launcher.py](scripts/post_build_m5launcher.py), [.github/workflows/build.yml](.github/workflows/build.yml)).
  - GitHub depo bağlantıları ve dokümantasyon `Mini-QMX-ADV` olarak yenilendi ([README.md](README.md)).

---

## [v1.2.4.3] - 2026-12-15
### Düzeltildi & İyileştirildi (FT8/FT4 Decode Durması & Waterfall Palet/Kontrast)
- **FT8/FT4 Decode Durması ("DECODE Çıkmıyor / Reset Gerekiyor") Hatası Kalıcı Giderildi ([lib/ft8_lib/common/monitor.c](lib/ft8_lib/common/monitor.c), [src/ft8_engine.cpp](src/ft8_engine.cpp), [src/time_sync.cpp](src/time_sync.cpp)):**
  - **Sıfır bellek parçalanmalı kalıcı FT8/FT4 bellek havuzu (`monitor_reconfigure`):** Daha önce FT8 ↔ FT4 mod geçişlerinde ~78 KB ardışık RAM serbest bırakılıp yeniden `malloc()` edildiği için menü/SD kullanımı sonrası heap parçalanması oluştuğunda `s_mon_ready = false` kalıyor ve yeniden başlatana kadar hiçbir FT8/FT4 döngüsü çözümlenmiyordu. Artık FT8 boyutlu tek havuz açılışta bir kez ayrılır ve tüm FT8 ↔ FT4 geçişlerinde sıfır `malloc/free` ile yerinde yeniden yapılandırılır.
  - **Saat senkronu / negatif zaman slot kilidi düzeltildi:** `time_sync_slot_index_for()` artık negatif zaman ofsetlerinde `0`'da kilitlenmez ve `ftx_task()` GPS `TM;` / `Auto-DT` saat sıçramalarında döngüyü otomatik sıfırlar.
- **Waterfall Renk Paleti & Kontrast Ayarları ([src/ui_display.cpp](src/ui_display.cpp), [src/audio_dsp.cpp](src/audio_dsp.cpp), [src/main.cpp](src/main.cpp), [src/storage.cpp](src/storage.cpp)):**
  - **`Menü → WF Color` (ve canlı `W` / CW'de `Fn+W` kısayolu):** 4 seçilebilir renk paleti eklendi — **`Classic`** (varsayılan, WSJT-X tarzı siyah-lacivert zemin + net sarı/turuncu/kırmızı çizgiler), **`Mono`** (yüksek kontrast siyah-beyaz), **`Green`** (fosfor yeşil), **`Rainbow`**.
  - **`Menü → WF Contr`:** 3 keskinlik kademesi eklendi — **`Normal`**, **`Sharp`** (varsayılan — zayıf arka plan gürültüsünü siyaha keser, sinyal çizgilerini keskinleştirir) ve **`Ultra`**.
  - **`-` / `=` Gain Bildirimi:** Waterfall kazancı değiştirildiğinde alt barda anlık `WF Gain: xx` bilgisi gösterilir ve ayar NVS'ye kalıcı kaydedilir.

---

## [v1.2.4.2] - 2026-12-15
### Düzeltildi & Eklendi (FT8/FT4 Oto-QSO, Döngü Temizliği, TX Waterfall & ADIF Tarih)
- **ADIF `<QSO_DATE:8>` Desteği — QMX+ GPS `GP;` & QSO Sonrası Tarih Girişi ([src/qmx_cat.cpp](src/qmx_cat.cpp), [src/time_sync.cpp](src/time_sync.cpp), [src/storage.cpp](src/storage.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - `/qmx_log.adi` kayıtlarına artık standart ADIF 3.1.4 **`<QSO_DATE:8>YYYYMMDD`** alanı yazılır (LoTW, QRZ, ClubLog ve eQSL uyumlu) ve `View QSO Log` (`L`) ekranında tarih (`AA/GG`) gösterilir.
  - QMX+ zaman senkronunda (`G` / `BtnA` / otomatik bağlanma) `TM;` komutuna ek olarak QMX+ GPS tarih komutu **`GP;`** (firmware 1.04_004+) sorgulanır; GPS tarih dönerse otomatik alınır ve gece yarısı UTC geçişlerinde takvim otomatik +1 gün ilerler.
  - QMX+ GPS tarihi alınamazsa (eski firmware veya GPS kilidi yoksa) ve oturumda henüz tarih girilmediyse, ilk QSO tamamlandığında otomatik olarak **`QSO DATE (YYYYMMDD) -> ADIF`** penceresi açılır (son kaydedilen tarih ön-dolu gelir; `Enter` ile onaylanır, oturumdaki sonraki QSO'lar tekrar sormadan bu tarihle kaydedilir).
  - Ayrıca **`Menü → UTC Date`** satırından tarih istendiği zaman önceden girilebilir.
- **Auto-QSO Tam Otomatik İlerleme Düzeltmeleri ([src/ft8_engine.cpp](src/ft8_engine.cpp), [src/config.h](src/config.h), [src/ui_display.cpp](src/ui_display.cpp)):**
  - **Yönlendirmeli 3 kelimeli CQ ayrıştırma hatası giderildi:** `CQ DX <ÇAĞRI>` / `CQ POTA <ÇAĞRI>` gibi grid içermeyen 3 kelimeli CQ'larda `dx_call` alanının `"DX"` olarak kaydedilmesi ve bu yüzden karşı istasyonun cevabının Auto-QSO tarafından eşleştirilememesi düzeltildi.
  - **Önekli bileşik çağrı işaretleri & Hash tablosu:** `TA2/DL1ABC` gibi önekli çağrı işaretleri artık doğru taban çağrı işaretiyle eşleşiyor; kendi çağrı işaretimiz ve aktif DX istasyonu `ft8_lib` hash tablosuna otomatik eklenerek Type-4 non-standard cevapların `<...>` yerine çağrı işaretiyle çözülmesi sağlandı.
  - **Decode süresi / TX slot kaçırma koruması:** FT8 decode tetikleme `13.10s`, FT4 `5.60s` olarak öne çekildi; TX kuruluyken sıradaki TX slotuna `0.32s` kala düşük skorlu gürültü adayları kesilerek `+0.48s` gönderiminin asla kaçırılmaması sağlandı (`tx_win` toleransı da genişletildi).
  - **`RR73` sonrası otomatik durdurma & tekil ADIF kaydı:** `RR73` veya `73` gönderildikten sonra TX otomatik durur (karşı istasyon `RR73`'ü duymayıp tekrar `R-xx` gönderirse Auto-QSO otomatik yeniden `RR73` yollar) ve aynı QSO'nun `/qmx_log.adi` dosyasına çift yazılması engellendi.
  - **Alt durum çubuğunda `AUTO` / `MAN` göstergesi:** `Auto QSO` ayarının açık (`EA`/`OA`, `AUTO`) veya kapalı (`EM`/`OM`, `MAN`) olduğu artık ana ekranda doğrudan görünür.
- **Her RX Döngüsünde Otomatik Liste Temizliği ([src/ft8_engine.cpp](src/ft8_engine.cpp)):**
  - Her FT8 (15 sn) veya FT4 (7.5 sn) alım döngüsü çözümlendiğinde önceki döngüye ait eski istasyonlar titreme olmadan otomatik temizlenir ve yalnızca güncel döngünün istasyonları öncelik sırasıyla listelenir (TX slotu boyunca son RX listesi ekranda kalır).
- **Gönderme (TX) Sırasında Waterfall Devre Dışı ([src/audio_dsp.cpp](src/audio_dsp.cpp), [src/ui_display.cpp](src/ui_display.cpp)):**
  - TX aktifken waterfall FFT hesaplaması, kaydırma ve alıcı decoder beslemesi durdurulur; waterfall alanında temiz bir `TX ACTIVE - WATERFALL PAUSED` göstergesi (gönderme ton frekansı ve canlı SWR ile birlikte) gösterilir ve RX'e dönünce temizce devam eder.

---

## [v1.2.4.1] - 2026-12-15
### Düzeltildi (FT8/FT4 Saha Testi Hotfix)
- **Auto-QSO Rapor İlerleme Hatası Giderildi ([src/ft8_engine.cpp](src/ft8_engine.cpp)):**
  - Karşı istasyondan sinyal raporu (`-09`, `R-09`, `RR73`, `73`) geldiğinde veya doğrudan bize cevap veren/rapor gönderen bir satıra `Enter` basıldığında artık düz Grid çağrısına takılı kalmıyor; otomatik olarak doğru QSO aşamasına (`R-xx → RR73 → 73`) geçiyor ve ekranda `AUTO-> ...` bildirimi gösteriyor.
  - `<CALL>` köşeli parantezli, `/P` / `/R` ekli ve tek haneli raporlu FT8/FT4 mesajları da güvenilir şekilde eşleştiriliyor.
- **Öncelik Sıralı RX Mesaj Listesi ([src/ft8_engine.cpp](src/ft8_engine.cpp), [src/ui_display.cpp](src/ui_display.cpp)):**
  - Çözümlenen istasyonlar artık öncelik sırasıyla listelenir: **1) Bana cevap veren / beni çağıranlar (Sarı)** → **2) Yeni CQ çağrıları (Yeşil)** → **3) Daha önce çalışılan CQ'lar (`*`)** → **4) Diğer QSO'lar**.
  - Bize yönelik yeni bir mesaj geldiğinde imleç otomatik en üste (0. satıra) odaklanır.
- **FT8 ↔ FT4 / Band Geçişinde Liste Temizleme ([src/main.cpp](src/main.cpp)):**
  - Mod veya band değiştirildiğinde önceki FT8/FT4 mesajları ve eski `Auto-DT` bilgisi otomatik temizlenir; listeler artık birbirine karışmaz.
- **Otomatik Kontrastlı Waterfall ([src/audio_dsp.cpp](src/audio_dsp.cpp)):**
  - Her karede 25. yüzdelik gürültü tabanı (`auto-baseline`) takip edilerek arka plan sakin koyu mavi/siyah tonlarda tutulur, gerçek FT8/FT4/CW sinyalleri net camgöbeği/sarı/kırmızı olarak öne çıkar (`-` / `=` ile ince parlaklık ayarı korunur).

---

## [v1.2.4] - 2026-12-15
### İyileştirildi
- **RX Ses Monitörü AGC Kazancı `+72 dB`'ye Çıkarıldı ([src/audio_dsp.cpp](src/audio_dsp.cpp)):**
  - Gerçek QMX+ ölçümünde (`Pk: -79 dBFS` antensiz gürültü tabanı) önceki `-66 dBFS` taban eşiği ve `+54 dB` sınırı sesi çok kısık bırakıyordu.
  - AGC taban eşiği `-88 dBFS`'ye (`0.00004`), maks. kazanç `4000×` (`+72 dB`) seviyesine çekildi ve akış başlangıcında `setVolume` garantilendi; böylece antensiz `-79 dBFS` alıcı hışırtısı bile net duyulur, güçlü sinyallerde AGC otomatik kısar.

---

## [v1.2.3] - 2026-12-15
### İyileştirildi
- **RX Ses Monitörü Dijital AGC (+54 dB) & Yumuşak Sınırlayıcı ([src/audio_dsp.cpp](src/audio_dsp.cpp)):**
  - QMX+ 24-bit USB ses çıkışı antensiz/düşük sinyalde `-60 ile -75 dBFS` civarında geldiği için sabit `3×` kazanç hoparlörde duyulmuyordu.
  - Hızlı atak / yavaş bırakmalı **Dijital AGC** (`+54 dB` maks. kazanç) ve yumuşak klip sınırlayıcı eklenerek hem antensiz alıcı hışırtısı hem güçlü FT8/CW sinyalleri net ve temiz duyulacak seviyeye getirildi.
  - Her 20 ms ses paketinde gereksiz I2C `setVolume()` çağrısı kaldırıldı (daha temiz ses akışı).
- **USB Diag Ses Seviyesi ([src/ui_display.cpp](src/ui_display.cpp)):** `U` ekranında canlı gelen QMX+ USB ses tepe seviyesi (`Pk:-xxdB`) gösterimi eklendi.

---

## [v1.2.2] - 2026-12-15
### Eklendi
- **Canlı RX Ses Monitörü — Hoparlör / 3.5mm Kulaklık ([src/audio_dsp.cpp](src/audio_dsp.cpp), [src/ui_display.cpp](src/ui_display.cpp), [src/main.cpp](src/main.cpp)):**
  - QMX+ USB'den gelen 48 kHz ses akışı desime edilip (`12 kHz`) kesintisiz üçlü-tampon (`M5Cardputer.Speaker.playRaw`) ile Cardputer-Adv dahili **ES8311 hoparlörüne** veya **3.5mm kulaklık çıkışına** düşük gecikmeyle (~25 ms) yönlendirilir.
  - **`Menü → RX Audio : ON / OFF`** seçeneği ve anlık kısayol (**FT8/FT4/WSPR'da `V`**, **CW'de `Fn + A`**) ile açılıp kapatılabilir; ayar NVS'ye kalıcı kaydedilir.
  - Ses şiddeti **`Menü → Spk Vol`** (`%0–%100`) üzerinden ayarlanır; TX anında veya çevrimdışı CW pratik çalarken RX monitör sesi otomatik kesilir.

---

## [v1.2.1] - 2026-12-14
### Düzeltildi (QMX+ USB-C Doğrudan Bağlantı Fix!)
- **QMX+ Composite USB-C Enumeration Çözüldü ([platformio.ini](platformio.ini), [sdkconfig.defaults](sdkconfig.defaults)):**
  - Hibrit **Arduino + ESP-IDF 5.4** derleme yapısına geçilerek ESP-IDF USB Host yığını kaynaktan özel `sdkconfig.defaults` ile derlendi:
    - `CONFIG_USB_HOST_CONTROL_TRANSFER_MAX_SIZE=2048` (önceki hazır Arduino kütüphanesindeki `256 B` limiti, QMX+'ın >256 B bileşik CDC+UAC konfigürasyon tanımlayıcısını keserek bağlantıyı engelliyordu!)
    - `CONFIG_USB_HOST_HW_BUFFER_BIAS_IN=y` (ESP32-S3 USB FIFO'su 48 kHz 24-bit UAC Isochronous IN ses akışı için optimize edildi)
    - `CONFIG_ESP_CONSOLE_SECONDARY_NONE=y` (ikincil USB-Serial-JTAG konsolu kapatılarak GPIO 19/20 USB-OTG PHY tamamen USB Host'a bırakıldı)
    - QMX+ STM32F446 zamanlamalarına uyumlu USB Reset/Recovery süreleri (`50 ms` / `100 ms`).
- **USB Host Sürücüsü İyileştirildi ([src/qmx_usb_host.cpp](src/qmx_usb_host.cpp)):**
  - Açılışta önceden takılı olan QMX+ cihazlarını otomatik tarama (`usb_host_device_addr_list_fill`) eklendi.
  - UAC `SET_CUR` yalnızca cihaz gerçekten örnekleme hızı kontrolü destekliyorsa gönderiliyor (sabit 48 kHz QMX+ EP0 kararlılığı).
  - USB Host başlatma sırası `ft8_engine_init()` öncesine alınarak temiz DMA belleği garantilendi.
### Eklendi
- **Canlı USB Host Tanı Ekranı (`U` veya `Menü → USB Host Diagnostics`):** Host kurulum kodu, algılanan `VID:PID`, Config Descriptor boyutu, CDC/UAC arayüz & endpoint'leri, ses paket sayacı ve CAT RX/TX byte sayaçlarını canlı (4 Hz) gösterir.

---

## [v1.2.0] - 2026-12-14
### Eklendi
- **Saha Güvenliği & Telemetri ([src/qmx_cat.cpp](src/qmx_cat.cpp), [src/ui_display.cpp](src/ui_display.cpp)):**
  - Üst bara **Cardputer-Adv batarya yüzdesi** (`%`) eklendi.
  - QMX+ CAT üzerinden RX'te canlı **S-Metre (`SM;`)**, TX'te canlı **SWR (`SW;`)** okuması eklendi.
  - **BS170 Yüksek SWR Koruması:** TX sırasında SWR seçili eşiği (`2.00` / `2.50` / `3.00` / `OFF`) aşarsa TX anında kesilir (`TA0;`+`RX;` veya `KY0;`+`RX;`) ve kırmızı uyarı verilir.
- **CW Manuel Loglama & ADIF Log Görüntüleyici ([src/storage.cpp](src/storage.cpp), [src/ui_display.cpp](src/ui_display.cpp)):**
  - CW modunda `Fn+L` (veya Menü) ile hızlı QSO log penceresi (`DX Call`, `RST Snt`, `RST Rcv`) → `/qmx_log.adi`.
  - FT8/FT4/WSPR'da `L` (CW'de `Fn+V` veya Menü) ile SD karttaki ADIF QSO kayıtlarını kaydırılabilir listede görüntüleme.
- **FT8/FT4 Dijital Mod Geliştirmeleri ([src/ft8_engine.cpp](src/ft8_engine.cpp), [src/audio_dsp.cpp](src/audio_dsp.cpp)):**
  - **Auto-DT Saat Senkronizasyonu (`A` tuşu / Menü):** GPS'siz saha kullanımı için çözümlenen istasyonların ortanca `DT` sapmasına göre saati otomatik ±0.1 sn içine çeker.
  - **Boş Frekans Bulucu — Find Clear TX (`F` tuşu):** Son 15 sn peak-hold spektrumundan en sakin TX frekansını bulup kırmızı TX imlecini otomatik taşır.
  - **Özel CQ (`Q` tuşu / Menü):** `CQ`, `CQ DX`, `CQ POTA`, `CQ SOTA` seçimi.
  - **Worked-B4 Dupe Kontrolü:** `/qmx_log.adi` ve oturum içi loglardan aynı bandda daha önce çalışılmış istasyonları otomatik ayırır (soluk renk + `*` işareti).
- **FT4 Modu (`7.5s`) & WSPR-2 Beacon Modu ([src/ft8_engine.cpp](src/ft8_engine.cpp), [src/wspr_engine.cpp](src/wspr_engine.cpp)):**
  - `TAB` ile **`FT8 → FT4 → CW → WSPR`** arası geçiş ve her 11 band (160m–6m) için standart frekans presetleri.
  - Tam K1JT **WSPR-2** (162 sembol, 1.4648 Hz aralıklı 4-FSK) kodlayıcı ve QMX+ kesirli `TA;` komutuyla çift dakikalarda otomatik 2 dakikalık yayılım testi beacon gönderimi.

---

## [v1.1.1] - 2026-12-14
### Düzeltildi
- **Menü & Overlay Flicker Giderildi ([src/ui_display.cpp](src/ui_display.cpp)):**
  - Esc (`` ` ``) menüsü ve tüm alt pencereler (`Settings`, `Band`, `Call/Grid/Time`, `CW Macros`, `Help`) artık 20 Hz sürekli yeniden çizilmiyor; sadece açıldığında veya tuş etkileşimi olduğunda (`ui_dirty`) çiziliyor.
  - Overlay açıldığında geçici 8-bit çift tamponlu `220×100` sprite ile tek seferde ekrana basılıyor, kapanınca RAM serbest bırakılıyor.
- **Sürüm Hiyerarşisi ([scripts/post_build_m5launcher.py](scripts/post_build_m5launcher.py)):**
  - Derleme sonrası çıktıların `release/v<APP_VERSION>/QMX_FT8_CW_CardputerAdv_v<APP_VERSION>.bin` + `build_info.txt` ve `release/latest/` altında otomatik arşivlenmesi eklendi.

---

## [v1.1.0] - 2026-12-14
### Eklendi
- **Çevrimdışı CW Hoparlör Pratik Modu ([src/cw_engine.cpp](src/cw_engine.cpp), [src/main.cpp](src/main.cpp)):**
  - QMX+ CAT bağlı değilken CW modunda yazılan metinler ve `Fn+1..4` makroları Cardputer-Adv ES8311 hoparlöründen / 3.5mm kulaklık çıkışından standart PARIS zamanlamasıyla Mors sesi olarak çalınır.
  - Ayarlar menüsüne `Spk Vol` (`%0–%100`) kontrolü ve NVS kalıcı kaydı eklendi.
  - Pratik çalarken üst barda turuncu `PRC` göstergesi, canlı CW ton LED'i ve `` ` `` ile anında durdurma desteği eklendi.

---

## [v1.0.0] - 2026-12-14
### İlk Sürüm
- **QMX+ Tek USB-C Host Sürücüsü ([src/qmx_usb_host.cpp](src/qmx_usb_host.cpp), [src/qmx_cat.cpp](src/qmx_cat.cpp)):**
  - ESP32-S3 USB-OTG Host üzerinden eşzamanlı USB CDC-ACM (CAT) ve USB UAC 1.0 (48 kHz 24-bit ses girişi).
  - QMX+ doğrudan saf FSK FT8 ton üretimi (`TX;` + `TAxxxx.xx;` + Blackman-Harris `TA0;`/`RX;`), CW keyer (`KY;`/`KS;`) ve GPS/RTC saat senkronizasyonu (`TM;` kenar kilitleme).
- **FT8 & CW DSP Motorları ([src/ft8_engine.cpp](src/ft8_engine.cpp), [src/cw_engine.cpp](src/cw_engine.cpp), [src/audio_dsp.cpp](src/audio_dsp.cpp)):**
  - `ft8_lib` tabanlı gerçek zamanlı FT8 çözücü/kodlayıcı ve Auto-QSO durum makinesi (PSRAM'siz ESP32-S3FN8 SRAM bütçesine optimize).
  - Goertzel dar-bant adaptif CW çözücü (8–40 WPM).
  - 1024-noktalı canlı renkli waterfall ve spektrum göstergesi.
- **M5Launcher & Depolama ([src/storage.cpp](src/storage.cpp), [partitions_m5launcher.csv](partitions_m5launcher.csv)):**
  - NVS ayar kaydı ve MicroSD `/qmx_log.adi` ADIF QSO loglama.
