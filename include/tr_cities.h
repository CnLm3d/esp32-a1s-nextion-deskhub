#pragma once
#include <Arduino.h>
#include <stdint.h>
#include <string.h>

struct TrCity {
    uint8_t plate;
    const char* name;
    float lat;
    float lon;
};

inline constexpr TrCity TR_CITIES[81] = {
    { 1, "Adana",          37.0000f, 35.3213f},
    { 2, "Adıyaman",       37.7648f, 38.2786f},
    { 3, "Afyonkarahisar", 38.7507f, 30.5567f},
    { 4, "Ağrı",           39.7191f, 43.0503f},
    { 5, "Amasya",         40.6499f, 35.8353f},
    { 6, "Ankara",         39.9334f, 32.8597f},
    { 7, "Antalya",        36.8969f, 30.7133f},
    { 8, "Artvin",         41.1828f, 41.8183f},
    { 9, "Aydın",          37.8560f, 27.8416f},
    {10, "Balıkesir",      39.6484f, 27.8826f},
    {11, "Bilecik",        40.1451f, 29.9799f},
    {12, "Bingöl",         38.8855f, 40.4966f},
    {13, "Bitlis",         38.4006f, 42.1095f},
    {14, "Bolu",           40.7350f, 31.6061f},
    {15, "Burdur",         37.7203f, 30.2908f},
    {16, "Bursa",          40.1885f, 29.0610f},
    {17, "Çanakkale",      40.1553f, 26.4142f},
    {18, "Çankırı",        40.6013f, 33.6134f},
    {19, "Çorum",          40.5506f, 34.9556f},
    {20, "Denizli",        37.7765f, 29.0864f},
    {21, "Diyarbakır",     37.9144f, 40.2306f},
    {22, "Edirne",         41.6771f, 26.5557f},
    {23, "Elazığ",         38.6810f, 39.2264f},
    {24, "Erzincan",       39.7500f, 39.5000f},
    {25, "Erzurum",        39.9000f, 41.2700f},
    {26, "Eskişehir",      39.7767f, 30.5206f},
    {27, "Gaziantep",      37.0662f, 37.3833f},
    {28, "Giresun",        40.9128f, 38.3895f},
    {29, "Gümüşhane",      40.4603f, 39.4814f},
    {30, "Hakkari",        37.5833f, 43.7333f},
    {31, "Hatay",          36.2028f, 36.1604f},
    {32, "Isparta",        37.7648f, 30.5566f},
    {33, "Mersin",         36.8121f, 34.6415f},
    {34, "İstanbul",       41.0082f, 28.9784f},
    {35, "İzmir",          38.4237f, 27.1428f},
    {36, "Kars",           40.6013f, 43.0975f},
    {37, "Kastamonu",      41.3887f, 33.7827f},
    {38, "Kayseri",        38.7312f, 35.4787f},
    {39, "Kırklareli",     41.7333f, 27.2167f},
    {40, "Kırşehir",       39.1425f, 34.1709f},
    {41, "Kocaeli",        40.7654f, 29.9408f},
    {42, "Konya",          37.8746f, 32.4932f},
    {43, "Kütahya",        39.4167f, 29.9833f},
    {44, "Malatya",        38.3552f, 38.3095f},
    {45, "Manisa",         38.6191f, 27.4289f},
    {46, "Kahramanmaraş",  37.5858f, 36.9371f},
    {47, "Mardin",         37.3212f, 40.7245f},
    {48, "Muğla",          37.2153f, 28.3636f},
    {49, "Muş",            38.7433f, 41.5065f},
    {50, "Nevşehir",       38.6244f, 34.7239f},
    {51, "Niğde",          37.9667f, 34.6833f},
    {52, "Ordu",           40.9839f, 37.8764f},
    {53, "Rize",           41.0201f, 40.5234f},
    {54, "Sakarya",        40.7569f, 30.3781f},
    {55, "Samsun",         41.2867f, 36.3300f},
    {56, "Siirt",          37.9333f, 41.9500f},
    {57, "Sinop",          42.0231f, 35.1531f},
    {58, "Sivas",          39.7477f, 37.0179f},
    {59, "Tekirdağ",       40.9833f, 27.5167f},
    {60, "Tokat",          40.3167f, 36.5500f},
    {61, "Trabzon",        41.0027f, 39.7168f},
    {62, "Tunceli",        39.1079f, 39.5401f},
    {63, "Şanlıurfa",      37.1591f, 38.7969f},
    {64, "Uşak",           38.6823f, 29.4082f},
    {65, "Van",            38.5012f, 43.3730f},
    {66, "Yozgat",         39.8181f, 34.8147f},
    {67, "Zonguldak",      41.4564f, 31.7987f},
    {68, "Aksaray",        38.3687f, 34.0370f},
    {69, "Bayburt",        40.2552f, 40.2249f},
    {70, "Karaman",        37.1759f, 33.2287f},
    {71, "Kırıkkale",      39.8468f, 33.5153f},
    {72, "Batman",         37.8812f, 41.1351f},
    {73, "Şırnak",         37.5164f, 42.4611f},
    {74, "Bartın",         41.6344f, 32.3375f},
    {75, "Ardahan",        41.1105f, 42.7022f},
    {76, "Iğdır",          39.9167f, 44.0333f},
    {77, "Yalova",         40.6500f, 29.2667f},
    {78, "Karabük",        41.2061f, 32.6204f},
    {79, "Kilis",          36.7184f, 37.1212f},
    {80, "Osmaniye",       37.0742f, 36.2478f},
    {81, "Düzce",          40.8438f, 31.1565f}
};

inline String normalizeTrCityAscii(const char* src) {
    if (!src) return "";
    String s(src);
    s.trim();
    s.replace("Ç", "c"); s.replace("ç", "c");
    s.replace("Ğ", "g"); s.replace("ğ", "g");
    s.replace("İ", "i"); s.replace("I", "i"); s.replace("ı", "i");
    s.replace("Ö", "o"); s.replace("ö", "o");
    s.replace("Ş", "s"); s.replace("ş", "s");
    s.replace("Ü", "u"); s.replace("ü", "u");
    s.toLowerCase();
    return s;
}

inline const TrCity* findTrCityByName(const char* name) {
    if (!name || name[0] == '\0') return nullptr;
    for (size_t i = 0; i < 81; ++i) {
        if (strcmp(TR_CITIES[i].name, name) == 0) {
            return &TR_CITIES[i];
        }
    }
    const String norm = normalizeTrCityAscii(name);
    if (norm.length() == 0) return nullptr;
    for (size_t i = 0; i < 81; ++i) {
        if (normalizeTrCityAscii(TR_CITIES[i].name) == norm) {
            return &TR_CITIES[i];
        }
    }
    return nullptr;
}

inline bool resolveTrCityCoords(const char* name, float& outLat, float& outLon) {
    const TrCity* c = findTrCityByName(name);
    if (!c) return false;
    outLat = c->lat;
    outLon = c->lon;
    return true;
}
