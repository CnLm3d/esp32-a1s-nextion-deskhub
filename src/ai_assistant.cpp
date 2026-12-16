#include "ai_assistant.h"

#if defined(ESP_MUSE_PROTO) || defined(ESP32_A1S_AUDIOKIT)

#include "audio_radio.h"
#include "config.h"
#include "net_services.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <MP3DecoderHelix.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <math.h>
#include <string.h>

namespace {

constexpr uint32_t AI_REC_RATE      = 16000;
constexpr uint32_t AI_MAX_REC_MS    = 10000;
constexpr uint32_t AI_MIN_REC_MS    = 450;
constexpr size_t   AI_MAX_FRAMES    = (AI_REC_RATE * AI_MAX_REC_MS) / 1000;
constexpr size_t   AI_HISTORY_TURNS = 3;

struct AiTurn {
    char q[192];
    char a[512];
};

SemaphoreHandle_t g_aiStateMux = nullptr;
SemaphoreHandle_t g_aiCfgMux   = nullptr;

AiState g_aiState{};
uint8_t g_cfgProvider = 0;
char g_cfgApiKey[200]{};
char g_cfgModel[48]{};
char g_cfgVoice[24]{};
char g_cfgSystem[160]{};
bool g_cfgTtsEnabled = true;

String g_discoveredGeminiChat;
String g_discoveredGeminiTts;
String g_stationSummary;

AiTurn g_history[AI_HISTORY_TURNS]{};
uint8_t g_historyCount = 0;

volatile bool g_cmdStartRec     = false;
volatile bool g_cmdUploadAudio  = false;
volatile bool g_cmdTextAsk      = false;
volatile bool g_cmdBriefing     = false;
volatile bool g_cmdHourly       = false;
volatile bool g_recActive       = false;
volatile bool g_sendOnStop      = true;
volatile bool g_cancelReq       = false;
volatile uint8_t g_aiAudioLevel = 0;

AiDeviceAction g_pendingAction{};
uint8_t* g_uploadAudioBuf = nullptr;
size_t g_uploadAudioLen = 0;
char g_uploadAudioMime[32]{};
String g_pendingTextPrompt;
String g_pendingBriefPrompt;
String g_pendingBriefFallback;
uint8_t g_pendingBriefVol = 70;
uint8_t g_pendingHourlyHour = 0;
uint8_t g_pendingHourlyMin  = 0;
AiJobKind g_lastJob = AiJobKind::NONE;
uint32_t g_lastJobDoneMs = 0;

void ensureMuxes() {
    if (!g_aiStateMux) g_aiStateMux = xSemaphoreCreateMutex();
    if (!g_aiCfgMux) g_aiCfgMux = xSemaphoreCreateMutex();
}

struct NetPauseGuard {
    NetPauseGuard() {
        netPause(true);
        const uint32_t t0 = millis();
        while (!g_cancelReq && netIsFetching() && (millis() - t0) < 15000UL) {
            vTaskDelay(pdMS_TO_TICKS(25));
        }
    }
    ~NetPauseGuard() { netPause(false); }
};

bool aiCanAcceptJob() {
    const AiStatus st = aiGetStatus();
    return (st == AiStatus::IDLE || st == AiStatus::ERROR);
}

void queueDeviceAction(const AiDeviceAction& act) {
    if (!act.valid || !act.cmd[0]) return;
    ensureMuxes();
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(50))) {
        g_pendingAction = act;
        xSemaphoreGive(g_aiStateMux);
    }
}

void markJobCompleted(AiJobKind kind) {
    ensureMuxes();
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(50))) {
        g_lastJob = kind;
        g_lastJobDoneMs = millis();
        xSemaphoreGive(g_aiStateMux);
    }
}

String buildDeviceActionInstructions(bool includeQuestionField) {
    String stations;
    ensureMuxes();
    if (xSemaphoreTake(g_aiCfgMux, pdMS_TO_TICKS(40))) {
        stations = g_stationSummary;
        xSemaphoreGive(g_aiCfgMux);
    }
    String s;
    s.reserve(520);
    s += " Eger kullanici cihazdan bir sey isterse \"act\" doldur, normal sohbette \"act\":null birak.";
    s += " Komutlar: ";
    s += "page(arg1:clock|weather|market|world|alarm|news|music|settings|night|menu|ai); ";
    s += "radio_play(num1:istasyon_no, arg1:ad); radio_stop; radio_next; radio_prev; ";
    s += "volume(num1:0-100, veya arg1:up|down); ";
    s += "brightness(num1:10-100); ";
    s += "led_mode(arg1:off|on|auto|solid|breathe|rainbow|fire|aurora|vu); ";
    s += "led_color(arg1:#RRGGBB); led_bri(num1:10-80); ";
    s += "alarm_set(num1:saat, num2:dakika, flag:1|0, arg1:slot 0|1|2); ";
    s += "theme(arg1:flip|nixie|digital|mario|tetris); ";
    s += "news_topic(arg1:gundem|teknoloji|ekonomi|bilim|spor); ";
    s += "briefing; hourly(flag:1|0). ";
    if (stations.length() > 0) {
        s += "Radyo istasyonlari: " + stations + ". ";
    }
    if (includeQuestionField) {
        s += "YALNIZCA gecerli JSON dondur: {\"q\":\"kullanici sorusu\",\"a\":\"kisa net Turkce cevap\",\"act\":null} veya {\"q\":\"...\",\"a\":\"...\",\"act\":{\"cmd\":\"...\",\"arg1\":\"...\",\"num1\":0,\"num2\":0,\"flag\":1}}";
    } else {
        s += "YALNIZCA gecerli JSON dondur: {\"a\":\"kisa net Turkce cevap\",\"act\":null} veya {\"a\":\"...\",\"act\":{\"cmd\":\"...\",\"arg1\":\"...\",\"num1\":0,\"num2\":0,\"flag\":1}}";
    }
    return s;
}

void extractJsonActionAndReply(String rawText, String* qOut, String& aOut,
                               AiDeviceAction& actOut, bool extractAct) {
    actOut = AiDeviceAction{};
    rawText.trim();
    if (rawText.startsWith("```")) {
        const int nl = rawText.indexOf('\n');
        if (nl >= 0) rawText.remove(0, nl + 1);
        const int endFence = rawText.lastIndexOf("```");
        if (endFence >= 0) rawText.remove(endFence);
        rawText.trim();
    }

    JsonDocument qaDoc;
    if (!deserializeJson(qaDoc, rawText) && qaDoc.is<JsonObject>()) {
        if (qOut) {
            const char* q = qaDoc["q"] | "";
            *qOut = String(q);
            qOut->trim();
        }
        const char* a = qaDoc["a"] | "";
        aOut = String(a);
        aOut.trim();
        if (extractAct && qaDoc["act"].is<JsonObject>()) {
            JsonObject ao = qaDoc["act"].as<JsonObject>();
            const char* cmd = ao["cmd"] | "";
            if (cmd[0] != '\0') {
                actOut.valid = true;
                strlcpy(actOut.cmd, cmd, sizeof(actOut.cmd));
                strlcpy(actOut.arg1, ao["arg1"] | "", sizeof(actOut.arg1));
                actOut.num1 = static_cast<int16_t>(ao["num1"] | 0);
                actOut.num2 = static_cast<int16_t>(ao["num2"] | 0);
                actOut.flag = static_cast<int8_t>(ao["flag"] | 1);
            }
        }
    } else {
        if (qOut) *qOut = "";
        aOut = rawText;
        aOut.trim();
    }
}

void setAiStatus(AiStatus st, const char* msg, const char* q = nullptr, const char* a = nullptr) {
    ensureMuxes();
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(80))) {
        g_aiState.status = st;
        if (st != AiStatus::RECORDING && st != AiStatus::SPEAKING) {
            g_aiState.level = 0;
            g_aiAudioLevel = 0;
        }
        if (msg) strlcpy(g_aiState.statusMsg, msg, sizeof(g_aiState.statusMsg));
        if (q) strlcpy(g_aiState.question, q, sizeof(g_aiState.question));
        if (a) strlcpy(g_aiState.answer, a, sizeof(g_aiState.answer));
        g_aiState.updatedAtMs = millis();
        xSemaphoreGive(g_aiStateMux);
    }
}

void setAiLevel(uint8_t lv, uint32_t recMs) {
    g_aiAudioLevel = lv;
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(20))) {
        g_aiState.level = lv;
        g_aiState.recMs = recMs;
        xSemaphoreGive(g_aiStateMux);
    }
}

void pushHistory(const char* q, const char* a) {
    if (!q || !q[0] || !a || !a[0]) return;
    if (g_historyCount < AI_HISTORY_TURNS) {
        strlcpy(g_history[g_historyCount].q, q, sizeof(g_history[g_historyCount].q));
        strlcpy(g_history[g_historyCount].a, a, sizeof(g_history[g_historyCount].a));
        ++g_historyCount;
    } else {
        for (size_t i = 0; i + 1 < AI_HISTORY_TURNS; ++i) {
            g_history[i] = g_history[i + 1];
        }
        strlcpy(g_history[AI_HISTORY_TURNS - 1].q, q, sizeof(g_history[AI_HISTORY_TURNS - 1].q));
        strlcpy(g_history[AI_HISTORY_TURNS - 1].a, a, sizeof(g_history[AI_HISTORY_TURNS - 1].a));
    }
}

