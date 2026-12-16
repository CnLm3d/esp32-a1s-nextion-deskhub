#include "ui_nextion.h"
#include "config.h"
#include "net_services.h"
#include "nextion_assets.h"
#include "nextion_display.h"
#include <Arduino.h>
#include <WiFi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

namespace {

// 6 Direct Touch Bottom Tabs (80x32 each)
const char* const TAB_LABELS[6] = {
    "Saat", "Hava", "Piyasa", "Haber", "Radyo", "Menü"
};

int8_t g_clkLastH = -1;
int8_t g_clkLastM = -1;
int8_t g_clkLastS = -1;
int8_t g_clkLastDay = -1;
int8_t g_clkPrevDigits[4] = {-1, -1, -1, -1};
bool   g_clkLastWxValid = false;
int16_t g_clkLastTemp = -999;
uint8_t g_clkLastTheme = 255;
uint8_t g_tetrisNextIdx = 255;
uint32_t g_clkEnterMs = 0;
bool g_clkPreviewDone = false;

// Nixie 4-tube organic plasma flicker & slot-machine state
uint8_t g_nixiePhase[4] = {0, 2, 1, 3};
uint8_t g_nixieColonPhase = 0;
uint8_t g_nixieIgniteTicks[4] = {0, 0, 0, 0};
uint32_t g_nixieLastFlickerMs = 0;
uint8_t g_nixieSlotStep = 0; // 0 = inactive, 1..40 = sweeping anti-poisoning
uint32_t g_nixieLastSlotMs = 0;
int8_t g_nixieLastSlotHour = -1;

inline bool hasTouchAbort() {
    return (Serial2.available() > 0);
}

void drawTopBar(const char* title, const char* rightPill, bool fetching,
                bool showClock = false, bool highlightPill = false,
                bool showAiPill = true, bool showBackBtn = false) {
    const auto& p = uiPalette();
    nxFillRect(0, 0, SCREEN_W, 28, p.surface);
    nxDrawHLine(0, 28, SCREEN_W, p.border);

    int16_t titleX = 24;
    if (showBackBtn) {
        nxFillRoundRect(6, 4, 56, 20, 5, p.cardTop);
        nxDrawRoundRect(6, 4, 56, 20, 5, p.border);
        nxDrawText(34, 6, "< Geri", NxFont::F8X16, p.text, p.cardTop, false, NxAlign::CENTER);
        nxFillCircle(70, 14, 4, netIsWifiConnected() ? p.ok : p.err);
        if (fetching) nxFillCircle(80, 14, 3, p.accent2);
        titleX = fetching ? 88 : 80;
    } else {
        nxFillCircle(12, 14, 4, netIsWifiConnected() ? p.ok : p.err);
        if (fetching) nxFillCircle(23, 14, 3, p.accent2);
        titleX = fetching ? 32 : 22;
    }

    nxDrawText(titleX, 6, title ? title : "", NxFont::F8X16, p.text, p.surface, false, NxAlign::LEFT);

    if (showAiPill) {
        const uint16_t aiBg = uiIsLightTheme() ? 0xEBFF : 0x28D1;
        nxFillRoundRect(346, 4, 42, 20, 5, aiBg);
        nxDrawRoundRect(346, 4, 42, 20, 5, p.purple);
        nxDrawText(367, 6, "AI", NxFont::F8X16, p.cyan, aiBg, false, NxAlign::CENTER);
    }

    char rightBuf[24]{};
    if (showClock) {
        struct tm ti{};
        if (getLocalTime(&ti, 2)) {
            snprintf(rightBuf, sizeof(rightBuf), "%02d:%02d", ti.tm_hour, ti.tm_min);
        } else {
            strlcpy(rightBuf, "--:--", sizeof(rightBuf));
        }
    } else if (rightPill && rightPill[0]) {
        strlcpy(rightBuf, rightPill, sizeof(rightBuf));
    }

    if (rightBuf[0]) {
        const int16_t px0 = showAiPill ? 394 : 382;
        const int16_t pw = 472 - px0;
        const uint16_t pillBg = highlightPill ? p.err : p.cardTop;
        const uint16_t pillBorder = highlightPill ? p.err : p.border;
        const uint16_t pillFg = highlightPill ? 0xFFFF : p.accent;
        nxFillRoundRect(px0, 4, pw, 20, 5, pillBg);
        nxDrawRoundRect(px0, 4, pw, 20, 5, pillBorder);
        nxDrawText(px0 + pw / 2, 6, rightBuf, NxFont::F8X16, pillFg, pillBg, false, NxAlign::CENTER);
    }
}

void drawTouchBottomNav(uint8_t activeTabIdx) {
    const auto& p = uiPalette();
    nxFillRect(0, 240, SCREEN_W, 32, p.surface);
    nxDrawHLine(0, 240, SCREEN_W, p.border);

    constexpr int16_t TAB_W = 80;
    for (uint8_t i = 0; i < 6; ++i) {
        const int16_t x0 = i * TAB_W;
        if (i > 0) {
            nxDrawVLine(x0, 244, 24, p.border);
        }
        if (i == activeTabIdx) {
            nxFillRect(x0 + 3, 240, TAB_W - 6, 2, p.accent2);
            nxFillRoundRect(x0 + 4, 244, TAB_W - 8, 24, 5, p.accent);
            const uint16_t fg = uiIsLightTheme() ? p.onAccent : p.bg;
            nxDrawText(x0 + TAB_W / 2, 248, TAB_LABELS[i], NxFont::F8X16, fg, p.accent, true, NxAlign::CENTER);
        } else {
            nxDrawText(x0 + TAB_W / 2, 248, TAB_LABELS[i], NxFont::F8X16, p.muted, p.surface, false, NxAlign::CENTER);
        }
    }
}

const char* repeatLabel(uint8_t mode) {
    if (mode == 1) return "Hafta İçi";
    if (mode == 2) return "Hafta Sonu";
    return "Her Gün";
}

const char* dayLabelFromIso(const char* iso, int offsetIdx) {
    if (offsetIdx == 0) return "Bugün";
    if (offsetIdx == 1) return "Yarın";
    int y = 0, m = 0, d = 0;
    if (iso && sscanf(iso, "%d-%d-%d", &y, &m, &d) == 3) {
        struct tm t{};
        t.tm_year = y - 1900;
        t.tm_mon = m - 1;
        t.tm_mday = d;
        t.tm_hour = 12;
        mktime(&t);
        if (t.tm_wday >= 0 && t.tm_wday < 7) {
            return TR_DAYS_SHORT[t.tm_wday];
        }
    }
    return "---";
}

void drawClockFooterBar(const tm& ti, bool hasTime, const DeviceConfig& cfg, const WeatherData& wx,
                        uint16_t boxBg, uint16_t boxBorder, uint16_t fg, uint16_t wxCol, bool compactNixie = false) {
    const auto& p = uiPalette();
    const int16_t fy = compactNixie ? 213 : 192;
    const int16_t fh = compactNixie ? 24 : 42;
    const int16_t fx = compactNixie ? 10 : 16;
    const int16_t fw = compactNixie ? 460 : 448;
    nxFillRect(fx, fy, fw, fh, boxBg);
    nxDrawRect(fx, fy, fw, fh, boxBorder);

    char dateBuf[48];
    if (hasTime) {
        snprintf(dateBuf, sizeof(dateBuf), "%02d %s %04d • %s",
                 ti.tm_mday, TR_MONTHS_SHORT[ti.tm_mon % 12],
                 ti.tm_year + 1900, TR_DAYS_LONG[ti.tm_wday % 7]);
    } else {
        strlcpy(dateBuf, "NTP Zaman Bekleniyor", sizeof(dateBuf));
    }
    nxDrawText(fx + 10, compactNixie ? (fy + 4) : (fy + 11), dateBuf,
               compactNixie ? NxFont::F8X16 : NxFont::F10X20, fg, boxBg, false, NxAlign::LEFT);

    // [Gece] quick touch pill
    const int16_t gx = 342;
    const int16_t gy = compactNixie ? (fy + 3) : (fy + 9);
    const int16_t gh = compactNixie ? 18 : 24;
    nxFillRoundRect(gx, gy, 56, gh, 4, p.cardTop);
    nxDrawRoundRect(gx, gy, 56, gh, 4, boxBorder);
    nxDrawText(gx + 28, gy + (compactNixie ? 1 : 4), "Gece", NxFont::F8X16, p.cyan, p.cardTop, false, NxAlign::CENTER);

    if (wx.valid) {
        char wxBuf[20];
        snprintf(wxBuf, sizeof(wxBuf), "%d°C", static_cast<int>(lroundf(wx.tempC)));
        nxDrawText(fx + fw - 10, compactNixie ? (fy + 4) : (fy + 11), wxBuf,
                   compactNixie ? NxFont::F8X16 : NxFont::F10X20, wxCol, boxBg, false, NxAlign::RIGHT);
    } else {
        nxDrawText(fx + fw - 10, compactNixie ? (fy + 4) : (fy + 13), cfg.city,
                   NxFont::F8X16, wxCol, boxBg, false, NxAlign::RIGHT);
    }
}

void drawFlipHinge(int16_t cx, int16_t cy, int16_t cw) {
    const auto& p = uiPalette();
    nxFillRect(cx + 2, cy + 73, cw - 4, 2, 0x0000);
    nxFillRect(cx + 4, cy + 70, 5, 7, p.border);
    nxFillRect(cx + cw - 9, cy + 70, 5, 7, p.border);
}

void animateFlipCardNx(int16_t cx, int16_t cy, int16_t cw, int16_t ch, int8_t val, uint16_t cardBg) {
    const auto& p = uiPalette();
    const int16_t midY = cy + ch / 2;
    const int16_t halfH = ch / 2 - 2;
    const char d0 = (val >= 0) ? ('0' + val / 10) : '-';
    const char d1 = (val >= 0) ? ('0' + val % 10) : '-';

    for (int k = 1; k <= 4; ++k) {
        if (hasTouchAbort()) break;
        const int16_t drop = static_cast<int16_t>((halfH * k) / 4);
        nxFillRect(cx + 2, cy + 2, cw - 4, drop, p.surface);
        const int16_t rem = halfH - drop;
        if (rem > 0) {
            nxFillRect(cx + 2, cy + 2 + drop, cw - 4, rem, p.hinge);
            nxFillRect(cx + 2, cy + 2 + drop, cw - 4, min<int16_t>(2, rem), p.muted);
            nxFillRect(cx + 2, cy + drop, cw - 4, 2, 0x0000);
        }
        drawFlipHinge(cx, cy, cw);
        nxUpdate();
        delay(42);
    }

    if (!hasTouchAbort()) {
        nxFillRect(cx + 2, cy + 2, cw - 4, ch - 4, cardBg);
        nxDrawBigDigit(cx + 20, cy + 20, 62, 106, 10, d0, p.text, cardBg, 0);
        nxDrawBigDigit(cx + 100, cy + 20, 62, 106, 10, d1, p.text, cardBg, 0);
        nxFillRect(cx + 2, midY + 1, cw - 4, halfH, p.hinge);
        nxFillRect(cx + 2, midY - 1, cw - 4, 3, p.muted);
        nxUpdate();
        delay(30);
    }

    for (int k = 1; k <= 3; ++k) {
        if (hasTouchAbort()) break;
        const int16_t unfold = static_cast<int16_t>((halfH * k) / 4);
        nxFillRect(cx + 2, midY + 1, cw - 4, unfold, cardBg);
        nxDrawBigDigit(cx + 20, cy + 20, 62, 106, 10, d0, p.text, cardBg, 0);
        nxDrawBigDigit(cx + 100, cy + 20, 62, 106, 10, d1, p.text, cardBg, 0);
        const int16_t rem = halfH - unfold;
        if (rem > 0) {
            nxFillRect(cx + 2, midY + 1 + unfold, cw - 4, rem, p.hinge);
            nxFillRect(cx + 2, midY + 1 + unfold, cw - 4, min<int16_t>(2, rem), p.muted);
            if (rem > 2) {
                nxFillRect(cx + 2, midY + 3 + unfold, cw - 4, min<int16_t>(3, rem - 2), 0x0000);
            }
        }
        drawFlipHinge(cx, cy, cw);
        nxUpdate();
        delay(42);
    }

    nxFillRect(cx + 2, cy + 2, cw - 4, halfH, cardBg);
    nxFillRect(cx + 2, midY + 1, cw - 4, halfH, cardBg);
    nxDrawBigDigit(cx + 20, cy + 20, 62, 106, 10, d0, p.text, cardBg, 0);
    nxDrawBigDigit(cx + 100, cy + 20, 62, 106, 10, d1, p.text, cardBg, 0);
    drawFlipHinge(cx, cy, cw);
}

void drawLegacyNixieColon(bool on) {
    for (int16_t cy : {80, 118}) {
        nxFillRect(232, cy - 10, 16, 20, 0x1041);
        nxDrawRect(232, cy - 10, 16, 20, 0x528A);
        if (on) {
            nxFillCircle(240, cy, 5, 0x91C0);
            nxFillCircle(240, cy, 3, 0xFC83);
            nxFillRect(239, cy - 1, 2, 2, 0xFED3);
        }
    }
}

// Mario helpers
constexpr uint16_t MARIO_SKY = 0x5CB3;

void drawMarioBackgroundNx(const tm& ti, bool hasTime, const DeviceConfig& cfg, const WeatherData& wx) {
    nxDrawPicCrop(0, 29, SCREEN_W, 211, PIC_MARIO_BG);
    char info[40];
    if (hasTime) {
        snprintf(info, sizeof(info), "%02d %s %s", ti.tm_mday, TR_MONTHS_SHORT[ti.tm_mon % 12], TR_DAYS_SHORT[ti.tm_wday % 7]);
    } else {
        strlcpy(info, "MARIO SAAT", sizeof(info));
    }
    nxDrawText(14, 34, info, NxFont::F8X16, 0xFFFF, MARIO_SKY, false, NxAlign::LEFT);

    nxFillRoundRect(186, 32, 56, 20, 4, 0x1A6F);
    nxDrawRoundRect(186, 32, 56, 20, 4, 0x8E7F);
    nxDrawText(214, 34, "Gece", NxFont::F8X16, 0xFFFF, 0x1A6F, false, NxAlign::CENTER);

    if (wx.valid) {
        char wBuf[28];
        snprintf(wBuf, sizeof(wBuf), "%s %d°C", cfg.city, static_cast<int>(lroundf(wx.tempC)));
        nxDrawText(466, 34, wBuf, NxFont::F8X16, 0xFF92, MARIO_SKY, false, NxAlign::RIGHT);
    } else {
        nxDrawText(466, 34, cfg.city, NxFont::F8X16, 0xFF92, MARIO_SKY, false, NxAlign::RIGHT);
    }
}

void animateMarioJumpHitNx(int oldDigit, int newDigit) {
    constexpr int FRAMES = 12;
    for (int f = 0; f <= FRAMES; ++f) {
        if (hasTouchAbort()) {
            nxDrawPicCrop(282, 54, 68, 154, PIC_MARIO_BG);
            nxDrawPic(284, 76, static_cast<uint16_t>(PIC_MARIO_BLK_BASE + (newDigit % 10)));
            nxDrawPic(297, 172, PIC_MARIO_STAND);
            nxUpdate();
            return;
        }
        const float t = static_cast<float>(f) / FRAMES;
        const float arc = 4.0f * t * (1.0f - t);
        const int16_t marioY = 172 - static_cast<int16_t>(lroundf(arc * 34.0f));
        const bool hit = (f >= FRAMES / 2);
        const int16_t bounce = (f == 6 || f == 7) ? -10 : ((f == 5 || f == 8) ? -5 : 0);

        nxDrawPicCrop(282, 54, 68, 154, PIC_MARIO_BG);
        if (f >= 6 && f <= 11) {
            const int16_t coinY = max<int16_t>(54, 72 - (f - 5) * 3);
            nxDrawPic(306, coinY, PIC_MARIO_COIN);
        }
        nxDrawPic(284, 76 + bounce, static_cast<uint16_t>(PIC_MARIO_BLK_BASE + ((hit ? newDigit : oldDigit) % 10)));
        nxDrawPic(297, marioY, (arc > 0.15f) ? PIC_MARIO_JUMP : PIC_MARIO_STAND);
        nxUpdate();
        delay(22);
    }
}

// Tetris helpers
constexpr uint16_t TETRIS_FIELD_BG = 0x0883;
constexpr uint16_t TETRIS_GRID_COL = 0x10E5;
constexpr uint16_t TETRIS_WALL_COL = 0x3A2C;
constexpr int16_t  TETRIS_COL_X[4] = {24, 90, 186, 252};
constexpr int16_t  TETRIS_BS       = 18;
constexpr int16_t  TETRIS_DY       = 114;

const char* const TETRIS_MAP[10][5] = {
    {"III", "S.L", "S.L", "O.J", "OOJ"},
    {".I.", "II.", ".I.", ".I.", "LLL"},
    {"III", "..L", "TTT", "Z..", "OOO"},
    {"LLL", "..L", "SSS", "..J", "JJJ"},
    {"S.L", "S.L", "TTT", "..J", "..J"},
    {"ZZZ", "Z..", "TTT", "..L", "OOO"},
    {"TTT", "T..", "ZZO", "ZOO", "JJO"},
    {"III", "..L", "..L", ".J.", ".J."},
    {"TTT", "S.L", "OOO", "Z.J", "ZZJ"},
    {"TTT", "S.L", "OOO", "..J", "JJJ"}
};

inline uint16_t tetroPicId(char k) {
    switch (k) {
        case 'I': return PIC_TETRO_BASE + 0;
        case 'O': return PIC_TETRO_BASE + 1;
        case 'T': return PIC_TETRO_BASE + 2;
        case 'S': return PIC_TETRO_BASE + 3;
        case 'Z': return PIC_TETRO_BASE + 4;
        case 'L': return PIC_TETRO_BASE + 5;
        case 'J': return PIC_TETRO_BASE + 6;
        default:  return PIC_TETRO_BASE + 0;
    }
}

void drawTetroCellNx(int16_t x, int16_t y, int16_t bs, uint16_t col) {
    nxFillRect(x, y, bs - 1, bs - 1, col);
    nxDrawHLine(x, y, bs - 1, 0xFFFF);
    nxDrawVLine(x, y, bs - 1, 0xFFFF);
}

void drawTetrisPieceNx(int16_t bx, int16_t by, uint8_t kind) {
    static constexpr int8_t SHAPES[7][4][2] = {
        {{0,1},{1,1},{2,1},{3,1}},
        {{1,0},{2,0},{1,1},{2,1}},
        {{1,0},{0,1},{1,1},{2,1}},
        {{1,0},{2,0},{0,1},{1,1}},
        {{0,0},{1,0},{1,1},{2,1}},
        {{0,0},{0,1},{1,1},{2,1}},
        {{2,0},{0,1},{1,1},{2,1}}
    };
    const uint8_t k = kind % 7;
    nxFillRect(bx - 2, by, 76, 40, TETRIS_FIELD_BG);
    for (int i = 0; i < 4; ++i) {
        nxDrawPic(bx + SHAPES[k][i][0] * 18, by + 2 + SHAPES[k][i][1] * 18, static_cast<uint16_t>(PIC_TETRO_BASE + k));
    }
}

void drawTetrisFrameNx() {
    const auto& p = uiPalette();
    nxFillRect(12, 32, 314, 202, TETRIS_FIELD_BG);
    nxDrawRect(12, 32, 314, 202, TETRIS_WALL_COL);
    for (int16_t gx = 24; gx <= 312; gx += TETRIS_BS) nxDrawVLine(gx, 33, 200, TETRIS_GRID_COL);
    for (int16_t gy = 42; gy <= 222; gy += TETRIS_BS) nxDrawHLine(13, gy, 312, TETRIS_GRID_COL);

    const char keys[6] = {'Z', 'I', 'O', 'S', 'T', 'L'};
    for (int i = 0; i < 17; ++i) {
        nxDrawPic(16 + i * TETRIS_BS, 214, tetroPicId(keys[i % 6]));
    }

    nxFillRect(336, 32, 132, 202, p.surface);
    nxDrawRect(336, 32, 132, 202, p.border);
    nxDrawText(402, 36, "SONRAKİ", NxFont::F8X16, p.cyan, p.surface, false, NxAlign::CENTER);
    nxDrawHLine(346, 102, 112, p.border);

    nxFillRoundRect(354, 196, 96, 28, 5, p.cardTop);
    nxDrawRoundRect(354, 196, 96, 28, 5, p.border);
    nxDrawText(402, 202, "Gece Modu", NxFont::F8X16, p.cyan, p.cardTop, false, NxAlign::CENTER);
}

void drawTetrisColumnStaticNx(int colIdx, int digit) {
    const int16_t x0 = TETRIS_COL_X[colIdx];
    const int16_t cw = 3 * TETRIS_BS;
    nxFillRect(x0, 38, cw, 172, TETRIS_FIELD_BG);
    nxDrawVLine(x0, 38, 172, TETRIS_GRID_COL);
    nxDrawVLine(x0 + TETRIS_BS, 38, 172, TETRIS_GRID_COL);
    nxDrawVLine(x0 + 2 * TETRIS_BS, 38, 172, TETRIS_GRID_COL);
    for (int16_t gy = 42; gy <= 204; gy += TETRIS_BS) nxDrawHLine(x0, gy, cw, TETRIS_GRID_COL);
    for (int r = 0; r < 5; ++r) {
        const char* row = TETRIS_MAP[digit % 10][r];
        for (int c = 0; c < 3; ++c) {
            if (row[c] != '.') {
                nxDrawPic(x0 + c * TETRIS_BS, TETRIS_DY + r * TETRIS_BS, tetroPicId(row[c]));
            }
        }
    }
}

void animateTetrisDigitDropNx(int colIdx, int newDigit) {
    const int16_t x0 = TETRIS_COL_X[colIdx];
    const int16_t cw = 3 * TETRIS_BS;
    nxFillRect(x0, 38, cw, 172, TETRIS_FIELD_BG);
    nxDrawVLine(x0, 38, 172, TETRIS_GRID_COL);
    nxDrawVLine(x0 + TETRIS_BS, 38, 172, TETRIS_GRID_COL);
    nxDrawVLine(x0 + 2 * TETRIS_BS, 38, 172, TETRIS_GRID_COL);
    for (int16_t gy = 42; gy <= 204; gy += TETRIS_BS) nxDrawHLine(x0, gy, cw, TETRIS_GRID_COL);
    nxUpdate();

    for (int r = 4; r >= 0; --r) {
        const char* rowStr = TETRIS_MAP[newDigit % 10][r];
        const int16_t targetY = TETRIS_DY + r * TETRIS_BS;
        int16_t prevY = -1;
        for (int16_t curY = 42; curY <= targetY; curY += TETRIS_BS) {
            if (hasTouchAbort()) {
                drawTetrisColumnStaticNx(colIdx, newDigit);
                nxUpdate();
                return;
            }
            if (prevY >= 42) {
                nxFillRect(x0, prevY, cw, TETRIS_BS, TETRIS_FIELD_BG);
                nxDrawVLine(x0, prevY, TETRIS_BS, TETRIS_GRID_COL);
                nxDrawVLine(x0 + TETRIS_BS, prevY, TETRIS_BS, TETRIS_GRID_COL);
                nxDrawVLine(x0 + 2 * TETRIS_BS, prevY, TETRIS_BS, TETRIS_GRID_COL);
                nxDrawHLine(x0, prevY, cw, TETRIS_GRID_COL);
            }
            for (int c = 0; c < 3; ++c) {
                if (rowStr[c] != '.') {
                    nxDrawPic(x0 + c * TETRIS_BS, curY, tetroPicId(rowStr[c]));
                }
            }
            nxUpdate();
            delay(22);
            prevY = curY;
        }
    }
}

void drawMarketRow(int16_t y, const char* name, const char* sub,
                   const char* valStr, uint16_t valCol, float chgPct, bool highlighted) {
    const auto& p = uiPalette();
    const int16_t rx = 12;
    const int16_t rw = 456;
    const int16_t rh = 36;
    const uint16_t accentCol = (chgPct > 0.005f) ? p.ok : ((chgPct < -0.005f) ? p.err : p.gold);

    nxFillRoundRect(rx, y, rw, rh, 6, p.surface);
    nxDrawRoundRect(rx, y, rw, rh, 6, highlighted ? accentCol : p.border);
    if (highlighted) nxFillRect(rx + 3, y + 5, 4, rh - 10, accentCol);

    const int16_t tx = highlighted ? 26 : 22;
    nxDrawText(tx, y + 3, name, NxFont::F8X16, highlighted ? accentCol : p.text, p.surface, true, NxAlign::LEFT);
    nxDrawText(tx, y + 19, sub, NxFont::F8X16, p.muted, p.surface, true, NxAlign::LEFT);
    nxDrawText(348, y + 8, valStr, NxFont::F10X20, valCol, p.surface, true, NxAlign::RIGHT);

    const bool neg = chgPct < -0.005f;
    const uint16_t badgeBg = uiIsLightTheme() ? (neg ? 0xFDB6 : 0xC7B8) : (neg ? 0x30A2 : 0x1184);
    const uint16_t badgeFg = neg ? p.err : p.ok;
    nxFillRoundRect(362, y + 7, 96, 22, 5, badgeBg);

    char chgBuf[16];
    if (fabsf(chgPct) < 0.005f) strlcpy(chgBuf, "TCMB", sizeof(chgBuf));
    else snprintf(chgBuf, sizeof(chgBuf), "%+.2f%%", chgPct);
    nxDrawText(410, y + 10, chgBuf, NxFont::F8X16, badgeFg, badgeBg, true, NxAlign::CENTER);
}

void drawMarketRowByIndex(const MarketData& mk, uint8_t idx, bool highlighted) {
    const auto& p = uiPalette();
    char valBuf[24];
    switch (idx % 5) {
        case 0:
            snprintf(valBuf, sizeof(valBuf), "%.2f TL", mk.usdTry);
            drawMarketRow(34, "USD / TRY", "TCMB Satış", valBuf, p.text, mk.usdChg, highlighted);
            break;
        case 1:
            snprintf(valBuf, sizeof(valBuf), "%.2f TL", mk.eurTry);
            drawMarketRow(74, "EUR / TRY", "TCMB Satış", valBuf, p.text, mk.eurChg, highlighted);
            break;
        case 2:
            snprintf(valBuf, sizeof(valBuf), "%.2f TL", mk.gbpTry);
            drawMarketRow(114, "GBP / TRY", "TCMB Satış", valBuf, p.text, mk.gbpChg, highlighted);
            break;
        case 3:
            snprintf(valBuf, sizeof(valBuf), "%.0f TL", mk.gramAltinTry);
            drawMarketRow(154, "GRAM ALTIN", "24 Ayar", valBuf, p.gold, mk.gramChg, highlighted);
            break;
        default:
            snprintf(valBuf, sizeof(valBuf), "%.0f $", mk.onsAltinUsd);
            drawMarketRow(194, "ONS ALTIN", "XAU / USD", valBuf, p.gold, mk.onsChg, highlighted);
            break;
    }
}

void drawMusicVolumeBar(uint8_t volume) {
    const auto& p = uiPalette();
    const uint8_t vol = constrain(volume, 0, 100);

    // [ - ] (12..52) | Slider bar (58..422) | [ + ] (428..468)
    nxFillRoundRect(12, 154, 40, 30, 6, p.cardTop);
    nxDrawRoundRect(12, 154, 40, 30, 6, p.border);
    nxDrawText(32, 159, "-", NxFont::F10X20, p.text, p.cardTop, false, NxAlign::CENTER);

    nxFillRoundRect(58, 154, 364, 30, 6, p.surface);
    nxDrawRoundRect(58, 154, 364, 30, 6, p.border);

    char vBuf[16];
    snprintf(vBuf, sizeof(vBuf), "Ses %%%u", vol);
    nxDrawText(68, 161, vBuf, NxFont::F8X16, p.text, p.surface, false, NxAlign::LEFT);

    const int16_t bx = 144;
    const int16_t by = 164;
    const int16_t bw = 264;
    const int16_t bh = 10;
    nxFillRect(bx, by, bw, bh, p.bg);
    const int16_t fw = static_cast<int16_t>((static_cast<int32_t>(bw) * vol) / 100);
    if (fw > 0) nxFillRect(bx, by, fw, bh, p.radio);
    const int16_t hx = bx + fw;
    nxFillCircle(hx, by + bh / 2, 7, p.text);
    nxDrawCircle(hx, by + bh / 2, 7, p.radio);

    nxFillRoundRect(428, 154, 40, 30, 6, p.cardTop);
    nxDrawRoundRect(428, 154, 40, 30, 6, p.border);
    nxDrawText(448, 159, "+", NxFont::F10X20, p.text, p.cardTop, false, NxAlign::CENTER);
}

void drawMusicMeterBars(const RadioState& radio) {
    const auto& p = uiPalette();
    const uint8_t lLvl = radio.isPlaying ? min<uint8_t>(100, radio.vuLeft) : 0;
    const uint8_t rLvl = radio.isPlaying ? min<uint8_t>(100, radio.vuRight) : 0;

    const int16_t mx = 26;
    const int16_t my = 128;
    const int16_t segW = 22;
    const int16_t gap = 4;
    const int16_t mh = 12;

    for (uint8_t i = 0; i < 8; ++i) {
        const uint16_t onCol = (i >= 6) ? p.err : ((i >= 4) ? p.accent2 : p.radio);
        const uint8_t thresh = static_cast<uint8_t>(i * 12 + 4);
        nxFillRect(mx + i * (segW + gap), my, segW, mh, (lLvl >= thresh) ? onCol : p.bg);
        nxFillRect(mx + (i + 8) * (segW + gap) + 12, my, segW, mh, (rLvl >= thresh) ? onCol : p.bg);
    }
    nxFillRect(mx + 8 * (segW + gap) + 3, my - 1, 2, mh + 2, p.muted);
}

void drawAiMeterOnly(const AiState& ai) {
    const auto& p = uiPalette();
    const int16_t bx = 286;
    const int16_t by = 42;
    const int16_t bw = 170;
    const int16_t bh = 14;
    nxFillRect(bx, by, bw, bh, p.bg);
    nxDrawRect(bx, by, bw, bh, p.border);

    uint16_t fillCol = p.accent;
    if (ai.status == AiStatus::RECORDING) fillCol = p.err;
    else if (ai.status == AiStatus::SPEAKING) fillCol = p.cyan;
    else if (ai.status == AiStatus::THINKING) fillCol = p.accent2;

    const int16_t fw = static_cast<int16_t>((min<uint8_t>(100, ai.level) * (bw - 4)) / 100);
    if (fw > 0) nxFillRect(bx + 2, by + 2, fw, bh - 4, fillCol);
}

uint8_t wrapAiLines(const char* utf8, int16_t maxW, String outLines[], uint8_t maxOut) {
    if (!utf8 || !*utf8 || maxOut == 0) return 0;
    String src(utf8);
    src.replace("\r", "");
    src.trim();

    uint8_t count = 0;
    int pos = 0;
    const int len = src.length();
    String line;

    while (pos < len && count < maxOut) {
        if (src[pos] == '\n') {
            outLines[count++] = line;
            line = "";
            ++pos;
            continue;
        }
        while (pos < len && src[pos] == ' ') ++pos;
        if (pos >= len) break;
        if (src[pos] == '\n') continue;

        int nextBreak = len;
        for (int i = pos; i < len; ++i) {
            if (src[i] == ' ' || src[i] == '\n') {
                nextBreak = i;
                break;
            }
        }
        String word = src.substring(pos, nextBreak);
        String candidate = line.length() ? (line + " " + word) : word;
        if (nxTextWidth(candidate.c_str(), NxFont::F8X16) <= static_cast<uint16_t>(maxW)) {
            line = candidate;
            pos = (nextBreak < len && src[nextBreak] == ' ') ? (nextBreak + 1) : nextBreak;
        } else {
            if (line.length() > 0) {
                outLines[count++] = line;
                line = "";
            } else {
                outLines[count++] = word;
                pos = (nextBreak < len && src[nextBreak] == ' ') ? (nextBreak + 1) : nextBreak;
            }
        }
    }
    if (line.length() > 0 && count < maxOut) outLines[count++] = line;
    return count;
}

} // namespace

