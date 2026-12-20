#include "mic.hpp"

#include <cmath>
#include <cstring>

#include "board.hpp"
#include "hardware/dma.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "pdm_in.pio.h"
#include "pico/multicore.h"
#include "mode.hpp"
#include "pico/time.h"

namespace mic {
namespace {

// Each DMA block is 512 PCM samples = 10.7 ms at 48 kHz.
// At 64x PDM oversampling (3.072 MHz clock), each PCM sample is 64 PDM bits = 2 x 32-bit words.
constexpr int kBlockSamples = 512;
constexpr int kWords = (board::MIC_PDM_OSR / 32) * kBlockSamples;  // 1024 words = 4 KB
constexpr float kFullScale24 = 8388608.0f;  // 2^23
constexpr float kFullScale16 = 32768.0f;

// 4th-order CIC decimator (R=64, M=1, N=4) processed 8 PDM bits at a time via byte LUTs.
// DC gain = 64^4 = 2^24, so signed output fits in 26 bits and 32-bit unsigned wrapping is exact.
int8_t gCicS1[256];
int8_t gCicS2[256];
int8_t gCicS3[256];
int16_t gCicS4[256];
uint32_t gCicI1 = 0, gCicI2 = 0, gCicI3 = 0, gCicI4 = 0;
uint32_t gCicD1 = 0, gCicD2 = 0, gCicD3 = 0, gCicD4 = 0;

void init_cic_luts() {
    for (int b = 0; b < 256; ++b) {
        int t1 = 0, t2 = 0, t3 = 0, t4 = 0;
        for (int bit = 7; bit >= 0; --bit) {
            const int x = (b & (1 << bit)) ? 1 : -1;
            t1 += x;
            t2 += t1;
            t3 += t2;
            t4 += t3;
        }
        gCicS1[b] = static_cast<int8_t>(t1);
        gCicS2[b] = static_cast<int8_t>(t2);
        gCicS3[b] = static_cast<int8_t>(t3);
        gCicS4[b] = static_cast<int16_t>(t4);
    }
    gCicI1 = gCicI2 = gCicI3 = gCicI4 = 0;
    gCicD1 = gCicD2 = gCicD3 = gCicD4 = 0;
}

inline void cic_step_byte(uint8_t b, uint32_t &i1, uint32_t &i2, uint32_t &i3, uint32_t &i4) {
    i4 += 8u * i3 + 36u * i2 + 120u * i1 + static_cast<uint32_t>(static_cast<int32_t>(gCicS4[b]));
    i3 += 8u * i2 + 36u * i1 + static_cast<uint32_t>(static_cast<int32_t>(gCicS3[b]));
    i2 += 8u * i1 + static_cast<uint32_t>(static_cast<int32_t>(gCicS2[b]));
    i1 += static_cast<uint32_t>(static_cast<int32_t>(gCicS1[b]));
}

PIO gPio = pio1;
uint gSm = 0;
int gDma[2];
uint32_t gBuf[2][kWords];  // DMA ping-pong: capture never stops, so the mic never sleeps

Stats gStats[2];
volatile int gReady = 0;
spin_lock_t *gLock = nullptr;

Settings gSettings;
volatile float gHostVolumeDb = 0.0f;
volatile bool gHostMute = false;
volatile bool gButtonMute = true;  // push-to-talk: muted until the button says live

int32_t gBlock[kBlockSamples];
int16_t gOutBlock[kBlockSamples];

// Output ring buffer, core 1 writes, core 0 reads (single producer, single consumer).
constexpr int kRingSize = 4096;  // ~85 ms
int16_t gRing[kRingSize];
volatile uint32_t gHead = 0;  // written by core 1
volatile uint32_t gTail = 0;  // written by core 0
volatile uint32_t gDropped = 0;

float to_dbfs(float v, float fs) {
    if (v < 1e-9f) return -144.0f;
    const float db = 20.0f * log10f(v / fs);
    return db < -144.0f ? -144.0f : db;
}

float db_to_lin(float db) { return powf(10.0f, db / 20.0f); }

// 2nd-order RBJ biquad, fixed point Q28 coefficients on 24-bit samples.
struct Biquad {
    int32_t b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    int32_t x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    // Error feedback: the bits the >>28 drops are carried into the next sample. Plain truncation
    // always rounds down, and the high-pass's poles (near DC) amplified that into a constant DC
    // offset of about -64 dBFS. After +40 dB of AGC gain it showed up as a -24 dBFS offset that
    // jumped every time the gate opened or closed (v14 recording). This keeps the error mean at 0.
    int32_t err = 0;
    int32_t step(int32_t x) {
        const int64_t acc = static_cast<int64_t>(b0) * x + static_cast<int64_t>(b1) * x1 +
                            static_cast<int64_t>(b2) * x2 - static_cast<int64_t>(a1) * y1 -
                            static_cast<int64_t>(a2) * y2 + err;
        const int32_t y = static_cast<int32_t>(acc >> 28);
        err = static_cast<int32_t>(acc) & 0x0FFFFFFF;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        return y;
    }
    // Cheaper versions that use the symmetric numerators of each filter type (the Cortex-M0+
    // has no 64-bit multiply, so every product counts): 3-4 multiplies instead of 5.
    inline int32_t finish(int64_t acc, int32_t x) {
        acc -= static_cast<int64_t>(a1) * y1 + static_cast<int64_t>(a2) * y2;
        acc += err;
        const int32_t y = static_cast<int32_t>(acc >> 28);
        err = static_cast<int32_t>(acc) & 0x0FFFFFFF;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        return y;
    }
    inline int32_t step_hp(int32_t x) { return finish(static_cast<int64_t>(b0) * (x - 2 * x1 + x2), x); }
    inline int32_t step_lp(int32_t x) { return finish(static_cast<int64_t>(b0) * (x + 2 * x1 + x2), x); }
    inline int32_t step_notch(int32_t x) {
        return finish(static_cast<int64_t>(b0) * (x + x2) + static_cast<int64_t>(b1) * x1, x);
    }
    inline int32_t step_bp(int32_t x) { return finish(static_cast<int64_t>(b0) * (x - x2), x); }
};

// Narrow notch (RBJ), Q ~5: removes about 30 Hz around freq, leaves the voice alone.
Biquad make_notch(float freq, float rate, float qf) {
    const float w0 = 2.0f * 3.14159265f * freq / rate;
    const float alpha = sinf(w0) / (2.0f * qf);
    const float c = cosf(w0);
    const float a0 = 1.0f + alpha;
    const float q = 268435456.0f;  // 2^28
    Biquad f;
    f.b0 = static_cast<int32_t>(1.0f / a0 * q);
    f.b1 = static_cast<int32_t>(-2.0f * c / a0 * q);
    f.b2 = f.b0;
    f.a1 = f.b1;
    f.a2 = static_cast<int32_t>((1.0f - alpha) / a0 * q);
    return f;
}

// Band-pass (RBJ, 0 dB peak). Centered at 1.5 kHz, Q 0.5: roughly 600 Hz - 3.7 kHz, where both
// normal speech and whispers carry their energy and room rumble / fans / hum mostly don't.
Biquad make_bandpass(float freq, float rate, float qf) {
    const float w0 = 2.0f * 3.14159265f * freq / rate;
    const float alpha = sinf(w0) / (2.0f * qf);
    const float c = cosf(w0);
    const float a0 = 1.0f + alpha;
    const float q = 268435456.0f;  // 2^28
    Biquad f;
    f.b0 = static_cast<int32_t>(alpha / a0 * q);
    f.b1 = 0;
    f.b2 = -f.b0;
    f.a1 = static_cast<int32_t>(-2.0f * c / a0 * q);
    f.a2 = static_cast<int32_t>((1.0f - alpha) / a0 * q);
    return f;
}

Biquad make_biquad(bool highpass, float freq, float rate) {
    const float w0 = 2.0f * 3.14159265f * freq / rate;
    const float alpha = sinf(w0) / (2.0f * 0.7071f);
    const float c = cosf(w0);
    const float a0 = 1.0f + alpha;
    float b0, b1, b2;
    if (highpass) {
        b0 = (1.0f + c) / 2.0f; b1 = -(1.0f + c); b2 = b0;
    } else {
        b0 = (1.0f - c) / 2.0f; b1 = 1.0f - c; b2 = b0;
    }
    const float q = 268435456.0f;  // 2^28
    Biquad f;
    f.b0 = static_cast<int32_t>(b0 / a0 * q);
    f.b1 = static_cast<int32_t>(b1 / a0 * q);
    f.b2 = static_cast<int32_t>(b2 / a0 * q);
    f.a1 = static_cast<int32_t>(-2.0f * c / a0 * q);
    f.a2 = static_cast<int32_t>((1.0f - alpha) / a0 * q);
    return f;
}

Biquad gHighPass;
Biquad gLowPass;
Biquad gHumNotch;
Biquad gDetect;  // speech detector band for the gate/AGC decisions only (not in the audio path)

// Dynamics state (core 1 only)
float gGainDb = 20.0f;       // AGC gain
float gSpeechDb = -60.0f;    // running speech level estimate
float gGateGain = 0.1f;      // smoothed gate gain (linear)
int gGateHold = 0;           // blocks left before the gate closes
int gGateArm = 0;            // consecutive loud blocks while closed
float gNoiseFloorDb = -70.0f; // tracked background level
// Minimum statistics: the floor is the quietest block seen in the last ~3 s (6 windows of ~0.5 s).
// Speech always has short pauses, so this follows steady noise (hum, fans) up and down
// without ever latching onto the voice, and it doesn't care whether the gate is open.
constexpr int kFloorWindows = 6;
constexpr int kFloorWindowBlocks = 47;
float gFloorWinMin[kFloorWindows] = {-70.0f, -70.0f, -70.0f, -70.0f, -70.0f, -70.0f};
float gFloorCurMin = 0.0f;
int gFloorCount = 0;
int gFloorIdx = 0;
float gDspLoad = 0.0f;
float gLimiter = 1.0f;       // peak limiter gain (linear)
int32_t gPrevGain = 0;       // combined output gain at the end of the last block, Q28

void push_output(const int16_t *src, int n) {
    uint32_t head = gHead;
    const uint32_t tail = gTail;
    const uint32_t space = kRingSize - (head - tail);
    if (static_cast<uint32_t>(n) > space) {
        gDropped += n - space;  // reader isn't keeping up (USB not streaming): drop newest
        n = static_cast<int>(space);
    }
    for (int i = 0; i < n; ++i) {
        gRing[(head + i) % kRingSize] = src[i];
    }
    __dmb();
    gHead = head + n;
}

void __no_inline_not_in_flash_func(process_block)(const uint32_t *raw, Stats &s) {
    // 1. Decimate 64x PDM bitstream -> 48 kHz 24-bit signed PCM via 4th-order CIC, and track raw stats.
    uint32_t i1 = gCicI1, i2 = gCicI2, i3 = gCicI3, i4 = gCicI4;
    uint32_t d1 = gCicD1, d2 = gCicD2, d3 = gCicD3, d4 = gCicD4;
    uint32_t rawOr = 0;
    uint32_t rawAnd = 0xFFFFFFFFu;
    uint32_t rawDiff = 0;
    uint32_t prevWord = raw[0];
    int32_t minSample = INT32_MAX;
    int32_t maxSample = INT32_MIN;
    int64_t sum = 0;

    for (int i = 0; i < kBlockSamples; ++i) {
        const uint32_t w0 = raw[2 * i];
        const uint32_t w1 = raw[2 * i + 1];
        rawOr |= w0 | w1;
        rawAnd &= w0 & w1;
        rawDiff |= (w0 ^ w1) | (w0 ^ prevWord);
        prevWord = w1;

        cic_step_byte(static_cast<uint8_t>(w0 >> 24), i1, i2, i3, i4);
        cic_step_byte(static_cast<uint8_t>(w0 >> 16), i1, i2, i3, i4);
        cic_step_byte(static_cast<uint8_t>(w0 >> 8), i1, i2, i3, i4);
        cic_step_byte(static_cast<uint8_t>(w0), i1, i2, i3, i4);
        cic_step_byte(static_cast<uint8_t>(w1 >> 24), i1, i2, i3, i4);
        cic_step_byte(static_cast<uint8_t>(w1 >> 16), i1, i2, i3, i4);
        cic_step_byte(static_cast<uint8_t>(w1 >> 8), i1, i2, i3, i4);
        cic_step_byte(static_cast<uint8_t>(w1), i1, i2, i3, i4);

        const uint32_t c1 = i4 - d1; d1 = i4;
        const uint32_t c2 = c1 - d2; d2 = c1;
        const uint32_t c3 = c2 - d3; d3 = c2;
        const uint32_t c4 = c3 - d4; d4 = c3;
        // Scale [-2^24, +2^24] -> 24-bit signed [-2^23, +2^23]
        const int32_t v = static_cast<int32_t>(c4) >> 1;
        gBlock[i] = v;
        if (v < minSample) minSample = v;
        if (v > maxSample) maxSample = v;
        sum += v;
    }
    gCicI1 = i1; gCicI2 = i2; gCicI3 = i3; gCicI4 = i4;
    gCicD1 = d1; gCicD2 = d2; gCicD3 = d3; gCicD4 = d4;

    const int32_t dc = static_cast<int32_t>(sum / kBlockSamples);
    uint64_t sq = 0;  // sums of squares use the top 16 bits: 32-bit multiplies only
    int32_t peak = 0;
    for (int i = 0; i < kBlockSamples; ++i) {
        const int32_t v = gBlock[i] - dc;
        const int32_t h = v >> 8;
        sq += static_cast<uint32_t>(h * h);
        const int32_t a = v < 0 ? -v : v;
        if (a > peak) peak = a;
    }

    // 2. Voice band filter, in place.
    // Level sums in full 24-bit precision (v12 used the top 16 bits only, which quantized quiet
    // rooms to near zero and made the noise floor read ~15 dB too low).
    uint64_t vsq = 0;
    uint64_t dsq = 0;
    uint64_t hsq = 0;
    int32_t vpeak = 0;
    const bool hum = gSettings.humFilter;
    for (int i = 0; i < kBlockSamples; ++i) {
        const int32_t pre = gHighPass.step_hp(gBlock[i]);
        const int32_t notched = gHumNotch.step_notch(pre);  // always run: also measures the hum
        int32_t v = hum ? notched : pre;
        v = gLowPass.step_lp(v);
        gBlock[i] = v;
        if ((i & 3) == 0) {  // speech detector and hum meter run at 12 kHz: they only need a level
            const int32_t d = gDetect.step_bp(v);
            dsq += static_cast<uint64_t>(static_cast<int64_t>(d) * d);
            const int32_t hm = (pre - notched) >> 4;
            hsq += static_cast<uint64_t>(static_cast<int64_t>(hm) * hm);
        }
        vsq += static_cast<uint64_t>(static_cast<int64_t>(v) * v);
        const int32_t a = v < 0 ? -v : v;
        if (a > vpeak) vpeak = a;
    }
    const float voiceDb = to_dbfs(sqrtf(static_cast<float>(vsq) / kBlockSamples), kFullScale24);
    const float humDb = to_dbfs(sqrtf(static_cast<float>(hsq) / (kBlockSamples / 4)), kFullScale24 / 16.0f);
    // Gate, noise floor and AGC all listen to the speech band (v12): the full voice band is
    // dominated by low rumble in Stick's room, which hid whispers and quiet speech.
    const float speechDb = to_dbfs(sqrtf(static_cast<float>(dsq) / (kBlockSamples / 4)), kFullScale24);

    // 3. Noise gate (decided per block, smoothed per sample).
    //    Opens at the higher of the user's threshold and 10 dB over the tracked noise floor,
    //    only after 2 loud blocks in a row (~21 ms) so single clicks and key taps don't open it,
    //    and stays open while the level is within 4 dB of the open threshold (hysteresis).
    const Settings cfg = gSettings;
    const int holdBlocks = static_cast<int>(cfg.gateHoldMs * (board::MIC_SAMPLE_RATE / 1000.0f) / kBlockSamples + 0.5f);
    float openAt = gNoiseFloorDb + cfg.floorMarginDb;
    if (openAt < cfg.gateDb) openAt = cfg.gateDb;
    bool gateOpen = true;
    if (cfg.gate) {
        if (gGateHold > 0) {
            if (speechDb > openAt - 4.0f) {
                gGateHold = holdBlocks;  // ~320 ms hold so word endings aren't chopped
            } else {
                --gGateHold;
            }
        } else if (speechDb > openAt) {
            if (++gGateArm >= 2) {
                gGateHold = holdBlocks;
                gGateArm = 0;
            }
        } else {
            gGateArm = 0;
        }
        gateOpen = gGateHold > 0;
    }
    // Noise floor (minimum statistics, see above).
    if (gFloorCount == 0 || speechDb < gFloorCurMin) gFloorCurMin = speechDb;
    if (++gFloorCount >= kFloorWindowBlocks) {
        gFloorWinMin[gFloorIdx] = gFloorCurMin;
        gFloorIdx = (gFloorIdx + 1) % kFloorWindows;
        gFloorCount = 0;
    }
    float floorDb = gFloorCount ? gFloorCurMin : 0.0f;
    for (int w = 0; w < kFloorWindows; ++w) {
        if (gFloorWinMin[w] < floorDb) floorDb = gFloorWinMin[w];
    }
    // The quietest of ~280 noisy block levels sits a few dB under the true average noise.
    floorDb += 3.0f;
    if (floorDb < -100.0f) floorDb = -100.0f;
    gNoiseFloorDb = floorDb;
    const float gateTarget = gateOpen ? 1.0f : db_to_lin(cfg.gateFloorDb);

    // 4. AGC: track the speech level only while the gate is open, then steer gain to target.
    if (cfg.agc) {
        if (gateOpen && speechDb > openAt) {
            // Level of the actual (full voice band) audio while speech is detected.
            const float k = voiceDb > gSpeechDb ? 0.15f : 0.02f;  // rise fast, fall slow
            gSpeechDb += (voiceDb - gSpeechDb) * k;
        }
        float want = cfg.targetDb - gSpeechDb;
        if (want > cfg.maxGainDb) want = cfg.maxGainDb;
        if (want < 0.0f) want = 0.0f;
        const float diff = want - gGainDb;
        if (diff < 0.0f) {
            gGainDb += diff < -1.5f ? -1.5f : diff;  // turn down quickly
        } else if (gateOpen) {
            gGainDb += diff > 0.06f ? 0.06f : diff;  // turn up slowly (~5 dB/s), only during speech
        }
    } else {
        gGainDb = cfg.maxGainDb;
    }

    // 5. Apply gain, gate, host volume, peak limiter; convert to 16-bit.
    //    All the decisions are made once per block in float; per sample there is just one
    //    multiply by a gain that ramps linearly across the block (fixed point, Q28).
    const float hostDb = gHostVolumeDb;
    const bool mute = gHostMute;
    const bool buttonMute = gButtonMute;  // fades out over one block (~11 ms) instead of a click
    // Gate gain at the end of this block: opens within the block, closes with ~100 ms decay.
    if (gateTarget > gGateGain) {
        gGateGain = gateTarget;
    } else {
        gGateGain = gateTarget + (gGateGain - gateTarget) * 0.899f;  // exp(-512 / 4800)
    }
    const float gainNoLimit = db_to_lin(gGainDb + hostDb) / 256.0f * gGateGain;  // 24 -> 16 bit
    const float limit = 0.89f * kFullScale16;  // about -1 dBFS
    const float predicted = static_cast<float>(vpeak) * gainNoLimit * gLimiter;
    bool limiting = false;
    if (predicted > limit) {
        gLimiter = limit / (static_cast<float>(vpeak) * gainNoLimit);  // instant attack
        limiting = true;
    } else {
        gLimiter += (1.0f - gLimiter) * 0.1f;  // ~100 ms release
        if (gLimiter > 1.0f) gLimiter = 1.0f;
    }
    float gEnd = mute || buttonMute ? 0.0f : gainNoLimit * gLimiter;
    if (gEnd > 7.9f) gEnd = 7.9f;  // Q28 headroom
    const int32_t gainEnd = static_cast<int32_t>(gEnd * 268435456.0f);
    int32_t g = limiting || mute ? gainEnd : gPrevGain;  // no ramp when we must turn down now
    const int32_t dg = (gainEnd - g) / kBlockSamples;
    uint64_t osq = 0;
    int32_t opeak = 0;
    for (int i = 0; i < kBlockSamples; ++i) {
        g += dg;
        int32_t o = static_cast<int32_t>((static_cast<int64_t>(gBlock[i]) * g) >> 28);
        if (o > 32767) o = 32767;
        if (o < -32768) o = -32768;
        gOutBlock[i] = static_cast<int16_t>(o);
        osq += static_cast<uint32_t>(o * o);
        const int32_t a = o < 0 ? -o : o;
        if (a > opeak) opeak = a;
    }
    gPrevGain = gainEnd;
    push_output(gOutBlock, kBlockSamples);

    // 6. Stats for the web page.
    s.rmsDbfs = to_dbfs(sqrtf(static_cast<float>(sq) / kBlockSamples), kFullScale16);
    s.peakDbfs = to_dbfs(static_cast<float>(peak), kFullScale24);
    s.voiceRmsDbfs = voiceDb;
    s.speechBandDbfs = speechDb;
    s.humDbfs = humDb;
    s.voicePeakDbfs = to_dbfs(static_cast<float>(vpeak), kFullScale24);
    s.outRmsDbfs = to_dbfs(sqrtf(static_cast<float>(osq) / kBlockSamples), kFullScale16);
    s.outPeakDbfs = to_dbfs(static_cast<float>(opeak), kFullScale16);
    s.gainDb = gGainDb;
    s.speechDbfs = gSpeechDb;
    s.gateOpen = gateOpen;
    s.noiseFloorDbfs = gNoiseFloorDb;
    s.gateOpenAtDbfs = openAt;
    s.dspLoadPct = gDspLoad;
    s.dc = dc;
    if (rawOr == 0) {
        s.minSample = 0;
        s.maxSample = 0;
        s.distinctBits = 0;
    } else if (rawAnd == 0xFFFFFFFFu) {
        s.minSample = -1;
        s.maxSample = -1;
        s.distinctBits = 0;
    } else {
        s.minSample = minSample;
        s.maxSample = maxSample;
        s.distinctBits = rawDiff;
    }
    s.channel = 0;
    s.otherActive = false;
    s.otherMin = 0;
    s.otherMax = 0;
    s.dropped = gDropped;
    const int step = kBlockSamples / kWaveSamples;
    for (int i = 0; i < kWaveSamples; ++i) {
        s.wave[i] = gOutBlock[i * step];
    }
}

void core1_main() {
    mode::core1_init();
    int write = 1;
    int cur = 0;
    while (true) {
        while (dma_channel_is_busy(gDma[cur])) {
            tight_loop_contents();
        }
        // Re-arm this channel for when the other one chains back to it (~10.7 ms from now).
        dma_channel_set_write_addr(gDma[cur], gBuf[cur], false);

        Stats &s = gStats[write];
        s.blocks = gStats[write ^ 1].blocks + 1;
        const uint32_t t0 = time_us_32();
        process_block(gBuf[cur], s);
        const float load = static_cast<float>(time_us_32() - t0) * (100.0f * board::MIC_SAMPLE_RATE / kBlockSamples / 1e6f);
        gDspLoad = load > gDspLoad ? load : gDspLoad + (load - gDspLoad) * 0.01f;  // peak-ish

        const uint32_t irq = spin_lock_blocking(gLock);
        gReady = write;
        spin_unlock(gLock, irq);
        write ^= 1;
        cur ^= 1;
    }
}

}  // namespace

void start() {
    std::memset(gStats, 0, sizeof(gStats));
    gStats[0].rmsDbfs = gStats[0].voiceRmsDbfs = gStats[0].outRmsDbfs = -144.0f;
    gLock = spin_lock_init(spin_lock_claim_unused(true));

    gHighPass = make_biquad(true, 100.0f, static_cast<float>(board::MIC_SAMPLE_RATE));
    gLowPass = make_biquad(false, 8000.0f, static_cast<float>(board::MIC_SAMPLE_RATE));
    gGainDb = gSettings.startGainDb;
    gDetect = make_bandpass(1500.0f, static_cast<float>(board::MIC_SAMPLE_RATE) / 4.0f, 0.5f);
    gHumNotch = make_notch(120.0f, static_cast<float>(board::MIC_SAMPLE_RATE), 4.0f);

    init_cic_luts();

    gSm = pio_claim_unused_sm(gPio, true);
    const uint offset = pio_add_program(gPio, &pdm_in_program);

    // Two DMA channels chained into each other, each filling one buffer from the PIO RX FIFO.
    gDma[0] = dma_claim_unused_channel(true);
    gDma[1] = dma_claim_unused_channel(true);
    for (int n = 0; n < 2; ++n) {
        dma_channel_config c = dma_channel_get_default_config(gDma[n]);
        channel_config_set_transfer_data_size(&c, DMA_SIZE_32);
        channel_config_set_read_increment(&c, false);
        channel_config_set_write_increment(&c, true);
        channel_config_set_dreq(&c, pio_get_dreq(gPio, gSm, false));
        channel_config_set_chain_to(&c, gDma[n ^ 1]);
        dma_channel_configure(gDma[n], &c, gBuf[n], &gPio->rxf[gSm], kWords, false);
    }
    dma_channel_start(gDma[0]);
    pdm_in_program_init(gPio, gSm, offset, board::MIC_DATA_PIN, board::MIC_CLK_PIN,
                        board::MIC_SAMPLE_RATE, board::MIC_PDM_OSR);

    multicore_launch_core1(core1_main);
}

void stop() {
    multicore_reset_core1();
    pio_sm_set_enabled(gPio, gSm, false);  // no more DREQs
    dma_channel_abort(gDma[0]);
    dma_channel_abort(gDma[1]);
    dma_channel_abort(gDma[0]);  // in case the first abort let a chain trigger through
}

void latest(Stats &out) {
    const uint32_t irq = spin_lock_blocking(gLock);
    std::memcpy(&out, &gStats[gReady], sizeof(Stats));
    spin_unlock(gLock, irq);
}

Settings settings() { return gSettings; }

void set_settings(const Settings &s) {
    Settings c = s;
    if (c.targetDb > -6.0f) c.targetDb = -6.0f;
    if (c.targetDb < -40.0f) c.targetDb = -40.0f;
    if (c.maxGainDb > 50.0f) c.maxGainDb = 50.0f;
    if (c.maxGainDb < 0.0f) c.maxGainDb = 0.0f;
    if (c.gateDb > -20.0f) c.gateDb = -20.0f;
    if (c.gateDb < -90.0f) c.gateDb = -90.0f;
    if (c.gateFloorDb > 0.0f) c.gateFloorDb = 0.0f;
    if (c.gateFloorDb < -60.0f) c.gateFloorDb = -60.0f;
    if (c.gateHoldMs < 100.0f) c.gateHoldMs = 100.0f;
    if (c.gateHoldMs > 1000.0f) c.gateHoldMs = 1000.0f;
    if (c.startGainDb < 0.0f) c.startGainDb = 0.0f;
    if (c.floorMarginDb < 3.0f) c.floorMarginDb = 3.0f;
    if (c.floorMarginDb > 15.0f) c.floorMarginDb = 15.0f;
    if (c.startGainDb > 50.0f) c.startGainDb = 50.0f;
    c.source = (c.source >= 0.5f && c.source < 1.5f) ? 1.0f : (c.source >= 1.5f && c.source < 2.5f) ? 2.0f : 0.0f;
    gSettings = c;  // core 1 copies it once per block; a torn read only lasts one block
}

void set_host_volume_db(float db) { gHostVolumeDb = db; }
void set_host_mute(bool mute) { gHostMute = mute; }
void set_button_mute(bool mute) { gButtonMute = mute; }

int output_available() { return static_cast<int>(gHead - gTail); }

int output_peek(int16_t *dst, int max) {
    const uint32_t tail = gTail;
    const uint32_t head = gHead;
    __dmb();
    int n = static_cast<int>(head - tail);
    if (n > max) n = max;
    for (int i = 0; i < n; ++i) {
        dst[i] = gRing[(tail + i) % kRingSize];
    }
    return n;
}

void output_consume(int n) {
    __dmb();
    gTail = gTail + n;
}

void output_discard_all() { gTail = gHead; }

}  // namespace mic
