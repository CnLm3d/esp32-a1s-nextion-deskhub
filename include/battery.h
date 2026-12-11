#pragma once
#include <stdint.h>

void batteryInit(bool enabled);
void batterySetEnabled(bool enabled);
bool batteryIsEnabled();
void batteryTick(uint32_t nowMs);
float batteryGetVoltage();
uint8_t batteryGetPercent();
bool batteryHasReading();
