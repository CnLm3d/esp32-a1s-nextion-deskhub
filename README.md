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

> [!CAUTION]
> **PSRAM Uyarısı:** ESP32-A1S'te **`GPIO 16` ve `GPIO 17`** dahili PSRAM'e bağlıdır — **KESİNLİKLE UART olarak bağlamayın!** Nextion UART2 için **`GPIO 22` (`TX2`)** ve **`GPIO 19` (`RX2`)** kullanın. Arka **DIP Switch 1..5 = `OFF`** bırakılmalı ve SD kart takılı olmamalıdır.

| İşlev | ESP32-A1S Pini | Karşı Taraf / Açıklama |
|:---|:---:|:---|
| **Nextion Güç** | `5V` (2A adaptör) & `GND` | Nextion `+5V` ve `GND` *(3.3V ile beslemeyin)* |
| **Nextion UART TX** | **`GPIO 22`** | Nextion **`RX`** (`921600` baud) |
| **Nextion UART RX** | **`GPIO 19`** | Nextion **`TX`** (`3.3V` TTL) |
| **Harici WLED (`WS2812B`)** | **`GPIO 23`** *(seçilebilir: `23/13/14/4`)* | `330Ω` direnç + `5V` şerit besleme + ortak `GND` |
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
