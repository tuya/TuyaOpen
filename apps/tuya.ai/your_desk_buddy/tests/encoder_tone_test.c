/* Exercise LVGL's real encoder release and focus handling without a board. */
#include <assert.h>
#include "../src/ui/pages/ui_level_page.c"

static UI_APP_PAGE_T page, destination;
static unsigned commits;
static lv_indev_data_t sample;
static lv_indev_t *knob;

const UI_ICON_GLYPH_T ui_icon_glyphs[UI_ICON_COUNT] = {
    [UI_ICON_VOLUME] = {LV_FONT_DEFAULT, 0xffffff, "V"},
};

void ui_app_show_settings(void) { destination = UI_APP_SETTINGS; }
void ui_app_show_page(UI_APP_PAGE_T next) { destination = next; }
UI_APP_PAGE_T ui_app_get_page(void) { return page; }
void ui_status_bar_show(void) {}
void ui_app_swipe(lv_dir_t direction) {}
bool ui_home_activity(void) { return false; }
void lvMsgHandle(void) {}
void lvMsgEventReg(lv_obj_t *obj, lv_event_code_t code) {}
void lvMsgEventDel(lv_obj_t *obj) {}

static void changed(bool enabled, UI_ENCODER_SOUND_T sound)
{
    assert(!enabled && sound == UI_ENCODER_SOUND_BUBBLEPOP);
    ++commits;
}

static void read_input(lv_indev_t *dev, lv_indev_data_t *data) { *data = sample; }

static void input(int diff, bool down)
{
    sample = (lv_indev_data_t){.key = LV_KEY_ENTER, .enc_diff = diff,
                               .state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED};
    lv_tick_inc(20);
    lv_indev_read(knob);
}

static void click(void)
{
    input(0, true);
    input(0, false);
}

int main(void)
{
    lv_init();
    lv_display_create(360, 360);
    knob = lv_indev_create();
    lv_indev_set_type(knob, LV_INDEV_TYPE_ENCODER);
    lv_indev_set_read_cb(knob, read_input);
    ui_level_page_set_encoder_sound_cb(changed);
    ui_level_page_set_encoder_sound(false, UI_ENCODER_SOUND_BEAD);
    lv_screen_load(ui_level_page_show(UI_LEVEL_VOLUME));
    page = destination = UI_APP_VOLUME;
    lv_group_t *group = lv_indev_get_group(knob);
    assert(lv_group_get_editing(group));
    click();
    assert(destination == UI_APP_VOLUME && lv_group_get_focused(group) == volume_entry);
    input(-1, false);
    assert(lv_group_get_focused(group) == pages[UI_LEVEL_VOLUME].track && !lv_group_get_editing(group));
    click();
    assert(lv_group_get_editing(group));
    click();
    click();
    assert(destination == UI_APP_ENCODER_SOUND);
    lv_screen_load(ui_level_page_show_encoder_sound());
    page = destination;
    input(1, false);
    click();
    assert(destination == UI_APP_ENCODER_TONE && commits == 0);
    for (int attempt = 0; attempt < 2; ++attempt) {
        lv_screen_load(ui_level_page_show_encoder_tone());
        page = UI_APP_ENCODER_TONE;
        assert(lv_group_get_focused(lv_indev_get_group(knob)) == tone_picker.rows[UI_ENCODER_SOUND_BEAD]);
        assert(ui_level_page_take_preview() == UI_ENCODER_SOUND_COUNT);
        input(1, false);
        assert(ui_level_page_take_preview() == UI_ENCODER_SOUND_BUBBLEPOP);
        assert(commits == 0 && encoder_sound.sound == UI_ENCODER_SOUND_BEAD);
        if (attempt) {
            click();
            assert(destination == UI_APP_ENCODER_SOUND && commits == 1);
        }
        lv_screen_load(ui_level_page_show_encoder_sound());
        ui_level_page_hide_encoder_tone();
        page = UI_APP_ENCODER_SOUND;
        assert(lv_group_get_focused(lv_indev_get_group(knob)) == lv_obj_get_parent(encoder_sound.sound_label));
    }
    assert(encoder_sound.sound == UI_ENCODER_SOUND_BUBBLEPOP);
    return 0;
}
