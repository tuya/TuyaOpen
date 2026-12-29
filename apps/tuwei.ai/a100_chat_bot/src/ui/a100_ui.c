/**
 * @file a100_ui.c
 * @brief A100 a100 ui.
 * @copyright Copyright (c) 2026 A100 contributors. All Rights Reserved.
 */
#include "tal_api.h"
#include "ai_chat_main.h"
#include "lv_vendor.h"
#include "ai_ui_chat_guided_wechat.h"
#include "ai_ui_locale.h"
#include "a100_setup.h"
#include "a100_reference_assets.h"
#include "a100_dialogue_assets.h"

extern const lv_image_dsc_t a100_home_bear;
static lv_obj_t            *s_root;

static void home_init(lv_obj_t *parent)
{
    s_root = lv_obj_create(parent);
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, 360, 360);
    lv_obj_set_style_bg_color(s_root, lv_color_hex(0xf9cd6e), 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *bear = lv_image_create(s_root);
    lv_image_set_src(bear, &a100_home_bear);
    lv_obj_set_pos(bear, 108, 137);
}

static lv_obj_t       *page, *s_background, *s_animation, *s_caption;
static bool            s_frame;
static unsigned        requested, restart;
static AI_MODE_STATE_E s_state;

void a100_page_set(unsigned next)
{
    __atomic_store_n(&requested, next, __ATOMIC_RELEASE);
    __atomic_store_n(&restart, 1, __ATOMIC_RELEASE);
}

