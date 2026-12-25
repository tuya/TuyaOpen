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
#include "tkl_memory.h"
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
static bool copy_camera_preview(const lv_image_dsc_t *image, const uint16_t *source, uint32_t stride, bool rotate_cw)
{
    uint16_t *dst = (uint16_t *)image->data;
    uint32_t width = image->header.w;
    if (stride < (rotate_cw ? image->header.h : width) * 2U) return false;
    if (!rotate_cw) {
        /* CN3 needs a horizontal mirror. Swap pixels only in SRAM. */
        bool packed = stride == width * 2U;
        if (packed && !tkl_system_memcpy(dst, source, image->data_size)) return false;
        for (uint32_t y = 0; y < image->header.h; ++y) {
            uint16_t *line = dst + y * width;
            if (!packed && !tkl_system_memcpy(line, (const uint8_t *)source + y * stride, width * 2U)) return false;
            for (uint32_t x = 0; x < width / 2U; ++x) {
                uint32_t opposite = width - 1U - x;
                uint16_t pixel = line[x];
                line[x] = line[opposite];
                line[opposite] = pixel;
            }
        }
        return true;
    }

    /* Combine vertical flip and transpose. Only the SRAM destination gets halfword writes. */
    uint16_t row[DESK_BUDDY_PREVIEW_HEIGHT];
    if (image->header.h != DESK_BUDDY_PREVIEW_HEIGHT) return false;
    for (uint32_t y = 0; y < width; ++y) {
        if (!tkl_system_memcpy(row, (const uint8_t *)source + y * stride, sizeof(row))) return false;
        for (uint32_t x = 0; x < DESK_BUDDY_PREVIEW_HEIGHT; ++x) {
            dst[x * width + (width - 1U - y)] = row[x];
        }
    }
    return true;
}

static bool app_camera_preview(unsigned session, const lv_image_dsc_t *image, const void *source, uint32_t stride, bool rotate_cw)
{
    /* LVGL may still reference the single SRAM buffer from the previous frame. */
    lv_vendor_disp_lock();
    bool publish = !image || (desk_buddy_camera_session_current(session) &&
                              copy_camera_preview(image, source, stride, rotate_cw));
    if (publish) ui_takephoto_set_preview(image);
    lv_vendor_disp_unlock();
    if (publish) lv_vendor_wake();
    return publish;
}

static void app_camera_message(unsigned session, const char *text)
{
    lv_vendor_disp_lock();
    if (desk_buddy_camera_session_current(session)) ui_takephoto_set_message(text);
    lv_vendor_disp_unlock();
    lv_vendor_wake();
}

static void app_camera_append_message(unsigned session, const char *text, size_t length)
{
    lv_vendor_disp_lock();
    if (desk_buddy_camera_session_current(session)) ui_takephoto_append_message(text, length);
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
    /* LVGL publishes desired page state only. watch_io owns all camera
     * open/stop/cleanup transitions and consumes this request asynchronously. */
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
