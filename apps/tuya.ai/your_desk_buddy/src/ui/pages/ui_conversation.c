#include "ui_conversation.h"
#include "components/ui_icon.h"
#include "components/ui_page_input.h"
#include "components/ui_status_bar.h"
#include "components/ui_animation.h"
#include "home_assets.h"
#include "tal_api.h"
#include "ui_app.h"

static struct {
    lv_obj_t *root;
    lv_obj_t *viewport;
    lv_obj_t *gif;
    lv_obj_t *state_label;
    lv_obj_t *prompt;
    lv_obj_t *record_icon;
    UI_PAGE_INPUT_T input;
} page;

static UI_CONVERSATION_STATE_T state;
static uint32_t state_since;
static lv_timer_t *state_timer;
static bool (*hold_cb)(bool pressed);
static bool touch_held;
static const struct {
    const char *name;
    const char *prompt;
    UI_ANIMATION_ID_T animation;
} messages[UI_CONVERSATION_STATE_COUNT] = {
    [UI_CONVERSATION_STANDBY] = {"待命中...", "长按滚轮或按住动画", UI_ANIMATION_IDLE},
    [UI_CONVERSATION_LISTEN] = {"聆听中...", "说完松开滚轮", UI_ANIMATION_LISTEN_SPEAK},
    [UI_CONVERSATION_IDENTIFY] = {"识别中...", "正在快速理解你的话", UI_ANIMATION_ASR},
    [UI_CONVERSATION_THINK] = {"思考中...", "头脑风暴中，马上就好", UI_ANIMATION_THINK},
    [UI_CONVERSATION_SPEAK] = {"回复中...", "单击滚轮可打断对话", UI_ANIMATION_LISTEN_SPEAK},
    [UI_CONVERSATION_NOT_HEARD] = {"没听清", "长按滚轮或按住动画", UI_ANIMATION_EMPTY},
    [UI_CONVERSATION_TIMEOUT] = {"先走啦", "期待下次对话", UI_ANIMATION_BYE},
};

static void render_animation(void);

