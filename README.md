# ESP32-A1S Audio Kit V2.2 + Nextion NX4827K043 DeskHub (`v2.2.1-a1s`)

**Ai-Thinker ESP32-A1S Audio Kit V2.2** (`ES8388` / `AC101` ses codec, çift dahili mikrofon `LINE_2`, `2×3W` stereo hoparlör amfisi, `4MB PSRAM`, `1-bit SD_MMC`) ve **Nextion Enhanced NX4827K043 (`4.3"` `480×272` Dokunmatik Ekran)** için geliştirilmiş hepsi-bir-arada akıllı masaüstü saati, medya oynatıcısı ve sesli AI asistan istasyonu.

<p align="center">
  <img src="docs/media/nixie_4tube_live.gif" alt="4-Tüp Sıcak Plazma IN-18 Nixie Saat Animasyonu" width="640">
</p>

---

## Öne Çıkan Özellikler

- **4-Tüp Sıcak Plazma IN-18 Nixie Saat (`480×272`):** Ön/arka pasif flaman silüetleri, sıcak plazma aydınlatmalı altıgen anot kafesi, pirinç bilezikler, çift-neon `INS-1` kolon tüpü, **4-kare organik titreyen plazma halesi** (`75ms`), rakam geçişinde ateşleme parlaması ve saat başı **slot-machine cathode anti-poisoning** animasyonu.
- **5 Dokunmatik Saat Teması:** `Yaprak Saat (Flip)`, `Nixie Tüp (4-Tüp Plazma)`, `Dijital LED`, `Mario Saat` (altın + soru kutusu animasyonu), `Tetris Saat` (düşen tuğla satır hizalamalı).
- **Tam Dokunmatik Nextion Arayüz (`921600` baud, `sendxy=1`):** `6` doğrudan alt sekme (`Saat | Hava | Piyasa | Haber | Radyo | Menü`), yatay kaydırma (swipe), sürüklenebilir ses & parlaklık kaydırıcıları, `[AI]` hızlı erişim hapı.
- **Akıllı Ses & AI Asistan (`ES8388` Çift Mikrofon `LINE_2`):** **Google Gemini** ve **OpenAI** desteği, fiziksel veya dokunmatik **Bas-Konuş (PTT)** *(kısa tıkla kilitle / basılı tut bırak)*, sesli okuma (TTS), sesli komutla sayfa/radyo/alarm/WLED/ses yönetimi, günaydın brifingi ve konuşan saat başı anonsu.
- **İnternet Radyosu + 1-Bit `SD_MMC` MP3 Çalar:** `libhelix` stereo MP3 çözücü, canlı `VU` bar, `ICY` şarkı başlığı, dahili microSD karttan `.mp3` tarama (ID3v2 atlamalı), duraklat/devam, `Karışık (Shuffle)` ve Web UI üzerinden tek tık parça/kanal kontrolü.
- **3 Bağımsız Akıllı Alarm & Gece Modu:** Zil veya seçili radyo ile uyanma, `120 sn` kademeli ses artışı (`Fade-In %20→%100`), kapatınca otomatik günlük brifing, zamanlı veya tek tuş **Gece Modu**.
- **Canlı Veriler:** Türkiye **81 İl** Open-Meteo hava durumu + 4 günlük & saatlik detay, **TCMB Döviz & Altın**, **Google Haberler** (5 kategori), Dünya Saatleri.
- **Harici WLED Kontrolü (`GPIO 19` — Seçenekli 2 Firmware):** WLED'li sürümde `WS2812B` şeritler için `17` efekt (Otomatik Akıllı mod, Müzik/Radyo VU, Alev, Aurora, Gökkuşağı vb.); WLED'siz sürümde RMT kapatılır ve **`KEY3 (GPIO 19)`** ek fiziksel tuş *(Kısa: Saat Teması / Saat • Uzun: Radyo ↔ SD MP3)* olur.
- **Kararlı Wi-Fi & 3-Katmanlı Ses/TTS Güvencesi (`v2.2.1-a1s`):** NVS çoklu kayıtlı Wi-Fi düzeltmesi, `15 sn` çevrimdışı Wi-Fi uyarı sayacı, **`KEY1`** alarm ertele/durdur, pıtsız `I2S` amfi açma/kapama, Gemini sohbet `429/503` otomatik model yedeği + **3-katmanlı TTS (`Gemini TTS çoklu model → 0-PCM koruması → kotasız Türkçe MP3 TTS yedek`)** sayesinde günlük brifing ve sohbet yanıtları sessiz kalmaz.
- **Web UI + Wi-Fi / GitHub OTA:** `http://deskhub.local` üzerinden canlı yönetim, Captive Portal Wi-Fi kurulumu (`ESP32-DeskHub`) ve her iki varyant için bağımsız GitHub OTA akışı.

