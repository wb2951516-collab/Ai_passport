// main/badge_theme.c —— 四套高级配色主题(纸面 × 印章逻辑的延伸)。
// 切换 = 写 NVS + 实时重着色两个页面(图像资产按主题烘焙,经 badge_tables 切换)。
#include "badge_theme.h"

#include "badge_config.h"
#include "badge_ui.h"

static const badge_palette_t s_palettes[] = {
    // paper    ink      gray     rule     brand_red brand_yellow seal     gold
    { 0xFAF7F0, 0x1C1C1C, 0x55524C, 0xB8B4AA, 0xCE3B2B, 0xF3E750, 0xC8102E, 0xE8A33D }, // 纸白祥鹏
    { 0xEDF1F3, 0x1F2D36, 0x5C6B74, 0xC2CDCD, 0x23698C, 0xC9A227, 0xB03A2E, 0x3E7D9B }, // 青瓷雾蓝
    { 0xF3EDE3, 0x2B241A, 0x6B5F4E, 0xD3C8B4, 0x9C4A21, 0xD9A441, 0xB03A2E, 0xB98A2F }, // 燕麦赭石
    { 0x17191E, 0xE8E4D8, 0x97928A, 0x34373E, 0xE2574A, 0xF0C75E, 0xE0432F, 0xD9A441 }, // 墨玉玄夜
};

const char *const BADGE_THEME_NAMES[] = {
    "纸白祥鹏", "青瓷雾蓝", "燕麦赭石", "墨玉玄夜",
};

#define BADGE_PALETTE_COUNT (sizeof(s_palettes) / sizeof(s_palettes[0]))

static uint8_t s_theme_idx;

const badge_palette_t *badge_theme_pal(void)
{
    return &s_palettes[s_theme_idx];
}

uint8_t badge_theme_index(void)
{
    return s_theme_idx;
}

void badge_theme_init(uint8_t idx)
{
    if (idx >= BADGE_PALETTE_COUNT) idx = 0;
    s_theme_idx = idx;
}

void badge_theme_set(uint8_t idx)
{
    if (idx >= BADGE_PALETTE_COUNT) idx = 0;
    s_theme_idx = idx;
    g_badge_cfg.theme = idx;
    badge_config_save();
    badge_ui_apply_theme();
}

void badge_theme_next(void)
{
    badge_theme_set((uint8_t)((s_theme_idx + 1) % BADGE_PALETTE_COUNT));
}
