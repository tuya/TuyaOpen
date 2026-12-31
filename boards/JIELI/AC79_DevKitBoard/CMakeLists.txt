##
# @file CMakeLists.txt
# @brief Jieli board library; self-contained like the other platform boards.
#/

# MODULE_PATH
set(MODULE_PATH ${CMAKE_CURRENT_LIST_DIR})

# MODULE_NAME
get_filename_component(MODULE_NAME ${MODULE_PATH} NAME)

# K1 and the speaker mute line are hardwired on this board.
set(console_pins ${CONFIG_JIELI_BOARD_LOG_UART_TX_PIN} ${CONFIG_JIELI_BOARD_LOG_UART_RX_PIN}
                 ${CONFIG_JIELI_BOARD_SERVICE_UART_TX_PIN} ${CONFIG_JIELI_BOARD_SERVICE_UART_RX_PIN})
if(CONFIG_TUYA_UART_CLI_PORT EQUAL 1)
    list(APPEND console_pins ${CONFIG_JIELI_BOARD_UART1_TX_PIN} ${CONFIG_JIELI_BOARD_UART1_RX_PIN})
endif()
foreach(pin IN LISTS console_pins)
    if(CONFIG_ENABLE_JIELI_ADKEY_BUTTON AND pin MATCHES "^(IO_PORTB_0?1|17)$")
        message(FATAL_ERROR "UART conflicts with K1 on PB1. Move the UART or disable ENABLE_JIELI_ADKEY_BUTTON.")
    endif()
    if(CONFIG_ENABLE_AUDIO AND pin MATCHES "^(IO_PORTB_0?2|18)$")
        message(FATAL_ERROR "UART conflicts with speaker mute on PB2. Move the UART or disable ENABLE_AUDIO.")
    endif()
endforeach()

# LIB_SRCS
aux_source_directory(${MODULE_PATH} LIB_SRCS)

# LIB_PUBLIC_INC
set(LIB_PUBLIC_INC ${MODULE_PATH})

########################################
# Target Configure
########################################
add_library(${MODULE_NAME})

target_sources(${MODULE_NAME}
    PRIVATE
        ${LIB_SRCS}
    )

target_include_directories(${MODULE_NAME}
    PRIVATE
        ${LIB_PRIVATE_INC}

    PUBLIC
        ${LIB_PUBLIC_INC}
    )

add_subdirectory(
    "${TOP_SOURCE_DIR}/platform/JIELI/tuyaos/tuyaos_adapter"
    "${CMAKE_CURRENT_BINARY_DIR}/jieli_tuya_adapter"
)

########################################
# Layer Configure
########################################
list(APPEND COMPONENT_LIBS ${MODULE_NAME})
set(COMPONENT_LIBS "${COMPONENT_LIBS}" PARENT_SCOPE)
list(APPEND COMPONENT_PUBINC ${LIB_PUBLIC_INC})
set(COMPONENT_PUBINC "${COMPONENT_PUBINC}" PARENT_SCOPE)
