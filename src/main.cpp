#include "a1s_codec.h"
#include "ai_assistant.h"
#include "audio_radio.h"
#include "battery.h"
#include "config.h"
#include "ext_buttons.h"
#include "led_strip.h"
#include "light_sensor.h"
#include "net_services.h"
#include "nextion_display.h"
#include "storage_portal.h"
#include "types.h"
#include "ui_nextion.h"
#include "ui_pomodoro.h"
#include "web_ui.h"
#include <Arduino.h>
#include <WiFi.h>
#include <time.h>

namespace {

DeviceConfig g_cfg{};
WeatherData g_wx{};
NewsData g_news{};
MarketData g_mk{};
PomodoroState g_pomo{};
RadioState g_radio{};
FirmwareUpdateInfo g_upd{};
AiState g_ai{};

PageId g_page = PageId::CLOCK;
int8_t g_alarmEditIdx = -1;
int8_t g_wxDetailDay = -1;
uint8_t g_newsIdx = 0;
uint32_t g_newsCycleMs = 0;
uint32_t g_lastUiPollMs = 0;
uint32_t g_lastWxMs = 0;
uint32_t g_lastNewsMs = 0;
uint32_t g_lastMkMs = 0;
uint32_t g_lastRadioUpdatedMs = 0;
uint32_t g_lastAiUpdatedMs = 0;
uint32_t g_lastUpdMs = 0;
uint32_t g_lastChimeMs = 0;
uint32_t g_lastHpPollMs = 0;
int g_lastWorldMin = -1;
int g_lastNightMin = -1;
int g_lastTopBarMin = -1;
bool g_lastFetching = false;
bool g_dirty = true;
bool g_webStarted = false;
bool g_draggingSlider = false;
bool g_updatePromptOpen = false;
bool g_updatePromptAutoShown = false;
uint32_t g_autoCycleLastMs = 0;
uint8_t g_marketFocusRow = 0;
uint32_t g_marketFocusMs = 0;
uint8_t g_radioSelIdx = 0;
int16_t g_aiScrollLine = 0;

// Alarm ringing & snooze state
int8_t g_ringingIdx = -1;
int g_lastAlarmCheckMin = -1;
int8_t g_snoozeIdx = -1;
uint32_t g_snoozeUntilMs = 0;
uint32_t g_lastRingFlashMs = 0;
bool g_ringInvert = false;
uint32_t g_alarmStartMs = 0;
uint8_t g_alarmSavedVol = 70;
uint8_t g_alarmLastRampVol = 0;

// Hourly chime & deferred volume save state
int g_lastHourlyKey = -1;
bool g_hourlyResumeRadio = false;
uint8_t g_hourlyRadioIdx = 0;
uint8_t g_hourlyResumeSource = 0;
uint32_t g_lastSeenAiJobMs = 0;
uint32_t g_volSaveAtMs = 0;
bool g_volSavePending = false;
uint32_t g_volBannerClearAtMs = 0;

// Touch & physical PTT tracking
bool g_touchPttRecording = false;
bool g_extPttRecording = false;
uint32_t g_touchPttDownAtMs = 0;
bool g_touchPttToggleMode = false;
uint32_t g_extPttDownAtMs = 0;
bool g_extPttToggleMode = false;
uint32_t g_ringPttDownMs = 0;
bool g_ringPttConsumed = false;
bool g_globalPttActive = false;
PageId g_globalPttReturnPage = PageId::CLOCK;
bool g_globalPttResumeRadio = false;
uint8_t g_globalPttRadioIdx = 0;
uint8_t g_globalPttResumeSource = 0;
bool g_globalPttActionChangedPage = false;
bool g_globalPttActionChangedRadio = false;
uint32_t g_globalPttReturnAtMs = 0;

// Night mode wake override
uint32_t g_nightWakeUntilMs = 0;

constexpr uint8_t NX_CLOCK_THEMES[5] = { 0, 1, 2, 5, 6 };
constexpr PageId NX_SWIPE_PAGES[7] = {
    PageId::CLOCK, PageId::WEATHER, PageId::MARKET, PageId::WORLD,
    PageId::ALARM, PageId::NEWS, PageId::MUSIC
};

uint8_t normalizeNxTheme(uint8_t t) {
    for (uint8_t i = 0; i < 5; ++i) {
        if (NX_CLOCK_THEMES[i] == t) return t;
    }
    return 1; // Default 4-tube Nixie
}

uint8_t nextNxClockTheme(uint8_t t) {
    for (uint8_t i = 0; i < 5; ++i) {
        if (NX_CLOCK_THEMES[i] == t) return NX_CLOCK_THEMES[(i + 1) % 5];
    }
    return NX_CLOCK_THEMES[0];
}

int8_t swipePageIndex(PageId p) {
    for (int8_t i = 0; i < 7; ++i) {
        if (NX_SWIPE_PAGES[i] == p) return i;
    }
    return 0;
}

void showSplash(const char* subText) {
    uiNxSplashStatus(subText);
}

void connectWifiWithUi() {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);

    struct WifiCand {
        uint8_t idx;
        bool visible;
        int32_t rssi;
    };
    const uint8_t wCnt = min<uint8_t>(g_cfg.wifiCount, static_cast<uint8_t>(MAX_SAVED_WIFIS));
    WifiCand cands[MAX_SAVED_WIFIS]{};
    uint8_t candN = 0;

    if (wCnt > 0) {
        showSplash("Kayıtlı Wi-Fi ağları taranıyor...");
        const int scanN = WiFi.scanNetworks(false, false);
        for (uint8_t i = 0; i < wCnt; ++i) {
            int32_t bestRssi = -999;
            bool vis = false;
            for (int k = 0; k < scanN; ++k) {
                if (WiFi.SSID(k) == g_cfg.savedWifis[i].ssid) {
                    const int32_t r = WiFi.RSSI(k);
                    if (!vis || r > bestRssi) bestRssi = r;
                    vis = true;
                }
            }
            cands[candN++] = {i, vis, bestRssi};
        }
        WiFi.scanDelete();

        for (uint8_t i = 0; i < candN; ++i) {
            for (uint8_t j = i + 1; j < candN; ++j) {
                const bool swapIt = (cands[j].visible && !cands[i].visible) ||
                                    (cands[j].visible == cands[i].visible && cands[j].rssi > cands[i].rssi);
                if (swapIt) {
                    const WifiCand tmp = cands[i];
                    cands[i] = cands[j];
                    cands[j] = tmp;
                }
            }
        }
    }

    auto checkBootPortal = [&]() {
        const NextionTouchEvent tev = nxTouchPoll();
        const bool pttHeld = (digitalRead(DEFAULT_BTN_PTT_PIN) == LOW);
        if (tev.isDown || pttHeld) {
            delay(350);
            const NextionTouchEvent tev2 = nxTouchPoll();
            if (tev2.isDown || tev.isDown || (digitalRead(DEFAULT_BTN_PTT_PIN) == LOW)) {
                runSetupPortal(g_cfg);
            }
        }
    };

    int8_t connectedCandIdx = -1;
    const uint8_t attempts = (candN > 0) ? candN : 1;
    for (uint8_t a = 0; a < attempts && WiFi.status() != WL_CONNECTED; ++a) {
        const char* trySsid = (candN > 0) ? g_cfg.savedWifis[cands[a].idx].ssid : g_cfg.ssid;
        const char* tryPass = (candN > 0) ? g_cfg.savedWifis[cands[a].idx].pass : g_cfg.pass;
        if (!trySsid[0]) continue;

        showSplash((String("Wi-Fi bağlanıyor: ") + trySsid).c_str());
        WiFi.disconnect(false);
        delay(40);
        WiFi.begin(trySsid, tryPass);

        const uint32_t waitMs = (candN > 0 && !cands[a].visible) ? 4500UL : 8000UL;
        const uint32_t startMs = millis();
        while (WiFi.status() != WL_CONNECTED && (millis() - startMs) < waitMs) {
            checkBootPortal();
            delay(100);
        }
        if (WiFi.status() == WL_CONNECTED && candN > 0) {
            connectedCandIdx = static_cast<int8_t>(cands[a].idx);
        }
    }

