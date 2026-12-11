#pragma once
#include <stdint.h>

// Nextion NX4827K043 compiled picture IDs (nextion/pics/00..74)
constexpr uint16_t PIC_MARIO_BG       = 0;
constexpr uint16_t PIC_MARIO_BLK_BASE = 1;  // 1..10
constexpr uint16_t PIC_MARIO_STAND    = 11;
constexpr uint16_t PIC_MARIO_JUMP     = 12;
constexpr uint16_t PIC_MARIO_COIN     = 13;

constexpr uint16_t PIC_NIXIE_BG       = 14; // 480x272 studio + walnut plinth
constexpr uint16_t PIC_NIXIE_F0_BASE  = 15; // 15..24 (0..9 frame 0 - normal hot plasma)
constexpr uint16_t PIC_TETRO_BASE     = 25; // 25..31 (I, O, T, S, Z, L, J)
constexpr uint16_t PIC_WX_BASE        = 32; // 32..39 (weather icons)

constexpr uint16_t PIC_NIXIE_F1_BASE  = 40; // 40..49 (0..9 frame 1 - hot surge)
constexpr uint16_t PIC_NIXIE_F2_BASE  = 50; // 50..59 (0..9 frame 2 - micro dip / front wires)
constexpr uint16_t PIC_NIXIE_F3_BASE  = 60; // 60..69 (0..9 frame 3 - warm ion drift)

constexpr uint16_t PIC_NIXIE_COLON_F0 = 70; // 70..73 (34x130 INS-1 dual-neon colon)
constexpr uint16_t PIC_NIXIE_COLON_OFF = 74;

// 4-Tube IN-18 layout coordinates on 480x272 screen
constexpr int16_t NIXIE_TUBE_W = 94;
constexpr int16_t NIXIE_TUBE_H = 162;
constexpr int16_t NIXIE_TUBE_Y = 32;
constexpr int16_t NIXIE_TUBE_X[4] = {16, 118, 268, 370};
constexpr int16_t NIXIE_COLON_X = 223;
constexpr int16_t NIXIE_COLON_Y = 63;

inline uint16_t nixieDigitPicId(uint8_t digit, uint8_t phase, bool hdFlicker) {
    const uint8_t d = digit % 10;
    if (!hdFlicker) {
        return static_cast<uint16_t>(PIC_NIXIE_F0_BASE + d);
    }
    switch (phase & 0x03U) {
        case 1:  return static_cast<uint16_t>(PIC_NIXIE_F1_BASE + d);
        case 2:  return static_cast<uint16_t>(PIC_NIXIE_F2_BASE + d);
        case 3:  return static_cast<uint16_t>(PIC_NIXIE_F3_BASE + d);
        default: return static_cast<uint16_t>(PIC_NIXIE_F0_BASE + d);
    }
}

inline uint16_t nixieColonPicId(uint8_t phase, bool on, bool hdFlicker) {
    if (!hdFlicker) return 0; // Legacy vector fallback when hdFlicker=false
    if (!on) return PIC_NIXIE_COLON_OFF;
    return static_cast<uint16_t>(PIC_NIXIE_COLON_F0 + (phase & 0x03U));
}
