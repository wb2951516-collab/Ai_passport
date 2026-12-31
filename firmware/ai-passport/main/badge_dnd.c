// main/badge_dnd.c —— 「会议勿扰屏」:全屏大字状态 + 当前时间。
#include "badge_dnd.h"

#include "badge_power.h"
#include "badge_theme.h"
#include "badge_ui.h"

#include "bsp_display.h"

#include "esp_log.h"
#include "lvgl.h"
#include <stdio.h>
#include <time.h>

static const char *TAG = "badge_dnd";

LV_FONT_DECLARE(dnd_font_64);   // 勿扰状态专用大字(仅预设 7 字,64px)

static const char *const s_presets[] = { "会议中", "专注中", "暂离" };
#define PRESET_COUNT 3

static lv_obj_t *s_scr;
static lv_obj_t *s_status;     // 大字状态
static lv_obj_t *s_time;       // 当前时间
static lv_obj_t *s_hint;       // 底部操作提示
static lv_timer_t *s_timer;
static bool s_active;
static int s_preset;

static void apply_colors(void)
{
    lv_obj_set_style_bg_color(s_scr, lv_color_hex(BADGE_PAL->paper), 0);
    lv_obj_set_style_text_color(s_status, lv_color_hex(BADGE_PAL->brand_red), 0);
    lv_obj_set_style_text_color(s_time, lv_color_hex(BADGE_PAL->ink), 0);
    lv_obj_set_style_text_color(s_hint, lv_color_hex(BADGE_PAL->gray), 0);
}

static void timer_cb(lv_timer_t *timer)
{
    (void)timer;
    time_t now = time(NULL);
    if (now > 1735689600) {
        now += 8 * 3600;
        struct tm tm_bj;
        gmtime_r(&now, &tm_bj);
        char text[8];
        snprintf(text, sizeof(text), "%02d:%02d", tm_bj.tm_hour, tm_bj.tm_min);
        lv_label_set_text(s_time, text);
    } else {
        lv_label_set_text(s_time, "--:--");
    }
    apply_colors();   // 主题可能在页面停留期间被面板切换
}

void badge_dnd_start(void)
{
    if (s_scr) return;
    s_scr = lv_obj_create(NULL);
    lv_obj_set_style_pad_all(s_scr, 0, 0);
    lv_obj_set_style_border_width(s_scr, 0, 0);
    lv_obj_set_style_radius(s_scr, 0, 0);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);

    // 大字状态:64px 占满屏宽,放视线上方(工位对面一抬眼就看到)。
    s_status = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_status, &dnd_font_64, 0);
    lv_obj_set_style_text_letter_space(s_status, 6, 0);
    lv_obj_set_width(s_status, 240);
    lv_obj_set_style_text_align(s_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_status, 0, 64);

    s_time = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_time, &app_font_num_28, 0);
    lv_obj_set_width(s_time, 240);
    lv_obj_set_style_text_align(s_time, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_time, 0, 176);

    s_hint = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_hint, &app_font_14, 0);
    lv_label_set_text(s_hint, "UP/DO切状态 · OK长按返回");
    lv_obj_align(s_hint, LV_ALIGN_BOTTOM_MID, 0, -8);

    s_timer = lv_timer_create(timer_cb, 1000, NULL);
    lv_timer_pause(s_timer);
}

void badge_dnd_enter(void)
{
    if (!s_scr) return;
    if (!bsp_lvgl_lock(500)) {
        ESP_LOGE(TAG, "LVGL 锁超时,进入勿扰屏失败");
        return;
    }
    s_active = true;
    lv_label_set_text(s_status, s_presets[s_preset]);
    apply_colors();
    timer_cb(NULL);            // 立即出时间,不等 1s
    lv_screen_load(s_scr);
    lv_timer_resume(s_timer);
    bsp_lvgl_unlock();
    badge_power_hold_awake(true);   // 状态牌不能自己熄屏
    ESP_LOGI(TAG, "勿扰屏: %s", s_presets[s_preset]);
}

void badge_dnd_exit(void)
{
    if (!s_active) return;
    if (!bsp_lvgl_lock(500)) return;
    s_active = false;
    lv_timer_pause(s_timer);
    lv_screen_load(badge_ui_screen());
    bsp_lvgl_unlock();
    badge_power_hold_awake(false);
}

bool badge_dnd_active(void) { return s_active; }

bool badge_dnd_key(bsp_btn_t btn, bsp_btn_ev_t ev)
{
    if (btn != BSP_BTN_UP && btn != BSP_BTN_DOWN) return false;
    if (ev != BSP_BTN_CLICK) return false;
    if (!bsp_lvgl_lock(200)) {
        ESP_LOGE(TAG, "LVGL 锁超时,按键被丢弃");
        return true;
    }
    s_preset = (s_preset + (btn == BSP_BTN_UP ? 1 : PRESET_COUNT - 1)) % PRESET_COUNT;
    lv_label_set_text(s_status, s_presets[s_preset]);
    bsp_lvgl_unlock();
    return true;
}