    if (WiFi.status() == WL_CONNECTED) {
        if (connectedCandIdx >= 0 && connectedCandIdx < wCnt) {
            strlcpy(g_cfg.ssid, g_cfg.savedWifis[connectedCandIdx].ssid, sizeof(g_cfg.ssid));
            strlcpy(g_cfg.pass, g_cfg.savedWifis[connectedCandIdx].pass, sizeof(g_cfg.pass));
        }
        showSplash((String("deskhub.local • ") + WiFi.localIP().toString()).c_str());
        delay(750);
    } else {
        char detail[64];
        if (wCnt > 1) {
            snprintf(detail, sizeof(detail), "%u kayıtlı ağ denendi, bağlantı yok", static_cast<unsigned>(wCnt));
        } else if (g_cfg.ssid[0] != '\0' && strcmp(g_cfg.ssid, "WIFI_ADINIZ") != 0) {
            snprintf(detail, sizeof(detail), "Ağ: %.24s erişilemedi", g_cfg.ssid);
        } else {
            strlcpy(detail, "Kayıtlı Wi-Fi ağı bulunamadı", sizeof(detail));
        }

        // Wait briefly for any held boot press/touch release so portal isn't entered by mistake
        const uint32_t relWaitStart = millis();
        while ((millis() - relWaitStart) < 400UL) {
            const NextionTouchEvent relEv = nxTouchPoll();
            const bool pttDown = (digitalRead(DEFAULT_BTN_PTT_PIN) == LOW);
            if (!relEv.isDown && !pttDown) break;
            delay(20);
        }

        constexpr uint8_t WARN_SECS = 15;
        uint8_t prevSecs = WARN_SECS;
        uiNxDrawWifiWarnScreen(detail, WARN_SECS, WARN_SECS, true);
        const uint32_t warnStartMs = millis();
        while ((millis() - warnStartMs) < (static_cast<uint32_t>(WARN_SECS) * 1000UL)) {
            if (WiFi.status() == WL_CONNECTED) {
                showSplash((String("deskhub.local • ") + WiFi.localIP().toString()).c_str());
                delay(700);
                return;
            }
            const uint32_t elapsed = millis() - warnStartMs;
            const uint8_t remSecs = static_cast<uint8_t>(
                constrain(static_cast<int32_t>(WARN_SECS) - static_cast<int32_t>(elapsed / 1000UL), 0, static_cast<int32_t>(WARN_SECS)));
            if (remSecs != prevSecs) {
                prevSecs = remSecs;
                uiNxDrawWifiWarnScreen(detail, remSecs, WARN_SECS, false);
            }
            const NextionTouchEvent tev = nxTouchPoll();
            const ExtButtonEvents eb = extButtonsPoll(millis());
            if (tev.isDown || eb.pttPressedEdge) {
                delay(180);
                runSetupPortal(g_cfg);
                return;
            }
            delay(40);
        }
        uiNxDrawWifiWarnScreen(detail, 0, WARN_SECS, false);
        delay(120);
    }
}

void onOtaProgress(uint8_t pct, const char* msg) {
    radioStop();
    uiNxDrawOtaScreen(pct, msg);
    ledShowOtaProgress(pct);
}

void enterPage(PageId nextPage) {
    if (g_page == PageId::AI_CHAT && nextPage != PageId::AI_CHAT) {
        if (g_touchPttRecording || g_extPttRecording || aiGetStatus() == AiStatus::RECORDING) {
            aiStopRecording(false);
        }
        g_touchPttRecording = false;
        g_extPttRecording = false;
        g_touchPttToggleMode = false;
        g_extPttToggleMode = false;
    }

    g_volBannerClearAtMs = 0;
    g_page = nextPage;
    g_alarmEditIdx = -1;
    g_wxDetailDay = -1;
    g_draggingSlider = false;
    g_autoCycleLastMs = millis();
    g_dirty = true;
    webUiSetActivePage(g_page);
    ldrTick(millis(), g_cfg, g_page == PageId::NIGHT);

    if (g_page == PageId::CLOCK) {
        uiNxClockEnter(g_cfg, g_wx);
        g_dirty = false;
    } else if (g_page == PageId::NEWS) {
        g_newsCycleMs = millis();
    } else if (g_page == PageId::WORLD) {
        g_lastWorldMin = -1;
    } else if (g_page == PageId::NIGHT) {
        g_lastNightMin = -1;
    } else if (g_page == PageId::MARKET) {
        g_lastTopBarMin = -1;
        g_marketFocusRow = 0;
        g_marketFocusMs = millis();
    } else if (g_page == PageId::WEATHER) {
        g_lastTopBarMin = -1;
    } else if (g_page == PageId::MUSIC) {
        radioCopyState(g_radio);
        g_radioSelIdx = g_cfg.radioActiveIdx;
    } else if (g_page == PageId::AI_CHAT) {
        radioStop();
        g_aiScrollLine = 0;
        g_touchPttRecording = false;
        g_touchPttToggleMode = false;
        aiCopyState(g_ai);
    }
}

void stepNews(int delta, uint32_t now) {
    if (!g_news.valid || g_news.count == 0) return;
    int next = (static_cast<int>(g_newsIdx) + delta) % static_cast<int>(g_news.count);
    if (next < 0) next += g_news.count;
    g_newsIdx = static_cast<uint8_t>(next);
    g_newsCycleMs = now;
    g_dirty = true;
}

bool alarmMatchesDay(uint8_t repeatMode, int wday) {
    if (repeatMode == 1) return wday >= 1 && wday <= 5;
    if (repeatMode == 2) return wday == 0 || wday == 6;
    return true;
}

void adjustVolumeBySteps(int8_t steps, uint32_t now) {
    if (steps == 0) return;
    const int vol = constrain(static_cast<int>(g_cfg.volume) + static_cast<int>(steps) * 5, 0, 100);
    g_cfg.volume = static_cast<uint8_t>(vol);
    g_radio.volume = g_cfg.volume;
    radioSetVolume(g_cfg.volume);
    g_volSavePending = true;
    g_volSaveAtMs = now + 2000UL;
    if (g_page == PageId::MUSIC) {
        uiNxMusicDrawVolume(g_cfg.volume);
    } else if (g_ringingIdx < 0 && !g_updatePromptOpen) {
        uiNxDrawVolumeBanner(g_cfg.volume);
        g_volBannerClearAtMs = now + 1500UL;
    }
}

void showQuickBanner(const char* txt, uint16_t col, uint32_t now) {
    if (g_page == PageId::MUSIC) {
        g_dirty = true;
    } else if (g_ringingIdx < 0 && !g_updatePromptOpen && g_page != PageId::NIGHT) {
        uiNxDrawStatusBanner(txt, col);
        g_volBannerClearAtMs = now + 2000UL;
    }
}

void triggerMorningBriefing(bool switchToAiPage) {
    struct tm ti{};
    const bool hasTime = getLocalTime(&ti, 2);

    String prompt = "Kullanici az once alarmi kapatti (veya gunluk brifing istedi). Canli cihaz verilerini kullanarak samimi ve enerjik bir Turkce karsilama + gunluk brifing hazirla:\n";
    String fallback;

    if (hasTime) {
        char tline[64];
        const char* greet = (ti.tm_hour < 11) ? "Günaydın!" : ((ti.tm_hour < 18) ? "İyi günler!" : "İyi akşamlar!");
        snprintf(tline, sizeof(tline), "%s Saat %02d:%02d, %s.", greet, ti.tm_hour, ti.tm_min, g_cfg.city);
        prompt += String("Saat/Sehir: ") + tline + "\n";
        fallback += String(tline) + " ";
    } else {
        fallback += String("Merhaba! ") + g_cfg.city + " için günlük brifing: ";
    }

    if (g_wx.valid) {
        char wline[96];
        snprintf(wline, sizeof(wline), "Hava %.0f derece (en yüksek %.0f, en düşük %.0f derece, nem %%%d).",
                 g_wx.tempC, g_wx.daily[0].tempMax, g_wx.daily[0].tempMin, g_wx.humidity);
        prompt += String("Hava: ") + wline + "\n";
        fallback += String(wline) + " ";
    }

    if (g_mk.valid) {
        char mline[96];
        snprintf(mline, sizeof(mline), "Dolar %.2f, Euro %.2f lira, Gram Altın %.0f lira.",
                 g_mk.usdTry, g_mk.eurTry, g_mk.gramAltinTry);
        prompt += String("Piyasa: ") + mline + "\n";
        fallback += String(mline) + " ";
    }

    if (g_news.valid && g_news.count > 0) {
        prompt += "Haber basliklari: ";
        const uint8_t lim = min<uint8_t>(3, g_news.count);
        for (uint8_t i = 0; i < lim; ++i) {
            if (i > 0) prompt += " | ";
            prompt += g_news.items[i].title;
        }
        prompt += "\n";
        fallback += "Gündemden başlıklar: ";
        fallback += g_news.items[0].title;
        fallback += ".";
    }

    if (switchToAiPage && g_page != PageId::AI_CHAT) {
        enterPage(PageId::AI_CHAT);
    }
    aiTriggerBriefing(prompt.c_str(), fallback.c_str(), 70);
}

void buildAlarmSoundSub(const AlarmItem& a, uint8_t volPct, char* out, size_t outSz) {
    if (a.soundMode == 1 && g_cfg.radioStationCount > 0) {
        const char* nm = g_cfg.radioStations[a.radioStationIdx % g_cfg.radioStationCount].name;
        snprintf(out, outSz, "Radyo: %.18s (%%%u)", nm, static_cast<unsigned>(volPct));
    } else {
        snprintf(out, outSz, "Ses: Zil (%%%u)", static_cast<unsigned>(volPct));
    }
}

