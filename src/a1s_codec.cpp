#include "a1s_codec.h"
#include "config.h"
#include <Arduino.h>
#include <Wire.h>

namespace {

constexpr uint8_t ES8388_ADDR = 0x10;
constexpr uint8_t AC101_ADDR  = 0x1A;

A1sCodecInfo g_info{
    A1sCodecType::NONE, 0, -1, -1, false, false, A1sMicInput::LINE_2
};

bool writeReg8(uint8_t addr, uint8_t reg, uint8_t val) {
    Wire.beginTransmission(addr);
    Wire.write(reg);
    Wire.write(val);
    return (Wire.endTransmission() == 0);
}

bool writeReg16(uint8_t addr, uint8_t reg, uint16_t val) {
    Wire.beginTransmission(addr);
    Wire.write(reg);
    Wire.write(static_cast<uint8_t>((val >> 8) & 0xFF));
    Wire.write(static_cast<uint8_t>(val & 0xFF));
    return (Wire.endTransmission() == 0);
}

bool probeAddr(uint8_t addr) {
    Wire.beginTransmission(addr);
    return (Wire.endTransmission() == 0);
}

bool initEs8388() {
    // Soft reset and baseline clock/power config
    bool ok = true;
    ok &= writeReg8(ES8388_ADDR, 0x00, 0x80); // ChipControl1: soft reset
    delay(10);
    ok &= writeReg8(ES8388_ADDR, 0x00, 0x12); // ChipControl1: VMID=500k, SameFs=1
    ok &= writeReg8(ES8388_ADDR, 0x01, 0x50); // ChipControl2: ESP-ADF ref/analog power
    ok &= writeReg8(ES8388_ADDR, 0x02, 0xF3); // ChipPower: power down ADC/DAC during config
    ok &= writeReg8(ES8388_ADDR, 0x08, 0x00); // MasterMode: Slave I2S, MCLK not divided
    ok &= writeReg8(ES8388_ADDR, 0x2B, 0x80); // Same LRCK for DAC and ADC

    // DAC configuration: 16-bit I2S Philips, soft ramp, unmuted
    ok &= writeReg8(ES8388_ADDR, 0x04, 0x00); // DACPower: mute outputs while configuring
    ok &= writeReg8(ES8388_ADDR, 0x17, 0x18); // DACControl1: 16-bit I2S
    ok &= writeReg8(ES8388_ADDR, 0x18, 0x02); // DACControl2: MCLK/Fs=256 (single speed)
    ok &= writeReg8(ES8388_ADDR, 0x19, 0x00); // DACControl3: unmute DAC
    ok &= writeReg8(ES8388_ADDR, 0x1A, 0x00); // LDACVol: 0 dB
    ok &= writeReg8(ES8388_ADDR, 0x1B, 0x00); // RDACVol: 0 dB

    // Output mixers: route LDAC->LMIX and RDAC->RMIX at 0 dB
    ok &= writeReg8(ES8388_ADDR, 0x27, 0xB8); // DACControl17: LI2LO=1, LD2LO=1
    ok &= writeReg8(ES8388_ADDR, 0x2A, 0xB8); // DACControl20: RI2RO=1, RD2RO=1

    // ADC configuration (onboard mics / line-in)
    ok &= writeReg8(ES8388_ADDR, 0x09, 0x88); // ADCControl1: +24 dB Mic PGA L & R
    ok &= writeReg8(ES8388_ADDR, 0x0A, (g_info.micInput == A1sMicInput::LINE_2) ? 0x50 : 0x00); // LIN2/RIN2 or LIN1/RIN1
    ok &= writeReg8(ES8388_ADDR, 0x0B, 0x02); // ADCControl3: V2.2 A237 onboard mic routing
    ok &= writeReg8(ES8388_ADDR, 0x0C, 0x0C); // ADCControl4: 16-bit I2S Philips
    ok &= writeReg8(ES8388_ADDR, 0x0D, 0x02); // ADCControl5: MCLK/Fs=256
    ok &= writeReg8(ES8388_ADDR, 0x0F, 0x00); // ADCControl7: unmute ADC
    ok &= writeReg8(ES8388_ADDR, 0x10, 0x00); // LADCVOL: 0 dB
    ok &= writeReg8(ES8388_ADDR, 0x11, 0x00); // RADCVOL: 0 dB
    ok &= writeReg8(ES8388_ADDR, 0x12, 0x00); // ALCControl1: off so full +24dB PGA applies

    // Power up DAC & ADC paths + enable both LOUT1/ROUT1 (headphone) & LOUT2/ROUT2 (speaker amp)
    ok &= writeReg8(ES8388_ADDR, 0x02, 0x00); // ChipPower: all up
    ok &= writeReg8(ES8388_ADDR, 0x03, 0x00); // ADCPower: MICBIAS ON + ADC & AIN powered up
    ok &= writeReg8(ES8388_ADDR, 0x04, 0x3C); // DACPower: LOUT1+ROUT1+LOUT2+ROUT2 enabled

    // Default analog output gain (~0 dB / comfortable headroom: 0x1E = 0 dB, 0x21 = +4.5 dB max clean)
    ok &= writeReg8(ES8388_ADDR, 0x2E, 0x1E); // LOUT1Vol
    ok &= writeReg8(ES8388_ADDR, 0x2F, 0x1E); // ROUT1Vol
    ok &= writeReg8(ES8388_ADDR, 0x30, 0x1E); // LOUT2Vol
    ok &= writeReg8(ES8388_ADDR, 0x31, 0x1E); // ROUT2Vol
    return ok;
}

bool initAc101() {
    bool ok = true;
    ok &= writeReg16(AC101_ADDR, 0x00, 0x0100); // Reset
    delay(15);
    ok &= writeReg16(AC101_ADDR, 0x04, 0x8008); // I2S1CLK_CTRL
    ok &= writeReg16(AC101_ADDR, 0x05, 0x0000); // I2S1_SDOUT_CTRL
    ok &= writeReg16(AC101_ADDR, 0x06, 0x0000); // I2S1_SDIN_CTRL
    ok &= writeReg16(AC101_ADDR, 0x07, 0x8000); // I2S1_MXR_SRC
    ok &= writeReg16(AC101_ADDR, 0x10, 0x0000); // I2S1_VOL_CTRL1
    ok &= writeReg16(AC101_ADDR, 0x14, 0x1A00); // DAC_DIG_CTRL
    ok &= writeReg16(AC101_ADDR, 0x40, 0x0000); // ADC_DIG_CTRL
    ok &= writeReg16(AC101_ADDR, 0x4C, 0x001F); // OMIXER_DACA_CTRL
    ok &= writeReg16(AC101_ADDR, 0x50, 0x0C3A); // HPOUT_CTRL
    ok &= writeReg16(AC101_ADDR, 0x52, 0x0240); // SPKOUT_CTRL
    return ok;
}

bool tryBus(int8_t sda, int8_t scl) {
    Wire.end();
    delay(5);
    Wire.begin(sda, scl, 100000UL);
    delay(10);
    if (probeAddr(ES8388_ADDR)) {
        g_info.type = A1sCodecType::ES8388;
        g_info.i2cAddr = ES8388_ADDR;
        g_info.sdaPin = sda;
        g_info.sclPin = scl;
        g_info.initialized = initEs8388();
        return g_info.initialized;
    }
    if (probeAddr(AC101_ADDR)) {
        g_info.type = A1sCodecType::AC101;
        g_info.i2cAddr = AC101_ADDR;
        g_info.sdaPin = sda;
        g_info.sclPin = scl;
        g_info.initialized = initAc101();
        return g_info.initialized;
    }
    return false;
}

} // namespace

