##
# @file CMakeLists.txt
# @brief GD32H77EI Desk Buddy application.
#/

set(APP_PATH ${CMAKE_CURRENT_LIST_DIR})

aux_source_directory(${APP_PATH}/src APP_SRCS)
if(NOT CONFIG_ENABLE_DESK_BUDDY_FACTORY_TEST STREQUAL "y")
    list(REMOVE_ITEM APP_SRCS "${APP_PATH}/src/desk_buddy_factory.c")
endif()
if(NOT CONFIG_ENABLE_DESK_BUDDY_CAMERA STREQUAL "y")
    list(REMOVE_ITEM APP_SRCS "${APP_PATH}/src/desk_buddy_camera.c")
endif()

set(APP_INC ${APP_PATH}/include)
if(CONFIG_ENABLE_DESK_BUDDY_CAMERA STREQUAL "y" AND
   NOT CONFIG_ENABLE_COMP_AI_DISPLAY STREQUAL "y")
    set(AI_UI_PATH ${TOP_SOURCE_DIR}/src/ai_components/ai_ui)
    list(APPEND APP_SRCS ${AI_UI_PATH}/src/ai_ui_camera.c)
    list(APPEND APP_INC ${AI_UI_PATH}/include)
endif()

add_library(${EXAMPLE_LIB})

target_sources(${EXAMPLE_LIB}
    PRIVATE
        ${APP_SRCS}
)

target_include_directories(${EXAMPLE_LIB}
    PRIVATE
        ${APP_INC}
)

add_subdirectory("${APP_PATH}/src/ui" "${CMAKE_CURRENT_BINARY_DIR}/app_ui")
