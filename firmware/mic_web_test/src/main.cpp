#include "board.hpp"
#include "mic.hpp"
#include "micapp.hpp"
#include "mode.hpp"
#include "ptt.hpp"
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include "pico/bootrom.h"
#include "pico/stdlib.h"
#include "webapp.hpp"

int main() {
    // Hold Button 4 (SW4, top switch closest to mic) while plugging in -> RPI-RP2 USB flash drive.
    // Checked before clock/USB/audio init so recovery works even if later code ever has an issue.
    gpio_init(board::SW4_PIN);
    gpio_set_dir(board::SW4_PIN, GPIO_IN);
    gpio_pull_up(board::SW4_PIN);
    gpio_init(board::SW1_PIN);
    gpio_set_dir(board::SW1_PIN, GPIO_IN);
    gpio_pull_up(board::SW1_PIN);
    sleep_ms(5);
    if (!gpio_get(board::SW4_PIN)) {
        reset_usb_boot(0, 0);
    }
    const bool forceSetup = !gpio_get(board::SW1_PIN);

    // 200 MHz (RP2040 is qualified for this at 1.15 V) for DSP headroom; v11 ran out at 125 MHz.
    vreg_set_voltage(VREG_VOLTAGE_1_15);
    sleep_ms(2);
    set_sys_clock_khz(200000, true);
    stdio_init_all();

    const mode::Mode m = mode::init(forceSetup);  // also loads saved settings
    ptt::init();  // muted until the push-to-talk button says live
    mic::start();
    if (m == mode::Mode::Mic) {
        micapp::run();
    } else {
        webapp::run();
    }
    return 0;
}
