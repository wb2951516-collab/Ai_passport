// main/badge_pomo.c —— 番茄钟:25/5 大数字倒计时 + 当日完成数(NVS)。
#include "badge_pomo.h"

#include "badge_power.h"
#include "badge_theme.h"
#include "badge_ui.h"

#include "bsp_display.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "nvs.h"
#include <stdio.h>
#include <time.h>

static const char *TAG = "badge_pomo";

extern const lv_image_dsc_t badge_tomato;   // assets/images/badge_tomato.c(扁平番茄贴图)

#define NVS_NS          "pomo"
#define FOCUS_DEFAULT   25
#define FOCUS_STEP      5
#define FOCUS_MIN       5
#define FOCUS_MAX       60
#define BREAK_MIN       5

typedef enum {
    PHASE_IDLE = 0,   // 未开始
    PHASE_FOCUS,      // 专注倒计时
    PHASE_BREAK,      // 休息倒计时
} phase_t;

static lv_obj_t *s_scr;
static lv_obj_t *s_tomato;    // 番茄贴图(页面招牌;专注中轻微放大,休息中变暗)
static lv_obj_t *s_mode;      // 阶段行:专注/休息/暂停 + 时长
static lv_obj_t *s_clock;     // 大数字 MM:SS
static lv_obj_t *s_today;     // 今日完成 N 个
static lv_timer_t *s_timer;

static phase_t s_phase;
static bool s_running;
static int s_focus_min = FOCUS_DEFAULT;
static int s_remaining_s;
static int s_today_count;
static int64_t s_flash_until_us;   // 阶段切换闪屏截止
static bool s_active;

// ---- 当日完成数(北京时间换日) ----

static uint32_t beijing_day(void)
{
    return (uint32_t)((time(NULL) + 8 * 3600) / 86400);
}

static void count_load(void)
{
    nvs_handle_t h;
    s_today_count = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    uint32_t day = 0;
    uint8_t cnt = 0;
    if (nvs_get_u32(h, "day", &day) == ESP_OK && day == beijing_day()) {
        if (nvs_get_u8(h, "cnt", &cnt) == ESP_OK) s_today_count = cnt;
    }
    nvs_close(h);
}

static void count_save(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u32(h, "day", beijing_day());
    nvs_set_u8(h, "cnt", (uint8_t)s_today_count);
    nvs_commit(h);
    nvs_close(h);
}

// ---- 绘制 ----

static void apply_colors(bool flash)
{
    uint32_t paper = flash ? BADGE_PAL->ink : BADGE_PAL->paper;
    uint32_t ink = flash ? BADGE_PAL->paper : BADGE_PAL->ink;
    lv_obj_set_style_bg_color(s_scr, lv_color_hex(paper), 0);
    lv_obj_set_style_text_color(s_mode, lv_color_hex(flash ? BADGE_PAL->paper : BADGE_PAL->gray), 0);
    lv_obj_set_style_text_color(s_clock, lv_color_hex(ink), 0);
    lv_obj_set_style_text_color(s_today, lv_color_hex(BADGE_PAL->brand_red), 0);
}

// 番茄状态:专注=饱满(+10%),休息=染绿,暂停/空闲=半透明。
static void tomato_state(void)
{
    lv_obj_set_style_image_recolor_opa(s_tomato, LV_OPA_TRANSP, 0);
    lv_obj_set_style_image_opa(s_tomato, LV_OPA_COVER, 0);
    lv_image_set_scale(s_tomato, 256);
    if (s_phase == PHASE_FOCUS && s_running) {
        lv_image_set_scale(s_tomato, 282);
    } else if (s_phase == PHASE_BREAK) {
        lv_obj_set_style_image_recolor(s_tomato, lv_color_hex(BADGE_PAL->rule), 0);
        lv_obj_set_style_image_recolor_opa(s_tomato, LV_OPA_60, 0);
    } else if (!s_running && s_phase != PHASE_IDLE) {
        lv_obj_set_style_image_opa(s_tomato, LV_OPA_50, 0);
    }
}

static void render(void)
{
    char text[48];
    const char *state = s_phase == PHASE_FOCUS ? "专注中"
                      : s_phase == PHASE_BREAK ? "休息中"
                      : "番茄钟";
    if (!s_running && s_phase != PHASE_IDLE) {
        snprintf(text, sizeof(text), "%s · 已暂停", state);
    } else if (s_phase == PHASE_IDLE) {
        snprintf(text, sizeof(text), "番茄钟 %d 分钟", s_focus_min);
    } else {
        snprintf(text, sizeof(text), "%s", state);
    }
    lv_label_set_text(s_mode, text);

    if (s_phase == PHASE_IDLE) {
        snprintf(text, sizeof(text), "%02d:00", s_focus_min);
    } else {
        snprintf(text, sizeof(text), "%02d:%02d", s_remaining_s / 60, s_remaining_s % 60);
    }
    lv_label_set_text(s_clock, text);

    snprintf(text, sizeof(text), "今日完成 %d 个", s_today_count);
    lv_label_set_text(s_today, text);

    tomato_state();
}

