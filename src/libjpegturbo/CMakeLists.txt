##
# @file CMakeLists.txt
# @brief 
#/
if (CONFIG_ENABLE_LIBJPEGTURBO STREQUAL "y" OR CONFIG_ENABLE_JPEG_ENCODER STREQUAL "y")
# MODULE_PATH
set(MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR})

# MODULE_NAME
get_filename_component(MODULE_NAME ${MODULE_PATH} NAME)

# LIB_SRCS
# Root source files
file(GLOB ROOT_SRCS "${MODULE_PATH}/src/*.c")

# md5 source files
file(GLOB MD5_SRCS "${MODULE_PATH}/src/md5/*.c")

# Combine all source files
set(LIB_SRCS
    ${ROOT_SRCS}
    ${MD5_SRCS}
)

# LIB_PUBLIC_INC
set(LIB_PUBLIC_INC 
    ${MODULE_PATH}/include)

set(LIB_PRIVATE_INC 
    ${MODULE_PATH}/src)

set(LIB_OPTIONS "-w")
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

target_compile_options(${MODULE_NAME}
    PRIVATE
        ${LIB_OPTIONS}
    )
########################################
# Layer Configure
########################################
list(APPEND COMPONENT_LIBS ${MODULE_NAME})
set(COMPONENT_LIBS "${COMPONENT_LIBS}" PARENT_SCOPE)
list(APPEND COMPONENT_PUBINC ${LIB_PUBLIC_INC})
set(COMPONENT_PUBINC "${COMPONENT_PUBINC}" PARENT_SCOPE)

endif()