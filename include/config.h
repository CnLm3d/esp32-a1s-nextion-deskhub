#pragma once
#include "ui_theme.h"
#include <stdint.h>

// Nextion NX4827K043 4.3" 480x272 Landscape
constexpr int16_t SCREEN_W = 480;
constexpr int16_t SCREEN_H = 272;
#define SX(x) (static_cast<int16_t>(((x) * 3) / 2))
#define SY(y) (static_cast<int16_t>(((y) * 17) / 15))
#define SR(r) (static_cast<int16_t>(r))

constexpr uint16_t TOUCH_THRESHOLD   = 350;
constexpr uint32_t TOUCH_COOLDOWN_MS = 180;
constexpr int16_t  SWIPE_MIN_PX      = 55;

constexpr int16_t TOP_BAR_H = 28;
constexpr int16_t NAV_BAR_Y = 240;
constexpr int16_t NAV_BAR_H = 32;

// ============================================================================
// Ai-Thinker ESP32-A1S Audio Kit V2.2 (ES8388 / AC101 + 4MB PSRAM)
// CRITICAL: GPIO 16 & GPIO 17 are wired to internal PSRAM — NEVER use them!
// ============================================================================
constexpr int8_t PIN_I2S_MCLK     = 0;   // Master clock to ES8388/AC101
constexpr int8_t PIN_I2S_BCK      = 27;  // Bit clock
constexpr int8_t PIN_I2S_WS       = 25;  // LRCK / Word select
constexpr int8_t PIN_I2S_DOUT     = 26;  // DAC Data Out (to codec)
constexpr int8_t PIN_MIC_DIN      = 35;  // ADC Data In (from onboard mics / line-in)
constexpr int8_t PIN_AMP_EN       = 21;  // NS4150 2x3W amplifier enable (HIGH=ON)
constexpr int8_t PIN_HP_DET       = 39;  // Headphone jack detect (input-only)

constexpr int8_t A1S_I2C_SDA_PIN  = 33;
constexpr int8_t A1S_I2C_SCL_PIN  = 32;
constexpr int8_t A1S_I2C_ALT_SDA  = 18;
constexpr int8_t A1S_I2C_ALT_SCL  = 23;

// Nextion NX4827K043 UART2 (PSRAM-safe pins; IO23 = clean Nextion RX without LED D5 load)
#ifndef NEXTION_UART_TX_PIN
#define NEXTION_UART_TX_PIN 22
#endif
#ifndef NEXTION_UART_RX_PIN
#define NEXTION_UART_RX_PIN 23
#endif

// External WS2812B WLED Strip (RMT) — Default GPIO 19 (header KEY3), selectable 19/13/14/4
#ifndef ENABLE_WLED
#define ENABLE_WLED 1
#endif
#ifndef LED_STRIP_PIN
#define LED_STRIP_PIN 19
#endif
constexpr uint8_t DEFAULT_LED_PIN        = LED_STRIP_PIN;
constexpr uint8_t DEFAULT_LED_COUNT      = 16;
constexpr uint8_t MAX_LED_COUNT          = 60;
constexpr uint8_t DEFAULT_LED_BRIGHTNESS = 45;
constexpr uint8_t DEFAULT_LED_SPEED      = 60;

constexpr uint8_t DEFAULT_BUZZER_PIN = 0; // I2S codec chimes used instead of passive buzzer

