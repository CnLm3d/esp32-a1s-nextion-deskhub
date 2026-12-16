#include "led_strip.h"
#include "ai_assistant.h"
#include "config.h"

#if !ENABLE_WLED

void ledInit(const DeviceConfig&) {}
void ledUpdateConfig(const DeviceConfig&) {}
void ledTriggerTest() {}
void ledShowOtaProgress(uint8_t) {}
void ledTick(uint32_t, const DeviceConfig&, PageId, bool,
             const PomodoroState&, const RadioState&,
             const WeatherData&, const MarketData&, uint8_t, bool) {}

#else

#include <Arduino.h>
#include <esp32-hal-rmt.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace {
constexpr float TWO_PI_F = 6.2831853f;

uint8_t g_ledCount = DEFAULT_LED_COUNT;
uint8_t g_activePin = 0;
bool g_rmtReady = false;
int g_rmtPin = -1;
bool g_rgbReady = false;

uint8_t g_pixels[MAX_LED_COUNT][3]{};
uint8_t g_lastPixels[MAX_LED_COUNT][3]{};
bool g_hasSentOnce = false;
rmt_data_t g_rmtSymbols[MAX_LED_COUNT * 24]{};

// Effect state buffers
uint8_t g_heat[MAX_LED_COUNT]{};
uint8_t g_twinkle[MAX_LED_COUNT]{};

uint32_t g_lastTickMs = 0;
uint32_t g_testUntilMs = 0;
uint32_t g_fxStepMs = 0;
uint16_t g_fxPhase = 0;
float g_vuDispL = 0.0f;
float g_vuDispR = 0.0f;
float g_vuPeakHoldL = 0.0f;
float g_vuPeakHoldR = 0.0f;

uint8_t sanitizeLedPin(uint8_t reqPin) {
#ifdef CYD_2432S028R
    if (reqPin == 0 || reqPin == 27 || reqPin == 22 || reqPin == 4) {
        return reqPin;
    }
    return DEFAULT_CYD_LED_PIN;
#elif defined(ESP_MUSE_PROTO)
    if (reqPin == 22 || reqPin == 27 || reqPin == 13) {
        return reqPin;
    }
    return DEFAULT_LED_PIN;
#elif defined(ESP32_A1S_AUDIOKIT)
    if (reqPin == 19 || reqPin == 13 || reqPin == 14 || reqPin == 4) {
        return reqPin;
    }
    return DEFAULT_LED_PIN;
#else
    return (reqPin == 0) ? DEFAULT_LED_PIN : reqPin;
#endif
}

void configureLedOutput(uint8_t reqPin) {
    const uint8_t nextPin = sanitizeLedPin(reqPin);
    if (nextPin == g_activePin && (g_rmtReady || g_rgbReady)) {
        return;
    }

    if (g_rmtReady && g_rmtPin >= 0) {
        rmtDeinit(g_rmtPin);
        g_rmtReady = false;
        g_rmtPin = -1;
    }

#ifdef CYD_2432S028R
    if (nextPin == 0) {
        ledcAttach(CYD_LED_R, 5000, 8);
        ledcAttach(CYD_LED_G, 5000, 8);
        ledcAttach(CYD_LED_B, 5000, 8);
        ledcWrite(CYD_LED_R, 255);
        ledcWrite(CYD_LED_G, 255);
        ledcWrite(CYD_LED_B, 255);
        g_rgbReady = true;
        g_activePin = 0;
        g_hasSentOnce = false;
        return;
    }
    if (g_rgbReady) {
        ledcWrite(CYD_LED_R, 255);
        ledcWrite(CYD_LED_G, 255);
        ledcWrite(CYD_LED_B, 255);
        if (nextPin == CYD_LED_R) {
            ledcDetach(CYD_LED_R);
            g_rgbReady = false;
        }
    }
#endif

    g_rmtReady = rmtInit(nextPin, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, 10000000UL);
    if (g_rmtReady) {
        rmtSetEOT(nextPin, 0);
        g_rmtPin = nextPin;
    } else {
        g_rmtPin = -1;
    }
    g_activePin = nextPin;
    g_hasSentOnce = false;
}

void clearPixels() {
    memset(g_pixels, 0, sizeof(g_pixels));
}

void setPixel(uint8_t idx, uint8_t r, uint8_t g, uint8_t b, uint8_t briPct) {
    if (idx >= g_ledCount) return;
    const uint16_t scale = constrain(briPct, 0, 80);
    g_pixels[idx][0] = static_cast<uint8_t>((static_cast<uint16_t>(r) * scale) / 100U);
    g_pixels[idx][1] = static_cast<uint8_t>((static_cast<uint16_t>(g) * scale) / 100U);
    g_pixels[idx][2] = static_cast<uint8_t>((static_cast<uint16_t>(b) * scale) / 100U);
}

