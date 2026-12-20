// Mic mode: a plain USB microphone (UAC2 only), no network or web page.
#include "micapp.hpp"

#include "board.hpp"
#include "led_status.hpp"
#include "mode.hpp"
#include "tusb.h"
#include "usb_audio.hpp"
#include "ws2812.hpp"

namespace micapp {

void run() {
    ws2812::init();
    ws2812::set_rgb(0, 0, 0);
    tusb_rhport_init_t dev_init{};
    dev_init.role = TUSB_ROLE_DEVICE;
    dev_init.speed = TUSB_SPEED_AUTO;
    tusb_init(BOARD_TUD_RHPORT, &dev_init);

    while (true) {
        mode::service();
        tud_task();
        usb_audio::task();
        led_status::update(false);
    }
}

}  // namespace micapp
