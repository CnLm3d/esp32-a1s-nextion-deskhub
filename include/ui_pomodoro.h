#pragma once
#include "types.h"
#include <stdint.h>

struct PomodoroState {
    bool running;
    bool onBreak;
    bool longPreset;
    uint8_t roundCount;
    uint16_t remainingSec;
    uint16_t totalSec;
    uint32_t lastTickMs;
};

void uiPomodoroInit(PomodoroState& st);
bool uiPomodoroTick(PomodoroState& st, uint32_t nowMs);
