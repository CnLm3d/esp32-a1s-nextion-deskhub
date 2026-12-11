#include "a1s_codec.h"
#include "config.h"
#include "nextion_assets.h"
#include "nextion_display.h"
#include "ui_theme.h"
#include <Arduino.h>
#include <ESP_I2S.h>
#include <esp32-hal-rmt.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

I2SClass g_i2s;
bool g_wledAvailable = true;
bool g_wledOn = false;
bool g_nixieMode = false;
uint32_t g_lastLedMs = 0;
uint32_t g_lastKeyPollMs = 0;
uint32_t g_lastNixieMs = 0;
uint16_t g_ledHue = 0;
uint8_t g_nixiePhase[4] = {0, 1, 2, 3};
rmt_data_t g_rmt[MAX_LED_COUNT * 24]{};

constexpr uint8_t TEST_LED_COUNT = 16;

void sendWledPixel(uint8_t idx, uint8_t r, uint8_t g, uint8_t b) {
    const uint8_t grb[3] = {g, r, b};
    for (int c = 0; c < 3; ++c) {
        for (int bit = 7; bit >= 0; --bit) {
            const bool one = (grb[c] & (1U << bit)) != 0;
            rmt_data_t& sym = g_rmt[idx * 24 + c * 8 + (7 - bit)];
            sym.level0 = 1;
            sym.duration0 = one ? 8 : 4;
            sym.level1 = 0;
            sym.duration1 = one ? 4 : 8;
        }
    }
}

void wheelRgb(uint8_t pos, uint8_t& r, uint8_t& g, uint8_t& b) {
    pos = 255 - pos;
    if (pos < 85) {
        r = 255 - pos * 3;
        g = 0;
        b = pos * 3;
    } else if (pos < 170) {
        pos -= 85;
        r = 0;
        g = pos * 3;
        b = 255 - pos * 3;
    } else {
        pos -= 170;
        r = pos * 3;
        g = 255 - pos * 3;
        b = 0;
    }
}

void updateWled() {
    if (!g_wledAvailable) return;
    if (!g_wledOn) {
        for (uint8_t i = 0; i < TEST_LED_COUNT; ++i) sendWledPixel(i, 0, 0, 0);
        rmtWrite(LED_STRIP_PIN, g_rmt, TEST_LED_COUNT * 24, RMT_WAIT_FOR_EVER);
        return;
    }
    for (uint8_t i = 0; i < TEST_LED_COUNT; ++i) {
        uint8_t r = 0, g = 0, b = 0;
        wheelRgb(static_cast<uint8_t>((g_ledHue + i * 16) & 0xFF), r, g, b);
        sendWledPixel(i, r / 3, g / 3, b / 3);
    }
    rmtWrite(LED_STRIP_PIN, g_rmt, TEST_LED_COUNT * 24, RMT_WAIT_FOR_EVER);
    g_ledHue = (g_ledHue + 6) & 0xFF;
}

void setStatusLine(const char* msg, uint16_t col = 0x07E0) {
    if (g_nixieMode) return;
    nxFillRect(12, 160, 456, 28, 0x10A3);
    nxDrawRect(12, 160, 456, 28, 0x2965);
    nxDrawText(22, 166, msg, NxFont::F8X16, col, 0x10A3, false, NxAlign::LEFT);
    nxUpdate();
}

void playTestTone() {
    setStatusLine("Ses testi caliniyor (440->880 Hz)...", 0x26FF);
    g_i2s.end();
    g_i2s.setPins(PIN_I2S_BCK, PIN_I2S_WS, PIN_I2S_DOUT, -1, PIN_I2S_MCLK);
    if (!g_i2s.begin(I2S_MODE_STD, 22050, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)) {
        setStatusLine("HATA: I2S TX baslatilamadi!", 0xF9E7);
        return;
    }
    a1sCodecSetAnalogVolume(75);
    a1sCodecSetAmp(true);

    int16_t buf[256];
    const float freqs[3] = {523.25f, 659.25f, 783.99f};
    for (int f = 0; f < 3; ++f) {
        const uint32_t totalSamples = 4400;
        float phase = 0.0f;
        const float step = (2.0f * 3.1415926f * freqs[f]) / 22050.0f;
        for (uint32_t s = 0; s < totalSamples; s += 128) {
            for (int i = 0; i < 128; ++i) {
                const float env = (s + i < 300) ? ((s + i) / 300.0f) : 1.0f;
                const int16_t val = static_cast<int16_t>(sinf(phase) * 9500.0f * env);
                buf[i * 2] = val;
                buf[i * 2 + 1] = val;
                phase += step;
            }
            g_i2s.write(reinterpret_cast<const uint8_t*>(buf), sizeof(buf));
        }
    }
    a1sCodecSetAmp(false);
    g_i2s.end();
    setStatusLine("Ses testi tamam! Hoparlor/kulaklik OK.", 0x2EA8);
}

