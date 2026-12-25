#include "ui_net_config.h"
#include "components/ui_icon.h"
#include "components/ui_page_input.h"
#include "components/ui_status_bar.h"
#include "components/ui_version_row.h"
#include "ui_app.h"
#include <string.h>
#if LV_USE_QRCODE
#include "src/libs/qrcode/lv_qrcode.h"
#endif

enum { DOT_COUNT = 3, VERSION_CAPACITY = 24, PAIRING_TIMEOUT_MS = 180000, TIMEOUT_NOTICE_MS = 2000 };

static struct {
    lv_obj_t *root;
#if LV_USE_QRCODE
    lv_obj_t *qr_panel;
#endif
    lv_obj_t *arc;
    lv_obj_t *icon;
    lv_obj_t *title_row;
    lv_obj_t *title;
    lv_obj_t *ota_heading;
    lv_obj_t *prompt;
    lv_obj_t *version;
    lv_obj_t *loader;
    lv_obj_t *dots[DOT_COUNT];
    lv_obj_t *confirm;
    UI_PAGE_INPUT_T input;
    lv_timer_t *timer;
    lv_timer_t *state_timer;
} page;

static UI_NET_CONFIG_STATE_T state = UI_NET_CONFIG_PAIRING;
static UI_APP_PAGE_T return_page = UI_APP_NET;
static uint8_t progress;
static unsigned phase;
static char pairing_url[192];
static char new_version[VERSION_CAPACITY] = "V1.0.0";

static void state_elapsed(lv_timer_t *timer)
{
    lv_timer_pause(timer);
    if (ui_app_get_page() != UI_APP_NET_CONFIG) return;
    if (state == UI_NET_CONFIG_PAIRING) {
        ui_net_config_set_state(UI_NET_CONFIG_TIMEOUT);
    } else if (state == UI_NET_CONFIG_SUCCESS || state == UI_NET_CONFIG_TIMEOUT || state == UI_NET_CONFIG_FAILED) {
        ui_app_show_page(return_page);
    }
}