void setPixelRaw(uint8_t idx, uint8_t r, uint8_t g, uint8_t b) {
    if (idx >= g_ledCount) return;
    g_pixels[idx][0] = r;
    g_pixels[idx][1] = g;
    g_pixels[idx][2] = b;
}

void fillAll(uint8_t r, uint8_t g, uint8_t b, uint8_t briPct) {
    for (uint8_t i = 0; i < g_ledCount; ++i) {
        setPixel(i, r, g, b, briPct);
    }
}

void fadeAll(uint8_t decayDiv256) {
    for (uint8_t i = 0; i < g_ledCount; ++i) {
        g_pixels[i][0] = static_cast<uint8_t>((static_cast<uint16_t>(g_pixels[i][0]) * decayDiv256) >> 8);
        g_pixels[i][1] = static_cast<uint8_t>((static_cast<uint16_t>(g_pixels[i][1]) * decayDiv256) >> 8);
        g_pixels[i][2] = static_cast<uint8_t>((static_cast<uint16_t>(g_pixels[i][2]) * decayDiv256) >> 8);
    }
}

void hsvToRgb(uint8_t h, uint8_t& r, uint8_t& g, uint8_t& b) {
    const uint8_t region = h / 43;
    const uint8_t rem = (h - region * 43) * 6;
    const uint8_t q = 255 - rem;
    const uint8_t t = rem;
    switch (region) {
        case 0:  r = 255; g = t;   b = 0;   break;
        case 1:  r = q;   g = 255; b = 0;   break;
        case 2:  r = 0;   g = 255; b = t;   break;
        case 3:  r = 0;   g = q;   b = 255; break;
        case 4:  r = t;   g = 0;   b = 255; break;
        default: r = 255; g = 0;   b = q;   break;
    }
}

void flushPixels(bool force = false) {
    const size_t bytesUsed = static_cast<size_t>(g_ledCount) * 3U;
    if (!force && g_hasSentOnce && memcmp(g_pixels, g_lastPixels, bytesUsed) == 0) {
        return;
    }
    memcpy(g_lastPixels, g_pixels, bytesUsed);
    g_hasSentOnce = true;

#ifdef CYD_2432S028R
    if (g_activePin == 0) {
        uint8_t r = 0, g = 0, b = 0;
        for (uint8_t i = 0; i < g_ledCount; ++i) {
            if (g_pixels[i][0] > r) r = g_pixels[i][0];
            if (g_pixels[i][1] > g) g = g_pixels[i][1];
            if (g_pixels[i][2] > b) b = g_pixels[i][2];
        }
        ledcWrite(CYD_LED_R, 255 - r);
        ledcWrite(CYD_LED_G, 255 - g);
        ledcWrite(CYD_LED_B, 255 - b);
        return;
    }
#endif

    if (!g_rmtReady || g_rmtPin < 0) return;

    // WS2812B uses GRB byte order, MSB first, 100ns RMT tick (10 MHz)
    size_t s = 0;
    for (uint8_t i = 0; i < g_ledCount; ++i) {
        const uint8_t grb[3] = {g_pixels[i][1], g_pixels[i][0], g_pixels[i][2]};
        for (uint8_t c = 0; c < 3; ++c) {
            const uint8_t byteVal = grb[c];
            for (int8_t bit = 7; bit >= 0; --bit) {
                if ((byteVal >> bit) & 0x01U) {
                    g_rmtSymbols[s].duration0 = 8;
                    g_rmtSymbols[s].level0 = 1;
                    g_rmtSymbols[s].duration1 = 4;
                    g_rmtSymbols[s].level1 = 0;
                } else {
                    g_rmtSymbols[s].duration0 = 4;
                    g_rmtSymbols[s].level0 = 1;
                    g_rmtSymbols[s].duration1 = 8;
                    g_rmtSymbols[s].level1 = 0;
                }
                ++s;
            }
        }
    }
    rmtWrite(g_rmtPin, g_rmtSymbols, static_cast<size_t>(g_ledCount) * 24U, 40);
}