---

## Firmware Varyantları: WLED'li vs WLED'siz (2 Seçenek)

| Özellik / Dosya | `WLED'li` (`a1s_nextion_deskhub`) | `WLED'siz` (`a1s_nextion_deskhub_nowled`) |
|:---|:---|:---|
| **`GPIO 19` (`KEY3`) Görevi** | Harici `WS2812B` LED şerit çıkışı (`RMT`) | **Ek fiziksel tuş (`KEY3`):** Kısa bas Saat Teması / Saat, Uzun bas `Radyo ↔ SD MP3` |
| **Web UI LED Kontrolü** | Açık (`17` efekt + renk + parlaklık) | Gizli *(daha sade arayüz & daha düşük RAM)* |
| **Radyo Ekranı Sağ Alt Tuş** | `WLED: Oto VU` / `WLED: VU Aç` | `Gece Modu` kısayolu |
| **OTA Dosya Adı (`SLUG`)** | `..._nx4827k043_OTA.bin` | `..._nx4827k043_nowled_OTA.bin` |
| **Tam Flash Dosyası (`0x0`)** | `..._nx4827k043_FULL_FLASH_0x0.bin` | `..._nx4827k043_nowled_FULL_FLASH_0x0.bin` |

---

## Ekran & Arayüz Önizlemeleri

| 5 Saat Teması | Çekirdek Sayfalar | AI Sohbet & Kontrol |
|:---:|:---:|:---:|
| ![5 Saat Teması](docs/media/nextion_clocks_5themes.png) | ![Çekirdek Sayfalar](docs/media/nextion_pages_core.png) | ![AI & Kontrol Sayfaları](docs/media/nextion_pages_voice_ctrl.png) |

---

## ⚠️ KRİTİK `+5V` BESLEME UYARISI VE KABLO BAĞLANTISI

> [!CAUTION]
> **ÖNEMLİ — YANLIŞ PİNE BAĞLAMAYIN!**
>
> 1. **Sağ üst `2×7` (14-pin) header üzerinde `+5V` pini YOKTUR!** Üst sıranın en sağındaki iki pin **`3V3`** (`3.3V`) çıkışıdır. Nextion ekranın **`+5V` (Kırmızı)** kablosunu **KESİNLİKLE `3V3` pinine bağlamayın** — ekran beyaz/karanlık kalır, ses amfisi ve `3.3V` regülatör aşırı yüklenir veya kalıcı hasar oluşabilir.
> 2. **`+5V` Alma Yöntemi A (Kart Üzerinden Lehim — Önerilen):** ESP32-Audio-Kit V2.2 üzerinde `POWER` Micro-USB soketinin hemen sağındaki siyah **`SL` Schottky diyotunun SOL bacağı** doğrudan `VBUS (+5V)` hattıdır.
>    - Lehim yapmadan önce `POWER` portuna `5V / 2A` adaptör takıp multimetre ile **`SL sol ped ↔ GND = +5.0V (±0.2V)`** olduğunu **mutlaka doğrulayın**.
>    - İnce uçlu havyayla Nextion **Kırmızı (`+5V`)** kablosunu `SL` diyotunun **sol bacağına** lehimleyin (alt görselde `3x` yakın çekimle işaretlenmiştir).
> 3. **`+5V` Alma Yöntemi B (Lehimsiz Harici 5V):** İki çıkışlı kaliteli bir `5V / 2A` adaptör veya USB Y-kablo ile `POWER` USB'yi ve Nextion `+5V` ucunu ayrı ayrı besleyin; **ortak `GND` (Siyah)** kablosunu mutlaka `2×7` header `GND` pinine birleştirin.
> 4. **PSRAM Koruması (`GPIO 16 / 17`):** `GPIO 16` ve `GPIO 17` dahili `4MB PSRAM`'e bağlıdır — harici bağlantı için **asla kullanmayın**.