bool a1sCodecInit() {
    pinMode(PIN_AMP_EN, OUTPUT);
    digitalWrite(PIN_AMP_EN, LOW);
    pinMode(PIN_HP_DET, INPUT); // GPIO 39 input-only
    g_info.headphoneInserted = (digitalRead(PIN_HP_DET) == LOW);

    if (g_info.initialized) {
        return true;
    }

    if (!tryBus(A1S_I2C_SDA_PIN, A1S_I2C_SCL_PIN)) {
        tryBus(A1S_I2C_ALT_SDA, A1S_I2C_ALT_SCL);
    }

    Serial.printf("[A1S] codec=%s addr=0x%02X sda=%d scl=%d hp=%d ok=%d\n",
                  a1sCodecName(),
                  g_info.i2cAddr,
                  static_cast<int>(g_info.sdaPin),
                  static_cast<int>(g_info.sclPin),
                  g_info.headphoneInserted ? 1 : 0,
                  g_info.initialized ? 1 : 0);
    return g_info.initialized;
}

A1sCodecInfo a1sCodecGetInfo() {
    return g_info;
}

const char* a1sCodecName() {
    switch (g_info.type) {
        case A1sCodecType::ES8388: return "ES8388";
        case A1sCodecType::AC101:  return "AC101";
        default:                   return "NONE";
    }
}