int readByteWithTimeout(WiFiClientSecure& cli, uint32_t timeoutMs) {
    const uint32_t deadline = millis() + timeoutMs;
    while (millis() < deadline) {
        if (g_cancelReq) return -2;
        if (cli.available() > 0) {
            return cli.read();
        }
        if (!cli.connected()) {
            return (cli.available() > 0) ? cli.read() : -1;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    return -1;
}

bool readLineWithTimeout(WiFiClientSecure& cli, String& out, uint32_t timeoutMs) {
    out = "";
    const uint32_t deadline = millis() + timeoutMs;
    while (millis() < deadline) {
        if (g_cancelReq) return false;
        while (cli.available() > 0) {
            const int c = cli.read();
            if (c < 0) break;
            if (c == '\n') {
                if (out.endsWith("\r")) out.remove(out.length() - 1);
                return true;
            }
            if (out.length() < 512) {
                out += static_cast<char>(c);
            }
        }
        if (!cli.connected() && cli.available() == 0) {
            return out.length() > 0;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    return false;
}

class HttpStreamReader {
public:
    bool begin(WiFiClientSecure& cli, int& httpCodeOut, uint32_t timeoutMs = 25000) {
        m_cli = &cli;
        m_chunked = false;
        m_chunkRem = 0;
        m_chunkEof = false;
        m_contentLen = -1;
        m_totalRead = 0;
        httpCodeOut = 0;

        String statusLine;
        if (!readLineWithTimeout(cli, statusLine, timeoutMs)) return false;
        const int sp = statusLine.indexOf(' ');
        if (sp > 0) {
            httpCodeOut = statusLine.substring(sp + 1).toInt();
        }

        String line;
        while (readLineWithTimeout(cli, line, timeoutMs)) {
            if (line.length() == 0) break;
            String low = line;
            low.toLowerCase();
            if (low.startsWith("transfer-encoding:") && low.indexOf("chunked") >= 0) {
                m_chunked = true;
            } else if (low.startsWith("content-length:")) {
                m_contentLen = low.substring(15).toInt();
            }
        }
        return (httpCodeOut > 0);
    }

    // Returns >0 bytes read, 0 on clean EOF, -1 on timeout/cancel
    int read(uint8_t* dst, size_t maxLen, uint32_t timeoutMs = 20000) {
        if (!m_cli || !dst || maxLen == 0) return 0;
        if (g_cancelReq) return -1;

        if (m_chunked) {
            if (m_chunkEof) return 0;
            if (m_chunkRem == 0) {
                String szLine;
                do {
                    if (!readLineWithTimeout(*m_cli, szLine, timeoutMs)) return -1;
                    szLine.trim();
                } while (szLine.length() == 0);
                const int semi = szLine.indexOf(';');
                if (semi >= 0) szLine.remove(semi);
                m_chunkRem = static_cast<size_t>(strtoul(szLine.c_str(), nullptr, 16));
                if (m_chunkRem == 0) {
                    m_chunkEof = true;
                    return 0;
                }
            }
            const size_t want = min(maxLen, m_chunkRem);
            const uint32_t deadline = millis() + timeoutMs;
            while (m_cli->available() == 0) {
                if (g_cancelReq) return -1;
                if (!m_cli->connected()) return 0;
                if (millis() >= deadline) return -1;
                vTaskDelay(pdMS_TO_TICKS(2));
            }
            const int got = m_cli->read(dst, want);
            if (got > 0) {
                m_chunkRem -= static_cast<size_t>(got);
                if (m_chunkRem == 0) {
                    // Consume trailing CRLF after chunk data
                    readByteWithTimeout(*m_cli, 1000);
                    readByteWithTimeout(*m_cli, 1000);
                }
                return got;
            }
            return 0;
        }

        if (m_contentLen >= 0) {
            if (m_totalRead >= static_cast<size_t>(m_contentLen)) return 0;
            maxLen = min(maxLen, static_cast<size_t>(m_contentLen) - m_totalRead);
        }

        const uint32_t deadline = millis() + timeoutMs;
        while (m_cli->available() == 0) {
            if (g_cancelReq) return -1;
            if (!m_cli->connected()) return 0;
            if (millis() >= deadline) return -1;
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        const int got = m_cli->read(dst, maxLen);
        if (got > 0) m_totalRead += static_cast<size_t>(got);
        return got;
    }

    String readAllString(size_t maxBytes = 24576) {
        String out;
        uint8_t buf[512];
        while (out.length() < maxBytes) {
            const int n = read(buf, min<size_t>(sizeof(buf), maxBytes - out.length()));
            if (n <= 0) break;
            out.concat(reinterpret_cast<const char*>(buf), static_cast<unsigned int>(n));
        }
        return out;
    }

private:
    WiFiClientSecure* m_cli = nullptr;
    bool m_chunked = false;
    size_t m_chunkRem = 0;
    bool m_chunkEof = false;
    long m_contentLen = -1;
    size_t m_totalRead = 0;
};

size_t writeAll(WiFiClientSecure& cli, const uint8_t* data, size_t len) {
    size_t sent = 0;
    while (sent < len && !g_cancelReq) {
        const size_t chunk = min<size_t>(1024U, len - sent);
        const size_t w = cli.write(data + sent, chunk);
        if (w == 0) {
            if (!cli.connected()) break;
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        sent += w;
    }
    return sent;
}

size_t base64EncodeChunk(const uint8_t* src, size_t len, char* dst) {
    static constexpr char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < len; i += 3) {
        const uint32_t a = src[i];
        const uint32_t b = (i + 1 < len) ? src[i + 1] : 0;
        const uint32_t c = (i + 2 < len) ? src[i + 2] : 0;
        const uint32_t triple = (a << 16) | (b << 8) | c;
        dst[o++] = B64[(triple >> 18) & 0x3F];
        dst[o++] = B64[(triple >> 12) & 0x3F];
        dst[o++] = (i + 1 < len) ? B64[(triple >> 6) & 0x3F] : '=';
        dst[o++] = (i + 2 < len) ? B64[triple & 0x3F] : '=';
    }
    return o;
}

int8_t b64Val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

void writeWavHeader(uint8_t* hdr, uint32_t pcmBytes, uint32_t sampleRate) {
    const uint32_t riffSz = 36U + pcmBytes;
    const uint32_t byteRate = sampleRate * 2U;
    memcpy(hdr + 0, "RIFF", 4);
    memcpy(hdr + 4, &riffSz, 4);
    memcpy(hdr + 8, "WAVEfmt ", 8);
    const uint32_t fmtSz = 16;
    const uint16_t fmtCode = 1;
    const uint16_t chans = 1;
    const uint16_t blkAlign = 2;
    const uint16_t bps = 16;
    memcpy(hdr + 16, &fmtSz, 4);
    memcpy(hdr + 20, &fmtCode, 2);
    memcpy(hdr + 22, &chans, 2);
    memcpy(hdr + 24, &sampleRate, 4);
    memcpy(hdr + 28, &byteRate, 4);
    memcpy(hdr + 32, &blkAlign, 2);
    memcpy(hdr + 34, &bps, 2);
    memcpy(hdr + 36, "data", 4);
    memcpy(hdr + 40, &pcmBytes, 4);
}

// Record push-to-talk audio into a normalized 16-bit mono WAV buffer allocated in PSRAM
uint8_t* recordPttWav(size_t& wavBytesOut, uint32_t& durMsOut) {
    wavBytesOut = 0;
    durMsOut = 0;

    if (!audioAcquireI2S(2500)) {
        setAiStatus(AiStatus::ERROR, "Ses donanımı meşgul");
        return nullptr;
    }

#ifdef ESP32_A1S_AUDIOKIT
    const size_t rawMaxBytes = AI_MAX_FRAMES * 2U * sizeof(int16_t);
    int16_t* rawBuf = static_cast<int16_t*>(ps_malloc(rawMaxBytes));
#else
    const size_t rawMaxBytes = AI_MAX_FRAMES * 2U * sizeof(int32_t);
    int32_t* rawBuf = static_cast<int32_t*>(ps_malloc(rawMaxBytes));
#endif
    if (!rawBuf) {
        audioReleaseI2S();
        setAiStatus(AiStatus::ERROR, "PSRAM bellek yetersiz");
        return nullptr;
    }

    if (!audioStartMicRx(AI_REC_RATE)) {
        free(rawBuf);
        audioReleaseI2S();
        setAiStatus(AiStatus::ERROR, "Mikrofon açılamadı");
        return nullptr;
    }

    // Discard 80 ms initial mic clock settle
#ifdef ESP32_A1S_AUDIOKIT
    int16_t warm[256]{};
    for (int w = 0; w < 10; ++w) {
        audioReadMicBytes(reinterpret_cast<uint8_t*>(warm), sizeof(warm));
    }
    constexpr size_t FRAME_BYTES = 2U * sizeof(int16_t);
#else
    int32_t warm[256]{};
    for (int w = 0; w < 10; ++w) {
        audioReadMicBytes(reinterpret_cast<uint8_t*>(warm), sizeof(warm));
    }
    constexpr size_t FRAME_BYTES = 2U * sizeof(int32_t);
#endif

    const uint32_t startMs = millis();
    size_t frames = 0;
    constexpr size_t CHUNK_FRAMES = 512; // 32 ms per chunk at 16 kHz
    while (g_recActive && !g_cancelReq && frames + CHUNK_FRAMES <= AI_MAX_FRAMES) {
        const size_t got = audioReadMicBytes(
            reinterpret_cast<uint8_t*>(rawBuf + frames * 2U),
            CHUNK_FRAMES * FRAME_BYTES);
        const size_t gotFrames = got / FRAME_BYTES;
        if (gotFrames == 0) break;

        int64_t cSumL = 0, cSumR = 0;
        for (size_t i = 0; i < gotFrames; ++i) {
#ifdef ESP32_A1S_AUDIOKIT
            cSumL += static_cast<int32_t>(rawBuf[(frames + i) * 2U]);
            cSumR += static_cast<int32_t>(rawBuf[(frames + i) * 2U + 1U]);
#else
            cSumL += (rawBuf[(frames + i) * 2U] >> 14);
            cSumR += (rawBuf[(frames + i) * 2U + 1U] >> 14);
#endif
        }
        const int32_t cMeanL = static_cast<int32_t>(cSumL / static_cast<int64_t>(gotFrames));
        const int32_t cMeanR = static_cast<int32_t>(cSumR / static_cast<int64_t>(gotFrames));

        int32_t blkPeak = 0;
        for (size_t i = 0; i < gotFrames; ++i) {
#ifdef ESP32_A1S_AUDIOKIT
            const int32_t aL = abs(static_cast<int32_t>(rawBuf[(frames + i) * 2U]) - cMeanL);
            const int32_t aR = abs(static_cast<int32_t>(rawBuf[(frames + i) * 2U + 1U]) - cMeanR);
#else
            const int32_t aL = abs((rawBuf[(frames + i) * 2U] >> 14) - cMeanL);
            const int32_t aR = abs((rawBuf[(frames + i) * 2U + 1U] >> 14) - cMeanR);
#endif
            const int32_t a = max(aL, aR);
            if (a > blkPeak) blkPeak = a;
        }
        float lv = (blkPeak > 80) ? powf(min(1.0f, static_cast<float>(blkPeak) / 14000.0f), 0.55f) * 100.0f : 0.0f;
        setAiLevel(static_cast<uint8_t>(constrain(static_cast<int>(lv + 0.5f), 0, 100)), millis() - startMs);
        frames += gotFrames;
    }

    audioStopMicRx();
    audioReleaseI2S();

    durMsOut = (frames * 1000UL) / AI_REC_RATE;
    if (g_cancelReq || !g_sendOnStop) {
        free(rawBuf);
        setAiStatus(AiStatus::IDLE, "İptal edildi");
        return nullptr;
    }
    if (durMsOut < AI_MIN_REC_MS || frames < 4000) {
        free(rawBuf);
        setAiStatus(AiStatus::ERROR, "Kayıt çok kısa — basılı tutup konuşun");
        return nullptr;
    }

    auto sampleAt = [&](size_t idx, size_t ch) -> int32_t {
#ifdef ESP32_A1S_AUDIOKIT
        return static_cast<int32_t>(rawBuf[idx * 2U + ch]);
#else
        return rawBuf[idx * 2U + ch] >> 14;
#endif
    };

    int64_t sumL = 0;
    int64_t sumR = 0;
    for (size_t i = 0; i < frames; ++i) {
        sumL += sampleAt(i, 0);
        sumR += sampleAt(i, 1);
    }
    const int32_t meanL = static_cast<int32_t>(sumL / static_cast<int64_t>(frames));
    const int32_t meanR = static_cast<int32_t>(sumR / static_cast<int64_t>(frames));

    int32_t peakL = 0;
    int32_t peakR = 0;
    for (size_t i = 0; i < frames; ++i) {
        const int32_t al = abs(sampleAt(i, 0) - meanL);
        const int32_t ar = abs(sampleAt(i, 1) - meanR);
        if (al > peakL) peakL = al;
        if (ar > peakR) peakR = ar;
    }

    const bool useLeft = (peakL >= peakR);
    const int32_t useMean = useLeft ? meanL : meanR;
    const int32_t usePeak = useLeft ? peakL : peakR;
    const size_t chOff = useLeft ? 0U : 1U;

    float gain = (usePeak > 80) ? (18000.0f / static_cast<float>(usePeak)) : 1.0f;
    if (gain > 18.0f) gain = 18.0f;
    if (gain < 0.5f) gain = 0.5f;

    Serial.printf("[AI-REC] dur=%lums frames=%u meanL=%ld acPeakL=%ld meanR=%ld acPeakR=%ld gain=%.2f\n",
                  static_cast<unsigned long>(durMsOut),
                  static_cast<unsigned>(frames),
                  static_cast<long>(meanL), static_cast<long>(peakL),
                  static_cast<long>(meanR), static_cast<long>(peakR),
                  gain);

    if (usePeak < 100) {
        free(rawBuf);
        setAiStatus(AiStatus::ERROR, "Ses duyulmadı — mikrofona yakın konuşun");
        return nullptr;
    }

    const size_t pcmBytes = frames * sizeof(int16_t);
    const size_t totalWav = 44U + pcmBytes;
    uint8_t* wavBuf = static_cast<uint8_t*>(ps_malloc(totalWav));
    if (!wavBuf) {
        free(rawBuf);
        setAiStatus(AiStatus::ERROR, "PSRAM WAV bellek hatası");
        return nullptr;
    }

    writeWavHeader(wavBuf, static_cast<uint32_t>(pcmBytes), AI_REC_RATE);
    int16_t* pcmOut = reinterpret_cast<int16_t*>(wavBuf + 44U);
    for (size_t i = 0; i < frames; ++i) {
        const int32_t v = sampleAt(i, chOff) - useMean;
        int32_t scaled = static_cast<int32_t>(static_cast<float>(v) * gain);
        if (scaled > 32767) scaled = 32767;
        else if (scaled < -32768) scaled = -32768;
        pcmOut[i] = static_cast<int16_t>(scaled);
    }
    free(rawBuf);

    wavBytesOut = totalWav;
    return wavBuf;
}

bool g_ttsI2sReady = false;
void onTtsMp3Pcm(MP3FrameInfo& info, short* pcm, size_t len, void* ref) {
    (void)ref;
    if (g_cancelReq || !pcm || len == 0) return;
    const uint32_t rate = (info.samprate > 0) ? static_cast<uint32_t>(info.samprate) : 24000UL;
    if (!g_ttsI2sReady) {
        g_ttsI2sReady = audioStartTxStream(rate);
    }
    if (!g_ttsI2sReady) return;

    int32_t pk = 0;
    for (size_t i = 0; i < len; ++i) {
        const int32_t a = (pcm[i] < 0) ? -pcm[i] : pcm[i];
        if (a > pk) pk = a;
    }
    const uint8_t lv = static_cast<uint8_t>(constrain(static_cast<int>((pk * 100) / 20000), 0, 100));
    g_aiAudioLevel = lv;

    if (info.nChans == 1) {
        audioWriteTxMono16(pcm, len);
    } else {
        audioWriteTxStereo16(pcm, len);
    }
}

void formatHttpErr(int code, const char* body, char* out, size_t outSz) {
    if (code == 401 || code == 403) {
        snprintf(out, outSz, "HTTP %d: API anahtarı geçersiz/yetkisiz", code);
        return;
    }
    if (code == 429) {
        snprintf(out, outSz, "HTTP 429: Kota / hız sınırı aşıldı");
        return;
    }
    if (body && body[0]) {
        JsonDocument errDoc;
        if (!deserializeJson(errDoc, body)) {
            const char* em = errDoc["error"]["message"] | "";
            if (em[0]) {
                snprintf(out, outSz, "HTTP %d: %s", code, em);
                return;
            }
        }
    }
    snprintf(out, outSz, "HTTP hata %d", code);
}

// ---------------- OpenAI Provider ----------------

bool openAiWhisper(const char* apiKey, const uint8_t* audio, size_t audioLen,
                   const char* mimeType, String& questionOut, char* errOut, size_t errSz) {
    WiFiClientSecure cli;
    cli.setInsecure();
    cli.setTimeout(25000);
    if (!cli.connect("api.openai.com", 443)) {
        strlcpy(errOut, "OpenAI bağlantısı başarısız", errSz);
        return false;
    }

    const bool isMp4 = (mimeType && (strstr(mimeType, "mp4") != nullptr || strstr(mimeType, "m4a") != nullptr));
    const char* fileNm = isMp4 ? "voice.m4a" : "ask.wav";
    const char* partMime = (mimeType && mimeType[0]) ? mimeType : "audio/wav";

    static constexpr char BOUNDARY[] = "----DeskHubAiBoundary7d9a";
    String head;
    head += "--" + String(BOUNDARY) + "\r\n";
    head += "Content-Disposition: form-data; name=\"model\"\r\n\r\nwhisper-1\r\n";
    head += "--" + String(BOUNDARY) + "\r\n";
    head += "Content-Disposition: form-data; name=\"language\"\r\n\r\ntr\r\n";
    head += "--" + String(BOUNDARY) + "\r\n";
    head += "Content-Disposition: form-data; name=\"file\"; filename=\"";
    head += fileNm;
    head += "\"\r\nContent-Type: ";
    head += partMime;
    head += "\r\n\r\n";

    String tail = "\r\n--" + String(BOUNDARY) + "--\r\n";
    const size_t totalLen = head.length() + audioLen + tail.length();

    cli.printf("POST /v1/audio/transcriptions HTTP/1.1\r\n");
    cli.printf("Host: api.openai.com\r\n");
    cli.printf("Authorization: Bearer %s\r\n", apiKey);
    cli.printf("Content-Type: multipart/form-data; boundary=%s\r\n", BOUNDARY);
    cli.printf("Content-Length: %u\r\n", static_cast<unsigned>(totalLen));
    cli.print("Connection: close\r\n\r\n");

    writeAll(cli, reinterpret_cast<const uint8_t*>(head.c_str()), head.length());
    writeAll(cli, audio, audioLen);
    writeAll(cli, reinterpret_cast<const uint8_t*>(tail.c_str()), tail.length());
    cli.flush();

    HttpStreamReader reader;
    int code = 0;
    if (!reader.begin(cli, code)) {
        cli.stop();
        strlcpy(errOut, "Whisper yanıt vermedi", errSz);
        return false;
    }
    String body = reader.readAllString(8192);
    cli.stop();

    if (code < 200 || code >= 300) {
        formatHttpErr(code, body.c_str(), errOut, errSz);
        return false;
    }

    JsonDocument doc;
    if (deserializeJson(doc, body)) {
        strlcpy(errOut, "Whisper JSON hatası", errSz);
        return false;
    }
    const char* txt = doc["text"] | "";
    questionOut = String(txt);
    questionOut.trim();
    if (questionOut.length() == 0) {
        strlcpy(errOut, "Ses anlaşılamadı, tekrar deneyin", errSz);
        return false;
    }
    return true;
}

bool openAiChat(const char* apiKey, const char* model, const char* sysPrompt,
                const String& question, String& answerOut, AiDeviceAction& actOut,
                char* errOut, size_t errSz, bool allowActions = true) {
    actOut = AiDeviceAction{};
    JsonDocument req;
    req["model"] = (model && model[0]) ? model : "gpt-4o-mini";
    req["max_tokens"] = allowActions ? 512 : 320;
    if (allowActions) {
        req["response_format"]["type"] = "json_object";
    }
    JsonArray msgs = req["messages"].to<JsonArray>();

    String sysFull;
    if (sysPrompt && sysPrompt[0]) sysFull = sysPrompt;
    if (allowActions) sysFull += buildDeviceActionInstructions(false);
    if (sysFull.length() > 0) {
        JsonObject m = msgs.add<JsonObject>();
        m["role"] = "system";
        m["content"] = sysFull;
    }
    if (allowActions) {
        for (uint8_t i = 0; i < g_historyCount; ++i) {
            JsonObject u = msgs.add<JsonObject>();
            u["role"] = "user";
            u["content"] = g_history[i].q;
            JsonObject a = msgs.add<JsonObject>();
            a["role"] = "assistant";
            a["content"] = g_history[i].a;
        }
    }
    {
        JsonObject u = msgs.add<JsonObject>();
        u["role"] = "user";
        u["content"] = question;
    }

    String payload;
    serializeJson(req, payload);

    WiFiClientSecure cli;
    cli.setInsecure();
    cli.setTimeout(25000);
    if (!cli.connect("api.openai.com", 443)) {
        strlcpy(errOut, "OpenAI Chat bağlantısı başarısız", errSz);
        return false;
    }

    cli.print("POST /v1/chat/completions HTTP/1.1\r\n");
    cli.print("Host: api.openai.com\r\n");
    cli.printf("Authorization: Bearer %s\r\n", apiKey);
    cli.print("Content-Type: application/json\r\n");
    cli.printf("Content-Length: %u\r\n", static_cast<unsigned>(payload.length()));
    cli.print("Connection: close\r\n\r\n");
    writeAll(cli, reinterpret_cast<const uint8_t*>(payload.c_str()), payload.length());
    cli.flush();

    HttpStreamReader reader;
    int code = 0;
    if (!reader.begin(cli, code)) {
        cli.stop();
        strlcpy(errOut, "OpenAI Chat yanıt vermedi", errSz);
        return false;
    }
    String body = reader.readAllString(16384);
    cli.stop();

    if (code < 200 || code >= 300) {
        formatHttpErr(code, body.c_str(), errOut, errSz);
        return false;
    }

    JsonDocument doc;
    if (deserializeJson(doc, body)) {
        strlcpy(errOut, "Chat JSON hatası", errSz);
        return false;
    }
    const char* ans = doc["choices"][0]["message"]["content"] | "";
    String rawTxt(ans);
    if (allowActions) {
        extractJsonActionAndReply(rawTxt, nullptr, answerOut, actOut, true);
    } else {
        answerOut = rawTxt;
        answerOut.trim();
    }
    if (answerOut.length() == 0) {
        strlcpy(errOut, "Boş yanıt döndü", errSz);
        return false;
    }
    return true;
}

String sanitizeTtsText(const String& raw) {
    String out;
    out.reserve(raw.length());
    bool prevSpace = true;
    for (size_t i = 0; i < raw.length(); ++i) {
        char c = raw[i];
        if (c == '*' || c == '#' || c == '`' || c == '_') continue;
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        if (c == ' ') {
            if (!prevSpace) {
                out += ' ';
                prevSpace = true;
            }
        } else {
            out += c;
            prevSpace = false;
        }
    }
    out.trim();
    return out;
}

String urlEncodeUtf8(const String& s) {
    static constexpr char HEX_DIGS[] = "0123456789ABCDEF";
    String out;
    out.reserve(s.length() * 2 + 8);
    for (size_t i = 0; i < s.length(); ++i) {
        const uint8_t b = static_cast<uint8_t>(s[i]);
        if ((b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') ||
            (b >= '0' && b <= '9') || b == '-' || b == '_' || b == '.' || b == '~') {
            out += static_cast<char>(b);
        } else if (b == ' ') {
            out += "%20";
        } else {
            out += '%';
            out += HEX_DIGS[(b >> 4) & 0x0F];
            out += HEX_DIGS[b & 0x0F];
        }
    }
    return out;
}

bool googleTranslateSpeakTr(const String& rawText) {
    String clean = sanitizeTtsText(rawText);
    if (clean.length() == 0 || WiFi.status() != WL_CONNECTED || g_cancelReq) return false;
    if (!audioAcquireI2S(2500)) return false;

    auto* mp3 = new libhelix::MP3DecoderHelix(onTtsMp3Pcm);
    if (!mp3) {
        audioReleaseI2S();
        return false;
    }

    g_ttsI2sReady = false;
    mp3->begin();
    size_t totalMp3Bytes = 0;

    size_t pos = 0;
    const size_t totalLen = clean.length();
    while (pos < totalLen && !g_cancelReq) {
        while (pos < totalLen && clean[pos] == ' ') ++pos;
        if (pos >= totalLen) break;

        size_t maxEnd = min<size_t>(pos + 160U, totalLen);
        while (maxEnd > pos && (static_cast<uint8_t>(clean[maxEnd]) & 0xC0U) == 0x80U) {
            --maxEnd;
        }

        size_t cut = maxEnd;
        if (maxEnd < totalLen) {
            size_t punctCut = 0;
            size_t spaceCut = 0;
            for (size_t i = pos; i < maxEnd; ++i) {
                const char c = clean[i];
                if (c == '.' || c == '!' || c == '?' || c == ';' || c == ':') {
                    if ((i - pos) >= 35U) punctCut = i + 1;
                } else if (c == ',' && (i - pos) >= 50U && punctCut == 0) {
                    punctCut = i + 1;
                } else if (c == ' ') {
                    spaceCut = i;
                }
            }
            if (punctCut > pos) cut = punctCut;
            else if (spaceCut > pos) cut = spaceCut;
        }
        if (cut <= pos) cut = maxEnd;

        String chunk = clean.substring(pos, cut);
        chunk.trim();
        pos = cut;
        if (chunk.length() == 0) continue;

        WiFiClientSecure cli;
        cli.setInsecure();
        cli.setTimeout(15000);
        if (!cli.connect("translate.google.com", 443)) {
            break;
        }

        const String path = String("/translate_tts?ie=UTF-8&client=tw-ob&tl=tr&q=") + urlEncodeUtf8(chunk);
        cli.print("GET ");
        cli.print(path);
        cli.print(" HTTP/1.1\r\n");
        cli.print("Host: translate.google.com\r\n");
        cli.print("User-Agent: Mozilla/5.0\r\n");
        cli.print("Accept: audio/mpeg\r\n");
        cli.print("Connection: close\r\n\r\n");
        cli.flush();

        HttpStreamReader reader;
        int code = 0;
        if (!reader.begin(cli, code, 15000) || code < 200 || code >= 300) {
            cli.stop();
            break;
        }

        uint8_t buf[512];
        while (!g_cancelReq) {
            const int n = reader.read(buf, sizeof(buf), 12000);
            if (n <= 0) break;
            totalMp3Bytes += static_cast<size_t>(n);
            mp3->write(buf, static_cast<size_t>(n));
        }
        cli.stop();
    }

    mp3->end();
    delete mp3;
    audioStopTxStream();
    audioReleaseI2S();
    g_ttsI2sReady = false;
    return (totalMp3Bytes >= 256U);
}

bool openAiSpeak(const char* apiKey, const char* voice, const String& text) {
    String clean = sanitizeTtsText(text);
    if (clean.length() == 0) return false;
    JsonDocument req;
    req["model"] = "tts-1";
    req["input"] = clean;
    req["voice"] = (voice && voice[0]) ? voice : "nova";
    req["response_format"] = "mp3";
    String payload;
    serializeJson(req, payload);

    WiFiClientSecure cli;
    cli.setInsecure();
    cli.setTimeout(25000);
    if (!cli.connect("api.openai.com", 443)) {
        return googleTranslateSpeakTr(clean);
    }

    cli.print("POST /v1/audio/speech HTTP/1.1\r\n");
    cli.print("Host: api.openai.com\r\n");
    cli.printf("Authorization: Bearer %s\r\n", apiKey);
    cli.print("Content-Type: application/json\r\n");
    cli.printf("Content-Length: %u\r\n", static_cast<unsigned>(payload.length()));
    cli.print("Connection: close\r\n\r\n");
    writeAll(cli, reinterpret_cast<const uint8_t*>(payload.c_str()), payload.length());
    cli.flush();

    HttpStreamReader reader;
    int code = 0;
    if (!reader.begin(cli, code) || code < 200 || code >= 300) {
        cli.stop();
        return googleTranslateSpeakTr(clean);
    }

    if (!audioAcquireI2S(2500)) {
        cli.stop();
        return false;
    }

    size_t totalMp3Bytes = 0;
    auto* mp3 = new libhelix::MP3DecoderHelix(onTtsMp3Pcm);
    if (mp3) {
        g_ttsI2sReady = false;
        mp3->begin();
        uint8_t buf[512];
        while (!g_cancelReq) {
            const int n = reader.read(buf, sizeof(buf), 15000);
            if (n <= 0) break;
            totalMp3Bytes += static_cast<size_t>(n);
            mp3->write(buf, static_cast<size_t>(n));
        }
        mp3->end();
        delete mp3;
    }
    audioStopTxStream();
    audioReleaseI2S();
    g_ttsI2sReady = false;
    cli.stop();
    if (totalMp3Bytes >= 256U) return true;
    return googleTranslateSpeakTr(clean);
}

// ---------------- Google Gemini Provider ----------------

int scoreGeminiChatModel(const String& id) {
    if (!id.startsWith("gemini-")) return -1;
    if (id.indexOf("embedding") >= 0 || id.indexOf("-tts") >= 0 ||
        id.indexOf("-image") >= 0 || id.indexOf("robotics") >= 0 ||
        id.indexOf("computer-use") >= 0 || id.indexOf("bisect") >= 0 ||
        id.indexOf("customtools") >= 0) {
        return -1;
    }
    if (id == "gemini-2.5-flash" || id == "gemini-2.0-flash" || id == "gemini-pro-latest") return -1;
    if (id == "gemini-flash-lite-latest") return 9000;
    if (id == "gemini-3.5-flash-lite" || id == "gemini-3.1-flash-lite") return 8600;
    if (id == "gemini-flash-latest") return 7500;
    int score = 100;
    // Extract version number after "gemini-" (e.g. 2.5 -> 250, 3 -> 300, 3.8 -> 380)
    int maj = 0, minv = 0;
    size_t idx = 7;
    while (idx < id.length() && isDigit(static_cast<unsigned char>(id[idx]))) {
        maj = maj * 10 + (id[idx] - '0');
        ++idx;
    }
    if (idx < id.length() && id[idx] == '.') {
        ++idx;
        if (idx < id.length() && isDigit(static_cast<unsigned char>(id[idx]))) {
            minv = id[idx] - '0';
        }
    }
    score += maj * 100 + minv * 10;
    if (id.indexOf("flash") >= 0) score += 2000;
    if (id.indexOf("lite") >= 0) score -= 400;
    if (id.indexOf("pro") >= 0) score += 400;
    if (id.indexOf("preview") >= 0) score -= 250;
    if (id.indexOf("exp") >= 0 || id.indexOf("-00") >= 0) score -= 350;
    if (id.indexOf("native-audio") >= 0 || id.indexOf("live") >= 0) return -1;
    return score;
}

int scoreGeminiTtsModel(const String& id) {
    if (!id.startsWith("gemini-")) return -1;
    if (id.indexOf("-tts") < 0) return -1;
    if (id == "gemini-3.8-flash-tts") return 9000;
    int score = 500;
    int maj = 0, minv = 0;
    size_t idx = 7;
    while (idx < id.length() && isDigit(static_cast<unsigned char>(id[idx]))) {
        maj = maj * 10 + (id[idx] - '0');
        ++idx;
    }
    if (idx < id.length() && id[idx] == '.') {
        ++idx;
        if (idx < id.length() && isDigit(static_cast<unsigned char>(id[idx]))) {
            minv = id[idx] - '0';
        }
    }
    score += maj * 100 + minv * 10;
    if (id.indexOf("flash") >= 0) score += 300;
    if (id.indexOf("pro") >= 0) score += 100;
    return score;
}

bool geminiDiscoverModels(const char* apiKey, String& chatModelOut, String& ttsModelOut,
                          String* allModelsOut = nullptr, char* errOut = nullptr, size_t errSz = 0) {
    chatModelOut = "";
    ttsModelOut = "";
    if (allModelsOut) *allModelsOut = "";

    WiFiClientSecure cli;
    cli.setInsecure();
    cli.setTimeout(20000);
    if (!cli.connect("generativelanguage.googleapis.com", 443)) {
        if (errOut && errSz) strlcpy(errOut, "Gemini ListModels bağlantısı başarısız", errSz);
        return false;
    }

    cli.print("GET /v1beta/models?pageSize=100 HTTP/1.1\r\n");
    cli.print("Host: generativelanguage.googleapis.com\r\n");
    cli.printf("x-goog-api-key: %s\r\n", apiKey);
    cli.print("Connection: close\r\n\r\n");
    cli.flush();

    HttpStreamReader reader;
    int code = 0;
    if (!reader.begin(cli, code, 20000)) {
        cli.stop();
        if (errOut && errSz) strlcpy(errOut, "Gemini ListModels yanıt vermedi", errSz);
        return false;
    }
    if (code < 200 || code >= 300) {
        String errBody = reader.readAllString(4096);
        cli.stop();
        if (errOut && errSz) formatHttpErr(code, errBody.c_str(), errOut, errSz);
        return false;
    }

    // Stream-scan for "\"models/" tokens to avoid allocating 40+ KB JSON DOM
    const char PREFIX[] = "\"models/";
    uint8_t pIdx = 0;
    bool inId = false;
    String curId;
    int bestChatScore = -1;
    int bestTtsScore = -1;
    uint16_t foundCount = 0;

    uint8_t rx[512];
    while (!g_cancelReq) {
        const int n = reader.read(rx, sizeof(rx), 15000);
        if (n <= 0) break;
        for (int i = 0; i < n; ++i) {
            const char c = static_cast<char>(rx[i]);
            if (inId) {
                if (c == '"' || curId.length() >= 64) {
                    inId = false;
                    if (curId.startsWith("gemini-")) {
                        const int cs = scoreGeminiChatModel(curId);
                        const int ts = scoreGeminiTtsModel(curId);
                        if (cs > bestChatScore) {
                            bestChatScore = cs;
                            chatModelOut = curId;
                        }
                        if (ts > bestTtsScore) {
                            bestTtsScore = ts;
                            ttsModelOut = curId;
                        }
                        if (allModelsOut && (cs >= 0 || ts >= 0) && allModelsOut->length() < 900) {
                            if (allModelsOut->length() > 0) *allModelsOut += ", ";
                            *allModelsOut += curId;
                        }
                        ++foundCount;
                    }
                    curId = "";
                } else {
                    curId += c;
                }
            } else {
                if (c == PREFIX[pIdx]) {
                    ++pIdx;
                    if (pIdx == 8) {
                        inId = true;
                        pIdx = 0;
                        curId = "";
                    }
                } else {
                    pIdx = (c == PREFIX[0]) ? 1 : 0;
                }
            }
        }
    }
    cli.stop();
    if (chatModelOut.length() == 0 && errOut && errSz) {
        snprintf(errOut, errSz, "ListModels boş (%u model)", static_cast<unsigned>(foundCount));
    }
    return (chatModelOut.length() > 0 || ttsModelOut.length() > 0);
}

bool geminiAskAudioOnce(const char* apiKey, const char* useModel, const char* sysPrompt,
                        const uint8_t* audio, size_t audioLen, const char* mimeType,
                        String& questionOut, String& answerOut, AiDeviceAction& actOut,
                        int& httpCodeOut, char* errOut, size_t errSz) {
    httpCodeOut = 0;
    actOut = AiDeviceAction{};

    String promptText;
    if (sysPrompt && sysPrompt[0]) {
        promptText += String(sysPrompt) + " ";
    }
    if (g_historyCount > 0) {
        promptText += "Önceki sohbet: ";
        for (uint8_t i = 0; i < g_historyCount; ++i) {
            promptText += "Soru: ";
            promptText += g_history[i].q;
            promptText += " | Cevap: ";
            promptText += g_history[i].a;
            promptText += " ; ";
        }
    }
    promptText += buildDeviceActionInstructions(true);

    JsonDocument metaDoc;
    metaDoc["prompt"] = promptText;
    String escPrompt;
    serializeJson(metaDoc["prompt"], escPrompt); // Includes surrounding quotes

    const char* useMime = (mimeType && mimeType[0]) ? mimeType : "audio/wav";
    String prefix = "{\"contents\":[{\"role\":\"user\",\"parts\":[{\"text\":";
    prefix += escPrompt;
    prefix += "},{\"inline_data\":{\"mime_type\":\"";
    prefix += useMime;
    prefix += "\",\"data\":\"";

    String suffix = "\"}}]}],\"generationConfig\":{\"temperature\":0.6,\"maxOutputTokens\":2048,\"responseMimeType\":\"application/json\"";
    if (strstr(useModel, "lite") != nullptr) {
        suffix += ",\"thinkingConfig\":{\"thinkingLevel\":\"minimal\"}";
    }
    suffix += "}}";
    const size_t b64Len = ((audioLen + 2U) / 3U) * 4U;
    const size_t totalLen = prefix.length() + b64Len + suffix.length();

    WiFiClientSecure cli;
    cli.setInsecure();
    cli.setTimeout(30000);
    if (!cli.connect("generativelanguage.googleapis.com", 443)) {
        strlcpy(errOut, "Gemini bağlantısı başarısız", errSz);
        return false;
    }

    String hdr;
    hdr.reserve(256);
    hdr += "POST /v1beta/models/";
    hdr += useModel;
    hdr += ":generateContent HTTP/1.1\r\nHost: generativelanguage.googleapis.com\r\nx-goog-api-key: ";
    hdr += apiKey;
    hdr += "\r\nContent-Type: application/json\r\nContent-Length: ";
    hdr += String(static_cast<unsigned long>(totalLen));
    hdr += "\r\nConnection: close\r\n\r\n";
    writeAll(cli, reinterpret_cast<const uint8_t*>(hdr.c_str()), hdr.length());

    writeAll(cli, reinterpret_cast<const uint8_t*>(prefix.c_str()), prefix.length());

    // Stream base64 audio in multiples of 3 bytes (768 bytes raw -> 1024 bytes b64)
    char b64Buf[1028];
    size_t pos = 0;
    while (pos < audioLen && !g_cancelReq) {
        const size_t chunk = min<size_t>(768U, audioLen - pos);
        const size_t enc = base64EncodeChunk(audio + pos, chunk, b64Buf);
        writeAll(cli, reinterpret_cast<const uint8_t*>(b64Buf), enc);
        pos += chunk;
    }
    writeAll(cli, reinterpret_cast<const uint8_t*>(suffix.c_str()), suffix.length());
    cli.flush();

    HttpStreamReader reader;
    int code = 0;
    if (!reader.begin(cli, code, 30000)) {
        cli.stop();
        strlcpy(errOut, "Gemini yanıt vermedi", errSz);
        return false;
    }
    httpCodeOut = code;
    String body = reader.readAllString(16384);
    cli.stop();

    if (code < 200 || code >= 300) {
        formatHttpErr(code, body.c_str(), errOut, errSz);
        return false;
    }

    JsonDocument doc;
    if (deserializeJson(doc, body)) {
        strlcpy(errOut, "Gemini JSON hatası", errSz);
        return false;
    }
    const char* rawTxt = doc["candidates"][0]["content"]["parts"][0]["text"] | "";
    extractJsonActionAndReply(String(rawTxt), &questionOut, answerOut, actOut, true);
    if (questionOut.length() == 0) questionOut = "Sesli Soru";
    if (answerOut.length() == 0) {
        strlcpy(errOut, "Gemini boş yanıt döndü", errSz);
        return false;
    }
    return true;
}

bool geminiAskAudio(const char* apiKey, const char* model, const char* sysPrompt,
                    const uint8_t* audio, size_t audioLen, const char* mimeType,
                    String& questionOut, String& answerOut, AiDeviceAction& actOut,
                    char* errOut, size_t errSz) {
    const bool hasCustomModel = (model && model[0] != '\0');
    String useModel = hasCustomModel ? String(model) : g_discoveredGeminiChat;
    if (useModel.length() == 0) {
        String discChat, discTts;
        if (geminiDiscoverModels(apiKey, discChat, discTts)) {
            if (discChat.length() > 0) g_discoveredGeminiChat = discChat;
            if (discTts.length() > 0) g_discoveredGeminiTts = discTts;
        }
        useModel = g_discoveredGeminiChat.length() > 0 ? g_discoveredGeminiChat : String("gemini-flash-lite-latest");
    }

    int httpCode = 0;
    if (geminiAskAudioOnce(apiKey, useModel.c_str(), sysPrompt, audio, audioLen, mimeType,
                           questionOut, answerOut, actOut, httpCode, errOut, errSz)) {
        if (!hasCustomModel) g_discoveredGeminiChat = useModel;
        return true;
    }

    if ((httpCode == 404 || httpCode == 429 || httpCode >= 500 || httpCode <= 0) && !hasCustomModel) {
        String discChat, discTts;
        geminiDiscoverModels(apiKey, discChat, discTts);
        if (discTts.length() > 0) g_discoveredGeminiTts = discTts;
        const String candidates[] = {discChat, String("gemini-flash-lite-latest"), String("gemini-3.1-flash-lite"), String("gemini-3.5-flash-lite"), String("gemini-flash-latest")};
        for (const String& cand : candidates) {
            if (cand.length() == 0 || cand == useModel || g_cancelReq) continue;
            if (httpCode <= 0) vTaskDelay(pdMS_TO_TICKS(250));
            int candCode = 0;
            if (geminiAskAudioOnce(apiKey, cand.c_str(), sysPrompt, audio, audioLen, mimeType,
                                   questionOut, answerOut, actOut, candCode, errOut, errSz)) {
                g_discoveredGeminiChat = cand;
                return true;
            }
        }
    }
    return false;
}

bool geminiAskTextOnce(const char* apiKey, const char* useModel, const char* sysPrompt,
                       const String& userPrompt, bool allowActions,
                       String& answerOut, AiDeviceAction& actOut,
                       int& httpCodeOut, char* errOut, size_t errSz) {
    httpCodeOut = 0;
    actOut = AiDeviceAction{};
    String fullPrompt;
    if (sysPrompt && sysPrompt[0]) fullPrompt += String(sysPrompt) + " ";
    if (allowActions && g_historyCount > 0) {
        fullPrompt += "Onceki sohbet: ";
        for (uint8_t i = 0; i < g_historyCount; ++i) {
            fullPrompt += "Soru: ";
            fullPrompt += g_history[i].q;
            fullPrompt += " | Cevap: ";
            fullPrompt += g_history[i].a;
            fullPrompt += " ; ";
        }
    }
    if (allowActions) {
        fullPrompt += buildDeviceActionInstructions(false);
        fullPrompt += " Soru/Komut: ";
    }
    fullPrompt += userPrompt;

    JsonDocument req;
    JsonArray contents = req["contents"].to<JsonArray>();
    JsonObject c0 = contents.add<JsonObject>();
    c0["role"] = "user";
    c0["parts"].to<JsonArray>().add<JsonObject>()["text"] = fullPrompt;
    JsonObject gc = req["generationConfig"].to<JsonObject>();
    gc["temperature"] = 0.6;
    gc["maxOutputTokens"] = 2048;
    if (allowActions) {
        gc["responseMimeType"] = "application/json";
    }
    if (strstr(useModel, "lite") != nullptr) {
        gc["thinkingConfig"]["thinkingLevel"] = "minimal";
    }

    String payload;
    serializeJson(req, payload);

    WiFiClientSecure cli;
    cli.setInsecure();
    cli.setTimeout(20000);
    HTTPClient http;
    http.useHTTP10(true);
    http.setTimeout(20000);
    const String url = String("https://generativelanguage.googleapis.com/v1beta/models/") + useModel + ":generateContent";
    if (!http.begin(cli, url)) {
        strlcpy(errOut, "Gemini HTTPClient hatası", errSz);
        return false;
    }
    http.addHeader("x-goog-api-key", apiKey);
    http.addHeader("Content-Type", "application/json");
    const int code = http.POST(payload);
    httpCodeOut = code;
    if (code <= 0) {
        snprintf(errOut, errSz, "Gemini ağ hatası (%d)", code);
        http.end();
        return false;
    }
    String body = http.getString();
    http.end();
    if (code < 200 || code >= 300) {
        formatHttpErr(code, body.c_str(), errOut, errSz);
        return false;
    }

    JsonDocument rdoc;
    if (deserializeJson(rdoc, body)) {
        strlcpy(errOut, "Gemini JSON hatası", errSz);
        return false;
    }
    const char* rawTxt = rdoc["candidates"][0]["content"]["parts"][0]["text"] | "";
    extractJsonActionAndReply(String(rawTxt), nullptr, answerOut, actOut, allowActions);
    if (answerOut.length() == 0) {
        strlcpy(errOut, "Gemini boş yanıt döndü", errSz);
        return false;
    }
    return true;
}

bool geminiAskText(const char* apiKey, const char* model, const char* sysPrompt,
                   const String& userPrompt, bool allowActions,
                   String& answerOut, AiDeviceAction& actOut, char* errOut, size_t errSz) {
    const bool hasCustomModel = (model && model[0] != '\0');
    String useModel = hasCustomModel ? String(model) : g_discoveredGeminiChat;
    if (useModel.length() == 0) {
        String discChat, discTts;
        if (geminiDiscoverModels(apiKey, discChat, discTts)) {
            if (discChat.length() > 0) g_discoveredGeminiChat = discChat;
            if (discTts.length() > 0) g_discoveredGeminiTts = discTts;
        }
        useModel = g_discoveredGeminiChat.length() > 0 ? g_discoveredGeminiChat : String("gemini-flash-lite-latest");
    }

    int code = 0;
    if (geminiAskTextOnce(apiKey, useModel.c_str(), sysPrompt, userPrompt, allowActions, answerOut, actOut, code, errOut, errSz)) {
        if (!hasCustomModel) g_discoveredGeminiChat = useModel;
        return true;
    }
    if ((code == 404 || code == 429 || code >= 500 || code <= 0) && !hasCustomModel) {
        const String cands[] = {String("gemini-flash-lite-latest"), String("gemini-3.1-flash-lite"), String("gemini-3.5-flash-lite"), String("gemini-flash-latest")};
        for (const String& c : cands) {
            if (c == useModel || g_cancelReq) continue;
            if (code <= 0) vTaskDelay(pdMS_TO_TICKS(250));
            int cc = 0;
            if (geminiAskTextOnce(apiKey, c.c_str(), sysPrompt, userPrompt, allowActions, answerOut, actOut, cc, errOut, errSz)) {
                g_discoveredGeminiChat = c;
                return true;
            }
        }
    }
    return false;
}

bool geminiSpeak(const char* apiKey, const char* voice, const String& text, char* ttsErrOut, size_t ttsErrSz) {
    if (ttsErrOut && ttsErrSz) ttsErrOut[0] = '\0';
    String cleanText = sanitizeTtsText(text);
    if (cleanText.length() == 0) return false;

    if (g_discoveredGeminiTts.length() == 0) {
        String discChat, discTts;
        if (geminiDiscoverModels(apiKey, discChat, discTts)) {
            if (discChat.length() > 0 && g_discoveredGeminiChat.length() == 0) g_discoveredGeminiChat = discChat;
            if (discTts.length() > 0) g_discoveredGeminiTts = discTts;
        }
    }

    JsonDocument req;
    JsonArray contents = req["contents"].to<JsonArray>();
    JsonObject c0 = contents.add<JsonObject>();
    c0["role"] = "user";
    JsonArray parts = c0["parts"].to<JsonArray>();
    JsonObject p0 = parts.add<JsonObject>();
    p0["text"] = cleanText;
    JsonObject gc = req["generationConfig"].to<JsonObject>();
    JsonArray mods = gc["responseModalities"].to<JsonArray>();
    mods.add("AUDIO");
    JsonObject pvo = gc["speechConfig"]["voiceConfig"]["prebuiltVoiceConfig"].to<JsonObject>();
    pvo["voiceName"] = (voice && voice[0]) ? voice : "Kore";

    String payload;
    serializeJson(req, payload);

    // Build deduplicated ordered candidate list, prioritizing 2.5-flash-preview-tts
    // before 3.8-flash-tts (which frequently returns 429 on free tier) and tracking 429 cooldowns.
    struct TtsCooldown { char model[40]; uint32_t untilMs; };
    static TtsCooldown s_cd[6]{};
    auto isCoolingDown = [&](const String& m) -> bool {
        const uint32_t now = millis();
        for (int i = 0; i < 6; ++i) {
            if (s_cd[i].model[0] && m == s_cd[i].model && static_cast<int32_t>(s_cd[i].untilMs - now) > 0) {
                return true;
            }
        }
        return false;
    };
    auto markCooldown = [&](const String& m, uint32_t ms) {
        const uint32_t until = millis() + ms;
        for (int i = 0; i < 6; ++i) {
            if (s_cd[i].model[0] == '\0' || m == s_cd[i].model) {
                strlcpy(s_cd[i].model, m.c_str(), sizeof(s_cd[i].model));
                s_cd[i].untilMs = until;
                return;
            }
        }
        strlcpy(s_cd[0].model, m.c_str(), sizeof(s_cd[0].model));
        s_cd[0].untilMs = until;
    };

    const char* rawCands[6] = {
        "gemini-2.5-flash-preview-tts",
        "gemini-3.8-flash-lite-tts",
        "gemini-3.1-flash-tts-preview",
        g_discoveredGeminiTts.length() > 0 ? g_discoveredGeminiTts.c_str() : "",
        "gemini-3.8-flash-tts",
        "gemini-2.5-pro-preview-tts"
    };
    String cands[6];
    uint8_t candCnt = 0;
    for (int i = 0; i < 6; ++i) {
        if (!rawCands[i] || !rawCands[i][0]) continue;
        String m(rawCands[i]);
        bool dup = false;
        for (uint8_t k = 0; k < candCnt; ++k) {
            if (cands[k] == m) { dup = true; break; }
        }
        if (!dup && candCnt < 6) cands[candCnt++] = m;
    }

    for (uint8_t pass = 0; pass < 2 && !g_cancelReq; ++pass) {
        for (uint8_t ci = 0; ci < candCnt && !g_cancelReq; ++ci) {
            const String& activeTts = cands[ci];
            const bool cooling = isCoolingDown(activeTts);
            if (pass == 0 && cooling) continue;
            if (pass == 1 && !cooling) continue;

            WiFiClientSecure cli;
            cli.setInsecure();
            cli.setTimeout(25000);
            if (!cli.connect("generativelanguage.googleapis.com", 443)) {
                if (ttsErrOut && ttsErrSz) strlcpy(ttsErrOut, "TTS bağlantısı yok", ttsErrSz);
                continue;
            }

            String hdr;
            hdr.reserve(256);
            hdr += "POST /v1beta/models/";
            hdr += activeTts;
            hdr += ":generateContent HTTP/1.1\r\nHost: generativelanguage.googleapis.com\r\nx-goog-api-key: ";
            hdr += apiKey;
            hdr += "\r\nContent-Type: application/json\r\nContent-Length: ";
            hdr += String(static_cast<unsigned long>(payload.length()));
            hdr += "\r\nConnection: close\r\n\r\n";
            writeAll(cli, reinterpret_cast<const uint8_t*>(hdr.c_str()), hdr.length());
            writeAll(cli, reinterpret_cast<const uint8_t*>(payload.c_str()), payload.length());
            cli.flush();

            HttpStreamReader reader;
            int code = 0;
            if (!reader.begin(cli, code, 25000) || code < 200 || code >= 300) {
                if (ttsErrOut && ttsErrSz) {
                    snprintf(ttsErrOut, ttsErrSz, "TTS HTTP %d (%s)", code, activeTts.c_str());
                }
                if (code == 429) {
                    markCooldown(activeTts, 90000UL);
                } else if (code == 404) {
                    markCooldown(activeTts, 600000UL);
                }
                cli.stop();
                continue;
            }

            // Stream-scan JSON for "data":"<base64>" and decode L16 24kHz mono PCM on the fly.
            // Acquire I2S lazily on the first non-empty PCM flush so 0-byte replies don't pop the amp.
            enum ParseStage { FIND_KEY, FIND_COLON, FIND_QUOTE, IN_B64, DONE };
            ParseStage st = FIND_KEY;
            const char KEY[] = "\"data\"";
            uint8_t keyIdx = 0;

            char b4[4];
            uint8_t b4Len = 0;
            uint8_t pcmByteLo = 0;
            bool haveLoByte = false;
            int16_t pcmChunk[128];
            size_t pcmCount = 0;
            size_t totalPcmSamples = 0;
            int32_t pk = 0;
            bool i2sHeld = false;
            bool i2sFailed = false;

            auto flushPcm = [&]() {
                if (pcmCount > 0 && !i2sFailed) {
                    if (!i2sHeld) {
                        if (audioAcquireI2S(2500) && audioStartTxStream(24000)) {
                            i2sHeld = true;
                        } else {
                            if (i2sHeld) audioReleaseI2S();
                            i2sFailed = true;
                            pcmCount = 0;
                            return;
                        }
                    }
                    const uint8_t lv = static_cast<uint8_t>(constrain(static_cast<int>((pk * 100) / 20000), 0, 100));
                    g_aiAudioLevel = lv;
                    pk = 0;
                    audioWriteTxMono16(pcmChunk, pcmCount);
                    totalPcmSamples += pcmCount;
                    pcmCount = 0;
                }
            };

            auto pushDecodedByte = [&](uint8_t b) {
                if (!haveLoByte) {
                    pcmByteLo = b;
                    haveLoByte = true;
                } else {
                    const int16_t s = static_cast<int16_t>(static_cast<uint16_t>(pcmByteLo) | (static_cast<uint16_t>(b) << 8));
                    haveLoByte = false;
                    const int32_t a = (s < 0) ? -s : s;
                    if (a > pk) pk = a;
                    pcmChunk[pcmCount++] = s;
                    if (pcmCount >= 128) flushPcm();
                }
            };

            uint8_t rx[512];
            while (st != DONE && !g_cancelReq && !i2sFailed) {
                const int n = reader.read(rx, sizeof(rx), 20000);
                if (n <= 0) break;
                for (int i = 0; i < n && st != DONE && !i2sFailed; ++i) {
                    const char c = static_cast<char>(rx[i]);
                    if (st == FIND_KEY) {
                        if (c == KEY[keyIdx]) {
                            ++keyIdx;
                            if (keyIdx == 6) {
                                st = FIND_COLON;
                                keyIdx = 0;
                            }
                        } else {
                            keyIdx = (c == KEY[0]) ? 1 : 0;
                        }
                    } else if (st == FIND_COLON) {
                        if (c == ':') st = FIND_QUOTE;
                        else if (c != ' ' && c != '\t' && c != '\r' && c != '\n') st = FIND_KEY;
                    } else if (st == FIND_QUOTE) {
                        if (c == '"') st = IN_B64;
                        else if (c != ' ' && c != '\t' && c != '\r' && c != '\n') st = FIND_KEY;
                    } else if (st == IN_B64) {
                        if (c == '"') {
                            st = DONE;
                            break;
                        }
                        if (c == '=') {
                            b4[b4Len++] = c;
                        } else {
                            const int8_t v = b64Val(c);
                            if (v >= 0) {
                                b4[b4Len++] = c;
                            }
                        }
                        if (b4Len == 4) {
                            const int8_t v0 = b64Val(b4[0]);
                            const int8_t v1 = b64Val(b4[1]);
                            const int8_t v2 = (b4[2] == '=') ? 0 : b64Val(b4[2]);
                            const int8_t v3 = (b4[3] == '=') ? 0 : b64Val(b4[3]);
                            if (v0 >= 0 && v1 >= 0) {
                                pushDecodedByte(static_cast<uint8_t>((v0 << 2) | (v1 >> 4)));
                                if (b4[2] != '=' && v2 >= 0) {
                                    pushDecodedByte(static_cast<uint8_t>(((v1 & 0x0F) << 4) | (v2 >> 2)));
                                    if (b4[3] != '=' && v3 >= 0) {
                                        pushDecodedByte(static_cast<uint8_t>(((v2 & 0x03) << 6) | v3));
                                    }
                                }
                            }
                            b4Len = 0;
                        }
                    }
                }
            }

            flushPcm();
            if (i2sHeld) {
                audioStopTxStream();
                audioReleaseI2S();
            }
            cli.stop();

            if (totalPcmSamples >= 400U) {
                g_discoveredGeminiTts = activeTts;
                if (ttsErrOut && ttsErrSz) ttsErrOut[0] = '\0';
                return true;
            }
            if (ttsErrOut && ttsErrSz) {
                snprintf(ttsErrOut, ttsErrSz, "TTS boş ses (%s)", activeTts.c_str());
            }
        }
    }

    // All Gemini TTS candidates exhausted / 429 / empty -> zero-quota Turkish MP3 TTS fallback
    if (!g_cancelReq && googleTranslateSpeakTr(cleanText)) {
        if (ttsErrOut && ttsErrSz) ttsErrOut[0] = '\0';
        return true;
    }
    return false;
}

void copyCfgSnapshot(uint8_t& prov, char* apiKey, size_t kSz, char* model, size_t mSz,
                     char* voice, size_t vSz, char* sysPrompt, size_t sSz, bool& ttsEn) {
    ensureMuxes();
    if (xSemaphoreTake(g_aiCfgMux, pdMS_TO_TICKS(50))) {
        prov = g_cfgProvider;
        strlcpy(apiKey, g_cfgApiKey, kSz);
        strlcpy(model, g_cfgModel, mSz);
        strlcpy(voice, g_cfgVoice, vSz);
        strlcpy(sysPrompt, g_cfgSystem, sSz);
        ttsEn = g_cfgTtsEnabled;
        xSemaphoreGive(g_aiCfgMux);
    }
}

void processAudioBufferAndReply(const uint8_t* audio, size_t audioLen, const char* mimeType) {
    uint8_t prov = 0;
    char apiKey[200]{}, model[48]{}, voice[24]{}, sysPrompt[160]{};
    bool ttsEn = true;
    copyCfgSnapshot(prov, apiKey, sizeof(apiKey), model, sizeof(model), voice, sizeof(voice), sysPrompt, sizeof(sysPrompt), ttsEn);

    if (apiKey[0] == '\0') {
        setAiStatus(AiStatus::ERROR, "Web UI'dan API Anahtarı girin");
        return;
    }
    if (WiFi.status() != WL_CONNECTED) {
        setAiStatus(AiStatus::ERROR, "Wi-Fi bağlı değil");
        return;
    }

    NetPauseGuard netGuard;
    char errMsg[128]{};
    String question;
    String answer;
    AiDeviceAction act{};
    bool ok = false;

    if (prov == 0) {
        setAiStatus(AiStatus::THINKING, "Ses yazıya çevriliyor...");
        if (openAiWhisper(apiKey, audio, audioLen, mimeType, question, errMsg, sizeof(errMsg))) {
            setAiStatus(AiStatus::THINKING, "Yanıt hazırlanıyor...", question.c_str(), nullptr);
            ok = openAiChat(apiKey, model, sysPrompt, question, answer, act, errMsg, sizeof(errMsg), true);
        }
    } else {
        setAiStatus(AiStatus::THINKING, "Gemini dinliyor & düşünüyor...");
        ok = geminiAskAudio(apiKey, model, sysPrompt, audio, audioLen, mimeType, question, answer, act, errMsg, sizeof(errMsg));
    }

    if (!ok) {
        setAiStatus(AiStatus::ERROR, errMsg[0] ? errMsg : "API hatası");
        return;
    }

    pushHistory(question.c_str(), answer.c_str());

    const bool skipTtsForBriefing = (act.valid && strcasecmp(act.cmd, "briefing") == 0);
    char ttsWarn[64]{};
    if (ttsEn && !g_cancelReq && !skipTtsForBriefing) {
        setAiStatus(AiStatus::SPEAKING, "Sesli yanıtlanıyor...", question.c_str(), answer.c_str());
        if (prov == 0) {
            openAiSpeak(apiKey, voice, answer);
        } else {
            geminiSpeak(apiKey, voice, answer, ttsWarn, sizeof(ttsWarn));
        }
    }

    setAiStatus(AiStatus::IDLE,
                ttsWarn[0] ? ttsWarn : "Hazır • Basılı Tut & Konuş",
                question.c_str(), answer.c_str());
    if (act.valid) queueDeviceAction(act);
}

void runAiConversation() {
    uint8_t prov = 0;
    char apiKey[200]{}, model[48]{}, voice[24]{}, sysPrompt[160]{};
    bool ttsEn = true;
    copyCfgSnapshot(prov, apiKey, sizeof(apiKey), model, sizeof(model), voice, sizeof(voice), sysPrompt, sizeof(sysPrompt), ttsEn);

    if (apiKey[0] == '\0') {
        setAiStatus(AiStatus::ERROR, "Web UI'dan API Anahtarı girin");
        return;
    }
    if (WiFi.status() != WL_CONNECTED) {
        setAiStatus(AiStatus::ERROR, "Wi-Fi bağlı değil");
        return;
    }

    size_t wavLen = 0;
    uint32_t durMs = 0;
    setAiStatus(AiStatus::RECORDING, "Dinleniyor... (konuşun)");
    uint8_t* wav = recordPttWav(wavLen, durMs);
    if (!wav) return;

    processAudioBufferAndReply(wav, wavLen, "audio/wav");
    free(wav);
}

void runUploadedAudioJob() {
    uint8_t* buf = nullptr;
    size_t len = 0;
    char mime[32]{};
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(50))) {
        buf = g_uploadAudioBuf;
        len = g_uploadAudioLen;
        strlcpy(mime, g_uploadAudioMime, sizeof(mime));
        g_uploadAudioBuf = nullptr;
        g_uploadAudioLen = 0;
        xSemaphoreGive(g_aiStateMux);
    }
    if (buf && len > 0) {
        processAudioBufferAndReply(buf, len, mime);
    }
    if (buf) free(buf);
    markJobCompleted(AiJobKind::UPLOADED_AUDIO);
}

void runTextAskJob() {
    String qText;
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(50))) {
        qText = g_pendingTextPrompt;
        g_pendingTextPrompt = "";
        xSemaphoreGive(g_aiStateMux);
    }
    qText.trim();
    if (qText.length() == 0) {
        markJobCompleted(AiJobKind::TEXT_ASK);
        return;
    }

    uint8_t prov = 0;
    char apiKey[200]{}, model[48]{}, voice[24]{}, sysPrompt[160]{};
    bool ttsEn = true;
    copyCfgSnapshot(prov, apiKey, sizeof(apiKey), model, sizeof(model), voice, sizeof(voice), sysPrompt, sizeof(sysPrompt), ttsEn);

    if (apiKey[0] == '\0') {
        setAiStatus(AiStatus::ERROR, "Web UI'dan API Anahtarı girin", qText.c_str(), "");
        markJobCompleted(AiJobKind::TEXT_ASK);
        return;
    }
    if (WiFi.status() != WL_CONNECTED) {
        setAiStatus(AiStatus::ERROR, "Wi-Fi bağlı değil", qText.c_str(), "");
        markJobCompleted(AiJobKind::TEXT_ASK);
        return;
    }

    setAiStatus(AiStatus::THINKING, "Yanıt hazırlanıyor...", qText.c_str(), "");
    NetPauseGuard netGuard;
    char errMsg[128]{};
    String answer;
    AiDeviceAction act{};
    const bool ok = (prov == 0)
                        ? openAiChat(apiKey, model, sysPrompt, qText, answer, act, errMsg, sizeof(errMsg), true)
                        : geminiAskText(apiKey, model, sysPrompt, qText, true, answer, act, errMsg, sizeof(errMsg));
    if (!ok) {
        setAiStatus(AiStatus::ERROR, errMsg[0] ? errMsg : "API hatası", qText.c_str(), "");
        markJobCompleted(AiJobKind::TEXT_ASK);
        return;
    }

    pushHistory(qText.c_str(), answer.c_str());
    const bool skipTtsForBriefing = (act.valid && strcasecmp(act.cmd, "briefing") == 0);
    char ttsWarn[64]{};
    if (ttsEn && !g_cancelReq && !skipTtsForBriefing) {
        setAiStatus(AiStatus::SPEAKING, "Sesli yanıtlanıyor...", qText.c_str(), answer.c_str());
        if (prov == 0) openAiSpeak(apiKey, voice, answer);
        else geminiSpeak(apiKey, voice, answer, ttsWarn, sizeof(ttsWarn));
    }
    setAiStatus(AiStatus::IDLE,
                ttsWarn[0] ? ttsWarn : "Hazır • Basılı Tut & Konuş",
                qText.c_str(), answer.c_str());
    if (act.valid) queueDeviceAction(act);
    markJobCompleted(AiJobKind::TEXT_ASK);
}

void runBriefingJob() {
    String prompt, fallback;
    uint8_t speakVol = 70;
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(50))) {
        prompt = g_pendingBriefPrompt;
        fallback = g_pendingBriefFallback;
        speakVol = g_pendingBriefVol;
        g_pendingBriefPrompt = "";
        g_pendingBriefFallback = "";
        xSemaphoreGive(g_aiStateMux);
    }

    uint8_t prov = 0;
    char apiKey[200]{}, model[48]{}, voice[24]{}, sysPrompt[160]{};
    bool ttsEn = true;
    copyCfgSnapshot(prov, apiKey, sizeof(apiKey), model, sizeof(model), voice, sizeof(voice), sysPrompt, sizeof(sysPrompt), ttsEn);

    const uint8_t savedVol = audioGetVolumePct();
    NetPauseGuard netGuard;
    radioStop();
    delay(120);
    radioSetVolume(speakVol);
    audioPlayHourlyChime();

    String msg = fallback;
    if (apiKey[0] != '\0' && WiFi.status() == WL_CONNECTED && prompt.length() > 0 && !g_cancelReq) {
        setAiStatus(AiStatus::THINKING, "Günlük brifing hazırlanıyor...", "Günaydın • Günlük Brifing", "");
        char errMsg[128]{};
        String aiAns;
        AiDeviceAction dummyAct{};
        const bool ok = (prov == 0)
                            ? openAiChat(apiKey, model, "Kısa, enerjik ve samimi bir Türkçe sabah/karşılama brifingi ver (4-5 cümle).", prompt, aiAns, dummyAct, errMsg, sizeof(errMsg), false)
                            : geminiAskText(apiKey, model, "Kısa, enerjik ve samimi bir Türkçe sabah/karşılama brifingi ver (4-5 cümle).", prompt, false, aiAns, dummyAct, errMsg, sizeof(errMsg));
        if (ok && aiAns.length() > 0) {
            msg = aiAns;
        }
    }

    char ttsWarn[64]{};
    if (WiFi.status() == WL_CONNECTED && msg.length() > 0 && !g_cancelReq) {
        setAiStatus(AiStatus::SPEAKING, "Günlük brifing okunuyor...", "Günlük Brifing", msg.c_str());
        if (prov == 0 && apiKey[0] != '\0') {
            if (!openAiSpeak(apiKey, voice, msg)) strlcpy(ttsWarn, "TTS ses oluşturulamadı", sizeof(ttsWarn));
        } else if (apiKey[0] != '\0') {
            geminiSpeak(apiKey, voice, msg, ttsWarn, sizeof(ttsWarn));
        } else if (!googleTranslateSpeakTr(msg)) {
            strlcpy(ttsWarn, "TTS ses oluşturulamadı", sizeof(ttsWarn));
        }
    }
    radioSetVolume(savedVol);

    setAiStatus(AiStatus::IDLE, ttsWarn[0] ? ttsWarn : "Hazır • Basılı Tut & Konuş", "Günlük Brifing", msg.c_str());
    markJobCompleted(AiJobKind::BRIEFING);
}

