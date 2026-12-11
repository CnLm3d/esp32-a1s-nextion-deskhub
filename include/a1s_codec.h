#pragma once
#include <stdint.h>

enum class A1sCodecType : uint8_t {
    NONE = 0,
    ES8388,
    AC101
};

enum class A1sMicInput : uint8_t {
    LINE_1 = 0, // LIN1/RIN1 (ES8388 reg 0x0A = 0x00)
    LINE_2 = 1  // LIN2/RIN2 (ES8388 reg 0x0A = 0x50 - typical V2.2 onboard mics)
};

struct A1sCodecInfo {
    A1sCodecType type;
    uint8_t i2cAddr;
    int8_t sdaPin;
    int8_t sclPin;
    bool initialized;
    bool headphoneInserted;
    A1sMicInput micInput;
};

bool a1sCodecInit();
A1sCodecInfo a1sCodecGetInfo();
const char* a1sCodecName();

void a1sCodecSetAmp(bool enable);
bool a1sCodecIsHeadphoneInserted();
bool a1sCodecUpdateHeadphoneDetect();

void a1sCodecSetAnalogVolume(uint8_t pct);
void a1sCodecSetMicInput(A1sMicInput input);
bool a1sCodecPrepareMic(bool enableMic);