void uiNxSplashRun() {
    const auto& p = uiPalette();
    nxClear(p.bg);
    nxFillRoundRect(24, 24, 432, 224, 12, p.surface);
    nxDrawRoundRect(24, 24, 432, 224, 12, p.accent);
    nxFillRect(44, 62, 392, 3, p.accent);
    nxDrawText(240, 78, "DESKHUB", NxFont::F16X32, p.accent, p.surface, true, NxAlign::CENTER);
    nxDrawText(240, 122, "ESP32-A1S • Nextion NX4827K043", NxFont::F10X20, p.text, p.surface, true, NxAlign::CENTER);
    nxDrawText(240, 160, DESKHUB_VERSION, NxFont::F8X16, p.accent2, p.surface, true, NxAlign::CENTER);
    nxDrawText(240, 200, "Başlatılıyor...", NxFont::F8X16, p.muted, p.surface, true, NxAlign::CENTER);
    nxUpdate();
    delay(650);
}

void uiNxSplashStatus(const char* subText) {
    const auto& p = uiPalette();
    nxFillRect(36, 194, 408, 28, p.surface);
    nxDrawText(240, 198, subText ? subText : "", NxFont::F8X16, p.muted, p.surface, true, NxAlign::CENTER);
    nxUpdate();
}

void uiNxDrawPortalScreen(const char* apName, const char* ipStr) {
    const auto& p = uiPalette();
    nxClear(p.bg);
    nxFillRoundRect(16, 16, 448, 240, 10, p.surface);
    nxDrawRoundRect(16, 16, 448, 240, 10, p.accent);

    nxDrawText(240, 32, "Wi-Fi Kurulumu", NxFont::F12X24, p.accent, p.surface, true, NxAlign::CENTER);
    nxDrawHLine(32, 66, 416, p.border);

    char apLine[56];
    snprintf(apLine, sizeof(apLine), "1. Ağ Adı: %s", apName ? apName : "ESP32-DeskHub");
    nxDrawText(36, 92, apLine, NxFont::F10X20, p.accent2, p.surface, true, NxAlign::LEFT);

    char ipLine[48];
    snprintf(ipLine, sizeof(ipLine), "2. http://%s", ipStr ? ipStr : "192.168.4.1");
    nxDrawText(36, 134, ipLine, NxFont::F10X20, p.ok, p.surface, true, NxAlign::LEFT);

    nxDrawText(36, 186, "3. Kaydet → Cihaz Yeniden Başlar", NxFont::F8X16, p.muted, p.surface, true, NxAlign::LEFT);
    nxUpdate();
}

