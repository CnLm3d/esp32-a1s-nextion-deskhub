#pragma once
#include <stdint.h>

enum class NxFont : uint8_t {
    F8X16  = 0x01,
    F10X20 = 0x02,
    F12X24 = 0x03,
    F14X28 = 0x04,
    F16X32 = 0x05
};

enum class NxAlign : uint8_t {
    LEFT = 0,
    CENTER,
    RIGHT
};

struct NextionTouchEvent {
    bool isDown;
    int16_t x;
    int16_t y;
    int16_t downX;
    int16_t downY;
    bool pressedEdge;
    bool releasedEdge;
    bool tap;
    bool longPress;
    bool swipeLeft;
    bool swipeRight;
    bool dragging;
};

bool nxInit(uint8_t cfgRotation = 1);
void nxSetRotation(uint8_t cfgRotation);
void nxSetBrightness(uint8_t bri); // 0..255 or 10..100 via helper
void nxSetBrightnessPct(uint8_t pct);
void nxUpdate();
uint32_t nxGetBaud();
const char* nxGetModel();

NextionTouchEvent nxTouchPoll();
void nxTouchFlush();

void nxClear(uint16_t color);
void nxFillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
void nxDrawRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
void nxDrawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color);
void nxDrawThickLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color);
void nxDrawHLine(int16_t x, int16_t y, int16_t w, uint16_t color);
void nxDrawVLine(int16_t x, int16_t y, int16_t h, uint16_t color);
void nxFillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color);
void nxDrawRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color);
void nxFillCircle(int16_t cx, int16_t cy, int16_t r, uint16_t color);
void nxDrawCircle(int16_t cx, int16_t cy, int16_t r, uint16_t color);

uint8_t nxFontWidth(NxFont font);
uint8_t nxFontHeight(NxFont font);
uint16_t nxTextWidth(const char* utf8, NxFont font);

void nxDrawText(int16_t x, int16_t y, const char* utf8, NxFont font,
                uint16_t fg, uint16_t bg, bool drawBg = true,
                NxAlign align = NxAlign::LEFT);

uint8_t nxDrawWrappedText(int16_t x, int16_t y, int16_t maxW, int16_t lineH,
                          uint8_t maxLines, const char* utf8, NxFont font,
                          uint16_t fg, uint16_t bg, bool drawBg = true);

void nxDrawBigDigit(int16_t x, int16_t y, int16_t w, int16_t h, int16_t thick,
                    char ch, uint16_t fg, uint16_t bg, uint16_t dimSeg = 0);

void nxDrawWeatherIcon(int16_t cx, int16_t cy, int16_t r, int wmoCode, bool isDay, uint16_t bg);
void nxDrawPic(int16_t x, int16_t y, uint16_t picId);
void nxDrawPicCrop(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t picId);