void runHourlyJob() {
    uint8_t hour = 0;
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(50))) {
        hour = g_pendingHourlyHour;
        xSemaphoreGive(g_aiStateMux);
    }

    uint8_t prov = 0;
    char apiKey[200]{}, model[48]{}, voice[24]{}, sysPrompt[160]{};
    bool ttsEn = true;
    copyCfgSnapshot(prov, apiKey, sizeof(apiKey), model, sizeof(model), voice, sizeof(voice), sysPrompt, sizeof(sysPrompt), ttsEn);

    radioStop();
    delay(120);
    audioPlayHourlyChime();

    if (WiFi.status() == WL_CONNECTED && !g_cancelReq) {
        NetPauseGuard netGuard;
        char spoken[48];
        if (hour == 0) strlcpy(spoken, "Saat gece yarısı.", sizeof(spoken));
        else snprintf(spoken, sizeof(spoken), "Saat %u.", static_cast<unsigned>(hour));
        char ttsWarn[64]{};
        if (prov == 0 && apiKey[0] != '\0') openAiSpeak(apiKey, voice, String(spoken));
        else if (apiKey[0] != '\0') geminiSpeak(apiKey, voice, String(spoken), ttsWarn, sizeof(ttsWarn));
        else googleTranslateSpeakTr(String(spoken));
    }
    markJobCompleted(AiJobKind::HOURLY);
}