void uiNxDrawWifiWarnScreen(const char* detailText, uint8_t secsLeft, uint8_t totalSecs, bool fullRedraw) {
    const auto& p = uiPalette();
    if (fullRedraw) {
        nxClear(p.bg);
        nxFillRoundRect(16, 16, 448, 240, 10, p.surface);
        nxDrawRoundRect(16, 16, 448, 240, 10, p.accent2);

        nxDrawText(240, 28, "Wi-Fi Bağlantısı Yok", NxFont::F12X24, p.accent2, p.surface, true, NxAlign::CENTER);
        nxDrawHLine(32, 60, 416, p.border);
        nxDrawText(240, 70, (detailText && detailText[0]) ? detailText : "Ağa bağlanılamadı", NxFont::F8X16, p.muted, p.surface, true, NxAlign::CENTER);
        nxDrawText(240, 96, "Geri sayım bitince çevrimdışı menüler açılır.", NxFont::F8X16, p.text, p.surface, true, NxAlign::CENTER);
        nxDrawText(240, 118, "Wi-Fi kurulumu için dokunun veya KEY1 basın.", NxFont::F8X16, p.text, p.surface, true, NxAlign::CENTER);

        nxDrawRoundRect(44, 178, 392, 14, 5, p.border);
        nxFillRoundRect(70, 206, 340, 36, 8, p.accent);
        nxDrawText(240, 214, "Dokun / KEY1: Wi-Fi Kurulumu", NxFont::F10X20, p.onAccent, p.accent, true, NxAlign::CENTER);
    }

    char cntBuf[40];
    snprintf(cntBuf, sizeof(cntBuf), "Çevrimdışı açılış: %u sn", static_cast<unsigned>(secsLeft));
    nxFillRect(44, 144, 392, 28, p.surface);
    nxDrawText(240, 148, cntBuf, NxFont::F10X20, p.accent2, p.surface, true, NxAlign::CENTER);

    const uint8_t tot = (totalSecs > 0) ? totalSecs : 1;
    const int16_t fillW = static_cast<int16_t>((388L * min<uint8_t>(secsLeft, tot)) / tot);
    nxFillRect(46, 180, 388, 10, p.bg);
    if (fillW > 0) {
        nxFillRect(46, 180, fillW, 10, p.accent2);
    }
    nxUpdate();
}

void uiNxDrawOtaScreen(uint8_t pct, const char* msg) {
    const auto& p = uiPalette();
    nxClear(p.bg);
    nxFillRoundRect(24, 34, 432, 204, 10, p.surface);
    nxDrawRoundRect(24, 34, 432, 204, 10, p.accent);

    nxDrawText(240, 52, "Yazılım Güncelleniyor", NxFont::F12X24, p.accent, p.surface, true, NxAlign::CENTER);
    nxDrawText(240, 92, msg ? msg : "Lütfen gücü kesmeyin...", NxFont::F8X16, p.text, p.surface, true, NxAlign::CENTER);

    const int16_t bx = 56, by = 132, bw = 368, bh = 26;
    nxFillRoundRect(bx, by, bw, bh, 6, p.bg);
    nxDrawRoundRect(bx, by, bw, bh, 6, p.border);
    const int16_t fillW = static_cast<int16_t>((static_cast<int32_t>(bw - 4) * constrain(pct, 0, 100)) / 100);
    if (fillW > 0) nxFillRoundRect(bx + 2, by + 2, fillW, bh - 4, 4, p.ok);

    char pctBuf[12];
    snprintf(pctBuf, sizeof(pctBuf), "%%%u", pct);
    nxDrawText(240, 174, pctBuf, NxFont::F12X24, p.accent2, p.surface, true, NxAlign::CENTER);
    nxUpdate();
}

void uiNxDrawUpdatePrompt(const FirmwareUpdateInfo& upd, uint8_t focusBtn) {
    const auto& p = uiPalette();
    nxFillRoundRect(34, 38, 412, 196, 10, p.surface);
    nxDrawRoundRect(34, 38, 412, 196, 10, p.ok);

    nxDrawText(240, 52, "Yeni Güncelleme Mevcut!", NxFont::F12X24, p.ok, p.surface, true, NxAlign::CENTER);
    char verBuf[64];
    snprintf(verBuf, sizeof(verBuf), "Mevcut: %s -> Yeni: %s", DESKHUB_VERSION, upd.latestVer);
    nxDrawText(240, 94, verBuf, NxFont::F10X20, p.text, p.surface, true, NxAlign::CENTER);
    nxDrawText(240, 128, "GitHub OTA ile güncellensin mi?", NxFont::F8X16, p.muted, p.surface, true, NxAlign::CENTER);

    const bool skipSel = (focusBtn == 0);
    nxFillRoundRect(68, 166, 152, 42, 7, skipSel ? p.cardTop : p.bg);
    nxDrawRoundRect(68, 166, 152, 42, 7, skipSel ? p.accent : p.border);
    nxDrawText(144, 177, "Atla", NxFont::F10X20, skipSel ? p.accent : p.text, skipSel ? p.cardTop : p.bg, true, NxAlign::CENTER);

    nxFillRoundRect(260, 166, 152, 42, 7, p.ok);
    nxDrawRoundRect(260, 166, 152, 42, 7, p.accent2);
    nxDrawText(336, 177, "Yükle", NxFont::F10X20, p.onAccent, p.ok, true, NxAlign::CENTER);
    nxUpdate();
}