void probeMicInput(A1sMicInput inp, int32_t& peakOut, float& rmsOut, size_t& gotOut, bool& okOut, int16_t* monoDst, size_t maxSamples) {
    a1sCodecSetMicInput(inp);
    a1sCodecPrepareMic(true);
    g_i2s.end();
    g_i2s.setPins(PIN_I2S_BCK, PIN_I2S_WS, -1, PIN_MIC_DIN, PIN_I2S_MCLK);
    okOut = g_i2s.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
    if (!okOut) {
        peakOut = 0;
        rmsOut = 0.0f;
        gotOut = 0;
        return;
    }

    int16_t warm[256]{};
    for (int w = 0; w < 6; ++w) g_i2s.readBytes(reinterpret_cast<char*>(warm), sizeof(warm));

    size_t gotSamples = 0;
    int32_t peak = 0;
    double sq = 0.0;
    int16_t rx[256];
    while (gotSamples < maxSamples) {
        const size_t want = min<size_t>(128, maxSamples - gotSamples) * 4;
        const size_t n = g_i2s.readBytes(reinterpret_cast<char*>(rx), want);
        if (n < 4) break;
        const size_t frames = n / 4;
        for (size_t i = 0; i < frames; ++i) {
            const int32_t m = (static_cast<int32_t>(rx[i * 2]) + static_cast<int32_t>(rx[i * 2 + 1])) / 2;
            const int32_t am = abs(m);
            if (am > peak) peak = am;
            sq += static_cast<double>(m) * static_cast<double>(m);
            if (monoDst) monoDst[gotSamples + i] = static_cast<int16_t>(m);
        }
        gotSamples += frames;
    }
    g_i2s.end();
    peakOut = peak;
    gotOut = gotSamples;
    rmsOut = gotSamples ? static_cast<float>(sqrt(sq / static_cast<double>(gotSamples))) : 0.0f;
}

void runMicTest() {
    setStatusLine("Mic LIN1 & LIN2 dinleniyor (konusun)...", 0xFD60);
    constexpr size_t SAMPLES = 16000; // 1.0 sec each
    int16_t* buf1 = static_cast<int16_t*>(ps_malloc(SAMPLES * sizeof(int16_t)));
    int16_t* buf2 = static_cast<int16_t*>(ps_malloc(SAMPLES * sizeof(int16_t)));

    int32_t p1 = 0, p2 = 0;
    float r1 = 0.0f, r2 = 0.0f;
    size_t g1 = 0, g2 = 0;
    bool ok1 = false, ok2 = false;
    probeMicInput(A1sMicInput::LINE_1, p1, r1, g1, ok1, buf1, SAMPLES);
    probeMicInput(A1sMicInput::LINE_2, p2, r2, g2, ok2, buf2, SAMPLES);

    char msg[96];
    snprintf(msg, sizeof(msg), "LIN1 pk=%ld rms=%.0f | LIN2 pk=%ld rms=%.0f",
             static_cast<long>(p1), r1, static_cast<long>(p2), r2);
    Serial.printf("[HWTEST] ok1=%d g1=%u ok2=%d g2=%u | %s\n", ok1 ? 1 : 0, static_cast<unsigned>(g1), ok2 ? 1 : 0, static_cast<unsigned>(g2), msg);
    setStatusLine(msg, 0x26FF);

    const bool useL2 = (r2 >= r1);
    a1sCodecSetMicInput(useL2 ? A1sMicInput::LINE_2 : A1sMicInput::LINE_1);
    int16_t* playBuf = useL2 ? buf2 : buf1;
    const int32_t bestPeak = useL2 ? p2 : p1;

    if (playBuf && bestPeak > 20) {
        g_i2s.setPins(PIN_I2S_BCK, PIN_I2S_WS, PIN_I2S_DOUT, -1, PIN_I2S_MCLK);
        if (g_i2s.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)) {
            a1sCodecSetAmp(true);
            float gain = 14000.0f / static_cast<float>(bestPeak);
            if (gain > 12.0f) gain = 12.0f;
            int16_t tx[256];
            for (size_t pos = 0; pos < SAMPLES; pos += 128) {
                for (size_t i = 0; i < 128; ++i) {
                    const int32_t v = constrain(static_cast<int32_t>(playBuf[pos + i] * gain), -32767, 32767);
                    tx[i * 2] = static_cast<int16_t>(v);
                    tx[i * 2 + 1] = static_cast<int16_t>(v);
                }
                g_i2s.write(reinterpret_cast<const uint8_t*>(tx), sizeof(tx));
            }
            a1sCodecSetAmp(false);
            g_i2s.end();
        }
    }

    if (buf1) free(buf1);
    if (buf2) free(buf2);
}

