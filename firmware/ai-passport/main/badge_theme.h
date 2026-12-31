// main/badge_theme.h —— 登机牌 × 印章 主题系统:调色板、字体与版式常量。
// 主题可通过设备按键(UP 双击)或配置面板切换,实时生效;图片资产按主题烘焙底色。
#pragma once

#include <stdint.h>

#include "lvgl.h"

// ---- 调色板(与 tools/assets/common.py THEMES 一一对应) ----
typedef struct {
    uint32_t paper;        // 底色
    uint32_t ink;          // 主文字
    uint32_t gray;         // 次级文字
    uint32_t rule;         // 分隔线
    uint32_t brand_red;    // 品牌主色(印章底/品牌字/REC)
    uint32_t brand_yellow; // 品牌辅色(印章字)
    uint32_t seal;         // 警示红(REC 之外仅低电量)
    uint32_t gold;         // 数据点缀(电量等)
} badge_palette_t;

// 主题名(配置面板/屏幕提示用;字符在字体子集内)
extern const char *const BADGE_THEME_NAMES[];

// 当前主题调色板(主题切换后立即更新)
const badge_palette_t *badge_theme_pal(void);
uint8_t badge_theme_index(void);
void badge_theme_init(uint8_t idx);  // 仅设定当前主题(启动路径,不保存不重绘)
void badge_theme_set(uint8_t idx);   // 持久化 + 实时应用到两个页面
void badge_theme_next(void);         // 循环下一个(按键入口)

#define BADGE_PAL (badge_theme_pal())

// ---- 版式(240x320 竖屏) ----
#define BADGE_BAND_H         44     // 品牌带高
#define BADGE_SEAL_SIZE      22     // 祥鹏印章宽(竖排双字)
#define BADGE_AVATAR_SIZE    110    // 圆形头像直径(与生成资产一致)
#define BADGE_ANIM_SIZE      96     // 动画帧尺寸
#define BADGE_QR_SIZE        96     // 二维码边长

// ---- 字体(思源黑体子集,tools/assets/make_fonts.py 生成) ----
LV_FONT_DECLARE(app_font_14);
LV_FONT_DECLARE(app_font_16);
LV_FONT_DECLARE(app_font_22);
LV_FONT_DECLARE(app_font_num_28);

#define BADGE_FONT_SMALL  (&app_font_14)
#define BADGE_FONT_BODY   (&app_font_16)
#define BADGE_FONT_TITLE  (&app_font_22)
#define BADGE_FONT_NUM    (&app_font_num_28)
