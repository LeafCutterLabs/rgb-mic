if (NOT DEFINED PICO_SDK_PATH)
    if (DEFINED ENV{PICO_SDK_PATH})
        set(PICO_SDK_PATH "$ENV{PICO_SDK_PATH}")
    else()
        set(PICO_SDK_PATH "C:/pico-sdk")
    endif()
endif()

include(${PICO_SDK_PATH}/external/pico_sdk_import.cmake)