void drawDashboard() {
    g_nixieMode = false;
    nxClear(0x0841);
    nxFillRect(0, 0, 480, 28, 0x10A3);
    nxDrawHLine(0, 28, 480, 0x2965);
    nxDrawText(12, 6, "ESP32-A1S + Nextion NX4827K043 HW Test", NxFont::F8X16, 0xFFFF, 0x10A3, false, NxAlign::LEFT);

    const A1sCodecInfo ci = a1sCodecGetInfo();
    char line1[64], line2[64], line3[64];
    snprintf(line1, sizeof(line1), "Nextion: %s @ %lu baud (sendxy=1)",
             nxGetModel(), static_cast<unsigned long>(nxGetBaud()));
    snprintf(line2, sizeof(line2), "Codec: %s @ 0x%02X (SDA=%d SCL=%d) | PSRAM: %u KB",
             a1sCodecName(), ci.i2cAddr, ci.sdaPin, ci.sclPin,
             static_cast<unsigned>(ESP.getFreePsram() / 1024));
    snprintf(line3, sizeof(line3), "WLED: GPIO %u | UART2: TX=%d RX=%d",
             static_cast<unsigned>(LED_STRIP_PIN), NEXTION_UART_TX_PIN, NEXTION_UART_RX_PIN);

    nxFillRect(12, 36, 456, 78, 0x10A3);
    nxDrawRect(12, 36, 456, 78, 0x39E7);
    nxDrawText(22, 44, line1, NxFont::F8X16, 0x26FF, 0x10A3, false, NxAlign::LEFT);
    nxDrawText(22, 66, line2, NxFont::F8X16, ci.initialized ? 0x2EA8 : 0xF9E7, 0x10A3, false, NxAlign::LEFT);
    nxDrawText(22, 88, line3, NxFont::F8X16, 0xFFE0, 0x10A3, false, NxAlign::LEFT);

    nxFillRect(12, 122, 456, 30, 0x10A3);
    nxDrawRect(12, 122, 456, 30, 0x2965);
    nxDrawText(22, 129, "Dokunmatik: --,--  | KEY1:- KEY5:- KEY6:- HP:-", NxFont::F8X16, 0xDEFB, 0x10A3, false, NxAlign::LEFT);

    setStatusLine("Hazir: Alttaki butonlara dokunun veya KEY1/5/6 basin", 0x2EA8);

    // 4 Touch test buttons
    const char* btns[4] = {"Ses Testi", "Mic LIN1/2", "WLED Test", "Nixie HD"};
    const uint16_t cols[4] = {0x3C9F, 0xFD60, 0xA37F, 0x2EA8};
    for (int i = 0; i < 4; ++i) {
        const int16_t bx = 12 + i * 116;
        nxFillRect(bx, 200, 108, 56, 0x18E4);
        nxDrawRect(bx, 200, 108, 56, cols[i]);
        nxDrawText(bx + 54, 218, btns[i], NxFont::F8X16, cols[i], 0x18E4, false, NxAlign::CENTER);
    }
    nxUpdate();
}

