#pragma once

#include <cstdint>

namespace ptt {

constexpr int kMacroLen = 96;

enum class Action : uint8_t {
    MicToggle = 0,       // Tap toggles mic on/off
    MicAndWispr = 1,     // Tap toggles mic on/off; hold 1 s enters Wispr hands-free
    WisprToggle = 2,     // Tap toggles Wispr hands-free (Shift+F18) directly
    PushToTalk = 3,      // Momentary: mic live while held
    SetupMode = 4,       // Tap toggles Setup (room calibration) / Mic mode
    MacroScript = 5,     // Tap runs ctrlSCROLL-style macro script (TAP/DOWN/UP/WAIT)
    Disabled = 6,        // Switch does nothing
};

enum class LedTrigger : uint8_t {
    Auto = 0,            // Follows the switch's own action (or mic status for LED4)
    Press = 1,           // Active while pressed + brief flash tail
    MicLive = 2,         // Active whenever the microphone is live
    Wispr = 3,           // Active whenever Wispr hands-free is active
    Setup = 4,           // Active in Setup mode
    Always = 5,          // Always active
    Off = 6,             // Always off
};

enum class LedEffect : uint8_t {
    Solid = 0,           // Steady primary color
    Blink = 1,           // Blinks primary color on/off
    Flash2 = 2,          // Alternates primary color and secondary color (e.g. red & green)
    Breathe = 3,         // Smooth breathing pulse in primary color
};

struct KeySlot {
    uint8_t action;           // Action enum value
    uint8_t ledTrigger;       // LedTrigger enum value
    uint8_t ledEffect;        // LedEffect enum value
    uint8_t r, g, b;          // Primary LED color (0..255)
    uint8_t r2, g2, b2;       // Secondary LED color for Flash2 (0..255)
    char macro[kMacroLen];    // Null-terminated macro script (when action == MacroScript)
};

struct KeyConfig {
    KeySlot sw[4];            // SW1 (GP5, bottom) .. SW4 (GP10, top)
    uint8_t micTrigger;       // LedTrigger for top mic LED (LED4)
    uint8_t micEffect;        // LedEffect for top mic LED (LED4)
    uint8_t micR, micG, micB;
    uint8_t micR2, micG2, micB2;
    uint8_t brightness;       // Global LED brightness 0..100 (%)
};

KeyConfig default_keys();
KeyConfig keys();
void set_keys(const KeyConfig &cfg);

void init();
void service();             // call often from the core 0 main loop
bool live();                // audio is going to the computer
bool mic_on();              // latched On state (chat)
bool dictating();           // Wispr hands-free state
bool momentary();           // any PushToTalk switch is currently held
bool pressed(int sw);       // debounced state of switch 0..3 (SW1..SW4)
uint32_t last_press_ms(int sw);  // boot ms when switch was last pressed (for flash tail)
uint8_t combo_progress();   // 0 when idle, 1..5 while holding SW1+SW4 for 3 s to toggle Setup mode

}  // namespace ptt