void aiTask(void* param) {
    (void)param;
    for (;;) {
        if (g_cmdStartRec) {
            g_cmdStartRec = false;
            g_cancelReq = false;
            runAiConversation();
            g_recActive = false;
            markJobCompleted(AiJobKind::PTT_VOICE);
        } else if (g_cmdUploadAudio) {
            g_cmdUploadAudio = false;
            g_cancelReq = false;
            runUploadedAudioJob();
        } else if (g_cmdTextAsk) {
            g_cmdTextAsk = false;
            g_cancelReq = false;
            runTextAskJob();
        } else if (g_cmdBriefing) {
            g_cmdBriefing = false;
            g_cancelReq = false;
            runBriefingJob();
        } else if (g_cmdHourly) {
            g_cmdHourly = false;
            g_cancelReq = false;
            runHourlyJob();
        }
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

} // namespace

void aiInit(const DeviceConfig& cfg) {
    ensureMuxes();
    aiUpdateConfig(cfg);
    aiUpdateContext(cfg);
    setAiStatus(AiStatus::IDLE, cfg.aiApiKey[0] ? "Hazır • Basılı Tut & Konuş" : "Web UI'dan API Key girin", "", "");
}

void aiUpdateContext(const DeviceConfig& cfg) {
    ensureMuxes();
    String st;
    for (uint8_t i = 0; i < cfg.radioStationCount && i < MAX_RADIO_STATIONS; ++i) {
        if (i > 0) st += ", ";
        st += String(static_cast<unsigned>(i));
        st += ":";
        st += cfg.radioStations[i].name;
    }
    if (xSemaphoreTake(g_aiCfgMux, pdMS_TO_TICKS(50))) {
        g_stationSummary = st;
        xSemaphoreGive(g_aiCfgMux);
    }
}

void aiUpdateConfig(const DeviceConfig& cfg) {
    ensureMuxes();
    if (xSemaphoreTake(g_aiCfgMux, pdMS_TO_TICKS(50))) {
        g_cfgProvider = cfg.aiProvider % 2;
        strlcpy(g_cfgApiKey, cfg.aiApiKey, sizeof(g_cfgApiKey));
        strlcpy(g_cfgModel, cfg.aiModel, sizeof(g_cfgModel));
        strlcpy(g_cfgVoice, cfg.aiVoice, sizeof(g_cfgVoice));
        strlcpy(g_cfgSystem, cfg.aiSystem, sizeof(g_cfgSystem));
        g_cfgTtsEnabled = cfg.aiTtsEnabled;
        g_discoveredGeminiChat = "";
        g_discoveredGeminiTts = "";
        xSemaphoreGive(g_aiCfgMux);
    }
    aiUpdateContext(cfg);
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(50))) {
        g_aiState.hasApiKey = (cfg.aiApiKey[0] != '\0');
        g_aiState.provider = cfg.aiProvider % 2;
        if (g_aiState.status == AiStatus::IDLE) {
            strlcpy(g_aiState.statusMsg,
                    g_aiState.hasApiKey ? "Hazır • Basılı Tut & Konuş" : "Web UI'dan API Key girin",
                    sizeof(g_aiState.statusMsg));
        }
        g_aiState.updatedAtMs = millis();
        xSemaphoreGive(g_aiStateMux);
    }
}

