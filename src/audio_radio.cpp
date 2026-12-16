#include "audio_radio.h"
#include "config.h"
#ifdef ESP32_A1S_AUDIOKIT
#include "a1s_codec.h"
#endif
#include <Arduino.h>
#ifdef CYD_2432S028R
#include <driver/dac_continuous.h>
#else
#include <ESP_I2S.h>
#endif
#ifdef ESP32_A1S_AUDIOKIT
#include <FS.h>
#include <SD_MMC.h>
#endif
#include <MP3DecoderHelix.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <math.h>
#include <string.h>

namespace {
#ifdef CYD_2432S028R
dac_continuous_handle_t g_dac = nullptr;
#else
I2SClass g_i2s;
#endif
bool g_i2sRunning = false;
uint32_t g_i2sRate = 0;
bool g_ampEnabled = false;

SemaphoreHandle_t g_i2sMux = nullptr;
SemaphoreHandle_t g_stateMux = nullptr;
SemaphoreHandle_t g_stationMux = nullptr;
SemaphoreHandle_t g_sdMux = nullptr;

RadioStation g_stations[MAX_RADIO_STATIONS]{};
uint8_t g_stationCount = 0;
uint8_t g_targetIdx = 0;
volatile uint8_t g_volPct = 70;

volatile uint8_t g_sourceMode = static_cast<uint8_t>(AudioSourceMode::RADIO);
volatile bool g_cmdPlay = false;
volatile bool g_cmdPlaySd = false;
volatile bool g_cmdStop = false;
volatile bool g_stopReq = false;
volatile bool g_pauseReq = false;
volatile bool g_playing = false;

constexpr uint16_t MAX_SD_TRACKS = 128;
struct SdTrackEntry {
    char path[128];
    char title[64];
};
SdTrackEntry* g_sdTracks = nullptr;
uint16_t g_sdCount = 0;
uint16_t g_sdTargetIdx = 0;
bool g_sdMounted = false;
bool g_sdPaused = false;
bool g_sdShuffle = false;
uint32_t g_sdResumePos = 0;
uint32_t g_sdElapsedBaseMs = 0;

RadioState g_radio{};
libhelix::MP3DecoderHelix* g_mp3 = nullptr;
uint32_t g_lastVuMs = 0;
uint64_t g_accSqL = 0;
uint64_t g_accSqR = 0;
uint32_t g_accCntL = 0;
uint32_t g_accCntR = 0;
float g_smoothVuL = 0.0f;
float g_smoothVuR = 0.0f;

void ensureMuxes() {
    if (!g_i2sMux) g_i2sMux = xSemaphoreCreateMutex();
    if (!g_stateMux) g_stateMux = xSemaphoreCreateMutex();
    if (!g_stationMux) g_stationMux = xSemaphoreCreateMutex();
    if (!g_sdMux) g_sdMux = xSemaphoreCreateMutex();
}

void writeI2sSilenceMs(uint32_t ms) {
#ifndef CYD_2432S028R
    if (!g_i2sRunning || ms == 0) return;
    const uint32_t rate = (g_i2sRate > 0) ? g_i2sRate : 44100UL;
    uint32_t rem = (rate * ms) / 1000UL;
    if (rem == 0) rem = 1;
    static const int16_t zeros[256]{};
    while (rem > 0) {
        const uint32_t n = min<uint32_t>(128U, rem);
        g_i2s.write(reinterpret_cast<const uint8_t*>(zeros), n * 4U);
        rem -= n;
    }
#else
    (void)ms;
#endif
}

void setAmpEnabled(bool en) {
#ifdef ESP_MUSE_PROTO
    digitalWrite(PIN_AMP_EN, en ? HIGH : LOW);
    g_ampEnabled = en;
#elif defined(ESP32_A1S_AUDIOKIT)
    a1sCodecSetAmp(en);
    g_ampEnabled = en;
#else
    (void)en;
#endif
}

void stopI2S() {
#ifdef CYD_2432S028R
    if (g_dac) {
        dac_continuous_disable(g_dac);
        dac_continuous_del_channels(g_dac);
        g_dac = nullptr;
    }
    g_i2sRunning = false;
    g_i2sRate = 0;
#else
    if (g_i2sRunning) {
#if defined(ESP_MUSE_PROTO) || defined(ESP32_A1S_AUDIOKIT)
        writeI2sSilenceMs(95);
        setAmpEnabled(false);
        writeI2sSilenceMs(20);
#endif
        g_i2s.end();
        g_i2sRunning = false;
        g_i2sRate = 0;
    }
#endif
}

bool startI2S(uint32_t rate) {
#ifdef CYD_2432S028R
    if (rate == 0) rate = 44100;
    if (rate < 8000) rate = 8000;
    if (rate > 48000) rate = 48000;
    if (g_i2sRunning) {
        if (g_i2sRate == rate) return true;
        stopI2S();
    }
    dac_continuous_config_t cfg = {};
    cfg.chan_mask = DAC_CHANNEL_MASK_CH1; // GPIO 26 (CYD speaker amp)
    cfg.desc_num = 8;
    cfg.buf_size = 1024;
    cfg.freq_hz = rate;
    cfg.offset = 0;
    cfg.clk_src = DAC_DIGI_CLK_SRC_DEFAULT;
    cfg.chan_mode = DAC_CHANNEL_MODE_SIMUL;
    if (dac_continuous_new_channels(&cfg, &g_dac) != ESP_OK) {
        g_dac = nullptr;
        return false;
    }
    if (dac_continuous_enable(g_dac) != ESP_OK) {
        dac_continuous_del_channels(g_dac);
        g_dac = nullptr;
        return false;
    }
    g_i2sRunning = true;
    g_i2sRate = rate;
    return true;
#else
    if (rate < 8000 || rate > 96000) rate = 44100;
    if (g_i2sRunning) {
        if (g_i2sRate != rate) {
#if defined(ESP_MUSE_PROTO) || defined(ESP32_A1S_AUDIOKIT)
            writeI2sSilenceMs(40);
            setAmpEnabled(false);
            writeI2sSilenceMs(15);
#endif
            g_i2s.configureTX(rate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
            g_i2sRate = rate;
        }
#if defined(ESP_MUSE_PROTO) || defined(ESP32_A1S_AUDIOKIT)
        if (!g_ampEnabled) {
            writeI2sSilenceMs(20);
            setAmpEnabled(true);
            writeI2sSilenceMs(15);
        }
#endif
        return true;
    }
#if defined(ESP_MUSE_PROTO) || defined(ESP32_A1S_AUDIOKIT)
    setAmpEnabled(false);
#endif
#ifdef ESP32_A1S_AUDIOKIT
    g_i2s.setPins(PIN_I2S_BCK, PIN_I2S_WS, PIN_I2S_DOUT, -1, PIN_I2S_MCLK);
#else
    g_i2s.setPins(PIN_I2S_BCK, PIN_I2S_WS, PIN_I2S_DOUT);
#endif
    g_i2sRunning = g_i2s.begin(I2S_MODE_STD, rate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
    if (g_i2sRunning) {
        g_i2sRate = rate;
#if defined(ESP_MUSE_PROTO) || defined(ESP32_A1S_AUDIOKIT)
        writeI2sSilenceMs(25);
        setAmpEnabled(true);
        writeI2sSilenceMs(15);
#endif
    }
    return g_i2sRunning;
#endif
}

void setStatus(bool playing, bool conn, bool err, const char* msg, const char* title = nullptr) {
    ensureMuxes();
    if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(50))) {
        g_radio.isPlaying = playing;
        g_radio.connecting = conn;
        g_radio.hasError = err;
        if (msg) strlcpy(g_radio.statusMsg, msg, sizeof(g_radio.statusMsg));
        if (title) strlcpy(g_radio.streamTitle, title, sizeof(g_radio.streamTitle));
        if (!playing) {
            g_radio.vuLeft = 0;
            g_radio.vuRight = 0;
            g_accSqL = 0;
            g_accSqR = 0;
            g_accCntL = 0;
            g_accCntR = 0;
            g_smoothVuL = 0.0f;
            g_smoothVuR = 0.0f;
        }
        g_radio.updatedAtMs = millis();
        xSemaphoreGive(g_stateMux);
    }
}

void onMp3Pcm(MP3FrameInfo& info, short* pcm, size_t len, void* ref) {
    (void)ref;
    if (g_stopReq || !pcm || len == 0) return;

    const uint32_t rate = (info.samprate > 0) ? static_cast<uint32_t>(info.samprate) : 44100UL;
    if (!startI2S(rate)) return;

    const uint32_t v = g_volPct;
    const int32_t gainQ12 = static_cast<int32_t>((v * v * 4096UL) / 10000UL);
    const bool mono = (info.nChans == 1);

#ifdef CYD_2432S028R
    uint8_t dacBuf[256];
    uint64_t sqL = 0;
    uint64_t sqR = 0;
    uint32_t cntL = 0;
    uint32_t cntR = 0;

    size_t pos = 0;
    while (pos < len && !g_stopReq) {
        size_t outSamples = 0;
        if (mono) {
            const size_t n = min<size_t>(256, len - pos);
            for (size_t i = 0; i < n; ++i) {
                const int32_t rawS = static_cast<int32_t>(pcm[pos + i]);
                const uint64_t s2 = static_cast<uint64_t>(static_cast<int64_t>(rawS) * static_cast<int64_t>(rawS));
                sqL += s2;
                sqR += s2;
                ++cntL;
                ++cntR;

                int32_t s = (rawS * gainQ12) >> 12;
                if (s > 32767) s = 32767;
                else if (s < -32768) s = -32768;
                dacBuf[outSamples++] = static_cast<uint8_t>((s + 32768) >> 8);
            }
            pos += n;
        } else {
            const size_t n = min<size_t>(512, len - pos) & ~static_cast<size_t>(1);
            if (n == 0) break;
            for (size_t i = 0; i < n; i += 2) {
                const int32_t rawL = static_cast<int32_t>(pcm[pos + i]);
                const int32_t rawR = static_cast<int32_t>(pcm[pos + i + 1]);
                sqL += static_cast<uint64_t>(static_cast<int64_t>(rawL) * static_cast<int64_t>(rawL));
                sqR += static_cast<uint64_t>(static_cast<int64_t>(rawR) * static_cast<int64_t>(rawR));
                ++cntL;
                ++cntR;

                int32_t l = (rawL * gainQ12) >> 12;
                int32_t r = (rawR * gainQ12) >> 12;
                if (l > 32767) l = 32767;
                else if (l < -32768) l = -32768;
                if (r > 32767) r = 32767;
                else if (r < -32768) r = -32768;
                const int32_t m = (l + r) / 2;
                dacBuf[outSamples++] = static_cast<uint8_t>((m + 32768) >> 8);
            }
            pos += n;
        }
        if (g_dac && outSamples > 0) {
            size_t written = 0;
            dac_continuous_write(g_dac, dacBuf, outSamples, &written, 250);
        }
    }
#else
    int16_t outBuf[256];
    uint64_t sqL = 0;
    uint64_t sqR = 0;
    uint32_t cntL = 0;
    uint32_t cntR = 0;

    size_t pos = 0;
    while (pos < len && !g_stopReq) {
        size_t outSamples = 0;
        if (mono) {
            const size_t n = min<size_t>(128, len - pos);
            for (size_t i = 0; i < n; ++i) {
                const int32_t rawS = static_cast<int32_t>(pcm[pos + i]);
                const uint64_t s2 = static_cast<uint64_t>(static_cast<int64_t>(rawS) * static_cast<int64_t>(rawS));
                sqL += s2;
                sqR += s2;
                ++cntL;
                ++cntR;

                int32_t s = (rawS * gainQ12) >> 12;
                if (s > 32767) s = 32767;
                else if (s < -32768) s = -32768;
                const int16_t s16 = static_cast<int16_t>(s);
                outBuf[outSamples++] = s16;
                outBuf[outSamples++] = s16;
            }
            pos += n;
        } else {
            const size_t n = min<size_t>(256, len - pos) & ~static_cast<size_t>(1);
            if (n == 0) break;
#ifdef ESP_MUSE_PROTO
            for (size_t i = 0; i < n; i += 2) {
                const int32_t rawL = static_cast<int32_t>(pcm[pos + i]);
                const int32_t rawR = static_cast<int32_t>(pcm[pos + i + 1]);
                sqL += static_cast<uint64_t>(static_cast<int64_t>(rawL) * static_cast<int64_t>(rawL));
                sqR += static_cast<uint64_t>(static_cast<int64_t>(rawR) * static_cast<int64_t>(rawR));
                ++cntL;
                ++cntR;

                int32_t l = (rawL * gainQ12) >> 12;
                int32_t r = (rawR * gainQ12) >> 12;
                if (l > 32767) l = 32767;
                else if (l < -32768) l = -32768;
                if (r > 32767) r = 32767;
                else if (r < -32768) r = -32768;
                const int16_t m = static_cast<int16_t>((l + r) / 2);
                outBuf[outSamples++] = m;
                outBuf[outSamples++] = m;
            }
#else
            for (size_t i = 0; i < n; ++i) {
                const int32_t rawS = static_cast<int32_t>(pcm[pos + i]);
                const uint64_t s2 = static_cast<uint64_t>(static_cast<int64_t>(rawS) * static_cast<int64_t>(rawS));
                if ((i & 1) == 0) {
                    sqL += s2;
                    ++cntL;
                } else {
                    sqR += s2;
                    ++cntR;
                }

                int32_t s = (rawS * gainQ12) >> 12;
                if (s > 32767) s = 32767;
                else if (s < -32768) s = -32768;
                outBuf[outSamples++] = static_cast<int16_t>(s);
            }
#endif
            pos += n;
        }
        g_i2s.write(reinterpret_cast<const uint8_t*>(outBuf), outSamples * sizeof(int16_t));
    }
#endif

    g_accSqL += sqL;
    g_accSqR += sqR;
    g_accCntL += cntL;
    g_accCntR += cntR;

    const uint32_t now = millis();
    if ((now - g_lastVuMs) >= 30) {
        g_lastVuMs = now;
        const float rmsL = (g_accCntL > 0) ? sqrtf(static_cast<float>(g_accSqL) / static_cast<float>(g_accCntL)) : 0.0f;
        const float rmsR = (g_accCntR > 0) ? sqrtf(static_cast<float>(g_accSqR) / static_cast<float>(g_accCntR)) : 0.0f;
        g_accSqL = 0;
        g_accSqR = 0;
        g_accCntL = 0;
        g_accCntR = 0;

        auto rmsToVu = [](float rms) -> float {
            if (rms < 120.0f) return 0.0f;
            const float db = 20.0f * log10f(rms / 32768.0f); // -48..0 dBFS
            float norm = (db + 26.0f) / 22.0f;               // -26 dB -> 0.0, -4 dB -> 1.0
            if (norm <= 0.0f) return 0.0f;
            if (norm > 1.0f) norm = 1.0f;
            return powf(norm, 1.35f) * 100.0f;
        };
        const float targetL = rmsToVu(rmsL);
        const float targetR = rmsToVu(rmsR);

        g_smoothVuL = (targetL > g_smoothVuL)
            ? (g_smoothVuL + (targetL - g_smoothVuL) * 0.72f)
            : max(targetL, g_smoothVuL * 0.72f - 2.5f);
        g_smoothVuR = (targetR > g_smoothVuR)
            ? (g_smoothVuR + (targetR - g_smoothVuR) * 0.72f)
            : max(targetR, g_smoothVuR * 0.72f - 2.5f);

        const uint8_t vuL = static_cast<uint8_t>(constrain(static_cast<int>(g_smoothVuL + 0.5f), 0, 100));
        const uint8_t vuR = static_cast<uint8_t>(constrain(static_cast<int>(g_smoothVuR + 0.5f), 0, 100));
        if (xSemaphoreTake(g_stateMux, 0)) {
            g_radio.vuLeft = vuL;
            g_radio.vuRight = vuR;
            g_radio.sampleRate = rate;
            xSemaphoreGive(g_stateMux);
        }
    }
}

struct ParsedUrl {
    bool isHttps;
    String host;
    uint16_t port;
    String path;
};

bool parseHttpUrl(const String& url, ParsedUrl& out) {
    String u = url;
    u.trim();
    if (u.startsWith("https://")) {
        out.isHttps = true;
        out.port = 443;
        u = u.substring(8);
    } else if (u.startsWith("http://")) {
        out.isHttps = false;
        out.port = 80;
        u = u.substring(7);
    } else {
        return false;
    }

    const int slash = u.indexOf('/');
    String hostPort = (slash >= 0) ? u.substring(0, slash) : u;
    out.path = (slash >= 0) ? u.substring(slash) : "/";
    const int colon = hostPort.indexOf(':');
    if (colon > 0) {
        out.host = hostPort.substring(0, colon);
        const int p = hostPort.substring(colon + 1).toInt();
        if (p > 0 && p <= 65535) out.port = static_cast<uint16_t>(p);
    } else {
        out.host = hostPort;
    }
    return out.host.length() > 0;
}

String readHeaderLine(Client& c, uint32_t timeoutMs = 4000) {
    String line;
    line.reserve(128);
    const uint32_t start = millis();
    while ((millis() - start) < timeoutMs && !g_stopReq) {
        if (c.available()) {
            const char ch = static_cast<char>(c.read());
            if (ch == '\r') continue;
            if (ch == '\n') return line;
            if (line.length() < 320) line += ch;
        } else {
            if (!c.connected()) break;
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
    return line;
}

bool readExactBytes(Client& c, uint8_t* dst, size_t need, uint32_t timeoutMs) {
    size_t got = 0;
    const uint32_t start = millis();
    while (got < need && !g_stopReq) {
        const int avail = c.available();
        if (avail > 0) {
            const int r = c.read(dst + got, need - got);
            if (r > 0) got += static_cast<size_t>(r);
        } else {
            if (!c.connected() || (millis() - start) > timeoutMs) break;
            vTaskDelay(pdMS_TO_TICKS(4));
        }
    }
    return got == need;
}

void parseIcyStreamTitle(const char* meta, char* outTitle, size_t outLen) {
    const char* p = strstr(meta, "StreamTitle='");
    if (!p) return;
    p += 13;
    const char* end = strstr(p, "';");
    if (!end) end = strchr(p, '\'');
    size_t n = end ? static_cast<size_t>(end - p) : strlen(p);
    if (n >= outLen) n = outLen - 1;
    memcpy(outTitle, p, n);
    outTitle[n] = '\0';
}

void streamStation(uint8_t idx) {
    RadioStation st{};
    uint8_t count = 0;
    if (xSemaphoreTake(g_stationMux, pdMS_TO_TICKS(100))) {
        count = g_stationCount;
        if (count > 0) {
            idx %= count;
            st = g_stations[idx];
        }
        xSemaphoreGive(g_stationMux);
    }
    if (count == 0 || st.url[0] == '\0') {
        setStatus(false, false, true, "Kanal listesi boş", "");
        return;
    }

    if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(50))) {
        g_radio.stationIdx = idx;
        g_radio.stationCount = count;
        strlcpy(g_radio.stationName, st.name, sizeof(g_radio.stationName));
        g_radio.streamTitle[0] = '\0';
        g_radio.sampleRate = 0;
        xSemaphoreGive(g_stateMux);
    }

    if (WiFi.status() != WL_CONNECTED) {
        setStatus(false, false, true, "Wi-Fi bağlantısı yok");
        return;
    }

    setStatus(false, true, false, "Bağlanıyor...");

    String curUrl = st.url;
    WiFiClient plainClient;
    WiFiClientSecure tlsClient;
    Client* cli = nullptr;

    int icyMetaint = 0;
    String contentType;
    bool connectedOk = false;

    for (int hop = 0; hop < 4 && !g_stopReq; ++hop) {
        ParsedUrl pu{};
        if (!parseHttpUrl(curUrl, pu)) {
            setStatus(false, false, true, "Geçersiz URL");
            return;
        }

        if (cli) {
            cli->stop();
            cli = nullptr;
        }

        if (pu.isHttps) {
            tlsClient.setInsecure();
            tlsClient.setTimeout(6);
            if (!tlsClient.connect(pu.host.c_str(), pu.port)) {
                setStatus(false, false, true, "Sunucuya bağlanılamadı");
                return;
            }
            cli = &tlsClient;
        } else {
            plainClient.setTimeout(6);
            if (!plainClient.connect(pu.host.c_str(), pu.port)) {
                setStatus(false, false, true, "Sunucuya bağlanılamadı");
                return;
            }
            cli = &plainClient;
        }

        cli->print(String("GET ") + pu.path + " HTTP/1.0\r\n");
        cli->print(String("Host: ") + pu.host + "\r\n");
        cli->print("User-Agent: ESP32-DeskHub/5.0\r\n");
        cli->print("Icy-MetaData: 1\r\n");
        cli->print("Connection: close\r\n\r\n");

        const String statusLine = readHeaderLine(*cli, 5000);
        int httpCode = 0;
        const int sp = statusLine.indexOf(' ');
        if (sp > 0) httpCode = statusLine.substring(sp + 1).toInt();

        icyMetaint = 0;
        contentType = "";
        String location;
        String icyName;

        while (!g_stopReq) {
            String h = readHeaderLine(*cli, 3000);
            if (h.length() == 0) break;
            const int col = h.indexOf(':');
            if (col <= 0) continue;
            String k = h.substring(0, col);
            String v = h.substring(col + 1);
            k.toLowerCase();
            k.trim();
            v.trim();
            if (k == "location") location = v;
            else if (k == "icy-metaint") icyMetaint = v.toInt();
            else if (k == "content-type") {
                v.toLowerCase();
                contentType = v;
            } else if (k == "icy-name" && icyName.length() == 0) {
                icyName = v;
            }
        }

        if (httpCode >= 300 && httpCode < 400 && location.length() > 0) {
            if (location.startsWith("/")) {
                curUrl = String(pu.isHttps ? "https://" : "http://") + pu.host + location;
            } else {
                curUrl = location;
            }
            continue;
        }

        if (httpCode != 200 && httpCode != 206) {
            char err[48];
            snprintf(err, sizeof(err), "Yayın hatası (HTTP %d)", httpCode);
            setStatus(false, false, true, err);
            cli->stop();
            return;
        }

        if (contentType.indexOf("aac") >= 0 && contentType.indexOf("mpeg") < 0) {
            setStatus(false, false, true, "AAC desteklenmez (MP3 gerekir)");
            cli->stop();
            return;
        }

        if (icyName.length() > 0 && xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(50))) {
            strlcpy(g_radio.streamTitle, icyName.c_str(), sizeof(g_radio.streamTitle));
            xSemaphoreGive(g_stateMux);
        }

        connectedOk = true;
        break;
    }

