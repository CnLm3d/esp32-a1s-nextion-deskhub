#pragma once
#include <Arduino.h>
#include <stdint.h>

enum class PageId : uint8_t {
    CLOCK = 0,
    WEATHER,
    MARKET,
    WORLD,
    ALARM,
    NEWS,
    POMODORO,
    MUSIC,
    MENU,
    SETTINGS,
    NIGHT,
    AI_CHAT,
    COUNT
};

enum class ClockTheme : uint8_t {
    FLIP = 0,
    NIXIE,
    DIGITAL,
    ROLEX,
    PATEK,
    MARIO,
    TETRIS,
    COUNT
};

enum class NewsTopic : uint8_t {
    GUNDEM = 0,
    TEKNOLOJI,
    EKONOMI,
    BILIM,
    SPOR,
    COUNT
};

enum class LedMode : uint8_t {
    AUTO = 0,
    SOLID = 1,
    BREATHE = 2,
    RAINBOW = 3,
    RAINBOW_CYCLE = 4,
    COLORWIPE = 5,
    SCANNER = 6,
    COMET = 7,
    THEATER_CHASE = 8,
    FIRE_2012 = 9,
    TWINKLE = 10,
    METEOR = 11,
    AURORA = 12,
    STROBE = 13,
    RADIO_VU = 14,
    NIGHT = 15,
    OFF = 16,
    COUNT
};

constexpr size_t MAX_RADIO_STATIONS = 16;
constexpr size_t MAX_SAVED_WIFIS    = 6;

struct WifiCred {
    char ssid[33];
    char pass[65];
};

struct RadioStation {
    char name[28];
    char url[128];
};

struct AlarmItem {
    uint8_t hour;
    uint8_t minute;
    bool enabled;
    uint8_t repeatMode;      // 0=Her Gun, 1=Hafta Ici, 2=Hafta Sonu
    char label[24];
    uint8_t soundMode;       // 0=Zil, 1=Radyo
    uint8_t radioStationIdx; // 0..MAX_RADIO_STATIONS-1
    bool fadeIn;             // true: 120sn %20 -> %100
    bool briefingOnStop;     // true: %70 karsilama + gunluk brifing
};

struct WorldCity {
    char name[20];
    int16_t utcOffsetMin;
};

struct DeviceConfig {
    char ssid[33];
    char pass[65];
    char city[32];
    float lat;
    float lon;
    uint8_t newsTopic;
    uint8_t clockTheme;
    uint8_t weatherStyle;
    uint8_t rotation;
    bool nightEnabled;
    bool lightTheme;
    bool autoCycle;
    uint8_t nightStartHour;
    uint8_t nightEndHour;
    uint8_t buzzerPin;
    uint8_t volume;
    bool ledEnabled;
    uint8_t ledPin;        // ESP32-A1S External WS2812B: 19 (default), 13, 14, 4
    uint8_t ledCount;      // 1..60
    uint8_t ledSpeed;      // 10..100
    uint8_t ledBrightness; // 10..80 (%)
    uint8_t ledMode;       // LedMode
    uint32_t ledColor;     // 0xRRGGBB
    bool batteryEnabled;
    bool ldrEnabled;
    bool ldrAutoNight;
    uint8_t ldrMinBri;
    uint8_t ldrMaxBri;
    char skippedUpdateVer[16];
    uint8_t radioStationCount;
    uint8_t radioActiveIdx;
    RadioStation radioStations[MAX_RADIO_STATIONS];
    AlarmItem alarms[3];
    WorldCity worldCities[4];
    uint8_t aiProvider; // 0=OpenAI, 1=Google Gemini
    char aiApiKey[200];
    char aiModel[48];
    char aiVoice[24];
    char aiSystem[160];
    bool aiTtsEnabled;
    uint8_t screenBrightness; // 10..100 (%)
    bool hourlyChimeEnabled;
    uint8_t hourlyStartHour;  // 0..23
    uint8_t hourlyEndHour;    // 0..23
    uint8_t btnVolUpPin;      // 255 = disabled
    uint8_t btnVolDownPin;    // 255 = disabled
    uint8_t btnPttPin;        // 255 = disabled
    uint8_t btnPlayPin;       // 255 = disabled
    uint8_t btnExtraPin;      // 255 = disabled (KEY3 IO19 in NO_WLED build)
    uint8_t wifiCount;
    WifiCred savedWifis[MAX_SAVED_WIFIS];
    bool nixieHdFlicker;      // true: use 4-frame plasma flicker sprites (40..74)
};