void aiStartTask() {
    xTaskCreatePinnedToCore(aiTask, "aiTask", 12288, nullptr, 2, nullptr, 0);
}

void aiStartRecording() {
    if (g_recActive || g_cmdStartRec || g_cmdTextAsk || g_cmdBriefing ||
        aiGetStatus() == AiStatus::THINKING || aiGetStatus() == AiStatus::SPEAKING) {
        return;
    }
    g_cancelReq = false;
    g_sendOnStop = true;
    g_recActive = true;
    g_cmdStartRec = true;
}

void aiStopRecording(bool sendToApi) {
    g_sendOnStop = sendToApi;
    g_recActive = false;
}

void aiCancel() {
    g_cancelReq = true;
    g_sendOnStop = false;
    g_recActive = false;
    g_cmdStartRec = false;
    g_cmdUploadAudio = false;
    g_cmdTextAsk = false;
    g_cmdBriefing = false;
    g_cmdHourly = false;
}

bool aiAskAudioBuffer(uint8_t* audioBuf, size_t audioLen, const char* mimeType) {
    if (!audioBuf || audioLen == 0) return false;
    if (g_recActive || g_cmdStartRec || g_cmdUploadAudio || g_cmdTextAsk || g_cmdBriefing ||
        !aiCanAcceptJob()) {
        return false;
    }
    ensureMuxes();
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(50))) {
        if (g_uploadAudioBuf) {
            free(g_uploadAudioBuf);
            g_uploadAudioBuf = nullptr;
        }
        g_uploadAudioBuf = audioBuf;
        g_uploadAudioLen = audioLen;
        strlcpy(g_uploadAudioMime, (mimeType && mimeType[0]) ? mimeType : "audio/wav", sizeof(g_uploadAudioMime));
        xSemaphoreGive(g_aiStateMux);
    } else {
        return false;
    }
    g_cancelReq = false;
    g_cmdUploadAudio = true;
    return true;
}

