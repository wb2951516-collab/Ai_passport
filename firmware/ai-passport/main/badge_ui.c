// main/badge_ui.c —— 「登机牌 × 印章」主页面与形象系统。
// 布局/配色见 badge_theme.h 与 specs/badge-ui。
// 形象循环:卡通静态 → 自定义上传(badge_avatar,无上传图时跳过) → 狗狗 9 表情。
// 卡通动画已随泛化迭代移除(3.5MB flash 让位给上传分区)。
#include "badge_ui.h"

#include "badge_assets.h"
#include "badge_avatar.h"
#include "badge_config.h"
#include "badge_net.h"
#include "badge_power.h"
#include "badge_theme.h"
#include "badge_weather_map.h"

#include "bsp_display.h"

#include "esp_timer.h"
#include "lvgl.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

// 形象位置:0=卡通静态 1=自定义上传 2..10=狗狗表情(pos-2)
#define POS_COUNT    (2 + BADGE_DOG_COUNT)

// 空闲提示行文案(长按 OK 进入学习卡片模块)
#define CAPTION_IDLE "扫码名片 · 长按OK学习"

// 右列(姓名/部门/中心)宽度:自适应字号按此估算
#define BADGE_COL_W  108

typedef struct {
    lv_obj_t *avatar_img;
    lv_obj_t *name_label;
    lv_obj_t *dept_label;
    lv_obj_t *center_label;
    lv_obj_t *weather_icon;
    lv_obj_t *weather_label;
    lv_obj_t *time_label;
    lv_obj_t *battery_box;
    lv_obj_t *battery_fill;
    lv_obj_t *battery_label;
    lv_obj_t *qr;
    lv_obj_t *caption;
    lv_obj_t *brand_en;
    lv_obj_t *brand_cn;
    lv_obj_t *seal_brand;
    lv_obj_t *brand_logo;   // 自定义公司 LOGO(有上传图时替代文本印章)
    lv_obj_t *tear;

    lv_timer_t *clock_timer;

    int avatar_pos;
    bool config_dirty;
    bool screen_on;      // 镜像背光状态,熄屏时冻结 1s 重绘
    int64_t ip_until_us; // IP 提示截止时间(0=无)
    int64_t theme_until_us; // 主题名提示截止时间(0=无)
} ui_state_t;

static ui_state_t s_ui;
static lv_obj_t *s_badge_scr;  // 工牌主页面(双应用切换用)

// ---- 形象渲染 ----

static const lv_image_dsc_t *current_dog_image(void)
{
    if (badge_power_state()->low) return badge_dog_image(BADGE_DOG_YAWN);
    int expr = s_ui.avatar_pos - 2;
    if (expr < 0 || expr >= BADGE_DOG_COUNT) expr = g_badge_cfg.dog_expr;
    return badge_dog_image((badge_dog_expr_t)expr);
}

static void render_avatar(void)
{
    switch (s_ui.avatar_pos) {
    case 0:
        lv_image_set_src(s_ui.avatar_img, badge_cartoon_image());
        break;
    case 1: {
        // 自定义上传图;无效(理论上到不了,切档时会跳过)回退卡通。
        const lv_image_dsc_t *custom = badge_avatar_image(BADGE_AVATAR_KIND_IMG);
        lv_image_set_src(s_ui.avatar_img, custom ? custom : badge_cartoon_image());
        break;
    }
    default: {
        const lv_image_dsc_t *img = current_dog_image();
        lv_image_set_src(s_ui.avatar_img, img);
        break;
    }
    }
}

// ---- 状态刷新(1s) ----

