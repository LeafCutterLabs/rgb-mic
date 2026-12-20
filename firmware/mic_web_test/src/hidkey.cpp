#include "hidkey.hpp"

#include <cctype>
#include <cstdlib>
#include <cstring>

#include "pico/stdlib.h"
#include "ptt.hpp"
#include "tusb.h"

namespace hidkey {
namespace {

constexpr uint8_t kWisprModifiers = KEYBOARD_MODIFIER_LEFTSHIFT;  // Shift+F18
constexpr uint32_t kStepDelayMs = 18;
constexpr int kMaxSteps = 64;

enum class Op : uint8_t {
    KeyDown,
    KeyUp,
    ModDown,
    ModUp,
    Wait,
    ReleaseAll,
};

struct Step {
    Op op;
    uint8_t code;    // HID keycode or modifier bit
    uint16_t ms;     // wait duration for Op::Wait
};

Step gSteps[kMaxSteps];
int gHead = 0;
int gTail = 0;

uint8_t gHeldMods = 0;
uint8_t gHeldKeys[6] = {0};
bool gLastDictating = false;
uint32_t gNextAtMs = 0;

bool push_step(Op op, uint8_t code, uint16_t ms = 0) {
    const int next = (gHead + 1) % kMaxSteps;
    if (next == gTail) return false;
    gSteps[gHead] = {op, code, ms};
    gHead = next;
    return true;
}

bool send_report() {
    return tud_hid_keyboard_report(0, gHeldMods, gHeldKeys);
}

void add_held_key(uint8_t key) {
    if (key == 0) return;
    for (int i = 0; i < 6; ++i) {
        if (gHeldKeys[i] == key) return;
    }
    for (int i = 0; i < 6; ++i) {
        if (gHeldKeys[i] == 0) {
            gHeldKeys[i] = key;
            return;
        }
    }
}

void remove_held_key(uint8_t key) {
    for (int i = 0; i < 6; ++i) {
        if (gHeldKeys[i] == key) gHeldKeys[i] = 0;
    }
}

bool str_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        if (std::toupper(static_cast<unsigned char>(*a)) != std::toupper(static_cast<unsigned char>(*b))) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

// Resolves a ctrlSCROLL key token into either a modifier bit (isMod=true) or HID keycode.
bool parse_key(const char *tok, bool &isMod, uint8_t &code) {
    isMod = true;
    if (str_eq_ci(tok, "CTRL") || str_eq_ci(tok, "LCTRL") || str_eq_ci(tok, "CONTROL")) {
        code = KEYBOARD_MODIFIER_LEFTCTRL; return true;
    }
    if (str_eq_ci(tok, "RCTRL")) { code = KEYBOARD_MODIFIER_RIGHTCTRL; return true; }
    if (str_eq_ci(tok, "SHIFT") || str_eq_ci(tok, "LSHIFT")) {
        code = KEYBOARD_MODIFIER_LEFTSHIFT; return true;
    }
    if (str_eq_ci(tok, "RSHIFT")) { code = KEYBOARD_MODIFIER_RIGHTSHIFT; return true; }
    if (str_eq_ci(tok, "ALT") || str_eq_ci(tok, "LALT") || str_eq_ci(tok, "OPT")) {
        code = KEYBOARD_MODIFIER_LEFTALT; return true;
    }
    if (str_eq_ci(tok, "RALT")) { code = KEYBOARD_MODIFIER_RIGHTALT; return true; }
    if (str_eq_ci(tok, "WIN") || str_eq_ci(tok, "GUI") || str_eq_ci(tok, "META") ||
        str_eq_ci(tok, "CMD") || str_eq_ci(tok, "SUPER") || str_eq_ci(tok, "LWIN")) {
        code = KEYBOARD_MODIFIER_LEFTGUI; return true;
    }
    if (str_eq_ci(tok, "RWIN") || str_eq_ci(tok, "RGUI")) {
        code = KEYBOARD_MODIFIER_RIGHTGUI; return true;
    }

    isMod = false;
    if (tok[0] != '\0' && tok[1] == '\0') {
        const char ch = static_cast<char>(std::toupper(static_cast<unsigned char>(tok[0])));
        if (ch >= 'A' && ch <= 'Z') { code = static_cast<uint8_t>(HID_KEY_A + (ch - 'A')); return true; }
        if (ch >= '1' && ch <= '9') { code = static_cast<uint8_t>(HID_KEY_1 + (ch - '1')); return true; }
        if (ch == '0') { code = HID_KEY_0; return true; }
        if (ch == '-') { code = HID_KEY_MINUS; return true; }
        if (ch == '=') { code = HID_KEY_EQUAL; return true; }
        if (ch == '[') { code = HID_KEY_BRACKET_LEFT; return true; }
        if (ch == ']') { code = HID_KEY_BRACKET_RIGHT; return true; }
        if (ch == '/') { code = HID_KEY_SLASH; return true; }
        if (ch == ',') { code = HID_KEY_COMMA; return true; }
        if (ch == '.') { code = HID_KEY_PERIOD; return true; }
    }
    if ((tok[0] == 'F' || tok[0] == 'f') && tok[1] >= '1' && tok[1] <= '9') {
        const int n = std::atoi(tok + 1);
        if (n >= 1 && n <= 12) { code = static_cast<uint8_t>(HID_KEY_F1 + (n - 1)); return true; }
        if (n >= 13 && n <= 24) { code = static_cast<uint8_t>(HID_KEY_F13 + (n - 13)); return true; }
    }
    if (str_eq_ci(tok, "ENTER") || str_eq_ci(tok, "RETURN")) { code = HID_KEY_ENTER; return true; }
    if (str_eq_ci(tok, "ESC") || str_eq_ci(tok, "ESCAPE")) { code = HID_KEY_ESCAPE; return true; }
    if (str_eq_ci(tok, "SPACE")) { code = HID_KEY_SPACE; return true; }
    if (str_eq_ci(tok, "TAB")) { code = HID_KEY_TAB; return true; }
    if (str_eq_ci(tok, "BACKSPACE") || str_eq_ci(tok, "BKSP")) { code = HID_KEY_BACKSPACE; return true; }
    if (str_eq_ci(tok, "DELETE") || str_eq_ci(tok, "DEL")) { code = HID_KEY_DELETE; return true; }
    if (str_eq_ci(tok, "UP")) { code = HID_KEY_ARROW_UP; return true; }
    if (str_eq_ci(tok, "DOWN")) { code = HID_KEY_ARROW_DOWN; return true; }
    if (str_eq_ci(tok, "LEFT")) { code = HID_KEY_ARROW_LEFT; return true; }
    if (str_eq_ci(tok, "RIGHT")) { code = HID_KEY_ARROW_RIGHT; return true; }
    if (str_eq_ci(tok, "HOME")) { code = HID_KEY_HOME; return true; }
    if (str_eq_ci(tok, "END")) { code = HID_KEY_END; return true; }
    if (str_eq_ci(tok, "PGUP") || str_eq_ci(tok, "PAGEUP")) { code = HID_KEY_PAGE_UP; return true; }
    if (str_eq_ci(tok, "PGDN") || str_eq_ci(tok, "PAGEDOWN")) { code = HID_KEY_PAGE_DOWN; return true; }
    if (str_eq_ci(tok, "MUTE")) { code = HID_KEY_MUTE; return true; }
    if (str_eq_ci(tok, "VOLUP")) { code = HID_KEY_VOLUME_UP; return true; }
    if (str_eq_ci(tok, "VOLDOWN")) { code = HID_KEY_VOLUME_DOWN; return true; }
    return false;
}

}  // namespace

void tap(uint8_t modifiers, uint8_t keycode) {
    if (keycode == 0) return;
    if (!tud_mounted() || tud_suspended()) return;
    if (modifiers) push_step(Op::ModDown, modifiers);
    push_step(Op::KeyDown, keycode);
    push_step(Op::KeyUp, keycode);
    if (modifiers) push_step(Op::ModUp, modifiers);
}

void run_macro(const char *script) {
    if (!script || !script[0]) return;
    if (!tud_mounted() || tud_suspended()) return;

    const char *p = script;
    bool addedAny = false;
    while (*p) {
        while (*p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',' || *p == ';')) {
            ++p;
        }
        if (!*p) break;
        char token[32];
        int len = 0;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' && *p != ',' && *p != ';') {
            if (len < static_cast<int>(sizeof(token)) - 1) {
                token[len++] = *p;
            }
            ++p;
        }
        token[len] = '\0';

