#include <DNSServer.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include "storage_portal.h"
#include "config.h"
#include "tr_cities.h"
#include "ui_nextion.h"

namespace {
constexpr char NVS_NS[] = "deskhub";
constexpr char AP_SSID[] = "ESP32-DeskHub";

struct DefaultStationDef {
    const char* name;
    const char* url;
};

constexpr DefaultStationDef DEFAULT_STATIONS[8] = {
    {"JoyTürk",          "http://playerservices.streamtheworld.com/api/livestream-redirect/JOY_TURK_SC"},
    {"Süper FM",         "http://playerservices.streamtheworld.com/api/livestream-redirect/SUPER_FM_SC"},
    {"Metro FM",         "http://playerservices.streamtheworld.com/api/livestream-redirect/METRO_FM_SC"},
    {"JoyTürk Akustik",  "http://playerservices.streamtheworld.com/api/livestream-redirect/JOYTURK_AKUSTIK_SC"},
    {"Virgin Radio TR",  "http://playerservices.streamtheworld.com/api/livestream-redirect/VIRGIN_RADIO_SC"},
    {"Power Love",       "http://listen.powerapp.com.tr/powerlove/mpeg/icecast.audio"},
    {"SomaFM Groove",    "http://ice1.somafm.com/groovesalad-128-mp3"},
    {"Radio Paradise",   "http://stream.radioparadise.com/mp3-128"},
};

String htmlEscape(const char* src) {
    String out;
    for (size_t i = 0; src[i] != '\0'; ++i) {
        char c = src[i];
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else out += c;
    }
    return out;
}

// Portal screen rendered via uiNxDrawPortalScreen() on Nextion

String buildWifiScanJson() {
    const int n = WiFi.scanNetworks(false, false);
    if (n <= 0) {
        WiFi.scanDelete();
        return "[]";
    }
    int order[32];
    const int count = min(n, 32);
    for (int i = 0; i < count; ++i) order[i] = i;
    for (int i = 0; i < count - 1; ++i) {
        for (int j = i + 1; j < count; ++j) {
            if (WiFi.RSSI(order[j]) > WiFi.RSSI(order[i])) {
                const int tmp = order[i];
                order[i] = order[j];
                order[j] = tmp;
            }
        }
    }
    String json = "[";
    String seen[20];
    int added = 0;
    for (int k = 0; k < count && added < 20; ++k) {
        const int idx = order[k];
        String s = WiFi.SSID(idx);
        s.trim();
        if (s.length() == 0) continue;
        bool dup = false;
        for (int p = 0; p < added; ++p) {
            if (seen[p] == s) { dup = true; break; }
        }
        if (dup) continue;
        seen[added] = s;
        if (added > 0) json += ",";
        String esc = s;
        esc.replace("\\", "\\\\");
        esc.replace("\"", "\\\"");
        json += "{\"s\":\"" + esc + "\",\"r\":" + String(WiFi.RSSI(idx)) +
                ",\"e\":" + String(WiFi.encryptionType(idx) != WIFI_AUTH_OPEN ? "true" : "false") + "}";
        ++added;
    }
    json += "]";
    WiFi.scanDelete();
    return json;
}

String buildSetupPage(const DeviceConfig& cfg) {
    const TrCity* matchedCity = findTrCityByName(cfg.city);
    String html = R"rawliteral(<!DOCTYPE html>
<html lang="tr">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32 DeskHub Kurulum</title>
<style>
  *{box-sizing:border-box}
  body{font-family:system-ui,-apple-system,Segoe UI,sans-serif;background:#0c0e13;color:#f5f7fa;margin:0;padding:16px;}
  .card{max-width:460px;margin:0 auto;background:#14171d;border:1px solid #2d333f;border-radius:14px;padding:18px;}
  h1{margin:0 0 4px;font-size:20px;color:#3893ff;}
  p.sub{margin:0 0 14px;font-size:13px;color:#8e95a2;}
  label{display:block;font-size:12px;margin:11px 0 5px;color:#cbd5e1;font-weight:600;}
  .lbl-row{display:flex;justify-content:space-between;align-items:center;margin:10px 0 6px;}
  .lbl-row span{font-size:12px;color:#cbd5e1;font-weight:600;}
  .scan-btn{padding:5px 10px;border-radius:7px;border:1px solid #3893ff;background:transparent;color:#3893ff;font-size:11px;font-weight:700;cursor:pointer;}
  .net-list{border:1px solid #2d333f;border-radius:10px;background:#0c0e13;max-height:190px;overflow-y:auto;padding:6px;display:flex;flex-direction:column;gap:5px;}
  .net{display:flex;align-items:center;justify-content:space-between;padding:8px 10px;border-radius:8px;border:1px solid #1f2430;background:#11151d;font-size:13px;cursor:pointer;color:#f5f7fa;width:100%;text-align:left;}
  .net.sel{border-color:#3893ff;background:rgba(56,147,255,0.16);}
  .net-r{font-size:11px;color:#8e95a2;flex-shrink:0;}
  input,select{width:100%;padding:9px 11px;border-radius:8px;border:1px solid #2d333f;background:#0c0e13;color:#f5f7fa;font-size:13px;}
  .row{display:flex;gap:10px;}
  .row > div{flex:1;}
  details{margin-top:10px;background:#0f131a;border:1px solid #242a36;border-radius:9px;padding:8px 10px;}
  summary{font-size:12px;color:#8e95a2;cursor:pointer;font-weight:600;}
  .note{font-size:11px;color:#8e95a2;margin-top:4px;}
  button.submit{width:100%;margin-top:16px;padding:12px;border:none;border-radius:10px;background:#3893ff;color:#fff;font-size:14px;font-weight:700;cursor:pointer;}
</style>
</head>
<body>
<div class="card">
  <h1>ESP32 DeskHub Kurulum</h1>
  <p class="sub">Listeden Wi-Fi ağınızı seçin, ilinizi belirleyin.)rawliteral";
    if (cfg.wifiCount > 0) {
        html += " (Kayıtlı: ";
        for (uint8_t i = 0; i < cfg.wifiCount; ++i) {
            if (i > 0) html += ", ";
            html += htmlEscape(cfg.savedWifis[i].ssid);
        }
        html += ")";
    }
    html += R"rawliteral(</p>
  <form method="POST" action="/save">
    <div class="lbl-row">
      <span id="scanLbl">Mevcut Wi-Fi Ağları</span>
      <button class="scan-btn" type="button" onclick="scanNets()">&#x21bb; Ağları Yenile</button>
    </div>
    <div class="net-list" id="netList"><div class="note" style="padding:8px;">Ağlar taranıyor...</div></div>

    <label>Seçilen Wi-Fi Ağ Adı (SSID)</label>
    <input id="ssid" name="ssid" required maxlength="32" value=")rawliteral";
    html += htmlEscape(cfg.ssid);
    html += R"rawliteral(">
    <label>Wi-Fi Şifresi</label>
    <input name="pass" type="password" maxlength="64" value=")rawliteral";
    html += htmlEscape(cfg.pass);
    html += R"rawliteral(">
    <label>İl Seçimi (Türkiye — 81 İl)</label>
    <select id="city" name="city" onchange="onCityChange()">)rawliteral";
    for (size_t i = 0; i < 81; ++i) {
        const TrCity& c = TR_CITIES[i];
        const bool sel = matchedCity ? (matchedCity->plate == c.plate) : (c.plate == 34);
        html += "<option value=\"";
        html += htmlEscape(c.name);
        html += "\" data-lat=\"";
        html += String(c.lat, 4);
        html += "\" data-lon=\"";
        html += String(c.lon, 4);
        html += "\"";
        if (sel) html += " selected";
        html += ">";
        if (c.plate < 10) html += "0";
        html += String(c.plate) + " - " + htmlEscape(c.name) + "</option>";
    }
    if (!matchedCity && cfg.city[0] != '\0') {
        html += "<option value=\"" + htmlEscape(cfg.city) + "\" data-lat=\"" + String(cfg.lat, 4) + "\" data-lon=\"" + String(cfg.lon, 4) + "\" selected>" + htmlEscape(cfg.city) + " (Özel)</option>";
    }
    html += R"rawliteral(</select>
    <div class="note">81 ilin tamamı koordinatlarıyla gömülüdür; il seçince otomatik ayarlanır.</div>

    <details>
      <summary>İsteğe bağlı: Manuel Enlem / Boylam (boş bırakılabilir)</summary>
      <div class="row" style="margin-top:6px;">
        <div><label style="margin-top:4px;">Enlem (Lat)</label><input id="lat" name="lat" placeholder="Otomatik"></div>
        <div><label style="margin-top:4px;">Boylam (Lon)</label><input id="lon" name="lon" placeholder="Otomatik"></div>
      </div>
    </details>

    <label>Varsayılan Google Haber Kategorisi</label>
    <select name="topic">
      <option value="0")rawliteral";
    if (cfg.newsTopic == 0) html += " selected";
    html += R"rawliteral(>Gündem</option><option value="1")rawliteral";
    if (cfg.newsTopic == 1) html += " selected";
    html += R"rawliteral(>Teknoloji</option><option value="2")rawliteral";
    if (cfg.newsTopic == 2) html += " selected";
    html += R"rawliteral(>Ekonomi</option><option value="3")rawliteral";
    if (cfg.newsTopic == 3) html += " selected";
    html += R"rawliteral(>Bilim</option><option value="4")rawliteral";
    if (cfg.newsTopic == 4) html += " selected";
    html += R"rawliteral(>Spor</option>
    </select>
    <button class="submit" type="submit">Kaydet ve Yeniden Başlat</button>
  </form>
</div>
<script>
function onCityChange(){
  var sel=document.getElementById('city');
  var opt=sel.options[sel.selectedIndex];
  if(opt&&opt.dataset.lat){
    document.getElementById('lat').placeholder='Otomatik ('+opt.dataset.lat+')';
    document.getElementById('lon').placeholder='Otomatik ('+opt.dataset.lon+')';
  }
}
async function scanNets(){
  var box=document.getElementById('netList');
  var lbl=document.getElementById('scanLbl');
  box.innerHTML='<div class="note" style="padding:8px;">Taranıyor...</div>';
  try{
    var r=await fetch('/api/scan');
    var arr=await r.json();
    lbl.textContent='Mevcut Wi-Fi Ağları ('+arr.length+' ağ)';
    box.innerHTML='';
    if(!arr.length){box.innerHTML='<div class="note" style="padding:8px;">Ağ bulunamadı, Yenile deneyin.</div>';return;}
    var cur=document.getElementById('ssid').value;
    arr.forEach(function(it){
      var b=document.createElement('button');
      b.type='button';
      b.className='net'+(it.s===cur?' sel':'');
      var lock=it.e?'&#128274;':'&#128275;';
      b.innerHTML='<span>'+lock+' '+it.s.replace(/</g,'&lt;')+'</span><span class="net-r">'+it.r+' dBm</span>';
      b.onclick=function(){
        document.getElementById('ssid').value=it.s;
        document.querySelectorAll('.net').forEach(function(x){x.classList.remove('sel');});
        b.classList.add('sel');
      };
      box.appendChild(b);
    });
  }catch(e){
    box.innerHTML='<div class="note" style="padding:8px;">Tarama hatası, SSID elle girebilirsiniz.</div>';
  }
}
onCityChange();
scanNets();
</script>
</body>
</html>)rawliteral";
    return html;
}
} // namespace

void loadDefaultRadioStations(DeviceConfig& cfg) {
    cfg.radioStationCount = 8;
    cfg.radioActiveIdx = 0;
    for (uint8_t i = 0; i < 8; ++i) {
        strlcpy(cfg.radioStations[i].name, DEFAULT_STATIONS[i].name, sizeof(cfg.radioStations[i].name));
        strlcpy(cfg.radioStations[i].url, DEFAULT_STATIONS[i].url, sizeof(cfg.radioStations[i].url));
    }
}

void saveRadioStations(const DeviceConfig& cfg) {
    Preferences prefs;
    prefs.begin(NVS_NS, false);
    const uint8_t cnt = min<uint8_t>(cfg.radioStationCount, static_cast<uint8_t>(MAX_RADIO_STATIONS));
    prefs.putUChar("radCnt", cnt);
    prefs.putUChar("radIdx", (cnt > 0) ? (cfg.radioActiveIdx % cnt) : 0);
    for (uint8_t i = 0; i < cnt; ++i) {
        char kn[8], ku[8];
        snprintf(kn, sizeof(kn), "r%un", i);
        snprintf(ku, sizeof(ku), "r%uu", i);
        prefs.putString(kn, cfg.radioStations[i].name);
        prefs.putString(ku, cfg.radioStations[i].url);
    }
    prefs.end();
}

void loadConfig(DeviceConfig& cfg) {
    Preferences prefs;
    prefs.begin(NVS_NS, true);
    String ssid = prefs.getString("ssid", DEFAULT_WIFI_SSID);
    String pass = prefs.getString("pass", DEFAULT_WIFI_PASS);
    String city = prefs.getString("city", DEFAULT_CITY_NAME);
    cfg.lat = prefs.getFloat("lat", DEFAULT_CITY_LAT);
    cfg.lon = prefs.getFloat("lon", DEFAULT_CITY_LON);
    cfg.newsTopic = prefs.getUChar("topic", 0);
    cfg.clockTheme = prefs.getUChar("theme", static_cast<uint8_t>(ClockTheme::NIXIE));
    cfg.nixieHdFlicker = prefs.getBool("nixieHd", true);
    cfg.weatherStyle = prefs.getUChar("wxSty", 0) % 3;
    cfg.rotation = prefs.getUChar("rot", 1);
    cfg.nightEnabled = prefs.getBool("nightEn", false);
    cfg.lightTheme = prefs.getBool("light", false);
    cfg.autoCycle = prefs.getBool("cyc", false);
    cfg.nightStartHour = prefs.getUChar("nightS", 23);
    cfg.nightEndHour = prefs.getUChar("nightE", 7);
    cfg.buzzerPin = prefs.getUChar("buzz", DEFAULT_BUZZER_PIN);

    cfg.volume = prefs.getUChar("vol", 70);
    if (cfg.volume > 100) cfg.volume = 100;
    cfg.screenBrightness = constrain(prefs.getUChar("scrBri", 100), 10, 100);
    cfg.hourlyChimeEnabled = prefs.getBool("hrEn", false);
    cfg.hourlyStartHour = prefs.getUChar("hrS", 8) % 24;
    cfg.hourlyEndHour = prefs.getUChar("hrE", 22) % 24;
    cfg.btnVolUpPin = prefs.getUChar("btnVU", DEFAULT_BTN_VOL_UP_PIN);
    cfg.btnVolDownPin = prefs.getUChar("btnVD", DEFAULT_BTN_VOL_DOWN_PIN);
    cfg.btnPttPin = prefs.getUChar("btnPtt", DEFAULT_BTN_PTT_PIN);
    cfg.btnPlayPin = prefs.getUChar("btnPlay", DEFAULT_BTN_PLAY_PIN);
    cfg.btnExtraPin = prefs.getUChar("btnExt", DEFAULT_BTN_EXTRA_PIN);

#if !ENABLE_WLED
    cfg.ledEnabled = false;
#else
    cfg.ledEnabled = prefs.getBool("ledEn", true);
#endif
#ifdef CYD_2432S028R
    cfg.ledPin = prefs.getUChar("ledPin", DEFAULT_CYD_LED_PIN);
    cfg.batteryEnabled = prefs.getBool("batEn", true);
    cfg.ldrEnabled = prefs.getBool("ldrEn", true);
#elif defined(ESP32_A1S_AUDIOKIT)
    cfg.ledPin = prefs.getUChar("ledPin", DEFAULT_LED_PIN);
    if (cfg.ledPin != 19 && cfg.ledPin != 13 && cfg.ledPin != 14 && cfg.ledPin != 4) {
        cfg.ledPin = DEFAULT_LED_PIN;
    }
    cfg.batteryEnabled = prefs.getBool("batEn", false);
    cfg.ldrEnabled = prefs.getBool("ldrEn", false);
#elif defined(ESP_MUSE_PROTO)
    cfg.ledPin = prefs.getUChar("ledPin", DEFAULT_LED_PIN);
    if (cfg.ledPin != 22 && cfg.ledPin != 27 && cfg.ledPin != 13) {
        cfg.ledPin = DEFAULT_LED_PIN;
    }
    cfg.batteryEnabled = prefs.getBool("batEn", true);
    cfg.ldrEnabled = prefs.getBool("ldrEn", false);
#else
    cfg.ledPin = prefs.getUChar("ledPin", DEFAULT_LED_PIN);
    cfg.batteryEnabled = prefs.getBool("batEn", false);
    cfg.ldrEnabled = prefs.getBool("ldrEn", false);
#endif
    cfg.ldrAutoNight = prefs.getBool("ldrNight", false);
    cfg.ldrMinBri = constrain(prefs.getUChar("ldrMin", 12), 5, 60);
    cfg.ldrMaxBri = constrain(prefs.getUChar("ldrMax", 100), max<uint8_t>(40, cfg.ldrMinBri + 10), 100);
    cfg.ledCount = constrain(prefs.getUChar("ledCnt", DEFAULT_LED_COUNT), 1, MAX_LED_COUNT);
    cfg.ledSpeed = constrain(prefs.getUChar("ledSpd", DEFAULT_LED_SPEED), 10, 100);
    cfg.ledBrightness = constrain(prefs.getUChar("ledBri", DEFAULT_LED_BRIGHTNESS), 10, 80);
    cfg.ledMode = prefs.getUChar("ledMode", static_cast<uint8_t>(LedMode::AUTO)) % static_cast<uint8_t>(LedMode::COUNT);
    cfg.ledColor = prefs.getUInt("ledCol", 0x3893FF);
    String skipVer = prefs.getString("skipVer", "");
    strlcpy(cfg.skippedUpdateVer, skipVer.c_str(), sizeof(cfg.skippedUpdateVer));

    const uint8_t radCnt = prefs.getUChar("radCnt", 0);
    if (radCnt == 0) {
        loadDefaultRadioStations(cfg);
    } else {
        cfg.radioStationCount = min<uint8_t>(radCnt, static_cast<uint8_t>(MAX_RADIO_STATIONS));
        cfg.radioActiveIdx = prefs.getUChar("radIdx", 0) % cfg.radioStationCount;
        for (uint8_t i = 0; i < cfg.radioStationCount; ++i) {
            char kn[8], ku[8];
            snprintf(kn, sizeof(kn), "r%un", i);
            snprintf(ku, sizeof(ku), "r%uu", i);
            String rn = prefs.getString(kn, "Radyo");
            String ru = prefs.getString(ku, "");
            strlcpy(cfg.radioStations[i].name, rn.c_str(), sizeof(cfg.radioStations[i].name));
            strlcpy(cfg.radioStations[i].url, ru.c_str(), sizeof(cfg.radioStations[i].url));
        }
    }

    const uint8_t defH[3] = {7, 9, 18};
    const uint8_t defM[3] = {30, 0, 45};
    const bool defEn[3] = {false, false, false};
    const uint8_t defRep[3] = {1, 2, 0};
    const char* const defLbl[3] = {"Hafta İçi", "Hafta Sonu", "Mola / İlaç"};

    for (int i = 0; i < 3; ++i) {
        char kh[8], km[8], ke[8], kr[8], kl[8], ks[8], ki[8], kf[8], kb[8];
        snprintf(kh, sizeof(kh), "a%dh", i);
        snprintf(km, sizeof(km), "a%dm", i);
        snprintf(ke, sizeof(ke), "a%de", i);
        snprintf(kr, sizeof(kr), "a%dr", i);
        snprintf(kl, sizeof(kl), "a%dl", i);
        snprintf(ks, sizeof(ks), "a%ds", i);
        snprintf(ki, sizeof(ki), "a%di", i);
        snprintf(kf, sizeof(kf), "a%df", i);
        snprintf(kb, sizeof(kb), "a%db", i);
        cfg.alarms[i].hour = prefs.getUChar(kh, defH[i]) % 24;
        cfg.alarms[i].minute = prefs.getUChar(km, defM[i]) % 60;
        cfg.alarms[i].enabled = prefs.getBool(ke, defEn[i]);
        cfg.alarms[i].repeatMode = prefs.getUChar(kr, defRep[i]) % 3;
        String lbl = prefs.getString(kl, defLbl[i]);
        strlcpy(cfg.alarms[i].label, lbl.c_str(), sizeof(cfg.alarms[i].label));
        cfg.alarms[i].soundMode = prefs.getUChar(ks, 0) % 2;
        cfg.alarms[i].radioStationIdx = prefs.getUChar(ki, 0) % MAX_RADIO_STATIONS;
        cfg.alarms[i].fadeIn = prefs.getBool(kf, true);
        cfg.alarms[i].briefingOnStop = prefs.getBool(kb, true);
    }

    const char* const defCity[4] = {"İstanbul", "Londra", "New York", "Tokyo"};
    const int16_t defOff[4] = {180, 0, -300, 540};
    for (int i = 0; i < 4; ++i) {
        char kn[8], ko[8];
        snprintf(kn, sizeof(kn), "w%dn", i);
        snprintf(ko, sizeof(ko), "w%do", i);
        String wn = prefs.getString(kn, defCity[i]);
        strlcpy(cfg.worldCities[i].name, wn.c_str(), sizeof(cfg.worldCities[i].name));
        cfg.worldCities[i].utcOffsetMin = prefs.getShort(ko, defOff[i]);
    }
    cfg.aiProvider = prefs.getUChar("aiProv", 0) % 2;
    String aiKey = prefs.getString("aiKey", "");
    String aiMod = prefs.getString("aiMod", "");
    String aiVoi = prefs.getString("aiVoi", "");
    String aiSys = prefs.getString("aiSys", "Kısa, net ve samimi Türkçe cevap ver. Cevap en fazla 3-4 cümle olsun.");
    cfg.aiTtsEnabled = prefs.getBool("aiTts", true);
    strlcpy(cfg.aiApiKey, aiKey.c_str(), sizeof(cfg.aiApiKey));
    strlcpy(cfg.aiModel, aiMod.c_str(), sizeof(cfg.aiModel));
    strlcpy(cfg.aiVoice, aiVoi.c_str(), sizeof(cfg.aiVoice));
    strlcpy(cfg.aiSystem, aiSys.c_str(), sizeof(cfg.aiSystem));

    strlcpy(cfg.ssid, ssid.c_str(), sizeof(cfg.ssid));
    strlcpy(cfg.pass, pass.c_str(), sizeof(cfg.pass));

    const uint8_t wfCnt = prefs.getUChar("wfCnt", 0);
    cfg.wifiCount = min<uint8_t>(wfCnt, static_cast<uint8_t>(MAX_SAVED_WIFIS));
    for (uint8_t i = 0; i < cfg.wifiCount; ++i) {
        char ks[8], kp[8];
        snprintf(ks, sizeof(ks), "wf%us", i);
        snprintf(kp, sizeof(kp), "wf%up", i);
        String ws = prefs.getString(ks, "");
        String wp = prefs.getString(kp, "");
        strlcpy(cfg.savedWifis[i].ssid, ws.c_str(), sizeof(cfg.savedWifis[i].ssid));
        strlcpy(cfg.savedWifis[i].pass, wp.c_str(), sizeof(cfg.savedWifis[i].pass));
    }
    prefs.end();
    if (cfg.wifiCount == 0 && cfg.ssid[0] != '\0' && strcmp(cfg.ssid, "WIFI_ADINIZ") != 0) {
        strlcpy(cfg.savedWifis[0].ssid, cfg.ssid, sizeof(cfg.savedWifis[0].ssid));
        strlcpy(cfg.savedWifis[0].pass, cfg.pass, sizeof(cfg.savedWifis[0].pass));
        cfg.wifiCount = 1;
    }
    strlcpy(cfg.city, city.c_str(), sizeof(cfg.city));
    if (cfg.newsTopic >= static_cast<uint8_t>(NewsTopic::COUNT)) cfg.newsTopic = 0;
    if (cfg.clockTheme >= static_cast<uint8_t>(ClockTheme::COUNT)) cfg.clockTheme = 0;
    if (cfg.rotation != 1 && cfg.rotation != 3) cfg.rotation = 1;
    cfg.nightStartHour %= 24;
    cfg.nightEndHour %= 24;

    if (radCnt == 0) {
        saveRadioStations(cfg);
    }
}

void saveConfig(const DeviceConfig& cfg) {
    Preferences prefs;
    prefs.begin(NVS_NS, false);
    prefs.putString("ssid", cfg.ssid);
    prefs.putString("pass", cfg.pass);
    prefs.putString("city", cfg.city);
    prefs.putFloat("lat", cfg.lat);
    prefs.putFloat("lon", cfg.lon);
    prefs.putUChar("topic", cfg.newsTopic);
    prefs.putUChar("theme", cfg.clockTheme);
    prefs.putBool("nixieHd", cfg.nixieHdFlicker);
    prefs.putUChar("wxSty", cfg.weatherStyle % 3);
    prefs.putUChar("rot", cfg.rotation);
    prefs.putBool("nightEn", cfg.nightEnabled);
    prefs.putBool("light", cfg.lightTheme);
    prefs.putBool("cyc", cfg.autoCycle);
    prefs.putUChar("nightS", cfg.nightStartHour);
    prefs.putUChar("nightE", cfg.nightEndHour);
    prefs.putUChar("buzz", cfg.buzzerPin);
    prefs.putUChar("vol", cfg.volume);
    prefs.putUChar("scrBri", constrain(cfg.screenBrightness, 10, 100));
    prefs.putBool("hrEn", cfg.hourlyChimeEnabled);
    prefs.putUChar("hrS", cfg.hourlyStartHour % 24);
    prefs.putUChar("hrE", cfg.hourlyEndHour % 24);
    prefs.putUChar("btnVU", cfg.btnVolUpPin);
    prefs.putUChar("btnVD", cfg.btnVolDownPin);
    prefs.putUChar("btnPtt", cfg.btnPttPin);
    prefs.putUChar("btnPlay", cfg.btnPlayPin);
    prefs.putUChar("btnExt", cfg.btnExtraPin);
    const uint8_t wCnt = min<uint8_t>(cfg.wifiCount, static_cast<uint8_t>(MAX_SAVED_WIFIS));
    prefs.putUChar("wfCnt", wCnt);
    for (uint8_t i = 0; i < wCnt; ++i) {
        char ks[8], kp[8];
        snprintf(ks, sizeof(ks), "wf%us", i);
        snprintf(kp, sizeof(kp), "wf%up", i);
        prefs.putString(ks, cfg.savedWifis[i].ssid);
        prefs.putString(kp, cfg.savedWifis[i].pass);
    }
    prefs.putBool("ledEn", cfg.ledEnabled);
    prefs.putUChar("ledPin", cfg.ledPin);
    prefs.putUChar("ledCnt", constrain(cfg.ledCount, 1, MAX_LED_COUNT));
    prefs.putUChar("ledSpd", constrain(cfg.ledSpeed, 10, 100));
    prefs.putUChar("ledBri", constrain(cfg.ledBrightness, 10, 80));
    prefs.putUChar("ledMode", cfg.ledMode);
    prefs.putUInt("ledCol", cfg.ledColor);
    prefs.putBool("batEn", cfg.batteryEnabled);
    prefs.putBool("ldrEn", cfg.ldrEnabled);
    prefs.putBool("ldrNight", cfg.ldrAutoNight);
    prefs.putUChar("ldrMin", constrain(cfg.ldrMinBri, 5, 60));
    prefs.putUChar("ldrMax", constrain(cfg.ldrMaxBri, 40, 100));
    prefs.putString("skipVer", cfg.skippedUpdateVer);

    for (int i = 0; i < 3; ++i) {
        char kh[8], km[8], ke[8], kr[8], kl[8], ks[8], ki[8], kf[8], kb[8];
        snprintf(kh, sizeof(kh), "a%dh", i);
        snprintf(km, sizeof(km), "a%dm", i);
        snprintf(ke, sizeof(ke), "a%de", i);
        snprintf(kr, sizeof(kr), "a%dr", i);
        snprintf(kl, sizeof(kl), "a%dl", i);
        snprintf(ks, sizeof(ks), "a%ds", i);
        snprintf(ki, sizeof(ki), "a%di", i);
        snprintf(kf, sizeof(kf), "a%df", i);
        snprintf(kb, sizeof(kb), "a%db", i);
        prefs.putUChar(kh, cfg.alarms[i].hour);
        prefs.putUChar(km, cfg.alarms[i].minute);
        prefs.putBool(ke, cfg.alarms[i].enabled);
        prefs.putUChar(kr, cfg.alarms[i].repeatMode);
        prefs.putString(kl, cfg.alarms[i].label);
        prefs.putUChar(ks, cfg.alarms[i].soundMode % 2);
        prefs.putUChar(ki, cfg.alarms[i].radioStationIdx % MAX_RADIO_STATIONS);
        prefs.putBool(kf, cfg.alarms[i].fadeIn);
        prefs.putBool(kb, cfg.alarms[i].briefingOnStop);
    }

    for (int i = 0; i < 4; ++i) {
        char kn[8], ko[8];
        snprintf(kn, sizeof(kn), "w%dn", i);
        snprintf(ko, sizeof(ko), "w%do", i);
        prefs.putString(kn, cfg.worldCities[i].name);
        prefs.putShort(ko, cfg.worldCities[i].utcOffsetMin);
    }
    prefs.putUChar("aiProv", cfg.aiProvider % 2);
    prefs.putString("aiKey", cfg.aiApiKey);
    prefs.putString("aiMod", cfg.aiModel);
    prefs.putString("aiVoi", cfg.aiVoice);
    prefs.putString("aiSys", cfg.aiSystem);
    prefs.putBool("aiTts", cfg.aiTtsEnabled);
    prefs.end();
}

bool needsSetup(const DeviceConfig& cfg) {
    if (cfg.wifiCount > 0 && cfg.savedWifis[0].ssid[0] != '\0') return false;
    return (cfg.ssid[0] == '\0') || (strcmp(cfg.ssid, "WIFI_ADINIZ") == 0);
}

bool upsertSavedWifi(DeviceConfig& cfg, const char* ssid, const char* pass, bool makePrimary) {
    if (!ssid) return false;
    String s(ssid);
    s.trim();
    if (s.length() == 0 || s == "WIFI_ADINIZ") return false;
    String p = pass ? String(pass) : String("");

    int8_t found = -1;
    for (uint8_t i = 0; i < cfg.wifiCount && i < MAX_SAVED_WIFIS; ++i) {
        if (s == cfg.savedWifis[i].ssid) {
            found = static_cast<int8_t>(i);
            break;
        }
    }

    if (found >= 0) {
        strlcpy(cfg.savedWifis[found].pass, p.c_str(), sizeof(cfg.savedWifis[found].pass));
        if (makePrimary && found > 0) {
            WifiCred moved = cfg.savedWifis[found];
            for (int i = found; i > 0; --i) {
                cfg.savedWifis[i] = cfg.savedWifis[i - 1];
            }
            cfg.savedWifis[0] = moved;
        }
    } else if (makePrimary) {
        const uint8_t lim = min<uint8_t>(cfg.wifiCount, static_cast<uint8_t>(MAX_SAVED_WIFIS - 1));
        for (int i = static_cast<int>(lim); i > 0; --i) {
            cfg.savedWifis[i] = cfg.savedWifis[i - 1];
        }
        strlcpy(cfg.savedWifis[0].ssid, s.c_str(), sizeof(cfg.savedWifis[0].ssid));
        strlcpy(cfg.savedWifis[0].pass, p.c_str(), sizeof(cfg.savedWifis[0].pass));
        if (cfg.wifiCount < MAX_SAVED_WIFIS) ++cfg.wifiCount;
    } else {
        const uint8_t dst = (cfg.wifiCount < MAX_SAVED_WIFIS)
                                ? cfg.wifiCount++
                                : static_cast<uint8_t>(MAX_SAVED_WIFIS - 1);
        strlcpy(cfg.savedWifis[dst].ssid, s.c_str(), sizeof(cfg.savedWifis[dst].ssid));
        strlcpy(cfg.savedWifis[dst].pass, p.c_str(), sizeof(cfg.savedWifis[dst].pass));
    }

    if (makePrimary || cfg.wifiCount == 1) {
        strlcpy(cfg.ssid, cfg.savedWifis[0].ssid, sizeof(cfg.ssid));
        strlcpy(cfg.pass, cfg.savedWifis[0].pass, sizeof(cfg.pass));
    }
    return true;
}

bool removeSavedWifi(DeviceConfig& cfg, uint8_t idx) {
    if (idx >= cfg.wifiCount) return false;
    for (uint8_t i = idx; i + 1 < cfg.wifiCount; ++i) {
        cfg.savedWifis[i] = cfg.savedWifis[i + 1];
    }
    --cfg.wifiCount;
    memset(&cfg.savedWifis[cfg.wifiCount], 0, sizeof(WifiCred));
    if (cfg.wifiCount > 0) {
        strlcpy(cfg.ssid, cfg.savedWifis[0].ssid, sizeof(cfg.ssid));
        strlcpy(cfg.pass, cfg.savedWifis[0].pass, sizeof(cfg.pass));
    } else {
        cfg.ssid[0] = '\0';
        cfg.pass[0] = '\0';
    }
    return true;
}

void runSetupPortal(DeviceConfig& cfg) {
    WiFi.disconnect(true, true);
    delay(100);
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(AP_SSID);
    delay(150);

    IPAddress ip = WiFi.softAPIP();
    char ipBuf[20];
    snprintf(ipBuf, sizeof(ipBuf), "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
    uiNxDrawPortalScreen(AP_SSID, ipBuf);

    DNSServer dns;
    dns.start(53, "*", ip);

    WebServer server(80);
    bool saved = false;

    server.on("/", HTTP_GET, [&]() {
        server.send(200, "text/html; charset=utf-8", buildSetupPage(cfg));
    });

    server.on("/api/scan", HTTP_GET, [&]() {
        server.send(200, "application/json; charset=utf-8", buildWifiScanJson());
    });

    server.on("/save", HTTP_POST, [&]() {
        String s = server.arg("ssid");
        String p = server.arg("pass");
        String c = server.arg("city");
        String latStr = server.arg("lat");
        String lonStr = server.arg("lon");
        latStr.trim();
        lonStr.trim();
        float la = latStr.toFloat();
        float lo = lonStr.toFloat();
        int tp   = server.arg("topic").toInt();

        s.trim();
        c.trim();
        if (upsertSavedWifi(cfg, s.c_str(), p.c_str(), true)) {
            if (c.length() > 0) strlcpy(cfg.city, c.c_str(), sizeof(cfg.city));
            if (latStr.length() > 0 && lonStr.length() > 0 && (la != 0.0f || lo != 0.0f)) {
                cfg.lat = la;
                cfg.lon = lo;
            } else {
                resolveTrCityCoords(cfg.city, cfg.lat, cfg.lon);
            }
            if (tp >= 0 && tp < static_cast<int>(NewsTopic::COUNT)) {
                cfg.newsTopic = static_cast<uint8_t>(tp);
            }
            saveConfig(cfg);
            saved = true;
            server.send(200, "text/html; charset=utf-8",
                        "<html><body style='background:#0c0e13;color:#2dd264;font-family:sans-serif;text-align:center;padding:40px;'>"
                        "<h2>Ayarlar kaydedildi!</h2><p style='color:#f5f7fa;'>Cihaz yeniden başlatılıyor...</p></body></html>");
        } else {
            server.send(400, "text/plain; charset=utf-8", "SSID boş olamaz.");
        }
    });

    server.onNotFound([&]() {
        server.sendHeader("Location", String("http://") + ipBuf + "/", true);
        server.send(302, "text/plain", "");
    });

    server.begin();
    while (!saved) {
        dns.processNextRequest();
        server.handleClient();
        delay(5);
    }

    delay(1200);
    server.stop();
    dns.stop();
    WiFi.softAPdisconnect(true);
    ESP.restart();
}