static void set_battery_fill(int soc)
{
    if (soc < 0) {
        lv_obj_set_width(s_ui.battery_fill, 0);
        lv_obj_set_style_bg_color(s_ui.battery_fill, lv_color_hex(BADGE_PAL->rule), 0);
        lv_label_set_text(s_ui.battery_label, "--%");
        lv_obj_set_style_text_color(s_ui.battery_label, lv_color_hex(BADGE_PAL->gray), 0);
        return;
    }
    if (soc > 100) soc = 100;
    lv_obj_set_width(s_ui.battery_fill, (soc * 22) / 100);
    bool low = soc <= 20;
    lv_obj_set_style_bg_color(s_ui.battery_fill,
                              lv_color_hex(low ? BADGE_PAL->seal : BADGE_PAL->gold), 0);
    char text[8];
    snprintf(text, sizeof(text), "%d%%", soc);
    lv_label_set_text(s_ui.battery_label, text);
    lv_obj_set_style_text_color(s_ui.battery_label,
                                lv_color_hex(low ? BADGE_PAL->seal : BADGE_PAL->gold), 0);
}

static const lv_font_t *fit_font(const char *text);  // 自适应字号(定义见页面构建)

// 品牌印章竖排字:"祥鹏" → "祥\n鹏";单字/空值按原样或默认处理。
static void build_seal_text(char *dst, size_t cap)
{
    const char *src = g_badge_cfg.seal_text;
    if (!src[0]) src = "祥鹏";
    // 取第一个 UTF-8 字符的字节数(续字节 0b10xxxxxx)
    size_t first = 1;
    while (first < strlen(src) && (((unsigned char)src[first] & 0xC0) == 0x80)) first++;
    if (!src[first]) {          // 单字
        snprintf(dst, cap, "%s", src);
        return;
    }
    snprintf(dst, cap, "%.*s\n%s", (int)first, src, src + first);
}