bool aiAskText(const char* text) {
    if (!text || !text[0]) return false;
    if (g_recActive || g_cmdStartRec || g_cmdUploadAudio || g_cmdTextAsk || g_cmdBriefing ||
        !aiCanAcceptJob()) {
        return false;
    }
    ensureMuxes();
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(50))) {
        g_pendingTextPrompt = String(text);
        xSemaphoreGive(g_aiStateMux);
    }
    g_cancelReq = false;
    g_cmdTextAsk = true;
    return true;
}

bool aiTriggerBriefing(const char* briefingPrompt, const char* fallbackText, uint8_t speakVolumePct) {
    if (g_recActive || g_cmdBriefing || !aiCanAcceptJob()) {
        return false;
    }
    ensureMuxes();
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(50))) {
        g_pendingBriefPrompt = briefingPrompt ? String(briefingPrompt) : String("");
        g_pendingBriefFallback = fallbackText ? String(fallbackText) : String("Günaydın!");
        g_pendingBriefVol = constrain(speakVolumePct, 10, 100);
        xSemaphoreGive(g_aiStateMux);
    }
    g_cancelReq = false;
    g_cmdBriefing = true;
    return true;
}

bool aiTriggerHourly(uint8_t hour, uint8_t minute) {
    if (g_recActive || g_cmdStartRec || g_cmdTextAsk || g_cmdBriefing || g_cmdHourly ||
        !aiCanAcceptJob()) {
        return false;
    }
    ensureMuxes();
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(50))) {
        g_pendingHourlyHour = hour % 24;
        g_pendingHourlyMin = minute % 60;
        xSemaphoreGive(g_aiStateMux);
    }
    g_cancelReq = false;
    g_cmdHourly = true;
    return true;
}

