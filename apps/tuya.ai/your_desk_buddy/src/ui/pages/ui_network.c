#include "ui_network.h"
#include "components/ui_icon.h"
#include "components/ui_page_input.h"
#include "components/ui_status_bar.h"
#include "ui_app.h"

static struct {
    lv_obj_t *root;
    lv_obj_t *icon;
    lv_obj_t *heading;
    lv_obj_t *hint;
    lv_obj_t *back;
    lv_obj_t *unbind;
    lv_obj_t *cancel;
    lv_obj_t *confirm;
    UI_PAGE_INPUT_T input;
    bool confirming;
} page;

static bool connected(void)
{
    return lv_subject_get_int(ui_status_bar_wifi_subject()) != 0;
}

static void show_button(lv_obj_t *button, bool visible)
{
    if (visible) {
        lv_obj_remove_flag(button, LV_OBJ_FLAG_HIDDEN);
        if (lv_obj_get_group(button) == NULL) lv_group_add_obj(page.input.group, button);
    } else {
        if (lv_obj_get_group(button) != NULL) lv_group_remove_obj(button);
        lv_obj_add_flag(button, LV_OBJ_FLAG_HIDDEN);
    }
}

static void render(void)
{
    bool online = connected();
    bool confirming = page.confirming;
    ui_icon_set(page.icon, online ? UI_ICON_WIFI_TOP : UI_ICON_WIFI_DISCONNECTED);
    lv_obj_set_style_text_color(page.icon, lv_color_hex(confirming ? 0xFBBF24 : online ? 0x5EEAD4 : 0x94A3B8), 0);
    lv_label_set_text_static(page.heading, confirming ? "解绑确认" : online ? "已联网" : "未连接");
    const char *hint = online ? "解除配网后网络将会断开" : "请先使用涂鸦APP配网";
    if (confirming) {
        hint = online ? "解绑后涂鸦APP将与设备断开联系" : "解绑后请使用涂鸦APP配网";
    }
    lv_label_set_text_static(page.hint, hint);

    show_button(page.back, !confirming);
    show_button(page.unbind, !confirming);
    show_button(page.cancel, confirming);
    show_button(page.confirm, confirming);
    lv_group_focus_obj(confirming ? page.cancel : page.back);
}

static void wifi_changed(lv_observer_t *observer, lv_subject_t *subject)
{
    (void)observer;
    (void)subject;
    page.confirming = false;
    render();
}

bool ui_network_can_auto_exit(void)
{
    return !page.confirming;
}

static void (*unbind_cb)(void);

void ui_network_set_unbind_cb(void (*callback)(void))
{
    unbind_cb = callback;
}

static void button_clicked(lv_event_t *event)
{
    lv_obj_t *button = lv_event_get_current_target(event);
    if (button == page.back) {
        ui_app_show_settings();
        return;
    }

    if (page.confirming && button == page.confirm) {
        page.confirming = false;
        render();
        if (unbind_cb != NULL) unbind_cb();
        return;
    }
    page.confirming = button == page.unbind;
    render();
}

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, const char *text)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text_static(label, text);
    return label;
}

static lv_obj_t *make_button(const char *name, int32_t x, bool accent)
{
    lv_obj_t *button = lv_button_create(page.root);
    lv_obj_remove_style_all(button);
    lv_obj_set_size(button, 92, 41);
    lv_obj_align(button, LV_ALIGN_TOP_MID, x, 252);
    lv_obj_set_style_radius(button, 22, 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(accent ? 0xFBBF24 : 0x1E293B), 0);
    lv_obj_set_style_border_width(button, 2, LV_STATE_FOCUSED);
    lv_obj_set_style_border_color(button, lv_color_hex(0x5EEAD4), LV_STATE_FOCUSED);
    lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ON_FOCUS |
                      LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_t *label = make_label(button, &ui_font_zh_20, name);
    lv_obj_set_style_text_color(label, accent ? lv_color_black() : lv_color_white(), 0);
    lv_obj_center(label);
    lv_obj_add_event_cb(button, button_clicked, LV_EVENT_SHORT_CLICKED, NULL);
    return button;
}

static void deleted(lv_event_t *event)
{
    (void)event;
    ui_page_input_destroy(&page.input);
    page.root = NULL;
}

static void create_page(void)
{
    page.root = ui_page_create_root();
    ui_page_input_init(&page.input);
    lv_obj_add_event_cb(page.root, deleted, LV_EVENT_DELETE, NULL);

    lv_obj_t *title = make_label(page.root, &ui_font_zh_26, "网络");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 68);

    lv_obj_t *badge = lv_obj_create(page.root);
    lv_obj_remove_style_all(badge);
    lv_obj_remove_flag(badge, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(badge, 52, 52);
    lv_obj_align(badge, LV_ALIGN_TOP_MID, 0, 107);
    lv_obj_set_style_bg_color(badge, lv_color_hex(0x1E293B), 0);
    lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, 0);
    page.icon = ui_icon_create(badge, UI_ICON_WIFI_DISCONNECTED);
    lv_obj_center(page.icon);

    page.heading = make_label(page.root, &ui_font_zh_32, "");
    lv_obj_align(page.heading, LV_ALIGN_TOP_MID, 0, 166);
    page.hint = make_label(page.root, &ui_font_zh_16, "");
    lv_obj_set_width(page.hint, 256);
    lv_obj_set_style_text_color(page.hint, lv_color_hex(0x94A3B8), 0);
    lv_obj_align(page.hint, LV_ALIGN_TOP_MID, 0, 208);

    page.back = make_button("返回", -51, false);
    page.unbind = make_button("解绑", 51, true);
    page.cancel = make_button("取消", -51, false);
    page.confirm = make_button("确认解绑", 51, true);
    lv_subject_add_observer_obj(ui_status_bar_wifi_subject(), wifi_changed, page.root, NULL);
}

lv_obj_t *ui_network_show(void)
{
    page.confirming = false;
    if (page.root == NULL) {
        create_page();
    } else {
        lv_obj_remove_flag(page.root, LV_OBJ_FLAG_HIDDEN);
        render();
    }
    ui_page_input_activate(&page.input, false);
    ui_status_bar_show();
    return page.root;
}

void ui_network_hide(void)
{
    if (page.root == NULL) return;
    ui_page_input_deactivate(&page.input);
    lv_obj_add_flag(page.root, LV_OBJ_FLAG_HIDDEN);
}
