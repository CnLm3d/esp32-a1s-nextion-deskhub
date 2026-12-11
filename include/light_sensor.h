#pragma once
#include "types.h"
#include <stdint.h>

void ldrInit();
void ldrTick(uint32_t nowMs, const DeviceConfig& cfg, bool isNightPage);
bool ldrIsSupported();
uint16_t ldrGetRaw();
uint8_t ldrGetLightPercent();
uint8_t ldrGetBacklightPercent();
bool ldrIsDarkSustained();
bool ldrIsBrightSustained();
