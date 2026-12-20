#pragma once

namespace board {

// Waveshare RP2040-Zero
constexpr unsigned int ONBOARD_WS2812_PIN = 16;
constexpr unsigned int WS2812_PIO_SM = 0;  // pio0

// 5x SK6812MINI-E daisy-chained on GP12 (through 33 ohm R1):
// LED0..LED3 sit under SW1..SW4 (bottom to top); LED4 sits at the top above the mic.
constexpr unsigned int LED_STRIP_PIN = 12;
constexpr unsigned int LED_STRIP_PIO_SM = 1;  // pio0
constexpr unsigned int LED_STRIP_COUNT = 5;
constexpr float WS2812_FREQUENCY_HZ = 800000.0f;

// 4x Kailh Choc switches (active-low to GND, internal pull-up), bottom (closest to USB) to top (closest to mic):
// Verified against PCB copper traces in hardware/PCB_RP2040mic_2_2026-12-19.dxf:
constexpr unsigned int SW1_PIN = 10;  // Button 1 (bottom, closest to USB) / LED0
constexpr unsigned int SW2_PIN = 9;   // Button 2 / LED1
constexpr unsigned int SW3_PIN = 6;   // Button 3 / LED2
constexpr unsigned int SW4_PIN = 5;   // Button 4 (top, closest to mic) / LED3

// Knowles SPH0641LM4H-1 PDM microphone (SELECT tied to GND)
constexpr unsigned int MIC_DATA_PIN = 13;
constexpr unsigned int MIC_CLK_PIN = 14;
constexpr unsigned int MIC_SAMPLE_RATE = 48000;
constexpr unsigned int MIC_PDM_OSR = 64;  // 3.072 MHz PDM clock

}  // namespace board