void uiNxClockTriggerSlotMachine() {
    g_nixieSlotStep = 1;
    g_nixieLastSlotMs = millis();
}

void uiNxClockEnter(const DeviceConfig& cfg, const WeatherData& wx) {
    g_clkLastH = -1;
    g_clkLastM = -1;
    g_clkLastS = -1;
    g_clkLastDay = -1;
    for (int i = 0; i < 4; ++i) {
        g_clkPrevDigits[i] = -1;
        g_nixieIgniteTicks[i] = 0;
    }
    g_clkLastWxValid = false;
    g_clkLastTemp = -999;
    g_clkLastTheme = 255;
    g_tetrisNextIdx = 255;
    g_clkEnterMs = millis();
    g_clkPreviewDone = false;
    g_nixieLastFlickerMs = millis();
    g_nixieSlotStep = 0;

    uint8_t theme = cfg.clockTheme;
    if (theme == 3 || theme == 4 || theme >= 7) theme = 1;

    const auto& p = uiPalette();
    nxClear(p.bg);
    const char* shortTheme = (theme == 1) ? "Nixie" : ((theme == 0) ? "Yaprak" : ((theme == 2) ? "Dijital" : ((theme == 5) ? "Mario" : "Tetris")));
    drawTopBar("DeskHub", shortTheme, netIsFetching());
    drawTouchBottomNav(0);

    uiNxClockTick(cfg, wx, netIsFetching());
}

void uiNxClockTick(const DeviceConfig& cfg, const WeatherData& wx, bool fetching) {
    const auto& p = uiPalette();
    uint8_t theme = cfg.clockTheme;
    if (theme == 3 || theme == 4 || theme >= 7) theme = 1;

    struct tm ti{};
    const bool hasTime = getLocalTime(&ti, 2);
    const int8_t hh = hasTime ? static_cast<int8_t>(ti.tm_hour) : -1;
    const int8_t mm = hasTime ? static_cast<int8_t>(ti.tm_min) : -1;
    const int8_t ss = hasTime ? static_cast<int8_t>(ti.tm_sec) : -1;
    const int8_t d[4] = {
        hasTime ? static_cast<int8_t>(ti.tm_hour / 10) : static_cast<int8_t>(0),
        hasTime ? static_cast<int8_t>(ti.tm_hour % 10) : static_cast<int8_t>(0),
        hasTime ? static_cast<int8_t>(ti.tm_min / 10) : static_cast<int8_t>(0),
        hasTime ? static_cast<int8_t>(ti.tm_min % 10) : static_cast<int8_t>(0)
    };

    const bool fullCardRedraw = (theme != g_clkLastTheme);
    if (fullCardRedraw) {
        g_clkLastTheme = theme;
        g_clkLastH = -2;
        g_clkLastM = -2;
        g_clkLastS = -2;
        g_clkLastDay = -2;
        for (int i = 0; i < 4; ++i) g_clkPrevDigits[i] = -2;
        g_tetrisNextIdx = 255;
        g_clkEnterMs = millis();
        g_clkPreviewDone = false;

        const char* shortTheme = (theme == 1) ? "Nixie" : ((theme == 0) ? "Yaprak" : ((theme == 2) ? "Dijital" : ((theme == 5) ? "Mario" : "Tetris")));
        drawTopBar("DeskHub", shortTheme, fetching);
        if (theme != 1 && theme != 5) {
            nxFillRect(0, 29, SCREEN_W, 211, p.bg);
        }
    }

    bool runPreview = false;
    if (!fullCardRedraw && !g_clkPreviewDone && (millis() - g_clkEnterMs) >= 350) {
        g_clkPreviewDone = true;
        runPreview = true;
    }

    const int16_t roundedTemp = wx.valid ? static_cast<int16_t>(lroundf(wx.tempC)) : -999;
    const int8_t curDay = hasTime ? static_cast<int8_t>(ti.tm_mday) : -1;
    const bool footerChanged = fullCardRedraw || (curDay != g_clkLastDay) ||
                               (wx.valid != g_clkLastWxValid) || (roundedTemp != g_clkLastTemp);

    if (theme == 0) {
        // 0: YAPRAK SAAT
        const uint16_t cardBg = p.cardTop;
        if (fullCardRedraw) {
            nxFillRect(16, 36, 186, 148, cardBg);
            nxDrawRect(16, 36, 186, 148, p.border);
            nxFillRect(236, 36, 186, 148, cardBg);
            nxDrawRect(236, 36, 186, 148, p.border);
            nxFillCircle(219, 88, 5, p.accent);
            nxFillCircle(219, 128, 5, p.accent);
            nxFillRect(428, 36, 36, 148, p.surface);
            nxDrawRect(428, 36, 36, 148, p.border);
            nxDrawText(446, 46, "SN", NxFont::F8X16, p.muted, p.surface, false, NxAlign::CENTER);
        }
        if (hh != g_clkLastH) {
            const bool doAnim = (!fullCardRedraw && g_clkLastH >= 0);
            g_clkLastH = hh;
            if (doAnim) animateFlipCardNx(16, 36, 186, 148, hh, cardBg);
            else {
                nxDrawBigDigit(36, 56, 62, 106, 10, (hh >= 0) ? ('0' + hh / 10) : '-', p.text, cardBg, 0);
                nxDrawBigDigit(116, 56, 62, 106, 10, (hh >= 0) ? ('0' + hh % 10) : '-', p.text, cardBg, 0);
                drawFlipHinge(16, 36, 186);
            }
        }
        if (mm != g_clkLastM) {
            const bool doAnim = (!fullCardRedraw && g_clkLastM >= 0);
            g_clkLastM = mm;
            if (doAnim) animateFlipCardNx(236, 36, 186, 148, mm, cardBg);
            else {
                nxDrawBigDigit(256, 56, 62, 106, 10, (mm >= 0) ? ('0' + mm / 10) : '-', p.text, cardBg, 0);
                nxDrawBigDigit(336, 56, 62, 106, 10, (mm >= 0) ? ('0' + mm % 10) : '-', p.text, cardBg, 0);
                drawFlipHinge(236, 36, 186);
            }
        } else if (runPreview && mm >= 0) {
            animateFlipCardNx(236, 36, 186, 148, mm, cardBg);
        }
        if (ss != g_clkLastS) {
            g_clkLastS = ss;
            char secBuf[6];
            if (ss >= 0) snprintf(secBuf, sizeof(secBuf), "%02d", ss);
            else strlcpy(secBuf, "--", sizeof(secBuf));
            nxDrawText(446, 72, secBuf, NxFont::F10X20, p.accent, p.surface, true, NxAlign::CENTER);
            const int16_t barMax = 68;
            const int16_t barH = (ss >= 0) ? static_cast<int16_t>((ss * barMax) / 59) : 0;
            nxFillRect(441, 102, 10, barMax, p.bg);
            if (barH > 0) nxFillRect(441, 102 + (barMax - barH), 10, barH, p.accent);
        }
        if (footerChanged) {
            g_clkLastDay = curDay; g_clkLastWxValid = wx.valid; g_clkLastTemp = roundedTemp;
            drawClockFooterBar(ti, hasTime, cfg, wx, p.surface, p.border, p.text, p.accent2, false);
        }
    } else if (theme == 1) {
        // 1: 4-TUBE HOT-PLASMA IN-18 NIXIE CLOCK (with organic flicker, ignition flash & hourly slot-machine)
        const uint32_t now = millis();
        const bool hd = cfg.nixieHdFlicker;

        // Auto hourly anti-poisoning slot-machine sweep at HH:00:00
        if (hasTime && ti.tm_min == 0 && ti.tm_sec == 0 && ti.tm_hour != g_nixieLastSlotHour) {
            g_nixieLastSlotHour = ti.tm_hour;
            uiNxClockTriggerSlotMachine();
        }

        if (fullCardRedraw) {
            nxDrawPicCrop(0, 29, SCREEN_W, 211, PIC_NIXIE_BG);
            for (int i = 0; i < 4; ++i) {
                g_clkPrevDigits[i] = d[i];
                g_nixieIgniteTicks[i] = 0;
                nxDrawPic(NIXIE_TUBE_X[i], NIXIE_TUBE_Y, nixieDigitPicId(static_cast<uint8_t>(d[i]), g_nixiePhase[i], hd));
            }
            g_clkLastS = ss;
            if (hd) {
                nxDrawPic(NIXIE_COLON_X, NIXIE_COLON_Y, nixieColonPicId(g_nixieColonPhase, ss < 0 || (ss % 2) == 0, true));
            } else {
                drawLegacyNixieColon(ss < 0 || (ss % 2) == 0);
            }
        } else if (g_nixieSlotStep > 0) {
            // Slot-machine cathode anti-poisoning sweep (1..20 steps @ 35ms)
            if ((now - g_nixieLastSlotMs) >= 35) {
                g_nixieLastSlotMs = now;
                for (int i = 0; i < 4; ++i) {
                    const uint8_t sd = static_cast<uint8_t>((d[i] + g_nixieSlotStep + i * 2) % 10);
                    nxDrawPic(NIXIE_TUBE_X[i], NIXIE_TUBE_Y, nixieDigitPicId(sd, 1, hd));
                }
                ++g_nixieSlotStep;
                if (g_nixieSlotStep > 16) {
                    g_nixieSlotStep = 0;
                    for (int i = 0; i < 4; ++i) {
                        g_clkPrevDigits[i] = d[i];
                        nxDrawPic(NIXIE_TUBE_X[i], NIXIE_TUBE_Y, nixieDigitPicId(static_cast<uint8_t>(d[i]), g_nixiePhase[i], hd));
                    }
                }
            }
        } else {
            for (int i = 0; i < 4; ++i) {
                if (d[i] != g_clkPrevDigits[i]) {
                    g_clkPrevDigits[i] = d[i];
                    g_nixieIgniteTicks[i] = 2; // 2-frame hot surge ignition flash
                    g_nixiePhase[i] = 1;
                    nxDrawPic(NIXIE_TUBE_X[i], NIXIE_TUBE_Y, nixieDigitPicId(static_cast<uint8_t>(d[i]), 1, hd));
                }
            }
            if (ss != g_clkLastS) {
                g_clkLastS = ss;
                const bool colonOn = (ss < 0 || (ss % 2) == 0);
                if (hd) {
                    nxDrawPic(NIXIE_COLON_X, NIXIE_COLON_Y, nixieColonPicId(g_nixieColonPhase, colonOn, true));
                } else {
                    drawLegacyNixieColon(colonOn);
                }
            }
            // Asynchronous 4-frame plasma halo flicker (~75ms -> ~13 FPS across tubes)
            if (hd && (now - g_nixieLastFlickerMs) >= 75) {
                g_nixieLastFlickerMs = now;
                const uint8_t tiIdx = static_cast<uint8_t>(random(0, 4));
                if (g_nixieIgniteTicks[tiIdx] > 0) {
                    --g_nixieIgniteTicks[tiIdx];
                    g_nixiePhase[tiIdx] = (g_nixieIgniteTicks[tiIdx] > 0) ? 1 : 3;
                } else {
                    // Weighted organic schedule: mostly warm normal/surge/pulse with occasional micro-dip
                    const uint8_t r = static_cast<uint8_t>(random(0, 10));
                    const uint8_t nextPh = (r < 3) ? 0 : ((r < 6) ? 1 : ((r < 8) ? 3 : 2));
                    if (nextPh != g_nixiePhase[tiIdx]) {
                        g_nixiePhase[tiIdx] = nextPh;
                        nxDrawPic(NIXIE_TUBE_X[tiIdx], NIXIE_TUBE_Y,
                                  nixieDigitPicId(static_cast<uint8_t>(d[tiIdx]), nextPh, true));
                    }
                }
                if (ss < 0 || (ss % 2) == 0) {
                    g_nixieColonPhase = (g_nixieColonPhase + 1) & 0x03U;
                    nxDrawPic(NIXIE_COLON_X, NIXIE_COLON_Y, nixieColonPicId(g_nixieColonPhase, true, true));
                }
            }
        }
        if (footerChanged) {
            g_clkLastDay = curDay; g_clkLastWxValid = wx.valid; g_clkLastTemp = roundedTemp;
            drawClockFooterBar(ti, hasTime, cfg, wx, 0x1061, 0x4163, 0xEDE6, 0xFC85, true);
        }
    } else if (theme == 2) {
        // 2: DİJİTAL LED
        const bool light = uiIsLightTheme();
        const uint16_t bezelBg = light ? 0xB5D4 : 0x0000;
        const uint16_t ledFg   = light ? 0x18E3 : p.cyan;
        const uint16_t ledDim  = light ? 0x9CF0 : 0x0184;
        const uint16_t borderC = light ? 0x4228 : p.cyan;
        if (fullCardRedraw) {
            nxFillRect(16, 36, 448, 148, bezelBg);
            nxDrawRect(16, 36, 448, 148, borderC);
            nxDrawText(28, 44, "24H", NxFont::F8X16, ledFg, bezelBg, false, NxAlign::LEFT);
        }
        if (hh != g_clkLastH) {
            g_clkLastH = hh;
            nxDrawBigDigit(32, 62, 62, 102, 10, (hh >= 0) ? ('0' + hh / 10) : '-', ledFg, bezelBg, ledDim);
            nxDrawBigDigit(104, 62, 62, 102, 10, (hh >= 0) ? ('0' + hh % 10) : '-', ledFg, bezelBg, ledDim);
        }
        if (mm != g_clkLastM) {
            g_clkLastM = mm;
            nxDrawBigDigit(194, 62, 62, 102, 10, (mm >= 0) ? ('0' + mm / 10) : '-', ledFg, bezelBg, ledDim);
            nxDrawBigDigit(266, 62, 62, 102, 10, (mm >= 0) ? ('0' + mm % 10) : '-', ledFg, bezelBg, ledDim);
        }
        if (ss != g_clkLastS) {
            g_clkLastS = ss;
            const uint16_t colonCol = (ss >= 0 && (ss % 2) == 1) ? ledDim : ledFg;
            nxFillCircle(178, 92, 5, colonCol);
            nxFillCircle(178, 132, 5, colonCol);
            nxDrawBigDigit(350, 96, 44, 68, 7, (ss >= 0) ? ('0' + ss / 10) : '-', ledFg, bezelBg, ledDim);
            nxDrawBigDigit(402, 96, 44, 68, 7, (ss >= 0) ? ('0' + ss % 10) : '-', ledFg, bezelBg, ledDim);
        }
        if (footerChanged) {
            g_clkLastDay = curDay; g_clkLastWxValid = wx.valid; g_clkLastTemp = roundedTemp;
            drawClockFooterBar(ti, hasTime, cfg, wx, bezelBg, borderC, ledFg, p.accent2, false);
        }
    } else if (theme == 5) {
        // 5: MARIO SAAT
        const int16_t bx[4] = {36, 108, 212, 284};
        if (fullCardRedraw || footerChanged) {
            g_clkLastDay = curDay; g_clkLastWxValid = wx.valid; g_clkLastTemp = roundedTemp;
            drawMarioBackgroundNx(ti, hasTime, cfg, wx);
            for (int i = 0; i < 4; ++i) g_clkPrevDigits[i] = -2;
            g_clkLastS = -2;
        }
        for (int i = 0; i < 3; ++i) {
            if (d[i] != g_clkPrevDigits[i]) {
                g_clkPrevDigits[i] = d[i];
                nxDrawPic(bx[i], 76, static_cast<uint16_t>(PIC_MARIO_BLK_BASE + (d[i] % 10)));
            }
        }
        if (g_clkPrevDigits[3] < 0) {
            g_clkPrevDigits[3] = d[3];
            nxDrawPic(bx[3], 76, static_cast<uint16_t>(PIC_MARIO_BLK_BASE + (d[3] % 10)));
            nxDrawPic(297, 172, PIC_MARIO_STAND);
        } else if (d[3] != g_clkPrevDigits[3]) {
            const int8_t oldD = g_clkPrevDigits[3];
            g_clkPrevDigits[3] = d[3];
            animateMarioJumpHitNx(oldD, d[3]);
        } else if (runPreview) {
            animateMarioJumpHitNx((d[3] + 9) % 10, d[3]);
        }
        if (ss != g_clkLastS) {
            g_clkLastS = ss;
            const uint16_t cc = (ss >= 0 && (ss % 2) == 1) ? 0x2292 : 0xFFFF;
            nxFillRect(187, 95, 8, 8, cc);
            nxFillRect(187, 117, 8, 8, cc);
        }
    } else {
        // 6: TETRIS SAAT
        if (fullCardRedraw) {
            drawTetrisFrameNx();
            for (int i = 0; i < 4; ++i) {
                g_clkPrevDigits[i] = d[i];
                drawTetrisColumnStaticNx(i, d[i]);
            }
        } else {
            bool anyDigitAnim = false;
            for (int i = 0; i < 4; ++i) {
                if (d[i] != g_clkPrevDigits[i]) {
                    g_clkPrevDigits[i] = d[i];
                    animateTetrisDigitDropNx(i, d[i]);
                    anyDigitAnim = true;
                }
            }
            if (!anyDigitAnim && runPreview) {
                animateTetrisDigitDropNx(3, d[3]);
            }
        }
        if (ss != g_clkLastS) {
            g_clkLastS = ss;
            const uint16_t cc = (ss >= 0 && (ss % 2) == 1) ? 0x2104 : p.gold;
            drawTetroCellNx(158, 136, 14, cc);
            drawTetroCellNx(158, 170, 14, cc);

            const uint8_t piece = (ss >= 0) ? static_cast<uint8_t>((ss / 5) % 7) : 0;
            if (piece != g_tetrisNextIdx) {
                g_tetrisNextIdx = piece;
                drawTetrisPieceNx(366, 56, piece);
            }
            char sBuf[12];
            if (ss >= 0) snprintf(sBuf, sizeof(sBuf), "SN: %02d", ss);
            else strlcpy(sBuf, "SN: --", sizeof(sBuf));
            nxDrawText(402, 114, sBuf, NxFont::F10X20, p.cyan, p.surface, true, NxAlign::CENTER);
        }
        if (footerChanged) {
            g_clkLastDay = curDay; g_clkLastWxValid = wx.valid; g_clkLastTemp = roundedTemp;
            char dBuf[20];
            if (hasTime) snprintf(dBuf, sizeof(dBuf), "%02d %s %s", ti.tm_mday, TR_MONTHS_SHORT[ti.tm_mon % 12], TR_DAYS_SHORT[ti.tm_wday % 7]);
            else strlcpy(dBuf, "TARİH --", sizeof(dBuf));
            nxDrawText(402, 144, dBuf, NxFont::F8X16, p.text, p.surface, true, NxAlign::CENTER);

            char wBuf[20];
            if (wx.valid) snprintf(wBuf, sizeof(wBuf), "%d°C", roundedTemp);
            else strlcpy(wBuf, cfg.city, sizeof(wBuf));
            nxDrawText(402, 168, wBuf, NxFont::F10X20, p.accent2, p.surface, true, NxAlign::CENTER);
        }
    }

    nxUpdate();
}