void startRingingAlarm(int8_t idx, uint32_t now) {
    if (idx < 0 || idx >= 3) return;
    g_ringingIdx = idx;
    webUiSetRinging(idx);
    g_alarmStartMs = now;
    g_alarmSavedVol = g_cfg.volume;
    g_ringInvert = false;
    g_lastRingFlashMs = now;
    g_lastChimeMs = 0;
    g_ringPttDownMs = 0;
    g_ringPttConsumed = false;

    const AlarmItem& a = g_cfg.alarms[idx];
    const uint8_t startVol = a.fadeIn ? 20 : g_cfg.volume;
    g_alarmLastRampVol = startVol;
    radioSetVolume(startVol);

    if (a.soundMode == 1 && g_cfg.radioStationCount > 0) {
        radioPlay(a.radioStationIdx % g_cfg.radioStationCount);
    } else {
        radioStop();
    }

    char sub[48];
    buildAlarmSoundSub(a, startVol, sub, sizeof(sub));
    uiNxAlarmRingingDraw(a, false, true, sub);
}

void stopRingingAlarm(bool snooze, uint32_t now) {
    if (g_ringingIdx < 0) return;
    const int8_t idx = g_ringingIdx;
    const AlarmItem a = g_cfg.alarms[idx];
    radioStop();
    radioSetVolume(g_alarmSavedVol);
    g_ringingIdx = -1;
    webUiSetRinging(-1);

    if (snooze) {
        g_snoozeIdx = idx;
        g_snoozeUntilMs = now + 5UL * 60UL * 1000UL;
        enterPage(g_page);
    } else {
        if (a.briefingOnStop) {
            triggerMorningBriefing(true);
            return;
        }
        enterPage(g_page);
    }
}

bool hourInWindow(uint8_t h, uint8_t s, uint8_t e) {
    h %= 24;
    s %= 24;
    e %= 24;
    if (s == e) return true;
    return (s < e) ? (h >= s && h <= e) : (h >= s || h <= e);
}

void checkAlarmsAndNight(uint32_t now) {
    if (g_snoozeIdx >= 0 && now >= g_snoozeUntilMs) {
        const int8_t idx = g_snoozeIdx;
        g_snoozeIdx = -1;
        startRingingAlarm(idx, now);
        return;
    }

    struct tm ti{};
    if (!getLocalTime(&ti, 2)) return;

    const int curMinKey = ti.tm_hour * 60 + ti.tm_min;
    if (curMinKey != g_lastAlarmCheckMin) {
        g_lastAlarmCheckMin = curMinKey;
        for (int8_t i = 0; i < 3; ++i) {
            const AlarmItem& a = g_cfg.alarms[i];
            if (a.enabled && a.hour == ti.tm_hour && a.minute == ti.tm_min &&
                alarmMatchesDay(a.repeatMode, ti.tm_wday)) {
                startRingingAlarm(i, now);
                return;
            }
        }
    }

    const int curHourKey = ti.tm_yday * 24 + ti.tm_hour;
    if (g_lastHourlyKey < 0) {
        g_lastHourlyKey = curHourKey;
    } else if (curHourKey != g_lastHourlyKey) {
        g_lastHourlyKey = curHourKey;
        if (g_cfg.hourlyChimeEnabled && ti.tm_min == 0 && ti.tm_sec <= 20 &&
            hourInWindow(static_cast<uint8_t>(ti.tm_hour), g_cfg.hourlyStartHour, g_cfg.hourlyEndHour) &&
            g_ringingIdx < 0 && aiGetStatus() == AiStatus::IDLE) {
            g_hourlyResumeRadio = radioIsPlaying();
            g_hourlyRadioIdx = g_cfg.radioActiveIdx;
            g_hourlyResumeSource = audioGetSourceMode();
            aiTriggerHourly(static_cast<uint8_t>(ti.tm_hour), static_cast<uint8_t>(ti.tm_min));
        }
    }

    if (g_ringingIdx < 0 && now >= g_nightWakeUntilMs && g_cfg.nightEnabled) {
        const uint8_t h = static_cast<uint8_t>(ti.tm_hour);
        const uint8_t s = g_cfg.nightStartHour;
        const uint8_t e = g_cfg.nightEndHour;
        const bool inSchedule = (s < e) ? (h >= s && h < e) : (h >= s || h < e);
        if (inSchedule && g_page == PageId::CLOCK) {
            enterPage(PageId::NIGHT);
        } else if (!inSchedule && g_page == PageId::NIGHT) {
            enterPage(PageId::CLOCK);
        }
    }
}

void redrawActivePage(bool fetching) {
    switch (g_page) {
        case PageId::WEATHER:
            if (g_wxDetailDay >= 0) uiNxWeatherDrawHourly(g_cfg, g_wx, static_cast<uint8_t>(g_wxDetailDay), fetching);
            else uiNxWeatherDraw(g_cfg, g_wx, fetching);
            break;
        case PageId::MARKET:   uiNxMarketDraw(g_cfg, g_mk, g_marketFocusRow, fetching); break;
        case PageId::WORLD:    uiNxWorldDraw(g_cfg, fetching); break;
        case PageId::ALARM:    uiNxAlarmDraw(g_cfg, g_alarmEditIdx, 0, fetching); break;
        case PageId::NEWS:     uiNxNewsDraw(g_news, g_newsIdx, fetching); break;
        case PageId::MUSIC:    uiNxMusicDraw(g_cfg, g_radio, g_radioSelIdx, fetching); break;
        case PageId::MENU:     uiNxMenuDraw(g_cfg, g_upd.available); break;
        case PageId::SETTINGS: uiNxSettingsDraw(g_cfg, g_upd); break;
        case PageId::NIGHT:    uiNxNightDraw(g_cfg, g_wx); break;
        case PageId::AI_CHAT:  uiNxAiDraw(g_cfg, g_ai, g_aiScrollLine); break;
        default: break;
    }
}