void renderRadioVu(const RadioState& radio, uint8_t bri) {
    const float targetL = static_cast<float>(min<uint8_t>(100, radio.vuLeft));
    const float targetR = static_cast<float>(min<uint8_t>(100, radio.vuRight));

    g_vuDispL = (targetL > g_vuDispL)
        ? (g_vuDispL + (targetL - g_vuDispL) * 0.65f)
        : max(targetL, g_vuDispL - max(1.8f, (g_vuDispL - targetL) * 0.35f));
    g_vuDispR = (targetR > g_vuDispR)
        ? (g_vuDispR + (targetR - g_vuDispR) * 0.65f)
        : max(targetR, g_vuDispR - max(1.8f, (g_vuDispR - targetR) * 0.35f));

    if (g_vuDispL >= g_vuPeakHoldL) g_vuPeakHoldL = g_vuDispL;
    else g_vuPeakHoldL = max(0.0f, g_vuPeakHoldL - 1.1f);

    if (g_vuDispR >= g_vuPeakHoldR) g_vuPeakHoldR = g_vuDispR;
    else g_vuPeakHoldR = max(0.0f, g_vuPeakHoldR - 1.1f);

    clearPixels();
    if (g_ledCount <= 1) {
        const float lv = max(g_vuDispL, g_vuDispR);
        const uint8_t dynBri = static_cast<uint8_t>(constrain(static_cast<int>(max(6.0f, (lv * static_cast<float>(bri)) / 100.0f)), 6, 80));
        if (lv < 45.0f) setPixel(0, 30, 235, 90, dynBri);
        else if (lv < 80.0f) setPixel(0, 255, 160, 0, dynBri);
        else setPixel(0, 255, 30, 30, dynBri);
        return;
    }

    const uint8_t halfL = g_ledCount / 2;
    const uint8_t halfR = g_ledCount - halfL;

    auto drawHalf = [bri](int startIdx, int stepDir, uint8_t count, float levelPct, float peakPct) {
        if (count == 0) return;
        const float litExact = (levelPct * static_cast<float>(count)) / 100.0f;
        const uint8_t fullCount = static_cast<uint8_t>(min<int>(count, static_cast<int>(litExact)));
        const float frac = litExact - static_cast<float>(fullCount);

        auto colorForPos = [](uint8_t k, uint8_t n, uint8_t& r, uint8_t& g, uint8_t& b) {
            const float pos = (n > 1) ? (static_cast<float>(k) / static_cast<float>(n - 1)) : 0.0f;
            if (pos < 0.50f) {
                const float t = pos / 0.50f;
                r = static_cast<uint8_t>(30 + t * 225.0f);
                g = static_cast<uint8_t>(235 - t * 65.0f);
                b = static_cast<uint8_t>(90 * (1.0f - t));
            } else {
                const float t = (pos - 0.50f) / 0.50f;
                r = 255;
                g = static_cast<uint8_t>(170 * (1.0f - t) + 25 * t);
                b = static_cast<uint8_t>(20 * t);
            }
        };

        for (uint8_t k = 0; k < fullCount; ++k) {
            uint8_t r, g, b;
            colorForPos(k, count, r, g, b);
            setPixel(static_cast<uint8_t>(startIdx + static_cast<int>(k) * stepDir), r, g, b, bri);
        }
        if (fullCount < count && frac > 0.08f) {
            uint8_t r, g, b;
            colorForPos(fullCount, count, r, g, b);
            const uint8_t tipBri = static_cast<uint8_t>(max<int>(3, static_cast<int>(static_cast<float>(bri) * frac)));
            setPixel(static_cast<uint8_t>(startIdx + static_cast<int>(fullCount) * stepDir), r, g, b, tipBri);
        }
        if (peakPct >= 4.0f) {
            const uint8_t pkIdx = static_cast<uint8_t>(min<int>(count - 1, static_cast<int>((peakPct * static_cast<float>(count - 1)) / 100.0f + 0.5f)));
            setPixel(static_cast<uint8_t>(startIdx + static_cast<int>(pkIdx) * stepDir), 255, 220, 180, bri);
        }
    };

    // Center-out stereo: Left expands [halfL-1 .. 0], Right expands [halfL .. g_ledCount-1]
    drawHalf(static_cast<int>(halfL) - 1, -1, halfL, g_vuDispL, g_vuPeakHoldL);
    drawHalf(static_cast<int>(halfL), 1, halfR, g_vuDispR, g_vuPeakHoldR);
}

void renderNightAmberBreath(uint32_t nowMs) {
    const float wave = 0.5f * (1.0f - cosf((static_cast<float>(nowMs % 4000UL) / 4000.0f) * TWO_PI_F));
    const uint8_t r = static_cast<uint8_t>(10 + wave * 58.0f);
    const uint8_t g = static_cast<uint8_t>(3 + wave * 20.0f);
    for (uint8_t i = 0; i < g_ledCount; ++i) {
        setPixelRaw(i, r, g, 0);
    }
}

void renderAlarmLightning(uint32_t nowMs, uint8_t bri) {
    const uint32_t t = nowMs % 1100UL;
    const uint8_t alertBri = max<uint8_t>(bri, 65);
    const uint8_t half = max<uint8_t>(1, g_ledCount / 2);
    clearPixels();

    if (t < 65) {
        for (uint8_t i = 0; i < g_ledCount; ++i) {
            if (i <= half) setPixel(i, 255, 255, 255, alertBri);
            else setPixel(i, 140, 200, 255, alertBri);
        }
    } else if (t < 125) {
        fillAll(18, 8, 45, alertBri);
    } else if (t < 205) {
        fillAll(255, 255, 255, alertBri);
    } else if (t < 350) {
        const uint8_t phase = static_cast<uint8_t>((t / 35UL) & 1U);
        for (uint8_t i = 0; i < g_ledCount; ++i) {
            if (((i + phase) & 1U) == 0) setPixel(i, 210, 235, 255, alertBri);
            else setPixel(i, 255, 35, 35, alertBri);
        }
    } else if (t >= 420 && t < 485) {
        for (uint8_t i = half; i < g_ledCount; ++i) {
            setPixel(i, 190, 230, 255, alertBri);
        }
    } else if (t >= 485) {
        const float decay = 1.0f - static_cast<float>(t - 485UL) / 615.0f;
        const uint8_t rBri = static_cast<uint8_t>(alertBri * decay);
        fillAll(70, 10, 40, rBri);
    }
}

