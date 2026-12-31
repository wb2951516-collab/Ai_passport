// main/badge_pages.c —— 功能页调度器(设计见头文件)。
// UP 长按循环:cycle 时先退出当前页再进入下一页;OK 长按退出回主页。
#include "badge_pages.h"

#include "badge_days.h"
#include "badge_dnd.h"
#include "badge_pomo.h"
#include "badge_ui.h"

#include "bsp_display.h"

void badge_pages_init(void)
{
    badge_dnd_start();
    badge_pomo_start();
    badge_days_start();
}

bool badge_pages_active(void)
{
    return badge_dnd_active() || badge_pomo_active() || badge_days_active();
}

static void exit_active(void)
{
    if (badge_dnd_active()) badge_dnd_exit();
    else if (badge_pomo_active()) badge_pomo_exit();
    else if (badge_days_active()) badge_days_exit();
}

void badge_pages_cycle(void)
{
    if (badge_dnd_active()) {
        badge_dnd_exit();
        badge_pomo_enter();
    } else if (badge_pomo_active()) {
        badge_pomo_exit();
        badge_days_enter();
    } else if (badge_days_active()) {
        badge_days_exit();          // 回工牌主页
    } else {
        badge_dnd_enter();
    }
}

bool badge_pages_key(bsp_btn_t btn, bsp_btn_ev_t ev)
{
    if (!badge_pages_active()) return false;

    // OK 长按 = 退出当前功能页,回工牌主页。
    if (btn == BSP_BTN_OK && ev == BSP_BTN_LONG) {
        exit_active();
        return true;
    }
    if (badge_dnd_active()) return badge_dnd_key(btn, ev);
    if (badge_pomo_active()) return badge_pomo_key(btn, ev);
    if (badge_days_active()) return badge_days_key(btn, ev);
    return false;
}