void handleNextionTouch(const NextionTouchEvent& ev, uint32_t now) {
    if (ev.pressedEdge || ev.tap || ev.longPress || ev.swipeLeft || ev.swipeRight) {
        g_autoCycleLastMs = now;
        g_volBannerClearAtMs = 0;
    }

    // 1) AI Chat smart tap-toggle / hold-to-talk PTT handling
    if (g_page == PageId::AI_CHAT) {
        if (ev.pressedEdge && ev.x >= 12 && ev.x <= 348 && ev.y >= 190 && ev.y <= 236) {
            if (g_touchPttRecording || g_extPttRecording || aiGetStatus() == AiStatus::RECORDING) {
                g_touchPttRecording = false;
                g_touchPttToggleMode = false;
                g_extPttRecording = false;
                g_extPttToggleMode = false;
                aiStopRecording(true);
            } else {
                const AiStatus curSt = aiGetStatus();
                if (curSt == AiStatus::IDLE || curSt == AiStatus::ERROR) {
                    g_touchPttRecording = true;
                    g_touchPttToggleMode = false;
                    g_touchPttDownAtMs = now;
                    g_aiScrollLine = 0;
                    aiStartRecording();
                }
            }
            return;
        }
        if (ev.releasedEdge && g_touchPttRecording && !g_touchPttToggleMode) {
            if ((now - g_touchPttDownAtMs) < 650UL) {
                // Quick tap or resistive touch pressure dip -> keep recording in tap-toggle mode
                g_touchPttToggleMode = true;
            } else {
                g_touchPttRecording = false;
                aiStopRecording(true);
            }
            return;
        }
    }

    // 2) Live touch dragging on Radio Volume or Settings Brightness sliders
    if (ev.isDown && (ev.pressedEdge || ev.dragging)) {
        if (g_page == PageId::MUSIC && ev.downY >= 150 && ev.downY <= 186 && ev.downX >= 136 && ev.downX <= 416) {
            g_draggingSlider = true;
            const int pct = constrain(((ev.x - 144) * 100) / 264, 0, 100);
            if (static_cast<uint8_t>(pct) != g_cfg.volume) {
                g_cfg.volume = static_cast<uint8_t>(pct);
                g_radio.volume = g_cfg.volume;
                radioSetVolume(g_cfg.volume);
                uiNxMusicDrawVolume(g_cfg.volume);
                g_volSavePending = true;
                g_volSaveAtMs = now + 1500UL;
            }
            return;
        }
        if (g_page == PageId::SETTINGS && ev.downY >= 32 && ev.downY <= 68 && ev.downX >= 136 && ev.downX <= 372) {
            g_draggingSlider = true;
            const int pct = constrain(((ev.x - 140) * 100) / 228, 10, 100);
            if (static_cast<uint8_t>(pct) != g_cfg.screenBrightness) {
                g_cfg.screenBrightness = static_cast<uint8_t>(pct);
                ldrTick(now, g_cfg, false);
                uiNxSettingsDraw(g_cfg, g_upd);
            }
            return;
        }
    }
    if (ev.releasedEdge && g_draggingSlider) {
        g_draggingSlider = false;
        saveConfig(g_cfg);
        return;
    }

    // 3) Alarm Ringing touch targets
    if (g_ringingIdx >= 0) {
        if (ev.tap) {
            if (ev.y >= 180 && ev.x >= 245) stopRingingAlarm(true, now);
            else stopRingingAlarm(false, now);
        }
        return;
    }

    // 4) Night Mode wakes on any tap
    if (g_page == PageId::NIGHT) {
        if (ev.tap || ev.swipeLeft || ev.swipeRight) {
            g_nightWakeUntilMs = now + 120000UL;
            enterPage(PageId::CLOCK);
        }
        return;
    }

    // 5) OTA Update Prompt modal
    if (g_updatePromptOpen) {
        if (ev.tap && ev.y >= 160 && ev.y <= 220) {
            if (ev.x < 240) {
                strlcpy(g_cfg.skippedUpdateVer, g_upd.latestVer, sizeof(g_cfg.skippedUpdateVer));
                saveConfig(g_cfg);
                g_updatePromptOpen = false;
                enterPage(g_page);
            } else {
                g_updatePromptOpen = false;
                if (!netPerformGithubOta(g_upd.downloadUrl, onOtaProgress)) {
                    delay(2000);
                    enterPage(PageId::SETTINGS);
                }
            }
        }
        return;
    }

    // 6) Long-press on Nixie clock triggers anti-poisoning slot-machine sweep
    if (ev.longPress && g_page == PageId::CLOCK && g_cfg.clockTheme == 1) {
        uiNxClockTriggerSlotMachine();
        return;
    }

    // 7) Horizontal Swipe navigation between core pages
    if ((ev.swipeLeft || ev.swipeRight) && !g_draggingSlider && g_alarmEditIdx < 0) {
        const int8_t idx = swipePageIndex(g_page);
        const int8_t dir = ev.swipeLeft ? 1 : -1;
        const int8_t nextIdx = static_cast<int8_t>((idx + dir + 7) % 7);
        enterPage(NX_SWIPE_PAGES[nextIdx]);
        return;
    }

    if (!ev.tap) return;

    // 8) Unified 6-Tab Bottom Nav Bar (y: 240..272)
    if (ev.y >= 240) {
        const int tab = constrain(ev.x / 80, 0, 5);
        static constexpr PageId TAB_PAGES[6] = {
            PageId::CLOCK, PageId::WEATHER, PageId::MARKET, PageId::NEWS, PageId::MUSIC, PageId::MENU
        };
        enterPage(TAB_PAGES[tab]);
        return;
    }

    // 9) Unified Top Bar (y: 0..28)
    if (ev.y <= 28) {
        if ((g_page == PageId::WEATHER && g_wxDetailDay >= 0) && ev.x < 68) {
            g_wxDetailDay = -1;
            g_dirty = true;
            return;
        }
        if ((g_page == PageId::ALARM && g_alarmEditIdx >= 0) && ev.x < 68) {
            loadConfig(g_cfg);
            g_alarmEditIdx = -1;
            g_dirty = true;
            return;
        }
        if (g_page != PageId::AI_CHAT && ev.x >= 342 && ev.x <= 391) {
            enterPage(PageId::AI_CHAT);
            return;
        }
        if (ev.x >= 392) {
            if (g_page == PageId::CLOCK) {
                g_cfg.clockTheme = nextNxClockTheme(g_cfg.clockTheme);
                saveConfig(g_cfg);
                uiNxClockEnter(g_cfg, g_wx);
            } else if (g_page == PageId::MARKET) {
                netRequestMarketRefresh();
                g_dirty = true;
            } else if (g_page == PageId::SETTINGS) {
                if (!g_upd.checking) {
                    g_upd.checking = true;
                    g_dirty = true;
                    netRequestUpdateCheck(true);
                }
            }
            return;
        }
        return;
    }

    // 10) Page-specific touch zones (y: 29..239)
    if (g_page == PageId::CLOCK) {
        const bool isMarioNight = (g_cfg.clockTheme == 5 && ev.x >= 182 && ev.x <= 248 && ev.y >= 29 && ev.y <= 56);
        const bool isTetrisNight = (g_cfg.clockTheme == 6 && ev.x >= 350 && ev.x <= 454 && ev.y >= 192 && ev.y <= 230);
        const bool isFooterNight = (g_cfg.clockTheme != 5 && g_cfg.clockTheme != 6 && ev.x >= 336 && ev.x <= 404 && ev.y >= 190 && ev.y <= 238);
        if (isMarioNight || isTetrisNight || isFooterNight) {
            enterPage(PageId::NIGHT);
            return;
        }
        if (g_cfg.clockTheme != 5 && g_cfg.clockTheme != 6 && ev.y >= 190) {
            enterPage(PageId::WEATHER);
            return;
        }
        // Tap center clock face -> cycle 5 themes
        g_cfg.clockTheme = nextNxClockTheme(g_cfg.clockTheme);
        saveConfig(g_cfg);
        uiNxClockEnter(g_cfg, g_wx);
    } else if (g_page == PageId::WEATHER) {
        if (g_wxDetailDay >= 0) {
            if (ev.y >= 30 && ev.y <= 60) {
                const int d = constrain((ev.x - 12) / 115, 0, 3);
                g_wxDetailDay = static_cast<int8_t>(d);
                g_dirty = true;
            } else {
                g_wxDetailDay = -1;
                g_dirty = true;
            }
        } else {
            if (ev.y >= 148) {
                const int d = constrain((ev.x - 12) / 115, 0, 3);
                g_wxDetailDay = static_cast<int8_t>(d);
                g_dirty = true;
            } else {
                g_wxDetailDay = 0;
                g_dirty = true;
            }
        }
    } else if (g_page == PageId::MARKET) {
        if (g_mk.valid && ev.y >= 34 && ev.y <= 234) {
            const uint8_t prev = g_marketFocusRow;
            g_marketFocusRow = static_cast<uint8_t>(constrain((ev.y - 34) / 40, 0, 4));
            g_marketFocusMs = now;
            uiNxMarketUpdateHighlight(g_mk, prev, g_marketFocusRow);
        }
    } else if (g_page == PageId::ALARM) {
        if (g_alarmEditIdx >= 0 && g_alarmEditIdx < 3) {
            AlarmItem& a = g_cfg.alarms[g_alarmEditIdx];
            if (ev.y >= 44 && ev.y <= 110) {
                if (ev.x >= 20 && ev.x <= 68) a.hour = (a.hour + 23) % 24;
                else if (ev.x >= 170 && ev.x <= 220) a.hour = (a.hour + 1) % 24;
                else if (ev.x >= 260 && ev.x <= 308) a.minute = (a.minute + 59) % 60;
                else if (ev.x >= 410 && ev.x <= 460) a.minute = (a.minute + 1) % 60;
                g_dirty = true;
            } else if (ev.y >= 118 && ev.y <= 162) {
                if (ev.x < 222) {
                    a.repeatMode = (a.repeatMode + 1) % 3;
                } else {
                    if (a.soundMode == 0 && g_cfg.radioStationCount > 0) {
                        a.soundMode = 1;
                        a.radioStationIdx = 0;
                    } else if (a.soundMode == 1 && g_cfg.radioStationCount > 0) {
                        if (a.radioStationIdx + 1 < g_cfg.radioStationCount) {
                            ++a.radioStationIdx;
                        } else {
                            a.soundMode = 0;
                        }
                    } else {
                        a.soundMode = 0;
                    }
                }
                g_dirty = true;
            } else if (ev.y >= 170 && ev.y <= 226 && ev.x >= 125 && ev.x <= 355) {
                a.enabled = true;
                saveConfig(g_cfg);
                g_alarmEditIdx = -1;
                g_dirty = true;
            }
        } else {
            if (ev.y >= 34 && ev.y <= 212) {
                const int idx = constrain((ev.y - 36) / 60, 0, 2);
                if (ev.x >= 366) {
                    g_cfg.alarms[idx].enabled = !g_cfg.alarms[idx].enabled;
                    saveConfig(g_cfg);
                    g_dirty = true;
                } else {
                    g_alarmEditIdx = static_cast<int8_t>(idx);
                    g_dirty = true;
                }
            }
        }
    } else if (g_page == PageId::NEWS) {
        if (ev.y >= 32 && ev.y <= 58) {
            const uint8_t cat = static_cast<uint8_t>(constrain((ev.x - 12) / 92, 0, 4));
            if (cat != g_cfg.newsTopic) {
                g_cfg.newsTopic = cat;
                g_newsIdx = 0;
                saveConfig(g_cfg);
                netRequestNewsRefresh(g_cfg.newsTopic);
                g_dirty = true;
            }
        } else if (ev.y >= 194) {
            if (ev.x < 175) stepNews(-1, now);
            else if (ev.x > 305) stepNews(1, now);
        } else if (ev.y >= 62 && ev.y <= 192) {
            stepNews(1, now);
        }
    } else if (g_page == PageId::MUSIC) {
        const bool isSd = (audioGetSourceMode() == static_cast<uint8_t>(AudioSourceMode::SD_MP3));
        if (ev.y >= 32 && ev.y <= 68) {
            if (isSd) {
                if (ev.x < 60) {
                    sdPrev();
                } else if (ev.x > 420) {
                    sdNext();
                } else if (!g_radio.sdMounted || g_radio.sdTrackCount == 0) {
                    sdRescan();
                } else {
                    sdTogglePause();
                }
                radioCopyState(g_radio);
                g_dirty = true;
            } else if (g_cfg.radioStationCount > 0) {
                if (ev.x < 60) {
                    g_radioSelIdx = (g_radioSelIdx + g_cfg.radioStationCount - 1) % g_cfg.radioStationCount;
                    g_cfg.radioActiveIdx = g_radioSelIdx;
                    saveRadioStations(g_cfg);
                    if (radioIsPlaying()) radioPlay(g_radioSelIdx);
                    g_dirty = true;
                } else if (ev.x > 420) {
                    g_radioSelIdx = (g_radioSelIdx + 1) % g_cfg.radioStationCount;
                    g_cfg.radioActiveIdx = g_radioSelIdx;
                    saveRadioStations(g_cfg);
                    if (radioIsPlaying()) radioPlay(g_radioSelIdx);
                    g_dirty = true;
                } else {
                    g_cfg.radioActiveIdx = g_radioSelIdx;
                    saveRadioStations(g_cfg);
                    radioPlay(g_radioSelIdx);
                    g_dirty = true;
                }
            }
        } else if (ev.y >= 150 && ev.y <= 186) {
            if (ev.x < 56) adjustVolumeBySteps(-1, now);
            else if (ev.x > 424) adjustVolumeBySteps(1, now);
            else if (ev.x >= 136 && ev.x <= 416) {
                const int pct = constrain(((ev.x - 144) * 100) / 264, 0, 100);
                g_cfg.volume = static_cast<uint8_t>(pct);
                g_radio.volume = g_cfg.volume;
                radioSetVolume(g_cfg.volume);
                uiNxMusicDrawVolume(g_cfg.volume);
                g_volSavePending = true;
                g_volSaveAtMs = now + 1500UL;
            }
        } else if (ev.y >= 188) {
            if (ev.x <= 152) {
                audioSetSourceMode(isSd ? static_cast<uint8_t>(AudioSourceMode::RADIO)
                                        : static_cast<uint8_t>(AudioSourceMode::SD_MP3));
                radioCopyState(g_radio);
                g_dirty = true;
            } else if (ev.x <= 332) {
                if (!isSd && !radioIsPlaying() && g_cfg.radioStationCount > 0) {
                    g_cfg.radioActiveIdx = g_radioSelIdx;
                    saveRadioStations(g_cfg);
                    radioPlay(g_radioSelIdx);
                } else {
                    audioTogglePlayPause();
                }
                radioCopyState(g_radio);
                g_dirty = true;
            } else {
                if (isSd) {
                    if (!g_radio.sdMounted || g_radio.sdTrackCount == 0) {
                        sdRescan();
                    } else {
                        sdSetShuffle(!g_radio.sdShuffle);
                    }
                    radioCopyState(g_radio);
                    g_dirty = true;
                } else {
#if ENABLE_WLED
                    g_cfg.ledEnabled = true;
                    g_cfg.ledMode = (g_cfg.ledMode == static_cast<uint8_t>(LedMode::RADIO_VU))
                                        ? static_cast<uint8_t>(LedMode::AUTO)
                                        : static_cast<uint8_t>(LedMode::RADIO_VU);
                    saveConfig(g_cfg);
                    ledUpdateConfig(g_cfg);
                    g_dirty = true;
#else
                    enterPage(PageId::NIGHT);
#endif
                }
            }
        }
    } else if (g_page == PageId::AI_CHAT) {
        if (ev.x >= 420 && ev.y >= 100 && ev.y <= 142) {
            g_aiScrollLine = max<int16_t>(0, g_aiScrollLine - 1);
            g_dirty = true;
        } else if (ev.x >= 420 && ev.y >= 143 && ev.y <= 186) {
            ++g_aiScrollLine;
            g_dirty = true;
        } else if (ev.x >= 354 && ev.y >= 190) {
            aiCancel();
            g_aiScrollLine = 0;
            g_dirty = true;
        }
    } else if (g_page == PageId::MENU) {
        if (ev.y >= 34 && ev.y <= 236) {
            const int col = constrain((ev.x - 10) / 156, 0, 2);
            const int row = constrain((ev.y - 34) / 68, 0, 2);
            const int idx = row * 3 + col;
            static constexpr PageId MENU_PAGES[9] = {
                PageId::CLOCK, PageId::WEATHER, PageId::MARKET,
                PageId::WORLD, PageId::ALARM,   PageId::NEWS,
                PageId::MUSIC, PageId::AI_CHAT, PageId::SETTINGS
            };
            enterPage(MENU_PAGES[idx]);
        }
    } else if (g_page == PageId::SETTINGS) {
        if (ev.y >= 32 && ev.y <= 68) {
            if (ev.x >= 90 && ev.x <= 136) {
                g_cfg.screenBrightness = static_cast<uint8_t>(max(10, static_cast<int>(g_cfg.screenBrightness) - 10));
            } else if (ev.x >= 374 && ev.x <= 420) {
                g_cfg.screenBrightness = static_cast<uint8_t>(min(100, static_cast<int>(g_cfg.screenBrightness) + 10));
            } else if (ev.x > 136 && ev.x < 374) {
                g_cfg.screenBrightness = static_cast<uint8_t>(constrain(((ev.x - 140) * 100) / 228, 10, 100));
            }
            saveConfig(g_cfg);
            ldrTick(now, g_cfg, false);
            g_dirty = true;
        } else if (ev.y >= 70 && ev.y <= 234) {
            const int col = (ev.x >= 240) ? 1 : 0;
            const int row = constrain((ev.y - 72) / 54, 0, 2);
            const int card = row * 2 + col;
            switch (card) {
                case 0:
                    g_cfg.lightTheme = !g_cfg.lightTheme;
                    uiSetLightTheme(g_cfg.lightTheme);
                    saveConfig(g_cfg);
                    g_dirty = true;
                    break;
                case 1:
                    g_cfg.hourlyChimeEnabled = !g_cfg.hourlyChimeEnabled;
                    saveConfig(g_cfg);
                    g_dirty = true;
                    break;
                case 2:
                    g_cfg.autoCycle = !g_cfg.autoCycle;
                    saveConfig(g_cfg);
                    g_dirty = true;
                    break;
                case 3:
                    enterPage(PageId::NIGHT);
                    break;
                case 4:
                    radioStop();
                    runSetupPortal(g_cfg);
                    break;
                case 5:
                    if (g_upd.available) {
                        g_updatePromptOpen = true;
                        uiNxDrawUpdatePrompt(g_upd, 1);
                    } else if (!g_upd.checking) {
                        g_upd.checking = true;
                        g_dirty = true;
                        netRequestUpdateCheck(true);
                    }
                    break;
            }
        }
    }
}

