#pragma once
#include "types.h"

void loadDefaultRadioStations(DeviceConfig& cfg);
void saveRadioStations(const DeviceConfig& cfg);

void loadConfig(DeviceConfig& cfg);
void saveConfig(const DeviceConfig& cfg);
bool needsSetup(const DeviceConfig& cfg);
bool upsertSavedWifi(DeviceConfig& cfg, const char* ssid, const char* pass, bool makePrimary = true);
bool removeSavedWifi(DeviceConfig& cfg, uint8_t idx);

void runSetupPortal(DeviceConfig& cfg);