static void render_state(void)
{
    render_animation();
    lv_label_set_text_static(page.state_label, messages[state].name);
    lv_label_set_text_static(page.prompt, messages[state].prompt);
    if (state == UI_CONVERSATION_LISTEN) {
        lv_obj_remove_flag(page.record_icon, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(page.record_icon, LV_OBJ_FLAG_HIDDEN);
    }
}

static void stop_animation(void)
{
    if (page.gif == NULL) return;
    lv_obj_delete(page.gif);
    page.gif = NULL;
}

static void render_animation(void)
{
    stop_animation();
    page.gif = ui_animation_create(page.viewport, messages[state].animation);
    if (page.gif) lv_obj_align(page.gif, LV_ALIGN_CENTER, 0, -20);
}

static void page_deleted(lv_event_t *event)
{
    (void)event;
    if (state_timer != NULL) {
        lv_timer_delete(state_timer);
        state_timer = NULL;
    }
    ui_page_input_destroy(&page.input);
    page.root = NULL;
    page.gif = NULL;
    page.record_icon = NULL;
}

static void hold_event(lv_event_t *event)
{
    lv_indev_t *input = lv_indev_active();
    if (input == NULL || lv_indev_get_type(input) != LV_INDEV_TYPE_POINTER || hold_cb == NULL) return;
    if (lv_event_get_code(event) == LV_EVENT_LONG_PRESSED) {
        touch_held = hold_cb(true);
    } else if (touch_held) {
        touch_held = false;
        hold_cb(false);
    }
}

static void tick_state(lv_timer_t *timer)
{
    (void)timer;
    if (state == UI_CONVERSATION_TIMEOUT && lv_tick_elaps(state_since) >= 1000U) {
        ui_app_show_home();
    } else if ((state == UI_CONVERSATION_STANDBY || state == UI_CONVERSATION_NOT_HEARD) &&
               lv_tick_elaps(state_since) >= 30000U) {
        ui_conversation_set_state(UI_CONVERSATION_TIMEOUT);
    }
}

void ui_conversation_set_hold_cb(bool (*callback)(bool))
{
    hold_cb = callback;
}

static void create_page(void)
{
    page.root = ui_page_create_root();
    ui_page_input_init(&page.input);
    lv_group_add_obj(page.input.group, page.root);
    lv_obj_add_event_cb(page.root, page_deleted, LV_EVENT_DELETE, NULL);

    page.viewport = lv_obj_create(page.root);
    lv_obj_remove_style_all(page.viewport);
    lv_obj_remove_flag(page.viewport, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(page.viewport, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(page.viewport, hold_event, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_add_event_cb(page.viewport, hold_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(page.viewport, hold_event, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_set_size(page.viewport, 284, 240);
    lv_obj_center(page.viewport);

    lv_obj_t *captions = lv_obj_create(page.root);
    lv_obj_remove_style_all(captions);
    lv_obj_remove_flag(captions, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(captions, 190, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(captions, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(captions, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(captions, 10, 0);
    lv_obj_align(captions, LV_ALIGN_BOTTOM_MID, 0, -43);

    page.state_label = lv_label_create(captions);
    lv_obj_set_style_text_font(page.state_label, &ui_font_zh_26, 0);
    lv_obj_set_style_text_color(page.state_label, lv_color_white(), 0);

    page.prompt = lv_label_create(captions);
    lv_obj_set_style_text_font(page.prompt, &ui_font_zh_16, 0);
    lv_obj_set_style_text_color(page.prompt, lv_color_hex(0x5C6C83), 0);
    lv_obj_set_width(page.prompt, lv_pct(100));
    lv_obj_set_style_text_align(page.prompt, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(page.prompt, LV_LABEL_LONG_WRAP);

    page.record_icon = ui_icon_create(page.root, UI_ICON_RECORD);
    lv_obj_set_style_transform_scale(page.record_icon, 320, 0);
    lv_obj_set_style_transform_pivot_x(page.record_icon, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(page.record_icon, lv_pct(50), 0);
    lv_obj_align(page.record_icon, LV_ALIGN_BOTTOM_MID, 0, -16);
}

void ui_conversation_start(void)
{
    state = UI_CONVERSATION_STANDBY;
    ui_app_show_page(UI_APP_CONVERSATION);
}

bool ui_conversation_can_record(void)
{
    return state == UI_CONVERSATION_STANDBY || state == UI_CONVERSATION_NOT_HEARD ||
           state == UI_CONVERSATION_SPEAK;
}

void ui_conversation_set_state(UI_CONVERSATION_STATE_T next)
{
    if ((unsigned)next >= UI_CONVERSATION_STATE_COUNT || next == state) return;
    if (state == UI_CONVERSATION_TIMEOUT) return;
    state = next;
    state_since = lv_tick_get();
    if (page.root && !lv_obj_has_flag(page.root, LV_OBJ_FLAG_HIDDEN)) render_state();
}

lv_obj_t *ui_conversation_show(void)
{
    if (page.root == NULL) create_page();
    else {
        lv_obj_remove_flag(page.root, LV_OBJ_FLAG_HIDDEN);
    }
    render_state();
    ui_page_input_activate(&page.input, false);
    ui_status_bar_show();
    state_since = lv_tick_get();
    if (state_timer == NULL) state_timer = lv_timer_create(tick_state, 50U, NULL);
    else lv_timer_resume(state_timer);
    return page.root;
}

void ui_conversation_hide(void)
{
    if (page.root == NULL) return;
    if (state_timer != NULL) lv_timer_pause(state_timer);
    touch_held = false;
    stop_animation();
    ui_page_input_deactivate(&page.input);
    lv_obj_add_flag(page.root, LV_OBJ_FLAG_HIDDEN);
}