### Gerçek Kart Üzerinde Bağlantı ve `+5V` Lehim Noktası (`V2.2 A237 / A247`)

![ESP32-Audio-Kit V2.2 Gerçek Kart Bağlantısı ve +5V Lehim Noktası](docs/media/a1s_real_board_wiring.png)

### Tam Şematik Kablo & Header Haritası (`Pin 1..14`)

![ESP32-Audio-Kit V2.2 Nextion NX4827K043 Kablo Şeması](docs/media/a1s_nextion_pinout_guide.png)

---

## Donanım Pin Haritası, DIP Switch ve Fiziksel Tuşlar

### 1. Sağ Üst `2×7` Header — Alt Sıra (Soldan Sağa Silkscreen)
`IO21 | IO22 | IO19 | IO23 | IO18 | IO5 | GND` *(Üst sıra: `GND | IO0 | RST | TX0 | RX0 | 3V3 | 3V3`)*

| Nextion / Çevre Birimi | Kablo Rengi | ESP32-A1S Pin / Nokta | Açıklama |
|:---|:---:|:---:|:---|
| **Nextion `+5V` (VCC)** | Kırmızı | `SL` diyotu **SOL bacağı** *(veya harici `5V/2A`)* | **Asla `3V3`'e bağlamayın!** Önce `+5.0V` ölçün |
| **Ortak Şase (`GND`)** | Siyah | `2×7` Alt Sıra **7. Pin (`GND`)** | Nextion `GND` + WLED `GND` ortak |
| **Nextion `RX`** | Sarı | `2×7` Alt Sıra **2. Pin (`IO22`)** | `ESP TX2 (22) → Nextion RX` (`921600` baud) |
| **Harici WLED (`DIN`)** | Mor *(ops.)* | `2×7` Alt Sıra **3. Pin (`IO19`)** | `330Ω` seri direnç üzerinden `WS2812B` veri girişi |
| **Nextion `TX`** | Mavi | `2×7` Alt Sıra **4. Pin (`IO23`)** | `Nextion TX → ESP RX2 (23)` (`3.3V` TTL, dirençsiz) |
| **Dahili Ses Codec** | Kart içi | `ES8388` `0x10` (`SDA=33, SCL=32`) | `MCLK=0, BCK=27, WS=25, DOUT=26, DIN=35, PA=21, HP=39` |

### 2. DIP Switch Ayarı (`KEY2` + `1-bit SD_MMC MP3` İçin)
Kart ortasındaki 5'li DIP switch konumlarını aşağıdaki gibi ayarlayın (**çakışma sıfırdır**):

| DIP 1 (`IO13→KEY2`) | DIP 2 (`IO13→DATA3`) | DIP 3 (`IO15→CMD`) | DIP 4 (`IO13→MTCK`) | DIP 5 (`IO15→MTDO`) |
|:---:|:---:|:---:|:---:|:---:|
| **ON (Yukarı)** | **OFF (Aşağı)** | **ON (Yukarı)** | **OFF (Aşağı)** | **OFF (Aşağı)** |

