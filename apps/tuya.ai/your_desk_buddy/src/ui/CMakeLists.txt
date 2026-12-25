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
    ${CMAKE_CURRENT_LIST_DIR}/components/ui_animation.c
    ${CMAKE_CURRENT_LIST_DIR}/components/ui_hold_icon.c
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

set(volume_notice_file "${CMAKE_CURRENT_LIST_DIR}/assets/audio/volume_notice.mp3")
set_source_files_properties("${CMAKE_CURRENT_LIST_DIR}/../desk_buddy_ui.c" TARGET_DIRECTORY ${EXAMPLE_LIB} PROPERTIES
    COMPILE_DEFINITIONS "VOLUME_NOTICE_MP3_FILE=\"${volume_notice_file}\""
    OBJECT_DEPENDS "${volume_notice_file}"
)
if(CONFIG_ENABLE_LVGL_ENCODER STREQUAL "y")
    set(encoder_bubblepop_file "${CMAKE_CURRENT_LIST_DIR}/assets/audio/encoder_bubblepop_16k.mp3")
    set(encoder_bead_file "${CMAKE_CURRENT_LIST_DIR}/assets/audio/encoder_bead.mp3")
    set(encoder_ratchet_file "${CMAKE_CURRENT_LIST_DIR}/assets/audio/encoder_ratchet.mp3")
    set(encoder_cylinder_file "${CMAKE_CURRENT_LIST_DIR}/assets/audio/encoder_cylinder.mp3")
    set_property(SOURCE "${CMAKE_CURRENT_LIST_DIR}/../desk_buddy_ui.c" TARGET_DIRECTORY ${EXAMPLE_LIB}
        APPEND PROPERTY COMPILE_DEFINITIONS
        "ENCODER_BUBBLEPOP_MP3_FILE=\"${encoder_bubblepop_file}\""
        "ENCODER_BEAD_MP3_FILE=\"${encoder_bead_file}\""
        "ENCODER_RATCHET_MP3_FILE=\"${encoder_ratchet_file}\""
        "ENCODER_CYLINDER_MP3_FILE=\"${encoder_cylinder_file}\"")
    set_property(SOURCE "${CMAKE_CURRENT_LIST_DIR}/../desk_buddy_ui.c" TARGET_DIRECTORY ${EXAMPLE_LIB}
        APPEND PROPERTY OBJECT_DEPENDS "${encoder_bead_file}" "${encoder_ratchet_file}"
        "${encoder_cylinder_file}" "${encoder_bubblepop_file}")
endif()

if(CONFIG_ENABLE_DESK_BUDDY_CAMERA STREQUAL "y")
    target_sources(${EXAMPLE_LIB} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/pages/ui_album.c)
endif()
