#pragma once
#include "types.h"
#include <stdint.h>

struct ExtButtonEvents {
    int8_t volSteps;
    bool pttDown;
    bool pttPressedEdge;
    bool pttReleasedEdge;
    bool playShortClick;
    bool playLongPress;
    bool prevTrackClick;
    bool nextTrackClick;
    bool extraShortClick;
    bool extraLongPress;
};

bool extBtnIsValidPin(uint8_t pin);
void extButtonsApplyConfig(const DeviceConfig& cfg);
ExtButtonEvents extButtonsPoll(uint32_t nowMs);
bool extButtonsUsesPin(uint8_t pin);
