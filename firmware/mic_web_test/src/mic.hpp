#pragma once

#include <cstdint>

namespace mic {

constexpr int kWaveSamples = 128;

// Voice processing settings, adjustable at runtime from the web page (not saved to flash).
struct Settings {
    bool agc = true;            // automatic gain on; when off, gain is fixed at maxGainDb
    bool gate = true;           // noise gate on
    float targetDb = -20.0f;    // AGC target speech level, dBFS
    float maxGainDb = 40.0f;    // AGC ceiling (or fixed gain when AGC is off)
    float gateDb = -80.0f;      // lowest level that can open the gate (it also stays 8 dB over the noise floor)
    float gateFloorDb = -20.0f; // how much the closed gate turns things down
    bool humFilter = true;      // notch out 120 Hz mains hum (60 Hz mains, full-wave rectified)
    float gateHoldMs = 320.0f;  // gate stays open this long after speech drops (pauses, word endings)
    float floorMarginDb = 8.0f; // gate also stays this far above the tracked noise floor
    float startGainDb = 20.0f;  // AGC gain at power-up (calibration sets it to your speaking level)
    // Which mic on the shared I2S bus feeds the USB mic: 0 = auto (left if it has data),
    // 1 = left slot (ICS-43434, SEL to GND), 2 = right slot (INMP441, L/R to 3V3).
    // Kept last and a float so v13-v19 saved settings load unchanged (mode.cpp).
    float source = 0.0f;
};

struct Stats {
    uint32_t blocks;        // analysis blocks completed (each ~10.7 ms)
    float rmsDbfs;          // full-band RMS, dB full scale (DC removed)
    float peakDbfs;
    float voiceRmsDbfs;     // after the 100 Hz - 7.5 kHz voice band filter
    float voicePeakDbfs;
    float speechBandDbfs;   // 600 Hz - 3.7 kHz detector level (drives gate and AGC)
    float humDbfs;          // energy the 120 Hz notch removes (or would remove), voice-band dBFS
    float outRmsDbfs;       // what goes to the USB mic, after gain and gate
    float outPeakDbfs;
    float gainDb;           // current AGC gain
    float speechDbfs;       // AGC's running estimate of the speech level
    bool gateOpen;
    float noiseFloorDbfs;   // tracked background level in the voice band
    float gateOpenAtDbfs;   // level that opens the gate right now
    float dspLoadPct;       // core 1 time spent processing, % of the block period
    int32_t dc;             // mean raw sample (24-bit units)
    int32_t minSample;
    int32_t maxSample;
    uint32_t distinctBits;  // OR of XOR between samples, 0 = data stuck
    uint8_t channel;        // 0 = left, 1 = right
    bool otherActive;
    int32_t otherMin;
    int32_t otherMax;
    uint32_t dropped;       // output samples dropped because nobody was reading them
    int16_t wave[kWaveSamples];  // processed output waveform
};

void start();
void stop();  // stop capture and core 1 for good (before writing flash and rebooting)
void latest(Stats &out);

Settings settings();
void set_settings(const Settings &s);

// Host-side controls from the USB audio class (Windows mic volume slider / mute).
void set_host_volume_db(float db);
void set_host_mute(bool mute);
// Push-to-talk mute (ptt.cpp). Muted output is pure digital silence.
void set_button_mute(bool mute);

// Processed 48 kHz mono 16-bit output for USB. Returns samples copied.
int output_available();
int output_peek(int16_t *dst, int max);
void output_consume(int n);
void output_discard_all();

}  // namespace mic
