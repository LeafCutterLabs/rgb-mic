#pragma once
// Two run modes:
//   Mic mode   - plain USB microphone with the saved settings. No network, no web page.
//   Setup mode - USB network + web page + the microphone, for tuning. Settings are saved to
//                flash when you switch back to mic mode.
// Tapping the BOOT button while the board runs toggles between the modes.
namespace mode {

enum class Mode { Mic, Setup };

// Decide the mode for this boot and load saved settings into mic::. Call before mic::start().
// If forceSetup is true (e.g., Button 1 held at plug-in), always boots into Setup mode.
Mode init(bool forceSetup = false);
Mode current();
bool settings_were_saved();          // settings came from flash this boot
bool rebooted_after_freeze();        // last reset was the watchdog catching a hang

// Save current mic + switch/LED settings to flash immediately without rebooting.
void save_now();

// Ask to save settings and reboot into the given mode (done from service(), a moment later
// so the web reply can still go out).
void request_switch(Mode m);

// Reboot into the RP2040 USB mass-storage bootloader (RPI-RP2) after a short delay.
void request_bootsel();

// Call from the main loop of either mode: feeds the watchdog, polls the BOOT button,
// carries out a requested switch.
void service();

// Mark core 1 as pausable (call at the start of core 1's main).
void core1_init();

}  // namespace mode
