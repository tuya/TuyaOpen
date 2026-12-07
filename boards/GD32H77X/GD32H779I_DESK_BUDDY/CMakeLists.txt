##
# @file CMakeLists.txt
# @brief GD32H779I DESK BUDDY board component.
#/

set(MODULE_PATH ${CMAKE_CURRENT_LIST_DIR})
get_filename_component(MODULE_NAME ${CMAKE_CURRENT_SOURCE_DIR} NAME)

set(LIB_SRCS
    "${MODULE_PATH}/board_com_api.c"
    "${MODULE_PATH}/tdd_power_deskbuddy.c"
)
if(CONFIG_ENABLE_GD32H779I_LED_WS2812_GPIO STREQUAL "y")
    list(APPEND LIB_SRCS "${MODULE_PATH}/tdd_led_ws2812_gpio.c")
endif()
set(LIB_PUBLIC_INC ${MODULE_PATH})

add_library(${MODULE_NAME})

target_sources(${MODULE_NAME}
    PRIVATE
        ${LIB_SRCS}
    )

# Some board sources access the vendor peripheral registers directly.
if(TOS_PROJECT_CHIP STREQUAL "GD32H77EIW")
    target_compile_definitions(${MODULE_NAME} PRIVATE GD32H77EXW)
elseif(TOS_PROJECT_CHIP STREQUAL "GD32H779IW")
    target_compile_definitions(${MODULE_NAME} PRIVATE GD32H779XW)
endif()

target_include_directories(${MODULE_NAME}
    PRIVATE
        ${LIB_PRIVATE_INC}
        ${TOP_SOURCE_DIR}/platform/GD32H77X/gd32h77x_os/gd32/CMSIS
        ${TOP_SOURCE_DIR}/platform/GD32H77X/gd32h77x_os/gd32/CMSIS/GD/GD32H77x_78x/Include
        ${TOP_SOURCE_DIR}/platform/GD32H77X/gd32h77x_os/gd32/GD32H77x_78x_standard_peripheral/Include
        ${TOP_SOURCE_DIR}/platform/GD32H77X/gd32h77x_os/gd32/include

    PUBLIC
        ${LIB_PUBLIC_INC}
    )

list(APPEND COMPONENT_LIBS ${MODULE_NAME})
set(COMPONENT_LIBS "${COMPONENT_LIBS}" PARENT_SCOPE)
list(APPEND COMPONENT_PUBINC ${LIB_PUBLIC_INC})
set(COMPONENT_PUBINC "${COMPONENT_PUBINC}" PARENT_SCOPE)
