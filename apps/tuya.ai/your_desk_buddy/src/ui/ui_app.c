/**
 * @file ui_app.c
 * @brief Boot sequence and destination page for the portable UI.
 */
#include "ui_app.h"
#include "boot_animation.h"
#include "components/ui_animation.h"
#include "components/ui_page_input.h"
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

enum { PAGE_ANIM_MS = 240 };

static lv_obj_t *page_screens[UI_APP_PAGE_COUNT];

static void hide_page(UI_APP_PAGE_T page)
{
    switch (page) {
    case UI_APP_HOME: ui_home_hide(); break;
    case UI_APP_SETTINGS: ui_settings_hide(); break;
    case UI_APP_GAME: ui_game2048_hide(); break;
    case UI_APP_TAKEPHOTO: ui_takephoto_hide(); break;
#ifdef ENABLE_DESK_BUDDY_CAMERA
    case UI_APP_ALBUM: ui_album_hide(); break;
#endif
    case UI_APP_VOLUME: ui_level_page_hide(UI_LEVEL_VOLUME); break;
    case UI_APP_BRIGHTNESS: ui_level_page_hide(UI_LEVEL_BRIGHTNESS); break;
#ifdef ENABLE_LVGL_ENCODER
    case UI_APP_ENCODER_SOUND: ui_level_page_hide_encoder_sound(); break;
    case UI_APP_ENCODER_TONE: ui_level_page_hide_encoder_tone(); break;
#endif
    case UI_APP_NET: ui_network_hide(); break;
    case UI_APP_OTA: ui_ota_page_hide(); break;
    case UI_APP_NET_CONFIG: ui_net_config_hide(); break;
    case UI_APP_CONVERSATION: ui_conversation_hide(); break;
    default: break;
    }
}

static void screen_unloaded(lv_event_t *event)
{
    UI_APP_PAGE_T page = (UI_APP_PAGE_T)(uintptr_t)lv_event_get_user_data(event);
    hide_page(page);
}

static void register_page_screen(UI_APP_PAGE_T page, lv_obj_t *screen)
{
    if (screen == NULL || page_screens[page] == screen) return;
    page_screens[page] = screen;
    lv_obj_add_event_cb(screen, screen_unloaded, LV_EVENT_SCREEN_UNLOADED,
                        (void *)(uintptr_t)page);
}

static lv_obj_t *show_page(UI_APP_PAGE_T page)
{
    switch (page) {
    case UI_APP_HOME: return ui_home_show();
    case UI_APP_SETTINGS: return ui_settings_show();
    case UI_APP_GAME: return ui_game2048_show();
    case UI_APP_TAKEPHOTO: return ui_takephoto_show();
#ifdef ENABLE_DESK_BUDDY_CAMERA
    case UI_APP_ALBUM: return ui_album_show();
#endif
    case UI_APP_VOLUME: return ui_level_page_show(UI_LEVEL_VOLUME);
    case UI_APP_BRIGHTNESS: return ui_level_page_show(UI_LEVEL_BRIGHTNESS);
#ifdef ENABLE_LVGL_ENCODER
    case UI_APP_ENCODER_SOUND: return ui_level_page_show_encoder_sound();
    case UI_APP_ENCODER_TONE: return ui_level_page_show_encoder_tone();
#endif
    case UI_APP_NET: return ui_network_show();
    case UI_APP_OTA: return ui_ota_page_show();
    case UI_APP_NET_CONFIG: return ui_net_config_show();
    case UI_APP_CONVERSATION: return ui_conversation_show();
    default: return NULL;
    }
}

static lv_screen_load_anim_t page_animation(lv_dir_t direction)
{
    switch (direction) {
    case LV_DIR_TOP: return LV_SCR_LOAD_ANIM_MOVE_TOP;
    case LV_DIR_BOTTOM: return LV_SCR_LOAD_ANIM_MOVE_BOTTOM;
    case LV_DIR_LEFT: return LV_SCR_LOAD_ANIM_MOVE_LEFT;
    case LV_DIR_RIGHT: return LV_SCR_LOAD_ANIM_MOVE_RIGHT;
    default: return LV_SCR_LOAD_ANIM_NONE;
    }
}

static void navigate_now(UI_APP_PAGE_T page, lv_dir_t slide)
{
    if ((unsigned)page >= UI_APP_PAGE_COUNT) return;
    UI_APP_PAGE_T previous = ui_app_get_page();
    if (page == UI_APP_TAKEPHOTO && (previous == UI_APP_HOME || previous == UI_APP_SETTINGS)) {
        photo_return_page = previous;
    }
    if (previous == UI_APP_HOME && page != UI_APP_HOME) ui_home_release_animation();
    ui_page_input_reset_for_navigation();

    lv_obj_t *target = show_page(page);
    if (target == NULL) {
        PR_ERR("Cannot create page %d", (int)page);
        return;
    }
    register_page_screen(page, target);
    atomic_store(&current_page, page);
    lv_screen_load_anim(target, page_animation(slide),
                        slide == LV_DIR_NONE ? 0U : PAGE_ANIM_MS, 0U, false);
}

static void navigate_async(void *arg)
{
    (void)arg;
    navigation_pending = false;
    navigate_now(requested_page, requested_slide);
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
void ui_app_idle_return_home(void)
{
    /* An explicit navigation request always wins over inactivity. */
    if (navigation_pending || ui_ota_is_updating()) return;
    switch (ui_app_get_page()) {
    case UI_APP_SETTINGS:
    case UI_APP_VOLUME:
    case UI_APP_BRIGHTNESS:
    case UI_APP_ENCODER_SOUND:
    case UI_APP_ENCODER_TONE:
        break;
    case UI_APP_NET:
        if (!ui_network_can_auto_exit()) return;
        break;
#ifdef ENABLE_DESK_BUDDY_CAMERA
    case UI_APP_TAKEPHOTO:
        break;
    case UI_APP_ALBUM:
        if (!ui_album_can_auto_exit()) return;
        break;
#endif
    default:
        return;
    }
    ui_app_show_home();
}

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
        if (direction == LV_DIR_BOTTOM) ui_home_show_idle_face();
        if (direction == LV_DIR_TOP) request_page(UI_APP_SETTINGS, direction);
        if (direction == LV_DIR_RIGHT) request_page(UI_APP_GAME, direction);
        if (direction == LV_DIR_LEFT) request_page(UI_APP_TAKEPHOTO, direction);
    } else if (direction == LV_DIR_RIGHT) {
        if (page == UI_APP_CONVERSATION) return;
        UI_APP_PAGE_T next = UI_APP_SETTINGS;
        if (page == UI_APP_SETTINGS || page == UI_APP_GAME) next = UI_APP_HOME;
        if (page == UI_APP_TAKEPHOTO) next = photo_return_page;
        if (page == UI_APP_ALBUM) next = UI_APP_TAKEPHOTO;
        if (page == UI_APP_ENCODER_SOUND) next = UI_APP_VOLUME;
        if (page == UI_APP_ENCODER_TONE) next = UI_APP_ENCODER_SOUND;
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
    lv_obj_t *screen = lv_screen_active();
    if (screen != NULL) {
        lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
        lv_obj_invalidate(screen);
    }
    UI_APP_PAGE_T first_page = atomic_exchange(&ota_after_boot, false) ?
                                UI_APP_OTA : UI_APP_HOME;
    lv_display_trigger_activity(lv_display_get_default());
    navigate_now(first_page, LV_DIR_NONE);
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
    ui_animation_init();
    if (!boot_animation_start(ui_show_main)) {
        ui_show_main();
    }
}
