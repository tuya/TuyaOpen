set(COMMON_PATH ${CMAKE_CURRENT_LIST_DIR})

# add audio source files
file(GLOB_RECURSE AUDIO_SRCS "${COMMON_PATH}/audio/*.c")

# add lcd source files
file(GLOB_RECURSE LCD_SRCS "${COMMON_PATH}/lcd/*.c")
# *_dpi.c adapters use the MIPI-DSI peripheral, which only exists on the
# ESP32-P4. On other targets esp_lcd_mipi_dsi.h / esp_lcd_st7701 are absent,
# so drop them to keep non-P4 display boards compiling.
if(NOT IDF_TARGET STREQUAL "esp32p4")
    list(FILTER LCD_SRCS EXCLUDE REGEX ".*_dpi\\.c$")
endif()
# *_rgb.c adapters use the RGB LCD peripheral (SOC_LCDCAM_RGB_LCD_SUPPORTED),
# which only exists on ESP32-S3 and ESP32-P4.
if(NOT IDF_TARGET STREQUAL "esp32s3" AND NOT IDF_TARGET STREQUAL "esp32p4")
    list(FILTER LCD_SRCS EXCLUDE REGEX ".*_rgb\\.c$")
endif()

# add led source files
file(GLOB_RECURSE LED_SRCS "${COMMON_PATH}/led/*.c")
# The ws1280 driver uses RMT, which esp32c2 lacks (link error on empty
# esp_driver_rmt); the SPI backend driver covers it there.
if(IDF_TARGET STREQUAL "esp32c2")
    list(FILTER LED_SRCS EXCLUDE REGEX ".*ws1280\\.c$")
endif()

# add io_expander source files
file(GLOB_RECURSE IO_EXPANDER_SRCS "${COMMON_PATH}/io_expander/*.c")

# add tp source files
file(GLOB_RECURSE TP_SRCS "${COMMON_PATH}/tp/*.c")

# add button source files
file(GLOB_RECURSE BUTTON_SRCS "${COMMON_PATH}/button/*.c")

# add camera source files — pick the right driver per target:
#   ESP32-P4 : MIPI-CSI (tdd_camera_esp_csi.c)
#   ESP32/S3 : DVP via esp32-camera component (tdd_camera_esp_dvp.c)
if(IDF_TARGET STREQUAL "esp32p4")
    set(CAMERA_SRCS "${COMMON_PATH}/camera/tdd_camera_esp_csi.c")
elseif(IDF_TARGET STREQUAL "esp32s3" OR IDF_TARGET STREQUAL "esp32")
    set(CAMERA_SRCS "${COMMON_PATH}/camera/tdd_camera_esp_dvp.c")
else()
    set(CAMERA_SRCS "")
endif()

set(BOARD_SRC "")
set(BOARD_INC "${COMMON_PATH}")

if (CONFIG_ENABLE_DISPLAY)
    list(APPEND BOARD_SRC
        "${COMMON_PATH}"
        "${LCD_SRCS}"
        "${IO_EXPANDER_SRCS}"
    )

    list(APPEND BOARD_INC
        "${COMMON_PATH}/lcd"
        "${COMMON_PATH}/io_expander"
    )
endif()

if (CONFIG_ENABLE_TP)
    list(APPEND BOARD_SRC
        "${TP_SRCS}"
    )

    list(APPEND BOARD_INC
        "${COMMON_PATH}/tp"
    )
endif()

if (CONFIG_ENABLE_AUDIO)
    list(APPEND BOARD_SRC
        "${AUDIO_SRCS}"
    )

    list(APPEND BOARD_INC
        "${COMMON_PATH}/audio"
    )
endif()

if (CONFIG_ENABLE_LED)
    list(APPEND BOARD_SRC
        "${LED_SRCS}"
    )

    list(APPEND BOARD_INC
        "${COMMON_PATH}/led"
    )
endif()

if (CONFIG_ENABLE_BUTTON)
    list(APPEND BOARD_SRC
        "${BUTTON_SRCS}"
    )

    list(APPEND BOARD_INC
        "${COMMON_PATH}/button"
    )
endif()

if (CONFIG_ENABLE_CAMERA)
    list(APPEND BOARD_SRC
        "${CAMERA_SRCS}"
    )

    list(APPEND BOARD_INC
        "${COMMON_PATH}/camera"
    )
endif()
# IDF-dependent sources are built by the ESP32 adapter, not the portable BSP target.
if (CONFIG_BOARD_CHOICE STREQUAL "M5STACK_STACKCHAN")
    list(APPEND BOARD_SRC
        "${COMMON_PATH}/../M5STACK_STACKCHAN/idf/display.c"
        "${COMMON_PATH}/../M5STACK_STACKCHAN/idf/servo.c"
        "${COMMON_PATH}/../M5STACK_STACKCHAN/idf/infrared.c"
        "${COMMON_PATH}/../M5STACK_STACKCHAN/idf/nfc.c"
        "${COMMON_PATH}/../M5STACK_STACKCHAN/idf/wifi_probe.c"
        "${COMMON_PATH}/../M5STACK_STACKCHAN/idf/audio.c")
    list(APPEND BOARD_INC "${COMMON_PATH}/../M5STACK_STACKCHAN")
endif()