// 品牌带:有上传 LOGO 时隐藏文本印章、右移双行公司名。
static void apply_brand(void)
{
    const lv_image_dsc_t *logo = badge_avatar_image(BADGE_AVATAR_KIND_LOGO);
    bool has_logo = logo != NULL;
    if (has_logo) {
        lv_image_set_src(s_ui.brand_logo, logo);
        lv_obj_add_flag(s_ui.seal_brand, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_ui.brand_logo, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(s_ui.seal_brand, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_ui.brand_logo, LV_OBJ_FLAG_HIDDEN);
    }
    int x = has_logo ? 68 : 48;
    lv_obj_set_pos(s_ui.brand_en, x, 5);
    lv_obj_set_pos(s_ui.brand_cn, x, 23);

    char seal[16];
    build_seal_text(seal, sizeof(seal));
    lv_label_set_text(s_ui.seal_brand, seal);
    lv_label_set_text(s_ui.brand_en, g_badge_cfg.org_en);
    lv_label_set_text(s_ui.brand_cn, g_badge_cfg.org_cn);
}

static void apply_config_texts(void)
{
    lv_label_set_text(s_ui.name_label, g_badge_cfg.name);
    lv_obj_set_style_text_font(s_ui.name_label, fit_font(g_badge_cfg.name), 0);
    lv_label_set_text(s_ui.dept_label, g_badge_cfg.dept);
    lv_obj_set_style_text_font(s_ui.dept_label, fit_font(g_badge_cfg.dept), 0);
    lv_label_set_text(s_ui.center_label, g_badge_cfg.center);
    lv_obj_set_style_text_font(s_ui.center_label, fit_font(g_badge_cfg.center), 0);
    lv_qrcode_update(s_ui.qr, g_badge_cfg.qr, strlen(g_badge_cfg.qr));
    apply_brand();
}

static void clock_timer_cb(lv_timer_t *timer)
{
    (void)timer;

    s_ui.screen_on = badge_power_screen_on();
    if (!s_ui.screen_on) {
        // 熄屏期间冻结全部 UI 重绘(面板 60Hz 自刷新仍在,但不再每秒刷 SPI);
        // 低电提醒/熄屏判定照常。
        badge_power_tick();
        return;
    }

    // 电量(单写者轮询任务,此处只读)
    set_battery_fill(badge_power_state()->soc);

    // 天气:温度 + 文案(有 code 时配图标);城市第二行小字。
    if (g_badge_net.weather_valid) {
        char line[48];
        const char *text = "";
        badge_weather_icon_t icon = badge_weather_map(g_badge_net.weather_code, &text);
        if (g_badge_net.weather_code == -2) {
            snprintf(line, sizeof(line), "%.0f°", (double)g_badge_net.temperature);
        } else {
            snprintf(line, sizeof(line), "%.0f° %s", (double)g_badge_net.temperature, text);
        }
        lv_label_set_text(s_ui.weather_label, line);
        if (g_badge_net.weather_code >= 0) {
            lv_image_set_src(s_ui.weather_icon, badge_weather_image(icon));
        }
    } else if (!g_badge_net.sta_has_ip) {
        lv_label_set_text(s_ui.weather_label, g_badge_net.ap_active ? "未配网" : "连接中");
    } else {
        lv_label_set_text(s_ui.weather_label, "同步中");
    }

    // 时间:SNTP epoch + 8h 手动换算北京时间。
    time_t now = time(NULL);
    if (now > 1735689600) {  // 2025-01-01:SNTP 已生效
        g_badge_net.time_synced = true;
        now += 8 * 3600;
        struct tm tm_beijing;
        gmtime_r(&now, &tm_beijing);
        char text[8];
        snprintf(text, sizeof(text), "%02d:%02d", tm_beijing.tm_hour, tm_beijing.tm_min);
        lv_label_set_text(s_ui.time_label, text);
    } else {
        lv_label_set_text(s_ui.time_label, "--:--");
    }

    if (s_ui.config_dirty) {
        s_ui.config_dirty = false;
        apply_config_texts();
    }

    // IP/主题提示到期,恢复常规提示行。
    if (s_ui.ip_until_us && esp_timer_get_time() >= s_ui.ip_until_us) {
        s_ui.ip_until_us = 0;
        lv_label_set_text(s_ui.caption, CAPTION_IDLE);
    }
    if (s_ui.theme_until_us && esp_timer_get_time() >= s_ui.theme_until_us) {
        s_ui.theme_until_us = 0;
        if (!s_ui.ip_until_us) lv_label_set_text(s_ui.caption, CAPTION_IDLE);
    }

    // 背光自动熄屏(只动 PWM)。
    badge_power_tick();
    s_ui.screen_on = badge_power_screen_on();
}

// ---- 页面构建 ----

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    return label;
}

// 依字数自适应字号:估算显示宽度(CJK≈1 字号,ASCII≈0.55),列宽内取最大档。
static const lv_font_t *fit_font(const char *text)
{
    double units = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        if ((*p & 0xC0) != 0x80)  // 跳过 UTF-8 续字节,按码点计
            units += (*p < 0x80) ? 0.55 : 1.0;
    }
    if (units * 22 <= BADGE_COL_W) return BADGE_FONT_TITLE;
    if (units * 16 <= BADGE_COL_W) return BADGE_FONT_BODY;
    return BADGE_FONT_SMALL;
}

static lv_obj_t *make_info_label(lv_obj_t *parent, int32_t y)
{
    lv_obj_t *label = make_label(parent, BADGE_FONT_BODY, BADGE_PAL->ink);
    lv_obj_set_pos(label, 126, y);
    lv_obj_set_width(label, BADGE_COL_W);
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    return label;
}

