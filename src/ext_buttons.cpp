#include "ext_buttons.h"
#include "config.h"
#include <Arduino.h>

namespace {

constexpr uint32_t EXT_DEBOUNCE_MS = 25;
constexpr uint32_t EXT_HOLD_REPEAT_DELAY_MS = 450;
constexpr uint32_t EXT_HOLD_REPEAT_INTERVAL_MS = 180;

struct DebouncedBtn {
    uint8_t pin = BTN_PIN_DISABLED;
    bool stableDown = false;
    bool lastRaw = false;
    uint32_t rawChangeMs = 0;
    uint32_t downAtMs = 0;
    uint32_t lastRepeatMs = 0;

    void setPin(uint8_t newPin) {
        if (pin == newPin) return;
        pin = newPin;
        stableDown = false;
        lastRaw = false;
        rawChangeMs = millis();
        downAtMs = 0;
        lastRepeatMs = 0;
        if (pin != BTN_PIN_DISABLED) {
            // GPIO 34..39 are input-only without internal pull-up resistors
            pinMode(pin, (pin >= 34) ? INPUT : INPUT_PULLUP);
        }
    }

    int8_t poll(uint32_t nowMs) {
        if (pin == BTN_PIN_DISABLED) return 0;
        const bool raw = (digitalRead(pin) == LOW);
        if (raw != lastRaw) {
            lastRaw = raw;
            rawChangeMs = nowMs;
        }
        if ((nowMs - rawChangeMs) >= EXT_DEBOUNCE_MS && raw != stableDown) {
            stableDown = raw;
            if (stableDown) {
                downAtMs = nowMs;
                lastRepeatMs = nowMs;
                return 1;
            }
            return -1;
        }
        return 0;
    }

    bool pollRepeat(uint32_t nowMs) {
        if (pin == BTN_PIN_DISABLED || !stableDown) return false;
        if ((nowMs - downAtMs) >= EXT_HOLD_REPEAT_DELAY_MS &&
            (nowMs - lastRepeatMs) >= EXT_HOLD_REPEAT_INTERVAL_MS) {
            lastRepeatMs = nowMs;
            return true;
        }
        return false;
    }
};

DebouncedBtn g_btnVolUp;
DebouncedBtn g_btnVolDn;
DebouncedBtn g_btnPtt;

uint8_t sanitizeBtnPin(uint8_t req, const DeviceConfig& cfg, uint8_t usedA = BTN_PIN_DISABLED, uint8_t usedB = BTN_PIN_DISABLED) {
    if (!extBtnIsValidPin(req)) return BTN_PIN_DISABLED;
    if (cfg.ledEnabled && req == cfg.ledPin) return BTN_PIN_DISABLED;
    if (req == usedA || req == usedB) return BTN_PIN_DISABLED;
    return req;
}

} // namespace

bool extBtnIsValidPin(uint8_t pin) {
    return (pin == 36 || pin == 18 || pin == 5 || pin == 13 || pin == 14 || pin == 15 || pin == 23 || pin == 4);
}

void extButtonsApplyConfig(const DeviceConfig& cfg) {
    const uint8_t pUp = sanitizeBtnPin(cfg.btnVolUpPin, cfg);
    const uint8_t pDn = sanitizeBtnPin(cfg.btnVolDownPin, cfg, pUp);
    const uint8_t pPtt = sanitizeBtnPin(cfg.btnPttPin, cfg, pUp, pDn);
    g_btnVolUp.setPin(pUp);
    g_btnVolDn.setPin(pDn);
    g_btnPtt.setPin(pPtt);
}

ExtButtonEvents extButtonsPoll(uint32_t nowMs) {
    ExtButtonEvents ev{};

    const int8_t eUp = g_btnVolUp.poll(nowMs);
    if (eUp > 0 || g_btnVolUp.pollRepeat(nowMs)) {
        ++ev.volSteps;
    }

    const int8_t eDn = g_btnVolDn.poll(nowMs);
    if (eDn > 0 || g_btnVolDn.pollRepeat(nowMs)) {
        --ev.volSteps;
    }

    const int8_t ePtt = g_btnPtt.poll(nowMs);
    ev.pttDown = g_btnPtt.stableDown;
    ev.pttPressedEdge = (ePtt > 0);
    ev.pttReleasedEdge = (ePtt < 0);
    return ev;
}

bool extButtonsUsesPin(uint8_t pin) {
    if (pin == BTN_PIN_DISABLED) return false;
    return (g_btnVolUp.pin == pin || g_btnVolDn.pin == pin || g_btnPtt.pin == pin);
}
