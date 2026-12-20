#pragma once

#include <cstddef>
#include <cstdint>

namespace ws2812 {

struct Rgb {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

void init();
void set_rgb(uint8_t red, uint8_t green, uint8_t blue);
void set_strip(const Rgb *leds, size_t count, Rgb onboard);

}  // namespace ws2812
