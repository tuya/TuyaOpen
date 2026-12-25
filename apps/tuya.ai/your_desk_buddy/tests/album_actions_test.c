/* Headless LVGL with deterministic storage failures and delayed page changes. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"

typedef int OPERATE_RET;
typedef void *IMAGE_ALBUM_HANDLE, *IMAGE_ALBUM_SCAN_HANDLE, *TUYA_FILE;
typedef struct { char filename[32]; } ALBUM_IMAGE_ITEM_T;
typedef struct { int key, order; } IMAGE_ALBUM_SORT_OPT_T;
typedef struct { int width, height, format, fit; } ALBUM_THUMB_CFG_T;
typedef struct { uint8_t *buf; unsigned width, height, size; } ALBUM_THUMB_T;
typedef struct { const char *data; size_t datalen; } AI_NOTIFY_TEXT_T;
typedef struct { int type; AI_NOTIFY_TEXT_T *data; } AI_NOTIFY_EVENT_T;
enum {
    OPRT_OK, AI_USER_EVT_TEXT_STREAM_START, AI_USER_EVT_TEXT_STREAM_DATA,
    AI_USER_EVT_TEXT_STREAM_ABORT, AI_USER_EVT_TEXT_STREAM_STOP, ALBUM_FILENAME_MAX_LEN = 32,
    IMAGE_ALBUM_SORT_SAVE_SEQ, IMAGE_ALBUM_SORT_DESC, ALBUM_THUMB_FMT_RGB565, ALBUM_THUMB_FIT_COVER
};
#define DESK_BUDDY_VOLUME "/mock"
#define PR_DEBUG(...) ((void)elapsed, (void)thumb_ms)
#define PR_NOTICE(...) ((void)0)
#define tkl_fgetsize(p) ((void)(p), -1)
#define tkl_fopen(...) NULL
#define tkl_fread(...) 0
#define tkl_fclose(...) 0
#define tkl_system_psram_malloc malloc
#define tkl_system_psram_free free
#define tal_system_get_millisecond lv_tick_get
#define ai_audio_player_stop(...) 0
#define tuya_ai_output_stop(...) 0
#define tuya_ai_agent_event(...) 0
#define ai_picture_input_recognize(...) 0
#define image_album_read(h, ...) ((void)(h), -1)
#define image_album_free_file_data free
#define image_album_find_by_name(...) NULL
#define image_album_scan_set_sort(h, s) ((void)(s), 0)
#define image_album_scan_deinit(h) ((void)(h))
#define image_album_scan_get_count(h) count_mock
#define image_album_scan_seek(h, n) (cursor = (n), 0)
#define lv_vendor_wake() ((void)0)

static int locked, scan_error, decode_error, delete_error, deletes, removed;
static unsigned cursor, count_mock = 2;
static char deleted[32];
static void lv_vendor_disp_lock(void) { assert(!locked); locked = 1; }
static void lv_vendor_disp_unlock(void) { assert(locked); locked = 0; }
static int scan_mock(void) { assert(!locked); cursor = 0; return scan_error; }
#define image_album_scan_init(...) scan_mock()
#define image_album_scan_next(h, item) (strcpy((item)->filename, cursor ? "b.jpg" : "a.jpg"), 0)
static int thumb_mock(ALBUM_THUMB_T *out)
{
    assert(!locked);
    if (decode_error) return -1;
    *out = (ALBUM_THUMB_T){calloc(1, 8), 2, 2, 8};
    return 0;
}
#define album_thumb_get(h, n, m, cfg, out) ((void)(cfg), thumb_mock(out))
static void album_thumb_free(ALBUM_THUMB_T *t) { free(t->buf); t->buf = NULL; }
static int image_album_delete(IMAGE_ALBUM_HANDLE h, const char *name)
{
    assert(!locked);
    ++deletes;
    strcpy(deleted, name);
    if (!delete_error) --count_mock;
    return delete_error;
}
static int ai_picture_input_del_from_album(char *name) { ++removed; return 0; }

#include "../src/ui/pages/ui_album.c"

const UI_ICON_GLYPH_T ui_icon_glyphs[UI_ICON_COUNT] = {0};
void ui_status_bar_show(void) {}
void ui_app_show_page(UI_APP_PAGE_T page) {}
void ui_app_swipe(lv_dir_t direction) {}
UI_APP_PAGE_T ui_app_get_page(void) { return UI_APP_ALBUM; }
bool ui_home_activity(void) { return false; }
void lvMsgHandle(void) {}
void lvMsgEventReg(lv_obj_t *obj, lv_event_code_t code) {}
void lvMsgEventDel(lv_obj_t *obj) {}

static unsigned album_clicks;
static lv_indev_state_t key_state;

static void count_album_click(lv_event_t *event)
{
    (void)event;
    ++album_clicks;
}

static void read_encoder(lv_indev_t *dev, lv_indev_data_t *data)
{
    (void)dev;
    data->key = LV_KEY_ENTER;
    data->state = key_state;
}

static void click_encoder(lv_indev_t *dev)
{
    key_state = LV_INDEV_STATE_RELEASED;
    lv_indev_read(dev);
    key_state = LV_INDEV_STATE_PRESSED;
    lv_indev_read(dev);
    key_state = LV_INDEV_STATE_RELEASED;
    lv_indev_read(dev);
}

static void test_album_return_home(void)
{
    lv_indev_t *dev = lv_indev_create();
    lv_indev_set_type(dev, LV_INDEV_TYPE_ENCODER);
    lv_indev_set_read_cb(dev, read_encoder);
    UI_PAGE_INPUT_T camera = {0};
    ui_page_input_init(&camera);
    lv_obj_t *screen = lv_obj_create(NULL);
    lv_obj_t *button = lv_button_create(screen);
    lv_obj_add_event_cb(button, count_album_click, LV_EVENT_CLICKED, NULL);
    lv_group_add_obj(camera.group, button);
    lv_screen_load(screen);
    ui_page_input_activate(&camera, false);
    click_encoder(dev);
    assert(album_clicks == 1);

    ui_page_input_reset_for_navigation();
    lv_screen_load(ui_album_show());
    ui_page_input_deactivate(&camera);
    assert(lv_indev_get_group(dev) == input.group);

    ui_page_input_reset_for_navigation();
    lv_screen_load(lv_obj_create(NULL));
    assert(lv_indev_get_group(dev) == NULL);
    ui_album_hide();
    click_encoder(dev);
    assert(album_clicks == 1 && lv_indev_get_group(dev) == NULL);
    ui_page_input_destroy(&camera);
    lv_indev_delete(dev);
}

int main(void)
{
    lv_init();
    lv_display_create(360, 360);
    lv_screen_load(ui_album_show());
    scan_error = -1;
    ui_album_poll();
    assert(lv_obj_has_flag(empty_state, LV_OBJ_FLAG_HIDDEN));
    assert(!lv_obj_has_flag(retry_button, LV_OBJ_FLAG_HIDDEN));
    scan_error = 0;
    retry_clicked(NULL);
    ui_album_poll();
    assert(!strcmp(current_name, "a.jpg"));
    turn_page(true);
    delete_clicked(NULL);
    assert(!confirm_open && lv_obj_has_state(delete_button, LV_STATE_DISABLED));
    decode_error = -1;
    ui_album_poll();
    assert(!lv_obj_has_flag(previous, LV_OBJ_FLAG_HIDDEN) && !current_name[0]);
    decode_error = 0;
    turn_page(false);
    ui_album_poll();
    delete_clicked(NULL);
    assert(confirm_open);
    confirm_close_clicked(NULL);
    confirm_delete_clicked(NULL);
    ui_album_poll();
    assert(!deletes);
    delete_clicked(NULL);
    ++revision;
    confirm_delete_clicked(NULL);
    ui_album_poll();
    assert(!deletes);
    turn_page(true);
    ui_album_poll();
    delete_clicked(NULL);
    confirm_delete_clicked(NULL);
    assert(!deletes && !ui_album_can_auto_exit());
    delete_error = -1;
    ui_album_poll();
    assert(deletes == 1 && !removed && displayed.buf && !strcmp(deleted, "b.jpg"));
    assert(!strcmp(lv_label_get_text(hint), "删除失败"));
    delete_error = 0;
    delete_clicked(NULL);
    confirm_delete_clicked(NULL);
    ui_album_poll();
    assert(deletes == 2 && removed == 1 && total == 1 && !strcmp(current_name, "a.jpg"));
    delete_clicked(NULL);
    ui_album_hide();
    confirm_delete_clicked(NULL);
    ui_album_poll();
    assert(deletes == 2);
    ui_album_show();
    ui_album_poll();
    delete_clicked(NULL);
    confirm_delete_clicked(NULL);
    ui_album_poll();
    assert(deletes == 3 && !total && !lv_obj_has_flag(empty_state, LV_OBJ_FLAG_HIDDEN));
    ui_album_hide();
    test_album_return_home();
    return 0;
}