void uiNxWeatherDraw(const DeviceConfig& cfg, const WeatherData& wx, bool fetching) {
    const auto& p = uiPalette();
    nxClear(p.bg);
    char hdr[48];
    snprintf(hdr, sizeof(hdr), "Hava • %s", cfg.city);
    drawTopBar(hdr, "", fetching, true);

    if (!wx.valid) {
        nxFillRoundRect(24, 52, 432, 160, 10, p.surface);
        nxDrawRoundRect(24, 52, 432, 160, 10, p.border);
        nxDrawText(240, 108, wx.hasError ? wx.errorMsg : "Hava durumu yükleniyor...", NxFont::F12X24,
                   wx.hasError ? p.err : p.accent, p.surface, true, NxAlign::CENTER);
        nxDrawText(240, 146, "Open-Meteo verisi bekleniyor", NxFont::F8X16, p.muted, p.surface, true, NxAlign::CENTER);
        drawTouchBottomNav(1);
        nxUpdate();
        return;
    }

    nxFillRoundRect(12, 34, 456, 110, 10, p.surface);
    nxDrawRoundRect(12, 34, 456, 110, 10, p.accent);
    nxDrawWeatherIcon(60, 88, 30, wx.wmoCode, wx.isDay, p.surface);

    char tempStr[8];
    snprintf(tempStr, sizeof(tempStr), "%d", static_cast<int>(lroundf(wx.tempC)));
    int16_t tx = 102;
    for (size_t i = 0; tempStr[i]; ++i) {
        nxDrawBigDigit(tx, 54, 32, 60, 6, tempStr[i], p.text, p.surface, 0);
        tx += 37;
    }
    nxDrawText(tx + 2, 56, "°C", NxFont::F12X24, p.accent2, p.surface, false, NxAlign::LEFT);

    nxDrawText(248, 40, wmoToTurkish(wx.wmoCode), NxFont::F10X20, p.accent, p.surface, false, NxAlign::LEFT);
    char m1[32], m2[24], m3[28];
    snprintf(m1, sizeof(m1), "Hissedilen: %.0f°C", wx.feelsLikeC);
    snprintf(m2, sizeof(m2), "Nem: %%%d", wx.humidity);
    snprintf(m3, sizeof(m3), "Rüzgar: %.0f km/s", wx.windKmh);
    nxDrawText(248, 68, m1, NxFont::F8X16, p.text, p.surface, false, NxAlign::LEFT);
    nxDrawText(248, 90, m2, NxFont::F8X16, p.muted, p.surface, false, NxAlign::LEFT);
    nxDrawText(248, 112, m3, NxFont::F8X16, p.muted, p.surface, false, NxAlign::LEFT);

    const int16_t cw = 110, gap = 5;
    for (int i = 0; i < 4; ++i) {
        const int16_t x = 12 + i * (cw + gap);
        const int16_t y = 152, ch = 82;
        nxFillRoundRect(x, y, cw, ch, 8, p.surface);
        nxDrawRoundRect(x, y, cw, ch, 8, (i == 0) ? p.accent2 : p.border);
        nxDrawText(x + cw / 2, y + 6, dayLabelFromIso(wx.daily[i].dateIso, i),
                   NxFont::F8X16, p.accent, p.surface, true, NxAlign::CENTER);
        if (i == 0) nxDrawText(x + cw - 6, y + 6, "24s", NxFont::F8X16, p.accent2, p.surface, false, NxAlign::RIGHT);
        nxDrawWeatherIcon(x + cw / 2, y + 40, 12, wx.daily[i].wmoCode, true, p.surface);

        char rangeBuf[20];
        snprintf(rangeBuf, sizeof(rangeBuf), "%.0f° / %.0f°", wx.daily[i].tempMax, wx.daily[i].tempMin);
        nxDrawText(x + cw / 2, y + 60, rangeBuf, NxFont::F8X16, p.text, p.surface, true, NxAlign::CENTER);
    }

    drawTouchBottomNav(1);
    nxUpdate();
}

void uiNxWeatherDrawHourly(const DeviceConfig& cfg, const WeatherData& wx, uint8_t dayIdx, bool fetching) {
    const auto& p = uiPalette();
    nxClear(p.bg);
    dayIdx %= 4;
    char hdr[48];
    snprintf(hdr, sizeof(hdr), "24s • %s", cfg.city);
    drawTopBar(hdr, "", fetching, true, false, true, true);

    // 4 tappable day pills
    const int16_t pw = 110, gap = 5;
    for (int i = 0; i < 4; ++i) {
        const int16_t x = 12 + i * (pw + gap);
        const bool sel = (i == dayIdx);
        const uint16_t bg = sel ? p.accent : p.surface;
        const uint16_t fg = sel ? (uiIsLightTheme() ? p.onAccent : p.bg) : p.text;
        nxFillRoundRect(x, 34, pw, 22, 6, bg);
        nxDrawRoundRect(x, 34, pw, 22, 6, sel ? p.accent : p.border);
        nxDrawText(x + pw / 2, 37, dayLabelFromIso(wx.daily[i].dateIso, i), NxFont::F8X16, fg, bg, false, NxAlign::CENTER);
    }

    if (!wx.valid || !wx.hasHourly) {
        nxFillRoundRect(12, 62, 456, 170, 8, p.surface);
        nxDrawRoundRect(12, 62, 456, 170, 8, p.border);
        nxDrawText(240, 134, "Saatlik tahmin verisi henüz yok", NxFont::F10X20, p.muted, p.surface, true, NxAlign::CENTER);
        drawTouchBottomNav(1);
        nxUpdate();
        return;
    }

    nxFillRoundRect(12, 62, 456, 170, 8, p.surface);
    nxDrawRoundRect(12, 62, 456, 170, 8, p.border);

    int8_t tMin = 120, tMax = -120;
    for (int h = 0; h < 24; ++h) {
        if (wx.hourlyTemp[dayIdx][h] < tMin) tMin = wx.hourlyTemp[dayIdx][h];
        if (wx.hourlyTemp[dayIdx][h] > tMax) tMax = wx.hourlyTemp[dayIdx][h];
    }
    if (tMax <= tMin) tMax = tMin + 1;

    const int16_t gx = 26, gy = 86, gh = 114, barW = 13, step = 18;
    for (int h = 0; h < 24; ++h) {
        const int8_t t = wx.hourlyTemp[dayIdx][h];
        const uint8_t pop = wx.hourlyPop[dayIdx][h];
        const int16_t x = gx + h * step;
        const int16_t bh = max<int16_t>(6, static_cast<int16_t>(((t - tMin) * (gh - 18)) / (tMax - tMin)) + 14);
        const uint16_t col = (pop >= 45) ? p.cyan : ((t >= 25) ? p.warn : p.accent);
        nxFillRect(x, gy + gh - bh, barW, bh, col);

        if ((h % 3) == 0) {
            char hLbl[4], tLbl[6];
            snprintf(hLbl, sizeof(hLbl), "%02d", h);
            snprintf(tLbl, sizeof(tLbl), "%d°", t);
            nxDrawText(x + barW / 2, 68, tLbl, NxFont::F8X16, p.text, p.surface, true, NxAlign::CENTER);
            nxDrawText(x + barW / 2, gy + gh + 6, hLbl, NxFont::F8X16, p.muted, p.surface, true, NxAlign::CENTER);
        }
    }

    drawTouchBottomNav(1);
    nxUpdate();
}