static void visible(lv_obj_t *obj, bool show)
{
    if (show) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static void paint_dots(void)
{
    static const uint32_t blue[] = {0x7DD3FC, 0x457490, 0x29445A};
    static const uint32_t green[] = {0x34D339, 0x1E7756, 0x124935};
    const uint32_t *colors = state == UI_NET_CONFIG_SUCCESS ? green : blue;
    for (unsigned i = 0; i < DOT_COUNT; ++i) {
        lv_obj_set_style_bg_color(page.dots[i], lv_color_hex(colors[(i + DOT_COUNT - phase) % DOT_COUNT]), 0);
    }
}

static void tick_loader(lv_timer_t *timer)
{
    (void)timer;
    phase = (phase + 1U) % DOT_COUNT;
    paint_dots();
}

static void render(void)
{
    static const char *const titles[] = {
        [UI_NET_CONFIG_PAIRING] = "正在配网",
        [UI_NET_CONFIG_SUCCESS] = "配网成功",
        [UI_NET_CONFIG_NEW_VERSION] = "发现新版本",
        [UI_NET_CONFIG_FAILED] = "配网失败",
        [UI_NET_CONFIG_QR] = "设备配网",
        [UI_NET_CONFIG_TIMEOUT] = "配网超时",
    };
    static const char *const prompts[] = {
        [UI_NET_CONFIG_PAIRING] = "稍等片刻，马上就好",
        [UI_NET_CONFIG_SUCCESS] = "",
        [UI_NET_CONFIG_NEW_VERSION] = "请在涂鸦APP上进行更新",
        [UI_NET_CONFIG_FAILED] = "请重新配一下网",
        [UI_NET_CONFIG_QR] = "请使用涂鸦APP扫描配网或直接扫描配网",
        [UI_NET_CONFIG_TIMEOUT] = "请重新配一下网",
    };
    bool pairing = state == UI_NET_CONFIG_PAIRING;
    bool success = state == UI_NET_CONFIG_SUCCESS;
    bool available = state == UI_NET_CONFIG_NEW_VERSION;
    bool failed = state == UI_NET_CONFIG_FAILED || state == UI_NET_CONFIG_TIMEOUT;
    bool qr = state == UI_NET_CONFIG_QR;
    bool loading = pairing;
    bool can_confirm = available || failed;

#if LV_USE_QRCODE
    if (page.qr_panel != NULL) visible(page.qr_panel, qr);
#endif
    visible(page.arc, pairing);
    visible(page.icon, !pairing && !qr);
    visible(page.ota_heading, available);
    visible(page.version, available);
    visible(page.loader, loading);
    visible(page.confirm, can_confirm);

    if (pairing) {
        lv_arc_set_value(page.arc, progress);
    } else if (!qr) {
        const UI_ICON_GLYPH_T *glyph =
            &ui_icon_glyphs[success ? UI_ICON_NET_OK : available ? UI_ICON_OTA : UI_ICON_OTA_ERROR];
        lv_obj_set_style_text_font(page.icon, glyph->font, 0);
        lv_obj_set_style_text_color(page.icon, lv_color_hex(glyph->rgb), 0);
        lv_label_set_text_static(page.icon, glyph->text);
        lv_obj_align(page.icon, LV_ALIGN_TOP_MID, 0, available ? 111 : 98);
    }

    lv_obj_set_style_text_color(page.title, lv_color_hex(failed ? 0xF87171 : 0xFFFFFF), 0);
    lv_label_set_text_static(page.title, titles[state]);
    lv_obj_align(page.title_row, LV_ALIGN_TOP_MID, 0, qr ? 47 : 180);
    if (available) lv_label_set_text(page.version, new_version);
    lv_obj_set_style_text_font(page.prompt, (available || qr) ? &ui_font_zh_16 : &ui_font_zh_20, 0);
    lv_obj_set_style_text_color(page.prompt, lv_color_hex(qr ? 0xFFFFFF : available ? 0x5C6C83 : 0x64748B), 0);
    lv_obj_set_width(page.prompt, qr ? 180 : failed ? 248 : LV_SIZE_CONTENT);
    lv_label_set_text_static(page.prompt, prompts[state]);
    if (available || qr) {
        lv_obj_align(page.prompt, LV_ALIGN_BOTTOM_MID, 0, qr ? -50 : -43);
    } else {
        /* Put failure guidance below the confirmation button to avoid overlap. */
        lv_obj_align(page.prompt, LV_ALIGN_TOP_MID, 0, failed ? 292 : 230);
    }

    if (loading && !lv_obj_has_flag(page.root, LV_OBJ_FLAG_HIDDEN)) {
        paint_dots();
        lv_timer_resume(page.timer);
    } else {
        lv_timer_pause(page.timer);
    }
    lv_timer_pause(page.state_timer);
    if (!lv_obj_has_flag(page.root, LV_OBJ_FLAG_HIDDEN) &&
        (pairing || success || failed)) {
        uint32_t delay = pairing ? PAIRING_TIMEOUT_MS : success ? 1000U : TIMEOUT_NOTICE_MS;
        lv_timer_set_period(page.state_timer, delay);
        lv_timer_reset(page.state_timer);
        lv_timer_resume(page.state_timer);
    }
    if (!can_confirm) {
        if (lv_obj_get_group(page.confirm) != NULL) lv_group_remove_obj(page.confirm);
    } else if (lv_obj_get_group(page.confirm) == NULL) {
        lv_group_add_obj(page.input.group, page.confirm);
        lv_group_focus_obj(page.confirm);
    }
}

static void deleted(lv_event_t *event)
{
    (void)event;
    lv_timer_delete(page.timer);
    lv_timer_delete(page.state_timer);
    ui_page_input_destroy(&page.input);
    page.root = NULL;
}

static void confirm_clicked(lv_event_t *event)
{
    (void)event;
    ui_app_show_page(return_page);
}

static lv_obj_t *label(const lv_font_t *font, lv_align_t align, int y)
{
    lv_obj_t *obj = lv_label_create(page.root);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(obj, align, 0, y);
    return obj;
}

#if LV_USE_QRCODE
static lv_obj_t *create_pairing_code(lv_obj_t *parent)
{
    if (pairing_url[0] == '\0') return NULL;
    lv_obj_t *panel = lv_obj_create(parent);
    lv_obj_remove_style_all(panel);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(panel, 170, 170);
    lv_obj_center(panel);
    lv_obj_set_style_bg_color(panel, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(panel, 10, 0);
    lv_obj_set_style_clip_corner(panel, true, 0);

    lv_obj_t *code = lv_qrcode_create(panel);
    lv_qrcode_set_size(code, 160);
    if (lv_qrcode_update(code, pairing_url, strlen(pairing_url)) != LV_RESULT_OK) {
        lv_obj_delete(panel);
        return NULL;
    }
    lv_obj_center(code);
    return panel;
}
#endif

static void create_page(void)
{
    page.root = ui_page_create_root();
    ui_page_input_init(&page.input);

#if LV_USE_QRCODE
    page.qr_panel = create_pairing_code(page.root);
#endif

    page.arc = lv_arc_create(page.root);
    lv_obj_remove_style_all(page.arc);
    lv_obj_set_size(page.arc, 73, 73);
    lv_obj_align(page.arc, LV_ALIGN_TOP_MID, 0, 98);
    lv_arc_set_rotation(page.arc, 270);
    lv_arc_set_bg_angles(page.arc, 0, 360);
    lv_arc_set_range(page.arc, 0, 100);
    lv_obj_set_style_arc_width(page.arc, 5, LV_PART_MAIN);
    lv_obj_set_style_arc_width(page.arc, 5, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(page.arc, lv_color_hex(0x294E60), LV_PART_MAIN);
    lv_obj_set_style_arc_color(page.arc, lv_color_hex(0x7DD3FC), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(page.arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(page.arc, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_remove_flag(page.arc, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *wifi = ui_icon_create(page.arc, UI_ICON_WIFI_MENU);
    lv_obj_set_style_text_color(wifi, lv_color_hex(0x7DD3FC), 0);
    lv_obj_center(wifi);

    page.icon = ui_icon_create(page.root, UI_ICON_WIFI_MENU);
    page.ota_heading = label(&ui_font_zh_26, LV_ALIGN_TOP_MID, 63);
    lv_label_set_text_static(page.ota_heading, "OTA");
    page.title_row = ui_version_row_create(page.root, &page.title, &page.version);
    page.prompt = label(&ui_font_zh_20, LV_ALIGN_TOP_MID, 230);
    lv_label_set_long_mode(page.prompt, LV_LABEL_LONG_WRAP);

    page.loader = lv_obj_create(page.root);
    lv_obj_remove_style_all(page.loader);
    lv_obj_remove_flag(page.loader, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(page.loader, 44, 12);
    lv_obj_align(page.loader, LV_ALIGN_BOTTOM_MID, 0, -58);
    for (unsigned i = 0; i < DOT_COUNT; ++i) {
        lv_obj_t *dot = lv_obj_create(page.loader);
        page.dots[i] = dot;
        lv_obj_remove_style_all(dot);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(dot, 12, 12);
        lv_obj_set_pos(dot, i * 16, 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    }

    page.confirm = lv_button_create(page.root);
    lv_obj_remove_style_all(page.confirm);
    lv_obj_remove_flag(page.confirm, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_set_size(page.confirm, LV_SIZE_CONTENT, 41);
    lv_obj_align(page.confirm, LV_ALIGN_BOTTOM_MID, 0, -83);
    lv_obj_set_style_radius(page.confirm, 22, 0);
    lv_obj_set_style_bg_color(page.confirm, lv_color_hex(0xFBBF24), 0);
    lv_obj_set_style_bg_opa(page.confirm, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(page.confirm, 15, 0);
    lv_obj_t *text = lv_label_create(page.confirm);
    lv_obj_set_style_text_color(text, lv_color_black(), 0);
    lv_obj_set_style_text_font(text, &ui_font_zh_20, 0);
    lv_label_set_text_static(text, "确认");
    lv_obj_center(text);
    lv_obj_add_event_cb(page.confirm, confirm_clicked, LV_EVENT_CLICKED, NULL);

    page.timer = lv_timer_create(tick_loader, 180, NULL);
    page.state_timer = lv_timer_create(state_elapsed, PAIRING_TIMEOUT_MS, NULL);
    lv_obj_add_event_cb(page.root, deleted, LV_EVENT_DELETE, NULL);
}

lv_obj_t *ui_net_config_show(void)
{
    if (page.root == NULL) create_page();
    else {
        visible(page.root, true);
    }
    ui_page_input_activate(&page.input, false);
    ui_status_bar_hide();
    render();
    return page.root;
}

void ui_net_config_hide(void)
{
    if (page.root == NULL) return;
    lv_timer_pause(page.timer);
    lv_timer_pause(page.state_timer);
    ui_page_input_deactivate(&page.input);
    visible(page.root, false);
}

void ui_net_config_set_url(const char *url)
{
    size_t size = strlen(url) + 1U;
    if (size <= sizeof(pairing_url)) memcpy(pairing_url, url, size);
}

void ui_net_config_start(void)
{
    UI_APP_PAGE_T current = ui_app_get_page();
    if (current == UI_APP_NET_CONFIG && (state == UI_NET_CONFIG_PAIRING || state == UI_NET_CONFIG_SUCCESS)) return;
    if (current != UI_APP_NET_CONFIG) return_page = current;
    progress = 0U;
    phase = 0U;
    if (current == UI_APP_NET_CONFIG) {
        ui_net_config_set_state(UI_NET_CONFIG_PAIRING);
    } else {
        state = UI_NET_CONFIG_PAIRING;
        ui_app_show_page(UI_APP_NET_CONFIG);
    }
}

bool ui_net_config_waiting(void)
{
    return state == UI_NET_CONFIG_PAIRING || state == UI_NET_CONFIG_FAILED;
}

void ui_net_config_connected(void)
{
    if (ui_net_config_waiting()) ui_net_config_set_state(UI_NET_CONFIG_SUCCESS);
}

void ui_net_config_set_state(UI_NET_CONFIG_STATE_T next)
{
    if ((unsigned)next > UI_NET_CONFIG_TIMEOUT || next == state) return;
    state = next;
    phase = 0U;
    if (page.root != NULL) render();
}

void ui_net_config_set_progress(uint8_t percent)
{
    progress = percent > 100U ? 100U : percent;
    if (page.root != NULL && state == UI_NET_CONFIG_PAIRING) lv_arc_set_value(page.arc, progress);
}

bool ui_net_config_set_version(const char *version)
{
    if (version == NULL) return false;
    if (*version == 'v' || *version == 'V') ++version;
    size_t length = 0;
    bool digit = false;
    for (; version[length] != '\0'; ++length) {
        if (length >= VERSION_CAPACITY - 2) return false;
        char ch = version[length];
        if (ch >= '0' && ch <= '9') digit = true;
        else if (ch == '.' && digit) digit = false;
        else return false;
    }
    if (!digit) return false;
    memcpy(new_version + 1, version, length + 1);
    if (page.root != NULL && state == UI_NET_CONFIG_NEW_VERSION) lv_label_set_text(page.version, new_version);
    return true;
}