static void render(void)
{
    const lv_image_dsc_t *image, *caption = NULL;
    int                   caption_y = 0;
    if (s_state == AI_MODE_STATE_SPEAK) {
        lv_image_set_src(s_background, &a100_speak_1_200x200);
        image = s_frame ? &a100_talk_2_42x46 : &a100_talk_1_42x46;
        lv_obj_set_pos(s_animation, 139, 172);
    } else if (s_state == AI_MODE_STATE_THINK || s_state == AI_MODE_STATE_UPLOAD) {
        lv_image_set_src(s_background, &a100_think_bg_190x200);
        image = s_frame ? &a100_think_eyes_2_138x31 : &a100_think_eyes_1_138x31;
        lv_obj_set_pos(s_animation, 111, 149);
        caption   = &a100_think_text_cn_alpha_108x27;
        caption_y = 260;
    } else {
        lv_image_set_src(s_background, &a100_listen_bg_200x220);
        image = s_frame ? &a100_listen_eye_2_138x34 : &a100_listen_eye_1_138x34;
        lv_obj_set_pos(s_animation, 111, 152);
        if (s_state == AI_MODE_STATE_LISTEN)
            caption = &a100_listen_text_cn_alpha_180x51;
        caption_y = 230;
    }
    lv_obj_center(s_background);
    lv_image_set_src(s_animation, image);
    if (caption) {
        lv_image_set_src(s_caption, caption);
        lv_obj_align(s_caption, LV_ALIGN_TOP_MID, 0, caption_y);
        lv_obj_remove_flag(s_caption, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_to_index(s_caption, -1);
    } else {
        lv_obj_add_flag(s_caption, LV_OBJ_FLAG_HIDDEN);
    }
    s_frame = !s_frame;
}

// The LVGL thread owns every object. Only physical keys can select chat.
static lv_obj_t          *eyes[2], *stars[3], *mouth;
static lv_point_precise_t wave[] = {{0, 4}, {5, 1}, {10, 7}, {15, 3}, {20, 9}, {25, 5}};
static lv_point_precise_t spiral[48], star[11];

static lv_obj_t *stroke(lv_point_precise_t *points, unsigned count, unsigned color)
{
    lv_obj_t *line = lv_line_create(page);
    lv_line_set_points(line, points, count);
    lv_obj_set_style_line_color(line, lv_color_hex(color), 0);
    lv_obj_set_style_line_width(line, 4, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    return line;
}

static void update_flag(lv_obj_t *obj, lv_obj_flag_t flag, bool enabled)
{
    if (enabled)
        lv_obj_add_flag(obj, flag);
    else
        lv_obj_remove_flag(obj, flag);
}

static void refresh(lv_timer_t *timer)
{
    if (!a100_controls_enabled()) {
        lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    static unsigned previous;
    static uint32_t started, last;
    unsigned        next    = __atomic_load_n(&requested, __ATOMIC_ACQUIRE);
    bool            changed = __atomic_exchange_n(&restart, 0, __ATOMIC_ACQ_REL) || next != previous;
    if (changed) {
        previous = next;
        started  = lv_tick_get();
        update_flag(page, LV_OBJ_FLAG_HIDDEN, !next);
        update_flag(s_root, LV_OBJ_FLAG_HIDDEN, next != 0);
        update_flag(s_animation, LV_OBJ_FLAG_HIDDEN, next == 2);
        lv_obj_add_flag(s_caption, LV_OBJ_FLAG_HIDDEN);
        for (int i = 0; i < 2; i++)
            update_flag(eyes[i], LV_OBJ_FLAG_HIDDEN, next != 2);
        for (int i = 0; i < 3; i++)
            update_flag(stars[i], LV_OBJ_FLAG_HIDDEN, next != 2);
        update_flag(mouth, LV_OBJ_FLAG_HIDDEN, next != 2);
    }
    if (next == 2) {
        unsigned angle = lv_tick_elaps(started) / 3;
        int      dx    = lv_trigo_sin(angle) * 12 / 32768;
        // The listening sprite has a blank, tilted face. Anchor all features to it.
        if (changed)
            lv_image_set_src(s_background, &a100_listen_bg_200x220);
        int left = 80 + dx, top = 70;
        lv_obj_align(s_background, LV_ALIGN_TOP_LEFT, left, top);
        lv_obj_set_pos(mouth, left + 66, top + 99);
        for (int i = 0; i < 2; ++i) {
            lv_obj_set_pos(eyes[i], left + 49 + 62 * i - 19, top + 78 + 12 * i - 19);
            lv_obj_set_style_transform_rotation(eyes[i], angle * 10 % 3600, 0);
        }
        for (int i = 0; i < 3; ++i) {
            int a = angle + i * 120;
            lv_obj_set_pos(stars[i], 165 + lv_trigo_cos(a) * 64 / 32768, 30 + lv_trigo_sin(a) * 7 / 32768);
        }
    } else if (next == 1) {
        AI_MODE_STATE_E state = ai_mode_get_state();
        if (changed || state != s_state || lv_tick_elaps(last) >= 750) {
            last    = lv_tick_get();
            s_state = state;
            render();
        }
    }
}

static void build_screen(void)
{
    lv_obj_t *root = lv_obj_create(NULL);
    lv_screen_load(root);
    lv_obj_set_style_bg_color(root, lv_color_black(), 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    home_init(root);
    page = lv_obj_create(root);
    lv_obj_remove_style_all(page);
    lv_obj_set_size(page, 360, 360);
    lv_obj_set_style_bg_color(page, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_remove_flag(page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
    s_background = lv_image_create(page);
    s_animation  = lv_image_create(page);
    s_caption    = lv_image_create(page);
    for (int i = 0; i < 48; ++i) {
        spiral[i].x = 19 + lv_trigo_cos(i * 20) * i / 90000;
        spiral[i].y = 19 + lv_trigo_sin(i * 20) * i / 90000;
    }
    for (int i = 0; i <= 10; ++i) {
        int r     = i % 2 ? 6 : 15;
        star[i].x = 15 + lv_trigo_sin(i * 36) * r / 32768;
        star[i].y = 15 - lv_trigo_cos(i * 36) * r / 32768;
    }
    for (int i = 0; i < 2; ++i) {
        eyes[i] = stroke(spiral, 48, 0x472c20);
        lv_obj_set_style_transform_pivot_x(eyes[i], 19, 0);
        lv_obj_set_style_transform_pivot_y(eyes[i], 19, 0);
    }
    for (int i = 0; i < 3; ++i)
        stars[i] = stroke(star, 11, 0xffbb11);
    mouth = stroke(wave, 6, 0x472c20);
    lv_timer_create(refresh, 40, NULL);
}

// Reset stays locked until reboot, even if the previous MQTT connection is still up.
enum { SETUP_PENDING, SETUP_READY, SETUP_RESETTING };
static unsigned setup;

bool a100_controls_enabled(void)
{
    return __atomic_load_n(&setup, __ATOMIC_ACQUIRE) == SETUP_READY;
}

void a100_setup_reset(void)
{
    __atomic_store_n(&setup, SETUP_RESETTING, __ATOMIC_RELEASE);
}

void a100_setup_unlock(void)
{
    unsigned pending = SETUP_PENDING;
    a100_page_set(0);
    if (__atomic_compare_exchange_n(&setup, &pending, SETUP_READY, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
        lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    }
}

static void setup_poll(lv_timer_t *timer)
{
    guided_wechat_device_state_t snapshot = {0};
    guided_wechat_state_read(&snapshot);
    if (!a100_setup_complete(&snapshot))
        return;
    lv_timer_delete(timer);
    build_screen();
    a100_setup_unlock();
}

OPERATE_RET a100_display_start(void)
{
    OPERATE_RET rt = OPRT_OK;
    ai_ui_locale_load();
    TUYA_CALL_ERR_RETURN(ai_ui_chat_guided_wechat_register());
    TUYA_CALL_ERR_RETURN(ai_ui_init());
    lv_vendor_disp_lock();
    lv_timer_t *timer = lv_timer_create(setup_poll, 500, NULL);
    lv_vendor_disp_unlock();
    return timer ? OPRT_OK : OPRT_MALLOC_FAILED;
}