static void timer_cb(lv_timer_t *timer)
{
    (void)timer;
    bool flash = esp_timer_get_time() < s_flash_until_us;
    apply_colors(flash);

    if (!s_running) return;
    if (--s_remaining_s > 0) {
        render();
        return;
    }
    if (s_phase == PHASE_FOCUS) {
        s_today_count++;
        count_save();          // NVS 写在 LVGL 定时器上下文:nvs 非线程安全但单写者
        s_phase = PHASE_BREAK;
        s_remaining_s = BREAK_MIN * 60;
        ESP_LOGI(TAG, "专注完成,进入休息;今日 %d 个", s_today_count);
    } else {
        s_phase = PHASE_IDLE;
        s_running = false;
        ESP_LOGI(TAG, "休息结束");
    }
    s_flash_until_us = esp_timer_get_time() + 1000000;  // 闪屏 1s 提示
    render();
}

void badge_pomo_start(void)
{
    if (s_scr) return;
    s_scr = lv_obj_create(NULL);
    lv_obj_set_style_pad_all(s_scr, 0, 0);
    lv_obj_set_style_border_width(s_scr, 0, 0);
    lv_obj_set_style_radius(s_scr, 0, 0);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);

    // 招牌番茄:页面顶部居中,专注/休息/暂停各有状态。
    s_tomato = lv_image_create(s_scr);
    lv_image_set_src(s_tomato, &badge_tomato);
    lv_obj_set_pos(s_tomato, (240 - 80) / 2, 16);

    s_mode = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_mode, &app_font_22, 0);
    lv_obj_set_style_text_align(s_mode, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(s_mode, 240);
    lv_obj_set_pos(s_mode, 0, 102);

    s_clock = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_clock, &app_font_num_28, 0);
    lv_obj_set_width(s_clock, 240);
    lv_obj_set_style_text_align(s_clock, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_clock, 0, 142);

    s_today = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_today, &app_font_16, 0);
    lv_obj_set_width(s_today, 240);
    lv_obj_set_style_text_align(s_today, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_today, 0, 192);

    lv_obj_t *hint = lv_label_create(s_scr);
    lv_obj_set_style_text_font(hint, &app_font_14, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(BADGE_PAL->gray), 0);
    lv_label_set_text(hint, "OK开始/暂停 · UP/DO调时长");
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -8);

    s_timer = lv_timer_create(timer_cb, 1000, NULL);
    lv_timer_pause(s_timer);
    count_load();
}

void badge_pomo_enter(void)
{
    if (!s_scr) return;
    if (!bsp_lvgl_lock(500)) {
        ESP_LOGE(TAG, "LVGL 锁超时,进入番茄钟失败");
        return;
    }
    s_active = true;
    count_load();              // 重进页面刷新当日数
    apply_colors(false);
    render();
    lv_screen_load(s_scr);
    lv_timer_resume(s_timer);
    bsp_lvgl_unlock();
    badge_power_hold_awake(true);   // 计时页保持常亮
}

void badge_pomo_exit(void)
{
    if (!s_active) return;
    if (!bsp_lvgl_lock(500)) return;
    s_active = false;
    lv_timer_pause(s_timer);
    lv_screen_load(badge_ui_screen());
    bsp_lvgl_unlock();
    badge_power_hold_awake(false);
    // 计时继续在后台走?不:退出即暂停,回来按 OK 继续 —— 语义最直白。
    s_running = false;
}

bool badge_pomo_active(void) { return s_active; }

bool badge_pomo_key(bsp_btn_t btn, bsp_btn_ev_t ev)
{
    if (ev != BSP_BTN_CLICK) return false;
    if (!bsp_lvgl_lock(200)) {
        ESP_LOGE(TAG, "LVGL 锁超时,按键被丢弃");
        return true;
    }
    if (btn == BSP_BTN_OK) {
        if (s_phase == PHASE_IDLE) {
            s_phase = PHASE_FOCUS;
            s_remaining_s = s_focus_min * 60;
            s_running = true;
        } else {
            s_running = !s_running;
        }
    } else if (btn == BSP_BTN_UP || btn == BSP_BTN_DOWN) {
        if (s_phase == PHASE_IDLE || !s_running) {
            int dir = btn == BSP_BTN_UP ? 1 : -1;
            s_focus_min += dir * FOCUS_STEP;
            if (s_focus_min < FOCUS_MIN) s_focus_min = FOCUS_MIN;
            if (s_focus_min > FOCUS_MAX) s_focus_min = FOCUS_MAX;
            if (s_phase == PHASE_IDLE) s_remaining_s = s_focus_min * 60;
        }
    } else {
        bsp_lvgl_unlock();
        return false;
    }
    render();
    bsp_lvgl_unlock();
    return true;
}

int badge_pomo_today_count(void)
{
    return s_today_count;
}
