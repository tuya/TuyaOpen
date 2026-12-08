/**
 * @file ui_app.c
 * @brief Boot sequence and destination page for the portable UI.
 */
#include "ui_app.h"
#include "boot_animation.h"
#include "pages/ui_home.h"
#include "pages/ui_game2048.h"
#include "pages/ui_settings.h"
#include "pages/ui_level_page.h"
#include "pages/ui_network.h"
#include "pages/ui_ota_page.h"
#include "pages/ui_net_config.h"
#include "pages/ui_conversation.h"
#include "pages/ui_takephoto.h"
#include "pages/ui_album.h"
#include "tal_api.h"
#include "tkl_thread.h"
#include <stdatomic.h>

static lv_timer_t *health_timer;
static atomic_uint heartbeat;
static atomic_uint stack_min;
static bool navigation_pending;
static UI_APP_PAGE_T requested_page;
static lv_dir_t requested_slide;
static atomic_int current_page = UI_APP_HOME;
static UI_APP_PAGE_T photo_return_page = UI_APP_HOME;
static atomic_bool ui_ready;
static atomic_bool ota_after_boot;

static void slide_x(void *root, int32_t x)
{
    lv_obj_set_style_translate_x(root, x, 0);
}

static void slide_y(void *root, int32_t y)
{
    lv_obj_set_style_translate_y(root, y, 0);
}

static void navigate_async(void *arg)
{
    (void)arg;
    navigation_pending = false;
    UI_APP_PAGE_T previous = ui_app_get_page();
    if (requested_page == UI_APP_TAKEPHOTO && (previous == UI_APP_HOME || previous == UI_APP_SETTINGS)) {
        photo_return_page = previous;
    }
    lv_obj_t *screen = lv_screen_active();
    lv_obj_t *outgoing = lv_obj_get_child(screen, -1);
    if (outgoing != NULL) {
        lv_anim_delete(outgoing, slide_x);
        lv_anim_delete(outgoing, slide_y);
        slide_x(outgoing, 0);
        slide_y(outgoing, 0);
    }
    /* A held encoder key or finger must not activate the destination control. */
    for (lv_indev_t *input = lv_indev_get_next(NULL); input != NULL; input = lv_indev_get_next(input)) {
        lv_indev_reset(input, NULL);
        lv_indev_wait_release(input);
    }
    ui_home_hide();
    ui_game2048_hide();
    ui_settings_hide();
    ui_level_page_hide();
    ui_network_hide();
    ui_ota_page_hide();
    ui_net_config_hide();
    ui_conversation_hide();
    ui_takephoto_hide();
#ifdef ENABLE_DESK_BUDDY_CAMERA
    ui_album_hide();
#endif
    switch (requested_page) {
        case UI_APP_HOME: ui_home_show(); break;
        case UI_APP_SETTINGS: ui_settings_show(); break;
        case UI_APP_GAME: ui_game2048_show(); break;
        case UI_APP_TAKEPHOTO: ui_takephoto_show(); break;
#ifdef ENABLE_DESK_BUDDY_CAMERA
        case UI_APP_ALBUM: ui_album_show(); break;
#endif
        case UI_APP_VOLUME: ui_level_page_show(UI_LEVEL_VOLUME); break;
        case UI_APP_BRIGHTNESS: ui_level_page_show(UI_LEVEL_BRIGHTNESS); break;
        case UI_APP_NET: ui_network_show(); break;
        case UI_APP_OTA: ui_ota_page_show(); break;
        case UI_APP_NET_CONFIG: ui_net_config_show(); break;
        case UI_APP_CONVERSATION: ui_conversation_show(); break;
        default: return;
    }
    atomic_store(&current_page, requested_page);
    if (requested_slide != LV_DIR_NONE) {
        lv_obj_t *incoming = lv_obj_get_child(screen, -1);
        if (incoming == NULL) return;
        bool horizontal = requested_slide != LV_DIR_TOP;
        int32_t offset = horizontal ? lv_obj_get_width(screen) : lv_obj_get_height(screen);
        if (requested_slide == LV_DIR_RIGHT) offset = -offset;
        lv_anim_t slide;
        lv_anim_init(&slide);
        lv_anim_set_var(&slide, incoming);
        lv_anim_set_exec_cb(&slide, horizontal ? slide_x : slide_y);
        lv_anim_set_values(&slide, offset, 0);
        lv_anim_set_duration(&slide, 240);
        lv_anim_set_path_cb(&slide, lv_anim_path_ease_out);
        lv_anim_start(&slide);
    }
}