enum class AudioSourceMode : uint8_t {
    RADIO = 0,
    SD_MP3 = 1
};

enum class AiStatus : uint8_t {
    IDLE = 0,
    RECORDING,
    THINKING,
    SPEAKING,
    ERROR
};

struct AiState {
    AiStatus status;
    bool hasApiKey;
    uint8_t provider;
    uint8_t level;
    uint32_t recMs;
    char statusMsg[128];
    char question[192];
    char answer[768];
    uint32_t updatedAtMs;
};

struct RadioState {
    bool isPlaying;
    bool connecting;
    bool hasError;
    uint8_t sourceMode; // AudioSourceMode (0=RADIO, 1=SD_MP3)
    bool sdMounted;
    bool sdPaused;
    bool sdShuffle;
    uint16_t sdTrackIdx;
    uint16_t sdTrackCount;
    uint32_t sdElapsedSec;
    uint32_t sdPosBytes;
    uint32_t sdFileBytes;
    uint8_t stationIdx;
    uint8_t stationCount;
    uint8_t volume;
    uint8_t vuLeft;
    uint8_t vuRight;
    uint32_t sampleRate;
    char stationName[32];
    char streamTitle[96];
    char statusMsg[48];
    uint32_t updatedAtMs;
};

struct ForecastDay {
    char dateIso[12];
    int wmoCode;
    float tempMax;
    float tempMin;
};

struct WeatherData {
    bool valid;
    bool hasError;
    char errorMsg[48];
    float tempC;
    float feelsLikeC;
    float windKmh;
    int humidity;
    int wmoCode;
    bool isDay;
    ForecastDay daily[4];
    bool hasHourly;
    int8_t hourlyTemp[4][24];
    uint8_t hourlyWmo[4][24];
    uint8_t hourlyPop[4][24];
    uint32_t updatedAtMs;
};

struct MarketData {
    bool valid;
    bool hasError;
    char errorMsg[48];
    float usdTry;
    float eurTry;
    float gbpTry;
    float gramAltinTry;
    float onsAltinUsd;
    float usdChg;
    float eurChg;
    float gbpChg;
    float gramChg;
    float onsChg;
    uint32_t updatedAtMs;
};

constexpr size_t MAX_NEWS_ITEMS = 12;

struct NewsItem {
    char title[180];
    char source[40];
    char timeStr[16];
};

struct NewsData {
    bool valid;
    bool hasError;
    char errorMsg[48];
    uint8_t topic;
    uint8_t count;
    NewsItem items[MAX_NEWS_ITEMS];
    uint32_t updatedAtMs;
};

struct FirmwareUpdateInfo {
    bool checked;
    bool checking;
    bool available;
    bool hasError;
    bool manualTrigger;
    char latestVer[16];
    char downloadUrl[192];
    char statusMsg[48];
    uint32_t updatedAtMs;
};

inline const char* const TR_DAYS_SHORT[] = {
    "Paz", "Pzt", "Sal", "Çar", "Per", "Cum", "Cmt"
};

inline const char* const TR_DAYS_LONG[] = {
    "Pazar", "Pazartesi", "Salı", "Çarşamba", "Perşembe", "Cuma", "Cumartesi"
};

inline const char* const TR_MONTHS_SHORT[] = {
    "Oca", "Şub", "Mar", "Nis", "May", "Haz",
    "Tem", "Ağu", "Eyl", "Eki", "Kas", "Ara"
};

inline const char* const TR_TOPIC_NAMES[] = {
    "Gündem", "Teknoloji", "Ekonomi", "Bilim", "Spor"
};

inline const char* const TR_THEME_NAMES[] = {
    "Yaprak Saat",
    "Nixie Tüp",
    "Dijital LED",
    "Rolex Submariner",
    "Patek Nautilus",
    "Mario Saat",
    "Tetris Saat"
};