void handleWebAction(const WebAction& act) {
    if (act.type == WebActionType::NONE) return;
    if (act.type == WebActionType::SWITCH_PAGE) {
        PageId target = static_cast<PageId>(act.value);
        if (target == PageId::POMODORO) target = PageId::CLOCK;
        enterPage(target);
    } else if (act.type == WebActionType::APPLY_THEME) {
        g_cfg.clockTheme = normalizeNxTheme(g_cfg.clockTheme);
        if (g_page == PageId::CLOCK) enterPage(PageId::CLOCK);
    } else if (act.type == WebActionType::APPLY_UI_THEME) {
        uiSetLightTheme(g_cfg.lightTheme);
        enterPage(g_page);
    } else if (act.type == WebActionType::APPLY_ROTATION) {
        nxSetRotation(g_cfg.rotation);
        enterPage(g_page);
    } else if (act.type == WebActionType::CONFIG_UPDATED) {
        uiSetLightTheme(g_cfg.lightTheme);
        batterySetEnabled(g_cfg.batteryEnabled);
        extButtonsApplyConfig(g_cfg);
        ldrTick(millis(), g_cfg, g_page == PageId::NIGHT);
        g_dirty = true;
        if (g_page == PageId::CLOCK || g_page == PageId::MENU || g_page == PageId::SETTINGS) {
            enterPage(g_page);
        }
    } else if (act.type == WebActionType::RADIO_UPDATED) {
        aiUpdateContext(g_cfg);
        if (g_page == PageId::MUSIC) g_dirty = true;
    } else if (act.type == WebActionType::LED_UPDATED) {
        ledUpdateConfig(g_cfg);
        extButtonsApplyConfig(g_cfg);
    } else if (act.type == WebActionType::BRIGHTNESS_UPDATED) {
        ldrTick(millis(), g_cfg, g_page == PageId::NIGHT);
        if (g_page == PageId::SETTINGS) g_dirty = true;
    } else if (act.type == WebActionType::BUTTONS_UPDATED) {
        extButtonsApplyConfig(g_cfg);
    } else if (act.type == WebActionType::TRIGGER_BRIEFING) {
        if (g_ringingIdx < 0) triggerMorningBriefing(true);
    } else if (act.type == WebActionType::TRIGGER_HOURLY_TEST) {
        if (g_ringingIdx < 0 && aiGetStatus() == AiStatus::IDLE) {
            struct tm ti{};
            getLocalTime(&ti, 2);
            g_hourlyResumeRadio = radioIsPlaying();
            g_hourlyRadioIdx = g_cfg.radioActiveIdx;
            g_hourlyResumeSource = audioGetSourceMode();
            aiTriggerHourly(static_cast<uint8_t>(ti.tm_hour), static_cast<uint8_t>(ti.tm_min));
        }
    } else if (act.type == WebActionType::STOP_ALARM) {
        stopRingingAlarm(false, millis());
    } else if (act.type == WebActionType::SNOOZE_ALARM) {
        stopRingingAlarm(true, millis());
    } else if (act.type == WebActionType::REFRESH_ALL) {
        netRequestTimeSync();
        netRequestWeatherRefresh();
        netRequestMarketRefresh();
        netRequestNewsRefresh(g_cfg.newsTopic);
        g_dirty = true;
    } else if (act.type == WebActionType::START_PORTAL) {
        radioStop();
        runSetupPortal(g_cfg);
    }
}

