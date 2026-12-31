// main/badge_ui.h —— 登机牌主页面(单页应用)。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

// 创建主页面。必须在 LVGL 初始化后、持 bsp_lvgl_lock() 的上下文调用一次。
void badge_ui_start(void);

// 切回工牌主页面(双应用模式;页面保持存活)。
void badge_ui_show(void);

// 工牌主页面对象(供学习卡片模块退出时切回)。
lv_obj_t *badge_ui_screen(void);

// 形象切换(dir=+1/-1):位置循环 [卡通, 自定义(无上传图跳过), 狗0..狗8]。任意上下文可调。
void badge_ui_avatar_step(int dir);

// 上传图生效/失效后的即时重绘(形象 + 品牌位;任意上下文可调,内部持 LVGL 锁)。
void badge_ui_refresh_avatar(void);

// doze 省电:暂停/恢复 1s 时钟定时器(badge_power 调用;任意任务上下文)。
void badge_ui_pause(void);
void badge_ui_resume(void);

// 网页保存配置后的 UI 刷新(内部转投 LVGL 定时器,任意上下文可调)。
void badge_ui_notify_config_changed(void);

// 在提示行显示任意文本约 30 秒,随后恢复常规提示(任意上下文可调)。
// 用于热点名/操作回执等非 IP 场景;badge_ui_show_ip 是它的特例。
void badge_ui_show_caption(const char *text);

// 配网成功后在提示行显示 IP 约 30 秒,随后恢复常规提示(任意上下文可调)。
void badge_ui_show_ip(const char *ip);

// 主题切换后的实时重着色(重刷颜色/图片/二维码;须页面已构建)。
void badge_ui_apply_theme(void);