    if (!connectedOk || !cli || g_stopReq) {
        if (cli) cli->stop();
        if (!g_stopReq) setStatus(false, false, true, "Yönlendirme hatası");
        return;
    }

    if (!xSemaphoreTake(g_i2sMux, pdMS_TO_TICKS(500))) {
        cli->stop();
        setStatus(false, false, true, "Ses donanımı meşgul");
        return;
    }

    if (!g_mp3) {
        g_mp3 = new libhelix::MP3DecoderHelix(onMp3Pcm);
    }
    if (!g_mp3 || !g_mp3->begin()) {
        xSemaphoreGive(g_i2sMux);
        cli->stop();
        setStatus(false, false, true, "MP3 çözücü başlatılamadı");
        return;
    }

    g_playing = true;
    setStatus(true, false, false, "CANLI MP3 • ICY");

    constexpr size_t RX_BUF_SZ = 1024;
    uint8_t rxBuf[RX_BUF_SZ];
    uint8_t metaBuf[512];
    int audioLeft = icyMetaint;
    uint32_t lastDataMs = millis();

    while (!g_stopReq) {
        if (!cli->connected() && cli->available() <= 0) break;

        if (icyMetaint > 0 && audioLeft == 0) {
            uint8_t lenByte = 0;
            if (!readExactBytes(*cli, &lenByte, 1, 3000)) break;
            const size_t metaBytes = static_cast<size_t>(lenByte) * 16U;
            if (metaBytes > 0) {
                if (metaBytes < sizeof(metaBuf)) {
                    if (!readExactBytes(*cli, metaBuf, metaBytes, 3000)) break;
                    metaBuf[metaBytes] = '\0';
                    char parsedTitle[96] = {0};
                    parseIcyStreamTitle(reinterpret_cast<const char*>(metaBuf), parsedTitle, sizeof(parsedTitle));
                    if (parsedTitle[0] != '\0' && xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(20))) {
                        if (strcmp(g_radio.streamTitle, parsedTitle) != 0) {
                            strlcpy(g_radio.streamTitle, parsedTitle, sizeof(g_radio.streamTitle));
                            g_radio.updatedAtMs = millis();
                        }
                        xSemaphoreGive(g_stateMux);
                    }
                } else {
                    // Drain oversized metadata cleanly
                    size_t rem = metaBytes;
                    while (rem > 0 && !g_stopReq) {
                        const size_t chunk = min(rem, sizeof(metaBuf));
                        if (!readExactBytes(*cli, metaBuf, chunk, 3000)) {
                            rem = 1;
                            break;
                        }
                        rem -= chunk;
                    }
                    if (rem > 0) break;
                }
            }
            audioLeft = icyMetaint;
            lastDataMs = millis();
            continue;
        }

