#include "ui_hold_icon.h"

static const uint32_t colors[] = {
    [UI_HOLD_SETTINGS] = 0x62D7FF,
    [UI_HOLD_HOME] = 0x5CF7BF,
    [UI_HOLD_BACK] = 0xFFD174,
    [UI_HOLD_POWER] = 0xFF7883,
};

static void draw_path(lv_layer_t *layer, const lv_point_t *center, const lv_point_t *points,
                      size_t count, lv_color_t color)
{
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = color;
    line.width = 4;
    line.round_start = 1;
    line.round_end = 1;
    for (size_t i = 1; i < count; ++i) {
        line.p1.x = center->x + points[i - 1].x;
        line.p1.y = center->y + points[i - 1].y;
        line.p2.x = center->x + points[i].x;
        line.p2.y = center->y + points[i].y;
        lv_draw_line(layer, &line);
    }
}

static void draw_icon(lv_event_t *event)
{
    lv_obj_t *obj = lv_event_get_current_target(event);
    UI_HOLD_ICON_T kind = (UI_HOLD_ICON_T)(uintptr_t)lv_obj_get_user_data(obj);
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t area;
    lv_obj_get_coords(obj, &area);
    lv_point_t center = {(area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2};
    lv_color_t color = lv_color_hex(colors[kind]);

    if (kind == UI_HOLD_SETTINGS) {
        static const lv_point_t gear[] = {
            {-5,-16}, {-3,-23}, {3,-23}, {5,-16}, {9,-14}, {15,-17}, {20,-12}, {17,-6},
            {18,-2}, {23,1}, {22,7}, {15,8}, {12,12}, {13,19}, {7,22}, {2,17},
            {-2,17}, {-7,22}, {-13,19}, {-12,12}, {-15,8}, {-22,7}, {-23,1}, {-18,-2},
            {-17,-6}, {-20,-12}, {-15,-17}, {-9,-14}, {-5,-16},
        };
        draw_path(layer, &center, gear, sizeof(gear) / sizeof(gear[0]), color);
        lv_draw_rect_dsc_t hub;
        lv_draw_rect_dsc_init(&hub);
        hub.bg_opa = LV_OPA_TRANSP;
        hub.border_color = color;
        hub.border_width = 4;
        hub.radius = LV_RADIUS_CIRCLE;
        lv_area_t hub_area = {center.x - 8, center.y - 8, center.x + 8, center.y + 8};
        lv_draw_rect(layer, &hub, &hub_area);
    } else if (kind == UI_HOLD_HOME) {
        static const lv_point_t roof[] = {{-23, -3}, {0, -22}, {23, -3}};
        static const lv_point_t walls[] = {
            {-17, -8}, {-17, 19}, {-6, 19}, {-6, 5}, {6, 5}, {6, 19}, {17, 19}, {17, -8},
        };
        draw_path(layer, &center, roof, sizeof(roof) / sizeof(roof[0]), color);
        draw_path(layer, &center, walls, sizeof(walls) / sizeof(walls[0]), color);
    } else if (kind == UI_HOLD_BACK) {
        static const lv_point_t head[] = {{-7, -21}, {-20, -8}, {-7, 5}};
        static const lv_point_t stem[] = {{-20, -8}, {6, -8}};
        static const lv_point_t tail[] = {{6, 18}, {-6, 18}};
        lv_draw_arc_dsc_t bend;
        lv_draw_arc_dsc_init(&bend);
        bend.center = (lv_point_t){center.x + 6, center.y + 5};
        bend.radius = 15;
        bend.width = 4;
        bend.start_angle = 270;
        bend.end_angle = 450;
        bend.color = color;
        bend.rounded = 1;
        lv_draw_arc(layer, &bend);
        draw_path(layer, &center, head, sizeof(head) / sizeof(head[0]), color);
        draw_path(layer, &center, stem, sizeof(stem) / sizeof(stem[0]), color);
        draw_path(layer, &center, tail, sizeof(tail) / sizeof(tail[0]), color);
    } else {
        lv_draw_arc_dsc_t ring;
        lv_draw_arc_dsc_init(&ring);
        ring.center = center;
        ring.radius = 22;
        ring.width = 4;
        ring.start_angle = 305;
        ring.end_angle = 595;
        ring.color = color;
        ring.rounded = 1;
        lv_draw_arc(layer, &ring);
        static const lv_point_t stem[] = {{0, -23}, {0, -1}};
        draw_path(layer, &center, stem, sizeof(stem) / sizeof(stem[0]), color);
    }
}

lv_obj_t *ui_hold_icon_create(lv_obj_t *parent)
{
    lv_obj_t *icon = lv_obj_create(parent);
    if (icon == NULL) return NULL;
    lv_obj_remove_style_all(icon);
    lv_obj_remove_flag(icon, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(icon, 102, 102);
    lv_obj_add_event_cb(icon, draw_icon, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_center(icon);
    return icon;
}

void ui_hold_icon_set(lv_obj_t *icon, UI_HOLD_ICON_T kind)
{
    lv_obj_set_user_data(icon, (void *)(uintptr_t)kind);
    lv_obj_invalidate(icon);
}
