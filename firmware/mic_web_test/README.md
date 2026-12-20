# RGB MIC Firmware (USB Voice Mic + 4-Key RGB Macropad + Web Config)

Pico SDK firmware for a **Waveshare RP2040-Zero** PCB with a **Knowles SPH0641LM4H-1** PDM MEMS microphone, **4× Kailh Choc switches**, and **5× SK6812MINI-E** RGB LEDs.

## Pinout (`src/board.hpp`)
- **SPH0641LM4H-1 PDM Microphone** (`SELECT` tied to `GND`): `CLOCK -> GP14` (3.072 MHz, 64× OSR), `DATA -> GP13`
- **5× SK6812MINI-E LED chain**: `DIN -> GP12` (through 33 Ω): `LED0`–`LED3` under Switches 1–4 (bottom to top), `LED4` at top above mic; onboard LED on `GP16`
- **4× Kailh Choc switches** (active-low to `GND`, internal pull-up):
  - **Switch 1** (bottom, closest to USB-C / `LED0`): `GP10`
  - **Switch 2** (`LED1`): `GP9`
  - **Switch 3** (`LED2`): `GP6`
  - **Switch 4** (top, closest to mic / `LED3`): `GP5`

## USB Modes & Sealed-Case Combos
- **Mic / Keyboard mode** (`PID 0x4A25`, default once saved): UAC2 USB microphone (`RGB MIC Voice`, 48 kHz 16-bit mono) + HID keyboard (Wispr `Shift+F18` & per-key macros).
- **Setup mode** (`PID 0x4A24`): adds USB RNDIS/CDC-ECM network with web configurator at `http://192.168.7.1` (all 5 LEDs breathe blue unless **Preview on device** is checked).
- **Hold Button 1 + Button 4 for 3 s**: LEDs fill blue `LED0` → `LED3` and toggle between Setup mode and Mic mode.
- **Hold Button 1 while plugging in USB**: forces Setup mode immediately.
- **Hold Button 4 while plugging in USB** (or click **Advanced → Enter Firmware Update (UF2)**): boots straight into the `RPI-RP2` USB flash drive for UF2 updates.

## Signal Chain (Core 1, `src/mic.cpp`)
1. PIO PDM capture (`src/pdm_in.pio`) at 3.072 MHz into chained ping-pong DMA buffers.
2. 4th-order CIC decimator (64× OSR, byte-LUT) -> 48 kHz 24-bit signed PCM.
3. 100 Hz high-pass + 120 Hz hum notch + 8 kHz low-pass (Q28 fixed-point biquads).
4. Noise gate + minimum-statistics noise floor tracker + AGC + peak limiter (-1 dBFS).
5. 16-bit output ring buffer -> Core 0 TinyUSB UAC2 audio FIFO.

## Build
```powershell
$env:PATH = "C:\QMK_MSYS\mingw64\bin;" + $env:PATH
cmake -G Ninja -B build -DPICO_SDK_PATH=C:/pico-sdk
ninja -C build
```
Output: `build/rgb_mic_web_test.uf2`