bool aiPollDeviceAction(AiDeviceAction& out) {
    out = AiDeviceAction{};
    ensureMuxes();
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(20))) {
        if (g_pendingAction.valid) {
            out = g_pendingAction;
            g_pendingAction = AiDeviceAction{};
        }
        xSemaphoreGive(g_aiStateMux);
    }
    return out.valid;
}

AiJobKind aiGetLastCompletedJob(uint32_t& completedAtMsOut) {
    ensureMuxes();
    AiJobKind k = AiJobKind::NONE;
    completedAtMsOut = 0;
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(20))) {
        k = g_lastJob;
        completedAtMsOut = g_lastJobDoneMs;
        xSemaphoreGive(g_aiStateMux);
    }
    return k;
}

bool aiCopyState(AiState& out) {
    ensureMuxes();
    if (xSemaphoreTake(g_aiStateMux, pdMS_TO_TICKS(30))) {
        out = g_aiState;
        xSemaphoreGive(g_aiStateMux);
        return true;
    }
    return false;
}

AiStatus aiGetStatus() {
    return g_aiState.status;
}

uint8_t aiGetAudioLevel() {
    return g_aiAudioLevel;
}

bool aiRunSelfTest(String& reportJsonOut,
                   const char* overrideModel,
                   uint32_t timeoutMs,
                   const char* thinkingLevel,
                   bool testTts) {
    uint8_t prov = 0;
    char apiKey[200]{};
    char model[48]{};
    char voice[24]{};
    if (xSemaphoreTake(g_aiCfgMux, pdMS_TO_TICKS(50))) {
        prov = g_cfgProvider;
        strlcpy(apiKey, g_cfgApiKey, sizeof(apiKey));
        strlcpy(model, g_cfgModel, sizeof(model));
        strlcpy(voice, g_cfgVoice, sizeof(voice));
        xSemaphoreGive(g_aiCfgMux);
    }

    JsonDocument doc;
    doc["provider"] = prov;
    doc["hasKey"] = (apiKey[0] != '\0');
    if (apiKey[0] == '\0') {
        doc["ok"] = false;
        doc["error"] = "API key not set";
        serializeJson(doc, reportJsonOut);
        return false;
    }

    if (prov == 0) {
        String ans;
        char err[128]{};
        AiDeviceAction dummyAct{};
        const bool ok = openAiChat(apiKey, model, "Sadece OK yaz.", String("Merhaba"), ans, dummyAct, err, sizeof(err), false);
        doc["ok"] = ok;
        doc["chatModel"] = model[0] ? model : "gpt-4o-mini";
        doc["pingReply"] = ans;
        doc["error"] = err;
        serializeJson(doc, reportJsonOut);
        return ok;
    }

    const bool hasOverride = (overrideModel && overrideModel[0] != '\0');
    const bool hasCustomModel = hasOverride || (model[0] != '\0');

    String discChat, discTts, allModels;
    char discErr[128]{};
    if (!hasOverride || testTts) {
        geminiDiscoverModels(apiKey, discChat, discTts, &allModels, discErr, sizeof(discErr));
        if (discChat.length() > 0 && g_discoveredGeminiChat.length() == 0) g_discoveredGeminiChat = discChat;
        if (discTts.length() > 0) g_discoveredGeminiTts = discTts;
    }

    String useModel = hasOverride ? String(overrideModel)
                    : (model[0] != '\0' ? String(model)
                    : (discChat.length() > 0 ? discChat : String("gemini-flash-lite-latest")));

    JsonDocument reqDoc;
    JsonArray reqContents = reqDoc["contents"].to<JsonArray>();
    JsonObject rc0 = reqContents.add<JsonObject>();
    rc0["role"] = "user";
    JsonArray rp = rc0["parts"].to<JsonArray>();
    rp.add<JsonObject>()["text"] = "Sadece OK yaz.";
    JsonObject rgc = reqDoc["generationConfig"].to<JsonObject>();
    rgc["maxOutputTokens"] = 256;
    if (thinkingLevel && thinkingLevel[0] != '\0' && strcmp(thinkingLevel, "none") != 0) {
        rgc["thinkingConfig"]["thinkingLevel"] = thinkingLevel;
    }
    String payload;
    serializeJson(reqDoc, payload);

    int pingCode = 0;
    String pingReply;
    String finishReason;
    char pingErr[128]{};
    if (discErr[0]) strlcpy(pingErr, discErr, sizeof(pingErr));
    String rawErrBody;
    String httpErrStr;
    JsonArray tries = doc["tries"].to<JsonArray>();
    const uint32_t t0 = millis();

    auto tryPing = [&](const String& mdl) -> int {
        const uint32_t m0 = millis();
        WiFiClientSecure cli;
        cli.setInsecure();
        cli.setTimeout(timeoutMs);
        HTTPClient http;
        http.useHTTP10(true);
        http.setTimeout(timeoutMs);
        const String url = "https://generativelanguage.googleapis.com/v1beta/models/" + mdl + ":generateContent";
        String mReply, mFinish, mRawErr;
        char mErr[128]{};
        int code = -100;
        if (!http.begin(cli, url)) {
            strlcpy(mErr, "HTTPClient begin failed", sizeof(mErr));
        } else {
            http.addHeader("x-goog-api-key", apiKey);
            http.addHeader("Content-Type", "application/json");
            code = http.POST(payload);
            if (code > 0) {
                String body = http.getString();
                if (code >= 200 && code < 300) {
                    JsonDocument rdoc;
                    if (!deserializeJson(rdoc, body)) {
                        mReply = String(rdoc["candidates"][0]["content"]["parts"][0]["text"] | "");
                        mReply.trim();
                        mFinish = String(rdoc["candidates"][0]["finishReason"] | "");
                    }
                    if (mReply.length() == 0) {
                        mRawErr = body.substring(0, 512);
                    }
                } else {
                    mRawErr = body.substring(0, 512);
                    formatHttpErr(code, body.c_str(), mErr, sizeof(mErr));
                }
            } else {
                httpErrStr = http.errorToString(code);
                snprintf(mErr, sizeof(mErr), "HTTPClient err %d: %s", code, httpErrStr.c_str());
            }
            http.end();
        }
        const uint32_t elapsed = millis() - m0;
        JsonObject tObj = tries.add<JsonObject>();
        tObj["model"] = mdl;
        tObj["http"] = code;
        tObj["ms"] = elapsed;
        tObj["reply"] = mReply;
        if (mFinish.length() > 0) tObj["finishReason"] = mFinish;
        if (mErr[0]) tObj["err"] = mErr;

        pingReply = mReply;
        finishReason = mFinish;
        strlcpy(pingErr, mErr, sizeof(pingErr));
        if (mRawErr.length() > 0) rawErrBody = mRawErr;
        return code;
    };

    if (hasOverride) {
        pingCode = tryPing(useModel);
    } else {
        const String candidates[] = {
            useModel,
            String("gemini-flash-lite-latest"),
            String("gemini-3.1-flash-lite"),
            String("gemini-3.5-flash-lite"),
            String("gemini-3.8-flash"),
        };
        String attempted[5];
        uint8_t attCount = 0;
        for (const String& cand : candidates) {
            if (cand.length() == 0) continue;
            bool dup = false;
            for (uint8_t i = 0; i < attCount; ++i) {
                if (attempted[i] == cand) { dup = true; break; }
            }
            if (dup) continue;
            if (attCount < 5) attempted[attCount++] = cand;

            const int code = tryPing(cand);
            pingCode = code;
            useModel = cand;
            if (code >= 200 && code < 300) {
                if (!hasCustomModel) g_discoveredGeminiChat = cand;
                pingErr[0] = '\0';
                httpErrStr = "";
                if (pingReply.length() > 0) rawErrBody = "";
                break;
            }
            if (hasCustomModel) break;
        }
    }
    const uint32_t pingMs = millis() - t0;

    const bool chatOk = (pingCode >= 200 && pingCode < 300);
    doc["ok"] = chatOk;
    doc["chatModel"] = useModel;
    doc["thinkingLevel"] = thinkingLevel ? thinkingLevel : "none";
    doc["timeoutMs"] = timeoutMs;
    doc["pingHttp"] = pingCode;
    doc["pingMs"] = pingMs;
    doc["pingReply"] = pingReply;
    if (finishReason.length() > 0) doc["finishReason"] = finishReason;
    doc["error"] = pingErr;
    if (httpErrStr.length() > 0) doc["httpErr"] = httpErrStr;
    if (rawErrBody.length() > 0) doc["rawErr"] = rawErrBody;

    String activeTts = discTts.length() > 0 ? discTts : String("gemini-2.5-flash-preview-tts");
    doc["ttsModel"] = activeTts;

    if (testTts) {
        JsonDocument treq;
        JsonArray tc = treq["contents"].to<JsonArray>();
        JsonObject tc0 = tc.add<JsonObject>();
        tc0["role"] = "user";
        tc0["parts"].to<JsonArray>().add<JsonObject>()["text"] = "Merhaba";
        JsonObject tgc = treq["generationConfig"].to<JsonObject>();
        tgc["responseModalities"].to<JsonArray>().add("AUDIO");
        tgc["speechConfig"]["voiceConfig"]["prebuiltVoiceConfig"]["voiceName"] =
            (voice[0] != '\0') ? voice : "Kore";
        String tPayload;
        serializeJson(treq, tPayload);

        auto probeTts = [&](const String& tModel, int& codeOut, uint32_t& msOut, size_t& bytesOut, String& errOutStr) {
            const uint32_t ts0 = millis();
            codeOut = 0;
            bytesOut = 0;
            errOutStr = "";
            WiFiClientSecure cli;
            cli.setInsecure();
            cli.setTimeout(timeoutMs);
            if (!cli.connect("generativelanguage.googleapis.com", 443)) {
                errOutStr = "TTS TLS connect failed";
                msOut = millis() - ts0;
                return;
            }
            String hdr;
            hdr.reserve(256);
            hdr += "POST /v1beta/models/";
            hdr += tModel;
            hdr += ":generateContent HTTP/1.1\r\nHost: generativelanguage.googleapis.com\r\nx-goog-api-key: ";
            hdr += apiKey;
            hdr += "\r\nContent-Type: application/json\r\nContent-Length: ";
            hdr += String(static_cast<unsigned long>(tPayload.length()));
            hdr += "\r\nConnection: close\r\n\r\n";
            writeAll(cli, reinterpret_cast<const uint8_t*>(hdr.c_str()), hdr.length());
            writeAll(cli, reinterpret_cast<const uint8_t*>(tPayload.c_str()), tPayload.length());
            cli.flush();

            HttpStreamReader reader;
            if (!reader.begin(cli, codeOut, timeoutMs)) {
                errOutStr = "TTS read timeout";
                cli.stop();
                msOut = millis() - ts0;
                return;
            }
            if (codeOut >= 200 && codeOut < 300) {
                uint8_t sink[512];
                while (true) {
                    const int n = reader.read(sink, sizeof(sink), timeoutMs);
                    if (n <= 0) break;
                    bytesOut += static_cast<size_t>(n);
                }
            } else {
                errOutStr = reader.readAllString(512);
            }
            cli.stop();
            msOut = millis() - ts0;
        };

        int ttsHttp = 0;
        uint32_t ttsMs = 0;
        size_t ttsBytes = 0;
        String ttsErrStr;
        probeTts(activeTts, ttsHttp, ttsMs, ttsBytes, ttsErrStr);
        if ((ttsHttp == 404 || ttsHttp == 400 || ttsHttp == 0) && activeTts != "gemini-2.5-flash-preview-tts") {
            const String fbTts = "gemini-2.5-flash-preview-tts";
            int fbHttp = 0;
            uint32_t fbMs = 0;
            size_t fbBytes = 0;
            String fbErr;
            probeTts(fbTts, fbHttp, fbMs, fbBytes, fbErr);
            if (fbHttp >= 200 && fbHttp < 300) {
                activeTts = fbTts;
                g_discoveredGeminiTts = fbTts;
                ttsHttp = fbHttp;
                ttsMs = fbMs;
                ttsBytes = fbBytes;
                ttsErrStr = "";
            } else {
                ttsErrStr += " | fb: " + fbErr;
            }
        }
        doc["ttsModel"] = activeTts;
        doc["ttsHttp"] = ttsHttp;
        doc["ttsMs"] = ttsMs;
        doc["ttsBytes"] = static_cast<unsigned long>(ttsBytes);
        if (ttsErrStr.length() > 0) doc["ttsErr"] = ttsErrStr;
    }

    if (allModels.length() > 0) doc["models"] = allModels;
    serializeJson(doc, reportJsonOut);
    return chatOk;
}