        const int avail = cli->available();
        if (avail > 0) {
            size_t toRead = min<size_t>(static_cast<size_t>(avail), RX_BUF_SZ);
            if (icyMetaint > 0 && audioLeft > 0) {
                toRead = min<size_t>(toRead, static_cast<size_t>(audioLeft));
            }
            const int got = cli->read(rxBuf, toRead);
            if (got > 0) {
                lastDataMs = millis();
                if (icyMetaint > 0) audioLeft -= got;
                g_mp3->write(rxBuf, static_cast<size_t>(got));
            }
        } else {
            if ((millis() - lastDataMs) > 7000) {
                if (!g_stopReq) setStatus(false, false, true, "Yayın zaman aşımı");
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }

    cli->stop();
    g_mp3->end();
    stopI2S();
    g_playing = false;
    xSemaphoreGive(g_i2sMux);

    if (g_stopReq) {
        setStatus(false, false, false, "Duraklatıldı");
    } else if (!g_radio.hasError) {
        setStatus(false, false, true, "Akış kesildi");
    }
}

#ifdef ESP32_A1S_AUDIOKIT
void ensureSdTrackTable() {
    if (g_sdTracks) return;
    g_sdTracks = static_cast<SdTrackEntry*>(ps_malloc(MAX_SD_TRACKS * sizeof(SdTrackEntry)));
    if (!g_sdTracks) {
        g_sdTracks = static_cast<SdTrackEntry*>(malloc(MAX_SD_TRACKS * sizeof(SdTrackEntry)));
    }
    if (g_sdTracks) {
        memset(g_sdTracks, 0, MAX_SD_TRACKS * sizeof(SdTrackEntry));
    }
}

bool endsWithMp3Ci(const char* s) {
    if (!s) return false;
    const size_t n = strlen(s);
    if (n < 4) return false;
    const char* ext = s + n - 4;
    return (ext[0] == '.' &&
            (ext[1] == 'm' || ext[1] == 'M') &&
            (ext[2] == 'p' || ext[2] == 'P') &&
            ext[3] == '3');
}

void formatTrackTitle(const char* fullPath, char* outTitle, size_t outLen) {
    const char* base = strrchr(fullPath, '/');
    base = base ? (base + 1) : fullPath;
    strlcpy(outTitle, base, outLen);
    const size_t n = strlen(outTitle);
    if (n >= 4 && endsWithMp3Ci(outTitle)) {
        outTitle[n - 4] = '\0';
    }
    if (outTitle[0] == '\0') strlcpy(outTitle, "MP3 Parça", outLen);
}

void scanSdDirRecursive(fs::FS& fs, const char* dirPath, uint8_t depth) {
    if (!g_sdTracks || g_sdCount >= MAX_SD_TRACKS || depth > 2) return;
    File dir = fs.open(dirPath);
    if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        return;
    }
    for (File f = dir.openNextFile(); f && g_sdCount < MAX_SD_TRACKS; f = dir.openNextFile()) {
        const char* rawName = f.name();
        const char* base = rawName ? strrchr(rawName, '/') : nullptr;
        base = base ? (base + 1) : (rawName ? rawName : "");
        if (base[0] != '\0' && base[0] != '.' &&
            strcasecmp(base, "System Volume Information") != 0 &&
            strcasecmp(base, "$RECYCLE.BIN") != 0) {
            char childPath[128];
            if (rawName[0] == '/') {
                strlcpy(childPath, rawName, sizeof(childPath));
            } else if (strcmp(dirPath, "/") == 0) {
                snprintf(childPath, sizeof(childPath), "/%s", base);
            } else {
                snprintf(childPath, sizeof(childPath), "%s/%s", dirPath, base);
            }
            if (f.isDirectory()) {
                f.close();
                scanSdDirRecursive(fs, childPath, static_cast<uint8_t>(depth + 1));
                continue;
            } else if (endsWithMp3Ci(base)) {
                SdTrackEntry& e = g_sdTracks[g_sdCount++];
                strlcpy(e.path, childPath, sizeof(e.path));
                formatTrackTitle(childPath, e.title, sizeof(e.title));
            }
        }
        f.close();
    }
    dir.close();
}

