#include "ws2812.hpp"

#include "board.hpp"
#include "hardware/clocks.h"
#include "hardware/pio.h"
#include "ws2812.pio.h"

namespace ws2812 {
namespace {

PIO gPio = pio0;
bool gInitialized = false;

uint32_t pack_rgb(uint8_t red, uint8_t green, uint8_t blue) {
    return (static_cast<uint32_t>(green) << 16u) |
           (static_cast<uint32_t>(red) << 8u) |
           static_cast<uint32_t>(blue);
}

}  // namespace

void init() {
    if (gInitialized) {
        return;
    }

    const uint offset = pio_add_program(gPio, &ws2812_program);
    // Same program on two state machines: the onboard LED (GP16) and the 5-LED SK6812MINI-E chain (GP12).
    const uint pins[2] = {board::ONBOARD_WS2812_PIN, board::LED_STRIP_PIN};
    const uint sms[2] = {board::WS2812_PIO_SM, board::LED_STRIP_PIO_SM};
    const float cyclesPerBit = static_cast<float>(ws2812_T1 + ws2812_T2 + ws2812_T3);
    const float clockDiv = static_cast<float>(clock_get_hz(clk_sys)) / (board::WS2812_FREQUENCY_HZ * cyclesPerBit);
    for (int i = 0; i < 2; ++i) {
        pio_gpio_init(gPio, pins[i]);
        pio_sm_set_consecutive_pindirs(gPio, sms[i], pins[i], 1, true);
        pio_sm_config config = ws2812_program_get_default_config(offset);
        sm_config_set_sideset_pins(&config, pins[i]);
        sm_config_set_out_shift(&config, false, true, 24);
        sm_config_set_fifo_join(&config, PIO_FIFO_JOIN_TX);
        sm_config_set_clkdiv(&config, clockDiv);
        pio_sm_init(gPio, sms[i], offset, &config);
        pio_sm_set_enabled(gPio, sms[i], true);
    }
    gInitialized = true;
}

void set_rgb(uint8_t red, uint8_t green, uint8_t blue) {
    init();
    const uint32_t word = pack_rgb(red, green, blue) << 8u;
    pio_sm_put_blocking(gPio, board::WS2812_PIO_SM, word);
    for (unsigned int i = 0; i < board::LED_STRIP_COUNT; ++i) {
        pio_sm_put_blocking(gPio, board::LED_STRIP_PIO_SM, word);
    }
}

void set_strip(const Rgb *leds, size_t count, Rgb onboard) {
    init();
    pio_sm_put_blocking(gPio, board::WS2812_PIO_SM, pack_rgb(onboard.r, onboard.g, onboard.b) << 8u);
    const size_t n = count < board::LED_STRIP_COUNT ? count : board::LED_STRIP_COUNT;
    for (size_t i = 0; i < n; ++i) {
        pio_sm_put_blocking(gPio, board::LED_STRIP_PIO_SM, pack_rgb(leds[i].r, leds[i].g, leds[i].b) << 8u);
    }
    for (size_t i = n; i < board::LED_STRIP_COUNT; ++i) {
        pio_sm_put_blocking(gPio, board::LED_STRIP_PIO_SM, 0u);
    }
}

}  // namespace ws2812