void renderWeatherEffect(uint32_t nowMs, const WeatherData& wx, uint8_t bri) {
    const uint8_t baseBri = max<uint8_t>(12, bri);
    if (!wx.valid) {
        const float w = 0.25f + 0.75f * 0.5f * (1.0f - cosf((static_cast<float>(nowMs % 2000UL) / 2000.0f) * TWO_PI_F));
        fillAll(45, 175, 255, max<uint8_t>(6, static_cast<uint8_t>(baseBri * w)));
        return;
    }

    if (wx.wmoCode <= 1) {
        if (wx.isDay) {
            const float mid = (g_ledCount - 1) * 0.5f;
            for (uint8_t i = 0; i < g_ledCount; ++i) {
                const float dist = fabsf(static_cast<float>(i) - mid);
                const float shimmer = 0.45f + 0.55f * (0.5f + 0.5f * cosf(nowMs * 0.0045f - dist * 0.6f));
                setPixel(i, 255, 185, 22, max<uint8_t>(8, static_cast<uint8_t>(baseBri * shimmer)));
            }
        } else {
            const float w = 0.25f + 0.75f * 0.5f * (1.0f - cosf((static_cast<float>(nowMs % 3200UL) / 3200.0f) * TWO_PI_F));
            fillAll(100, 145, 255, max<uint8_t>(6, static_cast<uint8_t>(baseBri * w)));
        }
        return;
    }

    if (wx.wmoCode <= 48) {
        for (uint8_t i = 0; i < g_ledCount; ++i) {
            const float wave = 0.30f + 0.70f * (0.5f + 0.5f * sinf(nowMs * 0.0025f - i * 0.55f));
            setPixel(i, 130, 195, 255, max<uint8_t>(6, static_cast<uint8_t>(baseBri * wave)));
        }
        return;
    }

    if ((wx.wmoCode >= 71 && wx.wmoCode <= 77) || wx.wmoCode == 85 || wx.wmoCode == 86) {
        const uint32_t step = nowMs / 160UL;
        const uint8_t sparkA = static_cast<uint8_t>((step * 3UL + 1UL) % g_ledCount);
        const uint8_t sparkB = static_cast<uint8_t>((step * 7UL + 3UL) % g_ledCount);
        const uint8_t sparkC = static_cast<uint8_t>((step * 11UL + 5UL) % g_ledCount);
        for (uint8_t i = 0; i < g_ledCount; ++i) {
            if (i == sparkA || i == sparkB || i == sparkC) setPixel(i, 255, 255, 255, baseBri);
            else setPixel(i, 140, 175, 220, max<uint8_t>(6, baseBri / 3));
        }
        return;
    }

    if (wx.wmoCode >= 95) {
        const uint32_t cyc = nowMs % 1800UL;
        if (cyc < 60 || (cyc >= 120 && cyc < 185)) {
            fillAll(240, 245, 255, max<uint8_t>(baseBri, 60));
        } else {
            fillAll(55, 18, 110, max<uint8_t>(8, baseBri / 2));
        }
        return;
    }

    const uint32_t rStep = nowMs / 130UL;
    const uint8_t dropA = static_cast<uint8_t>(rStep % g_ledCount);
    const uint8_t dropB = static_cast<uint8_t>((rStep + max<uint8_t>(1, g_ledCount / 3)) % g_ledCount);
    for (uint8_t i = 0; i < g_ledCount; ++i) {
        if (i == dropA || i == dropB) setPixel(i, 60, 210, 255, baseBri);
        else setPixel(i, 12, 42, 145, max<uint8_t>(6, baseBri / 3));
    }
}

