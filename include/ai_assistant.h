#pragma once
#include "types.h"
#include <stdint.h>

struct AiDeviceAction {
    bool valid;
    char cmd[24];
    char arg1[48];
    int16_t num1;
    int16_t num2;
    int8_t flag;
};

enum class AiJobKind : uint8_t {
    NONE = 0,
    PTT_VOICE,
    UPLOADED_AUDIO,
    TEXT_ASK,
    BRIEFING,
    HOURLY
};

void aiInit(const DeviceConfig& cfg);
void aiUpdateConfig(const DeviceConfig& cfg);
void aiUpdateContext(const DeviceConfig& cfg);
void aiStartTask();

void aiStartRecording();
void aiStopRecording(bool sendToApi);
void aiCancel();

bool aiAskText(const char* text);
bool aiAskAudioBuffer(uint8_t* audioBuf, size_t audioLen, const char* mimeType);
bool aiTriggerBriefing(const char* briefingPrompt, const char* fallbackText, uint8_t speakVolumePct = 70);
bool aiTriggerHourly(uint8_t hour, uint8_t minute);
bool aiPollDeviceAction(AiDeviceAction& out);
AiJobKind aiGetLastCompletedJob(uint32_t& completedAtMsOut);

bool aiCopyState(AiState& out);
AiStatus aiGetStatus();
uint8_t aiGetAudioLevel();
bool aiRunSelfTest(String& reportJsonOut,
                   const char* overrideModel = nullptr,
                   uint32_t timeoutMs = 25000,
                   const char* thinkingLevel = "none",
                   bool testTts = false);