void uiNxMarketDraw(const DeviceConfig& cfg, const MarketData& mk, uint8_t focusRow, bool fetching) {
    (void)cfg;
    const auto& p = uiPalette();
    nxClear(p.bg);
    drawTopBar("Piyasa • TCMB & Altın", "Yenile", fetching, false, false, true);

    if (!mk.valid) {
        nxFillRoundRect(24, 52, 432, 160, 10, p.surface);
        nxDrawRoundRect(24, 52, 432, 160, 10, p.border);
        nxDrawText(240, 110, mk.hasError ? mk.errorMsg : "Piyasa verisi yükleniyor...", NxFont::F12X24,
                   mk.hasError ? p.err : p.gold, p.surface, true, NxAlign::CENTER);
        nxDrawText(240, 146, "TCMB XML ve Altın kuru bekleniyor", NxFont::F8X16, p.muted, p.surface, true, NxAlign::CENTER);
        drawTouchBottomNav(2);
        nxUpdate();
        return;
    }

    const uint8_t active = focusRow % 5;
    for (uint8_t i = 0; i < 5; ++i) {
        drawMarketRowByIndex(mk, i, i == active);
    }
    drawTouchBottomNav(2);
    nxUpdate();
}

void uiNxMarketUpdateHighlight(const MarketData& mk, uint8_t prevRow, uint8_t newRow) {
    if (!mk.valid) return;
    prevRow %= 5;
    newRow %= 5;
    if (prevRow != newRow) drawMarketRowByIndex(mk, prevRow, false);
    drawMarketRowByIndex(mk, newRow, true);
    nxUpdate();
}

void uiNxWorldDraw(const DeviceConfig& cfg, bool fetching) {
    const auto& p = uiPalette();
    nxClear(p.bg);
    drawTopBar("Dünya Saatleri", "4 Şehir", fetching, false);

    time_t nowUtc = time(nullptr);
    const bool timeValid = (nowUtc > 1700000000);
    struct tm localTm{};
    int localYday = -1;
    if (timeValid && getLocalTime(&localTm, 2)) localYday = localTm.tm_yday;

    const int16_t cw = 224, ch = 94;
    for (int i = 0; i < 4; ++i) {
        const int16_t x = 12 + (i % 2) * (cw + 8);
        const int16_t y = 36 + (i / 2) * (ch + 6);
        nxFillRoundRect(x, y, cw, ch, 9, p.surface);
        nxDrawRoundRect(x, y, cw, ch, 9, p.border);

        const WorldCity& wc = cfg.worldCities[i];
        time_t cityTime = nowUtc + static_cast<time_t>(wc.utcOffsetMin) * 60;
        struct tm ct{};
        gmtime_r(&cityTime, &ct);

        const bool isDay = timeValid ? (ct.tm_hour >= 6 && ct.tm_hour < 19) : true;
        nxFillCircle(x + cw - 16, y + 16, 5, isDay ? p.accent2 : p.cyan);
        nxDrawText(x + 12, y + 8, wc.name, NxFont::F10X20, p.accent, p.surface, true, NxAlign::LEFT);

        char tBuf[10];
        if (timeValid) snprintf(tBuf, sizeof(tBuf), "%02d:%02d", ct.tm_hour, ct.tm_min);
        else strlcpy(tBuf, "--:--", sizeof(tBuf));
        nxDrawText(x + 12, y + 34, tBuf, NxFont::F16X32, p.text, p.surface, true, NxAlign::LEFT);

        const int offH = wc.utcOffsetMin / 60;
        const int offM = abs(wc.utcOffsetMin % 60);
        const char* dayRel = "Bugün";
        if (timeValid && localYday >= 0) {
            if (ct.tm_yday > localYday || (localYday > 350 && ct.tm_yday < 5)) dayRel = "Yarın";
            else if (ct.tm_yday < localYday) dayRel = "Dün";
        }
        char meta[28];
        if (offM == 0) snprintf(meta, sizeof(meta), "%s • UTC%+d", dayRel, offH);
        else snprintf(meta, sizeof(meta), "%s • UTC%+d:%02d", dayRel, offH, offM);
        nxDrawText(x + 12, y + ch - 22, meta, NxFont::F8X16, p.muted, p.surface, true, NxAlign::LEFT);
    }

    drawTouchBottomNav(5);
    nxUpdate();
}

void uiNxAlarmDraw(const DeviceConfig& cfg, int8_t editIdx, uint8_t editField, bool fetching) {
    (void)editField;
    const auto& p = uiPalette();
    nxClear(p.bg);

    if (editIdx >= 0 && editIdx < 3) {
        const AlarmItem& a = cfg.alarms[editIdx];
        char hdr[36];
        snprintf(hdr, sizeof(hdr), "Alarm %d Düzenle", editIdx + 1);
        drawTopBar(hdr, "", fetching, true, false, true, true);

        nxFillRoundRect(12, 34, 456, 198, 8, p.surface);
        nxDrawRoundRect(12, 34, 456, 198, 8, p.accent);

        // Hour [-] HH [+] and Minute [-] MM [+] touch controls
        char hStr[4], mStr[4];
        snprintf(hStr, sizeof(hStr), "%02u", a.hour);
        snprintf(mStr, sizeof(mStr), "%02u", a.minute);

        // Hour block (x: 24..216, y: 44..116)
        nxFillRoundRect(24, 52, 42, 44, 6, p.cardTop);
        nxDrawRoundRect(24, 52, 42, 44, 6, p.border);
        nxDrawText(45, 64, "-", NxFont::F10X20, p.text, p.cardTop, false, NxAlign::CENTER);

        nxFillRoundRect(72, 44, 96, 60, 8, p.bg);
        nxDrawRoundRect(72, 44, 96, 60, 8, p.accent);
        nxDrawText(120, 58, hStr, NxFont::F16X32, p.text, p.bg, false, NxAlign::CENTER);

        nxFillRoundRect(174, 52, 42, 44, 6, p.cardTop);
        nxDrawRoundRect(174, 52, 42, 44, 6, p.border);
        nxDrawText(195, 64, "+", NxFont::F10X20, p.text, p.cardTop, false, NxAlign::CENTER);

        nxFillCircle(240, 64, 4, p.accent);
        nxFillCircle(240, 84, 4, p.accent);

        // Minute block (x: 264..456, y: 44..116)
        nxFillRoundRect(264, 52, 42, 44, 6, p.cardTop);
        nxDrawRoundRect(264, 52, 42, 44, 6, p.border);
        nxDrawText(285, 64, "-", NxFont::F10X20, p.text, p.cardTop, false, NxAlign::CENTER);

        nxFillRoundRect(312, 44, 96, 60, 8, p.bg);
        nxDrawRoundRect(312, 44, 96, 60, 8, p.accent);
        nxDrawText(360, 58, mStr, NxFont::F16X32, p.text, p.bg, false, NxAlign::CENTER);

        nxFillRoundRect(414, 52, 42, 44, 6, p.cardTop);
        nxDrawRoundRect(414, 52, 42, 44, 6, p.border);
        nxDrawText(435, 64, "+", NxFont::F10X20, p.text, p.cardTop, false, NxAlign::CENTER);

        // Repeat toggle button (x: 24..216, y: 120..158)
        nxFillRoundRect(24, 120, 192, 38, 6, p.cardTop);
        nxDrawRoundRect(24, 120, 192, 38, 6, p.accent2);
        nxDrawText(120, 131, repeatLabel(a.repeatMode), NxFont::F8X16, p.accent2, p.cardTop, false, NxAlign::CENTER);

        // Sound source toggle button (x: 228..456, y: 120..158)
        char sndBuf[32];
        if (a.soundMode == 1 && cfg.radioStationCount > 0) {
            const char* stNm = cfg.radioStations[a.radioStationIdx % cfg.radioStationCount].name;
            snprintf(sndBuf, sizeof(sndBuf), "Radyo: %.14s", stNm);
        } else {
            strlcpy(sndBuf, "Ses: Zil", sizeof(sndBuf));
        }
        nxFillRoundRect(228, 120, 228, 38, 6, p.cardTop);
        nxDrawRoundRect(228, 120, 228, 38, 6, p.radio);
        nxDrawText(342, 131, sndBuf, NxFont::F8X16, p.radio, p.cardTop, false, NxAlign::CENTER);

        // Save button (x: 130..350, y: 172..220)
        nxFillRoundRect(130, 172, 220, 46, 8, p.ok);
        nxDrawRoundRect(130, 172, 220, 46, 8, p.accent2);
        nxDrawText(240, 185, "Kaydet ve Dön", NxFont::F10X20, p.onAccent, p.ok, false, NxAlign::CENTER);

        drawTouchBottomNav(5);
        nxUpdate();
        return;
    }

    drawTopBar("Alarmlar", "", fetching, true);
    for (uint8_t i = 0; i < 3; ++i) {
        const AlarmItem& a = cfg.alarms[i];
        const int16_t y = 36 + i * 60;
        const int16_t h = 54;
        const uint16_t border = a.enabled ? p.ok : p.border;

        nxFillRoundRect(12, y, 456, h, 8, p.surface);
        nxDrawRoundRect(12, y, 456, h, 8, border);

        char tbuf[10];
        snprintf(tbuf, sizeof(tbuf), "%02u:%02u", a.hour, a.minute);
        nxDrawText(26, y + 6, tbuf, NxFont::F12X24, a.enabled ? p.text : p.muted, p.surface, false, NxAlign::LEFT);
        nxDrawText(98, y + 10, "Düzenle >", NxFont::F8X16, p.accent, p.surface, false, NxAlign::LEFT);

        char sub[56];
        if (a.soundMode == 1 && cfg.radioStationCount > 0) {
            const char* stNm = cfg.radioStations[a.radioStationIdx % cfg.radioStationCount].name;
            snprintf(sub, sizeof(sub), "%s • %.11s • Radyo:%s", repeatLabel(a.repeatMode), a.label, stNm);
        } else {
            snprintf(sub, sizeof(sub), "%s • %s • Zil", a.label, repeatLabel(a.repeatMode));
        }
        nxDrawText(26, y + 32, sub, NxFont::F8X16, p.muted, p.surface, false, NxAlign::LEFT);

        const uint16_t pillCol = a.enabled ? p.ok : p.cardTop;
        nxFillRoundRect(374, y + 11, 82, 32, 6, pillCol);
        nxDrawRoundRect(374, y + 11, 82, 32, 6, a.enabled ? p.ok : p.border);
        nxDrawText(415, y + 19, a.enabled ? "AÇIK" : "KAPALI", NxFont::F8X16,
                   a.enabled ? p.onAccent : p.text, pillCol, false, NxAlign::CENTER);
    }

    nxDrawText(240, 218, "Saate dokun: Düzenle  •  Sağ düğme: Aç / Kapa",
               NxFont::F8X16, p.muted, p.bg, false, NxAlign::CENTER);
    drawTouchBottomNav(5);
    nxUpdate();
}

void uiNxAlarmRingingDraw(const AlarmItem& alarm, bool invertPhase, bool fullRedraw, const char* soundSub) {
    const auto& p = uiPalette();
    const uint16_t frameCol = invertPhase ? p.err : p.bg;
    const uint16_t border = invertPhase ? p.accent2 : p.err;

    if (fullRedraw) {
        nxClear(p.bg);
        nxFillRect(0, 0, SCREEN_W, 10, frameCol);
        nxFillRect(0, 262, SCREEN_W, 10, frameCol);
        nxFillRect(0, 10, 10, 252, frameCol);
        nxFillRect(470, 10, 10, 252, frameCol);

        nxFillRoundRect(24, 24, 432, 150, 12, p.surface);
        nxDrawRoundRect(24, 24, 432, 150, 12, border);
        nxDrawText(240, 36, "ALARM ÇALIYOR!", NxFont::F12X24, p.accent2, p.surface, false, NxAlign::CENTER);

        char tbuf[10];
        snprintf(tbuf, sizeof(tbuf), "%02u:%02u", alarm.hour, alarm.minute);
        nxDrawText(240, 74, tbuf, NxFont::F16X32, p.text, p.surface, false, NxAlign::CENTER);
        nxDrawText(240, 122, alarm.label, NxFont::F10X20, p.muted, p.surface, false, NxAlign::CENTER);
        if (soundSub && soundSub[0]) {
            nxDrawText(240, 148, soundSub, NxFont::F8X16, p.radio, p.surface, false, NxAlign::CENTER);
        }

        nxFillRoundRect(24, 190, 206, 56, 8, p.err);
        nxDrawText(127, 208, "DURDUR", NxFont::F10X20, p.onAccent, p.err, false, NxAlign::CENTER);

        nxFillRoundRect(250, 190, 206, 56, 8, p.surface);
        nxDrawRoundRect(250, 190, 206, 56, 8, p.accent);
        nxDrawText(353, 208, "5 DK ERTELE", NxFont::F10X20, p.text, p.surface, false, NxAlign::CENTER);
        nxUpdate();
        return;
    }

    nxFillRect(0, 0, SCREEN_W, 10, frameCol);
    nxFillRect(0, 262, SCREEN_W, 10, frameCol);
    nxFillRect(0, 10, 10, 252, frameCol);
    nxFillRect(470, 10, 10, 252, frameCol);
    nxDrawRoundRect(24, 24, 432, 150, 12, border);
    nxUpdate();
}