void renderMarketEffect(uint32_t nowMs, const MarketData& mk, uint8_t focusRow, uint8_t bri) {
    const uint8_t active = focusRow % 5;
    const float chgs[5] = {mk.usdChg, mk.eurChg, mk.gbpChg, mk.gramChg, mk.onsChg};
    const float chg = chgs[active];
    const uint8_t mBri = max<uint8_t>(12, bri);
    const float span = static_cast<float>(g_ledCount);
    const float halfSpan = span * 0.5f;

    if (chg > 0.005f) {
        const float pos = fmodf(static_cast<float>(nowMs) * 0.0055f * max(1.0f, span / 5.0f), span);
        for (uint8_t i = 0; i < g_ledCount; ++i) {
            float d = fabsf(static_cast<float>(i) - pos);
            if (d > halfSpan) d = span - d;
            const float w = max(0.18f, 1.0f - d * 0.45f);
            setPixel(i, 20, 240, 75, max<uint8_t>(5, static_cast<uint8_t>(mBri * w)));
        }
    } else if (chg < -0.005f) {
        const float pos = (span - 1.0f) - fmodf(static_cast<float>(nowMs) * 0.0055f * max(1.0f, span / 5.0f), span);
        for (uint8_t i = 0; i < g_ledCount; ++i) {
            float d = fabsf(static_cast<float>(i) - pos);
            if (d > halfSpan) d = span - d;
            const float w = max(0.18f, 1.0f - d * 0.45f);
            setPixel(i, 255, 25, 25, max<uint8_t>(5, static_cast<uint8_t>(mBri * w)));
        }
    } else {
        const float pulse = 0.35f + 0.65f * 0.5f * (1.0f - cosf((static_cast<float>(nowMs % 1000UL) / 1000.0f) * TWO_PI_F));
        const uint8_t targetIdx = static_cast<uint8_t>((active * g_ledCount) / 5);
        for (uint8_t i = 0; i < g_ledCount; ++i) {
            if (i == targetIdx) setPixel(i, 255, 195, 30, max<uint8_t>(8, static_cast<uint8_t>(mBri * pulse)));
            else setPixel(i, 180, 130, 15, max<uint8_t>(5, mBri / 5));
        }
    }
}

void renderClockBreath(uint32_t nowMs, uint32_t ledColor, uint8_t bri) {
    const float phase = static_cast<float>(nowMs % 1000UL) / 1000.0f;
    const float breath = 0.14f + 0.86f * 0.5f * (1.0f - cosf(phase * TWO_PI_F));
    const uint8_t r = static_cast<uint8_t>((ledColor >> 16) & 0xFF);
    const uint8_t g = static_cast<uint8_t>((ledColor >> 8) & 0xFF);
    const uint8_t b = static_cast<uint8_t>(ledColor & 0xFF);
    fillAll(r, g, b, max<uint8_t>(4, static_cast<uint8_t>(bri * breath)));
}