        char *colon = std::strchr(token, ':');
        if (!colon) continue;
        *colon = '\0';
        const char *cmd = token;
        const char *arg = colon + 1;

        if (str_eq_ci(cmd, "WAIT")) {
            int ms = std::atoi(arg);
            if (ms < 0) ms = 0;
            if (ms > 5000) ms = 5000;
            addedAny |= push_step(Op::Wait, 0, static_cast<uint16_t>(ms));
        } else if (str_eq_ci(cmd, "TAP") || str_eq_ci(cmd, "DOWN") || str_eq_ci(cmd, "UP")) {
            bool isMod = false;
            uint8_t code = 0;
            if (!parse_key(arg, isMod, code)) continue;
            if (str_eq_ci(cmd, "TAP")) {
                addedAny |= push_step(isMod ? Op::ModDown : Op::KeyDown, code);
                addedAny |= push_step(isMod ? Op::ModUp : Op::KeyUp, code);
            } else if (str_eq_ci(cmd, "DOWN")) {
                addedAny |= push_step(isMod ? Op::ModDown : Op::KeyDown, code);
            } else {
                addedAny |= push_step(isMod ? Op::ModUp : Op::KeyUp, code);
            }
        }
    }
    if (addedAny) {
        push_step(Op::ReleaseAll, 0);
    }
}

void service() {
    const bool dictating = ptt::dictating();
    if (dictating != gLastDictating) {
        gLastDictating = dictating;
        tap(kWisprModifiers, HID_KEY_F18);
    }
    if (!tud_mounted()) {
        gHead = gTail = 0;
        gHeldMods = 0;
        std::memset(gHeldKeys, 0, sizeof(gHeldKeys));
        return;
    }
    if (gTail == gHead || !tud_hid_ready()) {
        return;
    }
    const uint32_t now = to_ms_since_boot(get_absolute_time());
    if (static_cast<int32_t>(now - gNextAtMs) < 0) {
        return;
    }

    const Step st = gSteps[gTail];
    if (st.op == Op::Wait) {
        gTail = (gTail + 1) % kMaxSteps;
        gNextAtMs = now + st.ms;
        return;
    }

    switch (st.op) {
        case Op::KeyDown:
            add_held_key(st.code);
            break;
        case Op::KeyUp:
            remove_held_key(st.code);
            break;
        case Op::ModDown:
            gHeldMods |= st.code;
            break;
        case Op::ModUp:
            gHeldMods &= static_cast<uint8_t>(~st.code);
            break;
        case Op::ReleaseAll:
            gHeldMods = 0;
            std::memset(gHeldKeys, 0, sizeof(gHeldKeys));
            break;
        case Op::Wait:
            break;
    }

    if (send_report()) {
        gTail = (gTail + 1) % kMaxSteps;
        gNextAtMs = now + kStepDelayMs;
    }
}

}  // namespace hidkey