### 3. Kart Üzerindeki Fiziksel Tuş Görevleri (`KEY1 / KEY2 / KEY3* / KEY5 / KEY6`)

| Tuş | GPIO | Kısa / Tek Basış | Çift Tık (`≤ 340 ms`) | Uzun Basış / Basılı Tut |
|:---|:---:|:---|:---|:---|
| **`KEY1`** | `36` | AI Dinlemeyi Aç/Bitir *(Alarmda: **5 Dk Ertele**)* | — | **AI Bas-Konuş (PTT)** *(Alarmda: **Durdur**)* |
| **`KEY2`** | `13` | Aktif Sesi **Oynat / Duraklat** *(alarm çalıyorsa susturur)* | — | **Gece Modu Aç / Kapat** |
| **`KEY3*`** | `19` | *Sadece WLED'siz sürümde:* **Saat Teması / Saat** | — | *Sadece WLED'siz sürümde:* **Radyo ↔ SD MP3** |
| **`KEY5`** | `18` | **Ses Azalt (`VOL−`)** | **Önceki Kanal / Önceki MP3** | Sürekli **Ses Azalt** |
| **`KEY6`** | `5` | **Ses Artır (`VOL+`)** | **Sonraki Kanal / Sonraki MP3** | Sürekli **Ses Artır** |

> [!WARNING]
> **`WLED'li` sürümde** `KEY3` (`GPIO 19`) WLED çıkışıdır; `KEY4` (`GPIO 23`) ise her iki sürümde de **Nextion `TX→RX2`** hattına bağlıdır — çalışırken basmayın ve buton atamayın.

---

## Kurulum Rehberi

### Adım 1 — Nextion Ekran Dosyasını Yükleme (`display.tft` / `display.HMI`)
Projede hazır derlenmiş ekran dosyaları doğrudan depo içindedir:
- Hazır ekran binary: [`nextion/display.tft`](nextion/display.tft) (`NX4827K043_011R` için `00..74` arası `75 PNG` + Türkçe UTF-8 fontlar dahil)
- Kaynak proje dosyası: [`nextion/display.HMI`](nextion/display.HMI) *(Nextion Editor ile düzenlemek isterseniz)*
- Detaylı görsel/font içe aktarma notları: [`nextion/README_IMPORT.md`](nextion/README_IMPORT.md)

1. [`nextion/display.tft`](nextion/display.tft) dosyasını boş, **FAT32** formatlı bir microSD kartın ana dizinine kopyalayın (kartta başka `.tft` dosyası olmasın).
2. Nextion'un arkasındaki microSD yuvasına takın ve ekrana `+5V` güç verin.
3. Ekranda `Update Successed!` yazdıktan sonra gücü kesin, microSD kartı çıkarın ve tekrar açın.

### Adım 2 — ESP32-A1S Yazılımını (Firmware) Yükleme

#### Seçenek A: Hazır `.bin` Dosyası ile Yükleme ([GitHub Releases](https://github.com/CnLm3d/esp32-a1s-nextion-deskhub/releases))
İlk kurulumda istediğiniz varyantın `FULL_FLASH_0x0.bin` dosyasını `UART` Micro-USB portu üzerinden `0x0` adresine tek komutla yazdırın:
```bash
# WLED'li sürüm (Harici WS2812B IO19 aktif):
esptool.py --chip esp32 --baud 921600 write_flash -z 0x0 esp32_deskhub_v2.2.1-a1s_esp32_a1s_nextion_nx4827k043_FULL_FLASH_0x0.bin

# WLED'siz sürüm (WLED kapalı, KEY3 GPIO 19 fiziksel tuş olarak aktif):
esptool.py --chip esp32 --baud 921600 write_flash -z 0x0 esp32_deskhub_v2.2.1-a1s_esp32_a1s_nextion_nx4827k043_nowled_FULL_FLASH_0x0.bin
```
Sonraki güncellemelerde **Web UI (`http://deskhub.local` → Wi-Fi OTA)** üzerinden kendi varyantınızın `..._OTA.bin` dosyasını kablosuz yükleyebilir veya Nextion ayarlarından doğrudan **GitHub Güncelleme Kontrolü** kullanabilirsiniz.

