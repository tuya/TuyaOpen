#include "ui_game2048.h"
#include "ui_app.h"
#include "components/ui_status_bar.h"
#include "tal_api.h"

enum { GRID_SIDE = 4, TILE_COUNT = GRID_SIDE * GRID_SIDE };

static lv_obj_t *root;
static lv_obj_t *tiles[TILE_COUNT];
static lv_obj_t *labels[TILE_COUNT];
static lv_obj_t *score_label;
static uint8_t grid[TILE_COUNT];
static uint32_t score;
static bool initialized;
static bool won;
static lv_indev_t *pressed_input;
static lv_point_t press_point;

static void spawn_tile(void)
{
    uint8_t empty[TILE_COUNT];
    unsigned count = 0;
    for (unsigned i = 0; i < TILE_COUNT; ++i) {
        if (!grid[i]) empty[count++] = i;
    }
    if (count) grid[empty[lv_rand(0, count - 1)]] = lv_rand(0, 9) == 0 ? 2 : 1;
}

static bool has_move(void)
{
    for (unsigned i = 0; i < TILE_COUNT; ++i) {
        if (!grid[i] ||
            (i % GRID_SIDE + 1 < GRID_SIDE && grid[i] == grid[i + 1]) ||
            (i + GRID_SIDE < TILE_COUNT && grid[i] == grid[i + GRID_SIDE])) return true;
    }
    return false;
}

static void draw_grid(void)
{
    static const uint32_t colors[] = {
        0x162234, 0x2D425A, 0x35576C, 0x176C69, 0x128471, 0xA36132,
        0xA14763, 0x694DB2, 0xC49746,
    };
    for (unsigned i = 0; i < TILE_COUNT; ++i) {
        unsigned level = grid[i];
        lv_obj_set_style_bg_color(tiles[i], lv_color_hex(colors[LV_MIN(level, 8)]), 0);
        if (level) lv_label_set_text_fmt(labels[i], "%lu", (unsigned long)(1UL << level));
        else lv_label_set_text_static(labels[i], "");
    }
    if (!has_move()) lv_label_set_text_static(score_label, "GAME OVER");
    else if (won) lv_label_set_text_fmt(score_label, "2048!  %lu", (unsigned long)score);
    else lv_label_set_text_fmt(score_label, "2048  /  %lu", (unsigned long)score);
}

static unsigned tile_index(lv_dir_t direction, unsigned line, unsigned step)
{
    if (direction == LV_DIR_RIGHT || direction == LV_DIR_BOTTOM) step = GRID_SIDE - 1U - step;
    return direction == LV_DIR_TOP || direction == LV_DIR_BOTTOM ?
           step * GRID_SIDE + line : line * GRID_SIDE + step;
}

/* Compact toward the swipe direction and merge each pair once. */
static void move(lv_dir_t direction)
{
    if (direction != LV_DIR_LEFT && direction != LV_DIR_RIGHT &&
        direction != LV_DIR_TOP && direction != LV_DIR_BOTTOM) return;

    bool changed = false;
    for (unsigned line = 0; line < GRID_SIDE; ++line) {
        uint8_t values[GRID_SIDE];
        uint8_t merged[GRID_SIDE] = {0};
        unsigned count = 0, out = 0;
        for (unsigned step = 0; step < GRID_SIDE; ++step) {
            uint8_t level = grid[tile_index(direction, line, step)];
            if (level) values[count++] = level;
        }
        for (unsigned i = 0; i < count; ++i) {
            uint8_t level = values[i];
            if (i + 1 < count && level == values[i + 1]) {
                ++i;
                ++level;
                score += 1UL << level;
                if (level >= 11) won = true;
            }
            merged[out++] = level;
        }
        for (unsigned step = 0; step < GRID_SIDE; ++step) {
            unsigned index = tile_index(direction, line, step);
            if (grid[index] != merged[step]) changed = true;
            grid[index] = merged[step];
        }
    }
    if (changed) {
        spawn_tile();
        draw_grid();
    }
}

