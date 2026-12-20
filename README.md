# RGB MIC

![RGB MIC with four illuminated keys and a glowing mic indicator on an oak tabletop](media/product/RGBmic-oak-textured.png)

I built RGB MIC because the tiny microphone icon at the bottom of my screen was too easy to miss. I wanted to glance at my desk and know whether my mic was live. I also wanted to be able to mute it there and know it would stay muted even if an app turned the computer's microphone input back on.

RGB MIC is a USB-C microphone with a dedicated status light and four programmable keys. **It starts muted.** Tap a key to go live and tap again to mute, or use push-to-talk when you only want the mic open while you're holding a key.

## Demo

![RGB MIC animated demo showing per-key RGB colors, flashing red live indicator, Choc V1 switches, browser configurator, and AI macro JSON import](media/product/RGBmic-demo.gif)

## How mute works

The firmware checks two independent mute settings before sending audio over USB. If either RGB MIC or the computer has muted the mic, the computer receives silence. **Unmuting on the computer leaves the device mute in place.** If you mute only in an app, that app can still unmute itself.

For a clear desk indicator, set the top LED to **When mic is live** and choose **Solid** in the [web configurator](http://192.168.7.1) in Setup mode. The light brightens when the device opens the mic and dims when you mute it. It tells you when the mic is available to apps, not which apps are recording.

The mute runs in firmware and leaves the microphone sensor powered. It only controls RGB MIC. If your computer also has a built-in or webcam microphone, check which input your app is using.

## Hardware overview

A compact USB-C voice microphone and 4-key RGB macropad built around a **Waveshare RP2040-Zero**, **Knowles SPH0641LM4H-1** PDM MEMS microphone, **4× Kailh Choc switches**, and **5× SK6812MINI-E** RGB LEDs — with a built-in zero-install web configurator (`http://192.168.7.1`) for room calibration, button/macro mapping, and LED customization.

## Features
- **USB Voice Microphone (`RGB MIC Voice`)**: 48 kHz 16-bit mono UAC2 microphone (driverless on Windows/macOS/Linux) with real-time RP2040 Core 1 DSP (CIC-4 PDM decimation, 100 Hz HPF, 120 Hz hum notch, 8 kHz LPF, adaptive noise gate, AGC, and peak limiter).
- **Interactive Web Configurator (`http://192.168.7.1`)**:
  - Clickable case line drawing (`v1case.step`) showing all 4 switches and the top mic port with live physical press feedback and a 12-color square popover picker.
  - **Preview on device** toggle to view your actual assigned LED colors/effects live on the hardware while in Setup mode (otherwise all 5 LEDs breathe blue in Setup mode).
  - Separate **Save** (saves to flash and stays in Setup mode) and **Save & use as microphone** (saves and reboots into Mic/Keyboard mode) buttons.
  - Guided ~60-second **Room Calibration** that tunes the noise floor, gate threshold, and speech gain to your room and saves to flash.
- **4× Programmable Choc Switches + Top Mic LED**:
  - Per-button functions: **Mic toggle**, **Mic toggle + hold Wispr (`Shift+F18`)**, **Wispr toggle**, **Push-to-talk**, **Setup mode**, **`ctrlSCROLL`-style Macro scripts** (`TAP:KEY`, `DOWN:KEY`, `UP:KEY`, `WAIT:ms`), or **Off**.
  - Per-LED triggers (`Auto`, `When pushed`, `When mic is live`, `When Wispr is on`, `In setup mode`, `Always on`, `Off`) and effects (`Solid`, `Blink`, `Flash 2 colors`, `Breathe`) + global live **LED Brightness** slider (0%–100%).
- **AI Prompt, QMK/VIA/Vial & JSON Import/Export**:
  - Copy a built-in prompt into any LLM, paste/load RGB MIC JSON, or import a **QMK Configurator / VIA / Vial `.json` / `.vil`** keymap (auto-translates Layer 0 keycodes, nested modifiers, and VIA macros onto Switches 1–4; see [docs/llm_config_prompt.md](docs/llm_config_prompt.md)).
- **Sealed-Case Friendly (No physical `BOOT` button needed)**:
  - **Hold Button 1 + Button 4 for 3 seconds** → LEDs fill up blue `LED0` → `LED3` and toggle between **Setup mode** and **Mic/Keyboard mode**.
  - **Hold Button 1 while plugging in USB** → boots straight into **Setup mode** (`http://192.168.7.1`).
  - **Hold Button 4 while plugging in USB** → boots straight into the **`RPI-RP2` USB flash drive** for UF2 firmware updates.
  - **Web UI → Advanced → Enter Firmware Update (UF2)** → reboots into `RPI-RP2` without unplugging.

## Hardware & Bill of Materials (BOM)

| Qty | Designator | Part | Footprint | LCSC | Role |
|---:|---|---|---|---|---|
| 1 | `U1` | **Waveshare RP2040-Zero** | RP2040-Zero | `C5350143` | MCU + USB-C + onboard WS2812 (`GP16`) |
| 1 | `U3` | **Knowles SPH0641LM4H-1** | 5-pin SMD MEMS | `C497724` | PDM digital MEMS microphone |
| 4 | `SW1`–`SW4` | **Kailh Choc hot-swap sockets** + Choc switches | `CHOC_SWAP_S` | `C5333465` | 4× low-profile mechanical keys |
| 5 | `LED0`–`LED4` | **SK6812MINI-E** reverse-mount RGB LED | 4-pin SMD | `C5149201` | 4× under-switch LEDs + 1× top mic LED |
| 5 | `C1, C3–C6` | **100 nF** ceramic capacitor (`CL05B104KO5NNNC`) | `0402` | `C1525` | 3.3 V mic & 5 V LED decoupling |
| 1 | `C2` | **10 µF** ceramic capacitor (`CL10A106KP8NNNC`) | `0603` | `C19702` | 5 V bulk decoupling for LED chain |
| 1 | `R1` | **33 Ω** resistor (`0402WGF330JTCE`) | `0402` | `C25105` | Series data resistor on `GP12` LED line |

### Mechanical & Manufacturing Files (`hardware/`)
- **Case:** [v1case.step](hardware/v1case.step) (3D-printable enclosure, 31.8 × 114.2 mm)
- **Keycaps:** [keycap.step](hardware/keycap.step) (Choc keycap model)
- **PCB Fab & Assembly:** [Gerber_RP2040mic_PCB_RP2040mic_2_2026-12-20.zip](hardware/Gerber_RP2040mic_PCB_RP2040mic_2_2026-12-20.zip), [BOM_RP2040mic_2026-12-20.csv](hardware/BOM_RP2040mic_2026-12-20.csv), [PickAndPlace_PCB_RP2040mic_2_2026-12-20.csv](hardware/PickAndPlace_PCB_RP2040mic_2_2026-12-20.csv)

## Hardware Pinout
| Component | Pin(s) | Notes |
|---|---|---|
| **SPH0641LM4H-1 PDM Mic** (`U3`) | `CLOCK` → `GP14`, `DATA` → `GP13` | `SELECT` → `GND`, 3.072 MHz (64× OSR) |
| **5× SK6812MINI-E LEDs** | `DIN` → `GP12` (33 Ω) | `LED0`–`LED3` under Buttons 1–4, `LED4` above mic (+ onboard `GP16`) |
| **Button 1** (closest to USB-C) | `GP10` → `GND` | `LED0` |
| **Button 2** | `GP9` → `GND` | `LED1` |
| **Button 3** | `GP6` → `GND` | `LED2` |
| **Button 4** (closest to mic) | `GP5` → `GND` | `LED3` |

## Latest Firmware
- Flash [firmware/v35/rgb_mic_v35_usb_mic.uf2](firmware/v35/rgb_mic_v35_usb_mic.uf2) onto the `RPI-RP2` drive.
- Source and build instructions are in [firmware/mic_web_test/README.md](firmware/mic_web_test/README.md).

## Repository Layout
- `firmware/mic_web_test/` — Pico SDK C/C++ firmware + embedded web configurator (`content/index.shtml`)
- `firmware/v35/` — Latest compiled `.uf2`
- `hardware/` — PCB Gerbers, BOM, Pick-and-Place CSV, case STEP (`v1case.step`), and keycap STEP (`keycap.step`)
- `docs/` — [llm_config_prompt.md](docs/llm_config_prompt.md) (AI prompt & JSON config schema)

## License
Released under [CC0 1.0 Universal](LICENSE) — public domain dedication with no restrictions. Use, modify, sell, or share the firmware, hardware, and docs however you like, no attribution required.
