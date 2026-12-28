##
# @file CMakeLists.txt
# @brief StackChan CoreS3 board registration.
#/

get_filename_component(MODULE_NAME ${CMAKE_CURRENT_SOURCE_DIR} NAME)
add_library(${MODULE_NAME} board_com_api.c)
target_include_directories(${MODULE_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# The enabled IMU component exports its own BMI270 include directory.
list(APPEND COMPONENT_LIBS ${MODULE_NAME})
list(APPEND COMPONENT_PUBINC ${CMAKE_CURRENT_SOURCE_DIR})
set(COMPONENT_LIBS "${COMPONENT_LIBS}" PARENT_SCOPE)
set(COMPONENT_PUBINC "${COMPONENT_PUBINC}" PARENT_SCOPE)
