#pragma once

namespace usb_audio {

// Call often from the main loop: feeds processed mic samples into the USB audio FIFO.
void task();

// True while the host has the microphone open (alt setting 1).
bool streaming();
bool host_muted();  // Windows has this mic muted (Sound settings / mic mute)

}  // namespace usb_audio