static void gesture(lv_event_t *event)
{
    lv_obj_t *object = lv_event_get_current_target(event);
    if (lv_event_get_target(event) != object) return;
    lv_indev_t *input = lv_indev_active();
    if (input == NULL || lv_indev_get_type(input) != LV_INDEV_TYPE_POINTER) return;

    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        pressed_input = input;
        lv_indev_get_point(input, &press_point);
    } else if (code == LV_EVENT_PRESS_LOST) {
        pressed_input = NULL;
    } else if (code == LV_EVENT_RELEASED && pressed_input == input) {
        lv_point_t point;
        lv_indev_get_point(input, &point);
        pressed_input = NULL;

        int32_t dx = point.x - press_point.x;
        int32_t dy = point.y - press_point.y;
        if (LV_ABS(dx) < 36 && LV_ABS(dy) < 36) return;

        lv_dir_t direction;
        if (LV_ABS(dx) > LV_ABS(dy)) direction = dx > 0 ? LV_DIR_RIGHT : LV_DIR_LEFT;
        else direction = dy > 0 ? LV_DIR_BOTTOM : LV_DIR_TOP;
        PR_NOTICE("[GAME2048] swipe %s", direction == LV_DIR_LEFT ? "left" :
                  direction == LV_DIR_RIGHT ? "right" :
                  direction == LV_DIR_TOP ? "up" : "down");
        move(direction);
    }
}

static void new_game(lv_event_t *event)
{
    (void)event;
    for (unsigned i = 0; i < TILE_COUNT; ++i) grid[i] = 0;
    score = 0;
    won = false;
    initialized = true;
    spawn_tile();
    spawn_tile();
    draw_grid();
}

static void back(lv_event_t *event)
{
    (void)event;
    ui_app_show_home();
}

static void button(const char *text, int x, lv_event_cb_t callback)
{
    lv_obj_t *obj = lv_button_create(root);
    lv_obj_set_size(obj, 73, 34);
    lv_obj_align(obj, LV_ALIGN_BOTTOM_MID, x, -27);
    lv_obj_set_style_bg_color(obj, lv_color_hex(0x164E63), 0);
    lv_obj_add_event_cb(obj, callback, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t *label = lv_label_create(obj);
    lv_label_set_text_static(label, text);
    lv_obj_center(label);
}

void ui_game2048_show(void)
{
    if (root == NULL) {
        root = lv_obj_create(lv_screen_active());
        lv_obj_remove_style_all(root);
        lv_obj_set_size(root, 360, 360);
        lv_obj_center(root);
        lv_obj_set_style_bg_color(root, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
        lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_flag(root, LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_add_event_cb(root, gesture, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(root, gesture, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(root, gesture, LV_EVENT_PRESS_LOST, NULL);
        score_label = lv_label_create(root);
        lv_obj_set_style_text_color(score_label, lv_color_white(), 0);
        lv_obj_align(score_label, LV_ALIGN_TOP_MID, 0, 62);
        for (unsigned i = 0; i < TILE_COUNT; ++i) {
            lv_obj_t *tile = lv_obj_create(root);
            lv_obj_remove_style_all(tile);
            lv_obj_remove_flag(tile, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_size(tile, 49, 49);
            lv_obj_set_pos(tile, 75 + (i % GRID_SIDE) * 54, 83 + (i / GRID_SIDE) * 54);
            lv_obj_set_style_radius(tile, 7, 0);
            lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
            tiles[i] = tile;
            labels[i] = lv_label_create(tile);
            lv_obj_set_style_text_color(labels[i], lv_color_white(), 0);
            lv_obj_center(labels[i]);
        }
        button(LV_SYMBOL_LEFT, -48, back);
        button(LV_SYMBOL_REFRESH, 48, new_game);
    }
    lv_obj_remove_flag(root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(root);
    ui_status_bar_show();
    if (!initialized) new_game(NULL);
}

void ui_game2048_hide(void)
{
    if (root != NULL) lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);
}