void uiNxNewsDraw(const NewsData& news, uint8_t itemIdx, bool fetching) {
    const auto& p = uiPalette();
    nxClear(p.bg);
    const uint8_t topicIdx = (news.topic < static_cast<uint8_t>(NewsTopic::COUNT)) ? news.topic : 0;
    drawTopBar("Haberler", "", fetching, true);

    // 5 tappable category tabs (y: 34..56)
    const char* shortCats[5] = {"Gündem", "Tekno", "Eko", "Bilim", "Spor"};
    for (uint8_t i = 0; i < 5; ++i) {
        const int16_t x0 = 12 + i * 92;
        const bool sel = (i == topicIdx);
        const uint16_t bg = sel ? p.accent : p.surface;
        const uint16_t fg = sel ? (uiIsLightTheme() ? p.onAccent : p.bg) : p.muted;
        nxFillRoundRect(x0, 34, 88, 22, 5, bg);
        nxDrawRoundRect(x0, 34, 88, 22, 5, sel ? p.accent : p.border);
        nxDrawText(x0 + 44, 37, shortCats[i], NxFont::F8X16, fg, bg, false, NxAlign::CENTER);
    }

    if (!news.valid || news.count == 0) {
        nxFillRoundRect(12, 62, 456, 130, 8, p.surface);
        nxDrawRoundRect(12, 62, 456, 130, 8, p.border);
        nxDrawText(240, 106, news.hasError ? news.errorMsg : "Haberler yükleniyor...", NxFont::F10X20,
                   news.hasError ? p.err : p.accent, p.surface, true, NxAlign::CENTER);
        nxDrawText(240, 140, "Google Haberler TR bekleniyor", NxFont::F8X16, p.muted, p.surface, true, NxAlign::CENTER);
        drawTouchBottomNav(3);
        nxUpdate();
        return;
    }

    const uint8_t idx = itemIdx % news.count;
    const NewsItem& item = news.items[idx];

    nxFillRoundRect(12, 62, 456, 130, 8, p.surface);
    nxDrawRoundRect(12, 62, 456, 130, 8, p.border);
    nxDrawText(24, 68, TR_TOPIC_NAMES[topicIdx], NxFont::F8X16, p.accent, p.surface, false, NxAlign::LEFT);

    char countBuf[16];
    snprintf(countBuf, sizeof(countBuf), "%u / %u", idx + 1, news.count);
    nxDrawText(456, 68, countBuf, NxFont::F8X16, p.muted, p.surface, false, NxAlign::RIGHT);

    nxDrawWrappedText(24, 92, 432, 24, 3, item.title, NxFont::F10X20, p.text, p.surface, false);
    nxDrawHLine(24, 168, 432, p.border);
    nxDrawText(24, 173, item.source, NxFont::F8X16, p.accent2, p.surface, false, NxAlign::LEFT);
    nxDrawText(456, 173, item.timeStr, NxFont::F8X16, p.muted, p.surface, false, NxAlign::RIGHT);

    // Bottom touch buttons: [< Önceki] | 2/10 | [Sonraki >]
    nxFillRoundRect(12, 198, 150, 34, 7, p.cardTop);
    nxDrawRoundRect(12, 198, 150, 34, 7, p.border);
    nxDrawText(87, 207, "<  Önceki", NxFont::F8X16, p.text, p.cardTop, false, NxAlign::CENTER);

    nxDrawText(240, 207, countBuf, NxFont::F8X16, p.muted, p.bg, false, NxAlign::CENTER);

    nxFillRoundRect(318, 198, 150, 34, 7, p.cardTop);
    nxDrawRoundRect(318, 198, 150, 34, 7, p.accent);
    nxDrawText(393, 207, "Sonraki  >", NxFont::F8X16, p.accent, p.cardTop, false, NxAlign::CENTER);

    drawTouchBottomNav(3);
    nxUpdate();
}

void uiNxMusicDrawMeter(const RadioState& radio) {
    drawMusicMeterBars(radio);
    if (radio.sourceMode == static_cast<uint8_t>(AudioSourceMode::SD_MP3) && radio.isPlaying) {
        static uint32_t s_lastSec = 0xFFFFFFFFUL;
        if (radio.sdElapsedSec != s_lastSec) {
            s_lastSec = radio.sdElapsedSec;
            const auto& p = uiPalette();
            char tmBuf[32];
            snprintf(tmBuf, sizeof(tmBuf), "SD MP3 • %02lu:%02lu",
                     static_cast<unsigned long>(radio.sdElapsedSec / 60UL),
                     static_cast<unsigned long>(radio.sdElapsedSec % 60UL));
            nxFillRect(24, 77, 190, 16, p.surface);
            nxDrawText(24, 77, tmBuf, NxFont::F8X16, p.cyan, p.surface, false, NxAlign::LEFT);
        }
    }
    nxUpdate();
}

void uiNxMusicDrawVolume(uint8_t volume) {
    drawMusicVolumeBar(volume);
    nxUpdate();
}

void uiNxDrawVolumeBanner(uint8_t volume) {
    const auto& p = uiPalette();
    const uint8_t vol = constrain(volume, 0, 100);
    nxFillRect(114, 3, 252, 22, p.cardTop);
    nxDrawRect(114, 3, 252, 22, p.accent2);

    char vBuf[14];
    snprintf(vBuf, sizeof(vBuf), "SES %%%u", vol);
    nxDrawText(122, 6, vBuf, NxFont::F8X16, p.accent2, p.cardTop, false, NxAlign::LEFT);

    const int16_t bx = 204, by = 9, bw = 152, bh = 10;
    nxFillRect(bx, by, bw, bh, p.bg);
    const int16_t fw = static_cast<int16_t>((static_cast<int32_t>(bw) * vol) / 100);
    if (fw > 0) nxFillRect(bx, by, fw, bh, p.accent2);
    nxUpdate();
}

void uiNxDrawStatusBanner(const char* text, uint16_t accentCol) {
    const auto& p = uiPalette();
    const uint16_t col = (accentCol != 0) ? accentCol : p.accent2;
    nxFillRect(76, 3, 328, 22, p.cardTop);
    nxDrawRect(76, 3, 328, 22, col);
    nxDrawText(240, 6, (text && text[0]) ? text : "--", NxFont::F8X16, col, p.cardTop, false, NxAlign::CENTER);
    nxUpdate();
}

void uiNxMusicDraw(const DeviceConfig& cfg, const RadioState& radio, uint8_t selectedStationIdx, bool fetching) {
    const auto& p = uiPalette();
    const bool isSd = (radio.sourceMode == static_cast<uint8_t>(AudioSourceMode::SD_MP3));
    const uint16_t themeCol = isSd ? p.cyan : p.radio;
    nxClear(p.bg);
    drawTopBar(isSd ? "SD MP3 Çalar" : "İnternet Radyosu", "", fetching || radio.connecting, true);

    // Selector bar with < and > touch buttons
    nxFillRoundRect(12, 34, 44, 32, 6, p.cardTop);
    nxDrawRoundRect(12, 34, 44, 32, 6, themeCol);
    nxDrawText(34, 40, "<", NxFont::F10X20, themeCol, p.cardTop, false, NxAlign::CENTER);

    nxFillRoundRect(62, 34, 356, 32, 6, p.surface);
    nxDrawRoundRect(62, 34, 356, 32, 6, themeCol);

    char stBuf[64];
    if (isSd) {
        if (radio.sdTrackCount > 0) {
            const uint16_t idx = radio.sdTrackIdx % radio.sdTrackCount;
            const char* trk = radio.stationName[0] ? radio.stationName : "MP3";
            snprintf(stBuf, sizeof(stBuf), "%u/%u • %s",
                     static_cast<unsigned>(idx + 1),
                     static_cast<unsigned>(radio.sdTrackCount),
                     trk);
        } else if (!radio.sdMounted) {
            strlcpy(stBuf, "SD Kart Yok (DIP 3=ON)", sizeof(stBuf));
        } else {
            strlcpy(stBuf, "SD'de .mp3 bulunamadı", sizeof(stBuf));
        }
    } else {
        const uint8_t stCount = cfg.radioStationCount;
        if (stCount > 0) {
            const uint8_t idx = selectedStationIdx % stCount;
            const char* selName = cfg.radioStations[idx].name[0] ? cfg.radioStations[idx].name : "Kanal";
            const bool isCurrent = (idx == radio.stationIdx);
            snprintf(stBuf, sizeof(stBuf), "%u/%u • %s%s",
                     static_cast<unsigned>(idx + 1),
                     static_cast<unsigned>(stCount),
                     selName,
                     (isCurrent && radio.isPlaying) ? " (Çalıyor)" : "");
        } else {
            strlcpy(stBuf, "Kanal yok — Web UI'dan ekleyin", sizeof(stBuf));
        }
    }
    nxDrawText(240, 42, stBuf, NxFont::F8X16, p.text, p.surface, false, NxAlign::CENTER);

    nxFillRoundRect(424, 34, 44, 32, 6, p.cardTop);
    nxDrawRoundRect(424, 34, 44, 32, 6, themeCol);
    nxDrawText(446, 40, ">", NxFont::F10X20, themeCol, p.cardTop, false, NxAlign::CENTER);

    // Now-Playing + VU Card (y: 72..148)
    const uint16_t cardBorder = radio.hasError ? p.err : (radio.isPlaying ? themeCol : p.border);
    nxFillRoundRect(12, 72, 456, 76, 8, p.surface);
    nxDrawRoundRect(12, 72, 456, 76, 8, cardBorder);

    char statusLine[48];
    if (isSd && (radio.isPlaying || radio.sdPaused)) {
        snprintf(statusLine, sizeof(statusLine), "SD MP3 %s • %02lu:%02lu",
                 radio.isPlaying ? "Çalıyor" : "Duraklatıldı",
                 static_cast<unsigned long>(radio.sdElapsedSec / 60UL),
                 static_cast<unsigned long>(radio.sdElapsedSec % 60UL));
    } else if (radio.statusMsg[0]) {
        strlcpy(statusLine, radio.statusMsg, sizeof(statusLine));
    } else {
        strlcpy(statusLine, radio.isPlaying ? "CANLI MP3 • ES8388 I2S" : "Hazır", sizeof(statusLine));
    }
    nxDrawText(24, 77, statusLine, NxFont::F8X16,
               radio.hasError ? p.err : (radio.connecting ? p.accent2 : themeCol),
               p.surface, false, NxAlign::LEFT);

    const char* mainTitle = radio.streamTitle[0] ? radio.streamTitle
                          : (radio.stationName[0] ? radio.stationName : (isSd ? "SD MP3 Çalar" : "İnternet Radyosu"));
    nxDrawText(24, 98, mainTitle, NxFont::F10X20, p.text, p.surface, false, NxAlign::LEFT);
    drawMusicMeterBars(radio);

    // Direct touch volume slider (y: 154..184)
    drawMusicVolumeBar(cfg.volume);

    // Bottom 3 Action buttons (y: 190..232)
    nxFillRoundRect(12, 190, 136, 42, 7, p.cardTop);
    nxDrawRoundRect(12, 190, 136, 42, 7, themeCol);
    nxDrawText(80, 203, isSd ? "Mod: SD MP3" : "Mod: RADYO", NxFont::F8X16, themeCol, p.cardTop, false, NxAlign::CENTER);

    const bool active = radio.isPlaying || radio.connecting;
    const char* playTxt = active ? (isSd ? "DURAKLAT" : "DURDUR") : ((isSd && radio.sdPaused) ? "DEVAM" : "ÇAL");
    nxFillRoundRect(156, 190, 172, 42, 7, active ? themeCol : p.surface);
    nxDrawRoundRect(156, 190, 172, 42, 7, themeCol);
    nxDrawText(242, 201, playTxt, NxFont::F10X20,
               active ? p.onAccent : themeCol, active ? themeCol : p.surface, false, NxAlign::CENTER);

    if (isSd) {
        const bool needScan = (!radio.sdMounted || radio.sdTrackCount == 0);
        const uint16_t rCol = needScan ? p.accent2 : (radio.sdShuffle ? p.gold : p.muted);
        nxFillRoundRect(336, 190, 132, 42, 7, p.cardTop);
        nxDrawRoundRect(336, 190, 132, 42, 7, rCol);
        nxDrawText(402, 203,
                   needScan ? "SD Tara" : (radio.sdShuffle ? "Karışık: AÇ" : "Karışık: KAP"),
                   NxFont::F8X16, rCol, p.cardTop, false, NxAlign::CENTER);
    } else {
#if ENABLE_WLED
        const bool vuOn = (cfg.ledMode == static_cast<uint8_t>(LedMode::RADIO_VU) || cfg.ledMode == static_cast<uint8_t>(LedMode::AUTO));
        nxFillRoundRect(336, 190, 132, 42, 7, p.cardTop);
        nxDrawRoundRect(336, 190, 132, 42, 7, p.purple);
        nxDrawText(402, 203, vuOn ? "WLED: Oto VU" : "WLED: VU Aç", NxFont::F8X16, p.purple, p.cardTop, false, NxAlign::CENTER);
#else
        nxFillRoundRect(336, 190, 132, 42, 7, p.cardTop);
        nxDrawRoundRect(336, 190, 132, 42, 7, p.purple);
        nxDrawText(402, 203, "Gece Modu", NxFont::F8X16, p.purple, p.cardTop, false, NxAlign::CENTER);
#endif
    }

    drawTouchBottomNav(4);
    nxUpdate();
}

