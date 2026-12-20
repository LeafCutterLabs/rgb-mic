#pragma once

#include <cstdint>

namespace hidkey {

void service();                       // call from the core 0 main loop (mic mode and setup mode)
void tap(uint8_t modifiers, uint8_t keycode);  // queue a single HID key tap
void run_macro(const char *script);   // run a ctrlSCROLL-style macro (TAP/DOWN/UP/WAIT)

}  // namespace hidkey