void drawNixiePreview() {
    g_nixieMode = true;
    nxDrawPic(0, 0, PIC_NIXIE_BG);
    nxFillRect(0, 0, 480, 28, 0x10A3);
    nxDrawText(12, 6, "Nixie 4-Tup Sicak Plazma Onizleme (Dokun: Geri)", NxFont::F8X16, 0xFD60, 0x10A3, false, NxAlign::LEFT);
    const uint8_t digs[4] = {1, 9, 1, 6};
    for (int i = 0; i < 4; ++i) {
        nxDrawPic(NIXIE_TUBE_X[i], NIXIE_TUBE_Y, nixieDigitPicId(digs[i], g_nixiePhase[i], true));
    }
    nxDrawPic(NIXIE_COLON_X, NIXIE_COLON_Y, nixieColonPicId(0, true, true));
    nxUpdate();
}

void drawDashboard();

bool probeRawConnect(int8_t rxPin, int8_t txPin, uint32_t baud) {
    Serial2.end();
    delay(20);
    Serial2.begin(baud, SERIAL_8N1, rxPin, txPin);
    delay(40);
    while (Serial2.available() > 0) Serial2.read();

    const uint8_t endSeq[3] = {0xFF, 0xFF, 0xFF};
    Serial2.write(endSeq, 3);
    Serial2.flush();
    delay(40);
    while (Serial2.available() > 0) Serial2.read();

    Serial2.print("connect");
    Serial2.write(endSeq, 3);
    Serial2.flush();

    uint8_t buf[96]{};
    size_t len = 0;
    const uint32_t deadline = millis() + ((baud <= 19200) ? 320U : 220U);
    while (millis() < deadline && len < sizeof(buf)) {
        if (Serial2.available() > 0) {
            buf[len++] = static_cast<uint8_t>(Serial2.read());
        } else {
            delay(2);
        }
    }

    Serial.printf("[DIAG] rx=%d tx=%d baud=%lu bytes=%u:",
                  rxPin, txPin, static_cast<unsigned long>(baud), static_cast<unsigned>(len));
    for (size_t i = 0; i < len && i < 32; ++i) {
        Serial.printf(" %02X", buf[i]);
    }
    if (len > 0) {
        Serial.print(" '");
        for (size_t i = 0; i < len && i < 48; ++i) {
            const char c = (buf[i] >= 0x20 && buf[i] <= 0x7E) ? static_cast<char>(buf[i]) : '.';
            Serial.print(c);
        }
        Serial.print("'");
    }
    Serial.println();

    for (size_t i = 0; i + 4 < len; ++i) {
        if (memcmp(&buf[i], "comok", 5) == 0) return true;
    }
    return false;
}

void sendOneWayColor(int8_t rxPin, int8_t txPin, uint16_t color565) {
    const uint8_t endSeq[3] = {0xFF, 0xFF, 0xFF};
    const uint32_t bauds[2] = {9600, 115200};
    for (uint32_t b : bauds) {
        Serial2.end();
        delay(15);
        Serial2.begin(b, SERIAL_8N1, rxPin, txPin);
        delay(30);
        Serial2.write(endSeq, 3);
        Serial2.print("sleep=0");
        Serial2.write(endSeq, 3);
        Serial2.print("dim=100");
        Serial2.write(endSeq, 3);
        Serial2.printf("cls %u", static_cast<unsigned>(color565));
        Serial2.write(endSeq, 3);
        Serial2.flush();
        delay(40);
    }
}

