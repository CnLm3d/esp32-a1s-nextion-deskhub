#pragma once
#include "types.h"

void netInit(const DeviceConfig& cfg);
void netUpdateConfig(const DeviceConfig& cfg);
void netStartTask();
void netPause(bool paused);

using OtaProgressCb = void (*)(uint8_t pct, const char* msg);

void netRequestWeatherRefresh();
void netRequestNewsRefresh(uint8_t topicIdx);
void netRequestMarketRefresh();
void netRequestTimeSync();
void netRequestUpdateCheck(bool manual = false);

bool netCopyWeather(WeatherData& out);
bool netCopyNews(NewsData& out);
bool netCopyMarket(MarketData& out);
bool netCopyUpdateInfo(FirmwareUpdateInfo& out);
bool netPerformGithubOta(const char* url, OtaProgressCb cb);
bool netIsFetching();
int netGetRssi();
bool netIsWifiConnected();

const char* wmoToTurkish(int code);