#### Seçenek B: PlatformIO ile Kaynaktan Derleme
```bash
# 1) Önce donanım & mikrofon (ES8388 LINE_2) hızlı testi (opsiyonel):
pio run -e a1s_nextion_hwtest -t upload

# 2) WLED'li tam DeskHub yazılımını derle ve yükle:
pio run -e a1s_nextion_deskhub -t upload

# 3) WLED'siz tam DeskHub yazılımını derle ve yükle:
pio run -e a1s_nextion_deskhub_nowled -t upload
```

> [!NOTE]
> **microSD & USB Flash Notu:** `1-bit SD_MMC` hattındaki `DATA0` (`GPIO 2`) aynı zamanda ESP32'nin bootloader strapping pinidir. USB seri port üzerinden firmware yüklerken kartta microSD takılıysa `esptool` bağlantı kuramayabilir — USB ile yükleme sırasında microSD kartı geçici çıkarın veya kurulumdan sonra güncellemeleri **Wi-Fi OTA** ile yapın.

### Adım 3 — İlk Wi-Fi, AI Asistan ve SD MP3 Kullanımı
1. İlk açılışta ekran üzerinde kurulum bilgisi çıkar; telefon/PC'den **`ESP32-DeskHub`** Wi-Fi ağına bağlanın, ev Wi-Fi şifrenizi ve ilinizi (81 il) kaydedin.
2. Bağlandıktan sonra aynı ağdan **`http://deskhub.local`** (veya ekrandaki IP) adresini açın.
3. Web UI'daki **AI Asistan** bölümünden OpenAI (`sk-...`) veya Google Gemini (`AIza...`) API anahtarınızı kaydedin.
4. FAT32 microSD kartın içine `.mp3` dosyalarınızı kopyalayıp Audio Kit SD yuvasına takın (`DIP 1:ON, 3:ON`); Nextion **Radyo/SD** sekmesinden `Mod: SD MP3` ile doğrudan çalabilirsiniz.

---

## 3D Baskı Kasa (STL)

Depo kök dizininde ESP32-Audio-Kit V2.2 kasası için hazır STL dosyaları bulunur:
- [`ESP32_Audio_Kit_Housing_Bottom.stl`](ESP32_Audio_Kit_Housing_Bottom.stl)
- [`ESP32_Audio_Kit_Housing_Top.stl`](ESP32_Audio_Kit_Housing_Top.stl)

---

## Depo Yapısı

```text
esp32-a1s-nextion-deskhub/
├── include/                      # Pin tanımları (config.h), veri yapıları ve modül başlıkları
├── src/                          # ESP32-A1S codec, Nextion sürücüsü, UI, SD MP3, AI, Web UI
├── nextion/
│   ├── display.tft               # NX4827K043 için hazır derlenmiş Nextion ekran dosyası
│   ├── display.HMI               # Nextion Editor kaynak proje dosyası
│   ├── fonts/ & pics/            # UTF-8 Türkçe fontlar ve 00..74 (75 PNG) görsel paketi
│   └── README_IMPORT.md          # Nextion Editor içe aktarma rehberi
├── docs/media/                   # Bağlantı diyagramları (+5V lehim yakın çekim) & önizlemeler
├── tools/                        # Bağlantı şeması ve görsel üretim Python betikleri
├── ESP32_Audio_Kit_Housing_*.stl # 3D baskı kasa dosyaları
├── ota_nofs_4MB.csv              # 4MB Flash (2x ~1.9MB OTA) bölüm tablosu
└── platformio.ini                # a1s_nextion_hwtest & a1s_nextion_deskhub hedefleri
```

## Lisans

Bu proje [MIT Lisansı](LICENSE) altında paylaşılmaktadır.
