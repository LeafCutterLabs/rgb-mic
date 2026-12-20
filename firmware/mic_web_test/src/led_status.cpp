#include "led_status.hpp"

#include "board.hpp"
#include "hidkey.hpp"
#include "mic.hpp"
#include "pico/stdlib.h"
#include "ptt.hpp"
#include "usb_audio.hpp"
#include "ws2812.hpp"

namespace led_status {
namespace {

bool gEnabled = true;
bool gPreview = false;
constexpr uint32_t kPressTailMs = 650;  // brief flash tail on press so quick taps visibly animate

ws2812::Rgb scale(uint8_t r, uint8_t g, uint8_t b, uint8_t num, uint8_t den) {
    return {
        static_cast<uint8_t>((static_cast<uint16_t>(r) * num) / den),
        static_cast<uint8_t>((static_cast<uint16_t>(g) * num) / den),
        static_cast<uint8_t>((static_cast<uint16_t>(b) * num) / den),
    };
}

ws2812::Rgb apply_brightness(ws2812::Rgb c, uint8_t pct) {
    if (pct == 0) return {0, 0, 0};
    if (pct >= 100) return c;
    return {
        static_cast<uint8_t>((static_cast<uint16_t>(c.r) * pct + 50u) / 100u),
        static_cast<uint8_t>((static_cast<uint16_t>(c.g) * pct + 50u) / 100u),
        static_cast<uint8_t>((static_cast<uint16_t>(c.b) * pct + 50u) / 100u),
    };
}

ws2812::Rgb render_effect(uint8_t effect, uint8_t r1, uint8_t g1, uint8_t b1,
                          uint8_t r2, uint8_t g2, uint8_t b2, uint32_t now) {
    const ptt::LedEffect eff = static_cast<ptt::LedEffect>(effect);
    switch (eff) {
        case ptt::LedEffect::Solid:
            return scale(r1, g1, b1, 1, 3);
        case ptt::LedEffect::Blink: {
            const bool on = ((now / 260) & 1) == 0;
            return on ? scale(r1, g1, b1, 1, 3) : scale(r1, g1, b1, 1, 24);
        }
        case ptt::LedEffect::Flash2: {
            const bool first = ((now / 220) & 1) == 0;
            return first ? scale(r1, g1, b1, 1, 3) : scale(r2, g2, b2, 1, 3);
        }
        case ptt::LedEffect::Breathe: {
            const uint32_t phase = (now / 12) & 0xFFu;
            const uint32_t tri = phase < 128u ? phase : (255u - phase);  // 0..127
            const uint8_t level = static_cast<uint8_t>(6u + (tri * 80u) / 127u);  // 6..86 out of 255
            return scale(r1, g1, b1, level, 255);
        }
    }
    return scale(r1, g1, b1, 1, 3);
}

bool eval_trigger(ptt::LedTrigger trig, bool autoActive, bool isPressed, uint32_t lastPressMs,
                  bool setupMode, uint32_t now) {
    switch (trig) {
        case ptt::LedTrigger::Auto:    return autoActive;
        case ptt::LedTrigger::Press:   return isPressed || (lastPressMs != 0 && (now - lastPressMs) < kPressTailMs);
        case ptt::LedTrigger::MicLive: return ptt::live();
        case ptt::LedTrigger::Wispr:   return ptt::dictating();
        case ptt::LedTrigger::Setup:   return setupMode;
        case ptt::LedTrigger::Always:  return true;
        case ptt::LedTrigger::Off:     return false;
    }
    return false;
}

}  // namespace

void set_enabled(bool on) { gEnabled = on; }
bool enabled() { return gEnabled; }
void set_preview(bool on) { gPreview = on; }
bool preview() { return gPreview; }

void update(bool setupMode) {
    ptt::service();
    hidkey::service();

    static uint32_t lastMs = 0;
    const uint32_t now = to_ms_since_boot(get_absolute_time());
    if (now - lastMs < 40) {
        return;
    }
    lastMs = now;

    const ptt::KeyConfig kc = ptt::keys();
    const uint8_t bright = kc.brightness;

    // SW1 + SW4 3-second hold progress bar: LED0 -> LED1 -> LED2 -> LED3 -> all blue on trigger
    const uint8_t combo = ptt::combo_progress();
    if (combo > 0) {
        const uint8_t showBright = bright < 25 ? 25 : bright;  // keep progress visible even if dimmed
        const ws2812::Rgb blue = apply_brightness({10, 90, 255}, showBright);
        ws2812::Rgb strip[board::LED_STRIP_COUNT]{};
        for (unsigned int i = 0; i < board::LED_STRIP_COUNT; ++i) {
            if (i < combo) strip[i] = blue;
        }
        ws2812::set_strip(strip, board::LED_STRIP_COUNT, combo >= 5 ? blue : ws2812::Rgb{0, 0, 0});
        return;
    }

    if (!gEnabled || bright == 0) {
        ws2812::set_rgb(0, 0, 0);
        return;
    }
    if (setupMode && !gPreview) {
        // Setup / config mode: all 5 LEDs + onboard LED breathe blue, scaled by live brightness
        const ws2812::Rgb b = apply_brightness(
            render_effect(static_cast<uint8_t>(ptt::LedEffect::Breathe), 20, 100, 255, 0, 0, 0, now),
            bright);
        ws2812::set_rgb(b.r, b.g, b.b);
        return;
    }
    static mic::Stats s;
    mic::latest(s);
    if (s.blocks == 0 || s.distinctBits == 0) {
        ws2812::set_rgb(0, 0, ((now / 400) & 1) ? 24 : 0);
        return;
    }
    if (usb_audio::host_muted()) {
        const ws2812::Rgb a = apply_brightness({40, 14, 0}, bright);
        ws2812::set_rgb(a.r, a.g, a.b);  // steady amber: Windows has this mic muted
        return;
    }

    ws2812::Rgb strip[board::LED_STRIP_COUNT];

    // LED0..LED3 (under SW1..SW4)
    for (int i = 0; i < 4; ++i) {
        const ptt::KeySlot &slot = kc.sw[i];
        const ptt::Action act = static_cast<ptt::Action>(slot.action);
        const ptt::LedTrigger trig = static_cast<ptt::LedTrigger>(slot.ledTrigger);
        if (trig == ptt::LedTrigger::Off || (trig == ptt::LedTrigger::Auto && act == ptt::Action::Disabled)) {
            strip[i] = {0, 0, 0};
            continue;
        }
        const bool down = ptt::pressed(i);
        const uint32_t lp = ptt::last_press_ms(i);
        bool autoActive = false;
        switch (act) {
            case ptt::Action::MicToggle:   autoActive = ptt::mic_on(); break;
            case ptt::Action::MicAndWispr: autoActive = ptt::mic_on() || ptt::dictating() || down; break;
            case ptt::Action::WisprToggle: autoActive = ptt::dictating(); break;
            case ptt::Action::PushToTalk:  autoActive = down; break;
            case ptt::Action::SetupMode:   autoActive = setupMode || down; break;
            case ptt::Action::MacroScript: autoActive = down || (lp != 0 && (now - lp) < kPressTailMs); break;
            case ptt::Action::Disabled:    autoActive = false; break;
        }
        const bool active = eval_trigger(trig, autoActive, down, lp, setupMode, now);
        if (active) {
            strip[i] = render_effect(slot.ledEffect, slot.r, slot.g, slot.b, slot.r2, slot.g2, slot.b2, now);
        } else {
            strip[i] = scale(slot.r, slot.g, slot.b, 1, 24);
        }
    }

    // LED4 (top mic LED) + onboard RP2040-Zero LED
    ws2812::Rgb micLed = {0, 0, 0};
    const ptt::LedTrigger mTrig = static_cast<ptt::LedTrigger>(kc.micTrigger);
    if (mTrig != ptt::LedTrigger::Off) {
        const bool anyDown = ptt::pressed(0) || ptt::pressed(1) || ptt::pressed(2) || ptt::pressed(3);
        const bool autoActive = ptt::live() || ptt::dictating();
        const bool active = eval_trigger(mTrig, autoActive, anyDown, 0, setupMode, now);
        if (active) {
            micLed = render_effect(kc.micEffect, kc.micR, kc.micG, kc.micB, kc.micR2, kc.micG2, kc.micB2, now);
        } else {
            micLed = scale(kc.micR, kc.micG, kc.micB, 1, 20);
        }
    }
    strip[4] = micLed;
    for (unsigned int i = 0; i < board::LED_STRIP_COUNT; ++i) {
        strip[i] = apply_brightness(strip[i], bright);
    }
    ws2812::set_strip(strip, board::LED_STRIP_COUNT, strip[4]);
}

}  // namespace led_status