int8_t runUartDiagnostic() {
    const int8_t rxCandidates[] = {23, 18, 5, 19};
    const uint32_t bauds[] = {9600, 115200, 921600};

    for (int8_t rxPin : rxCandidates) {
        for (uint32_t b : bauds) {
            if (probeRawConnect(rxPin, NEXTION_UART_TX_PIN, b)) {
                Serial.printf("[DIAG] FOUND_RX_PIN! Nextion TX -> IO%d (TX=IO%d, baud=%lu)\n",
                              rxPin, NEXTION_UART_TX_PIN, static_cast<unsigned long>(b));
                const uint8_t endSeq[3] = {0xFF, 0xFF, 0xFF};
                uint32_t activeBaud = b;
                if (b != 921600) {
                    Serial2.print("baud=921600");
                    Serial2.write(endSeq, 3);
                    Serial2.flush();
                    delay(80);
                    if (probeRawConnect(rxPin, NEXTION_UART_TX_PIN, 921600)) {
                        activeBaud = 921600;
                    } else {
                        Serial2.end();
                        delay(15);
                        Serial2.begin(b, SERIAL_8N1, rxPin, NEXTION_UART_TX_PIN);
                        delay(30);
                        Serial2.print("baud=256000");
                        Serial2.write(endSeq, 3);
                        Serial2.flush();
                        delay(80);
                        if (probeRawConnect(rxPin, NEXTION_UART_TX_PIN, 256000)) {
                            activeBaud = 256000;
                        } else if (b != 115200) {
                            Serial2.end();
                            delay(15);
                            Serial2.begin(b, SERIAL_8N1, rxPin, NEXTION_UART_TX_PIN);
                            delay(30);
                            Serial2.print("baud=115200");
                            Serial2.write(endSeq, 3);
                            Serial2.flush();
                            delay(80);
                            if (probeRawConnect(rxPin, NEXTION_UART_TX_PIN, 115200)) {
                                activeBaud = 115200;
                            } else {
                                Serial2.end();
                                delay(15);
                                Serial2.begin(b, SERIAL_8N1, rxPin, NEXTION_UART_TX_PIN);
                                delay(30);
                            }
                        }
                    }
                }
                Serial.printf("[DIAG] Active Nextion RX=IO%d TX=IO%d baud=%lu\n",
                              rxPin, NEXTION_UART_TX_PIN, static_cast<unsigned long>(activeBaud));
                Serial2.print("bkcmd=0");  Serial2.write(endSeq, 3);
                Serial2.print("sleep=0");  Serial2.write(endSeq, 3);
                Serial2.print("page 0");   Serial2.write(endSeq, 3);
                Serial2.print("sendxy=1"); Serial2.write(endSeq, 3);
                Serial2.print("dim=100");  Serial2.write(endSeq, 3);
                Serial2.print("cls 0");    Serial2.write(endSeq, 3);
                Serial2.flush();
                delay(40);
                nxTouchFlush();
                return rxPin;
            }
        }
    }

    // Restore default pins at 9600 without overwriting dashboard screen
    Serial2.end();
    Serial2.begin(9600, SERIAL_8N1, NEXTION_UART_RX_PIN, NEXTION_UART_TX_PIN);
    Serial.println("[DIAG] All RX candidates returned 0 comok bytes");
    return -1;
}

} // namespace

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("\n=== ESP32-A1S + Nextion NX4827K043 Phase 0 HW Test ===");

    const int8_t diagPins[5] = {22, 19, 23, 18, 5};
    for (int8_t p : diagPins) pinMode(p, INPUT_PULLDOWN);
    delay(10);
    Serial.printf("[DIAG] idle_pd IO22=%d IO19=%d IO23=%d IO18=%d IO5=%d\n",
                  digitalRead(22), digitalRead(19), digitalRead(23), digitalRead(18), digitalRead(5));

    a1sCodecInit();

    int32_t bp1 = 0, bp2 = 0;
    float br1 = 0.0f, br2 = 0.0f;
    size_t bg1 = 0, bg2 = 0;
    bool bok1 = false, bok2 = false;
    probeMicInput(A1sMicInput::LINE_1, bp1, br1, bg1, bok1, nullptr, 5600);
    probeMicInput(A1sMicInput::LINE_2, bp2, br2, bg2, bok2, nullptr, 5600);
    Serial.printf("[HWTEST-BOOT] LIN1 ok=%d got=%u pk=%ld rms=%.0f | LIN2 ok=%d got=%u pk=%ld rms=%.0f\n",
                  bok1 ? 1 : 0, static_cast<unsigned>(bg1), static_cast<long>(bp1), br1,
                  bok2 ? 1 : 0, static_cast<unsigned>(bg2), static_cast<long>(bp2), br2);

    int8_t activeRxPin = NEXTION_UART_RX_PIN;
    if (!nxInit(1)) {
        const int8_t found = runUartDiagnostic();
        if (found >= 0) activeRxPin = found;
    }

    pinMode(DEFAULT_BTN_PTT_PIN, INPUT); // GPIO 36 input-only
    pinMode(DEFAULT_BTN_VOL_DOWN_PIN, (activeRxPin == DEFAULT_BTN_VOL_DOWN_PIN) ? INPUT : INPUT_PULLUP);
    pinMode(DEFAULT_BTN_VOL_UP_PIN, (activeRxPin == DEFAULT_BTN_VOL_UP_PIN) ? INPUT : INPUT_PULLUP);

    if (activeRxPin == LED_STRIP_PIN) {
        g_wledAvailable = false;
        Serial.println("[DIAG] Skipping RMT WLED init because WLED pin matches active UART2 RX");
    } else {
        rmtInit(LED_STRIP_PIN, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, 10000000UL);
        rmtSetEOT(LED_STRIP_PIN, 0);
        updateWled();
    }

    drawDashboard();
}

