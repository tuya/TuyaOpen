/* LVGL pointer input with a lightweight stand-in for the external GIF decoder. */
#include <assert.h>
#include "../src/ui/pages/ui_home.c"

static lv_indev_t *pointer;
static lv_indev_data_t sample;
static lv_dir_t swiped;
const UI_ICON_GLYPH_T ui_icon_glyphs[UI_ICON_COUNT] = {
    [UI_ICON_SWIPE_DOWN] = {LV_FONT_DEFAULT, 0xffffff, "v"},
    [UI_ICON_SWIPE_UP] = {LV_FONT_DEFAULT, 0xffffff, "^"},
    [UI_ICON_SWIPE_LEFT] = {LV_FONT_DEFAULT, 0xffffff, "<"},
    [UI_ICON_SWIPE_RIGHT] = {LV_FONT_DEFAULT, 0xffffff, ">"},
};

void ui_status_bar_show(void) {}
void lvMsgHandle(void) {}
void lvMsgEventReg(lv_obj_t *obj, lv_event_code_t code) {}
void lvMsgEventDel(lv_obj_t *obj) {}
UI_APP_PAGE_T ui_app_get_page(void) { return UI_APP_HOME; }

void ui_app_swipe(lv_dir_t direction)
{
    swiped = direction;
    if (direction == LV_DIR_BOTTOM) ui_home_show_idle_face();
}

lv_obj_t *ui_animation_create(lv_obj_t *parent, UI_ANIMATION_ID_T id)
{
    assert(!animation && id < UI_ANIMATION_COUNT);
    return lv_label_create(parent);
}

static void read_input(lv_indev_t *dev, lv_indev_data_t *data) { *data = sample; }

static void touch(int x, int y, bool down)
{
    sample = (lv_indev_data_t){.point = {x, y}, .state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED};
    lv_tick_inc(20);
    lv_indev_read(pointer);
}

static void swipe(int x, int y, int dx, int dy)
{
    swiped = LV_DIR_NONE;
    touch(x, y, true);
    touch(x + dx, y + dy, true);
    touch(x + dx, y + dy, false);
}

static void advance(unsigned ms)
{
    lv_tick_inc(ms);
    ui_home_tick();
}

int main(void)
{
    lv_init();
    lv_display_create(360, 360);
    pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer, read_input);
    lv_screen_load(ui_home_show());
#ifdef ENABLE_DESK_BUDDY_ADC_CALIBRATION_DISPLAY
    ui_home_show_adc("IN 1999    VREF 3300 mV\nVDD 3998    FILT 4001 mV\nRAW 2481 2480 2482 2480\nCHG 0    ICON USB?");
    lv_obj_update_layout(home);
    assert(!lv_obj_has_flag(adc_label, LV_OBJ_FLAG_CLICKABLE));
    /* Status bar ends at 59 and the 46 px clock starts at 157. */
    assert(lv_obj_get_y(adc_label) >= 59 && lv_obj_get_y(adc_label) + lv_obj_get_height(adc_label) <= 157);
#endif
    lv_rand_set_seed(1234);
    assert(!animation);
    unsigned seen = 0;
    for (int i = 0; i < 32; ++i) {
        UI_ANIMATION_ID_T previous = current;
        swipe(180, 30, 0, 90);
        assert(swiped == LV_DIR_BOTTOM && current != previous && current <= UI_ANIMATION_HOME_3);
        seen |= 1U << (current - UI_ANIMATION_HOME_0);
    }
    assert(seen == 15);
#ifdef ENABLE_DESK_BUDDY_ADC_CALIBRATION_DISPLAY
    assert(lv_obj_get_index(adc_label) > lv_obj_get_index(animation));
#endif
    UI_ANIMATION_ID_T face = current;
    ui_home_set_motion("摇晃");
    assert(current == UI_ANIMATION_SHAKE);
    advance(1500);
    assert(current == face);
    ui_home_set_power_hint(true, false);
    advance(501);
    assert(current == UI_ANIMATION_CHARGING);
    advance(3000);
    assert(current == face);
    ui_home_set_power_hint(false, false);
    swipe(180, 180, 0, 0);
    assert(!animation && swiped == LV_DIR_NONE);
    advance(29000);
    assert(!animation);
    advance(1000);
    assert(animation && current != face);
    assert(ui_home_activity() && !animation && !ui_home_activity());
    swipe(180, 330, 0, -90);
    assert(swiped == LV_DIR_TOP);
    swipe(30, 180, 90, 0);
    assert(swiped == LV_DIR_RIGHT);
    swipe(330, 180, -90, 0);
    assert(swiped == LV_DIR_LEFT);
    swipe(180, 30, 0, 90);
    swipe(180, 30, 0, 0);
    assert(!animation);
    ui_home_show_idle_face();
    ui_home_hide();
    ui_home_show();
    advance(501);
    assert(!animation);
    return 0;
}
