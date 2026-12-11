#include "light_sensor.h"
#include "config.h"
#ifdef DISPLAY_TJC_480X272
#include "tjc_display.h"
#endif
#include <Arduino.h>
#include <math.h>

namespace {
#ifdef DISPLAY_TJC_480X272
uint8_t g_tjcLastPct = 255;
#endif
#ifdef CYD_2432S028R
constexpr uint32_t LDR_SAMPLE_MS = 250UL;
constexpr uint32_t BL_RAMP_MS = 30UL;
constexpr uint32_t DARK_DEBOUNCE_MS = 15000UL;
constexpr uint32_t BRIGHT_DEBOUNCE_MS = 4000UL;

float g_emaRaw = 300.0f;
uint16_t g_lastRaw = 300;
uint8_t g_lightPct = 80;
uint8_t g_curPwm = 255;
uint8_t g_targetPwm = 255;
uint32_t g_lastSampleMs = 0;
uint32_t g_lastRampMs = 0;
uint32_t g_darkSinceMs = 0;
uint32_t g_brightSinceMs = 0;
bool g_darkSustained = false;
bool g_brightSustained = true;

uint16_t readLdrBurst() {
    uint32_t sum = 0;
    for (int i = 0; i < 8; ++i) {
        sum += analogRead(CYD_LDR_PIN);
    }
    return static_cast<uint16_t>(sum / 8U);
}

void updateLightFromEma() {
    // CYD LDR is pulled up to 3.3V: lower ADC = brighter light, higher ADC = darker
    const float d = constrain((g_emaRaw - 60.0f) / 3140.0f, 0.0f, 1.0f);
    const float lightNorm = powf(1.0f - d, 1.6f);
    g_lightPct = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(lightNorm * 100.0f)), 0, 100));
}
#endif
} // namespace

void ldrInit() {
#ifdef CYD_2432S028R
    pinMode(CYD_LDR_PIN, INPUT);
    analogReadResolution(12);
    analogSetPinAttenuation(CYD_LDR_PIN, ADC_11db);
    g_lastRaw = readLdrBurst();
    g_emaRaw = static_cast<float>(g_lastRaw);
    updateLightFromEma();
    g_curPwm = 255;
    g_targetPwm = 255;
    ledcWrite(CYD_BL_PIN, g_curPwm);
#endif
}

void ldrTick(uint32_t nowMs, const DeviceConfig& cfg, bool isNightPage) {
#ifdef CYD_2432S028R
    if ((nowMs - g_lastSampleMs) >= LDR_SAMPLE_MS || g_lastSampleMs == 0) {
        g_lastSampleMs = nowMs;
        g_lastRaw = readLdrBurst();
        g_emaRaw = (0.18f * static_cast<float>(g_lastRaw)) + (0.82f * g_emaRaw);
        updateLightFromEma();

        if (g_lightPct <= 10) {
            if (g_darkSinceMs == 0) g_darkSinceMs = nowMs;
            if ((nowMs - g_darkSinceMs) >= DARK_DEBOUNCE_MS) g_darkSustained = true;
            g_brightSinceMs = 0;
            g_brightSustained = false;
        } else if (g_lightPct >= 28) {
            if (g_brightSinceMs == 0) g_brightSinceMs = nowMs;
            if ((nowMs - g_brightSinceMs) >= BRIGHT_DEBOUNCE_MS) g_brightSustained = true;
            g_darkSinceMs = 0;
            g_darkSustained = false;
        } else {
            g_darkSinceMs = 0;
            g_brightSinceMs = 0;
        }
    }

    const uint8_t minPct = constrain(cfg.ldrMinBri, 5, 60);
    const uint8_t maxPct = constrain(cfg.ldrMaxBri, max<uint8_t>(40, minPct + 10), 100);
    const uint8_t minPwm = static_cast<uint8_t>((static_cast<uint16_t>(minPct) * 255U) / 100U);
    const uint8_t maxPwm = static_cast<uint8_t>((static_cast<uint16_t>(maxPct) * 255U) / 100U);

    if (isNightPage) {
        g_targetPwm = min<uint8_t>(24, max<uint8_t>(8, minPwm));
        if (g_curPwm > g_targetPwm) {
            g_curPwm = g_targetPwm;
            ledcWrite(CYD_BL_PIN, g_curPwm);
        }
    } else if (cfg.ldrEnabled) {
        const float norm = static_cast<float>(g_lightPct) / 100.0f;
        g_targetPwm = static_cast<uint8_t>(lroundf(static_cast<float>(minPwm) + norm * static_cast<float>(maxPwm - minPwm)));
    } else {
        g_targetPwm = max<uint8_t>(25, maxPwm);
    }

    if ((nowMs - g_lastRampMs) >= BL_RAMP_MS) {
        g_lastRampMs = nowMs;
        if (g_curPwm != g_targetPwm) {
            const int diff = static_cast<int>(g_targetPwm) - static_cast<int>(g_curPwm);
            const int step = constrain(diff / 8, -4, 4);
            if (step != 0) {
                g_curPwm = static_cast<uint8_t>(static_cast<int>(g_curPwm) + step);
            } else {
                g_curPwm = static_cast<uint8_t>(static_cast<int>(g_curPwm) + ((diff > 0) ? 1 : -1));
            }
            ledcWrite(CYD_BL_PIN, g_curPwm);
        }
    }
#elif defined(DISPLAY_TJC_480X272)
    (void)nowMs;
    const uint8_t userPct = constrain(cfg.screenBrightness, 10, 100);
    const uint8_t targetPct = isNightPage ? min<uint8_t>(15, userPct) : userPct;
    if (targetPct != g_tjcLastPct) {
        g_tjcLastPct = targetPct;
        const uint8_t bri255 = static_cast<uint8_t>((static_cast<uint16_t>(targetPct) * 255U + 50U) / 100U);
        tjcSetBrightness(bri255);
    }
#else
    (void)nowMs;
    (void)cfg;
    (void)isNightPage;
#endif
}

bool ldrIsSupported() {
#ifdef CYD_2432S028R
    return true;
#else
    return false;
#endif
}

uint16_t ldrGetRaw() {
#ifdef CYD_2432S028R
    return g_lastRaw;
#else
    return 0;
#endif
}

uint8_t ldrGetLightPercent() {
#ifdef CYD_2432S028R
    return g_lightPct;
#else
    return 100;
#endif
}

uint8_t ldrGetBacklightPercent() {
#ifdef CYD_2432S028R
    return static_cast<uint8_t>((static_cast<uint16_t>(g_curPwm) * 100U + 127U) / 255U);
#elif defined(DISPLAY_TJC_480X272)
    return (g_tjcLastPct <= 100) ? g_tjcLastPct : 100;
#else
    return 100;
#endif
}

bool ldrIsDarkSustained() {
#ifdef CYD_2432S028R
    return g_darkSustained;
#else
    return false;
#endif
}

bool ldrIsBrightSustained() {
#ifdef CYD_2432S028R
    return g_brightSustained;
#else
    return true;
#endif
}