void handleAiDeviceAction(const AiDeviceAction& act, uint32_t now) {
    if (!act.valid || !act.cmd[0]) return;
    String cmd(act.cmd);
    cmd.toLowerCase();
    String arg1(act.arg1);
    arg1.trim();
    String argLow = arg1;
    argLow.toLowerCase();

    if (cmd == "page") {
        PageId target = PageId::CLOCK;
        if (argLow == "weather" || argLow == "hava") target = PageId::WEATHER;
        else if (argLow == "market" || argLow == "piyasa" || argLow == "altin" || argLow == "doviz") target = PageId::MARKET;
        else if (argLow == "world" || argLow == "dunya") target = PageId::WORLD;
        else if (argLow == "alarm") target = PageId::ALARM;
        else if (argLow == "news" || argLow == "haber") target = PageId::NEWS;
        else if (argLow == "music" || argLow == "radio" || argLow == "radyo") target = PageId::MUSIC;
        else if (argLow == "settings" || argLow == "ayar" || argLow == "ayarlar") target = PageId::SETTINGS;
        else if (argLow == "night" || argLow == "gece") target = PageId::NIGHT;
        else if (argLow == "menu") target = PageId::MENU;
        else if (argLow == "ai") target = PageId::AI_CHAT;
        enterPage(target);
        g_globalPttActionChangedPage = true;
    } else if (cmd == "radio_play") {
        if (g_cfg.radioStationCount > 0) {
            int matchIdx = -1;
            if (argLow.length() > 0) {
                for (uint8_t i = 0; i < g_cfg.radioStationCount; ++i) {
                    String stName(g_cfg.radioStations[i].name);
                    stName.toLowerCase();
                    if (stName.indexOf(argLow) >= 0) {
                        matchIdx = i;
                        break;
                    }
                }
            }
            const uint8_t idx = (matchIdx >= 0)
                                    ? static_cast<uint8_t>(matchIdx)
                                    : static_cast<uint8_t>(constrain(act.num1, 0, static_cast<int>(g_cfg.radioStationCount) - 1));
            g_cfg.radioActiveIdx = idx;
            saveRadioStations(g_cfg);
            radioPlay(idx);
            g_radioSelIdx = idx;
            g_globalPttActionChangedRadio = true;
            if (g_page == PageId::MUSIC) g_dirty = true;
        }
    } else if (cmd == "radio_stop") {
        radioStop();
        g_globalPttActionChangedRadio = true;
        if (g_page == PageId::MUSIC) g_dirty = true;
    } else if (cmd == "radio_next" || cmd == "radio_prev") {
        if (g_cfg.radioStationCount > 0) {
            const int dir = (cmd == "radio_next") ? 1 : -1;
            int idx = (static_cast<int>(g_cfg.radioActiveIdx) + dir) % static_cast<int>(g_cfg.radioStationCount);
            if (idx < 0) idx += g_cfg.radioStationCount;
            g_cfg.radioActiveIdx = static_cast<uint8_t>(idx);
            saveRadioStations(g_cfg);
            radioPlay(g_cfg.radioActiveIdx);
            g_radioSelIdx = g_cfg.radioActiveIdx;
            g_globalPttActionChangedRadio = true;
            if (g_page == PageId::MUSIC) g_dirty = true;
        }
    } else if (cmd == "volume") {
        int newVol = g_cfg.volume;
        if (argLow == "up" || argLow == "artir") newVol += 15;
        else if (argLow == "down" || argLow == "azalt" || argLow == "kis") newVol -= 15;
        else newVol = act.num1;
        g_cfg.volume = static_cast<uint8_t>(constrain(newVol, 0, 100));
        g_radio.volume = g_cfg.volume;
        radioSetVolume(g_cfg.volume);
        saveConfig(g_cfg);
    } else if (cmd == "brightness") {
        g_cfg.screenBrightness = static_cast<uint8_t>(constrain(act.num1, 10, 100));
        saveConfig(g_cfg);
        ldrTick(now, g_cfg, g_page == PageId::NIGHT);
        if (g_page == PageId::SETTINGS) g_dirty = true;
    } else if (cmd == "led_mode") {
        if (argLow == "off" || argLow == "kapat") {
            g_cfg.ledEnabled = false;
        } else {
            g_cfg.ledEnabled = true;
            if (argLow == "auto") g_cfg.ledMode = static_cast<uint8_t>(LedMode::AUTO);
            else if (argLow == "solid" || argLow == "sabit") g_cfg.ledMode = static_cast<uint8_t>(LedMode::SOLID);
            else if (argLow == "breathe" || argLow == "nefes") g_cfg.ledMode = static_cast<uint8_t>(LedMode::BREATHE);
            else if (argLow == "rainbow" || argLow == "gokkusagi") g_cfg.ledMode = static_cast<uint8_t>(LedMode::RAINBOW);
            else if (argLow == "fire" || argLow == "ates") g_cfg.ledMode = static_cast<uint8_t>(LedMode::FIRE_2012);
            else if (argLow == "aurora" || argLow == "kuzey") g_cfg.ledMode = static_cast<uint8_t>(LedMode::AURORA);
            else if (argLow == "vu") g_cfg.ledMode = static_cast<uint8_t>(LedMode::RADIO_VU);
        }
        saveConfig(g_cfg);
        ledUpdateConfig(g_cfg);
    } else if (cmd == "led_color") {
        if (argLow.startsWith("#") && argLow.length() == 7) {
            g_cfg.ledColor = static_cast<uint32_t>(strtoul(argLow.c_str() + 1, nullptr, 16)) & 0xFFFFFFUL;
            g_cfg.ledEnabled = true;
            if (g_cfg.ledMode == static_cast<uint8_t>(LedMode::AUTO) ||
                g_cfg.ledMode == static_cast<uint8_t>(LedMode::OFF)) {
                g_cfg.ledMode = static_cast<uint8_t>(LedMode::SOLID);
            }
            saveConfig(g_cfg);
            ledUpdateConfig(g_cfg);
        }
    } else if (cmd == "led_bri") {
        g_cfg.ledBrightness = static_cast<uint8_t>(constrain(act.num1, 10, 80));
        saveConfig(g_cfg);
        ledUpdateConfig(g_cfg);
    } else if (cmd == "alarm_set") {
        const uint8_t slot = static_cast<uint8_t>(constrain(atoi(arg1.c_str()), 0, 2));
        g_cfg.alarms[slot].hour = static_cast<uint8_t>(constrain(act.num1, 0, 23));
        g_cfg.alarms[slot].minute = static_cast<uint8_t>(constrain(act.num2, 0, 59));
        g_cfg.alarms[slot].enabled = (act.flag != 0);
        saveConfig(g_cfg);
        if (g_page == PageId::ALARM) g_dirty = true;
    } else if (cmd == "theme") {
        uint8_t th = g_cfg.clockTheme;
        if (argLow == "flip" || argLow == "yaprak") th = 0;
        else if (argLow == "nixie") th = 1;
        else if (argLow == "digital" || argLow == "dijital") th = 2;
        else if (argLow == "mario") th = 5;
        else if (argLow == "tetris") th = 6;
        g_cfg.clockTheme = normalizeNxTheme(th);
        saveConfig(g_cfg);
        if (g_page == PageId::CLOCK) enterPage(PageId::CLOCK);
    } else if (cmd == "news_topic") {
        uint8_t tp = g_cfg.newsTopic;
        if (argLow == "gundem") tp = 0;
        else if (argLow == "teknoloji") tp = 1;
        else if (argLow == "ekonomi") tp = 2;
        else if (argLow == "bilim") tp = 3;
        else if (argLow == "spor") tp = 4;
        g_cfg.newsTopic = tp;
        saveConfig(g_cfg);
        netRequestNewsRefresh(g_cfg.newsTopic);
    } else if (cmd == "briefing") {
        triggerMorningBriefing(true);
        g_globalPttActionChangedPage = true;
    } else if (cmd == "hourly") {
        g_cfg.hourlyChimeEnabled = (act.flag != 0);
        saveConfig(g_cfg);
        if (g_page == PageId::SETTINGS) g_dirty = true;
    }
}

} // namespace

void setup() {
    Serial.begin(115200);
    loadConfig(g_cfg);
    g_cfg.clockTheme = normalizeNxTheme(g_cfg.clockTheme);
    uiSetLightTheme(g_cfg.lightTheme);

    batteryInit(g_cfg.batteryEnabled);
    ledInit(g_cfg);
    webUiSetOtaCallback(onOtaProgress);
    ldrInit();

    nxInit(g_cfg.rotation);
    nxSetBrightnessPct(g_cfg.screenBrightness);
    extButtonsApplyConfig(g_cfg);

    if (needsSetup(g_cfg)) {
        runSetupPortal(g_cfg);
    }

    uiNxSplashRun();
    connectWifiWithUi();
    netInit(g_cfg);
    netStartTask();
    radioInit(g_cfg);
    radioStartTask();
    aiInit(g_cfg);
    aiUpdateContext(g_cfg);
    aiStartTask();
    uiPomodoroInit(g_pomo);

    if (WiFi.status() == WL_CONNECTED) {
        webUiStart(g_cfg);
        g_webStarted = true;
    }

    enterPage(PageId::CLOCK);
}