void uiNxMenuDraw(const DeviceConfig& cfg, bool hasUpdate) {
    (void)cfg;
    const auto& p = uiPalette();
    nxClear(p.bg);
    drawTopBar("Ana Menü", "", netIsFetching(), true);

    static constexpr struct {
        const char* title;
        const char* sub;
    } TILES[9] = {
        {"Saat",      "5 Tema"},
        {"Hava",      "Tahmin"},
        {"Piyasa",    "TCMB"},
        {"Dünya",     "4 Şehir"},
        {"Alarm",     "3 Alarm"},
        {"Haber",     "Gündem"},
        {"Radyo/SD",  "MP3 I2S"},
        {"AI Sohbet", "Bas-Konuş"},
        {"Ayarlar",   "Sistem"}
    };
    const uint16_t cols[9] = {p.accent, p.cyan, p.gold, p.accent2, p.err, p.purple, p.radio, p.cyan, p.muted};

    for (uint8_t i = 0; i < 9; ++i) {
        const int16_t col = i % 3;
        const int16_t row = i / 3;
        const int16_t w = 148, h = 62;
        const int16_t x = 10 + col * (w + 8);
        const int16_t y = 35 + row * (h + 6);
        nxFillRoundRect(x, y, w, h, 8, p.surface);
        nxDrawRoundRect(x, y, w, h, 8, (i == 7) ? p.cyan : p.border);
        nxFillRect(x + 12, y + 14, 10, 14, cols[i]);
        nxDrawText(x + 28, y + 11, TILES[i].title, NxFont::F10X20, p.text, p.surface, false, NxAlign::LEFT);
        nxDrawText(x + 12, y + 38, TILES[i].sub, NxFont::F8X16, p.muted, p.surface, false, NxAlign::LEFT);
        if (i == 8 && hasUpdate) nxFillRect(x + w - 14, y + 8, 6, 6, p.ok);
    }

    drawTouchBottomNav(5);
    nxUpdate();
}

void uiNxSettingsDraw(const DeviceConfig& cfg, const FirmwareUpdateInfo& upd) {
    const auto& p = uiPalette();
    nxClear(p.bg);
    drawTopBar("Sistem Ayarları", DESKHUB_VERSION, netIsFetching(), false);

    // Brightness slider row (y: 34..66)
    const uint8_t bri = constrain(cfg.screenBrightness, 10, 100);
    nxFillRoundRect(12, 34, 456, 32, 6, p.surface);
    nxDrawRoundRect(12, 34, 456, 32, 6, p.border);
    nxDrawText(22, 42, "Parlaklık", NxFont::F8X16, p.text, p.surface, false, NxAlign::LEFT);

    nxFillRoundRect(96, 38, 34, 24, 5, p.cardTop);
    nxDrawRoundRect(96, 38, 34, 24, 5, p.border);
    nxDrawText(113, 42, "-", NxFont::F8X16, p.text, p.cardTop, false, NxAlign::CENTER);

    const int16_t bx = 140, by = 46, bw = 228, bh = 8;
    nxFillRect(bx, by, bw, bh, p.bg);
    const int16_t fw = static_cast<int16_t>((static_cast<int32_t>(bw) * bri) / 100);
    if (fw > 0) nxFillRect(bx, by, fw, bh, p.accent2);
    nxFillCircle(bx + fw, by + bh / 2, 7, p.text);
    nxDrawCircle(bx + fw, by + bh / 2, 7, p.accent2);

    nxFillRoundRect(378, 38, 34, 24, 5, p.cardTop);
    nxDrawRoundRect(378, 38, 34, 24, 5, p.border);
    nxDrawText(395, 42, "+", NxFont::F8X16, p.text, p.cardTop, false, NxAlign::CENTER);

    char briStr[10];
    snprintf(briStr, sizeof(briStr), "%%%u", static_cast<unsigned>(bri));
    nxDrawText(460, 42, briStr, NxFont::F8X16, p.accent2, p.surface, false, NxAlign::RIGHT);

    // 2x3 touch setting cards (y: 72..234)
    char hrStr[20], ipStr[24], updStr[24];
    if (cfg.hourlyChimeEnabled) {
        snprintf(hrStr, sizeof(hrStr), "%02u:00-%02u:00", cfg.hourlyStartHour % 24, cfg.hourlyEndHour % 24);
    } else {
        strlcpy(hrStr, "Kapalı", sizeof(hrStr));
    }
    if (netIsWifiConnected()) {
        snprintf(ipStr, sizeof(ipStr), "%s", WiFi.localIP().toString().c_str());
    } else {
        strlcpy(ipStr, "Kurulum Portalı", sizeof(ipStr));
    }
    if (upd.checking) strlcpy(updStr, "Kontrol...", sizeof(updStr));
    else if (upd.available) snprintf(updStr, sizeof(updStr), "Yeni: %s", upd.latestVer);
    else if (upd.checked) strlcpy(updStr, "Güncel", sizeof(updStr));
    else strlcpy(updStr, "Kontrol Et", sizeof(updStr));

    const char* titles[6] = {
        "Tema", "Saat Başı Anons",
        "Oto Döngü", "Gece Modu",
        "Wi-Fi / IP", "Güncelleme"
    };
    const char* vals[6] = {
        cfg.lightTheme ? "Aydınlık Mod" : "Koyu Mod", hrStr,
        cfg.autoCycle ? "Açık" : "Kapalı", "Hemen Aç",
        ipStr, updStr
    };
    const uint16_t cols[6] = {p.accent, p.cyan, p.muted, p.purple, p.ok, upd.available ? p.accent2 : p.ok};

    for (uint8_t i = 0; i < 6; ++i) {
        const int16_t c = i % 2;
        const int16_t r = i / 2;
        const int16_t x = 12 + c * 232;
        const int16_t y = 72 + r * 54;
        nxFillRoundRect(x, y, 224, 48, 7, p.surface);
        nxDrawRoundRect(x, y, 224, 48, 7, p.border);
        nxFillRect(x + 6, y + 10, 4, 28, cols[i]);
        nxDrawText(x + 18, y + 6, titles[i], NxFont::F8X16, p.text, p.surface, false, NxAlign::LEFT);
        nxDrawText(x + 18, y + 26, vals[i], NxFont::F8X16, cols[i], p.surface, false, NxAlign::LEFT);
    }

    drawTouchBottomNav(5);
    nxUpdate();
}

void uiNxNightDraw(const DeviceConfig& cfg, const WeatherData& wx) {
    const auto& p = uiPalette();
    nxClear(0x0000);

    struct tm ti{};
    const bool hasTime = getLocalTime(&ti, 2);
    char hhStr[4] = "--", mmStr[4] = "--";
    if (hasTime) {
        snprintf(hhStr, sizeof(hhStr), "%02d", ti.tm_hour);
        snprintf(mmStr, sizeof(mmStr), "%02d", ti.tm_min);
    }

    const uint16_t nightCol = p.nightRed;
    nxDrawBigDigit(58, 56, 72, 120, 10, hhStr[0], nightCol, 0x0000, 0);
    nxDrawBigDigit(142, 56, 72, 120, 10, hhStr[1], nightCol, 0x0000, 0);
    nxFillCircle(240, 96, 6, nightCol);
    nxFillCircle(240, 138, 6, nightCol);
    nxDrawBigDigit(266, 56, 72, 120, 10, mmStr[0], nightCol, 0x0000, 0);
    nxDrawBigDigit(350, 56, 72, 120, 10, mmStr[1], nightCol, 0x0000, 0);

    char sub[56];
    if (wx.valid) snprintf(sub, sizeof(sub), "%s • %.0f°C • Uyandırmak için dokunun", cfg.city, wx.tempC);
    else snprintf(sub, sizeof(sub), "%s • Uyandırmak için dokunun", cfg.city);
    nxDrawText(240, 212, sub, NxFont::F8X16, 0x7800, 0x0000, true, NxAlign::CENTER);
    nxUpdate();
}

void uiNxAiDrawMeter(const AiState& ai) {
    if (ai.status == AiStatus::RECORDING) {
        const auto& p = uiPalette();
        char stBuf[40];
        snprintf(stBuf, sizeof(stBuf), "Dinleniyor: %.1fs (konuşun)", static_cast<float>(ai.recMs) / 1000.0f);
        nxFillRect(20, 40, 260, 18, p.surface);
        nxDrawText(22, 41, stBuf, NxFont::F8X16, p.err, p.surface, false, NxAlign::LEFT);
    }
    drawAiMeterOnly(ai);
    nxUpdate();
}

void uiNxAiDraw(const DeviceConfig& cfg, const AiState& ai, int16_t scrollLine) {
    const auto& p = uiPalette();
    nxClear(p.bg);

    const char* provName = (cfg.aiProvider == 1) ? "AI Asistan • Gemini" : "AI Asistan • OpenAI";
    const char* pill = "HAZIR";
    bool pillHl = false;
    if (ai.status == AiStatus::RECORDING) { pill = "KAYIT"; pillHl = true; }
    else if (ai.status == AiStatus::THINKING) { pill = "DÜŞÜN"; pillHl = true; }
    else if (ai.status == AiStatus::SPEAKING) { pill = "KONUŞ"; pillHl = true; }
    else if (ai.status == AiStatus::ERROR) { pill = "HATA"; }

    drawTopBar(provName, pill, ai.status == AiStatus::THINKING, false, pillHl, false);

    // Status + mic meter (y: 34..64)
    const uint16_t stBorder = (ai.status == AiStatus::RECORDING || ai.status == AiStatus::ERROR)
                                ? p.err
                                : ((ai.status == AiStatus::SPEAKING || ai.status == AiStatus::THINKING) ? p.cyan : p.border);
    nxFillRoundRect(12, 34, 456, 30, 6, p.surface);
    nxDrawRoundRect(12, 34, 456, 30, 6, stBorder);

    char stBuf[48];
    if (ai.status == AiStatus::RECORDING) {
        snprintf(stBuf, sizeof(stBuf), "Dinleniyor: %.1fs (konuşun)", static_cast<float>(ai.recMs) / 1000.0f);
    } else {
        strlcpy(stBuf, ai.statusMsg[0] ? ai.statusMsg : "Basılı Tut & Konuş", sizeof(stBuf));
    }
    nxDrawText(22, 41, stBuf, NxFont::F8X16,
               (ai.status == AiStatus::ERROR || ai.status == AiStatus::RECORDING) ? p.err : p.text,
               p.surface, false, NxAlign::LEFT);
    drawAiMeterOnly(ai);

    // Question strip (y: 69..95)
    nxFillRoundRect(12, 69, 456, 26, 6, p.surface);
    nxDrawRoundRect(12, 69, 456, 26, 6, p.border);
    char qBuf[72];
    if (ai.question[0]) snprintf(qBuf, sizeof(qBuf), "Soru: %s", ai.question);
    else strlcpy(qBuf, "Soru: --", sizeof(qBuf));
    nxDrawText(22, 74, qBuf, NxFont::F8X16, ai.question[0] ? p.accent2 : p.muted, p.surface, false, NxAlign::LEFT);

    // Answer box (y: 100..186) + touch scroll buttons on right
    nxFillRoundRect(12, 100, 456, 86, 8, p.surface);
    nxDrawRoundRect(12, 100, 456, 86, 8, p.border);

    if (ai.status == AiStatus::ERROR && ai.statusMsg[0]) {
        nxDrawWrappedText(22, 108, 392, 20, 4, ai.statusMsg, NxFont::F8X16, p.err, p.surface, false);
    } else if (ai.answer[0]) {
        String lines[28];
        const uint8_t totalLines = wrapAiLines(ai.answer, 392, lines, 28);
        constexpr uint8_t VISIBLE_LINES = 4;
        const int16_t maxScroll = (totalLines > VISIBLE_LINES) ? static_cast<int16_t>(totalLines - VISIBLE_LINES) : 0;
        const int16_t off = constrain(scrollLine, 0, maxScroll);
        for (uint8_t k = 0; k < VISIBLE_LINES && (off + k) < totalLines; ++k) {
            nxDrawText(22, 106 + k * 19, lines[off + k].c_str(), NxFont::F8X16, p.text, p.surface, false, NxAlign::LEFT);
        }
    } else {
        const char* hint = ai.hasApiKey
            ? "Konuşmak için alttaki kırmızı düğmeye veya KEY1'e basılı tutun."
            : "Önce http://deskhub.local üzerinden OpenAI veya Gemini API anahtarı girin.";
        nxDrawWrappedText(22, 114, 392, 22, 3, hint, NxFont::F8X16, p.muted, p.surface, false);
    }

    // Touch scroll up/down arrows (x: 424..460)
    nxFillRoundRect(424, 105, 36, 36, 6, p.cardTop);
    nxDrawRoundRect(424, 105, 36, 36, 6, p.border);
    nxDrawText(442, 115, "^", NxFont::F8X16, p.accent, p.cardTop, false, NxAlign::CENTER);

    nxFillRoundRect(424, 145, 36, 36, 6, p.cardTop);
    nxDrawRoundRect(424, 145, 36, 36, 6, p.border);
    nxDrawText(442, 155, "v", NxFont::F8X16, p.accent, p.cardTop, false, NxAlign::CENTER);

    // PTT Hold button (x: 12..348, y: 192..234) + Clear button (x: 356..468)
    const bool recNow = (ai.status == AiStatus::RECORDING);
    const uint16_t pttBg = recNow ? p.err : 0xA084;
    nxFillRoundRect(12, 192, 336, 42, 8, pttBg);
    nxDrawRoundRect(12, 192, 336, 42, 8, p.err);
    nxDrawText(180, 205, recNow ? "KAYDEDİLİYOR • DURDURMAK İÇİN DOKUN" : "KONUŞ (DOKUN veya BASILI TUT)",
               NxFont::F8X16, 0xFFFF, pttBg, false, NxAlign::CENTER);

    nxFillRoundRect(356, 192, 112, 42, 8, p.cardTop);
    nxDrawRoundRect(356, 192, 112, 42, 8, p.border);
    nxDrawText(412, 205, "Temizle", NxFont::F8X16, p.muted, p.cardTop, false, NxAlign::CENTER);

    drawTouchBottomNav(5);
    nxUpdate();
}
