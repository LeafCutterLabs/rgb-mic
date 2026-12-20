cmake_minimum_required(VERSION 3.21)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(PICO_BOARD waveshare_rp2040_zero CACHE STRING "Board")

include(${CMAKE_CURRENT_LIST_DIR}/pico_sdk_import.cmake)

project(rgb_mic_web_test C CXX ASM)

pico_sdk_init()

# Firmware version: bump this for every build handed out. It is shown in the web page header,
# the browser tab title and /mic.json.
set(RGB_MIC_FW_VERSION "v34")
configure_file(${CMAKE_CURRENT_LIST_DIR}/content/index.shtml ${CMAKE_CURRENT_BINARY_DIR}/content/index.shtml @ONLY)

add_executable(rgb_mic_web_test
    src/main.cpp
    src/mode.cpp
    src/micapp.cpp
    src/led_status.cpp
    src/mic.cpp
    src/usb_audio.cpp
    src/usb_descriptors.c
    src/webapp.cpp
    src/ws2812.cpp
    src/ptt.cpp
    src/hidkey.cpp
    src/dhserver.c
    src/dnserver.c
)

pico_generate_pio_header(rgb_mic_web_test ${CMAKE_CURRENT_LIST_DIR}/src/pdm_in.pio)

pico_add_library(rgb_mic_web_test_content NOFLAG)
pico_set_lwip_httpd_content(rgb_mic_web_test_content INTERFACE
    ${CMAKE_CURRENT_BINARY_DIR}/content/index.shtml
)

target_include_directories(rgb_mic_web_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/src
    ${PICO_TINYUSB_PATH}/lib/networking
)
target_sources(rgb_mic_web_test PRIVATE ${PICO_TINYUSB_PATH}/lib/networking/rndis_reports.c)

target_link_libraries(rgb_mic_web_test
    pico_stdlib
    pico_multicore
    hardware_clocks
    hardware_pio
    hardware_dma
    hardware_watchdog
    hardware_flash
    hardware_vreg
    pico_unique_id
    pico_lwip
    pico_lwip_nosys
    pico_lwip_http
    rgb_mic_web_test_content
    tinyusb_device
    tinyusb_board
)

target_compile_definitions(rgb_mic_web_test PRIVATE
    CFG_TUSB_MCU=OPT_MCU_RP2040
    RGB_MIC_FW_VERSION="${RGB_MIC_FW_VERSION}"
)

pico_enable_stdio_uart(rgb_mic_web_test 0)
pico_enable_stdio_usb(rgb_mic_web_test 0)
pico_add_extra_outputs(rgb_mic_web_test)
