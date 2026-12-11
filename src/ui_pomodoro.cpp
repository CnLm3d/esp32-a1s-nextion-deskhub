#include "ui_pomodoro.h"
#include <Arduino.h>

void uiPomodoroInit(PomodoroState& st) {
    st.running = false;
    st.onBreak = false;
    st.longPreset = false;
    st.roundCount = 1;
    st.totalSec = 25 * 60;
    st.remainingSec = st.totalSec;
    st.lastTickMs = millis();
}

bool uiPomodoroTick(PomodoroState& st, uint32_t nowMs) {
    if (!st.running) return false;
    if ((nowMs - st.lastTickMs) < 1000) return false;
    st.lastTickMs += 1000;
    if ((nowMs - st.lastTickMs) > 2000) st.lastTickMs = nowMs;

    if (st.remainingSec > 0) {
        --st.remainingSec;
        return true;
    }

    st.onBreak = !st.onBreak;
    if (!st.onBreak) {
        st.roundCount = (st.roundCount % 4) + 1;
        st.totalSec = st.longPreset ? (50 * 60) : (25 * 60);
    } else {
        st.totalSec = st.longPreset ? (10 * 60) : (5 * 60);
    }
    st.remainingSec = st.totalSec;
    return true;
}
