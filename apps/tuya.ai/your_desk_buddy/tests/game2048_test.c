/* Headless LVGL test. Feed real pointer and encoder events to the page. */
#include <assert.h>
#include <string.h>
#include "../src/ui/pages/ui_game2048.c"

static unsigned exits;
static lv_indev_data_t sample;
static lv_indev_t *pointer, *encoder;

void ui_app_show_home(void) { ++exits; }
void ui_status_bar_show(void) {}
void lvMsgHandle(void) {}
void lvMsgEventReg(lv_obj_t *obj, lv_event_code_t code) { (void)obj; (void)code; }
void lvMsgEventDel(lv_obj_t *obj) { (void)obj; }

static void read_input(lv_indev_t *dev, lv_indev_data_t *data)
{
    (void)dev;
    *data = sample;
}

static void touch(int x, int y, bool down)
{
    sample = (lv_indev_data_t){.point = {x, y}, .state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED};
    lv_tick_inc(20);
    lv_indev_read(pointer);
}

static void drag(int x, int y, int end_x, int end_y)
{
    touch(x, y, true);
    touch(end_x, end_y, true);
    touch(end_x, end_y, false);
}

static void seed(void)
{
    memset(grid, 0, sizeof(grid));
    grid[5] = 5;
    score = 0;
    won = false;
    draw_grid();
}

static unsigned count_tiles(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < TILE_COUNT; ++i) n += grid[i] != 0;
    return n;
}

int main(void)
{
    lv_init();
    lv_display_create(360, 360);
    pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer, read_input);
    encoder = lv_indev_create();
    lv_indev_set_type(encoder, LV_INDEV_TYPE_ENCODER);
    lv_indev_set_read_cb(encoder, read_input);
    lv_group_t *previous = lv_group_create();
    lv_indev_set_group(encoder, previous);
    lv_screen_load(ui_game2048_show());
    lv_obj_update_layout(root);
    lv_obj_t *first = lv_group_get_focused(controls.group);
    assert(count_tiles() == 2 && lv_group_get_obj_count(controls.group) == 6);
    assert(lv_indev_get_group(encoder) == controls.group);

    const int dest[] = {4, 1, 13, 7};
    for (int i = 0; i < 4; ++i) {
        seed();
        int x = 117 + i * 42;
        drag(x, 312, x, 312);
        assert(grid[dest[i]] == 5 && count_tiles() == 2);
    }
    seed();
    grid[5] = 0;
    grid[4] = 5;
    drag(117, 312, 117, 312);
    assert(grid[4] == 5 && count_tiles() == 1 && !score);
    seed();
    drag(156, 169, 183, 169);
    assert(count_tiles() == 1);
    drag(156, 169, 184, 169);
    assert(grid[7] == 5 && count_tiles() == 2);
    seed();
    drag(156, 169, 159, 312);
    assert(grid[13] == 5 && count_tiles() == 2);
    seed();
    drag(117, 312, 156, 169);
    assert(count_tiles() == 1 && grid[5] == 5);
    touch(156, 169, true);
    lv_indev_reset(pointer, NULL);
    touch(220, 169, false);
    assert(count_tiles() == 1 && !pressed_input);

    seed();
    memset(grid, 0, sizeof(grid));
    grid[0] = grid[1] = grid[2] = grid[3] = 1;
    drag(117, 312, 117, 312);
    assert(score == 8 && grid[0] == 2 && grid[1] == 2 && count_tiles() == 3);
    seed();
    grid[5] = grid[6] = 10;
    drag(117, 312, 117, 312);
    assert(won && score == 2048 && grid[4] == 11);
    for (int i = 0; i < TILE_COUNT; ++i) grid[i] = 1 + (i + i / GRID_SIDE) % 2;
    draw_grid();
    assert(!has_move() && !strcmp(lv_label_get_text(score_label), "GAME OVER"));
    drag(283, 80, 283, 80);
    assert(!won && score == 0 && count_tiles() == 2);
    seed();
    drag(77, 80, 77, 80);
    assert(exits == 1);
    ui_game2048_hide();
    assert(lv_indev_get_group(encoder) == NULL);
    ui_game2048_show();
    assert(grid[5] == 5 && count_tiles() == 1);
    lv_group_focus_obj(first);
    sample = (lv_indev_data_t){.enc_diff = 1};
    lv_indev_read(encoder);
    sample = (lv_indev_data_t){.state = LV_INDEV_STATE_PRESSED, .key = LV_KEY_ENTER};
    lv_indev_read(encoder);
    sample.state = LV_INDEV_STATE_RELEASED;
    lv_indev_read(encoder);
    assert(grid[1] == 5 && count_tiles() == 2);
    return 0;
}