void sortSdTracks() {
    if (!g_sdTracks || g_sdCount < 2) return;
    for (uint16_t i = 0; i + 1 < g_sdCount; ++i) {
        for (uint16_t j = i + 1; j < g_sdCount; ++j) {
            if (strcasecmp(g_sdTracks[j].path, g_sdTracks[i].path) < 0) {
                SdTrackEntry tmp = g_sdTracks[i];
                g_sdTracks[i] = g_sdTracks[j];
                g_sdTracks[j] = tmp;
            }
        }
    }
}

void syncSdMetaLocked() {
    if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(50))) {
        g_radio.sourceMode = g_sourceMode;
        g_radio.sdMounted = g_sdMounted;
        g_radio.sdPaused = g_sdPaused;
        g_radio.sdShuffle = g_sdShuffle;
        g_radio.sdTrackCount = g_sdCount;
        g_radio.sdTrackIdx = (g_sdCount > 0) ? (g_sdTargetIdx % g_sdCount) : 0;
        if (g_sourceMode == static_cast<uint8_t>(AudioSourceMode::SD_MP3)) {
            if (g_sdCount > 0 && g_sdTracks) {
                const SdTrackEntry& e = g_sdTracks[g_radio.sdTrackIdx];
                strlcpy(g_radio.stationName, e.title, sizeof(g_radio.stationName));
                if (!g_playing && !g_sdPaused) {
                    strlcpy(g_radio.streamTitle, e.title, sizeof(g_radio.streamTitle));
                    strlcpy(g_radio.statusMsg, "Hazır • SD MP3", sizeof(g_radio.statusMsg));
                }
            } else {
                strlcpy(g_radio.stationName, g_sdMounted ? "MP3 Yok" : "SD Kart Yok", sizeof(g_radio.stationName));
                strlcpy(g_radio.streamTitle, g_sdMounted ? "SD karta .mp3 atın" : "SD kart takın (DIP 3=ON)", sizeof(g_radio.streamTitle));
                strlcpy(g_radio.statusMsg, g_sdMounted ? "SD'de MP3 bulunamadı" : "SD Kart Yok (DIP 3=ON)", sizeof(g_radio.statusMsg));
            }
        }
        g_radio.updatedAtMs = millis();
        xSemaphoreGive(g_stateMux);
    }
}

bool sdMountAndScanInternal() {
    ensureMuxes();
    if (g_playing && g_sourceMode == static_cast<uint8_t>(AudioSourceMode::SD_MP3)) {
        g_cmdPlaySd = false;
        g_pauseReq = false;
        g_stopReq = true;
        for (int w = 0; w < 20 && g_playing; ++w) {
            delay(20);
        }
    }

    pinMode(PIN_SD_DET, INPUT);
    const int det = digitalRead(PIN_SD_DET);

    if (!xSemaphoreTake(g_sdMux, pdMS_TO_TICKS(1500))) {
        return false;
    }
    ensureSdTrackTable();
    if (g_sdMounted) {
        SD_MMC.end();
        g_sdMounted = false;
    }
    g_sdCount = 0;
    g_sdResumePos = 0;
    g_sdPaused = false;
    g_sdElapsedBaseMs = 0;

    // 1-bit SD_MMC (CLK=14, CMD=15, D0=2; keeps IO13/KEY2, IO4, IO12 completely free!)
    bool ok = SD_MMC.begin("/sdcard", true, false, SDMMC_FREQ_DEFAULT);
    uint8_t cType = ok ? SD_MMC.cardType() : CARD_NONE;
    if (ok && cType != CARD_NONE) {
        g_sdMounted = true;
        scanSdDirRecursive(SD_MMC, "/", 0);
        sortSdTracks();
        if (g_sdCount > 0 && g_sdTargetIdx >= g_sdCount) {
            g_sdTargetIdx = 0;
        }
    } else {
        if (ok) SD_MMC.end();
        g_sdMounted = false;
    }
    Serial.printf("[SD] mount=%s cardType=%u det=%d tracks=%u\n",
                  g_sdMounted ? "OK" : "NONE",
                  static_cast<unsigned>(cType),
                  det,
                  static_cast<unsigned>(g_sdCount));
    syncSdMetaLocked();
    xSemaphoreGive(g_sdMux);
    return g_sdMounted;
}

uint32_t computeId3v2Skip(File& f) {
    if (f.size() <= 10) return 0;
    uint8_t hdr[10]{};
    f.seek(0);
    if (f.read(hdr, 10) != 10) {
        f.seek(0);
        return 0;
    }
    if (hdr[0] == 'I' && hdr[1] == 'D' && hdr[2] == '3') {
        const uint32_t tagSz = (static_cast<uint32_t>(hdr[6] & 0x7F) << 21) |
                               (static_cast<uint32_t>(hdr[7] & 0x7F) << 14) |
                               (static_cast<uint32_t>(hdr[8] & 0x7F) << 7) |
                               static_cast<uint32_t>(hdr[9] & 0x7F);
        uint32_t skip = 10UL + tagSz + ((hdr[5] & 0x10) ? 10UL : 0UL);
        if (skip < f.size()) return skip;
    }
    return 0;
}