void loop() {
    const uint32_t now = millis();

    if (!g_webStarted && WiFi.status() == WL_CONNECTED) {
        webUiStart(g_cfg);
        g_webStarted = true;
    }
    webUiLoop();
    handleWebAction(webUiPollAction());

    handleNextionTouch(nxTouchPoll(), now);

    // Physical buttons (KEY1 PTT, KEY2 Play/Night, KEY3 Theme/Source in NO_WLED, KEY5 VOL-/Prev, KEY6 VOL+/Next)
    {
        const ExtButtonEvents eb = extButtonsPoll(now);
        if (eb.volSteps != 0) {
            adjustVolumeBySteps(eb.volSteps, now);
        }
        if (eb.playLongPress && g_ringingIdx < 0 && !g_updatePromptOpen) {
            if (g_page == PageId::NIGHT) {
                g_nightWakeUntilMs = now + 120000UL;
                enterPage(PageId::CLOCK);
            } else {
                enterPage(PageId::NIGHT);
            }
        } else if (eb.playShortClick) {
            if (g_ringingIdx >= 0) {
                stopRingingAlarm(false, now);
            } else if (!g_updatePromptOpen) {
                const bool wasPlaying = radioIsPlaying();
                const bool isSd = (audioGetSourceMode() == static_cast<uint8_t>(AudioSourceMode::SD_MP3));
                audioTogglePlayPause();
                radioCopyState(g_radio);
                char msg[48];
                if (wasPlaying) {
                    strlcpy(msg, "Duraklatıldı", sizeof(msg));
                } else if (isSd) {
                    if (g_radio.sdTrackCount == 0) {
                        strlcpy(msg, g_radio.sdMounted ? "SD'de MP3 yok" : "SD Kart Yok", sizeof(msg));
                    } else {
                        snprintf(msg, sizeof(msg), "SD: %s", g_radio.stationName);
                    }
                } else {
                    snprintf(msg, sizeof(msg), "Radyo: %s", g_radio.stationName);
                }
                showQuickBanner(msg, isSd ? uiPalette().cyan : uiPalette().radio, now);
            }
        }
        if (eb.extraLongPress && g_ringingIdx < 0 && !g_updatePromptOpen) {
            const uint8_t nextMode = (audioGetSourceMode() == static_cast<uint8_t>(AudioSourceMode::SD_MP3))
                                         ? static_cast<uint8_t>(AudioSourceMode::RADIO)
                                         : static_cast<uint8_t>(AudioSourceMode::SD_MP3);
            audioSetSourceMode(nextMode);
            radioCopyState(g_radio);
            const bool isSd = (nextMode == static_cast<uint8_t>(AudioSourceMode::SD_MP3));
            showQuickBanner(isSd ? "Kaynak: SD MP3" : "Kaynak: İnternet Radyosu",
                            isSd ? uiPalette().cyan : uiPalette().radio, now);
        } else if (eb.extraShortClick && g_ringingIdx < 0 && !g_updatePromptOpen) {
            if (g_page == PageId::NIGHT) {
                g_nightWakeUntilMs = now + 120000UL;
                enterPage(PageId::CLOCK);
            } else if (g_page == PageId::CLOCK) {
                g_cfg.clockTheme = nextNxClockTheme(g_cfg.clockTheme);
                saveConfig(g_cfg);
                enterPage(PageId::CLOCK);
            } else {
                enterPage(PageId::CLOCK);
            }
        }
        if ((eb.prevTrackClick || eb.nextTrackClick) && g_ringingIdx < 0 && !g_updatePromptOpen) {
            const bool isSd = (audioGetSourceMode() == static_cast<uint8_t>(AudioSourceMode::SD_MP3));
            if (eb.prevTrackClick) audioPrevItem();
            else audioNextItem();
            if (!isSd && g_cfg.radioStationCount > 0) {
                const int dir = eb.nextTrackClick ? 1 : -1;
                g_cfg.radioActiveIdx = static_cast<uint8_t>((static_cast<int>(g_cfg.radioActiveIdx) + dir + g_cfg.radioStationCount) % g_cfg.radioStationCount);
                g_radioSelIdx = g_cfg.radioActiveIdx;
                saveRadioStations(g_cfg);
            }
            radioCopyState(g_radio);
            char msg[48];
            if (isSd) {
                if (g_radio.sdTrackCount == 0) strlcpy(msg, g_radio.sdMounted ? "SD'de MP3 yok" : "SD Kart Yok", sizeof(msg));
                else snprintf(msg, sizeof(msg), "%u/%u %s", static_cast<unsigned>(g_radio.sdTrackIdx + 1), static_cast<unsigned>(g_radio.sdTrackCount), g_radio.stationName);
            } else {
                snprintf(msg, sizeof(msg), "Radyo: %s", g_radio.stationName);
            }
            showQuickBanner(msg, isSd ? uiPalette().cyan : uiPalette().radio, now);
        }
        if (g_ringingIdx >= 0) {
            if (eb.pttPressedEdge) {
                g_ringPttDownMs = now;
                g_ringPttConsumed = false;
            }
            if (eb.pttDown && g_ringPttDownMs != 0 && !g_ringPttConsumed && (now - g_ringPttDownMs) >= 900UL) {
                g_ringPttConsumed = true;
                g_ringPttDownMs = 0;
                stopRingingAlarm(false, now);
            }
            if (eb.pttReleasedEdge) {
                if (!g_ringPttConsumed && g_ringPttDownMs != 0) {
                    g_ringPttDownMs = 0;
                    stopRingingAlarm(true, now);
                }
                g_ringPttDownMs = 0;
                g_ringPttConsumed = false;
            }
        } else {
            if (!eb.pttDown) {
                g_ringPttConsumed = false;
                g_ringPttDownMs = 0;
            }
            if (eb.pttPressedEdge && !g_ringPttConsumed && !g_updatePromptOpen) {
                if (g_extPttRecording || g_touchPttRecording || aiGetStatus() == AiStatus::RECORDING) {
                    g_extPttRecording = false;
                    g_extPttToggleMode = false;
                    g_touchPttRecording = false;
                    g_touchPttToggleMode = false;
                    aiStopRecording(true);
                } else {
                    const AiStatus curSt = aiGetStatus();
                    if (curSt == AiStatus::IDLE || curSt == AiStatus::ERROR) {
                        if (g_page == PageId::NIGHT) {
                            g_nightWakeUntilMs = now + 120000UL;
                            g_page = PageId::CLOCK;
                        }
                        if (g_page != PageId::AI_CHAT) {
                            g_globalPttActive = true;
                            g_globalPttReturnPage = g_page;
                            g_globalPttResumeRadio = radioIsPlaying();
                            g_globalPttRadioIdx = g_cfg.radioActiveIdx;
                            g_globalPttResumeSource = audioGetSourceMode();
                            g_globalPttActionChangedPage = false;
                            g_globalPttActionChangedRadio = false;
                            g_globalPttReturnAtMs = 0;
                            enterPage(PageId::AI_CHAT);
                        }
                        g_extPttRecording = true;
                        g_extPttToggleMode = false;
                        g_extPttDownAtMs = now;
                        g_aiScrollLine = 0;
                        aiStartRecording();
                    }
                }
            }
            if (eb.pttReleasedEdge && g_extPttRecording && !g_extPttToggleMode) {
                if ((now - g_extPttDownAtMs) < 650UL) {
                    // Short click on KEY1 -> keep recording until second press or red touch button
                    g_extPttToggleMode = true;
                } else {
                    g_extPttRecording = false;
                    aiStopRecording(true);
                }
            }
        }
    }

    if ((now - g_lastHpPollMs) >= 250UL) {
        g_lastHpPollMs = now;
        if (a1sCodecUpdateHeadphoneDetect()) {
            const bool audioActive = radioIsPlaying() || (aiGetStatus() == AiStatus::SPEAKING);
            a1sCodecSetAmp(audioActive);
        }
    }

    if (g_volBannerClearAtMs != 0 && now >= g_volBannerClearAtMs) {
        g_volBannerClearAtMs = 0;
        if (g_page == PageId::CLOCK) {
            uiNxClockEnter(g_cfg, g_wx);
        } else if (g_ringingIdx < 0) {
            g_dirty = true;
        }
    }

    if (!g_draggingSlider && !g_updatePromptOpen && g_dirty) {
        g_dirty = false;
        redrawActivePage(netIsFetching());
    }

    if (g_volSavePending && now >= g_volSaveAtMs) {
        g_volSavePending = false;
        saveConfig(g_cfg);
    }

    {
        AiDeviceAction aiAct{};
        if (aiPollDeviceAction(aiAct)) {
            handleAiDeviceAction(aiAct, now);
        }
        uint32_t doneMs = 0;
        const AiJobKind doneKind = aiGetLastCompletedJob(doneMs);
        if (doneMs != 0 && doneMs != g_lastSeenAiJobMs) {
            g_lastSeenAiJobMs = doneMs;
            if (doneKind == AiJobKind::PTT_VOICE && g_globalPttActive) {
                g_globalPttReturnAtMs = now + 1500UL;
            }
            if (doneKind == AiJobKind::HOURLY && g_hourlyResumeRadio) {
                g_hourlyResumeRadio = false;
                if (g_ringingIdx < 0) {
                    if (g_hourlyResumeSource == static_cast<uint8_t>(AudioSourceMode::SD_MP3)) sdTogglePause();
                    else radioPlay(g_hourlyRadioIdx);
                }
            }
        }
        if (g_globalPttReturnAtMs != 0 && now >= g_globalPttReturnAtMs &&
            aiGetStatus() == AiStatus::IDLE && !g_extPttRecording && !g_touchPttRecording) {
            g_globalPttReturnAtMs = 0;
            const bool retPage = !g_globalPttActionChangedPage;
            const bool resumeRad = !g_globalPttActionChangedRadio && g_globalPttResumeRadio;
            const PageId targetPg = g_globalPttReturnPage;
            const uint8_t targetSt = g_globalPttRadioIdx;
            const uint8_t targetSrc = g_globalPttResumeSource;
            g_globalPttActive = false;
            if (retPage && g_page == PageId::AI_CHAT) enterPage(targetPg);
            if (resumeRad && g_ringingIdx < 0) {
                if (targetSrc == static_cast<uint8_t>(AudioSourceMode::SD_MP3)) sdTogglePause();
                else radioPlay(targetSt);
            }
        }
    }

    ldrTick(now, g_cfg, g_page == PageId::NIGHT);
    ledTick(now, g_cfg, g_page, g_ringingIdx >= 0, g_pomo, g_radio, g_wx, g_mk, g_marketFocusRow, netIsWifiConnected());

    if (g_ringingIdx >= 0) {
        const AlarmItem& ra = g_cfg.alarms[g_ringingIdx];
        if (ra.fadeIn) {
            const uint8_t targetVol = static_cast<uint8_t>(20U + min<uint32_t>(80U, ((now - g_alarmStartMs) * 80UL) / 120000UL));
            if (targetVol != g_alarmLastRampVol) {
                g_alarmLastRampVol = targetVol;
                radioSetVolume(targetVol);
            }
        }
        if ((now - g_lastRingFlashMs) >= 550) {
            g_ringInvert = !g_ringInvert;
            char sub[48];
            buildAlarmSoundSub(ra, ra.fadeIn ? g_alarmLastRampVol : g_cfg.volume, sub, sizeof(sub));
            uiNxAlarmRingingDraw(ra, g_ringInvert, false, sub);
            g_lastRingFlashMs = millis();
            const bool needChime = (ra.soundMode == 0) || ((now - g_alarmStartMs) >= 10000UL && !radioIsPlaying());
            if (needChime && (now - g_lastChimeMs) >= 1800) {
                g_lastChimeMs = now;
                audioPlayChime();
            }
        }
        delay(5);
        return;
    }

    // Fast tick for 4-tube Nixie hot-plasma flicker (~75ms) & slot-machine (~35ms)
    if (g_page == PageId::CLOCK && g_cfg.clockTheme == 1 && !g_draggingSlider && !g_updatePromptOpen) {
        uiNxClockTick(g_cfg, g_wx, netIsFetching());
    }

    if ((now - g_lastUiPollMs) >= 100) {
        g_lastUiPollMs = now;
        netCopyWeather(g_wx);
        netCopyNews(g_news);
        netCopyMarket(g_mk);
        netCopyUpdateInfo(g_upd);
        radioCopyState(g_radio);
        const bool fetching = netIsFetching();

        checkAlarmsAndNight(now);

        if (g_upd.updatedAtMs != g_lastUpdMs) {
            g_lastUpdMs = g_upd.updatedAtMs;
            if (g_page == PageId::SETTINGS || g_page == PageId::MENU) g_dirty = true;
            if (g_upd.available && !g_updatePromptOpen && g_ringingIdx < 0 &&
                g_page != PageId::NIGHT && !g_draggingSlider) {
                const bool notSkipped = (strcmp(g_upd.latestVer, g_cfg.skippedUpdateVer) != 0);
                if (g_upd.manualTrigger || (!g_updatePromptAutoShown && notSkipped)) {
                    g_updatePromptAutoShown = true;
                    g_updatePromptOpen = true;
                    uiNxDrawUpdatePrompt(g_upd, 1);
                }
            }
        }

        if (g_wx.updatedAtMs != g_lastWxMs) {
            g_lastWxMs = g_wx.updatedAtMs;
            if (g_page == PageId::WEATHER) g_dirty = true;
        }
        if (g_news.updatedAtMs != g_lastNewsMs) {
            g_lastNewsMs = g_news.updatedAtMs;
            if (g_page == PageId::NEWS) g_dirty = true;
        }
        if (g_mk.updatedAtMs != g_lastMkMs) {
            g_lastMkMs = g_mk.updatedAtMs;
            if (g_page == PageId::MARKET) g_dirty = true;
        }
        if (g_radio.updatedAtMs != g_lastRadioUpdatedMs) {
            g_lastRadioUpdatedMs = g_radio.updatedAtMs;
            if (g_page == PageId::MUSIC) g_dirty = true;
        }
        aiCopyState(g_ai);
        if (g_ai.status != AiStatus::RECORDING && (now - max(g_touchPttDownAtMs, g_extPttDownAtMs)) > 600UL) {
            g_touchPttRecording = false;
            g_touchPttToggleMode = false;
            g_extPttRecording = false;
            g_extPttToggleMode = false;
        }
        if (g_ai.updatedAtMs != g_lastAiUpdatedMs) {
            g_lastAiUpdatedMs = g_ai.updatedAtMs;
            if (g_page == PageId::AI_CHAT) {
                if (g_ai.status == AiStatus::THINKING || g_ai.status == AiStatus::SPEAKING) {
                    g_aiScrollLine = 0;
                }
                g_dirty = true;
            }
        }
        if (fetching != g_lastFetching) {
            g_lastFetching = fetching;
            if (g_page != PageId::CLOCK && g_page != PageId::NIGHT && g_page != PageId::SETTINGS) {
                g_dirty = true;
            }
        }

        if (!g_draggingSlider && !g_updatePromptOpen && g_cfg.autoCycle && g_ringingIdx < 0 &&
            (g_page == PageId::CLOCK || (g_page == PageId::WEATHER && g_wxDetailDay < 0) || g_page == PageId::MARKET)) {
            const uint32_t holdMs = (g_page == PageId::CLOCK) ? AUTO_CYCLE_CLOCK_HOLD_MS : AUTO_CYCLE_MS;
            if ((now - g_autoCycleLastMs) >= holdMs) {
                g_autoCycleLastMs = now;
                if (g_page == PageId::CLOCK) enterPage(PageId::WEATHER);
                else if (g_page == PageId::WEATHER) enterPage(PageId::MARKET);
                else enterPage(PageId::CLOCK);
            }
        }

        if (g_page == PageId::CLOCK) {
            if (g_cfg.clockTheme != 1) {
                uiNxClockTick(g_cfg, g_wx, fetching);
            }
        } else if (g_page == PageId::WORLD) {
            struct tm ti{};
            if (getLocalTime(&ti, 2) && ti.tm_min != g_lastWorldMin) {
                g_lastWorldMin = ti.tm_min;
                g_dirty = true;
            }
        } else if (g_page == PageId::NIGHT) {
            struct tm ti{};
            if (getLocalTime(&ti, 2) && ti.tm_min != g_lastNightMin) {
                g_lastNightMin = ti.tm_min;
                g_dirty = true;
            }
        } else if (g_page == PageId::NEWS && g_news.valid && g_news.count > 1) {
            if ((now - g_newsCycleMs) >= NEWS_AUTO_CYCLE_MS) {
                g_newsCycleMs = now;
                g_newsIdx = (g_newsIdx + 1) % g_news.count;
                g_dirty = true;
            }
        } else if (g_page == PageId::MARKET && g_mk.valid && !g_dirty) {
            if ((now - g_marketFocusMs) >= 2500UL) {
                const uint8_t prev = g_marketFocusRow;
                g_marketFocusRow = (g_marketFocusRow + 1) % 5;
                g_marketFocusMs = now;
                uiNxMarketUpdateHighlight(g_mk, prev, g_marketFocusRow);
            }
        } else if (g_page == PageId::MUSIC && g_radio.isPlaying && !g_dirty) {
            uiNxMusicDrawMeter(g_radio);
        } else if (g_page == PageId::AI_CHAT && !g_dirty &&
                   (g_ai.status == AiStatus::RECORDING || g_ai.status == AiStatus::SPEAKING)) {
            uiNxAiDrawMeter(g_ai);
        }

        if (!g_draggingSlider && !g_updatePromptOpen && g_dirty) {
            g_dirty = false;
            redrawActivePage(fetching);
        }
    }

    delay(5);
}