#else

void aiInit(const DeviceConfig&) {}
void aiUpdateConfig(const DeviceConfig&) {}
void aiUpdateContext(const DeviceConfig&) {}
void aiStartTask() {}
void aiStartRecording() {}
void aiStopRecording(bool) {}
void aiCancel() {}
bool aiAskText(const char*) { return false; }
bool aiAskAudioBuffer(uint8_t*, size_t, const char*) { return false; }
bool aiTriggerBriefing(const char*, const char*, uint8_t) { return false; }
bool aiTriggerHourly(uint8_t, uint8_t) { return false; }
bool aiPollDeviceAction(AiDeviceAction& out) {
    out = AiDeviceAction{};
    return false;
}
AiJobKind aiGetLastCompletedJob(uint32_t& completedAtMsOut) {
    completedAtMsOut = 0;
    return AiJobKind::NONE;
}
bool aiCopyState(AiState& out) {
    memset(&out, 0, sizeof(out));
    return false;
}
AiStatus aiGetStatus() { return AiStatus::IDLE; }
uint8_t aiGetAudioLevel() { return 0; }
bool aiRunSelfTest(String& reportJsonOut, const char*, uint32_t, const char*, bool) {
    reportJsonOut = "{\"ok\":false,\"error\":\"unsupported\"}";
    return false;
}

#endif
