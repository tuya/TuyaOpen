##
# @file CMakeLists.txt
# @brief StackChan CoreS3 board drivers.
#/

set(MODULE_PATH ${CMAKE_CURRENT_LIST_DIR})
get_filename_component(MODULE_NAME ${MODULE_PATH} NAME)

aux_source_directory(${MODULE_PATH} LIB_SRCS)
set(LIB_PUBLIC_INC ${MODULE_PATH})
list(APPEND LIB_PUBLIC_INC ${CMAKE_SOURCE_DIR}/src/components/peripherals/imu/bmi270)

add_library(${MODULE_NAME})

target_sources(${MODULE_NAME}
    PRIVATE
        ${LIB_SRCS}
    )

target_include_directories(${MODULE_NAME}
    PUBLIC
        ${LIB_PUBLIC_INC}
    )

list(APPEND COMPONENT_LIBS ${MODULE_NAME})
set(COMPONENT_LIBS "${COMPONENT_LIBS}" PARENT_SCOPE)
list(APPEND COMPONENT_PUBINC ${LIB_PUBLIC_INC})
set(COMPONENT_PUBINC "${COMPONENT_PUBINC}" PARENT_SCOPE)