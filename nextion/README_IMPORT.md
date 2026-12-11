# Nextion NX4827K043 (`display.tft`) İçeri Aktarma Rehberi

Bu klasördeki `pics/` (`00..74`, toplam **75 adet PNG**) ve `fonts/` (`0..3`, **4 adet UTF-8 font**) Nextion Editor'da **`NX4827K043`** modeli için derlenmeye hazırdır.

## 1. Resim Kimlik Haritası (`pic ID`)

| ID Aralığı | Adet | Boyut | Açıklama |
|:---:|:---:|:---:|:---|
| `00..13` | 14 | çeşitli | Mario Saat arkaplan, `?` blokları, Mario & altın |
| `14` | 1 | `480×272` | 4-Tüp Sıcak Plazma Nixie arkaplan + ceviz kaide |
| `15..24` | 10 | `94×162` | Nixie rakam `0..9` — **Kare 0 (Normal)** |
| `25..31` | 7 | `18×18` | Tetris blokları (`I, O, T, S, Z, L, J`) |
| `32..39` | 8 | `48×48` | Hava durumu ikonları |
| `40..49` | 10 | `94×162` | Nixie rakam `0..9` — **Kare 1 (Sıcak Hale Parlaması)** |
| `50..59` | 10 | `94×162` | Nixie rakam `0..9` — **Kare 2 (Mikro Kısılma / Ön Flaman)** |
| `60..69` | 10 | `94×162` | Nixie rakam `0..9` — **Kare 3 (İyon Nabzı)** |
| `70..73` | 4 | `34×130` | INS-1 çift-neon kolon tüpü (Kare `0..3`) |
| `74` | 1 | `34×130` | INS-1 kolon tüpü (Sönük) |

## 2. Nextion Editor'da Tek Seferlik Derleme (1 Dakika)

1. Hazır çıktı olarak [`display.tft`](display.tft) dosyasını doğrudan kullanabilir veya özelleştirmek için Nextion Editor'da [`display.HMI`](display.HMI) dosyasını açabilirsiniz.
2. **Picture** sekmesinde mevcut tüm resimleri silip **`nextion/pics/`** klasöründeki **`00..74`** dosyalarının **tamamını tek seferde seçip** ekleyin (`ID` numaralarının `0..74` sırasıyla eşleştiğini doğrulayın).
3. `Compile` → `File → TFT file output` ile `display.tft` çıktısını alın.
4. `display.tft` dosyasını boş **FAT32 microSD** kartın ana dizinine atıp Nextion arka yuvasına takın ve güç verin. `Update Successed` yazısından sonra gücü kesip SD kartı çıkarın.

> **Not:** Eski 40 resimli `display.tft` ile geçici test yaparken Web UI → **Nixie HD Titreşim** anahtarını kapatabilirsiniz (`14..24` ID'leri geriye dönük uyumludur).
