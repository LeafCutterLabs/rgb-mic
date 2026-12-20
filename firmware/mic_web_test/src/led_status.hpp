#pragma once
// Status light: the onboard LED and the LED in the push-to-talk button show the same thing.
//   Dim white:         mic off
//   Flashing red:      mic on (button tap), your voice goes to any app
//   Flashing cyan:     Wispr Flow hands-free (button held 1 s); any press ends it
//   Steady amber:      Windows has this mic muted (overrides the above)
//   Setup mode:        blue instead of white; flashes alternate with blue
//   Blinking blue:     no usable mic data
namespace led_status {
void set_enabled(bool on);
bool enabled();
void set_preview(bool on);  // when true in setup mode, show assigned LED colors instead of breathing blue
bool preview();
void update(bool setupMode);  // also services the push-to-talk button; call every loop
}
