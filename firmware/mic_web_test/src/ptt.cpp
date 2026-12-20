#include "ptt.hpp"

#include <cstring>

#include "board.hpp"
#include "hidkey.hpp"
#include "mic.hpp"
#include "mode.hpp"
#include "pico/stdlib.h"

namespace ptt {
namespace {

enum class State { Off, On, Wispr };
constexpr uint32_t kDebounceMs = 20;
constexpr uint32_t kHoldMs = 1000;
constexpr unsigned int kPins[4] = {
    board::SW1_PIN,
    board::SW2_PIN,
    board::SW3_PIN,
    board::SW4_PIN,
};

struct Button {
    bool raw = false;
    bool stable = false;
    uint32_t rawSinceMs = 0;
    bool pressing = false;   // for MicAndWispr hold detection
    uint32_t pressMs = 0;
    uint32_t lastPressMs = 0;
};

Button gBtn[4];
KeyConfig gKeys = default_keys();
State gState = State::Off;
constexpr uint32_t kComboHoldMs = 3000;
bool gComboActive = false;
bool gComboFired = false;
uint32_t gComboStartMs = 0;
uint8_t gComboStep = 0;  // 0 = idle, 1..4 = LED0..LED3 progress, 5 = triggered

void apply() { mic::set_button_mute(!live()); }

bool any_hold_pressing() {
    for (int i = 0; i < 4; ++i) {
        if (gBtn[i].pressing) return true;
    }
    return false;
}

bool update_button(int idx, uint32_t now, bool &changed) {
    Button &b = gBtn[idx];
    const bool raw = !gpio_get(kPins[idx]);
    if (raw != b.raw) {
        b.raw = raw;
        b.rawSinceMs = now;
    }
    changed = false;
    if (b.raw != b.stable && now - b.rawSinceMs >= kDebounceMs) {
        b.stable = b.raw;
        changed = true;
    }
    return b.stable;
}

void copy_macro(char *dst, const char *src) {
    std::strncpy(dst, src ? src : "", kMacroLen - 1);
    dst[kMacroLen - 1] = '\0';
}

}  // namespace

KeyConfig default_keys() {
    KeyConfig cfg{};
    // SW1 (GP5, bottom / LED0): Mic toggle + hold 1 s Wispr, Red
    cfg.sw[0].action = static_cast<uint8_t>(Action::MicAndWispr);
    cfg.sw[0].ledTrigger = static_cast<uint8_t>(LedTrigger::Auto);
    cfg.sw[0].ledEffect = static_cast<uint8_t>(LedEffect::Blink);
    cfg.sw[0].r = 239; cfg.sw[0].g = 68; cfg.sw[0].b = 68;
    cfg.sw[0].r2 = 34; cfg.sw[0].g2 = 197; cfg.sw[0].b2 = 94;
    copy_macro(cfg.sw[0].macro, "DOWN:CTRL TAP:C UP:CTRL");

    // SW2 (GP6 / LED1): Wispr hands-free toggle, Cool White
    cfg.sw[1].action = static_cast<uint8_t>(Action::WisprToggle);
    cfg.sw[1].ledTrigger = static_cast<uint8_t>(LedTrigger::Auto);
    cfg.sw[1].ledEffect = static_cast<uint8_t>(LedEffect::Blink);
    cfg.sw[1].r = 207; cfg.sw[1].g = 232; cfg.sw[1].b = 255;
    cfg.sw[1].r2 = 59; cfg.sw[1].g2 = 130; cfg.sw[1].b2 = 246;
    copy_macro(cfg.sw[1].macro, "DOWN:SHIFT TAP:F18 UP:SHIFT");

    // SW3 (GP9 / LED2): Momentary Push-to-Talk, Green
    cfg.sw[2].action = static_cast<uint8_t>(Action::PushToTalk);
    cfg.sw[2].ledTrigger = static_cast<uint8_t>(LedTrigger::Auto);
    cfg.sw[2].ledEffect = static_cast<uint8_t>(LedEffect::Solid);
    cfg.sw[2].r = 34; cfg.sw[2].g = 197; cfg.sw[2].b = 94;
    cfg.sw[2].r2 = 239; cfg.sw[2].g2 = 68; cfg.sw[2].b2 = 68;
    copy_macro(cfg.sw[2].macro, "DOWN:CTRL TAP:V UP:CTRL");

    // SW4 (GP10, top / LED3): Setup / Room calibration mode, Blue
    cfg.sw[3].action = static_cast<uint8_t>(Action::SetupMode);
    cfg.sw[3].ledTrigger = static_cast<uint8_t>(LedTrigger::Auto);
    cfg.sw[3].ledEffect = static_cast<uint8_t>(LedEffect::Solid);
    cfg.sw[3].r = 59; cfg.sw[3].g = 130; cfg.sw[3].b = 246;
    cfg.sw[3].r2 = 207; cfg.sw[3].g2 = 232; cfg.sw[3].b2 = 255;
    copy_macro(cfg.sw[3].macro, "");

    // Top mic LED (LED4): Auto (shows mic status), Warm White
    cfg.micTrigger = static_cast<uint8_t>(LedTrigger::Auto);
    cfg.micEffect = static_cast<uint8_t>(LedEffect::Blink);
    cfg.micR = 255; cfg.micG = 224; cfg.micB = 163;
    cfg.micR2 = 239; cfg.micG2 = 68; cfg.micB2 = 68;
    cfg.brightness = 50;
    return cfg;
}

KeyConfig keys() { return gKeys; }

void set_keys(const KeyConfig &cfg) {
    KeyConfig c = cfg;
    for (int i = 0; i < 4; ++i) {
        if (c.sw[i].action > static_cast<uint8_t>(Action::Disabled)) {
            c.sw[i].action = static_cast<uint8_t>(Action::Disabled);
        }
        if (c.sw[i].ledTrigger > static_cast<uint8_t>(LedTrigger::Off)) {
            c.sw[i].ledTrigger = static_cast<uint8_t>(LedTrigger::Auto);
        }
        if (c.sw[i].ledEffect > static_cast<uint8_t>(LedEffect::Breathe)) {
            c.sw[i].ledEffect = static_cast<uint8_t>(LedEffect::Solid);
        }
        c.sw[i].macro[kMacroLen - 1] = '\0';
        gBtn[i].pressing = false;
    }
    if (c.micTrigger > static_cast<uint8_t>(LedTrigger::Off)) {
        c.micTrigger = static_cast<uint8_t>(LedTrigger::Auto);
    }
    if (c.micEffect > static_cast<uint8_t>(LedEffect::Breathe)) {
        c.micEffect = static_cast<uint8_t>(LedEffect::Solid);
    }
    if (c.brightness > 100) c.brightness = 100;
    gKeys = c;
    apply();
}

void init() {
    for (int i = 0; i < 4; ++i) {
        gpio_init(kPins[i]);
        gpio_set_dir(kPins[i], GPIO_IN);
        gpio_pull_up(kPins[i]);
    }
    apply();
}

void service() {
    const uint32_t now = to_ms_since_boot(get_absolute_time());
    bool dirty = false;

    for (int i = 0; i < 4; ++i) {
        bool changed = false;
        const bool down = update_button(i, now, changed);
        const Action act = static_cast<Action>(gKeys.sw[i].action);

        if (changed && down) {
            gBtn[i].lastPressMs = now ? now : 1;
        }

        if (changed) {
            switch (act) {
                case Action::MicToggle:
                    if (down) {
                        gState = (gState == State::On) ? State::Off : State::On;
                        dirty = true;
                    }
                    break;
                case Action::MicAndWispr:
                    if (down) {
                        if (gState == State::Wispr) {
                            gState = State::Off;
                        } else {
                            gBtn[i].pressing = true;
                            gBtn[i].pressMs = now;
                        }
                    } else if (gBtn[i].pressing) {
                        gBtn[i].pressing = false;
                        gState = (gState == State::On) ? State::Off : State::On;
                    }
                    dirty = true;
                    break;
                case Action::WisprToggle:
                    if (down) {
                        gState = (gState == State::Wispr) ? State::Off : State::Wispr;
                        dirty = true;
                    }
                    break;
                case Action::PushToTalk:
                    dirty = true;
                    break;
                case Action::SetupMode:
                    if (!down && now > 1500) {
                        mode::request_switch(mode::current() == mode::Mode::Mic ? mode::Mode::Setup : mode::Mode::Mic);
                    }
                    break;
                case Action::MacroScript:
                    if (down) {
                        hidkey::run_macro(gKeys.sw[i].macro);
                    }
                    break;
                case Action::Disabled:
                    break;
            }
        }

        if (act == Action::MicAndWispr && gBtn[i].pressing && now - gBtn[i].pressMs >= kHoldMs) {
            gBtn[i].pressing = false;
            gState = State::Wispr;
            dirty = true;
        }
    }

    // Hold SW1 (Button 1) + SW4 (Button 4) together for 3 s to toggle Setup / Mic mode.
    const bool bothHeld = gBtn[0].stable && gBtn[3].stable;
    if (bothHeld) {
        if (!gComboActive) {
            gComboActive = true;
            gComboFired = false;
            gComboStartMs = now;
            gBtn[0].pressing = false;
            gBtn[3].pressing = false;
        }
        const uint32_t heldMs = now - gComboStartMs;
        if (heldMs >= kComboHoldMs) {
            gComboStep = 5;
            if (!gComboFired) {
                gComboFired = true;
                mode::request_switch(mode::current() == mode::Mode::Mic ? mode::Mode::Setup : mode::Mode::Mic);
            }
        } else {
            // 1..4 across 0..3000 ms (750 ms per LED: LED0 -> LED1 -> LED2 -> LED3)
            gComboStep = static_cast<uint8_t>(1u + (heldMs * 4u) / kComboHoldMs);
            if (gComboStep > 4) gComboStep = 4;
        }
    } else {
        gComboActive = false;
        gComboFired = false;
        gComboStep = 0;
    }

    if (dirty) {
        apply();
    }
}

bool momentary() {
    for (int i = 0; i < 4; ++i) {
        if (gBtn[i].stable && static_cast<Action>(gKeys.sw[i].action) == Action::PushToTalk) {
            return true;
        }
    }
    return false;
}

bool live() { return gState != State::Off || any_hold_pressing() || momentary(); }
bool mic_on() { return gState == State::On; }
bool dictating() { return gState == State::Wispr; }
bool pressed(int sw) { return (sw >= 0 && sw < 4) ? gBtn[sw].stable : false; }
uint32_t last_press_ms(int sw) { return (sw >= 0 && sw < 4) ? gBtn[sw].lastPressMs : 0; }
uint8_t combo_progress() { return gComboStep; }

}  // namespace ptt