void streamSdTrack(uint16_t idx, uint32_t resumePos) {
    ensureMuxes();
    char trackPath[128]{};
    char trackTitle[64]{};
    uint16_t count = 0;

    if (!g_sdMounted || g_sdCount == 0) {
        sdMountAndScanInternal();
    }

    if (xSemaphoreTake(g_sdMux, pdMS_TO_TICKS(250))) {
        count = g_sdCount;
        if (count > 0 && g_sdTracks) {
            idx %= count;
            g_sdTargetIdx = idx;
            strlcpy(trackPath, g_sdTracks[idx].path, sizeof(trackPath));
            strlcpy(trackTitle, g_sdTracks[idx].title, sizeof(trackTitle));
        }
        xSemaphoreGive(g_sdMux);
    }

    if (count == 0 || trackPath[0] == '\0') {
        g_sdPaused = false;
        g_sdResumePos = 0;
        if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(50))) {
            g_radio.sourceMode = static_cast<uint8_t>(AudioSourceMode::SD_MP3);
            g_radio.sdMounted = g_sdMounted;
            g_radio.sdPaused = false;
            g_radio.sdTrackCount = 0;
            g_radio.sdElapsedSec = 0;
            xSemaphoreGive(g_stateMux);
        }
        setStatus(false, false, true, g_sdMounted ? "SD'de MP3 bulunamadı" : "SD Kart Yok (DIP 3=ON)",
                  g_sdMounted ? "SD karta .mp3 atın" : "SD kart takın");
        return;
    }

    if (!xSemaphoreTake(g_i2sMux, pdMS_TO_TICKS(500))) {
        setStatus(false, false, true, "Ses donanımı meşgul");
        return;
    }

    File f = SD_MMC.open(trackPath, FILE_READ);
    if (!f) {
        xSemaphoreGive(g_i2sMux);
        g_sdPaused = false;
        g_sdResumePos = 0;
        setStatus(false, false, true, "MP3 dosyası açılamadı", trackTitle);
        return;
    }

    const uint32_t fileBytes = static_cast<uint32_t>(f.size());
    uint32_t startPos = resumePos;
    if (startPos == 0 || startPos >= fileBytes) {
        startPos = computeId3v2Skip(f);
        g_sdElapsedBaseMs = 0;
    }
    f.seek(startPos);

    if (!g_mp3) {
        g_mp3 = new libhelix::MP3DecoderHelix(onMp3Pcm);
    }
    if (!g_mp3 || !g_mp3->begin()) {
        f.close();
        xSemaphoreGive(g_i2sMux);
        setStatus(false, false, true, "MP3 çözücü başlatılamadı");
        return;
    }

    g_playing = true;
    g_sdPaused = false;
    g_pauseReq = false;
    g_stopReq = false;
    if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(50))) {
        g_radio.sourceMode = static_cast<uint8_t>(AudioSourceMode::SD_MP3);
        g_radio.sdMounted = true;
        g_radio.sdPaused = false;
        g_radio.sdShuffle = g_sdShuffle;
        g_radio.sdTrackIdx = idx;
        g_radio.sdTrackCount = count;
        g_radio.sdPosBytes = startPos;
        g_radio.sdFileBytes = fileBytes;
        g_radio.sdElapsedSec = g_sdElapsedBaseMs / 1000UL;
        strlcpy(g_radio.stationName, trackTitle, sizeof(g_radio.stationName));
        strlcpy(g_radio.streamTitle, trackTitle, sizeof(g_radio.streamTitle));
        xSemaphoreGive(g_stateMux);
    }
    setStatus(true, false, false, "SD MP3 • Çalıyor", trackTitle);

    constexpr size_t SD_RX_BUF = 1024;
    uint8_t rxBuf[SD_RX_BUF];
    bool reachedEof = false;
    const uint32_t playSegStartMs = millis();
    uint32_t lastProgMs = playSegStartMs;

    while (!g_stopReq && !g_pauseReq) {
        const int got = f.read(rxBuf, SD_RX_BUF);
        if (got <= 0) {
            reachedEof = true;
            break;
        }
        g_mp3->write(rxBuf, static_cast<size_t>(got));

        const uint32_t now = millis();
        if ((now - lastProgMs) >= 500UL) {
            lastProgMs = now;
            const uint32_t elapsed = (g_sdElapsedBaseMs + (now - playSegStartMs)) / 1000UL;
            if (xSemaphoreTake(g_stateMux, 0)) {
                g_radio.sdPosBytes = static_cast<uint32_t>(f.position());
                g_radio.sdFileBytes = fileBytes;
                g_radio.sdElapsedSec = elapsed;
                xSemaphoreGive(g_stateMux);
            }
        }
        taskYIELD();
    }

    const uint32_t savedPos = static_cast<uint32_t>(f.position());
    const uint32_t segPlayedMs = millis() - playSegStartMs;
    f.close();
    g_mp3->end();
    stopI2S();
    g_playing = false;
    xSemaphoreGive(g_i2sMux);

    if (g_pauseReq && !g_stopReq) {
        g_pauseReq = false;
        g_sdResumePos = savedPos;
        g_sdPaused = true;
        g_sdElapsedBaseMs += segPlayedMs;
        if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(50))) {
            g_radio.sdPaused = true;
            g_radio.sdPosBytes = savedPos;
            g_radio.sdElapsedSec = g_sdElapsedBaseMs / 1000UL;
            xSemaphoreGive(g_stateMux);
        }
        setStatus(false, false, false, "Duraklatıldı (SD)", trackTitle);
    } else if (reachedEof && !g_stopReq) {
        g_sdResumePos = 0;
        g_sdPaused = false;
        g_sdElapsedBaseMs = 0;
        uint16_t nextIdx = (idx + 1U) % count;
        if (g_sdShuffle && count > 1) {
            uint16_t rnd = static_cast<uint16_t>(esp_random() % count);
            if (rnd == idx) rnd = (idx + 1U) % count;
            nextIdx = rnd;
        }
        g_sdTargetIdx = nextIdx;
        g_cmdPlaySd = true;
    } else {
        g_pauseReq = false;
        g_sdResumePos = 0;
        g_sdPaused = false;
        g_sdElapsedBaseMs = 0;
        if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(50))) {
            g_radio.sdPaused = false;
            g_radio.sdPosBytes = 0;
            g_radio.sdElapsedSec = 0;
            xSemaphoreGive(g_stateMux);
        }
        setStatus(false, false, false, "Duraklatıldı");
    }
}
#endif

void radioTask(void* param) {
    (void)param;
    for (;;) {
        if (g_cmdStop) {
            g_cmdStop = false;
            g_stopReq = false;
            g_pauseReq = false;
            if (!g_cmdPlay && !g_cmdPlaySd) {
#ifdef ESP32_A1S_AUDIOKIT
                if (g_sourceMode == static_cast<uint8_t>(AudioSourceMode::SD_MP3)) {
                    if (xSemaphoreTake(g_sdMux, pdMS_TO_TICKS(50))) {
                        syncSdMetaLocked();
                        xSemaphoreGive(g_sdMux);
                    }
                } else
#endif
                {
                    setStatus(false, false, false, "Duraklatıldı");
                }
            }
        }
        if (g_cmdPlay) {
            g_cmdPlay = false;
            g_cmdPlaySd = false;
            g_stopReq = false;
            g_pauseReq = false;
            streamStation(g_targetIdx);
        }
#ifdef ESP32_A1S_AUDIOKIT
        if (g_cmdPlaySd) {
            g_cmdPlaySd = false;
            g_cmdPlay = false;
            g_stopReq = false;
            g_pauseReq = false;
            streamSdTrack(g_sdTargetIdx, g_sdResumePos);
        }
#endif
        vTaskDelay(pdMS_TO_TICKS(60));
    }
}
} // namespace

void radioInit(const DeviceConfig& cfg) {
    ensureMuxes();
#ifdef ESP_MUSE_PROTO
    pinMode(PIN_AMP_EN, OUTPUT);
    digitalWrite(PIN_AMP_EN, LOW);
    pinMode(PIN_AMP_GAIN, INPUT); // ~9 dB mid gain
#elif defined(ESP32_A1S_AUDIOKIT)
    a1sCodecInit();
    a1sCodecSetAnalogVolume(82);
    a1sCodecSetAmp(false);
#endif
    g_volPct = (cfg.volume > 100) ? 100 : cfg.volume;
    g_targetIdx = cfg.radioActiveIdx;
    radioUpdateStations(cfg);
#ifdef ESP32_A1S_AUDIOKIT
    sdMountAndScanInternal();
#endif
    setStatus(false, false, false, "Hazır • Çal'a dokunun", "");
}

