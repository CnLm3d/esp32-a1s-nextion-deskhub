# ESP32-A1S Audio Kit V2.2 + Nextion NX4827K043 DeskHub (`v2.1.0-a1s`)

**Ai-Thinker ESP32-A1S Audio Kit V2.2** (`ES8388` / `AC101` codec, çift dahili mikrofon, `2×3W` amfi, `4MB PSRAM`) ve **Nextion Enhanced NX4827K043 (`4.3"` `480×272` Dokunmatik)** için tamamen dokunmatik + sesli asistan odaklı akıllı masaüstü istasyonu.

![4-Tüp Sıcak Plazma Nixie Saat Önizleme](docs/media/nixie_4tube_hot_preview.png)

## Öne Çıkan Özellikler

- **4-Tüp Sıcak Plazma IN-18 Nixie Saat (`480×272`):** Ön/arka pasif flaman silüetleri, plazma aydınlatmalı altıgen anot kafesi, pirinç bilezikler, çift-neon `INS-1` kolon tüpü, **4-kare organik titreyen plazma halesi**, rakam geçişinde ateşleme parlaması ve saat başı **slot-machine cathode anti-poisoning** animasyonu.
- **Tam Dokunmatik Arayüz (`sendxy=1`):** `6` doğrudan alt sekme (`Saat | Hava | Piyasa | Haber | Radyo | Menü`), yatay kaydırma (swipe), parmakla sürüklenebilir ses & parlaklık kaydırıcıları, `[AI]` hızlı erişim hapı.
- **ESP32-A1S Dahili Ses & AI Asistan:** `ES8388` (`0x10`) / `AC101` (`0x1A`) otomatik algılama, `MCLK=GPIO0`, stereo `libhelix` MP3 radyo, kulaklık takılınca hoparlör amfisini otomatik kapatma (`GPIO 39 HP_DET`), Gemini/OpenAI Bas-Konuş (`KEY1` veya dokunmatik).
- **Harici WLED Çıkışı:** `GPIO 23` varsayılan (`330Ω` direnç ile `WS2812B` şeride bağlanır); Web UI üzerinden `GPIO 23 / 13 / 14 / 4` seçilebilir.

---

## Donanım Bağlantı Haritası (`DIP Switch 1..5 = OFF`)

![ESP32-Audio-Kit V2.2 Gerçek Kart Üzerinde Bağlantı ve +5V Lehim Noktası](docs/media/a1s_real_board_wiring.png)

> [!CAUTION]
> **5V & PSRAM Uyarısı:** Audio Kit V2.2 sağ üst **`2×7` header** üzerinde **`5V` pini yoktur** (üst sıra en sağdaki 2 pin sadece `3V3`'tür — Nextion `+5V`'u kesinlikle `3V3`'e bağlamayın). **`+5V` (Kırmızı)** için ya `POWER` Micro-USB yanındaki siyah **`SL` diyotunun sol bacağından (`VBUS +5V`)** lehimle alın *(lehim öncesi `POWER` USB takılıyken multimetreyle `+5.0V` doğrulayın)* ya da harici `5V/2A` adaptör + ortak `GND` kullanın. **`GPIO 16` / `17`** dahili PSRAM'dir — kullanmayın. **DIP Switch 1..5 = `OFF`** (hepsi aşağı) bırakılmalı, SD kart takılı olmamalı ve `KEY3` (`IO19`) / `KEY4` (`IO23`) basılmamalıdır.

**Sağ Üst `2×7` Header — ALT SIRA (Soldan Sağa Silkscreen):**
`IO21 | IO22 | IO19 | IO23 | IO18 | IO5 | GND` *(Üst sıra: `GND | IO0 | RST | TX0 | RX0 | 3V3 | 3V3`)*

| İşlev | ESP32-A1S Pini / Yeri | Karşı Taraf / Açıklama |
|:---|:---:|:---|
| **Nextion Güç (`+5V` Kırmızı)** | `POWER` USB sağındaki **`SL` diyotu sol bacağı** *(veya harici `5V/2A`)* | Önce `SL <-> GND = +5.0V` multimetreyle doğrula; **`3V3`'e bağlama!** |
| **Ortak Şase (`GND` Siyah)** | `2×7` Alt Sıra **7. Pin (`GND` - En sağ)** | Nextion `GND` + varsa harici adaptör `GND` ortaklanır |
| **Nextion UART RX** | `2×7` Alt Sıra **2. Pin (`IO22`)** | Nextion **`RX` (Sarı)** — `TX2 → RX` çapraz (`921600` baud) |
| **Nextion UART TX** | `2×7` Alt Sıra **3. Pin (`IO19`)** | Nextion **`TX` (Mavi)** — `TX → RX2` çapraz (`3.3V` TTL) |
| **Harici WLED (`WS2812B`)** | `2×7` Alt Sıra **4. Pin (`IO23`)** *(seçilebilir: `23/13/14/4`)* | `330Ω` direnç + `5V` şerit besleme + ortak `GND` |
| **Dahili Tuşlar** | `KEY1=36` (AI PTT), `KEY5=18` (VOL−), `KEY6=5` (VOL+) | Kart üzerinde hazır (`Web UI`'dan değiştirilebilir) |
| **Dahili Codec I2C / I2S** | `SDA=33, SCL=32` / `MCLK=0, BCK=27, WS=25, DOUT=26, DIN=35` | Kart içi sabit — kablo çekilmez |
| **Amfi & Kulaklık** | `PA_EN=21`, `HP_DET=39` | Kart içi sabit |

---

## Kurulum (2 Adım)

### 1. Nextion `.tft` Ekran Paketi (`00..74` PNG)
Detaylı rehber: [`nextion/README_IMPORT.md`](nextion/README_IMPORT.md).
1. `nextion/pics/` klasöründeki `00..74` (`75 PNG`, toplam `762 KB`) ve `nextion/fonts/0..3` dosyalarını Nextion Editor'da **`NX4827K043`** projesine aktarıp `display.tft` olarak derleyin.
2. FAT32 microSD kart ile Nextion ekrana yükleyin.

### 2. PlatformIO ile ESP32-A1S Derleme & Test
```bash
# Önce 1 dakikalık donanım & mikrofon (LIN1/LIN2) doğrulama testi:
pio run -e a1s_nextion_hwtest -t upload

# Ardından tam DeskHub yazılımı:
pio run -e a1s_nextion_deskhub -t upload
```
