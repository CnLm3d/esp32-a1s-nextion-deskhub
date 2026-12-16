#pragma once
#include "types.h"
#include <stdint.h>

void uiNxSplashRun();
void uiNxSplashStatus(const char* subText);
void uiNxDrawPortalScreen(const char* apName, const char* ipStr);
void uiNxDrawWifiWarnScreen(const char* detailText, uint8_t secsLeft, uint8_t totalSecs, bool fullRedraw = true);
void uiNxDrawOtaScreen(uint8_t pct, const char* msg);
void uiNxDrawUpdatePrompt(const FirmwareUpdateInfo& upd, uint8_t focusBtn);

void uiNxClockEnter(const DeviceConfig& cfg, const WeatherData& wx);
void uiNxClockTick(const DeviceConfig& cfg, const WeatherData& wx, bool fetching);
void uiNxClockTriggerSlotMachine();

void uiNxWeatherDraw(const DeviceConfig& cfg, const WeatherData& wx, bool fetching);
void uiNxWeatherDrawHourly(const DeviceConfig& cfg, const WeatherData& wx, uint8_t dayIdx, bool fetching);

void uiNxMarketDraw(const DeviceConfig& cfg, const MarketData& mk, uint8_t focusRow, bool fetching);
void uiNxMarketUpdateHighlight(const MarketData& mk, uint8_t prevRow, uint8_t newRow);

void uiNxWorldDraw(const DeviceConfig& cfg, bool fetching);

void uiNxAlarmDraw(const DeviceConfig& cfg, int8_t editIdx, uint8_t editField, bool fetching);
void uiNxAlarmRingingDraw(const AlarmItem& alarm, bool invertPhase, bool fullRedraw = true, const char* soundSub = nullptr);

void uiNxNewsDraw(const NewsData& news, uint8_t itemIdx, bool fetching);

void uiNxMusicDraw(const DeviceConfig& cfg, const RadioState& radio, uint8_t selectedStationIdx, bool fetching);
void uiNxMusicDrawMeter(const RadioState& radio);
void uiNxMusicDrawVolume(uint8_t volume);
void uiNxDrawVolumeBanner(uint8_t volume);
void uiNxDrawStatusBanner(const char* text, uint16_t accentCol);

void uiNxMenuDraw(const DeviceConfig& cfg, bool hasUpdate);
void uiNxSettingsDraw(const DeviceConfig& cfg, const FirmwareUpdateInfo& upd);
void uiNxNightDraw(const DeviceConfig& cfg, const WeatherData& wx);

void uiNxAiDraw(const DeviceConfig& cfg, const AiState& ai, int16_t scrollLine);
void uiNxAiDrawMeter(const AiState& ai);