void radioUpdateStations(const DeviceConfig& cfg) {
    ensureMuxes();
    if (xSemaphoreTake(g_stationMux, pdMS_TO_TICKS(100))) {
        g_stationCount = min<uint8_t>(cfg.radioStationCount, static_cast<uint8_t>(MAX_RADIO_STATIONS));
        for (uint8_t i = 0; i < g_stationCount; ++i) {
            g_stations[i] = cfg.radioStations[i];
        }
        if (g_stationCount > 0 && g_targetIdx >= g_stationCount) {
            g_targetIdx = 0;
        }
        xSemaphoreGive(g_stationMux);
    }
    if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(50))) {
        g_radio.stationCount = g_stationCount;
        g_radio.volume = g_volPct;
        if (g_sourceMode == static_cast<uint8_t>(AudioSourceMode::RADIO)) {
            if (g_stationCount > 0) {
                const uint8_t idx = g_targetIdx % g_stationCount;
                g_radio.stationIdx = idx;
                strlcpy(g_radio.stationName, g_stations[idx].name, sizeof(g_radio.stationName));
            } else {
                g_radio.stationIdx = 0;
                strlcpy(g_radio.stationName, "Kanal Yok", sizeof(g_radio.stationName));
            }
        }
        g_radio.updatedAtMs = millis();
        xSemaphoreGive(g_stateMux);
    }
}

void radioStartTask() {
    xTaskCreatePinnedToCore(radioTask, "radioTask", 12288, nullptr, 2, nullptr, 0);
}

void radioPlay(uint8_t idx) {
    ensureMuxes();
    g_sourceMode = static_cast<uint8_t>(AudioSourceMode::RADIO);
    g_cmdPlaySd = false;
    g_pauseReq = false;
    g_sdPaused = false;
    g_sdResumePos = 0;
    if (xSemaphoreTake(g_stationMux, pdMS_TO_TICKS(50))) {
        if (g_stationCount > 0) g_targetIdx = idx % g_stationCount;
        xSemaphoreGive(g_stationMux);
    }
    if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(30))) {
        g_radio.sourceMode = g_sourceMode;
        g_radio.sdPaused = false;
        if (g_stationCount > 0) {
            g_radio.stationIdx = g_targetIdx;
            strlcpy(g_radio.stationName, g_stations[g_targetIdx].name, sizeof(g_radio.stationName));
        }
        g_radio.updatedAtMs = millis();
        xSemaphoreGive(g_stateMux);
    }
    g_stopReq = true;
    g_cmdPlay = true;
}

void radioStop() {
    g_cmdPlay = false;
    g_cmdPlaySd = false;
    g_pauseReq = false;
    g_sdPaused = false;
    g_sdResumePos = 0;
    g_sdElapsedBaseMs = 0;
    g_stopReq = true;
    g_cmdStop = true;
    if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(25))) {
        g_radio.sdPaused = false;
        g_radio.sdPosBytes = 0;
        g_radio.sdElapsedSec = 0;
        xSemaphoreGive(g_stateMux);
    }
}

void radioToggle() {
    if (g_playing || g_radio.connecting) radioStop();
    else radioPlay(g_targetIdx);
}

void radioNext() {
    uint8_t next = 0;
    if (xSemaphoreTake(g_stationMux, pdMS_TO_TICKS(50))) {
        if (g_stationCount > 0) next = (g_targetIdx + 1) % g_stationCount;
        xSemaphoreGive(g_stationMux);
    }
    radioPlay(next);
}

void radioPrev() {
    uint8_t prev = 0;
    if (xSemaphoreTake(g_stationMux, pdMS_TO_TICKS(50))) {
        if (g_stationCount > 0) prev = (g_targetIdx + g_stationCount - 1) % g_stationCount;
        xSemaphoreGive(g_stationMux);
    }
    radioPlay(prev);
}

void radioSetVolume(uint8_t vol) {
    g_volPct = (vol > 100) ? 100 : vol;
    ensureMuxes();
    if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(25))) {
        g_radio.volume = g_volPct;
        g_radio.updatedAtMs = millis();
        xSemaphoreGive(g_stateMux);
    }
}

bool radioIsPlaying() {
    return g_playing || g_radio.connecting;
}

bool radioCopyState(RadioState& out) {
    ensureMuxes();
    if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(25))) {
        out = g_radio;
        xSemaphoreGive(g_stateMux);
        return true;
    }
    return false;
}

bool sdRescan() {
#ifdef ESP32_A1S_AUDIOKIT
    return sdMountAndScanInternal();
#else
    return false;
#endif
}

void sdPlay(uint16_t idx) {
#ifdef ESP32_A1S_AUDIOKIT
    ensureMuxes();
    g_sourceMode = static_cast<uint8_t>(AudioSourceMode::SD_MP3);
    g_cmdPlay = false;
    g_pauseReq = false;
    g_sdPaused = false;
    g_sdResumePos = 0;
    g_sdElapsedBaseMs = 0;
    if (!g_sdMounted || g_sdCount == 0) {
        sdMountAndScanInternal();
    }
    if (xSemaphoreTake(g_sdMux, pdMS_TO_TICKS(100))) {
        if (g_sdCount > 0) g_sdTargetIdx = idx % g_sdCount;
        xSemaphoreGive(g_sdMux);
    }
    if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(30))) {
        g_radio.sourceMode = g_sourceMode;
        g_radio.sdTrackIdx = g_sdTargetIdx;
        g_radio.sdPaused = false;
        if (g_sdCount > 0 && g_sdTracks) {
            strlcpy(g_radio.stationName, g_sdTracks[g_sdTargetIdx].title, sizeof(g_radio.stationName));
        }
        g_radio.updatedAtMs = millis();
        xSemaphoreGive(g_stateMux);
    }
    g_stopReq = true;
    g_cmdPlaySd = true;
#else
    (void)idx;
#endif
}

void sdTogglePause() {
#ifdef ESP32_A1S_AUDIOKIT
    ensureMuxes();
    g_sourceMode = static_cast<uint8_t>(AudioSourceMode::SD_MP3);
    if (g_playing) {
        g_pauseReq = true;
        return;
    }
    if (!g_sdMounted || g_sdCount == 0) {
        sdMountAndScanInternal();
        if (g_sdCount == 0) return;
    }
    if (g_sdPaused && g_sdResumePos > 0) {
        g_sdPaused = false;
        g_stopReq = false;
        g_cmdPlay = false;
        g_cmdPlaySd = true;
        return;
    }
    sdPlay(g_sdTargetIdx);
#endif
}

void sdNext() {
#ifdef ESP32_A1S_AUDIOKIT
    ensureMuxes();
    if (!g_sdMounted || g_sdCount == 0) {
        sdMountAndScanInternal();
        if (g_sdCount == 0) {
            g_sourceMode = static_cast<uint8_t>(AudioSourceMode::SD_MP3);
            if (xSemaphoreTake(g_sdMux, pdMS_TO_TICKS(50))) {
                syncSdMetaLocked();
                xSemaphoreGive(g_sdMux);
            }
            return;
        }
    }
    uint16_t next = 0;
    if (xSemaphoreTake(g_sdMux, pdMS_TO_TICKS(50))) {
        if (g_sdCount > 0) {
            if (g_sdShuffle && g_sdCount > 1) {
                next = static_cast<uint16_t>(esp_random() % g_sdCount);
                if (next == g_sdTargetIdx) next = (g_sdTargetIdx + 1U) % g_sdCount;
            } else {
                next = (g_sdTargetIdx + 1U) % g_sdCount;
            }
        }
        xSemaphoreGive(g_sdMux);
    }
    sdPlay(next);
#endif
}

void sdPrev() {
#ifdef ESP32_A1S_AUDIOKIT
    ensureMuxes();
    if (!g_sdMounted || g_sdCount == 0) {
        sdMountAndScanInternal();
        if (g_sdCount == 0) {
            g_sourceMode = static_cast<uint8_t>(AudioSourceMode::SD_MP3);
            if (xSemaphoreTake(g_sdMux, pdMS_TO_TICKS(50))) {
                syncSdMetaLocked();
                xSemaphoreGive(g_sdMux);
            }
            return;
        }
    }
    uint16_t prev = 0;
    if (xSemaphoreTake(g_sdMux, pdMS_TO_TICKS(50))) {
        if (g_sdCount > 0) {
            prev = (g_sdTargetIdx + g_sdCount - 1U) % g_sdCount;
        }
        xSemaphoreGive(g_sdMux);
    }
    sdPlay(prev);
#endif
}