void loop() {
    const uint32_t now = millis();
    const NextionTouchEvent tev = nxTouchPoll();

    if (tev.tap) {
        Serial.printf("[TOUCH] tap x=%d y=%d\n", tev.x, tev.y);
        if (g_nixieMode) {
            drawDashboard();
        } else if (tev.y >= 195) {
            const int btn = (tev.x - 12) / 116;
            if (btn == 0) playTestTone();
            else if (btn == 1) runMicTest();
            else if (btn == 2) {
                g_wledOn = !g_wledOn;
                updateWled();
                setStatusLine(g_wledOn ? "WLED Gokkusagi ACIK (GPIO 19)" : "WLED KAPALI", g_wledOn ? 0xA37F : 0xDEFB);
            } else if (btn == 3) {
                drawNixiePreview();
            }
        }
    }

    if (g_nixieMode && (now - g_lastNixieMs) >= 85) {
        g_lastNixieMs = now;
        const uint8_t i = static_cast<uint8_t>(random(0, 4));
        g_nixiePhase[i] = (g_nixiePhase[i] + 1 + static_cast<uint8_t>(random(0, 3))) & 0x03U;
        const uint8_t digs[4] = {1, 9, 1, 6};
        nxDrawPic(NIXIE_TUBE_X[i], NIXIE_TUBE_Y, nixieDigitPicId(digs[i], g_nixiePhase[i], true));
        nxDrawPic(NIXIE_COLON_X, NIXIE_COLON_Y, nixieColonPicId(g_nixiePhase[0], true, true));
        nxUpdate();
    }

    if (!g_nixieMode && ((tev.isDown && tev.dragging) || tev.pressedEdge || (now - g_lastKeyPollMs) >= 220)) {
        g_lastKeyPollMs = now;
        const bool k1 = (digitalRead(DEFAULT_BTN_PTT_PIN) == LOW);
        const bool k5 = (digitalRead(DEFAULT_BTN_VOL_DOWN_PIN) == LOW);
        const bool k6 = (digitalRead(DEFAULT_BTN_VOL_UP_PIN) == LOW);
        const bool hp = a1sCodecIsHeadphoneInserted();
        char bar[72];
        snprintf(bar, sizeof(bar), "Dokun:(%3d,%3d) | K1:%d K5:%d K6:%d HP:%d",
                 tev.x, tev.y, k1 ? 1 : 0, k5 ? 1 : 0, k6 ? 1 : 0, hp ? 1 : 0);
        nxFillRect(14, 124, 452, 26, 0x10A3);
        nxDrawText(22, 129, bar, NxFont::F8X16, tev.isDown ? 0x26FF : 0xDEFB, 0x10A3, false, NxAlign::LEFT);
        nxUpdate();
    }

    if (g_wledOn && (now - g_lastLedMs) >= 35) {
        g_lastLedMs = now;
        updateWled();
    }

    delay(5);
}