// WLED-inspired standalone effects
void renderWledEffect(LedMode mode, uint32_t nowMs, uint32_t colorHex, uint8_t bri, uint8_t speed) {
    const uint8_t cr = static_cast<uint8_t>((colorHex >> 16) & 0xFF);
    const uint8_t cg = static_cast<uint8_t>((colorHex >> 8) & 0xFF);
    const uint8_t cb = static_cast<uint8_t>(colorHex & 0xFF);
    const float spd = constrain(speed, 10, 100) / 50.0f; // 0.2x .. 2.0x
    const uint32_t tScaled = static_cast<uint32_t>(nowMs * spd);

    switch (mode) {
        case LedMode::SOLID: {
            fillAll(cr, cg, cb, bri);
            break;
        }
        case LedMode::BREATHE: {
            const float w = 0.08f + 0.92f * 0.5f * (1.0f - cosf((static_cast<float>(tScaled % 2800UL) / 2800.0f) * TWO_PI_F));
            fillAll(cr, cg, cb, max<uint8_t>(3, static_cast<uint8_t>(bri * w)));
            break;
        }
        case LedMode::RAINBOW: {
            const uint8_t hue = static_cast<uint8_t>((tScaled / 16UL) & 0xFF);
            uint8_t r, g, b;
            hsvToRgb(hue, r, g, b);
            fillAll(r, g, b, bri);
            break;
        }
        case LedMode::RAINBOW_CYCLE: {
            const uint8_t baseHue = static_cast<uint8_t>((tScaled / 14UL) & 0xFF);
            for (uint8_t i = 0; i < g_ledCount; ++i) {
                uint8_t r, g, b;
                hsvToRgb(static_cast<uint8_t>(baseHue + (i * 256U) / g_ledCount), r, g, b);
                setPixel(i, r, g, b, bri);
            }
            break;
        }
        case LedMode::COLORWIPE: {
            const uint16_t stepMs = static_cast<uint16_t>(max(25.0f, 95.0f / spd));
            const uint16_t cycle = static_cast<uint16_t>(g_ledCount) * 2U;
            const uint16_t pos = static_cast<uint16_t>((nowMs / stepMs) % cycle);
            clearPixels();
            if (pos < g_ledCount) {
                for (uint8_t i = 0; i <= pos; ++i) setPixel(i, cr, cg, cb, bri);
            } else {
                const uint8_t offUpTo = static_cast<uint8_t>(pos - g_ledCount);
                for (uint8_t i = offUpTo + 1; i < g_ledCount; ++i) setPixel(i, cr, cg, cb, bri);
            }
            break;
        }
        case LedMode::SCANNER: {
            fadeAll(200);
            if (g_ledCount == 1) {
                setPixel(0, cr, cg, cb, bri);
            } else {
                const uint16_t period = (g_ledCount - 1) * 2U;
                const uint16_t stepMs = static_cast<uint16_t>(max(22.0f, 80.0f / spd));
                const uint16_t p = static_cast<uint16_t>((nowMs / stepMs) % period);
                const uint8_t idx = (p < g_ledCount) ? static_cast<uint8_t>(p)
                                                     : static_cast<uint8_t>(period - p);
                setPixel(idx, cr, cg, cb, bri);
            }
            break;
        }
        case LedMode::COMET: {
            fadeAll(190);
            const uint16_t stepMs = static_cast<uint16_t>(max(20.0f, 70.0f / spd));
            const uint8_t idx = static_cast<uint8_t>((nowMs / stepMs) % g_ledCount);
            setPixel(idx, cr, cg, cb, bri);
            break;
        }
        case LedMode::THEATER_CHASE: {
            const uint16_t stepMs = static_cast<uint16_t>(max(45.0f, 160.0f / spd));
            const uint8_t off = static_cast<uint8_t>((nowMs / stepMs) % 3U);
            clearPixels();
            for (uint8_t i = off; i < g_ledCount; i += 3) {
                setPixel(i, cr, cg, cb, bri);
            }
            break;
        }
        case LedMode::FIRE_2012: {
            const uint32_t interval = static_cast<uint32_t>(max(25.0f, 55.0f / spd));
            if ((nowMs - g_fxStepMs) >= interval) {
                g_fxStepMs = nowMs;
                for (uint8_t i = 0; i < g_ledCount; ++i) {
                    const uint8_t cool = static_cast<uint8_t>(rand() % (((55 * 10) / max<uint8_t>(1, g_ledCount)) + 2));
                    g_heat[i] = (g_heat[i] > cool) ? static_cast<uint8_t>(g_heat[i] - cool) : 0;
                }
                for (int k = g_ledCount - 1; k >= 2; --k) {
                    g_heat[k] = static_cast<uint8_t>((static_cast<uint16_t>(g_heat[k - 1]) + g_heat[k - 2] + g_heat[k - 2]) / 3U);
                }
                if ((rand() % 255) < 130) {
                    const uint8_t y = static_cast<uint8_t>(rand() % min<uint8_t>(3, g_ledCount));
                    g_heat[y] = static_cast<uint8_t>(min<int>(255, g_heat[y] + 150 + (rand() % 105)));
                }
            }
            for (uint8_t j = 0; j < g_ledCount; ++j) {
                const uint8_t t192 = static_cast<uint8_t>((static_cast<uint16_t>(g_heat[j]) * 191U) / 255U);
                const uint8_t ramp = static_cast<uint8_t>((t192 & 0x3F) << 2);
                uint8_t r = 0, g = 0, b = 0;
                if (t192 > 0x80) {
                    r = 255; g = 255; b = ramp;
                } else if (t192 > 0x40) {
                    r = 255; g = ramp; b = 0;
                } else {
                    r = ramp; g = 0; b = 0;
                }
                setPixel(j, r, g, b, bri);
            }
            break;
        }
        case LedMode::TWINKLE: {
            fadeAll(215);
            const uint32_t interval = static_cast<uint32_t>(max(35.0f, 110.0f / spd));
            if ((nowMs - g_fxStepMs) >= interval) {
                g_fxStepMs = nowMs;
                const uint8_t idx = static_cast<uint8_t>(rand() % g_ledCount);
                setPixel(idx, cr, cg, cb, bri);
            }
            break;
        }
        case LedMode::METEOR: {
            for (uint8_t i = 0; i < g_ledCount; ++i) {
                if ((rand() % 10) > 4) {
                    g_pixels[i][0] = static_cast<uint8_t>((static_cast<uint16_t>(g_pixels[i][0]) * 185U) >> 8);
                    g_pixels[i][1] = static_cast<uint8_t>((static_cast<uint16_t>(g_pixels[i][1]) * 185U) >> 8);
                    g_pixels[i][2] = static_cast<uint8_t>((static_cast<uint16_t>(g_pixels[i][2]) * 185U) >> 8);
                }
            }
            const uint32_t interval = static_cast<uint32_t>(max(22.0f, 65.0f / spd));
            if ((nowMs - g_fxStepMs) >= interval) {
                g_fxStepMs = nowMs;
                const uint8_t pos = static_cast<uint8_t>(g_fxPhase % (g_ledCount + 6));
                g_fxPhase = (g_fxPhase + 1) % (g_ledCount + 6);
                if (pos < g_ledCount) {
                    setPixel(pos, cr, cg, cb, bri);
                }
            }
            break;
        }
        case LedMode::AURORA: {
            for (uint8_t i = 0; i < g_ledCount; ++i) {
                const float a = sinf(tScaled * 0.0022f + i * 0.45f);
                const float bWave = cosf(tScaled * 0.0017f - i * 0.35f);
                const uint8_t r = static_cast<uint8_t>(constrain(static_cast<int>((bWave + 1.0f) * 65.0f), 0, 150));
                const uint8_t g = static_cast<uint8_t>(constrain(static_cast<int>((a + 1.0f) * 120.0f), 20, 255));
                const uint8_t b = static_cast<uint8_t>(constrain(static_cast<int>((1.0f - a * 0.5f) * 140.0f), 40, 255));
                setPixel(i, r, g, b, bri);
            }
            break;
        }
        case LedMode::STROBE: {
            const uint16_t stepMs = static_cast<uint16_t>(max(45.0f, 140.0f / spd));
            const uint8_t phase = static_cast<uint8_t>((nowMs / stepMs) % 4U);
            const uint8_t half = max<uint8_t>(1, g_ledCount / 2);
            clearPixels();
            if (phase == 0) {
                for (uint8_t i = 0; i < half; ++i) setPixel(i, 255, 18, 18, bri);
            } else if (phase == 2) {
                for (uint8_t i = half; i < g_ledCount; ++i) setPixel(i, 20, 95, 255, bri);
            }
            break;
        }
        default:
            break;
    }
}
} // namespace

