#include "mode.hpp"

#include <cstring>

#include "hardware/flash.h"
#include "hardware/structs/ioqspi.h"
#include "hardware/structs/sio.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "mic.hpp"
#include "pico/bootrom.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "ptt.hpp"

namespace mode {
namespace {

constexpr uint32_t kScratchMagic = 0x52474D00u;  // "RGM\0" + mode in the low byte
constexpr uint32_t kStoreMagic = 0x524D4943u;    // "RMIC"
constexpr uint32_t kStoreVersion = 8;  // v29 adds global LED brightness (0..100)
constexpr uint32_t kStoreOffset = PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE;  // last 4 KB sector

struct StoreV4 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    mic::Settings settings;
    uint32_t check;
};

struct Store {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    mic::Settings settings;
    ptt::KeyConfig keys;
    uint32_t check;
};

Mode gMode = Mode::Setup;
bool gSaved = false;
bool gFreeze = false;
bool gSwitchPending = false;
bool gBootselPending = false;
Mode gSwitchTo = Mode::Mic;
uint32_t gSwitchAtMs = 0;

uint32_t checksum(const Store &s) {
    const uint8_t *p = reinterpret_cast<const uint8_t *>(&s);
    uint32_t h = 2166136261u;  // FNV-1a over everything before 'check'
    for (size_t i = 0; i < offsetof(Store, check); ++i) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

bool load(mic::Settings &out, ptt::KeyConfig &outKeys) {
    outKeys = ptt::default_keys();
    Store s;
    std::memcpy(&s, reinterpret_cast<const void *>(XIP_BASE + kStoreOffset), sizeof(s));
    if (s.magic == kStoreMagic && s.version == kStoreVersion && s.size == sizeof(Store) &&
        s.check == checksum(s)) {
        out = s.settings;
        outKeys = s.keys;
        return true;
    }
    // Backward compatibility: load v4 store (mic settings only, default keys).
    StoreV4 s4;
    std::memcpy(&s4, reinterpret_cast<const void *>(XIP_BASE + kStoreOffset), sizeof(s4));
    uint32_t h4 = 2166136261u;
    const uint8_t *p4 = reinterpret_cast<const uint8_t *>(&s4);
    for (size_t i = 0; i < offsetof(StoreV4, check); ++i) h4 = (h4 ^ p4[i]) * 16777619u;
    if (s4.magic == kStoreMagic && s4.version == 4 && s4.size == sizeof(StoreV4) && s4.check == h4) {
        out = s4.settings;
        return true;
    }
    return false;
}

// Writes current mic + switch/LED settings to the last 4 KB flash sector while core 1 is paused.
void write_store_to_flash(bool stopCore1ForGood) {
    static uint8_t page[FLASH_SECTOR_SIZE] __attribute__((aligned(4)));
    Store s{};
    s.magic = kStoreMagic;
    s.version = kStoreVersion;
    s.size = sizeof(Store);
    s.settings = mic::settings();
    s.keys = ptt::keys();
    s.check = checksum(s);
    std::memset(page, 0xFF, sizeof(page));
    std::memcpy(page, &s, sizeof(s));

    constexpr size_t kProgramBytes =
        ((sizeof(Store) + FLASH_PAGE_SIZE - 1) / FLASH_PAGE_SIZE) * FLASH_PAGE_SIZE;
    static_assert(kProgramBytes <= FLASH_SECTOR_SIZE, "Store exceeds flash sector");

    if (stopCore1ForGood) {
        mic::stop();  // core 1 and the DMA must be idle: flash is unreadable while it's written
    } else {
        multicore_lockout_start_blocking();
    }
    const uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(kStoreOffset, FLASH_SECTOR_SIZE);
    flash_range_program(kStoreOffset, page, kProgramBytes);
    restore_interrupts(irq);
    if (!stopCore1ForGood) {
        multicore_lockout_end_blocking();
    }
    gSaved = true;
}

// Stops the audio capture for good (we reboot right after), then writes the settings sector.
void save_and_reboot(Mode next) {
    write_store_to_flash(true);
    watchdog_hw->scratch[0] = kScratchMagic | (next == Mode::Mic ? 1u : 2u);
    watchdog_reboot(0, 0, 10);
    while (true) tight_loop_contents();
}

// Reads the BOOT button. The button shares the flash chip-select line, so flash can't be used
// while we look at it: core 1 is paused, interrupts are off and this runs from RAM.
bool __no_inline_not_in_flash_func(read_bootsel_raw)() {
    const uint CS_PIN_INDEX = 1;
    const uint32_t irq = save_and_disable_interrupts();
    hw_write_masked(&ioqspi_hw->io[CS_PIN_INDEX].ctrl,
                    GPIO_OVERRIDE_LOW << IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_LSB,
                    IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_BITS);
    for (volatile int i = 0; i < 100; ++i) {
    }
    const bool pressed = !(sio_hw->gpio_hi_in & (1u << CS_PIN_INDEX));
    hw_write_masked(&ioqspi_hw->io[CS_PIN_INDEX].ctrl,
                    GPIO_OVERRIDE_NORMAL << IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_LSB,
                    IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_BITS);
    restore_interrupts(irq);
    return pressed;
}

bool read_bootsel() {
    multicore_lockout_start_blocking();
    const bool pressed = read_bootsel_raw();
    multicore_lockout_end_blocking();
    return pressed;
}

}  // namespace

void core1_init() { multicore_lockout_victim_init(); }

Mode init(bool forceSetup) {
    gFreeze = watchdog_enable_caused_reboot();
    mic::Settings saved;
    ptt::KeyConfig savedKeys;
    gSaved = load(saved, savedKeys);
    if (gSaved) {
        mic::set_settings(saved);
        ptt::set_keys(savedKeys);
    }
    const uint32_t scratch = watchdog_hw->scratch[0];
    watchdog_hw->scratch[0] = 0;
    if (forceSetup) {
        gMode = Mode::Setup;
    } else if ((scratch & 0xFFFFFF00u) == kScratchMagic && (scratch & 0xFF) == 1) {
        gMode = Mode::Mic;
    } else if ((scratch & 0xFFFFFF00u) == kScratchMagic && (scratch & 0xFF) == 2) {
        gMode = Mode::Setup;
    } else if (gFreeze && (watchdog_hw->scratch[1] == (kScratchMagic | 2u))) {
        // Watchdog recovery while in setup mode: stay in setup mode instead of kicking to mic mode.
        gMode = Mode::Setup;
    } else {
        // Fresh power-up: mic mode once settings exist, otherwise setup.
        gMode = gSaved ? Mode::Mic : Mode::Setup;
    }
    watchdog_hw->scratch[1] = (gMode == Mode::Setup) ? (kScratchMagic | 2u) : 0u;
    return gMode;
}

Mode current() { return gMode; }
extern "C" bool rgb_mic_mode_is_mic(void) { return gMode == Mode::Mic; }
bool settings_were_saved() { return gSaved; }
bool rebooted_after_freeze() { return gFreeze; }

void save_now() {
    // Safe flash save: finish the HTTP response, stop Core 1/DMA cleanly, write flash,
    // and reboot straight back into Setup mode (avoids masking USB IRQs during flash erase).
    request_switch(Mode::Setup);
}

void request_switch(Mode m) {
    gSwitchTo = m;
    gSwitchAtMs = to_ms_since_boot(get_absolute_time()) + 400;
    gSwitchPending = true;
}

void request_bootsel() {
    gSwitchAtMs = to_ms_since_boot(get_absolute_time()) + 300;
    gBootselPending = true;
}

void service() {
    static bool started = false;
    if (!started) {
        // Safety net: if the main loop ever stops, reboot (into the same mode) instead of hanging.
        watchdog_enable(3000, true);
        started = true;
    }
    watchdog_update();

    const uint32_t now = to_ms_since_boot(get_absolute_time());
    if (gBootselPending && static_cast<int32_t>(now - gSwitchAtMs) >= 0) {
        mic::stop();
        reset_usb_boot(0, 0);
    }
    if (gSwitchPending && static_cast<int32_t>(now - gSwitchAtMs) >= 0) {
        save_and_reboot(gSwitchTo);
    }

    // BOOT button: a tap toggles mode (setup -> saves and goes to mic mode).
    // Polled at 5 Hz (instead of 20 Hz) to minimize Core 1 lockouts and USB IRQ masking.
    static uint32_t lastPoll = 0;
    static int held = 0;
    if (now - lastPoll >= 200 && now > 1500) {
        lastPoll = now;
        if (read_bootsel()) {
            ++held;
        } else {
            if (held >= 1 && !gSwitchPending) {
                request_switch(gMode == Mode::Mic ? Mode::Setup : Mode::Mic);
            }
            held = 0;
        }
    }
}

}  // namespace mode
