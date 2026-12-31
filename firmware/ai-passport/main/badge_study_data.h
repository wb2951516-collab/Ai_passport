// main/badge_study_data.h —— 「政治学习卡片」数据表(构建期生成)。
#pragma once

#include <stdint.h>

// 皮肤:决定底色/字色/图案
typedef enum {
    STUDY_SKIN_CINNABAR = 0,   // 朱砂满底(入党誓词)
    STUDY_SKIN_BRAND    = 1,   // 品牌红(毛泽东诗词 / 毛选金句)
    STUDY_SKIN_PAPER    = 2,   // 宣纸红条(党章 / 老三篇 / 实践论)
} study_skin_t;

// 一张卡:已按行断好(构建期排版),固件只负责逐行绘制 + 两端对齐
typedef struct {
    const char *const *lines;   // 各行文本(UTF-8,不含换行符)
    const int8_t *spaces;       // 各行的字间距(两端对齐;构建期算好,末行为 0)
    uint8_t n_lines;
    uint8_t group;              // 组索引(决定皮肤)
    uint8_t font_id;            // 0=kai16 1=kai20 2=kai26 3=hei16(固件侧 study_fonts[])
    uint8_t title_font_id;      // 标题字号(构建期选定,保证标题永不折行)
    const char *title;          // 卡片标题(诗词用篇名,其余用组名)
} study_card_t;

// 一个内容组:目录里的一项
typedef struct {
    const char *name;
    uint8_t skin;               // study_skin_t
    const char *source;         // 页脚出处
    uint8_t body_top;           // 正文区顶部 y(构建期排版时使用的同值)
} study_group_t;

extern const study_card_t g_study_cards[];
extern const int g_study_card_count;
extern const study_group_t g_study_groups[];
extern const int g_study_group_count;