void ledInit(const DeviceConfig& cfg) {
    g_ledCount = constrain(cfg.ledCount, 1, MAX_LED_COUNT);
    configureLedOutput(cfg.ledPin);
    clearPixels();
    flushPixels(true);
}

void ledUpdateConfig(const DeviceConfig& cfg) {
    g_ledCount = constrain(cfg.ledCount, 1, MAX_LED_COUNT);
    configureLedOutput(cfg.ledPin);
    clearPixels();
    g_hasSentOnce = false;
    flushPixels(true);
}

void ledTriggerTest() {
    g_testUntilMs = millis() + 2600UL;
}

void ledShowOtaProgress(uint8_t pct) {
    clearPixels();
    const uint8_t lit = static_cast<uint8_t>(min<int>(g_ledCount, (static_cast<int>(pct) * g_ledCount + 99) / 100));
    for (uint8_t i = 0; i < lit; ++i) {
        setPixel(i, 40, 140, 255, 45);
    }
    flushPixels(true);
}

void ledTick(uint32_t nowMs, const DeviceConfig& cfg, PageId page, bool alarmRinging,
             const PomodoroState& pomo, const RadioState& radio,
             const WeatherData& wx, const MarketData& mk, uint8_t marketFocusRow, bool wifiOk) {
    if ((nowMs - g_lastTickMs) < 25) return;
    g_lastTickMs = nowMs;

    // 1) Interactive rainbow test (2.6s)
    if (nowMs < g_testUntilMs) {
        const uint8_t baseHue = static_cast<uint8_t>((nowMs / 10) & 0xFF);
        for (uint8_t i = 0; i < g_ledCount; ++i) {
            uint8_t r, g, b;
            hsvToRgb(static_cast<uint8_t>(baseHue + (i * 256U) / g_ledCount), r, g, b);
            setPixel(i, r, g, b, max<uint8_t>(cfg.ledBrightness, 35));
        }
        flushPixels();
        return;
    }

    const uint8_t bri = constrain(cfg.ledBrightness, 10, 80);

    // 2) Disabled or explicit OFF
    if (!cfg.ledEnabled || cfg.ledMode == static_cast<uint8_t>(LedMode::OFF)) {
        clearPixels();
        flushPixels();
        return;
    }

    // 3) Alarm ringing -> Lightning bolt flash
    if (alarmRinging) {
        renderAlarmLightning(nowMs, bri);
        flushPixels();
        return;
    }

    const LedMode mode = static_cast<LedMode>(cfg.ledMode);
    if (mode == LedMode::NIGHT || page == PageId::NIGHT) {
        renderNightAmberBreath(nowMs);
        flushPixels();
        return;
    }

#ifdef ESP_MUSE_PROTO
    // 3b) AI Assistant active states override ambient WLED and auto-restore when idle
    const AiStatus aiSt = aiGetStatus();
    if (aiSt == AiStatus::RECORDING) {
        const uint8_t lv = aiGetAudioLevel();
        clearPixels();
        if (g_ledCount <= 1) {
            setPixel(0, 255, 25, 25, max<uint8_t>(12, static_cast<uint8_t>(18 + (lv * bri) / 100)));
        } else {
            const uint8_t halfL = g_ledCount / 2;
            const uint8_t halfR = g_ledCount - halfL;
            const uint8_t litL = max<uint8_t>(1, static_cast<uint8_t>((lv * halfL + 50) / 100));
            const uint8_t litR = max<uint8_t>(1, static_cast<uint8_t>((lv * halfR + 50) / 100));
            for (uint8_t k = 0; k < litL && k < halfL; ++k) setPixel(halfL - 1 - k, 255, 24, 24, bri);
            for (uint8_t k = 0; k < litR && k < halfR; ++k) setPixel(halfL + k, 255, 24, 24, bri);
        }
        flushPixels();
        return;
    }
    if (aiSt == AiStatus::THINKING) {
        clearPixels();
        if (g_ledCount <= 1) {
            const float w = 0.3f + 0.7f * (0.5f + 0.5f * sinf(nowMs * 0.008f));
            setPixel(0, 30, 180, 255, static_cast<uint8_t>(bri * w));
        } else {
            const uint16_t period = (g_ledCount - 1) * 2U;
            const uint16_t pos = static_cast<uint16_t>((nowMs / 65UL) % period);
            const uint8_t idx = (pos < g_ledCount) ? static_cast<uint8_t>(pos) : static_cast<uint8_t>(period - pos);
            setPixel(idx, 30, 190, 255, bri);
            if (idx > 0) setPixel(idx - 1, 15, 70, 160, max<uint8_t>(5, bri / 3));
            if (idx + 1 < g_ledCount) setPixel(idx + 1, 15, 70, 160, max<uint8_t>(5, bri / 3));
        }
        flushPixels();
        return;
    }
    if (aiSt == AiStatus::SPEAKING) {
        const uint8_t lv = aiGetAudioLevel();
        clearPixels();
        if (g_ledCount <= 1) {
            setPixel(0, 150, 80, 255, max<uint8_t>(14, static_cast<uint8_t>(20 + (lv * bri) / 100)));
        } else {
            const uint8_t halfL = g_ledCount / 2;
            const uint8_t halfR = g_ledCount - halfL;
            const uint8_t litL = max<uint8_t>(1, static_cast<uint8_t>((lv * halfL + 50) / 100));
            const uint8_t litR = max<uint8_t>(1, static_cast<uint8_t>((lv * halfR + 50) / 100));
            for (uint8_t k = 0; k < litL && k < halfL; ++k) setPixel(halfL - 1 - k, 120, 90, 255, bri);
            for (uint8_t k = 0; k < litR && k < halfR; ++k) setPixel(halfL + k, 120, 90, 255, bri);
        }
        flushPixels();
        return;
    }
#endif

    // 4) Radio playing -> always override with center-out stereo VU meter; auto-restore when stopped
    if (radio.isPlaying) {
        renderRadioVu(radio, bri);
        flushPixels();
        return;
    }
    g_vuDispL = 0.0f;
    g_vuDispR = 0.0f;
    g_vuPeakHoldL = 0.0f;
    g_vuPeakHoldR = 0.0f;

    // 5) Manual fixed / WLED effects
    if (mode == LedMode::RADIO_VU) {
        fillAll(20, 140, 180, max<uint8_t>(10, bri / 2));
        flushPixels();
        return;
    }
    if (mode != LedMode::AUTO) {
        renderWledEffect(mode, nowMs, cfg.ledColor, bri, cfg.ledSpeed);
        flushPixels();
        return;
    }

    // 6) AUTO smart state machine
    if (pomo.running && pomo.totalSec > 0) {
        clearPixels();
        if (pomo.onBreak) {
            const float wave = 0.45f + 0.55f * (0.5f + 0.5f * sinf(nowMs * 0.004f));
            const uint8_t bBri = static_cast<uint8_t>(bri * wave);
            fillAll(32, 180, 255, max<uint8_t>(8, bBri));
        } else {
            const uint32_t pct = (static_cast<uint32_t>(pomo.remainingSec) * 100UL) / pomo.totalSec;
            const uint8_t lit = static_cast<uint8_t>(max<uint32_t>(1, (pct * g_ledCount + 99) / 100));
            const bool critical = (pomo.remainingSec <= 10) && (((nowMs / 250) & 1U) == 0);
            for (uint8_t i = 0; i < min<uint8_t>(lit, g_ledCount); ++i) {
                if (pct > 50) setPixel(i, 35, 220, 95, bri);
                else if (pct > 20) setPixel(i, 255, 165, 0, bri);
                else if (!critical) setPixel(i, 255, 30, 30, bri);
            }
        }
        flushPixels();
        return;
    }

    if (!wifiOk) {
        clearPixels();
        if (g_ledCount == 1) {
            if (((nowMs / 250) & 1U) == 0) setPixel(0, 255, 170, 0, bri);
        } else {
            const uint16_t period = (g_ledCount - 1) * 2U;
            const uint16_t pos = static_cast<uint16_t>((nowMs / 120UL) % period);
            const uint8_t idx = (pos < g_ledCount) ? static_cast<uint8_t>(pos) : static_cast<uint8_t>(period - pos);
            setPixel(idx, 255, 170, 0, bri);
        }
        flushPixels();
        return;
    }

    if (page == PageId::WEATHER) {
        renderWeatherEffect(nowMs, wx, bri);
        flushPixels();
        return;
    }

    if (page == PageId::MARKET && mk.valid) {
        renderMarketEffect(nowMs, mk, marketFocusRow, bri);
        flushPixels();
        return;
    }

    renderClockBreath(nowMs, cfg.ledColor, bri);
    flushPixels();
}
#endif
