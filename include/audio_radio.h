#pragma once
#include "types.h"
#include <stdint.h>

void radioInit(const DeviceConfig& cfg);
void radioUpdateStations(const DeviceConfig& cfg);
void radioStartTask();

void radioPlay(uint8_t idx);
void radioStop();
void radioToggle();
void radioNext();
void radioPrev();
void radioSetVolume(uint8_t vol);

bool radioIsPlaying();
bool radioCopyState(RadioState& out);
void audioPlayChime();
void audioPlayHourlyChime();

// Unified Audio Source & 1-bit SD_MMC MP3 Player API
bool sdRescan();
void sdPlay(uint16_t idx);
void sdTogglePause();
void sdNext();
void sdPrev();
void sdSetShuffle(bool en);
uint16_t sdGetTrackCount();
bool sdGetTrackName(uint16_t idx, char* out, size_t outLen);

uint8_t audioGetSourceMode();
void audioSetSourceMode(uint8_t mode);
void audioTogglePlayPause();
void audioNextItem();
void audioPrevItem();

#if defined(ESP_MUSE_PROTO) || defined(ESP32_A1S_AUDIOKIT)
struct MicTestResult {
    bool ok;
    char chan[8];
    int32_t peakL;
    int32_t peakR;
    float rmsL;
    float rmsR;
    uint32_t frames;
};
bool audioRunMicEchoTest(MicTestResult& out);

bool audioAcquireI2S(uint32_t timeoutMs = 2500);
void audioReleaseI2S();
bool audioStartMicRx(uint32_t sampleRate = 16000);
size_t audioReadMicBytes(uint8_t* dst, size_t maxBytes);
void audioStopMicRx();
bool audioStartTxStream(uint32_t sampleRate);
void audioWriteTxMono16(const int16_t* monoPcm, size_t samples);
void audioWriteTxStereo16(const int16_t* stereoPcm, size_t stereoSamples);
void audioStopTxStream();
uint8_t audioGetVolumePct();
#endif
