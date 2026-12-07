/**
 * @file app_ui_action.c
 * @brief Watch UI application action dispatcher.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */
#include "app_ui_action.h"
#include "tal_api.h"

#include "ui_app.h"
#include "lv_vendor.h"
#include "pages/ui_settings.h"
#include "pages/ui_takephoto.h"
#include "desk_buddy_ui.h"

#ifdef ENABLE_DESK_BUDDY_CAMERA
#include "desk_buddy_camera.h"
#endif

static void app_settings_action(UI_SETTINGS_ACTION_T action)
{
    switch (action) {
    case UI_SETTINGS_BACK:
        ui_app_show_home();
        break;
    case UI_SETTINGS_TAKE_PHOTO:
        ui_app_show_page(UI_APP_TAKEPHOTO);
        break;
    case UI_SETTINGS_VOLUME:
        ui_app_show_page(UI_APP_VOLUME);
        break;
    case UI_SETTINGS_BRIGHTNESS:
        ui_app_show_page(UI_APP_BRIGHTNESS);
        break;
    case UI_SETTINGS_NET:
        ui_app_show_page(UI_APP_NET);
        break;
    case UI_SETTINGS_OTA:
        ui_app_show_page(UI_APP_OTA);
        break;
    default:
        break;
    }
}

#ifdef ENABLE_DESK_BUDDY_CAMERA
static void app_camera_preview(const lv_image_dsc_t *image)
{
    lv_vendor_disp_lock();
    ui_takephoto_set_preview(image);
    lv_vendor_disp_unlock();
    lv_vendor_wake();
}

static void app_camera_message(const char *text)
{
    lv_vendor_disp_lock();
    ui_takephoto_set_message(text);
    lv_vendor_disp_unlock();
    lv_vendor_wake();
}

static void app_camera_append_message(const char *text, size_t length)
{
    lv_vendor_disp_lock();
    ui_takephoto_append_message(text, length);
    lv_vendor_disp_unlock();
    lv_vendor_wake();
}

static void app_camera_photo_saved(void)
{
    ui_takephoto_photo_saved();
}

static void app_camera_connector_changed(unsigned connector)
{
    desk_buddy_ui_set_camera_connector(connector);
}

static void app_camera_visibility(bool visible)
{
    desk_buddy_camera_set_page_visible(visible);
}

static void app_camera_action(UI_TAKEPHOTO_ACTION_T action)
{
    desk_buddy_camera_handle_action(action == UI_TAKEPHOTO_ROTATE
                                        ? DESK_BUDDY_CAMERA_ACTION_ROTATE
                                        : DESK_BUDDY_CAMERA_ACTION_CAPTURE);
}
#endif

void app_ui_action_register(void)
{
    ui_settings_set_action_cb(app_settings_action);
#ifdef ENABLE_DESK_BUDDY_CAMERA
    static const DESK_BUDDY_CAMERA_UI_CB_T camera_ui = {
        .preview = app_camera_preview,
        .message = app_camera_message,
        .append_message = app_camera_append_message,
        .photo_saved = app_camera_photo_saved,
        .connector_changed = app_camera_connector_changed,
    };
    desk_buddy_camera_set_ui_callbacks(&camera_ui);
    ui_takephoto_set_visible_cb(app_camera_visibility);
    ui_takephoto_set_action_cb(app_camera_action);
#endif
}