void badge_ui_start(void)
{
    lv_obj_t *scr = lv_screen_active();
    s_badge_scr = scr;
    lv_obj_set_style_bg_color(scr, lv_color_hex(BADGE_PAL->paper), 0);

    // 品牌带(官方组合样式):印章(红底黄字,可换自定义 LOGO 图) + 双行公司名
    lv_obj_t *seal = make_label(scr, BADGE_FONT_BODY, BADGE_PAL->brand_yellow);
    lv_label_set_text(seal, "祥\n鹏");
    lv_obj_set_style_bg_color(seal, lv_color_hex(BADGE_PAL->brand_red), 0);
    lv_obj_set_style_bg_opa(seal, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(seal, 4, 0);
    lv_obj_set_style_pad_ver(seal, 3, 0);
    lv_obj_set_style_text_line_space(seal, 2, 0);
    lv_obj_set_pos(seal, 12, 3);
    s_ui.seal_brand = seal;

    s_ui.brand_logo = lv_image_create(scr);
    lv_obj_set_pos(s_ui.brand_logo, 12, 0);
    lv_obj_add_flag(s_ui.brand_logo, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *brand_en = make_label(scr, BADGE_FONT_BODY, BADGE_PAL->brand_red);
    lv_label_set_text(brand_en, "LuckyAir");
    lv_obj_set_pos(brand_en, 48, 5);
    s_ui.brand_en = brand_en;

    lv_obj_t *brand_cn = make_label(scr, BADGE_FONT_BODY, BADGE_PAL->brand_red);
    lv_label_set_text(brand_cn, "祥鹏航空");
    lv_obj_set_pos(brand_cn, 48, 23);
    s_ui.brand_cn = brand_cn;

    // 形象区
    s_ui.avatar_img = lv_image_create(scr);
    lv_image_set_src(s_ui.avatar_img, badge_dog_image(BADGE_DOG_GENTLE));
    lv_obj_set_pos(s_ui.avatar_img, 12, 50);

    s_ui.name_label = make_info_label(scr, 56);

    s_ui.dept_label = make_info_label(scr, 90);
    lv_obj_set_style_text_color(s_ui.dept_label, lv_color_hex(BADGE_PAL->ink), 0);

    s_ui.center_label = make_info_label(scr, 122);
    lv_obj_set_style_text_color(s_ui.center_label, lv_color_hex(BADGE_PAL->gray), 0);

    // 撕票虚线
    static const lv_point_precise_t tear_pts[] = { {16, 0}, {224, 0} };
    lv_obj_t *tear = lv_line_create(scr);
    lv_line_set_points(tear, tear_pts, 2);
    lv_obj_set_pos(tear, 0, 166);
    lv_obj_set_style_line_color(tear, lv_color_hex(BADGE_PAL->rule), 0);
    lv_obj_set_style_line_width(tear, 2, 0);
    lv_obj_set_style_line_dash_width(tear, 4, 0);
    lv_obj_set_style_line_dash_gap(tear, 4, 0);
    s_ui.tear = tear;

    // 数据行:大号时间 + 天气(图标与天气状况对应)
    s_ui.time_label = make_label(scr, BADGE_FONT_NUM, BADGE_PAL->ink);
    lv_label_set_text(s_ui.time_label, "--:--");
    lv_obj_set_pos(s_ui.time_label, 12, 174);

    s_ui.weather_icon = lv_image_create(scr);
    lv_image_set_src(s_ui.weather_icon, badge_weather_image(0));
    lv_obj_set_pos(s_ui.weather_icon, 146, 176);

    s_ui.weather_label = make_label(scr, BADGE_FONT_BODY, BADGE_PAL->ink);
    lv_obj_set_pos(s_ui.weather_label, 174, 178);
    lv_obj_set_width(s_ui.weather_label, 60);
    lv_label_set_long_mode(s_ui.weather_label, LV_LABEL_LONG_WRAP);

    // 电量:品牌带右上角
    s_ui.battery_box = lv_obj_create(scr);
    lv_obj_remove_style_all(s_ui.battery_box);
    lv_obj_set_size(s_ui.battery_box, 26, 14);
    lv_obj_set_pos(s_ui.battery_box, 166, 15);
    lv_obj_set_style_border_color(s_ui.battery_box, lv_color_hex(BADGE_PAL->ink), 0);
    lv_obj_set_style_border_width(s_ui.battery_box, 2, 0);
    lv_obj_set_style_radius(s_ui.battery_box, 3, 0);

    s_ui.battery_fill = lv_obj_create(s_ui.battery_box);
    lv_obj_remove_style_all(s_ui.battery_fill);
    lv_obj_set_size(s_ui.battery_fill, 0, 10);
    lv_obj_align(s_ui.battery_fill, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_set_style_bg_opa(s_ui.battery_fill, LV_OPA_COVER, 0);

    s_ui.battery_label = make_label(scr, BADGE_FONT_BODY, BADGE_PAL->gold);
    lv_label_set_text(s_ui.battery_label, "--%");
    lv_obj_set_pos(s_ui.battery_label, 196, 12);

    // 二维码 + 提示(LVGL9 qrcode API:set_size / set_dark_color / set_light_color)
    s_ui.qr = lv_qrcode_create(scr);
    lv_qrcode_set_size(s_ui.qr, BADGE_QR_SIZE);
    lv_qrcode_set_dark_color(s_ui.qr, lv_color_hex(BADGE_PAL->ink));
    lv_qrcode_set_light_color(s_ui.qr, lv_color_hex(BADGE_PAL->paper));
    lv_obj_set_pos(s_ui.qr, 72, 204);

    s_ui.caption = make_label(scr, BADGE_FONT_BODY, BADGE_PAL->gray);
    lv_label_set_text(s_ui.caption, CAPTION_IDLE);
    lv_obj_align(s_ui.caption, LV_ALIGN_BOTTOM_MID, 0, -2);

    apply_config_texts();

    // 形象位置恢复:0=卡通 1=自定义(无上传图回退卡通) 2..10=狗狗表情(主题已在 main 初始化)。
    switch (g_badge_cfg.avatar_mode) {
    case BADGE_AVATAR_CARTOON: s_ui.avatar_pos = 0; break;
    case BADGE_AVATAR_CUSTOM:
        s_ui.avatar_pos = badge_avatar_valid(BADGE_AVATAR_KIND_IMG) ? 1 : 0;
        break;
    default:                   s_ui.avatar_pos = 2 + (g_badge_cfg.dog_expr % BADGE_DOG_COUNT); break;
    }
    render_avatar();
    set_battery_fill(badge_power_state()->soc);

    s_ui.clock_timer = lv_timer_create(clock_timer_cb, 1000, NULL);
}

// ---- 公共 API ----

void badge_ui_avatar_step(int dir)
{
    if (dir >= 0) dir = 1; else dir = -1;
    int pos = s_ui.avatar_pos;
    for (int i = 0; i < POS_COUNT; i++) {
        pos = (pos + dir + POS_COUNT) % POS_COUNT;
        if (pos != 1 || badge_avatar_valid(BADGE_AVATAR_KIND_IMG)) break;  // 跳过空自定义档
    }
    s_ui.avatar_pos = pos;
    g_badge_cfg.avatar_mode = pos == 0 ? BADGE_AVATAR_CARTOON
                            : pos == 1 ? BADGE_AVATAR_CUSTOM
                            : BADGE_AVATAR_DOG;
    if (pos >= 2) {
        g_badge_cfg.dog_expr = (uint8_t)(pos - 2);
    }
    badge_config_save();  // 形象选择持久化,重启恢复
    badge_ui_refresh_avatar();
}

void badge_ui_refresh_avatar(void)
{
    if (!s_badge_scr) return;
    if (!bsp_lvgl_lock(300)) return;
    render_avatar();
    apply_brand();   // LOGO 上传/生效同路径刷新
    bsp_lvgl_unlock();
}

lv_obj_t *badge_ui_screen(void) { return s_badge_scr; }

void badge_ui_show(void)
{
    if (s_badge_scr) lv_screen_load(s_badge_scr);
}

void badge_ui_apply_theme(void)
{
    if (!s_badge_scr) return;
    if (!bsp_lvgl_lock(300)) return;
    lv_obj_set_style_bg_color(s_badge_scr, lv_color_hex(BADGE_PAL->paper), 0);
    lv_obj_set_style_text_color(s_ui.seal_brand, lv_color_hex(BADGE_PAL->brand_yellow), 0);
    lv_obj_set_style_bg_color(s_ui.seal_brand, lv_color_hex(BADGE_PAL->brand_red), 0);
    lv_obj_set_style_text_color(s_ui.brand_en, lv_color_hex(BADGE_PAL->brand_red), 0);
    lv_obj_set_style_text_color(s_ui.brand_cn, lv_color_hex(BADGE_PAL->brand_red), 0);
    lv_obj_set_style_line_color(s_ui.tear, lv_color_hex(BADGE_PAL->rule), 0);
    lv_obj_set_style_text_color(s_ui.name_label, lv_color_hex(BADGE_PAL->ink), 0);
    lv_obj_set_style_text_color(s_ui.dept_label, lv_color_hex(BADGE_PAL->ink), 0);
    lv_obj_set_style_text_color(s_ui.center_label, lv_color_hex(BADGE_PAL->gray), 0);
    lv_obj_set_style_text_color(s_ui.weather_label, lv_color_hex(BADGE_PAL->ink), 0);
    lv_obj_set_style_text_color(s_ui.time_label, lv_color_hex(BADGE_PAL->ink), 0);
    lv_obj_set_style_border_color(s_ui.battery_box, lv_color_hex(BADGE_PAL->ink), 0);
    lv_obj_set_style_text_color(s_ui.caption, lv_color_hex(BADGE_PAL->gray), 0);
    lv_qrcode_set_dark_color(s_ui.qr, lv_color_hex(BADGE_PAL->ink));
    lv_qrcode_set_light_color(s_ui.qr, lv_color_hex(BADGE_PAL->paper));
    lv_qrcode_update(s_ui.qr, g_badge_cfg.qr, strlen(g_badge_cfg.qr));
    // 天气图标随主题立即重取(不等下一次天气刷新)
    {
        const char *text = "";
        badge_weather_icon_t icon = badge_weather_map(g_badge_net.weather_code, &text);
        lv_image_set_src(s_ui.weather_icon, badge_weather_image(icon));
    }
    set_battery_fill(badge_power_state()->soc);
    render_avatar();
    lv_label_set_text_fmt(s_ui.caption, "主题:%s", BADGE_THEME_NAMES[badge_theme_index()]);
    s_ui.theme_until_us = esp_timer_get_time() + 2LL * 1000000;
    bsp_lvgl_unlock();
}

void badge_ui_notify_config_changed(void)
{
    s_ui.config_dirty = true;
}

// doze 进入/退出(badge_power 调用,任意任务上下文):
// 暂停 1s 时钟定时器,LVGL 与 CPU 才有机会真正休息。
void badge_ui_pause(void)
{
    if (!s_ui.clock_timer) return;
    if (!bsp_lvgl_lock(500)) return;
    lv_timer_pause(s_ui.clock_timer);
    bsp_lvgl_unlock();
}

void badge_ui_resume(void)
{
    if (!s_ui.clock_timer) return;
    if (!bsp_lvgl_lock(500)) return;
    lv_timer_resume(s_ui.clock_timer);
    bsp_lvgl_unlock();
}

void badge_ui_show_caption(const char *text)
{
    if (!bsp_lvgl_lock(300)) return;
    lv_label_set_text(s_ui.caption, text);
    s_ui.ip_until_us = esp_timer_get_time() + 30LL * 1000000;
    bsp_lvgl_unlock();
}

void badge_ui_show_ip(const char *ip)
{
    char buf[48];
    snprintf(buf, sizeof(buf), "已连接  %s", ip);
    badge_ui_show_caption(buf);
}