void sdSetShuffle(bool en) {
    g_sdShuffle = en;
    ensureMuxes();
    if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(25))) {
        g_radio.sdShuffle = en;
        g_radio.updatedAtMs = millis();
        xSemaphoreGive(g_stateMux);
    }
}

uint16_t sdGetTrackCount() {
    return g_sdCount;
}

bool sdGetTrackName(uint16_t idx, char* out, size_t outLen) {
    if (!out || outLen == 0) return false;
    out[0] = '\0';
#ifdef ESP32_A1S_AUDIOKIT
    ensureMuxes();
    bool ok = false;
    if (xSemaphoreTake(g_sdMux, pdMS_TO_TICKS(50))) {
        if (g_sdTracks && idx < g_sdCount) {
            strlcpy(out, g_sdTracks[idx].title, outLen);
            ok = true;
        }
        xSemaphoreGive(g_sdMux);
    }
    return ok;
#else
    (void)idx;
    return false;
#endif
}

uint8_t audioGetSourceMode() {
    return g_sourceMode;
}

void audioSetSourceMode(uint8_t mode) {
    const uint8_t nextMode = (mode == static_cast<uint8_t>(AudioSourceMode::SD_MP3))
                                 ? static_cast<uint8_t>(AudioSourceMode::SD_MP3)
                                 : static_cast<uint8_t>(AudioSourceMode::RADIO);
    if (g_sourceMode == nextMode) return;
    if (g_playing || g_radio.connecting) {
        radioStop();
    } else {
        g_cmdPlay = false;
        g_cmdPlaySd = false;
        g_pauseReq = false;
        g_sdPaused = false;
        g_sdResumePos = 0;
        g_sdElapsedBaseMs = 0;
    }
    g_sourceMode = nextMode;
    ensureMuxes();
    if (nextMode == static_cast<uint8_t>(AudioSourceMode::SD_MP3)) {
#ifdef ESP32_A1S_AUDIOKIT
        if (!g_sdMounted) sdMountAndScanInternal();
        else if (xSemaphoreTake(g_sdMux, pdMS_TO_TICKS(50))) {
            syncSdMetaLocked();
            xSemaphoreGive(g_sdMux);
        }
#endif
    } else {
        if (xSemaphoreTake(g_stateMux, pdMS_TO_TICKS(50))) {
            g_radio.sourceMode = nextMode;
            g_radio.sdPaused = false;
            g_radio.streamTitle[0] = '\0';
            if (g_stationCount > 0) {
                const uint8_t idx = g_targetIdx % g_stationCount;
                g_radio.stationIdx = idx;
                strlcpy(g_radio.stationName, g_stations[idx].name, sizeof(g_radio.stationName));
            } else {
                strlcpy(g_radio.stationName, "Kanal Yok", sizeof(g_radio.stationName));
            }
            strlcpy(g_radio.statusMsg, "Hazır • Çal'a dokunun", sizeof(g_radio.statusMsg));
            g_radio.updatedAtMs = millis();
            xSemaphoreGive(g_stateMux);
        }
    }
}

void audioTogglePlayPause() {
    if (g_sourceMode == static_cast<uint8_t>(AudioSourceMode::SD_MP3)) {
        sdTogglePause();
    } else {
        radioToggle();
    }
}

void audioNextItem() {
    if (g_sourceMode == static_cast<uint8_t>(AudioSourceMode::SD_MP3)) {
        sdNext();
    } else {
        radioNext();
    }
}

void audioPrevItem() {
    if (g_sourceMode == static_cast<uint8_t>(AudioSourceMode::SD_MP3)) {
        sdPrev();
    } else {
        radioPrev();
    }
}

#ifndef CYD_2432S028R
namespace {
void playI2sChimeNotes(const float* freqs, size_t count, int framesPerNote, float baseAmp) {
    ensureMuxes();
    if (g_playing) return;
    if (!xSemaphoreTake(g_i2sMux, pdMS_TO_TICKS(150))) return;
    if (!startI2S(44100)) {
        xSemaphoreGive(g_i2sMux);
        return;
    }

    int16_t buf[256];
#if defined(ESP_MUSE_PROTO) || defined(ESP32_A1S_AUDIOKIT)
    const float volScale = max(0.20f, static_cast<float>(g_volPct) / 100.0f);
    const float amp = baseAmp * volScale;
#else
    const float amp = baseAmp;
#endif
    for (size_t note = 0; note < count; ++note) {
        const float f = freqs[note];
        int idx = 0;
        const int fadeInFrames = min(264, framesPerNote / 4);
        while (idx < framesPerNote) {
            const int chunk = min(128, framesPerNote - idx);
            for (int i = 0; i < chunk; ++i) {
                const int pos = idx + i;
                const float t = static_cast<float>(pos) / 44100.0f;
                const float fadeIn = (pos < fadeInFrames) ? (static_cast<float>(pos) / static_cast<float>(fadeInFrames)) : 1.0f;
                const float fadeOut = 1.0f - static_cast<float>(pos) / static_cast<float>(framesPerNote);
                const float env = fadeIn * fadeOut;
                const int16_t s = static_cast<int16_t>(sinf(2.0f * 3.1415926f * f * t) * env * amp);
                buf[i * 2] = s;
                buf[i * 2 + 1] = s;
            }
            g_i2s.write(reinterpret_cast<const uint8_t*>(buf), static_cast<size_t>(chunk) * 4);
            idx += chunk;
        }
    }
    stopI2S();
    xSemaphoreGive(g_i2sMux);
}
} // namespace
#endif

void audioPlayChime() {
#ifdef CYD_2432S028R
    ensureMuxes();
    if (g_playing) return;
    if (!xSemaphoreTake(g_i2sMux, pdMS_TO_TICKS(40))) return;
    if (!startI2S(22050)) {
        xSemaphoreGive(g_i2sMux);
        return;
    }

    uint8_t buf[256];
    const float freqs[2] = {880.0f, 1318.5f};
    for (int note = 0; note < 2; ++note) {
        const float f = freqs[note];
        const int totalFrames = 2205; // 100 ms per note at 22050 Hz
        int idx = 0;
        while (idx < totalFrames) {
            const int chunk = min(256, totalFrames - idx);
            for (int i = 0; i < chunk; ++i) {
                const float t = static_cast<float>(idx + i) / 22050.0f;
                const float env = 1.0f - static_cast<float>(idx + i) / totalFrames;
                const int32_t s = static_cast<int32_t>(sinf(2.0f * 3.1415926f * f * t) * env * 9000.0f);
                buf[i] = static_cast<uint8_t>((s + 32768) >> 8);
            }
            size_t written = 0;
            if (g_dac) dac_continuous_write(g_dac, buf, static_cast<size_t>(chunk), &written, 250);
            idx += chunk;
        }
    }
    stopI2S();
    xSemaphoreGive(g_i2sMux);
#else
    const float freqs[2] = {880.0f, 1318.5f};
    playI2sChimeNotes(freqs, 2, 4410, 9500.0f);
#endif
}

void audioPlayHourlyChime() {
#ifdef CYD_2432S028R
    audioPlayChime();
#else
    const float freqs[3] = {523.25f, 659.25f, 783.99f};
    playI2sChimeNotes(freqs, 3, 5733, 8500.0f); // ~130 ms per note ascending C5-E5-G5
#endif
}

#if defined(ESP_MUSE_PROTO) || defined(ESP32_A1S_AUDIOKIT)
bool audioRunMicEchoTest(MicTestResult& out) {
    memset(&out, 0, sizeof(out));
    strlcpy(out.chan, "NONE", sizeof(out.chan));
    ensureMuxes();

    if (radioIsPlaying()) {
        radioStop();
        delay(150);
    }

    if (!xSemaphoreTake(g_i2sMux, pdMS_TO_TICKS(2500))) {
        return false;
    }

    stopI2S();
    constexpr size_t SAMPLE_RATE = 16000;
    constexpr size_t TOTAL_FRAMES = 40000; // 2.5 seconds
#ifdef ESP32_A1S_AUDIOKIT
    a1sCodecPrepareMic(true);
    constexpr size_t BUF_BYTES = TOTAL_FRAMES * 2U * sizeof(int16_t);
    int16_t* rawBuf = static_cast<int16_t*>(ps_malloc(BUF_BYTES));
    if (!rawBuf) {
        xSemaphoreGive(g_i2sMux);
        return false;
    }
    g_i2s.setPins(PIN_I2S_BCK, PIN_I2S_WS, PIN_I2S_DOUT, PIN_MIC_DIN, PIN_I2S_MCLK);
    if (!g_i2s.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)) {
        free(rawBuf);
        xSemaphoreGive(g_i2sMux);
        return false;
    }
    int16_t warm[256]{};
    for (int w = 0; w < 15; ++w) {
        g_i2s.readBytes(reinterpret_cast<char*>(warm), sizeof(warm));
    }