static void request_page(UI_APP_PAGE_T page, lv_dir_t slide)
{
    if ((unsigned)page >= UI_APP_PAGE_COUNT) return;
    requested_page = page;
    requested_slide = slide;
    if (navigation_pending) return;
    if (lv_async_call(navigate_async, NULL) == LV_RESULT_OK) {
        navigation_pending = true;
    } else {
        PR_ERR("Cannot queue page navigation");
    }
}

void ui_app_show_page(UI_APP_PAGE_T page) { request_page(page, LV_DIR_NONE); }
void ui_app_show_home(void) { ui_app_show_page(UI_APP_HOME); }
void ui_app_show_settings(void) { ui_app_show_page(UI_APP_SETTINGS); }
void ui_app_show_ota(void)
{
    if (atomic_load(&ui_ready)) {
        atomic_store(&ota_after_boot, false);
        ui_app_show_page(UI_APP_OTA);
    } else {
        atomic_store(&ota_after_boot, true);
    }
}
UI_APP_PAGE_T ui_app_photo_return_page(void) { return photo_return_page; }
void ui_app_swipe(lv_dir_t direction)
{
    UI_APP_PAGE_T page = ui_app_get_page();
    if (page == UI_APP_HOME) {
        if (direction == LV_DIR_BOTTOM) ui_home_toggle_face();
        if (direction == LV_DIR_TOP) request_page(UI_APP_SETTINGS, direction);
        if (direction == LV_DIR_RIGHT) request_page(UI_APP_GAME, direction);
        if (direction == LV_DIR_LEFT) request_page(UI_APP_TAKEPHOTO, direction);
    } else if (direction == LV_DIR_RIGHT) {
        if (page == UI_APP_CONVERSATION) return;
        UI_APP_PAGE_T next = UI_APP_SETTINGS;
        if (page == UI_APP_SETTINGS || page == UI_APP_GAME) next = UI_APP_HOME;
        if (page == UI_APP_TAKEPHOTO) next = photo_return_page;
        if (page == UI_APP_ALBUM) next = UI_APP_TAKEPHOTO;
        request_page(next, direction);
    }
}

UI_APP_PAGE_T ui_app_get_page(void) { return atomic_load(&current_page); }
bool ui_app_is_ready(void) { return atomic_load(&ui_ready); }

static void ui_health_tick(lv_timer_t *timer)
{
    (void)timer;
    atomic_fetch_add_explicit(&heartbeat, 1U, memory_order_relaxed);
    TKL_THREAD_HANDLE thread = NULL;
    uint32_t remaining = 0U;
    if (tkl_thread_get_id(&thread) == OPRT_OK &&
        tkl_thread_get_watermark(thread, &remaining) == OPRT_OK) {
        atomic_store_explicit(&stack_min, remaining, memory_order_relaxed);
    }
}

uint32_t ui_app_get_heartbeat(void)
{
    return atomic_load_explicit(&heartbeat, memory_order_relaxed);
}

uint32_t ui_app_get_stack_min(void)
{
    return atomic_load_explicit(&stack_min, memory_order_relaxed);
}

static void ui_show_main(void)
{
    if (atomic_exchange(&ota_after_boot, false)) {
        ui_app_show_page(UI_APP_OTA);
    } else {
        ui_home_show();
    }
    atomic_store(&ui_ready, true);
}

void ui_app_start(void)
{
    if (health_timer != NULL) return;
    /* Keep diagnostics alive across animations and all destination pages. */
    health_timer = lv_timer_create(ui_health_tick, 1000U, NULL);
#ifdef PROJECT_VERSION
    (void)ui_ota_set_versions(PROJECT_VERSION, NULL);
#endif
    if (!boot_animation_start(ui_show_main)) {
        ui_show_main();
    }
}
