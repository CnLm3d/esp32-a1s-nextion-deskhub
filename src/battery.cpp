#include "battery.h"
#include "config.h"
#include <Arduino.h>

namespace {
bool g_enabled = false;
bool g_hasReading = false;
float g_voltage = 0.0f;
uint8_t g_percent = 0;
uint32_t g_lastSampleMs = 0;

uint8_t voltageToPercent(float v) {
    if (v <= 3.20f) return 0;
    if (v >= 4.20f) return 100;
    const float pct = (v - 3.20f) * 100.0f / (4.20f - 3.20f);
    return static_cast<uint8_t>(constrain(static_cast<int>(pct + 0.5f), 0, 100));
}

void sampleNow() {
#if defined(CYD_2432S028R) || defined(ESP_MUSE_PROTO)
#ifdef CYD_2432S028R
    constexpr int8_t BAT_ADC_PIN = CYD_BAT_ADC_PIN;
#else
    constexpr int8_t BAT_ADC_PIN = MUSE_BAT_ADC_PIN;
#endif
    if (!g_enabled) {
        g_hasReading = false;
        g_voltage = 0.0f;
        g_percent = 0;
        return;
    }
    uint32_t sumMv = 0;
    for (int i = 0; i < 8; ++i) {
        sumMv += analogReadMilliVolts(BAT_ADC_PIN);
    }
    const float rawV = (static_cast<float>(sumMv) / 8.0f) * 2.0f / 1000.0f;
    if (rawV < 2.20f) {
        // Floating / unconnected GPIO 35 or USB-only operation without divider
        g_hasReading = false;
        g_voltage = rawV;
        g_percent = 0;
        return;
    }
    if (!g_hasReading) {
        g_voltage = rawV;
    } else {
        g_voltage = 0.30f * rawV + 0.70f * g_voltage;
    }
    g_hasReading = true;
    g_percent = voltageToPercent(g_voltage);
#else
    g_hasReading = false;
    g_voltage = 0.0f;
    g_percent = 0;
#endif
}
} // namespace

void batteryInit(bool enabled) {
    g_enabled = enabled;
#if defined(CYD_2432S028R) || defined(ESP_MUSE_PROTO)
#ifdef CYD_2432S028R
    constexpr int8_t BAT_ADC_PIN = CYD_BAT_ADC_PIN;
#else
    constexpr int8_t BAT_ADC_PIN = MUSE_BAT_ADC_PIN;
#endif
    pinMode(BAT_ADC_PIN, INPUT);
    analogSetPinAttenuation(BAT_ADC_PIN, ADC_11db);
#endif
    sampleNow();
    g_lastSampleMs = millis();
}

void batterySetEnabled(bool enabled) {
    g_enabled = enabled;
    g_hasReading = false;
    sampleNow();
    g_lastSampleMs = millis();
}

bool batteryIsEnabled() {
    return g_enabled;
}

void batteryTick(uint32_t nowMs) {
    if (!g_enabled) return;
    if ((nowMs - g_lastSampleMs) >= 2000UL) {
        g_lastSampleMs = nowMs;
        sampleNow();
    }
}

float batteryGetVoltage() {
    return g_voltage;
}

uint8_t batteryGetPercent() {
    return g_percent;
}

bool batteryHasReading() {
    return g_enabled && g_hasReading;
}