#else
    constexpr size_t BUF_BYTES = TOTAL_FRAMES * 2U * sizeof(int32_t);
    int32_t* rawBuf = static_cast<int32_t*>(ps_malloc(BUF_BYTES));
    if (!rawBuf) {
        xSemaphoreGive(g_i2sMux);
        return false;
    }
    g_i2s.setPins(PIN_I2S_BCK, PIN_I2S_WS, -1, PIN_MIC_DIN);
    if (!g_i2s.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO)) {
        free(rawBuf);
        xSemaphoreGive(g_i2sMux);
        return false;
    }
    int32_t warm[256]{};
    for (int w = 0; w < 15; ++w) {
        g_i2s.readBytes(reinterpret_cast<char*>(warm), sizeof(warm));
    }
#endif

    size_t readBytes = 0;
    uint8_t* dst = reinterpret_cast<uint8_t*>(rawBuf);
    while (readBytes < BUF_BYTES) {
        const size_t chunk = min<size_t>(4096U, BUF_BYTES - readBytes);
        const size_t got = g_i2s.readBytes(reinterpret_cast<char*>(dst + readBytes), chunk);
        if (got == 0) break;
        readBytes += got;
    }
    g_i2s.end();

#ifdef ESP32_A1S_AUDIOKIT
    const uint32_t frames = static_cast<uint32_t>(readBytes / (2U * sizeof(int16_t)));
    auto sampleAt = [&](uint32_t idx, size_t ch) -> int32_t {
        return static_cast<int32_t>(rawBuf[idx * 2U + ch]);
    };
#else
    const uint32_t frames = static_cast<uint32_t>(readBytes / (2U * sizeof(int32_t)));
    auto sampleAt = [&](uint32_t idx, size_t ch) -> int32_t {
        return rawBuf[idx * 2U + ch] >> 14;
    };
#endif
    out.frames = frames;
    if (frames < 1600) {
        free(rawBuf);
        xSemaphoreGive(g_i2sMux);
        return false;
    }

    int64_t sumL = 0;
    int64_t sumR = 0;
    for (uint32_t i = 0; i < frames; ++i) {
        sumL += sampleAt(i, 0);
        sumR += sampleAt(i, 1);
    }
    const int32_t meanL = static_cast<int32_t>(sumL / static_cast<int64_t>(frames));
    const int32_t meanR = static_cast<int32_t>(sumR / static_cast<int64_t>(frames));

    int32_t peakL = 0;
    int32_t peakR = 0;
    double sqL = 0.0;
    double sqR = 0.0;
    for (uint32_t i = 0; i < frames; ++i) {
        const int32_t l = sampleAt(i, 0) - meanL;
        const int32_t r = sampleAt(i, 1) - meanR;
        const int32_t al = (l < 0) ? -l : l;
        const int32_t ar = (r < 0) ? -r : r;
        if (al > peakL) peakL = al;
        if (ar > peakR) peakR = ar;
        sqL += static_cast<double>(l) * static_cast<double>(l);
        sqR += static_cast<double>(r) * static_cast<double>(r);
    }

    out.peakL = peakL;
    out.peakR = peakR;
    out.rmsL = static_cast<float>(sqrt(sqL / static_cast<double>(frames)));
    out.rmsR = static_cast<float>(sqrt(sqR / static_cast<double>(frames)));

    const bool useLeft = (peakL >= peakR);
    strlcpy(out.chan, useLeft ? "L" : "R", sizeof(out.chan));
    const int32_t useMean = useLeft ? meanL : meanR;
    const int32_t usePeak = useLeft ? peakL : peakR;
    const size_t chOff = useLeft ? 0U : 1U;

    float gain = (usePeak > 100) ? (14000.0f / static_cast<float>(usePeak)) : 1.0f;
    if (gain > 16.0f) gain = 16.0f;
    if (gain < 0.25f) gain = 0.25f;

    if (startI2S(SAMPLE_RATE)) {
        int16_t txBuf[256];
        uint32_t idx = 0;
        while (idx < frames) {
            const uint32_t chunk = min<uint32_t>(128U, frames - idx);
            for (uint32_t i = 0; i < chunk; ++i) {
                const int32_t v = sampleAt(idx + i, chOff) - useMean;
                int32_t scaled = static_cast<int32_t>(static_cast<float>(v) * gain);
                if (scaled > 32767) scaled = 32767;
                else if (scaled < -32768) scaled = -32768;
                const int16_t s16 = static_cast<int16_t>(scaled);
                txBuf[i * 2U] = s16;
                txBuf[i * 2U + 1U] = s16;
            }
            g_i2s.write(reinterpret_cast<const uint8_t*>(txBuf), chunk * 4U);
            idx += chunk;
        }
        stopI2S();
        out.ok = true;
    }

    free(rawBuf);
    xSemaphoreGive(g_i2sMux);
    return out.ok;
}

bool audioAcquireI2S(uint32_t timeoutMs) {
    ensureMuxes();
    if (radioIsPlaying()) {
        radioStop();
        delay(140);
    }
    if (!xSemaphoreTake(g_i2sMux, pdMS_TO_TICKS(timeoutMs))) {
        return false;
    }
    stopI2S();
    return true;
}

void audioReleaseI2S() {
    stopI2S();
    xSemaphoreGive(g_i2sMux);
}

bool audioStartMicRx(uint32_t sampleRate) {
    stopI2S();
    setAmpEnabled(false);
#ifdef ESP32_A1S_AUDIOKIT
    a1sCodecPrepareMic(true);
    g_i2s.setPins(PIN_I2S_BCK, PIN_I2S_WS, -1, PIN_MIC_DIN, PIN_I2S_MCLK);
    return g_i2s.begin(I2S_MODE_STD, sampleRate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
#else
    g_i2s.setPins(PIN_I2S_BCK, PIN_I2S_WS, -1, PIN_MIC_DIN);
    return g_i2s.begin(I2S_MODE_STD, sampleRate, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
#endif
}

size_t audioReadMicBytes(uint8_t* dst, size_t maxBytes) {
    return g_i2s.readBytes(reinterpret_cast<char*>(dst), maxBytes);
}

void audioStopMicRx() {
    g_i2s.end();
}

bool audioStartTxStream(uint32_t sampleRate) {
    return startI2S(sampleRate);
}

void audioWriteTxMono16(const int16_t* monoPcm, size_t samples) {
    if (!monoPcm || samples == 0 || !g_i2sRunning) return;
    const uint32_t v = g_volPct;
    const int32_t gainQ12 = static_cast<int32_t>((v * v * 4096UL) / 10000UL);
    int16_t outBuf[256];
    size_t pos = 0;
    while (pos < samples) {
        const size_t n = min<size_t>(128U, samples - pos);
        for (size_t i = 0; i < n; ++i) {
            int32_t s = (static_cast<int32_t>(monoPcm[pos + i]) * gainQ12) >> 12;
            if (s > 32767) s = 32767;
            else if (s < -32768) s = -32768;
            const int16_t s16 = static_cast<int16_t>(s);
            outBuf[i * 2U] = s16;
            outBuf[i * 2U + 1U] = s16;
        }
        g_i2s.write(reinterpret_cast<const uint8_t*>(outBuf), n * 4U);
        pos += n;
    }
}

void audioWriteTxStereo16(const int16_t* stereoPcm, size_t stereoSamples) {
    if (!stereoPcm || stereoSamples == 0 || !g_i2sRunning) return;
    const uint32_t v = g_volPct;
    const int32_t gainQ12 = static_cast<int32_t>((v * v * 4096UL) / 10000UL);
    int16_t outBuf[256];
    size_t pos = 0;
    while (pos < stereoSamples) {
        const size_t n = min<size_t>(256U, stereoSamples - pos) & ~static_cast<size_t>(1U);
        if (n == 0) break;
        for (size_t i = 0; i < n; i += 2U) {
            int32_t l = (static_cast<int32_t>(stereoPcm[pos + i]) * gainQ12) >> 12;
            int32_t r = (static_cast<int32_t>(stereoPcm[pos + i + 1U]) * gainQ12) >> 12;
            if (l > 32767) l = 32767;
            else if (l < -32768) l = -32768;
            if (r > 32767) r = 32767;
            else if (r < -32768) r = -32768;
            const int16_t m = static_cast<int16_t>((l + r) / 2);
            outBuf[i] = m;
            outBuf[i + 1U] = m;
        }
        g_i2s.write(reinterpret_cast<const uint8_t*>(outBuf), n * sizeof(int16_t));
        pos += n;
    }
}

void audioStopTxStream() {
    stopI2S();
}

uint8_t audioGetVolumePct() {
    return g_volPct;
}
#endif
