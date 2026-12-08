# Portable UI sources: explicitly register new pages/components here.
target_sources(${EXAMPLE_LIB} PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/ui_app.c
    ${CMAKE_CURRENT_LIST_DIR}/pages/ui_home.c
    ${CMAKE_CURRENT_LIST_DIR}/pages/ui_game2048.c
    ${CMAKE_CURRENT_LIST_DIR}/pages/ui_takephoto.c
    ${CMAKE_CURRENT_LIST_DIR}/pages/ui_settings.c
    ${CMAKE_CURRENT_LIST_DIR}/pages/ui_level_page.c
    ${CMAKE_CURRENT_LIST_DIR}/pages/ui_network.c
    ${CMAKE_CURRENT_LIST_DIR}/pages/ui_ota_page.c
    ${CMAKE_CURRENT_LIST_DIR}/pages/ui_net_config.c
    ${CMAKE_CURRENT_LIST_DIR}/pages/ui_conversation.c
    ${CMAKE_CURRENT_LIST_DIR}/components/ui_page_input.c
    ${CMAKE_CURRENT_LIST_DIR}/components/ui_status_bar.c
    ${CMAKE_CURRENT_LIST_DIR}/boot/boot_animation.c
    ${CMAKE_CURRENT_LIST_DIR}/assets/generated/boot_animation_asset.c
    ${CMAKE_CURRENT_LIST_DIR}/assets/generated/conversation_animation_asset.c
    ${CMAKE_CURRENT_LIST_DIR}/assets/generated/ui_font_clock_bold_64.c
    ${CMAKE_CURRENT_LIST_DIR}/assets/generated/ui_font_value_bold_48.c
    ${CMAKE_CURRENT_LIST_DIR}/assets/generated/ui_font_icons.c
    ${CMAKE_CURRENT_LIST_DIR}/assets/generated/ui_font_zh_32.c
    ${CMAKE_CURRENT_LIST_DIR}/assets/generated/ui_font_ota_status_32.c
    ${CMAKE_CURRENT_LIST_DIR}/assets/generated/ui_font_zh_26.c
    ${CMAKE_CURRENT_LIST_DIR}/assets/generated/ui_font_zh_20.c
    ${CMAKE_CURRENT_LIST_DIR}/assets/generated/ui_font_zh_16.c
    ${CMAKE_CURRENT_LIST_DIR}/assets/generated/ui_font_sensor_20.c
    ${CMAKE_CURRENT_LIST_DIR}/assets/generated/ui_font_vision_16.c
)
target_include_directories(${EXAMPLE_LIB} PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_LIST_DIR}/boot
    ${CMAKE_CURRENT_LIST_DIR}/assets/generated
)

if(CONFIG_ENABLE_DESK_BUDDY_CAMERA STREQUAL "y")
    target_sources(${EXAMPLE_LIB} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/pages/ui_album.c)
endif()