// Onboard / External Physical Buttons (Active LOW; GPIO 36 is input-only with PCB pull-up)
constexpr uint8_t BTN_PIN_DISABLED         = 255;
constexpr uint8_t DEFAULT_BTN_PTT_PIN      = 36; // KEY1: AI Bas-Konus
constexpr uint8_t DEFAULT_BTN_PLAY_PIN     = 13; // KEY2 (DIP 1=ON): Oynat/Duraklat + Uzun Gece Modu
constexpr uint8_t DEFAULT_BTN_VOL_DOWN_PIN = 18; // KEY5: Ses Azalt / Cift Tik Onceki
constexpr uint8_t DEFAULT_BTN_VOL_UP_PIN   = 5;  // KEY6: Ses Artir / Cift Tik Sonraki
#if ENABLE_WLED
constexpr uint8_t DEFAULT_BTN_EXTRA_PIN    = BTN_PIN_DISABLED; // IO19 reserved for WLED
#else
constexpr uint8_t DEFAULT_BTN_EXTRA_PIN    = 19; // KEY3: Kisa Tema/Saat, Uzun Radyo<->SD
#endif

// SD Card Detect pin on ESP32-A1S Audio Kit V2.2 (active LOW, input-only)
constexpr int8_t PIN_SD_DET                = 34;

// Default Wi-Fi & Location
constexpr char DEFAULT_WIFI_SSID[] = "WIFI_ADINIZ";
constexpr char DEFAULT_WIFI_PASS[] = "WIFI_SIFRENIZ";
constexpr char DEFAULT_CITY_NAME[] = "İstanbul";
constexpr float DEFAULT_CITY_LAT   = 41.0082f;
constexpr float DEFAULT_CITY_LON   = 28.9784f;
constexpr char DEFAULT_TZ[]        = "TRT-3";
constexpr char NTP_SERVER_1[]      = "pool.ntp.org";
constexpr char NTP_SERVER_2[]      = "tr.pool.ntp.org";
constexpr char MDNS_HOSTNAME[]     = "deskhub";
constexpr char DESKHUB_VERSION[]   = "v2.2.0-a1s";
constexpr char GITHUB_REPO[]       = "CnLm3d/esp32-a1s-nextion-deskhub";
#if ENABLE_WLED
constexpr char DESKHUB_TARGET_SLUG[] = "esp32_a1s_nextion_nx4827k043";
#else
constexpr char DESKHUB_TARGET_SLUG[] = "esp32_a1s_nextion_nx4827k043_nowled";
#endif
constexpr uint32_t UPDATE_CHECK_INTERVAL_MS = 6UL * 60UL * 60UL * 1000UL;

// Refresh & UI timings
constexpr uint32_t WEATHER_REFRESH_MS       = 15UL * 60UL * 1000UL;
constexpr uint32_t NEWS_REFRESH_MS          = 10UL * 60UL * 1000UL;
constexpr uint32_t MARKET_REFRESH_MS        = 10UL * 60UL * 1000UL;
constexpr uint32_t AUTO_CYCLE_MS            = 45000UL;
constexpr uint32_t AUTO_CYCLE_CLOCK_HOLD_MS = 15UL * 60UL * 1000UL;
constexpr uint32_t NEWS_AUTO_CYCLE_MS       = 12000UL;
constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS  = 12000UL;

// Dynamic Dark / Light RGB565 theme palette macros
#define COL_BG        (uiPalette().bg)
#define COL_SURFACE   (uiPalette().surface)
#define COL_CARD_TOP  (uiPalette().cardTop)
#define COL_CARD_BOT  (uiPalette().cardBot)
#define COL_BORDER    (uiPalette().border)
#define COL_HINGE     (uiPalette().hinge)
#define COL_ACCENT    (uiPalette().accent)
#define COL_ACCENT_2  (uiPalette().accent2)
#define COL_TEXT      (uiPalette().text)
#define COL_MUTED     (uiPalette().muted)
#define COL_ON_ACCENT (uiPalette().onAccent)
#define COL_OK        (uiPalette().ok)
#define COL_WARN      (uiPalette().warn)
#define COL_ERR       (uiPalette().err)
#define COL_GOLD      (uiPalette().gold)
#define COL_CYAN      (uiPalette().cyan)
#define COL_PURPLE    (uiPalette().purple)
#define COL_NIGHT_RED (uiPalette().nightRed)
#define COL_RADIO     (uiPalette().radio)
