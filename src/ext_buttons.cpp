#include "ext_buttons.h"
#include "config.h"
#include <Arduino.h>

namespace {

constexpr uint32_t EXT_DEBOUNCE_MS = 45;
constexpr uint32_t EXT_LONG_PRESS_MS = 650;
constexpr uint32_t EXT_DOUBLE_CLICK_MS = 340;
constexpr uint32_t EXT_HOLD_REPEAT_DELAY_MS = 400;
constexpr uint32_t EXT_HOLD_REPEAT_INTERVAL_MS = 160;

struct DebouncedBtn {
    uint8_t pin = BTN_PIN_DISABLED;
    bool stableDown = false;
    bool lastRaw = false;
    bool longFired = false;
    bool holdRepeated = false;
    bool doubleConsumed = false;
    uint8_t pendingClicks = 0;
    uint32_t rawChangeMs = 0;
    uint32_t downAtMs = 0;
    uint32_t lastRepeatMs = 0;
    uint32_t lastReleaseMs = 0;

    void setPin(uint8_t newPin) {
        if (pin == newPin) return;
        pin = newPin;
        stableDown = false;
        lastRaw = false;
        longFired = false;
        holdRepeated = false;
        doubleConsumed = false;
        pendingClicks = 0;
        rawChangeMs = millis();
        downAtMs = 0;
        lastRepeatMs = 0;
        lastReleaseMs = 0;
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

    bool pollHoldStep(uint32_t nowMs) {
        if (pin == BTN_PIN_DISABLED || !stableDown || doubleConsumed) return false;
        if (!holdRepeated) {
            if ((nowMs - downAtMs) >= EXT_HOLD_REPEAT_DELAY_MS) {
                holdRepeated = true;
                lastRepeatMs = nowMs;
                return true;
            }
            return false;
        }
        if ((nowMs - lastRepeatMs) >= EXT_HOLD_REPEAT_INTERVAL_MS) {
            lastRepeatMs = nowMs;
            return true;
        }
        return false;
    }
};

DebouncedBtn g_btnVolUp;
DebouncedBtn g_btnVolDn;
DebouncedBtn g_btnPtt;
DebouncedBtn g_btnPlay;
DebouncedBtn g_btnExtra;

void pollTapDoubleHold(DebouncedBtn& b, uint32_t nowMs, bool& outSingle, bool& outDouble, bool& outHoldStep) {
    outSingle = false;
    outDouble = false;
    outHoldStep = false;
    if (b.pin == BTN_PIN_DISABLED) return;

    const int8_t edge = b.poll(nowMs);
    if (edge > 0) {
        if (b.pendingClicks == 1 && (nowMs - b.lastReleaseMs) <= EXT_DOUBLE_CLICK_MS) {
            b.pendingClicks = 0;
            b.doubleConsumed = true;
            b.holdRepeated = false;
            outDouble = true;
        } else {
            b.doubleConsumed = false;
            b.holdRepeated = false;
        }
    } else if (edge < 0) {
        if (!b.doubleConsumed && !b.holdRepeated) {
            b.pendingClicks = 1;
            b.lastReleaseMs = nowMs;
        }
        b.doubleConsumed = false;
        b.holdRepeated = false;
    } else if (b.stableDown) {
        if (b.pollHoldStep(nowMs)) {
            outHoldStep = true;
        }
    } else if (b.pendingClicks == 1 && (nowMs - b.lastReleaseMs) >= EXT_DOUBLE_CLICK_MS) {
        b.pendingClicks = 0;
        outSingle = true;
    }
}

uint8_t sanitizeBtnPin(uint8_t req, const DeviceConfig& cfg,
                       uint8_t usedA = BTN_PIN_DISABLED,
                       uint8_t usedB = BTN_PIN_DISABLED,
                       uint8_t usedC = BTN_PIN_DISABLED,
                       uint8_t usedD = BTN_PIN_DISABLED) {
    if (!extBtnIsValidPin(req)) return BTN_PIN_DISABLED;
#if ENABLE_WLED
    if (cfg.ledEnabled && req == cfg.ledPin) return BTN_PIN_DISABLED;
#else
    (void)cfg;
#endif
    if (req == usedA || req == usedB || req == usedC || req == usedD) return BTN_PIN_DISABLED;
    return req;
}

} // namespace

bool extBtnIsValidPin(uint8_t pin) {
    return (pin == 36 || pin == 18 || pin == 5 || pin == 13 || pin == 19 || pin == 14 || pin == 15 || pin == 4);
}

void extButtonsApplyConfig(const DeviceConfig& cfg) {
    const uint8_t pUp = sanitizeBtnPin(cfg.btnVolUpPin, cfg);
    const uint8_t pDn = sanitizeBtnPin(cfg.btnVolDownPin, cfg, pUp);
    const uint8_t pPtt = sanitizeBtnPin(cfg.btnPttPin, cfg, pUp, pDn);
    const uint8_t pPlay = sanitizeBtnPin(cfg.btnPlayPin, cfg, pUp, pDn, pPtt);
    const uint8_t pExtra = sanitizeBtnPin(cfg.btnExtraPin, cfg, pUp, pDn, pPtt, pPlay);
    g_btnVolUp.setPin(pUp);
    g_btnVolDn.setPin(pDn);
    g_btnPtt.setPin(pPtt);
    g_btnPlay.setPin(pPlay);
    g_btnExtra.setPin(pExtra);
}

namespace {
void pollShortLong(DebouncedBtn& b, uint32_t nowMs, bool& outShort, bool& outLong) {
    outShort = false;
    outLong = false;
    const int8_t e = b.poll(nowMs);
    if (e > 0) {
        b.longFired = false;
    } else if (e < 0) {
        if (!b.longFired) outShort = true;
        b.longFired = false;
    } else if (b.stableDown && !b.longFired && (nowMs - b.downAtMs) >= EXT_LONG_PRESS_MS) {
        b.longFired = true;
        outLong = true;
    }
}
} // namespace

ExtButtonEvents extButtonsPoll(uint32_t nowMs) {
    ExtButtonEvents ev{};

    bool single = false, dbl = false, holdStep = false;
    pollTapDoubleHold(g_btnVolUp, nowMs, single, dbl, holdStep);
    if (single || holdStep) ++ev.volSteps;
    if (dbl) ev.nextTrackClick = true;

    pollTapDoubleHold(g_btnVolDn, nowMs, single, dbl, holdStep);
    if (single || holdStep) --ev.volSteps;
    if (dbl) ev.prevTrackClick = true;

    const int8_t ePtt = g_btnPtt.poll(nowMs);
    ev.pttDown = g_btnPtt.stableDown;
    ev.pttPressedEdge = (ePtt > 0);
    ev.pttReleasedEdge = (ePtt < 0);

    pollShortLong(g_btnPlay, nowMs, ev.playShortClick, ev.playLongPress);
    pollShortLong(g_btnExtra, nowMs, ev.extraShortClick, ev.extraLongPress);

    return ev;
}

bool extButtonsUsesPin(uint8_t pin) {
    if (pin == BTN_PIN_DISABLED) return false;
    return (g_btnVolUp.pin == pin || g_btnVolDn.pin == pin ||
            g_btnPtt.pin == pin || g_btnPlay.pin == pin ||
            g_btnExtra.pin == pin);
}
