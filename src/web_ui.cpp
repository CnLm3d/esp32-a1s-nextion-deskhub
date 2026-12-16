#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#ifndef HAS_WIFI_OTA
#define HAS_WIFI_OTA 0
#endif
#if HAS_WIFI_OTA
#include <ArduinoOTA.h>
#include <Update.h>
#endif
#include "web_ui.h"
#include "ai_assistant.h"
#include "audio_radio.h"
#include "battery.h"
#include "config.h"
#include "ext_buttons.h"
#include "led_strip.h"
#include "light_sensor.h"
#include "net_services.h"
#include "storage_portal.h"
#include "tr_cities.h"

namespace {
WebServer g_web(80);
DeviceConfig* g_cfgPtr = nullptr;
OtaProgressCb g_otaCb = nullptr;
bool g_started = false;
bool g_routesRegistered = false;
PageId g_activePage = PageId::CLOCK;
int8_t g_ringingAlarm = -1;
WebAction g_pending{WebActionType::NONE, 0};
#if HAS_WIFI_OTA
size_t g_otaTotal = 0;
size_t g_otaWritten = 0;
uint8_t g_otaLastPct = 255;
#endif
#if defined(ESP_MUSE_PROTO) || defined(ESP32_A1S_AUDIOKIT)
constexpr size_t AI_AUDIO_MAX_BYTES = 512U * 1024U;
uint8_t* g_aiUpBuf = nullptr;
size_t g_aiUpLen = 0;
bool g_aiUpOverflow = false;
char g_aiUpMime[32]{};

void handleAiAudioUpload() {
    HTTPUpload& up = g_web.upload();
    if (up.status == UPLOAD_FILE_START) {
        if (g_aiUpBuf) {
            free(g_aiUpBuf);
            g_aiUpBuf = nullptr;
        }
        g_aiUpLen = 0;
        g_aiUpOverflow = false;
        if (g_web.hasArg("mime") && g_web.arg("mime").length() > 0) {
            strlcpy(g_aiUpMime, g_web.arg("mime").c_str(), sizeof(g_aiUpMime));
        } else {
            String fn = up.filename;
            fn.toLowerCase();
            if (fn.endsWith(".m4a") || fn.endsWith(".mp4")) strlcpy(g_aiUpMime, "audio/mp4", sizeof(g_aiUpMime));
            else if (fn.endsWith(".webm")) strlcpy(g_aiUpMime, "audio/webm", sizeof(g_aiUpMime));
            else strlcpy(g_aiUpMime, "audio/wav", sizeof(g_aiUpMime));
        }
        g_aiUpBuf = static_cast<uint8_t*>(ps_malloc(AI_AUDIO_MAX_BYTES));
        if (!g_aiUpBuf) g_aiUpOverflow = true;
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (!g_aiUpOverflow && g_aiUpBuf && up.currentSize > 0) {
            if (g_aiUpLen + up.currentSize <= AI_AUDIO_MAX_BYTES) {
                memcpy(g_aiUpBuf + g_aiUpLen, up.buf, up.currentSize);
                g_aiUpLen += up.currentSize;
            } else {
                g_aiUpOverflow = true;
            }
        }
    } else if (up.status == UPLOAD_FILE_ABORTED) {
        if (g_aiUpBuf) {
            free(g_aiUpBuf);
            g_aiUpBuf = nullptr;
        }
        g_aiUpLen = 0;
        g_aiUpOverflow = false;
    }
}
#endif

const char WEB_UI_HTML[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="tr">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32 DeskHub v5.0 • Kontrol Paneli</title>
<style>
  :root{--bg:#0b0e14;--card:#141821;--in:#0d1118;--bd:#283040;--acc:#3893ff;--amb:#ffa400;--ok:#2dd264;--err:#fa3e3e;--gold:#f2c448;--tx:#f5f7fa;--mu:#8e95a2;}
  :root[data-theme="light"]{--bg:#e4ebf2;--card:#ffffff;--in:#eef3f8;--bd:#9fb0c4;--acc:#0b5ed7;--amb:#c46a00;--ok:#0e8a38;--err:#c91c1c;--gold:#9a6b00;--tx:#081421;--mu:#4a596b;}
  *{box-sizing:border-box}
  body{margin:0;background:var(--bg);color:var(--tx);font-family:system-ui,-apple-system,Segoe UI,sans-serif;padding:16px;transition:background .2s,color .2s;}
  .wrap{max-width:1180px;margin:0 auto;}
  .hdr{display:flex;flex-wrap:wrap;gap:10px;justify-content:space-between;align-items:center;background:var(--card);border:1px solid var(--bd);border-radius:14px;padding:14px 18px;margin-bottom:14px;}
  .hdr h1{margin:0;font-size:19px;color:var(--acc);}
  .pills{display:flex;flex-wrap:wrap;gap:8px;font-size:12px;}
  .pill{padding:5px 10px;border-radius:8px;background:var(--in);border:1px solid var(--bd);}
  .grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(340px,1fr));gap:14px;}
  .card{background:var(--card);border:1px solid var(--bd);border-radius:14px;padding:16px;}
  .card h2{margin:0 0 12px;font-size:16px;display:flex;justify-content:space-between;align-items:center;}
  .themes{display:grid;grid-template-columns:repeat(auto-fit,minmax(92px,1fr));gap:8px;}
  .tbtn{padding:11px 6px;border-radius:10px;border:1px solid var(--bd);background:var(--in);color:var(--tx);cursor:pointer;text-align:center;font-size:12px;font-weight:600;}
  .tbtn.on{border-color:var(--amb);color:var(--amb);background:rgba(255,164,0,0.14);}
  .pages{display:flex;flex-wrap:wrap;gap:6px;margin-top:10px;}
  .pbtn{padding:8px 11px;border-radius:8px;border:1px solid var(--bd);background:var(--in);color:var(--tx);cursor:pointer;font-size:12px;font-weight:600;}
  .pbtn.on{background:var(--acc);border-color:var(--acc);color:#fff;}
  label{display:block;font-size:12px;color:var(--mu);margin:10px 0 4px;}
  input,select{width:100%;padding:8px 10px;border-radius:8px;border:1px solid var(--bd);background:var(--in);color:var(--tx);font-size:13px;}
  .row{display:flex;gap:8px;align-items:center;}
  .row>*{flex:1;}
  .arow{display:grid;grid-template-columns:90px 1fr 110px 64px;gap:6px;align-items:center;margin-bottom:8px;background:var(--in);padding:8px;border-radius:9px;border:1px solid var(--bd);}
  .rlist{max-height:270px;overflow-y:auto;display:flex;flex-direction:column;gap:6px;margin:10px 0;}
  .rrow{display:flex;align-items:center;justify-content:space-between;gap:8px;background:var(--in);border:1px solid var(--bd);border-radius:9px;padding:7px 10px;}
  .rrow.on{border-color:var(--ok);}
  .rinfo{min-width:0;flex:1;}
  .rname{font-size:13px;font-weight:700;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;}
  .rurl{font-size:11px;color:var(--mu);white-space:nowrap;overflow:hidden;text-overflow:ellipsis;}
  .sbtn{padding:6px 10px;border-radius:7px;border:none;font-size:12px;font-weight:700;cursor:pointer;color:#fff;background:var(--acc);}
  .sbtn.ok{background:var(--ok);color:#06160a;}
  .sbtn.err{background:transparent;border:1px solid var(--err);color:var(--err);}
  .btn{width:100%;margin-top:10px;padding:10px 14px;border:none;border-radius:9px;font-size:13px;font-weight:700;cursor:pointer;color:#fff;background:var(--acc);}
  .btn.ok{background:var(--ok);color:#08160c;}
  .btn.amb{background:transparent;border:1px solid var(--amb);color:var(--amb);}
  .mkt{display:grid;grid-template-columns:1fr 1fr;gap:8px;}
  .mbox{background:var(--in);border:1px solid var(--bd);border-radius:10px;padding:10px 12px;}
  .mbox .k{font-size:11px;color:var(--mu);}
  .mbox .v{font-size:18px;font-weight:700;margin-top:3px;}
  .toast{position:fixed;bottom:16px;right:16px;background:var(--ok);color:#07150b;padding:10px 16px;border-radius:9px;font-weight:700;display:none;z-index:99;}
</style>
</head>
<body>
<div class="wrap">
  <div class="hdr">
    <h1>ESP32-A1S DeskHub • Kontrol Paneli</h1>
    <div class="pills">
      <span class="pill" id="pVer">Sürüm: ...</span>
      <span class="pill" id="pSsid">Ağ: ...</span>
      <span class="pill" id="pIp">IP: ...</span>
      <span class="pill" id="pRssi">Wi-Fi: ...</span>
      <span class="pill" id="pBat">Batarya: ...</span>
      <span class="pill" id="pLdr" style="display:none;">Işık: ...</span>
      <span class="pill" id="pHeap">RAM: ...</span>
    </div>
  </div>

  <div class="grid">
    <div class="card">
      <h2>Saat Teması &amp; Sayfa Kontrolü <span id="curThemeLbl" style="color:var(--amb);font-size:13px;"></span></h2>
      <div class="themes" id="themeList"></div>
      <label style="margin-top:12px;">Ekrandaki Aktif Sayfa</label>
      <div class="pages" id="pageList"></div>
      <div class="row" style="margin-top:10px;">
        <button class="btn" id="btnLight" onclick="toggleUi('light')">Tema: Karanlık</button>
        <button class="btn" id="btnCycle" onclick="toggleUi('cyc')">45sn Döngü: Kapalı</button>
      </div>
      <div class="row">
        <button class="btn amb" onclick="doAct('refresh')">Verileri Yenile</button>
        <button class="btn amb" onclick="doAct('calibrate')">Dokunmatik Kalibre</button>
      </div>
    </div>

    <div class="card">
      <h2>Müzik: Radyo &amp; SD MP3 (ES8388) <span id="radCntBadge" style="color:var(--ok);font-size:12px;">0/16</span></h2>
      <div class="row" style="margin-bottom:8px;">
        <button class="btn" id="btnModeRad" onclick="radAct('mode&m=0')">İnternet Radyosu</button>
        <button class="btn" id="btnModeSd" onclick="radAct('mode&m=1')">SD Kart MP3</button>
      </div>
      <div style="background:var(--in);border:1px solid var(--bd);border-radius:10px;padding:10px;">
        <div id="radLive" style="font-size:13px;font-weight:700;color:var(--ok);">Hazır</div>
        <div id="radSub" style="font-size:11px;color:var(--mu);margin-top:2px;">--</div>
        <div class="row" style="margin-top:8px;">
          <button class="sbtn" onclick="radAct('prev')">&lt;|</button>
          <button class="sbtn ok" id="radPlayBtn" onclick="radAct('toggle')">Çal</button>
          <button class="sbtn" onclick="radAct('next')">|&gt;</button>
          <input id="radVol" type="range" min="0" max="100" value="70" oninput="document.getElementById('radVolLbl').textContent='%'+this.value" onchange="setVol(this.value)" style="flex:2;">
          <span id="radVolLbl" style="font-size:12px;max-width:38px;text-align:right;">%70</span>
        </div>
      </div>

      <div id="radPanel">
        <div class="rlist" id="radList"></div>
        <label>+ Yeni MP3 Kanal Ekle (Ad &amp; Doğrudan HTTP/HTTPS MP3 URL)</label>
        <div class="row">
          <input id="radName" maxlength="27" placeholder="Kanal Adı (ör. Rock FM)" style="max-width:140px;">
          <input id="radUrl" maxlength="127" placeholder="http://yayin.com/stream.mp3">
        </div>
        <div class="row">
          <button class="btn ok" onclick="addRad()">+ Listeye Ekle</button>
          <button class="btn amb" onclick="radAct('reset')">Varsayılan 8 Kanal</button>
        </div>
      </div>

      <div id="sdBox" style="display:none;margin-top:10px;">
        <div class="row" style="align-items:center;margin-bottom:6px;">
          <span id="sdBadge" style="font-size:12px;color:var(--amb);font-weight:700;">SD Kart --</span>
          <button class="sbtn" id="sdShufBtn" onclick="radAct('sd_shuffle')">Karışık: KAP</button>
          <button class="sbtn ok" onclick="loadSdTracks(true)">SD Tara</button>
        </div>
        <div class="rlist" id="sdList"></div>
      </div>
    </div>

    <div class="card">
      <div id="wledSec">
      <h2>LED &amp; WLED Efekt Kontrolü <span id="ledMaBadge" style="color:var(--amb);font-size:12px;">5 LED</span></h2>
      <div class="row">
        <div><label>LED Çıkışı</label>
          <select id="ledPin">)rawliteral"
#ifdef CYD_2432S028R
            "<option value=\"0\">CYD Dahili RGB (4/16/17)</option>"
            "<option value=\"27\">Harici WS2812B (GPIO 27 · CN1)</option>"
            "<option value=\"22\">Harici WS2812B (GPIO 22 · P3)</option>"
            "<option value=\"4\">Harici WS2812B (GPIO 4)</option>"
#elif defined(ESP32_A1S_AUDIOKIT)
            "<option value=\"19\">Harici WLED WS2812B (GPIO 19 · KEY3)</option>"
            "<option value=\"13\">Harici WLED WS2812B (GPIO 13 · KEY2)</option>"
            "<option value=\"14\">Harici WLED WS2812B (GPIO 14 · SD_CLK)</option>"
            "<option value=\"4\">Harici WLED WS2812B (GPIO 4 · SD_D1)</option>"
#elif defined(ESP_MUSE_PROTO)
            "<option value=\"22\">MUSE Proto Dahili NeoPixel (GPIO 22)</option>"
            "<option value=\"27\">Harici WS2812B (GPIO 27)</option>"
            "<option value=\"13\">Harici WS2812B (GPIO 13)</option>"
#else
            "<option value=\"4\">WS2812B Şerit (GPIO 4)</option>"
            "<option value=\"1\">WS2812B Şerit (GPIO 1)</option>"
#endif
            R"rawliteral(
          </select>
        </div>
        <div style="max-width:105px;"><label>LED Sayısı (1–60)</label><input id="ledCnt" type="number" min="1" max="60" value="5" oninput="updLedMa()"></div>
        <div style="max-width:95px;"><label>Durum</label><select id="ledEn"><option value="1">Açık</option><option value="0">Kapalı</option></select></div>
      </div>
      <label>WLED Efekt Seçimi</label>
      <select id="ledMode">
        <option value="0">0: Otomatik Akıllı (Alarm / Sayaç / Radyo / Hava)</option>
        <option value="1">1: Solid (Sabit Renk)</option>
        <option value="2">2: Breathe (Nefes)</option>
        <option value="3">3: Rainbow (Gökkuşağı)</option>
        <option value="4">4: Rainbow Cycle (Dönen Gökkuşağı)</option>
        <option value="5">5: Colorwipe (Renk Süpürme)</option>
        <option value="6">6: Scanner / Larson (KITT)</option>
        <option value="7">7: Comet (Kuyruklu Yıldız)</option>
        <option value="8">8: Theater Chase (Tiyatro)</option>
        <option value="9">9: Fire 2012 (Alev Simülasyonu)</option>
        <option value="10">10: Twinkle (Pırıltı)</option>
        <option value="11">11: Meteor Rain (Meteor)</option>
        <option value="12">12: Aurora (Kuzey Işıkları)</option>
        <option value="13">13: Police / Strobe (Çakar)</option>
        <option value="14">14: Sadece Radyo VU</option>
        <option value="15">15: Gece Amber</option>
        <option value="16">16: Kapalı</option>
      </select>
      <div class="row" style="margin-top:6px;">
        <div style="flex:2;"><label>Parlaklık Limiti: <span id="ledBriLbl">%40</span></label>
          <input id="ledBri" type="range" min="10" max="80" value="40" oninput="document.getElementById('ledBriLbl').textContent='%'+this.value;updLedMa()">
        </div>
        <div style="flex:2;"><label>Efekt Hızı: <span id="ledSpdLbl">%60</span></label>
          <input id="ledSpd" type="range" min="10" max="100" value="60" oninput="document.getElementById('ledSpdLbl').textContent='%'+this.value">
        </div>
        <div><label>Ana Renk</label><input id="ledCol" type="color" value="#3893ff" style="height:36px;padding:2px;"></div>
      </div>
      <div class="row">
        <button class="btn amb" onclick="testLed()">Gökkuşağı Testi</button>
        <button class="btn ok" onclick="saveLed()">LED Ayarını Kaydet</button>
      </div>
      </div>

      <h2 style="margin-top:16px;">Anlık Piyasa (TCMB &amp; Altın)</h2>
      <div class="mkt" id="mktBox"></div>
    </div>

    <div class="card">
      <h2>Alarmlar (3 Bağımsız Alarm • Zil / Radyo + Fade-In)</h2>
      <div id="alarmBox"></div>
      <div id="briefBtnRow" style="display:none;margin-top:8px;">
        <button class="btn amb" onclick="testBriefing()">Karşılama &amp; Günlük Brifing Test Et (%70)</button>
      </div>
      <h2 style="margin-top:14px;">Gece Modu &amp; Ekran Işığı</h2>
      <label>Ekran Parlaklığı (Nextion dim): <span id="scrBriLbl">%100</span></label>
      <input id="scrBri" type="range" min="10" max="100" step="5" value="100" oninput="document.getElementById('scrBriLbl').textContent='%'+this.value" onchange="setBrightness(this.value)">
      <div class="row">
        <div><label>Gece Modu</label><select id="nightEn"><option value="0">Kapalı</option><option value="1">Açık</option></select></div>
        <div><label>Başlangıç Saat</label><input id="nightS" type="number" min="0" max="23"></div>
        <div><label>Bitiş Saat</label><input id="nightE" type="number" min="0" max="23"></div>
      </div>
      <div class="row">
        <div><label>Nixie HD Titreşim</label><select id="nixieHd"><option value="1">Açık (4-Kare Plazma)</option><option value="0">Kapalı (Eski .tft)</option></select></div>
        <div><label>Ekran Yönü</label><select id="rot"><option value="1">Yatay 0°</option><option value="3">Yatay 180° (Ters)</option></select></div>
        <div><label>Buzzer GPIO (0=I2S)</label><input id="buzz" type="number" min="0" max="39"></div>
      </div>
      <div id="hourlyBox" style="display:none;margin-top:12px;">
        <h2>Konuşan Saat (Saat Başı Anons)</h2>
        <div class="row">
          <div><label>Saat Başı Anons</label><select id="hrEn"><option value="0">Kapalı</option><option value="1">Açık</option></select></div>
          <div><label>Başlangıç Saat</label><input id="hrS" type="number" min="0" max="23"></div>
          <div><label>Bitiş Saat</label><input id="hrE" type="number" min="0" max="23"></div>
        </div>
        <button class="btn amb" onclick="testHourly()" style="margin-top:6px;">Saat Başı Anonsu Şimdi Test Et</button>
      </div>
      <div id="btnBox" style="display:none;margin-top:12px;">
        <h2>Fiziksel Buton Pinleri (ESP32-A1S KEY1/2/3/5/6 → GND)</h2>
        <div class="row">
          <div><label>Ses+ / Sonraki (KEY6)</label><select id="btnVU" onchange="checkBtnPins()"></select></div>
          <div><label>Ses- / Önceki (KEY5)</label><select id="btnVD" onchange="checkBtnPins()"></select></div>
        </div>
        <div class="row">
          <div><label>AI Bas-Konuş (KEY1)</label><select id="btnPtt" onchange="checkBtnPins()"></select></div>
          <div><label>Çal/Dur &amp; Gece (KEY2)</label><select id="btnPlay" onchange="checkBtnPins()"></select></div>
        </div>
        <div id="btnExtWrap" style="display:none;margin-top:6px;">
          <label>Tema / Kaynak Değiştir (KEY3 · WLED'siz Sürüm)</label>
          <select id="btnExt" onchange="checkBtnPins()"></select>
        </div>
        <div id="btnWarn" style="font-size:11px;color:var(--amb);margin-top:4px;">KEY5/KEY6 tek tık ses, çift tık parça/kanal • KEY2 kısa çal/dur, uzun Gece Modu (DIP 1=ON, DIP 3=ON).</div>
        <button class="btn ok" onclick="saveButtons()" style="margin-top:6px;">Buton Pinlerini Kaydet</button>
      </div>
      <div id="ldrBox">
        <h2 style="margin-top:12px;">Otomatik Parlaklık (CYD LDR GPIO 34)</h2>
        <div class="row">
          <div><label>Oto Parlaklık (LDR)</label><select id="ldrEn"><option value="1">Açık</option><option value="0">Kapalı (Sabit)</option></select></div>
          <div><label>Karanlıkta Gece Modu</label><select id="ldrNight"><option value="0">Kapalı</option><option value="1">Açık (15 sn Karanlık)</option></select></div>
        </div>
        <div class="row">
          <div><label>Min Parlaklık (%5-60)</label><input id="ldrMin" type="number" min="5" max="60"></div>
          <div><label>Max Parlaklık (%40-100)</label><input id="ldrMax" type="number" min="40" max="100"></div>
        </div>
      </div>
    </div>

    <div class="card">
      <h2>Hava Durumu (81 İl), Haber &amp; Batarya</h2>
      <label>İl Seçimi (Türkiye — 81 İl)</label>
      <select id="citySel" onchange="pickTrCity()"></select>
      <div class="row">
        <div><label>Şehir Adı</label><input id="city"></div>
        <div><label>Enlem (İsteğe bağlı)</label><input id="lat" placeholder="Otomatik"></div>
        <div><label>Boylam (İsteğe bağlı)</label><input id="lon" placeholder="Otomatik"></div>
      </div>
      <div class="row">
        <div>
          <label>Google Haber Kategorisi</label>
          <select id="topic">
            <option value="0">Gündem</option><option value="1">Teknoloji</option>
            <option value="2">Ekonomi</option><option value="3">Bilim</option><option value="4">Spor</option>
          </select>
        </div>
        <div>
          <label>Batarya Ölçümü (CYD GPIO 35)</label>
          <select id="batEn"><option value="1">Açık (100k/100k Bölücü)</option><option value="0">Kapalı (USB Modu)</option></select>
        </div>
      </div>
      <label>Hava Durumu Ekran Stili</label>
      <select id="wxSty">
        <option value="0">0: Gökyüzü Atmosferi (Gradyan + Rozetler)</option>
        <option value="1">1: Neon İstasyon (Dinamik Renk + Aralık Barı)</option>
        <option value="2">2: Canlı Manzara (Panoramik Diorama)</option>
      </select>
      <label>4 Dünya Şehri (Ad / UTC Dakika Farkı, ör. İstanbul=180)</label>
      <div id="worldBox"></div>
      <button class="btn ok" onclick="saveAll()">Tüm Ayarları Kaydet &amp; Uygula</button>
    </div>

    <div class="card" id="aiCard" style="display:none;">
      <h2>Yapay Zeka (Bas-Konuş AI) <span id="aiKeyBadge" style="color:var(--mu);font-size:12px;">Anahtar Yok</span></h2>
      <div class="row">
        <div>
          <label>API Sağlayıcı</label>
          <select id="aiProv">
            <option value="0">OpenAI (Whisper + GPT + TTS)</option>
            <option value="1">Google Gemini (Ses + Gemini TTS)</option>
          </select>
        </div>
        <div>
          <label>Cevap Biçimi</label>
          <select id="aiTts">
            <option value="1">Yazılı + Sesli Okuma</option>
            <option value="0">Sadece Ekranda Yazılı</option>
          </select>
        </div>
      </div>
      <label>API Anahtarı (Key)</label>
      <input id="aiKey" type="password" placeholder="sk-... veya AIza... (boş bırakılırsa mevcut anahtar korunur)">
      <div class="row">
        <div>
          <label>Model (İsteğe bağlı)</label>
          <input id="aiMod" placeholder="gpt-4o-mini / gemini-2.5-flash">
        </div>
        <div>
          <label>Ses (Voice)</label>
          <input id="aiVoi" placeholder="nova (OpenAI) / Kore (Gemini)">
        </div>
      </div>
      <label>Sistem Talimatı (Asistan Kişiliği)</label>
      <input id="aiSys" maxlength="158" placeholder="Kısa, net ve samimi Türkçe cevap ver.">
      <div class="row" style="margin-top:8px;">
        <button class="btn ok" onclick="saveAi()">AI Ayarlarını Kaydet</button>
        <button class="btn amb" id="micBtn" onclick="runMicTest()">Mikrofon Echo Testi (2.5 sn)</button>
      </div>
      <div class="row" style="margin-top:8px;">
        <input id="aiAskInp" style="flex:3;" placeholder="Yazılı komut/soru: ör. Radyoyu aç / Piyasa sayfasını aç">
        <button class="btn" style="flex:1;margin-top:0;" onclick="askAiText()">Gönder</button>
      </div>
      <div id="aiTestMsg" style="font-size:12px;color:var(--mu);margin-top:6px;">Herhangi bir ekranda PTT tuşuna veya AI Sohbet'te orta tuşa (ENT) basılı tutup konuşun.</div>
    </div>

    <div class="card">
      <h2>Kayıtlı Wi-Fi Ağları (Ev / Ofis Otomatik Geçiş)</h2>
      <div id="wifiList" style="display:flex;flex-direction:column;gap:6px;margin-bottom:8px;"></div>
      <div class="row">
        <input id="wfSsid" maxlength="32" placeholder="Wi-Fi Adı (SSID)">
        <input id="wfPass" type="password" maxlength="64" placeholder="Wi-Fi Şifresi">
      </div>
      <button class="btn ok" onclick="addWifi()">Wi-Fi Ağı Kaydet (En Fazla 6)</button>
      <h2 style="margin-top:16px;">Wi-Fi ile Güncelleme (OTA) &amp; Sistem</h2>
      <label>Derlenmiş Firmware (.bin) Dosyası</label>
      <input type="file" id="otaFile" accept=".bin">
      <div style="margin-top:10px;background:var(--in);border:1px solid var(--bd);border-radius:8px;height:14px;overflow:hidden;">
        <div id="otaBar" style="height:100%;width:0%;background:var(--ok);transition:width .15s;"></div>
      </div>
      <div id="otaMsg" style="font-size:12px;color:var(--mu);margin-top:6px;">Hazır (deskhub.local üzerinden yükle)</div>
      <button class="btn" id="otaBtn" onclick="uploadOta()">Wi-Fi Üzerinden Güncelle</button>
      <div class="row" style="margin-top:6px;">
        <button class="btn amb" onclick="doAct('portal')">Wi-Fi Kurulum Portalı</button>
        <button class="btn amb" onclick="doAct('restart')">Yeniden Başlat</button>
      </div>
    </div>
  </div>
</div>
<div class="toast" id="toast">Kaydedildi!</div>
<script>
const ALL_THEMES=[[0,'Yaprak'],[1,'Nixie Tüp'],[2,'Dijital LED'],[3,'Rolex'],[4,'Patek'],[5,'Mario'],[6,'Tetris']];
const PAGES=[[0,'Saat'],[1,'Hava'],[2,'Piyasa'],[3,'Dünya'],[4,'Alarm'],[5,'Haber'],[6,'Odak'],[7,'Radyo'],[8,'Menü'],[9,'Ayar'],[10,'Gece'],[11,'AI']];
let state=null;

function toast(msg){const t=document.getElementById('toast');t.textContent=msg;t.style.display='block';setTimeout(()=>t.style.display='none',2200);}

let sdTracksCache=[];
let sdTracksLoaded=false;

async function loadSdTracks(rescan){
  if(rescan){await fetch('/api/radio?act=sd_rescan',{method:'POST'});}
  try{
    const res=await fetch('/api/sd/tracks');
    sdTracksCache=await res.json();
    sdTracksLoaded=true;
    if(state) renderRadio(state);
    if(rescan){setTimeout(()=>loadState(false),150);}
  }catch(e){}
}

function renderRadio(s){
  const r=s.radio;
  const isSd=(r.mode===1);
  document.getElementById('btnModeRad').className='btn'+(!isSd?' ok':'');
  document.getElementById('btnModeSd').className='btn'+(isSd?' ok':'');
  document.getElementById('radPanel').style.display=isSd?'none':'block';
  document.getElementById('sdBox').style.display=isSd?'block':'none';
  document.getElementById('radCntBadge').textContent=isSd?((r.sdCnt||0)+' MP3'):(r.stations.length+'/16');
  document.getElementById('radLive').textContent=(r.playing?'ÇALIYOR: ':(r.conn?'BAĞLANIYOR: ':''))+(r.name||'Hazır');
  let sub=r.title||r.status||'--';
  if(isSd&&(r.playing||r.sdPaused)){
    const mm=String(Math.floor((r.sdSec||0)/60)).padStart(2,'0');
    const ss=String((r.sdSec||0)%60).padStart(2,'0');
    sub=(r.playing?'SD MP3':'Duraklatıldı')+' • '+mm+':'+ss;
  }
  document.getElementById('radSub').textContent=sub;
  const pb=document.getElementById('radPlayBtn');
  pb.textContent=(r.playing||r.conn)?(isSd?'Duraklat':'Durdur'):(isSd&&r.sdPaused?'Devam':'Çal');
  pb.className='sbtn'+(r.playing||r.conn?' err':' ok');
  document.getElementById('radVol').value=r.vol;
  document.getElementById('radVolLbl').textContent='%'+r.vol;

  if(isSd){
    document.getElementById('sdBadge').textContent=r.sdMounted?((r.sdCnt||0)+' MP3 Bulundu'):'SD Kart Yok (DIP 3=ON)';
    const sb=document.getElementById('sdShufBtn');
    sb.textContent=r.sdShuffle?'Karışık: AÇIK':'Karışık: KAP';
    sb.className='sbtn'+(r.sdShuffle?' ok':'');
    if(!sdTracksLoaded&&r.sdCnt>0){loadSdTracks(false);return;}
    const sl=document.getElementById('sdList'); sl.innerHTML='';
    if(!sdTracksCache.length){
      sl.innerHTML='<div style="font-size:12px;color:var(--mu);padding:8px;">'+(r.sdMounted?'Kök dizinde .mp3 bulunamadı.':'MikroSD takın (DIP 1=ON, DIP 3=ON) ve SD Tara basın.')+'</div>';
      return;
    }
    sdTracksCache.forEach((tr)=>{
      const div=document.createElement('div');
      div.className='rrow'+(r.sdIdx===tr.i?' on':'');
      const info=document.createElement('div'); info.className='rinfo';
      const nm=document.createElement('div'); nm.className='rname'; nm.textContent=(tr.i+1)+'. '+tr.n;
      info.appendChild(nm);
      const bPlay=document.createElement('button');
      bPlay.className='sbtn'+(r.sdIdx===tr.i&&r.playing?' ok':'');
      bPlay.textContent=(r.sdIdx===tr.i&&r.playing)?'Çalıyor':'Çal';
      bPlay.onclick=()=>radAct('sd_play&idx='+tr.i);
      div.appendChild(info); div.appendChild(bPlay);
      sl.appendChild(div);
    });
    return;
  }

  const rl=document.getElementById('radList'); rl.innerHTML='';
  r.stations.forEach((st,i)=>{
    const div=document.createElement('div');
    div.className='rrow'+(r.idx===i?' on':'');
    const info=document.createElement('div'); info.className='rinfo';
    const nm=document.createElement('div'); nm.className='rname'; nm.textContent=(i+1)+'. '+st.n;
    const ur=document.createElement('div'); ur.className='rurl'; ur.textContent=st.u;
    info.appendChild(nm); info.appendChild(ur);
    const bPlay=document.createElement('button');
    bPlay.className='sbtn'+(r.idx===i&&r.playing?' ok':'');
    bPlay.textContent=(r.idx===i&&r.playing)?'Çalıyor':'Çal';
    bPlay.onclick=()=>radAct('play&idx='+i);
    const bDel=document.createElement('button');
    bDel.className='sbtn err'; bDel.textContent='Sil';
    bDel.onclick=()=>radAct('del&idx='+i);
    div.appendChild(info); div.appendChild(bPlay); div.appendChild(bDel);
    rl.appendChild(div);
  });
}

let trCities=[];

function updLedMa(){
  const c=Math.max(1,Math.min(60,parseInt(document.getElementById('ledCnt').value||5)));
  const b=parseInt(document.getElementById('ledBri').value||40);
  const p=parseInt(document.getElementById('ledPin').value||0);
  const ma=p===0?Math.round(60*b/100):Math.round(c*60*b/100);
  document.getElementById('ledMaBadge').textContent=c+' LED • ~'+ma+' mA';
}

async function ensureCities(){
  if(trCities.length) return;
  try{
    const r=await fetch('/api/cities');
    trCities=await r.json();
    const sel=document.getElementById('citySel'); sel.innerHTML='';
    const opt0=document.createElement('option'); opt0.value=''; opt0.textContent='-- 81 İl İçinden Seç --';
    sel.appendChild(opt0);
    trCities.forEach(c=>{
      const o=document.createElement('option');
      o.value=c[1]; o.dataset.lat=c[2]; o.dataset.lon=c[3];
      o.textContent=String(c[0]).padStart(2,'0')+' - '+c[1];
      sel.appendChild(o);
    });
  }catch(e){}
}

function pickTrCity(){
  const sel=document.getElementById('citySel');
  const o=sel.options[sel.selectedIndex];
  if(!o||!o.value) return;
  document.getElementById('city').value=o.value;
  document.getElementById('lat').value='';
  document.getElementById('lon').value='';
  document.getElementById('lat').placeholder='Otomatik ('+o.dataset.lat+')';
  document.getElementById('lon').placeholder='Otomatik ('+o.dataset.lon+')';
}

async function loadState(fillForms){
  await ensureCities();
  const r=await fetch('/api/state');
  state=await r.json();
  document.getElementById('pVer').textContent=(state.ver||'v2.2.0')+' • '+(state.wledSup?'WLED':'WLED Yok');
  document.getElementById('pSsid').textContent='Ağ: '+(state.ssid||'--');
  document.getElementById('wledSec').style.display=state.wledSup?'block':'none';
  document.getElementById('btnExtWrap').style.display=state.wledSup?'none':'block';
  document.getElementById('pIp').textContent='IP: '+state.ip;
  document.getElementById('pRssi').textContent='Wi-Fi: '+state.rssi+' dBm';
  document.getElementById('pBat').textContent=state.batEn?(state.batOk?('Batarya: %'+state.batPct+' ('+state.batV.toFixed(2)+'V)'):'Güç: USB'):'Batarya: Kapalı';
  const plEl=document.getElementById('pLdr');
  if(state.ldrSup){plEl.style.display='inline-block';plEl.textContent='Ortam Işığı: %'+state.ldrPct+' • Ekran: %'+state.blPct;}
  else{plEl.style.display='none';}
  document.getElementById('pHeap').textContent='Boş RAM: '+Math.round(state.heap/1024)+' KB';
  const themes=state.tjc?ALL_THEMES.filter(([id])=>id!==3&&id!==4):ALL_THEMES;
  const pages=state.tjc?PAGES.filter(([id])=>id!==6&&(state.muse||id!==11)):PAGES.filter(([id])=>state.muse||id!==11);
  const curThemeEntry=ALL_THEMES.find(([id])=>id===state.theme);
  document.getElementById('curThemeLbl').textContent=curThemeEntry?curThemeEntry[1]:'';
  document.documentElement.setAttribute('data-theme',state.light?'light':'dark');
  document.getElementById('btnLight').textContent=state.light?'Tema: Aydınlık Mod':'Tema: Karanlık Mod';
  const bc=document.getElementById('btnCycle');
  bc.textContent=state.cyc?'45sn Döngü: AÇIK':'45sn Döngü: KAPALI';
  bc.className='btn'+(state.cyc?' ok':'');

  const tl=document.getElementById('themeList'); tl.innerHTML='';
  themes.forEach(([id,n])=>{
    const b=document.createElement('button');
    b.className='tbtn'+(state.theme===id?' on':'');
    b.textContent=n; b.onclick=()=>setTheme(id); tl.appendChild(b);
  });

  const pl=document.getElementById('pageList'); pl.innerHTML='';
  pages.forEach(([id,n])=>{
    const b=document.createElement('button');
    b.className='pbtn'+(state.page===id?' on':'');
    b.textContent=n; b.onclick=()=>setPage(id); pl.appendChild(b);
  });

  renderRadio(state);

  const m=state.market;
  document.getElementById('mktBox').innerHTML=`
    <div class="mbox"><div class="k">USD / TRY (TCMB)</div><div class="v">${m.valid?m.usd.toFixed(2)+' ₺':'--'}</div></div>
    <div class="mbox"><div class="k">EUR / TRY (TCMB)</div><div class="v">${m.valid?m.eur.toFixed(2)+' ₺':'--'}</div></div>
    <div class="mbox"><div class="k">Gram Altın</div><div class="v" style="color:var(--gold)">${m.valid?Math.round(m.gram)+' ₺':'--'}</div></div>
    <div class="mbox"><div class="k">Ons Altın (XAU)</div><div class="v" style="color:var(--gold)">${m.valid?Math.round(m.ons)+' $':'--'}</div></div>`;

  if(!fillForms) return;

  document.getElementById('ledEn').value=state.led.en?'1':'0';
  document.getElementById('ledPin').value=String(state.led.pin||0);
  document.getElementById('ledCnt').value=state.led.cnt||5;
  document.getElementById('ledSpd').value=state.led.spd||60;
  document.getElementById('ledSpdLbl').textContent='%'+(state.led.spd||60);
  document.getElementById('ledMode').value=String(state.led.mode);
  document.getElementById('ledBri').value=state.led.bri;
  document.getElementById('ledBriLbl').textContent='%'+state.led.bri;
  document.getElementById('ledCol').value=state.led.col||'#3893ff';
  updLedMa();

  const ab=document.getElementById('alarmBox'); ab.innerHTML='';
  const stOpts=state.radio.stations.map((st,si)=>`<option value="${si}">Radyo: ${st.n}</option>`).join('');
  state.alarms.forEach((a,i)=>{
    const hh=String(a.h).padStart(2,'0'), mm=String(a.m).padStart(2,'0');
    ab.innerHTML+=`<div class="arow" style="grid-template-columns:88px 1fr 94px 72px;margin-bottom:4px;">
      <input type="time" id="at${i}" value="${hh}:${mm}">
      <input id="al${i}" maxlength="22" value="${a.l}">
      <select id="ar${i}"><option value="0"${a.r==0?' selected':''}>Her Gün</option><option value="1"${a.r==1?' selected':''}>Hafta İçi</option><option value="2"${a.r==2?' selected':''}>Hafta Sonu</option></select>
      <select id="ae${i}"><option value="1"${a.e?' selected':''}>Açık</option><option value="0"${!a.e?' selected':''}>Kapalı</option></select>
    </div>
    <div class="row" style="margin-bottom:8px;">
      <select id="asnd${i}"><option value="-1">Ses: Zil</option>${stOpts}</select>
      <select id="afade${i}"><option value="1"${a.fade!==false?' selected':''}>120sn Fade (%20→%100)</option><option value="0"${a.fade===false?' selected':''}>Sabit Ses</option></select>
      <select id="abrf${i}"><option value="1"${a.brief!==false?' selected':''}>Durunca Brifing (%70)</option><option value="0"${a.brief===false?' selected':''}>Sadece Dur</option></select>
    </div>`;
  });
  state.alarms.forEach((a,i)=>{
    const el=document.getElementById('asnd'+i);
    if(el) el.value=(a.snd===1)?String(a.stIdx||0):'-1';
  });

  document.getElementById('scrBri').value=state.scrBri||100;
  document.getElementById('scrBriLbl').textContent='%'+(state.scrBri||100);
  document.getElementById('briefBtnRow').style.display=state.muse?'block':'none';
  document.getElementById('hourlyBox').style.display=state.muse?'block':'none';
  document.getElementById('btnBox').style.display=state.muse?'block':'none';
  if(state.hourly){
    document.getElementById('hrEn').value=state.hourly.en?'1':'0';
    document.getElementById('hrS').value=state.hourly.s;
    document.getElementById('hrE').value=state.hourly.e;
  }
  if(state.btns){
    fillPinSel('btnVU',state.btns.volUp);
    fillPinSel('btnVD',state.btns.volDn);
    fillPinSel('btnPtt',state.btns.ptt);
    fillPinSel('btnPlay',state.btns.play);
    fillPinSel('btnExt',state.btns.extra);
    checkBtnPins();
  }

  document.getElementById('nightEn').value=state.nightEn?'1':'0';
  document.getElementById('nightS').value=state.nightS;
  document.getElementById('nightE').value=state.nightE;
  document.getElementById('nixieHd').value=state.nixieHd===false?'0':'1';
  document.getElementById('rot').value=String(state.rot);
  document.getElementById('buzz').value=state.buzz;
  document.getElementById('ldrBox').style.display=state.ldrSup?'block':'none';
  document.getElementById('ldrEn').value=state.ldrEn?'1':'0';
  document.getElementById('ldrNight').value=state.ldrNight?'1':'0';
  document.getElementById('ldrMin').value=state.ldrMin||12;
  document.getElementById('ldrMax').value=state.ldrMax||100;
  document.getElementById('city').value=state.city;
  document.getElementById('citySel').value=state.city;
  document.getElementById('lat').value=state.lat?state.lat.toFixed(4):'';
  document.getElementById('lon').value=state.lon?state.lon.toFixed(4):'';
  document.getElementById('topic').value=String(state.topic);
  document.getElementById('batEn').value=state.batEn?'1':'0';
  document.getElementById('wxSty').value=String(state.wxSty||0);

  const wl=document.getElementById('wifiList');
  if(wl&&Array.isArray(state.wifis)){
    wl.innerHTML='';
    state.wifis.forEach((ss,i)=>{
      const row=document.createElement('div');
      row.className='rrow'+(ss===state.ssid?' on':'');
      row.innerHTML=`<div class="rinfo"><div class="rname">${i+1}. ${ss.replace(/</g,'&lt;')}${ss===state.ssid?' (Bağlı)':''}</div></div>`;
      const b=document.createElement('button');
      b.className='sbtn err'; b.textContent='Sil';
      b.onclick=()=>delWifi(i);
      row.appendChild(b); wl.appendChild(row);
    });
  }
  const wb=document.getElementById('worldBox'); wb.innerHTML='';
  state.world.forEach((w,i)=>{
    wb.innerHTML+=`<div class="row" style="margin-bottom:6px;"><input id="wn${i}" value="${w.n}"><input id="wo${i}" type="number" value="${w.o}" style="max-width:110px;"></div>`;
  });

  const aiCard=document.getElementById('aiCard');
  if(state.muse){
    aiCard.style.display='block';
    document.getElementById('aiProv').value=String(state.aiProv||0);
    document.getElementById('aiTts').value=state.aiTts?'1':'0';
    document.getElementById('aiMod').value=state.aiMod||'';
    document.getElementById('aiVoi').value=state.aiVoi||'';
    document.getElementById('aiSys').value=state.aiSys||'';
    const kb=document.getElementById('aiKeyBadge');
    kb.textContent=state.aiKeySet?('Kayıtlı ('+(state.aiKeyMask||'****')+')'):'Anahtar Yok';
    kb.style.color=state.aiKeySet?'var(--ok)':'var(--amb)';
  }else{
    aiCard.style.display='none';
  }
}

async function setTheme(i){await fetch('/api/theme?id='+i,{method:'POST'});toast('Tema değiştirildi');loadState(false);}
async function setPage(id){await fetch('/api/page?id='+id,{method:'POST'});toast('Sayfa değiştirildi');loadState(false);}
async function addWifi(){
  const s=document.getElementById('wfSsid').value.trim(), p=document.getElementById('wfPass').value;
  if(!s){toast('Wi-Fi SSID girin');return;}
  const r=await fetch('/api/wifi?act=add',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({ssid:s,pass:p})});
  if(r.ok){document.getElementById('wfSsid').value='';document.getElementById('wfPass').value='';toast('Wi-Fi kaydedildi!');loadState(false);}
  else{toast(await r.text());}
}
async function delWifi(idx){
  const r=await fetch('/api/wifi?act=del&idx='+idx,{method:'POST'});
  if(r.ok){toast('Wi-Fi silindi');loadState(false);}else{toast(await r.text());}
}
async function doAct(cmd){await fetch('/api/action?cmd='+cmd,{method:'POST'});toast('Komut gönderildi');}
async function toggleUi(k){
  const v=k==='light'?(state&&state.light?0:1):(state&&state.cyc?0:1);
  await fetch('/api/ui?'+k+'='+v,{method:'POST'});
  toast('Güncellendi');loadState(false);
}
async function radAct(a){
  await fetch('/api/radio?act='+a,{method:'POST'});
  setTimeout(()=>loadState(false),250);
}
async function setVol(v){await fetch('/api/radio?act=vol&v='+v,{method:'POST'});}
async function addRad(){
  const name=document.getElementById('radName').value.trim();
  const url=document.getElementById('radUrl').value.trim();
  if(!name||!url){toast('Kanal adı ve URL girin');return;}
  const r=await fetch('/api/radio?act=add',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({name,url})});
  if(r.ok){document.getElementById('radName').value='';document.getElementById('radUrl').value='';toast('Kanal eklendi!');loadState(false);}
  else{toast(await r.text());}
}
async function testLed(){await fetch('/api/led?test=1',{method:'POST'});toast('LED testi başladı');}
async function saveLed(){
  const body={
    en:document.getElementById('ledEn').value==='1',
    pin:parseInt(document.getElementById('ledPin').value||0),
    cnt:parseInt(document.getElementById('ledCnt').value||5),
    spd:parseInt(document.getElementById('ledSpd').value||60),
    mode:parseInt(document.getElementById('ledMode').value),
    bri:parseInt(document.getElementById('ledBri').value),
    col:document.getElementById('ledCol').value
  };
  await fetch('/api/led',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
  toast('LED ayarları kaydedildi!');loadState(false);
}
function uploadOta(){
  const inp=document.getElementById('otaFile');
  if(!inp.files||!inp.files.length){toast('Önce .bin dosyası seçin');return;}
  const f=inp.files[0];
  const bar=document.getElementById('otaBar'),msg=document.getElementById('otaMsg'),btn=document.getElementById('otaBtn');
  btn.disabled=true; msg.textContent='Yükleniyor: '+f.name;
  const fd=new FormData(); fd.append('firmware',f,f.name);
  const x=new XMLHttpRequest();
  x.open('POST','/api/ota?size='+f.size,true);
  x.upload.onprogress=(e)=>{if(e.lengthComputable){const p=Math.round(e.loaded*100/e.total);bar.style.width=p+'%';msg.textContent='Yükleniyor %'+p;}};
  x.onload=()=>{btn.disabled=false;if(x.status===200){bar.style.width='100%';msg.textContent='Başarılı! ESP32 yeniden başlıyor...';toast('Güncellendi!');setTimeout(()=>location.reload(),7000);}else{msg.textContent='Hata ('+x.status+'): '+x.responseText;}};
  x.onerror=()=>{btn.disabled=false;msg.textContent='Bağlantı kesildi / OTA hatası';};
  x.send(fd);
}
async function saveAll(){
  const latV=parseFloat(document.getElementById('lat').value);
  const lonV=parseFloat(document.getElementById('lon').value);
  const body={
    city:document.getElementById('city').value,
    lat:isNaN(latV)?0:latV,
    lon:isNaN(lonV)?0:lonV,
    topic:parseInt(document.getElementById('topic').value),
    batEn:document.getElementById('batEn').value==='1',
    wxSty:parseInt(document.getElementById('wxSty').value||0),
    rot:parseInt(document.getElementById('rot').value),
    nightEn:document.getElementById('nightEn').value==='1',
    nightS:parseInt(document.getElementById('nightS').value),
    nightE:parseInt(document.getElementById('nightE').value),
    nixieHd:document.getElementById('nixieHd').value==='1',
    buzz:parseInt(document.getElementById('buzz').value),
    ldrEn:document.getElementById('ldrEn').value==='1',
    ldrNight:document.getElementById('ldrNight').value==='1',
    ldrMin:parseInt(document.getElementById('ldrMin').value||12),
    ldrMax:parseInt(document.getElementById('ldrMax').value||100),
    alarms:[0,1,2].map(i=>{
      const p=document.getElementById('at'+i).value.split(':');
      const sv=parseInt(document.getElementById('asnd'+i).value);
      return {h:parseInt(p[0]||0),m:parseInt(p[1]||0),l:document.getElementById('al'+i).value,r:parseInt(document.getElementById('ar'+i).value),e:document.getElementById('ae'+i).value==='1',snd:sv>=0?1:0,stIdx:sv>=0?sv:0,fade:document.getElementById('afade'+i).value==='1',brief:document.getElementById('abrf'+i).value==='1'};
    }),
    scrBri:parseInt(document.getElementById('scrBri').value||100),
    hourly:{en:document.getElementById('hrEn').value==='1',s:parseInt(document.getElementById('hrS').value||8),e:parseInt(document.getElementById('hrE').value||22)},
    world:[0,1,2,3].map(i=>({n:document.getElementById('wn'+i).value,o:parseInt(document.getElementById('wo'+i).value||0)}))
  };
  await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
  toast('Tüm ayarlar kaydedildi!');loadState(true);
}
const PIN_OPTS=[[255,'Kapalı'],[36,'GPIO 36 (KEY1 · PTT)'],[13,'GPIO 13 (KEY2 · Çal/Gece)'],[19,'GPIO 19 (KEY3 · Tema/Kaynak)'],[18,'GPIO 18 (KEY5 · VOL-/Önceki)'],[5,'GPIO 5 (KEY6 · VOL+/Sonraki)'],[14,'GPIO 14 (SD_CLK)'],[4,'GPIO 4 (SD_D1)']];
function fillPinSel(id,val){
  const el=document.getElementById(id); el.innerHTML='';
  PIN_OPTS.forEach(([p,lbl])=>{const o=document.createElement('option');o.value=String(p);o.textContent=lbl;el.appendChild(o);});
  el.value=String(val!==undefined?val:255);
}
function checkBtnPins(){
  const vu=parseInt(document.getElementById('btnVU').value||255);
  const vd=parseInt(document.getElementById('btnVD').value||255);
  const pt=parseInt(document.getElementById('btnPtt').value||255);
  const pl=parseInt(document.getElementById('btnPlay').value||255);
  const ex=parseInt(document.getElementById('btnExt').value||255);
  const ledOn=state&&state.wledSup&&state.led&&state.led.en;
  const ledPin=state&&state.led?state.led.pin:19;
  const w=document.getElementById('btnWarn');
  const list=[vu,vd,pt,pl];
  if(state&&!state.wledSup) list.push(ex);
  const active=list.filter(p=>p!==255);
  const dup=(new Set(active)).size!==active.length;
  const ledHit=ledOn&&active.includes(ledPin);
  if(ledHit){w.style.color='var(--err)';w.textContent='UYARI: Seçilen pin WLED (GPIO '+ledPin+') ile çakışıyor!';}
  else if(dup){w.style.color='var(--err)';w.textContent='UYARI: Aynı pin iki butona atanamaz!';}
  else{w.style.color='var(--amb)';w.textContent='KEY5/KEY6 tek tık ses, çift tık parça/kanal • KEY2 kısa çal/dur, uzun Gece Modu (DIP 1=ON, DIP 3=ON).';}
}
async function setBrightness(v){
  await fetch('/api/brightness?v='+v,{method:'POST'});
  toast('Ekran parlaklığı: %'+v);
}
async function saveButtons(){
  const body={volUp:parseInt(document.getElementById('btnVU').value),volDn:parseInt(document.getElementById('btnVD').value),ptt:parseInt(document.getElementById('btnPtt').value),play:parseInt(document.getElementById('btnPlay').value),extra:parseInt(document.getElementById('btnExt').value)};
  const r=await fetch('/api/buttons',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
  toast(r.ok?'Buton pinleri kaydedildi!':(await r.text()));
  if(r.ok) loadState(true);
}
async function testBriefing(){await fetch('/api/briefing',{method:'POST'});toast('Günlük brifing başlatıldı');}
async function testHourly(){await fetch('/api/hourly?test=1',{method:'POST'});toast('Saat başı anonsu başlatıldı');}
async function askAiText(){
  const inp=document.getElementById('aiAskInp'), msg=document.getElementById('aiTestMsg');
  const t=inp.value.trim(); if(!t){toast('Komut veya soru yazın');return;}
  const r=await fetch('/api/ai/ask',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({text:t})});
  if(r.ok){inp.value='';msg.textContent='AI işliyor: '+t;toast('Gönderildi!');setTimeout(()=>loadState(false),2500);}
  else{toast(await r.text());}
}
async function saveAi(){
  const body={
    prov:parseInt(document.getElementById('aiProv').value||0),
    tts:document.getElementById('aiTts').value==='1',
    key:document.getElementById('aiKey').value.trim(),
    mod:document.getElementById('aiMod').value.trim(),
    voi:document.getElementById('aiVoi').value.trim(),
    sys:document.getElementById('aiSys').value.trim()
  };
  const r=await fetch('/api/ai',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
  if(r.ok){document.getElementById('aiKey').value='';toast('AI ayarları kaydedildi!');loadState(true);}
  else{toast('AI kayıt hatası');}
}
async function runMicTest(){
  const btn=document.getElementById('micBtn'), msg=document.getElementById('aiTestMsg');
  btn.disabled=true; msg.textContent='2.5 sn mikrofona konuşun...';
  try{
    const r=await fetch('/api/mictest',{method:'POST'});
    const d=await r.json();
    msg.textContent=d.ok?('OK! Kanal:'+d.chan+' | peakL='+d.peakL+' peakR='+d.peakR+' | Hoparlörden dinleyin'):'Mikrofon testi başarısız';
  }catch(e){msg.textContent='Bağlantı hatası';}
  btn.disabled=false;
}
loadState(true);
setInterval(()=>loadState(false), 4500);
</script>
</body>
</html>)rawliteral";

void handleState() {
    if (!g_cfgPtr) {
        g_web.send(500, "text/plain", "No config");
        return;
    }
    MarketData mk{};
    netCopyMarket(mk);
    RadioState rd{};
    radioCopyState(rd);

    JsonDocument doc;
    doc["ssid"] = (WiFi.status() == WL_CONNECTED && WiFi.SSID().length() > 0) ? WiFi.SSID() : g_cfgPtr->ssid;
    JsonArray wfs = doc["wifis"].to<JsonArray>();
    for (uint8_t i = 0; i < g_cfgPtr->wifiCount && i < MAX_SAVED_WIFIS; ++i) {
        if (g_cfgPtr->savedWifis[i].ssid[0] != '\0') {
            wfs.add(g_cfgPtr->savedWifis[i].ssid);
        }
    }
    doc["ip"] = WiFi.localIP().toString();
    doc["rssi"] = netGetRssi();
    doc["heap"] = ESP.getFreeHeap();
    doc["batEn"] = g_cfgPtr->batteryEnabled;
    doc["batOk"] = batteryHasReading();
    doc["batPct"] = batteryGetPercent();
    doc["batV"] = batteryGetVoltage();
    doc["theme"] = g_cfgPtr->clockTheme;
#if defined(DISPLAY_TJC_480X272) || defined(DISPLAY_NEXTION_480X272)
    doc["tjc"] = true;
#endif
    doc["nixieHd"] = g_cfgPtr->nixieHdFlicker;
#if defined(ESP_MUSE_PROTO) || defined(ESP32_A1S_AUDIOKIT)
    doc["muse"] = true;
    doc["aiProv"] = g_cfgPtr->aiProvider;
    doc["aiKeySet"] = (g_cfgPtr->aiApiKey[0] != '\0');
    char mask[12]{};
    const size_t klen = strlen(g_cfgPtr->aiApiKey);
    if (klen >= 6) {
        snprintf(mask, sizeof(mask), "****%s", g_cfgPtr->aiApiKey + klen - 4);
    }
    doc["aiKeyMask"] = mask;
    doc["aiMod"] = g_cfgPtr->aiModel;
    doc["aiVoi"] = g_cfgPtr->aiVoice;
    doc["aiSys"] = g_cfgPtr->aiSystem;
    doc["aiTts"] = g_cfgPtr->aiTtsEnabled;
    AiState aiSt{};
    aiCopyState(aiSt);
    doc["aiSt"] = static_cast<uint8_t>(aiSt.status);
    doc["aiMsg"] = aiSt.statusMsg;
    doc["aiQ"] = aiSt.question;
    doc["aiA"] = aiSt.answer;
#endif
    doc["page"] = static_cast<uint8_t>(g_activePage);
    doc["ringing"] = g_ringingAlarm;
    doc["scrBri"] = constrain(g_cfgPtr->screenBrightness, 10, 100);
    doc["light"] = g_cfgPtr->lightTheme;
    doc["cyc"] = g_cfgPtr->autoCycle;
    doc["ver"] = DESKHUB_VERSION;
    doc["wledSup"] = (ENABLE_WLED != 0);
    doc["variant"] = (ENABLE_WLED != 0) ? "WLED" : "NO_WLED";
    doc["otaEn"] = (HAS_WIFI_OTA != 0);
    doc["city"] = g_cfgPtr->city;
    doc["lat"] = g_cfgPtr->lat;
    doc["lon"] = g_cfgPtr->lon;
    doc["topic"] = g_cfgPtr->newsTopic;
    doc["wxSty"] = g_cfgPtr->weatherStyle;
    doc["rot"] = g_cfgPtr->rotation;
    doc["nightEn"] = g_cfgPtr->nightEnabled;
    doc["nightS"] = g_cfgPtr->nightStartHour;
    doc["nightE"] = g_cfgPtr->nightEndHour;
    doc["buzz"] = g_cfgPtr->buzzerPin;
    doc["ldrSup"] = ldrIsSupported();
    doc["ldrEn"] = g_cfgPtr->ldrEnabled;
    doc["ldrNight"] = g_cfgPtr->ldrAutoNight;
    doc["ldrMin"] = g_cfgPtr->ldrMinBri;
    doc["ldrMax"] = g_cfgPtr->ldrMaxBri;
    doc["ldrRaw"] = ldrGetRaw();
    doc["ldrPct"] = ldrGetLightPercent();
    doc["blPct"] = ldrGetBacklightPercent();

    JsonObject hr = doc["hourly"].to<JsonObject>();
    hr["en"] = g_cfgPtr->hourlyChimeEnabled;
    hr["s"] = g_cfgPtr->hourlyStartHour;
    hr["e"] = g_cfgPtr->hourlyEndHour;

    JsonObject btns = doc["btns"].to<JsonObject>();
    btns["volUp"] = g_cfgPtr->btnVolUpPin;
    btns["volDn"] = g_cfgPtr->btnVolDownPin;
    btns["ptt"] = g_cfgPtr->btnPttPin;
    btns["play"] = g_cfgPtr->btnPlayPin;
    btns["extra"] = g_cfgPtr->btnExtraPin;

    JsonObject led = doc["led"].to<JsonObject>();
    led["en"] = g_cfgPtr->ledEnabled;
    led["pin"] = g_cfgPtr->ledPin;
    led["cnt"] = g_cfgPtr->ledCount;
    led["spd"] = g_cfgPtr->ledSpeed;
    led["bri"] = g_cfgPtr->ledBrightness;
    led["mode"] = g_cfgPtr->ledMode;
    char colHex[10];
    snprintf(colHex, sizeof(colHex), "#%06lx", static_cast<unsigned long>(g_cfgPtr->ledColor & 0xFFFFFFUL));
    led["col"] = colHex;

    JsonObject radio = doc["radio"].to<JsonObject>();
    radio["playing"] = rd.isPlaying;
    radio["conn"] = rd.connecting;
    radio["mode"] = rd.sourceMode;
    radio["sdMounted"] = rd.sdMounted;
    radio["sdPaused"] = rd.sdPaused;
    radio["sdShuffle"] = rd.sdShuffle;
    radio["sdIdx"] = rd.sdTrackIdx;
    radio["sdCnt"] = rd.sdTrackCount;
    radio["sdSec"] = rd.sdElapsedSec;
    radio["idx"] = rd.stationIdx;
    radio["vol"] = g_cfgPtr->volume;
    radio["name"] = rd.stationName;
    radio["title"] = rd.streamTitle;
    radio["status"] = rd.statusMsg;
    JsonArray sts = radio["stations"].to<JsonArray>();
    for (uint8_t i = 0; i < g_cfgPtr->radioStationCount && i < MAX_RADIO_STATIONS; ++i) {
        JsonObject so = sts.add<JsonObject>();
        so["n"] = g_cfgPtr->radioStations[i].name;
        so["u"] = g_cfgPtr->radioStations[i].url;
    }

    JsonArray alarms = doc["alarms"].to<JsonArray>();
    for (int i = 0; i < 3; ++i) {
        JsonObject ao = alarms.add<JsonObject>();
        ao["h"] = g_cfgPtr->alarms[i].hour;
        ao["m"] = g_cfgPtr->alarms[i].minute;
        ao["e"] = g_cfgPtr->alarms[i].enabled;
        ao["r"] = g_cfgPtr->alarms[i].repeatMode;
        ao["l"] = g_cfgPtr->alarms[i].label;
        ao["snd"] = g_cfgPtr->alarms[i].soundMode;
        ao["stIdx"] = g_cfgPtr->alarms[i].radioStationIdx;
        ao["fade"] = g_cfgPtr->alarms[i].fadeIn;
        ao["brief"] = g_cfgPtr->alarms[i].briefingOnStop;
    }

    JsonArray world = doc["world"].to<JsonArray>();
    for (int i = 0; i < 4; ++i) {
        JsonObject wo = world.add<JsonObject>();
        wo["n"] = g_cfgPtr->worldCities[i].name;
        wo["o"] = g_cfgPtr->worldCities[i].utcOffsetMin;
    }

    JsonObject m = doc["market"].to<JsonObject>();
    m["valid"] = mk.valid;
    m["usd"] = mk.usdTry;
    m["eur"] = mk.eurTry;
    m["gbp"] = mk.gbpTry;
    m["gram"] = mk.gramAltinTry;
    m["ons"] = mk.onsAltinUsd;

    String out;
    serializeJson(doc, out);
    g_web.send(200, "application/json", out);
}

void handleTheme() {
    if (!g_cfgPtr) return;
    int id = g_web.arg("id").toInt();
#if defined(DISPLAY_TJC_480X272) || defined(DISPLAY_NEXTION_480X272)
    if (id == 3 || id == 4) {
        g_web.send(200, "text/plain", "OK");
        return;
    }
#endif
    if (id >= 0 && id < static_cast<int>(ClockTheme::COUNT)) {
        g_cfgPtr->clockTheme = static_cast<uint8_t>(id);
        saveConfig(*g_cfgPtr);
        g_pending = {WebActionType::APPLY_THEME, static_cast<uint8_t>(id)};
    }
    g_web.send(200, "text/plain", "OK");
}

void handlePage() {
    int id = g_web.arg("id").toInt();
#if defined(DISPLAY_TJC_480X272) || defined(DISPLAY_NEXTION_480X272)
    if (id == static_cast<int>(PageId::POMODORO)) {
        g_web.send(200, "text/plain", "OK");
        return;
    }
#endif
    if (id >= 0 && id < static_cast<int>(PageId::COUNT)) {
        g_pending = {WebActionType::SWITCH_PAGE, static_cast<uint8_t>(id)};
    }
    g_web.send(200, "text/plain", "OK");
}

void handleRadio() {
    if (!g_cfgPtr) return;
    const String act = g_web.arg("act");

    if (act == "play") {
        if (g_cfgPtr->radioStationCount > 0) {
            const uint8_t idx = static_cast<uint8_t>(g_web.arg("idx").toInt()) % g_cfgPtr->radioStationCount;
            g_cfgPtr->radioActiveIdx = idx;
            saveRadioStations(*g_cfgPtr);
            radioPlay(idx);
        }
    } else if (act == "stop") {
        radioStop();
    } else if (act == "toggle") {
        audioTogglePlayPause();
    } else if (act == "next") {
        audioNextItem();
        if (audioGetSourceMode() == static_cast<uint8_t>(AudioSourceMode::RADIO) && g_cfgPtr->radioStationCount > 0) {
            g_cfgPtr->radioActiveIdx = (g_cfgPtr->radioActiveIdx + 1) % g_cfgPtr->radioStationCount;
            saveRadioStations(*g_cfgPtr);
        }
    } else if (act == "prev") {
        audioPrevItem();
        if (audioGetSourceMode() == static_cast<uint8_t>(AudioSourceMode::RADIO) && g_cfgPtr->radioStationCount > 0) {
            g_cfgPtr->radioActiveIdx = (g_cfgPtr->radioActiveIdx + g_cfgPtr->radioStationCount - 1) % g_cfgPtr->radioStationCount;
            saveRadioStations(*g_cfgPtr);
        }
    } else if (act == "mode") {
        audioSetSourceMode(static_cast<uint8_t>(g_web.arg("m").toInt()));
    } else if (act == "sd_play") {
        sdPlay(static_cast<uint16_t>(g_web.arg("idx").toInt()));
    } else if (act == "sd_rescan") {
        sdRescan();
    } else if (act == "sd_shuffle") {
        RadioState st{};
        radioCopyState(st);
        sdSetShuffle(!st.sdShuffle);
    } else if (act == "vol") {
        const uint8_t vol = static_cast<uint8_t>(constrain(g_web.arg("v").toInt(), 0, 100));
        g_cfgPtr->volume = vol;
        saveConfig(*g_cfgPtr);
        radioSetVolume(vol);
    } else if (act == "add") {
        if (g_cfgPtr->radioStationCount >= MAX_RADIO_STATIONS) {
            g_web.send(400, "text/plain", "Maksimum 16 kanal eklenebilir");
            return;
        }
        JsonDocument doc;
        if (deserializeJson(doc, g_web.arg("plain"))) {
            g_web.send(400, "text/plain", "Geçersiz JSON");
            return;
        }
        String name = doc["name"] | "";
        String url = doc["url"] | "";
        name.trim();
        url.trim();
        if (name.length() == 0 || (!url.startsWith("http://") && !url.startsWith("https://"))) {
            g_web.send(400, "text/plain", "Ad ve http(s):// URL gerekli");
            return;
        }
        const uint8_t idx = g_cfgPtr->radioStationCount++;
        strlcpy(g_cfgPtr->radioStations[idx].name, name.c_str(), sizeof(g_cfgPtr->radioStations[idx].name));
        strlcpy(g_cfgPtr->radioStations[idx].url, url.c_str(), sizeof(g_cfgPtr->radioStations[idx].url));
        saveRadioStations(*g_cfgPtr);
        radioUpdateStations(*g_cfgPtr);
    } else if (act == "del") {
        const int idx = g_web.arg("idx").toInt();
        if (idx >= 0 && idx < g_cfgPtr->radioStationCount) {
            for (int i = idx; i + 1 < g_cfgPtr->radioStationCount; ++i) {
                g_cfgPtr->radioStations[i] = g_cfgPtr->radioStations[i + 1];
            }
            g_cfgPtr->radioStationCount--;
            if (g_cfgPtr->radioStationCount == 0) g_cfgPtr->radioActiveIdx = 0;
            else if (g_cfgPtr->radioActiveIdx >= g_cfgPtr->radioStationCount) g_cfgPtr->radioActiveIdx = 0;
            saveRadioStations(*g_cfgPtr);
            radioUpdateStations(*g_cfgPtr);
        }
    } else if (act == "reset") {
        radioStop();
        loadDefaultRadioStations(*g_cfgPtr);
        saveRadioStations(*g_cfgPtr);
        radioUpdateStations(*g_cfgPtr);
    }

    g_pending = {WebActionType::RADIO_UPDATED, 0};
    g_web.send(200, "text/plain", "OK");
}

void handleLed() {
    if (!g_cfgPtr) return;
    if (g_web.hasArg("test")) {
        ledTriggerTest();
        g_web.send(200, "text/plain", "OK");
        return;
    }
    JsonDocument doc;
    if (deserializeJson(doc, g_web.arg("plain"))) {
        g_web.send(400, "text/plain", "Bad JSON");
        return;
    }
    g_cfgPtr->ledEnabled = doc["en"] | g_cfgPtr->ledEnabled;
    const uint8_t reqPin = static_cast<uint8_t>(doc["pin"] | g_cfgPtr->ledPin);
#ifdef CYD_2432S028R
    if (reqPin == 0 || reqPin == 27 || reqPin == 22 || reqPin == 4) g_cfgPtr->ledPin = reqPin;
#elif defined(ESP32_A1S_AUDIOKIT)
    if (reqPin == 19 || reqPin == 13 || reqPin == 14 || reqPin == 4) g_cfgPtr->ledPin = reqPin;
#elif defined(ESP_MUSE_PROTO)
    if (reqPin == 22 || reqPin == 27 || reqPin == 13) g_cfgPtr->ledPin = reqPin;
#else
    g_cfgPtr->ledPin = reqPin;
#endif
    g_cfgPtr->ledCount = static_cast<uint8_t>(constrain(static_cast<int>(doc["cnt"] | g_cfgPtr->ledCount), 1, MAX_LED_COUNT));
    g_cfgPtr->ledSpeed = static_cast<uint8_t>(constrain(static_cast<int>(doc["spd"] | g_cfgPtr->ledSpeed), 10, 100));
    g_cfgPtr->ledMode = static_cast<uint8_t>(doc["mode"] | g_cfgPtr->ledMode) % static_cast<uint8_t>(LedMode::COUNT);
    g_cfgPtr->ledBrightness = static_cast<uint8_t>(constrain(static_cast<int>(doc["bri"] | g_cfgPtr->ledBrightness), 10, 80));
    const char* colStr = doc["col"] | "";
    if (colStr[0] == '#' && strlen(colStr) == 7) {
        g_cfgPtr->ledColor = static_cast<uint32_t>(strtoul(colStr + 1, nullptr, 16)) & 0xFFFFFFUL;
    }
    saveConfig(*g_cfgPtr);
    ledUpdateConfig(*g_cfgPtr);
    g_pending = {WebActionType::LED_UPDATED, 0};
    g_web.send(200, "text/plain", "OK");
}

void handleConfigPost() {
    if (!g_cfgPtr) return;
    JsonDocument doc;
    if (deserializeJson(doc, g_web.arg("plain"))) {
        g_web.send(400, "text/plain", "Bad JSON");
        return;
    }

    const uint8_t oldRot = g_cfgPtr->rotation;
    const char* city = doc["city"] | g_cfgPtr->city;
    strlcpy(g_cfgPtr->city, city, sizeof(g_cfgPtr->city));
    const float reqLat = doc["lat"] | 0.0f;
    const float reqLon = doc["lon"] | 0.0f;
    if (reqLat != 0.0f && reqLon != 0.0f) {
        g_cfgPtr->lat = reqLat;
        g_cfgPtr->lon = reqLon;
    } else {
        resolveTrCityCoords(g_cfgPtr->city, g_cfgPtr->lat, g_cfgPtr->lon);
    }
    g_cfgPtr->newsTopic = (doc["topic"] | g_cfgPtr->newsTopic) % static_cast<uint8_t>(NewsTopic::COUNT);
    g_cfgPtr->weatherStyle = static_cast<uint8_t>(doc["wxSty"] | g_cfgPtr->weatherStyle) % 3;
    g_cfgPtr->batteryEnabled = doc["batEn"] | g_cfgPtr->batteryEnabled;

    uint8_t rot = doc["rot"] | g_cfgPtr->rotation;
    g_cfgPtr->rotation = (rot == 3) ? 3 : 1;
    g_cfgPtr->nightEnabled = doc["nightEn"] | g_cfgPtr->nightEnabled;
    g_cfgPtr->nightStartHour = (doc["nightS"] | g_cfgPtr->nightStartHour) % 24;
    g_cfgPtr->nightEndHour = (doc["nightE"] | g_cfgPtr->nightEndHour) % 24;
    g_cfgPtr->nixieHdFlicker = doc["nixieHd"] | g_cfgPtr->nixieHdFlicker;
    g_cfgPtr->buzzerPin = doc["buzz"] | g_cfgPtr->buzzerPin;
    g_cfgPtr->ldrEnabled = doc["ldrEn"] | g_cfgPtr->ldrEnabled;
    g_cfgPtr->ldrAutoNight = doc["ldrNight"] | g_cfgPtr->ldrAutoNight;
    g_cfgPtr->ldrMinBri = constrain(doc["ldrMin"] | g_cfgPtr->ldrMinBri, 5, 60);
    g_cfgPtr->ldrMaxBri = constrain(doc["ldrMax"] | g_cfgPtr->ldrMaxBri, max<uint8_t>(40, g_cfgPtr->ldrMinBri + 10), 100);

    JsonArray alarms = doc["alarms"].as<JsonArray>();
    for (int i = 0; i < 3 && i < static_cast<int>(alarms.size()); ++i) {
        g_cfgPtr->alarms[i].hour = (alarms[i]["h"] | 0) % 24;
        g_cfgPtr->alarms[i].minute = (alarms[i]["m"] | 0) % 60;
        g_cfgPtr->alarms[i].enabled = alarms[i]["e"] | false;
        g_cfgPtr->alarms[i].repeatMode = (alarms[i]["r"] | 0) % 3;
        const char* lbl = alarms[i]["l"] | "Alarm";
        strlcpy(g_cfgPtr->alarms[i].label, lbl, sizeof(g_cfgPtr->alarms[i].label));
        g_cfgPtr->alarms[i].soundMode = (alarms[i]["snd"] | g_cfgPtr->alarms[i].soundMode) % 2;
        g_cfgPtr->alarms[i].radioStationIdx = (alarms[i]["stIdx"] | g_cfgPtr->alarms[i].radioStationIdx) % MAX_RADIO_STATIONS;
        g_cfgPtr->alarms[i].fadeIn = alarms[i]["fade"] | g_cfgPtr->alarms[i].fadeIn;
        g_cfgPtr->alarms[i].briefingOnStop = alarms[i]["brief"] | g_cfgPtr->alarms[i].briefingOnStop;
    }

    if (!doc["scrBri"].isNull()) {
        g_cfgPtr->screenBrightness = constrain(static_cast<int>(doc["scrBri"] | g_cfgPtr->screenBrightness), 10, 100);
    }
    if (doc["hourly"].is<JsonObject>()) {
        JsonObject hr = doc["hourly"].as<JsonObject>();
        g_cfgPtr->hourlyChimeEnabled = hr["en"] | g_cfgPtr->hourlyChimeEnabled;
        g_cfgPtr->hourlyStartHour = static_cast<uint8_t>(hr["s"] | g_cfgPtr->hourlyStartHour) % 24;
        g_cfgPtr->hourlyEndHour = static_cast<uint8_t>(hr["e"] | g_cfgPtr->hourlyEndHour) % 24;
    }

    JsonArray world = doc["world"].as<JsonArray>();
    for (int i = 0; i < 4 && i < static_cast<int>(world.size()); ++i) {
        const char* wn = world[i]["n"] | "Şehir";
        strlcpy(g_cfgPtr->worldCities[i].name, wn, sizeof(g_cfgPtr->worldCities[i].name));
        g_cfgPtr->worldCities[i].utcOffsetMin = world[i]["o"] | 0;
    }

    saveConfig(*g_cfgPtr);
    netUpdateConfig(*g_cfgPtr);
    netRequestWeatherRefresh();
    netRequestNewsRefresh(g_cfgPtr->newsTopic);

    g_pending = {
        (g_cfgPtr->rotation != oldRot) ? WebActionType::APPLY_ROTATION : WebActionType::CONFIG_UPDATED,
        g_cfgPtr->rotation
    };
    g_web.send(200, "text/plain", "OK");
}

void handleAction() {
    String cmd = g_web.arg("cmd");
    if (cmd == "refresh") g_pending = {WebActionType::REFRESH_ALL, 0};
    else if (cmd == "calibrate") g_pending = {WebActionType::START_CALIBRATION, 0};
    else if (cmd == "portal") g_pending = {WebActionType::START_PORTAL, 0};
    else if (cmd == "restart") {
        g_web.send(200, "text/plain", "Restarting");
        delay(200);
        ESP.restart();
        return;
    }
    g_web.send(200, "text/plain", "OK");
}

void handleUiQuick() {
    if (!g_cfgPtr) return;
    if (g_web.hasArg("light")) {
        g_cfgPtr->lightTheme = (g_web.arg("light").toInt() != 0);
        saveConfig(*g_cfgPtr);
        g_pending = {WebActionType::APPLY_UI_THEME, static_cast<uint8_t>(g_cfgPtr->lightTheme ? 1 : 0)};
    }
    if (g_web.hasArg("cyc")) {
        g_cfgPtr->autoCycle = (g_web.arg("cyc").toInt() != 0);
        saveConfig(*g_cfgPtr);
        g_pending = {WebActionType::CONFIG_UPDATED, 0};
    }
    g_web.send(200, "text/plain", "OK");
}

void handleCities() {
    String out = "[";
    for (size_t i = 0; i < 81; ++i) {
        if (i > 0) out += ",";
        out += "[";
        out += String(TR_CITIES[i].plate);
        out += ",\"";
        out += TR_CITIES[i].name;
        out += "\",";
        out += String(TR_CITIES[i].lat, 4);
        out += ",";
        out += String(TR_CITIES[i].lon, 4);
        out += "]";
    }
    out += "]";
    g_web.send(200, "application/json; charset=utf-8", out);
}

#if HAS_WIFI_OTA
void handleOtaUpload() {
    HTTPUpload& up = g_web.upload();
    if (up.status == UPLOAD_FILE_START) {
        radioStop();
        netPause(true);
        g_otaTotal = g_web.hasArg("size") ? static_cast<size_t>(g_web.arg("size").toInt()) : 0;
        g_otaWritten = 0;
        g_otaLastPct = 255;
        if (g_otaCb) g_otaCb(0, "Güncelleme başlıyor...");
        const size_t space = (g_otaTotal > 0) ? g_otaTotal : UPDATE_SIZE_UNKNOWN;
        if (!Update.begin(space, U_FLASH)) {
            if (g_otaCb) g_otaCb(0, "OTA yer yok (USB gerekir)");
        }
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (Update.isRunning()) {
            if (Update.write(up.buf, up.currentSize) != up.currentSize) {
                Update.abort();
                if (g_otaCb) g_otaCb(0, "Yazma hatası!");
            } else {
                g_otaWritten += up.currentSize;
                uint8_t pct = (g_otaTotal > 0)
                    ? static_cast<uint8_t>(min<size_t>(99, (g_otaWritten * 100ULL) / g_otaTotal))
                    : static_cast<uint8_t>(min<size_t>(95, g_otaWritten / 18000U));
                if (pct != g_otaLastPct && (g_otaLastPct == 255 || pct - g_otaLastPct >= 4)) {
                    g_otaLastPct = pct;
                    if (g_otaCb) g_otaCb(pct, "Web UI OTA yükleniyor...");
                }
            }
        }
    } else if (up.status == UPLOAD_FILE_END) {
        if (Update.end(true)) {
            if (g_otaCb) g_otaCb(100, "Tamamlandı! Yeniden başlıyor...");
        } else {
            if (g_otaCb) g_otaCb(0, "Doğrulama hatası!");
        }
    } else if (up.status == UPLOAD_FILE_ABORTED) {
        Update.abort();
        netPause(false);
        if (g_otaCb) g_otaCb(0, "Güncelleme iptal edildi");
    }
}
#endif
} // namespace

void webUiSetOtaCallback(OtaProgressCb cb) {
    g_otaCb = cb;
}

void webUiStart(DeviceConfig& cfg) {
    g_cfgPtr = &cfg;
    if (g_started) return;

    MDNS.begin(MDNS_HOSTNAME);
    g_web.enableCORS(true);
    if (!g_routesRegistered) {
        g_web.on("/", HTTP_GET, []() { g_web.send_P(200, "text/html; charset=utf-8", WEB_UI_HTML); });
        g_web.on("/api/state", HTTP_GET, handleState);
        g_web.on("/api/cities", HTTP_GET, handleCities);
        g_web.on("/api/theme", HTTP_POST, handleTheme);
        g_web.on("/api/page", HTTP_POST, handlePage);
        g_web.on("/api/ui", HTTP_POST, handleUiQuick);
        g_web.on("/api/radio", HTTP_POST, handleRadio);
        g_web.on("/api/sd/tracks", HTTP_GET, []() {
            const uint16_t cnt = sdGetTrackCount();
            JsonDocument doc;
            JsonArray arr = doc.to<JsonArray>();
            char nm[64];
            for (uint16_t i = 0; i < cnt; ++i) {
                if (sdGetTrackName(i, nm, sizeof(nm))) {
                    JsonObject o = arr.add<JsonObject>();
                    o["i"] = i;
                    o["n"] = nm;
                }
            }
            String out;
            serializeJson(doc, out);
            g_web.send(200, "application/json; charset=utf-8", out);
        });
        g_web.on("/api/led", HTTP_POST, handleLed);
        g_web.on("/api/config", HTTP_POST, handleConfigPost);
        g_web.on("/api/action", HTTP_POST, handleAction);
        g_web.on("/api/wifi", HTTP_POST, []() {
            if (!g_cfgPtr) return;
            const String act = g_web.arg("act");
            if (act == "add") {
                JsonDocument d;
                if (deserializeJson(d, g_web.arg("plain"))) {
                    g_web.send(400, "text/plain", "Bad JSON");
                    return;
                }
                const char* s = d["ssid"] | "";
                const char* p = d["pass"] | "";
                if (!upsertSavedWifi(*g_cfgPtr, s, p, false)) {
                    g_web.send(400, "text/plain", "Geçerli SSID girin");
                    return;
                }
                saveConfig(*g_cfgPtr);
                netUpdateConfig(*g_cfgPtr);
                g_web.send(200, "text/plain", "OK");
                return;
            }
            if (act == "del") {
                const int idx = g_web.arg("idx").toInt();
                if (idx < 0 || !removeSavedWifi(*g_cfgPtr, static_cast<uint8_t>(idx))) {
                    g_web.send(400, "text/plain", "Geçersiz indeks");
                    return;
                }
                saveConfig(*g_cfgPtr);
                netUpdateConfig(*g_cfgPtr);
                g_web.send(200, "text/plain", "OK");
                return;
            }
            g_web.send(400, "text/plain", "act=add|del gerekli");
        });
        g_web.on("/api/brightness", HTTP_POST, []() {
            if (!g_cfgPtr) return;
            int v = g_cfgPtr->screenBrightness;
            if (g_web.hasArg("v")) {
                v = g_web.arg("v").toInt();
            } else if (g_web.hasArg("plain")) {
                JsonDocument d;
                if (!deserializeJson(d, g_web.arg("plain"))) v = d["v"] | v;
            }
            g_cfgPtr->screenBrightness = static_cast<uint8_t>(constrain(v, 10, 100));
            saveConfig(*g_cfgPtr);
            g_pending = {WebActionType::BRIGHTNESS_UPDATED, g_cfgPtr->screenBrightness};
            g_web.send(200, "text/plain", "OK");
        });
        g_web.on("/api/alarm/stop", HTTP_POST, []() {
            g_pending = {WebActionType::STOP_ALARM, 0};
            g_web.send(200, "text/plain", "OK");
        });
        g_web.on("/api/alarm/snooze", HTTP_POST, []() {
            g_pending = {WebActionType::SNOOZE_ALARM, 0};
            g_web.send(200, "text/plain", "OK");
        });
#if defined(ESP_MUSE_PROTO) || defined(ESP32_A1S_AUDIOKIT)
        g_web.on("/api/buttons", HTTP_POST, []() {
            if (!g_cfgPtr) return;
            JsonDocument d;
            if (deserializeJson(d, g_web.arg("plain"))) {
                g_web.send(400, "text/plain", "Bad JSON");
                return;
            }
            auto validOrOff = [](int pin) -> bool {
                return (pin == BTN_PIN_DISABLED) || (pin >= 0 && pin <= 255 && extBtnIsValidPin(static_cast<uint8_t>(pin)));
            };
            const int vu = d["volUp"] | g_cfgPtr->btnVolUpPin;
            const int vd = d["volDn"] | g_cfgPtr->btnVolDownPin;
            const int pt = d["ptt"] | g_cfgPtr->btnPttPin;
            const int pl = d["play"] | g_cfgPtr->btnPlayPin;
            const int ex = d["extra"] | g_cfgPtr->btnExtraPin;
            if (!validOrOff(vu) || !validOrOff(vd) || !validOrOff(pt) || !validOrOff(pl) || !validOrOff(ex)) {
                g_web.send(400, "text/plain", "Geçersiz pin");
                return;
            }
            const int active[5] = {vu, vd, pt, pl, ex};
            for (int i = 0; i < 5; ++i) {
                if (active[i] == BTN_PIN_DISABLED) continue;
#if ENABLE_WLED
                if (g_cfgPtr->ledEnabled && active[i] == g_cfgPtr->ledPin) {
                    g_web.send(400, "text/plain", "WLED pini ile çakışıyor");
                    return;
                }
#endif
                for (int j = i + 1; j < 5; ++j) {
                    if (active[i] == active[j]) {
                        g_web.send(400, "text/plain", "Aynı pin iki butona atanamaz");
                        return;
                    }
                }
            }
            g_cfgPtr->btnVolUpPin = static_cast<uint8_t>(vu);
            g_cfgPtr->btnVolDownPin = static_cast<uint8_t>(vd);
            g_cfgPtr->btnPttPin = static_cast<uint8_t>(pt);
            g_cfgPtr->btnPlayPin = static_cast<uint8_t>(pl);
            g_cfgPtr->btnExtraPin = static_cast<uint8_t>(ex);
            saveConfig(*g_cfgPtr);
            g_pending = {WebActionType::BUTTONS_UPDATED, 0};
            g_web.send(200, "text/plain", "OK");
        });
        g_web.on("/api/hourly", HTTP_POST, []() {
            if (!g_cfgPtr) return;
            if (g_web.hasArg("test")) {
                g_pending = {WebActionType::TRIGGER_HOURLY_TEST, 0};
                g_web.send(200, "text/plain", "OK");
                return;
            }
            JsonDocument d;
            if (deserializeJson(d, g_web.arg("plain"))) {
                g_web.send(400, "text/plain", "Bad JSON");
                return;
            }
            g_cfgPtr->hourlyChimeEnabled = d["en"] | g_cfgPtr->hourlyChimeEnabled;
            g_cfgPtr->hourlyStartHour = static_cast<uint8_t>(d["s"] | g_cfgPtr->hourlyStartHour) % 24;
            g_cfgPtr->hourlyEndHour = static_cast<uint8_t>(d["e"] | g_cfgPtr->hourlyEndHour) % 24;
            saveConfig(*g_cfgPtr);
            g_pending = {WebActionType::CONFIG_UPDATED, 0};
            g_web.send(200, "text/plain", "OK");
        });
        g_web.on("/api/briefing", HTTP_POST, []() {
            g_pending = {WebActionType::TRIGGER_BRIEFING, 0};
            g_web.send(200, "text/plain", "OK");
        });
        g_web.on("/api/ai/ask", HTTP_POST, []() {
            JsonDocument d;
            if (deserializeJson(d, g_web.arg("plain"))) {
                g_web.send(400, "text/plain", "Bad JSON");
                return;
            }
            const char* txt = d["text"] | "";
            if (!txt[0]) {
                g_web.send(400, "text/plain", "Metin boş");
                return;
            }
            if (!aiAskText(txt)) {
                g_web.send(409, "text/plain", "AI şu an meşgul");
                return;
            }
            g_web.send(200, "text/plain", "OK");
        });
        g_web.on("/api/ai/audio", HTTP_POST,
                 []() {
                     if (g_aiUpOverflow) {
                         if (g_aiUpBuf) { free(g_aiUpBuf); g_aiUpBuf = nullptr; }
                         g_aiUpLen = 0;
                         g_web.send(413, "application/json", "{\"ok\":false,\"err\":\"Ses dosyası 512 KB sınırını aştı\"}");
                         return;
                     }
                     if (!g_aiUpBuf || g_aiUpLen < 256U) {
                         if (g_aiUpBuf) { free(g_aiUpBuf); g_aiUpBuf = nullptr; }
                         g_aiUpLen = 0;
                         g_web.send(400, "application/json", "{\"ok\":false,\"err\":\"Geçerli ses verisi yok\"}");
                         return;
                     }
                     uint8_t* buf = g_aiUpBuf;
                     const size_t len = g_aiUpLen;
                     g_aiUpBuf = nullptr;
                     g_aiUpLen = 0;
                     if (!aiAskAudioBuffer(buf, len, g_aiUpMime)) {
                         free(buf);
                         g_web.send(409, "application/json", "{\"ok\":false,\"err\":\"AI şu an meşgul\"}");
                         return;
                     }
                     char resp[96];
                     snprintf(resp, sizeof(resp), "{\"ok\":true,\"bytes\":%u,\"mime\":\"%s\"}",
                              static_cast<unsigned>(len), g_aiUpMime);
                     g_web.send(200, "application/json", resp);
                 },
                 handleAiAudioUpload);
#endif
#if defined(ESP_MUSE_PROTO) || defined(ESP32_A1S_AUDIOKIT)
        auto handleMicTest = []() {
            MicTestResult res{};
            audioRunMicEchoTest(res);
            JsonDocument doc;
            doc["ok"] = res.ok;
            doc["chan"] = res.chan;
            doc["peakL"] = res.peakL;
            doc["peakR"] = res.peakR;
            doc["rmsL"] = res.rmsL;
            doc["rmsR"] = res.rmsR;
            doc["frames"] = res.frames;
            String out;
            serializeJson(doc, out);
            g_web.send(res.ok ? 200 : 500, "application/json", out);
        };
        g_web.on("/api/mictest", HTTP_GET, handleMicTest);
        g_web.on("/api/mictest", HTTP_POST, handleMicTest);
        g_web.on("/api/ai", HTTP_POST, []() {
            if (!g_cfgPtr) {
                g_web.send(500, "text/plain", "No config");
                return;
            }
            JsonDocument doc;
            if (deserializeJson(doc, g_web.arg("plain"))) {
                g_web.send(400, "text/plain", "Bad JSON");
                return;
            }
            g_cfgPtr->aiProvider = static_cast<uint8_t>(doc["prov"] | g_cfgPtr->aiProvider) % 2;
            g_cfgPtr->aiTtsEnabled = doc["tts"] | g_cfgPtr->aiTtsEnabled;
            const char* key = doc["key"] | "";
            if (key[0] != '\0') {
                strlcpy(g_cfgPtr->aiApiKey, key, sizeof(g_cfgPtr->aiApiKey));
            }
            const char* mod = doc["mod"] | "";
            strlcpy(g_cfgPtr->aiModel, mod, sizeof(g_cfgPtr->aiModel));
            const char* voi = doc["voi"] | "";
            strlcpy(g_cfgPtr->aiVoice, voi, sizeof(g_cfgPtr->aiVoice));
            const char* sys = doc["sys"] | "";
            if (sys[0] != '\0') {
                strlcpy(g_cfgPtr->aiSystem, sys, sizeof(g_cfgPtr->aiSystem));
            }
            saveConfig(*g_cfgPtr);
            aiUpdateConfig(*g_cfgPtr);
            g_web.send(200, "text/plain", "OK");
        });
        g_web.on("/api/aitest", HTTP_GET, []() {
            String out;
            String m = g_web.hasArg("m") ? g_web.arg("m") : "";
            uint32_t to = g_web.hasArg("to")
                              ? static_cast<uint32_t>(constrain(g_web.arg("to").toInt(), 5000, 45000))
                              : 25000U;
            String tl = g_web.hasArg("tl") ? g_web.arg("tl") : "none";
            const bool tts = g_web.hasArg("tts") && (g_web.arg("tts").toInt() != 0);
            const bool ok = aiRunSelfTest(out, m.length() ? m.c_str() : nullptr, to, tl.c_str(), tts);
            g_web.send(ok ? 200 : 500, "application/json", out);
        });
#endif
#if HAS_WIFI_OTA
        g_web.on("/api/ota", HTTP_POST,
                 []() {
                     const bool ok = !Update.hasError();
                     g_web.send(ok ? 200 : 500, "text/plain", ok ? "OK" : "FAIL");
                     if (ok) {
                         delay(400);
                         ESP.restart();
                     } else {
                         netPause(false);
                     }
                 },
                 handleOtaUpload);
#endif
        g_routesRegistered = true;
    }
    g_web.begin();
#if HAS_WIFI_OTA
    ArduinoOTA.setHostname(MDNS_HOSTNAME);
    ArduinoOTA.onStart([]() {
        radioStop();
        netPause(true);
        if (g_otaCb) g_otaCb(0, "PlatformIO OTA başlıyor...");
    });
    ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
        if (total == 0) return;
        const uint8_t pct = static_cast<uint8_t>((progress * 100ULL) / total);
        if (pct != g_otaLastPct && (g_otaLastPct == 255 || pct == 100 || pct - g_otaLastPct >= 4)) {
            g_otaLastPct = pct;
            if (g_otaCb) g_otaCb(pct, "PlatformIO OTA yükleniyor...");
        }
    });
    ArduinoOTA.onEnd([]() {
        if (g_otaCb) g_otaCb(100, "Tamamlandı! Yeniden başlıyor...");
    });
    ArduinoOTA.onError([](ota_error_t) {
        netPause(false);
        if (g_otaCb) g_otaCb(0, "ArduinoOTA hatası!");
    });
    ArduinoOTA.begin();
#endif
    g_started = true;
}

void webUiStop() {
    if (!g_started) return;
    g_web.stop();
    MDNS.end();
    g_started = false;
}

void webUiSetActivePage(PageId page) { g_activePage = page; }

void webUiSetRinging(int8_t alarmIdx) { g_ringingAlarm = alarmIdx; }

void webUiLoop() {
    if (g_started) {
        g_web.handleClient();
#if HAS_WIFI_OTA
        ArduinoOTA.handle();
#endif
    }
}

WebAction webUiPollAction() {
    WebAction out = g_pending;
    g_pending = {WebActionType::NONE, 0};
    return out;
}