bool a1sCodecIsHeadphoneInserted() {
    return (digitalRead(PIN_HP_DET) == LOW);
}

void a1sCodecSetAmp(bool enable) {
    g_info.headphoneInserted = a1sCodecIsHeadphoneInserted();
    // Auto-mute onboard NS4150 speaker amp when 3.5mm headphones are plugged in
    const bool spkOn = enable && !g_info.headphoneInserted;
    digitalWrite(PIN_AMP_EN, spkOn ? HIGH : LOW);
}

bool a1sCodecUpdateHeadphoneDetect() {
    const bool nowHp = a1sCodecIsHeadphoneInserted();
    if (nowHp != g_info.headphoneInserted) {
        g_info.headphoneInserted = nowHp;
        return true;
    }
    return false;
}

void a1sCodecSetAnalogVolume(uint8_t pct) {
    if (!g_info.initialized) return;
    pct = constrain(pct, 0, 100);
    if (g_info.type == A1sCodecType::ES8388) {
        // 0..30 (0x00..0x1E = -45dB..0dB, clean headroom without clipping NS4150)
        const uint8_t regVal = (pct == 0) ? 0x00 : static_cast<uint8_t>(6 + (static_cast<uint16_t>(pct) * 24U) / 100U);
        writeReg8(ES8388_ADDR, 0x2E, regVal);
        writeReg8(ES8388_ADDR, 0x2F, regVal);
        writeReg8(ES8388_ADDR, 0x30, regVal);
        writeReg8(ES8388_ADDR, 0x31, regVal);
    } else if (g_info.type == A1sCodecType::AC101) {
        const uint16_t hp = static_cast<uint16_t>((pct * 63U) / 100U) & 0x3FU;
        const uint16_t spk = static_cast<uint16_t>((pct * 31U) / 100U) & 0x1FU;
        writeReg16(AC101_ADDR, 0x50, 0x0C00 | hp);
        writeReg16(AC101_ADDR, 0x52, 0x0200 | spk);
    }
}

void a1sCodecSetMicInput(A1sMicInput input) {
    g_info.micInput = input;
    if (!g_info.initialized) return;
    if (g_info.type == A1sCodecType::ES8388) {
        writeReg8(ES8388_ADDR, 0x0A, (input == A1sMicInput::LINE_2) ? 0x50 : 0x00);
    }
}

bool a1sCodecPrepareMic(bool enableMic) {
    if (!g_info.initialized) return false;
    if (g_info.type == A1sCodecType::ES8388) {
        if (enableMic) {
            writeReg8(ES8388_ADDR, 0x02, 0x00); // Ensure ADC digital block powered
            writeReg8(ES8388_ADDR, 0x03, 0x00); // ADC power ON + MICBIAS ON
            writeReg8(ES8388_ADDR, 0x09, 0x88); // +24 dB Mic PGA
            writeReg8(ES8388_ADDR, 0x0A, (g_info.micInput == A1sMicInput::LINE_2) ? 0x50 : 0x00);
            writeReg8(ES8388_ADDR, 0x0B, 0x02); // V2.2 A237 onboard mic routing
            writeReg8(ES8388_ADDR, 0x0F, 0x00); // ADC unmuted
            writeReg8(ES8388_ADDR, 0x10, 0x00); // LADCVOL 0 dB
            writeReg8(ES8388_ADDR, 0x11, 0x00); // RADCVOL 0 dB
            writeReg8(ES8388_ADDR, 0x12, 0x00); // ALC off
        } else {
            writeReg8(ES8388_ADDR, 0x03, 0x00);
        }
        return true;
    }
    return true;
}
