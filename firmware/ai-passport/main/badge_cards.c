// main/badge_cards.c —— 「政治学习卡片」模块实现(设计见头文件)。
#include "badge_cards.h"

#include "badge_power.h"
#include "badge_ui.h"
#include "badge_study_data.h"
#include "badge_theme.h"

#include "bsp_display.h"

#include "esp_log.h"
#include "esp_random.h"
#include "lvgl.h"
#include "nvs.h"
#include <string.h>

static const char *TAG = "badge_cards";

LV_FONT_DECLARE(study_kai16);
LV_FONT_DECLARE(study_kai20);
LV_FONT_DECLARE(study_kai26);
LV_FONT_DECLARE(study_hei16);
LV_FONT_DECLARE(study_hei12);
extern const lv_image_dsc_t badge_emblem;   // assets/images/badge_emblem.c(官方党徽 A8 蒙版)
extern const lv_image_dsc_t badge_star;     // assets/images/badge_star.c(五角星 A8 蒙版)

// 字体表:索引即 study_card_t.font_id / 由组表隐含的标题字体
// id: 0=kai16 1=kai20 2=kai26 3=hei16 4=hei12(页脚小字)
// ⚠ 顺序必须与 make_study_cards.py 的 FONT_NAME 一致。
// 这里**不再有 hei14 兜底档** —— 当前没有任何卡片用到它,留着白占 108KB flash;
// 将来若真有内容在 16px 装不下,生成器会直接报错(而不是悄悄少字),那时再加回来。
static const lv_font_t *const s_fonts[] = {
    &study_kai16, &study_kai20, &study_kai26, &study_hei16, &study_hei12,
};
#define FONT_TITLE (2)          // kai26:所有标题统一用它
#define FOOTER_W   150          // 页脚左侧出处的最大宽度(超出用省略号,防止压到页码)

// 版面常量(必须与 make_study_cards.py 一致,否则断行会与实绘不符)
#define SCR_W        240
#define SCR_H        320
#define CONTENT_X    22
#define CONTENT_W    (SCR_W - 2 * CONTENT_X)
#define FOOTER_RULE  286
#define MAX_LINES    12
#define DECK_MAX     320
#define NVS_NS       "study"
#define NVS_VER      1

// 皮肤:0=朱砂满底 1=品牌红 2=宣纸红条
// (早期还有一个企业内训专用蓝色皮肤 3,已于 2026-10 开源前移除)
typedef struct {
    uint32_t bg, fg, rule, dim;
} skin_t;
static const skin_t SKINS[3] = {
    { 0x9E2B25, 0xF4EDE3, 0xC9A227, 0xDDB49F },   // 朱砂(入党誓词)
    { 0xC8102E, 0xFFF6EC, 0xE8A33D, 0xF2CDB4 },   // 品牌红(诗词/毛选)
    { 0xFAF7F0, 0x1C1C1C, 0xC8102E, 0x7A766E },   // 宣纸(党章/老三篇/实践论)
};
#define EMBLEM_GOLD 0xFDCF30    // 官方党徽金黄色(取自标准制式图案)

static lv_obj_t *s_scr;
static lv_obj_t *s_title;
static lv_obj_t *s_body[MAX_LINES];
static lv_obj_t *s_rule, *s_foot_l, *s_foot_r;
static lv_obj_t *s_emblem, *s_star, *s_bar;      // 图案:党徽 / 五角星 / 宣纸左红条
static lv_obj_t *s_toc, *s_toc_items[16];
static lv_obj_t *s_toc_hi;

static bool s_active;
static bool s_toc_open;
static int  s_deck[DECK_MAX];
static int  s_deck_n;
static int  s_pos;
static int  s_toc_sel;
static int  s_toc_n;      // 目录项数 = 内容组数

// ---- NVS:牌堆与位置 ----

static bool state_load(void)
{
    s_deck_n = 0;      // 由调用方(首次=随机组 / 已存=恢复)填充
    s_pos = 0;
    s_toc_sel = 0;

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
    uint8_t ver = 0;
    size_t len = sizeof(s_deck);
    if (nvs_get_u8(h, "ver", &ver) == ESP_OK && ver == NVS_VER &&
        nvs_get_blob(h, "deck", s_deck, &len) == ESP_OK &&
        len == (size_t)s_deck_n * sizeof(int)) {
        int32_t pos = 0;
        if (nvs_get_i32(h, "pos", &pos) == ESP_OK && pos >= 0 && pos < s_deck_n) s_pos = (int)pos;
        nvs_close(h);
        return true;
    }
    nvs_close(h);
    return false;
    return false;
}

static void state_save(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "ver", NVS_VER);
    nvs_set_blob(h, "deck", s_deck, (size_t)s_deck_n * sizeof(int));
    nvs_set_i32(h, "pos", s_pos);
    nvs_commit(h);
    nvs_close(h);
}

// 跳到某个内容的组:把牌堆重排成"该组在前",便于目录进入后从第 1 条顺序读
static void deck_focus_group(int group)
{
    int n = 0;
    for (int i = 0; i < g_study_card_count && n < DECK_MAX; i++) {
        if (g_study_cards[i].group == (uint8_t)group) s_deck[n++] = i;
    }
    if (n == 0) {
        // 护栏:数据异常(例如某组的卡片被错标成别的组)时,绝不能留下 n=0 ——
        // 翻页里的 % s_deck_n 会直接除零 panic,现场表现就是"按上下键就死"。
        // 这里退回全量牌堆,宁可浏览体验降级,也不能崩。
        ESP_LOGW(TAG, "组 %d 没有卡片(数据异常?),退回全量牌堆", group);
        n = g_study_card_count > DECK_MAX ? DECK_MAX : g_study_card_count;
        for (int i = 0; i < n; i++) s_deck[i] = i;
    }
    s_deck_n = n;
    s_pos = 0;
    // ⚠ 这里**不能**写 NVS:调用方持有 LVGL 锁,而工牌页是先 NVS 后 LVGL,
    //   顺序相反会死锁。持久化交给调用方在锁外做。
}

// ---- 绘制 ----

static void style_line_label(lv_obj_t *l, const lv_font_t *f, uint32_t color, int width)
{
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_letter_space(l, 0, 0);
    lv_obj_set_width(l, width);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
}

static void render_card(void)
{
    if (!s_scr || s_deck_n <= 0) return;
    if (s_pos >= s_deck_n) s_pos = 0;
    const study_card_t *c = &g_study_cards[s_deck[s_pos]];
    const study_group_t *g = &g_study_groups[c->group];
    const skin_t *sk = &SKINS[g->skin];
    const lv_font_t *bf = s_fonts[c->font_id];

    lv_obj_set_style_bg_color(s_scr, lv_color_hex(sk->bg), 0);
    lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);

    // 图案:誓词=党徽(官方金黄) 诗词=五角星 宣纸=左竖条,其余隐藏
    bool is_oath = (c->group == 0);
    bool is_poem = (c->group == 2);   // 诗词卡带页眉星标
    if (is_oath) {
        lv_obj_remove_flag(s_emblem, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_image_recolor(s_emblem, lv_color_hex(EMBLEM_GOLD), 0);
        lv_obj_set_style_image_recolor_opa(s_emblem, LV_OPA_COVER, 0);
    } else {
        lv_obj_add_flag(s_emblem, LV_OBJ_FLAG_HIDDEN);
    }
    if (is_poem) { lv_obj_remove_flag(s_star, LV_OBJ_FLAG_HIDDEN);
                   lv_obj_set_style_image_recolor(s_star, lv_color_hex(sk->rule), 0);
                   lv_obj_set_style_image_recolor_opa(s_star, LV_OPA_COVER, 0); }
    else lv_obj_add_flag(s_star, LV_OBJ_FLAG_HIDDEN);
    if (g->skin == 2) { lv_obj_remove_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
                        lv_obj_set_style_bg_color(s_bar, lv_color_hex(sk->rule), 0); }
    else lv_obj_add_flag(s_bar, LV_OBJ_FLAG_HIDDEN);

    // 标题(位置随皮肤:朱砂卡在党徽下方,宣纸卡在顶部)
    // ⚠ 字号由构建期按"标题必须单行"算好(title_font_id),这里绝不能再折行 ——
    //   标题一折行,第二行就会压在正文第一行上(实拍照片里的重影就是这么来的)。
    int title_y = (g->skin == 0) ? 42 : (g->skin == 1 ? 52 : 24);
    lv_obj_set_style_text_font(s_title, s_fonts[c->title_font_id], 0);
    lv_obj_set_style_text_color(s_title, lv_color_hex(sk->fg), 0);
    lv_label_set_text(s_title, c->title);
    lv_obj_set_width(s_title, CONTENT_W);
    lv_obj_set_style_text_align(s_title, (g->skin == 2) ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_title, CONTENT_X, title_y);

    // 细线:朱砂/品牌红卡在标题下,宣纸卡在标题下同位置
    lv_obj_set_style_line_color(s_rule, lv_color_hex(sk->rule), 0);
    lv_obj_set_pos(s_rule, CONTENT_X, g->body_top - 8);
    lv_obj_set_width(s_rule, CONTENT_W);

    // 正文:逐行绘制 + 两端对齐(字间距由构建期算好)
    int n = c->n_lines > MAX_LINES ? MAX_LINES : c->n_lines;
    int line_h = (int)(lv_font_get_line_height(bf) * 1.06f);
    int top = g->body_top;
    for (int i = 0; i < MAX_LINES; i++) {
        if (i >= n) { lv_obj_add_flag(s_body[i], LV_OBJ_FLAG_HIDDEN); continue; }
        lv_obj_remove_flag(s_body[i], LV_OBJ_FLAG_HIDDEN);
        style_line_label(s_body[i], bf, sk->fg, CONTENT_W);
        lv_obj_set_style_text_letter_space(s_body[i], c->spaces[i], 0);
        // ⚠ 一律左对齐。两端对齐是靠构建期算好的 letter_space 把行**撑满**实现的;
        //   若用 CENTER,字间距 1-2px 的舍入误差会被平均分到左右两边,
        //   看起来就变成"居中 + 两边都参差"(实拍照片里正是这个现象)。
        lv_obj_set_style_text_align(s_body[i], LV_TEXT_ALIGN_LEFT, 0);
        lv_label_set_text(s_body[i], c->lines[i]);
        lv_obj_set_pos(s_body[i], CONTENT_X, top + i * line_h);
    }

    // 页脚:出处 + 进度
    char prog[24];
    snprintf(prog, sizeof(prog), "%d / %d", s_pos + 1, s_deck_n);
    lv_obj_set_style_text_color(s_foot_l, lv_color_hex(sk->dim), 0);
    lv_obj_set_style_text_color(s_foot_r, lv_color_hex(sk->dim), 0);
    lv_obj_set_style_line_color(s_rule, lv_color_hex(sk->rule), 0);
    lv_label_set_text(s_foot_l, s_toc_open ? "" : g->source);
    lv_label_set_text(s_foot_r, s_toc_open ? "" : prog);
    lv_obj_set_pos(s_foot_l, CONTENT_X, FOOTER_RULE + 7);
    // 页码右对齐:先量宽再定位,彻底避免与出处相互遮挡
    lv_obj_update_layout(s_foot_r);
    lv_obj_set_pos(s_foot_r, SCR_W - CONTENT_X - lv_obj_get_width(s_foot_r), FOOTER_RULE + 7);

    lv_obj_set_style_line_color(s_rule, lv_color_hex(sk->rule), 0);
    lv_obj_set_style_line_color(s_bar, lv_color_hex(sk->rule), 0);
}

// ---- 目录 ----

static void toc_show(bool show)
{
    s_toc_open = show;
    if (show) {
        lv_obj_remove_flag(s_toc, LV_OBJ_FLAG_HIDDEN);
        for (int i = 0; i < g_study_group_count && i < 16; i++) {
            bool cur = (i == s_toc_sel);
            lv_obj_set_style_text_color(s_toc_items[i],
                lv_color_hex(cur ? SKINS[0].rule : SKINS[0].fg), 0);
            lv_obj_set_style_text_font(s_toc_items[i],
                cur ? &study_kai20 : &study_hei16, 0);
        }
    } else {
        lv_obj_add_flag(s_toc, LV_OBJ_FLAG_HIDDEN);
    }
}

// ---- 公共 API ----

void badge_cards_start(void)
{
    if (s_scr) return;
    s_scr = lv_obj_create(NULL);
    lv_obj_set_style_pad_all(s_scr, 0, 0);
    lv_obj_set_style_border_width(s_scr, 0, 0);
    lv_obj_set_style_radius(s_scr, 0, 0);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);

    // 图案
    s_emblem = lv_image_create(s_scr);
    lv_image_set_src(s_emblem, &badge_emblem);
    lv_obj_set_pos(s_emblem, (SCR_W - 30) / 2, 8);
    s_star = lv_image_create(s_scr);
    lv_image_set_src(s_star, &badge_star);
    lv_obj_set_pos(s_star, (SCR_W - 22) / 2, 22);
    s_bar = lv_obj_create(s_scr);
    lv_obj_set_size(s_bar, 7, SCR_H);
    lv_obj_set_pos(s_bar, 0, 0);
    lv_obj_set_style_radius(s_bar, 0, 0);
    lv_obj_set_style_border_width(s_bar, 0, 0);
    lv_obj_set_style_pad_all(s_bar, 0, 0);

    s_title = lv_label_create(s_scr);
    lv_obj_set_style_text_letter_space(s_title, 4, 0);   // 与构建期算标题宽度用的值一致
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_MODE_CLIP);   // 永不折行

    for (int i = 0; i < MAX_LINES; i++) {
        s_body[i] = lv_label_create(s_scr);
        lv_label_set_long_mode(s_body[i], LV_LABEL_LONG_MODE_CLIP);
    }

    s_rule = lv_line_create(s_scr);
    static lv_point_precise_t rule_pts[] = { {0, 0}, {CONTENT_W, 0} };
    lv_line_set_points(s_rule, rule_pts, 2);
    lv_obj_set_style_line_width(s_rule, 1, 0);

    s_foot_l = lv_label_create(s_scr);
    s_foot_r = lv_label_create(s_scr);
    // 页脚用 12px 小字:16px 时「《毛泽东选集》第三卷」就 160px 宽,必然压到页码。
    lv_obj_set_style_text_font(s_foot_l, s_fonts[4], 0);
    lv_obj_set_style_text_font(s_foot_r, s_fonts[4], 0);
    lv_obj_set_width(s_foot_l, FOOTER_W);
    lv_obj_set_style_text_align(s_foot_l, LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_long_mode(s_foot_l, LV_LABEL_LONG_MODE_DOTS);   // 兜底:超出打省略号

    // 目录(独立一页,默认隐藏)
    s_toc = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_toc, lv_color_hex(SKINS[0].bg), 0);
    lv_obj_set_style_bg_opa(s_toc, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_toc, 0, 0);
    lv_obj_set_style_radius(s_toc, 0, 0);
    lv_obj_set_style_pad_all(s_toc, 0, 0);
    lv_obj_clear_flag(s_toc, LV_OBJ_FLAG_SCROLLABLE);
    {
        lv_obj_t *t = lv_label_create(s_toc);
        lv_obj_set_style_text_font(t, &study_kai26, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(SKINS[0].fg), 0);
        lv_obj_set_style_text_letter_space(t, 8, 0);
        lv_label_set_text(t, "目录");
        lv_obj_set_pos(t, (SCR_W - 60) / 2, 16);
    }
    // 没有它的话,从目录进过某一组后就再也回不到"随机浏览"了(牌堆被收窄且持久化)。
    // ⚠ 目录里**只有内容组**,没有"全部随机"。
    //   牌堆始终限定在一个组内,这样每个目录条目下的卡片风格(底色/字面/字号档)
    //   必然一致 —— 混排会让同一屏里出现红白两种风格,与设计约定冲突。
    for (int i = 0; i < g_study_group_count && i < 16; i++) {
        s_toc_items[i] = lv_label_create(s_toc);
        lv_label_set_text(s_toc_items[i], g_study_groups[i].name);
        lv_obj_set_pos(s_toc_items[i], 44, 62 + i * 25);
    }
    lv_obj_add_flag(s_toc, LV_OBJ_FLAG_HIDDEN);

    s_toc_n = g_study_group_count;
    if (!state_load()) {
        // 首次运行:随机挑一个内容组开始(组内风格必然统一)
        deck_focus_group((int)(esp_random() % (uint32_t)g_study_group_count));
    }
    ESP_LOGI(TAG, "学习卡片模块就绪: %d 张卡 / %d 组", g_study_card_count, g_study_group_count);
}

bool badge_cards_active(void) { return s_active; }

void badge_cards_toggle(void)
{
    if (!s_scr) return;
    if (!bsp_lvgl_lock(500)) return;
    if (s_active) {
        s_active = false;
        toc_show(false);
        lv_screen_load(badge_ui_screen());
        bsp_lvgl_unlock();
        state_save();              // ⚠ 锁外写 NVS
        badge_power_kick_display();
        return;
    } else {
        s_active = true;
        s_toc_open = false;
        render_card();
        lv_screen_load(s_scr);
    }
    bsp_lvgl_unlock();
    badge_power_kick_display();
}

bool badge_cards_key(bsp_btn_t btn, bsp_btn_ev_t ev)
{
    if (!s_active) return false;
    // ⚠ 拿不到锁时**必须告警**:静默吞键的表现就是"整个模块卡死",极难现场定位。
    if (!bsp_lvgl_lock(200)) {
        ESP_LOGE(TAG, "LVGL 锁超时,按键被丢弃(btn=%d ev=%d)", (int)btn, (int)ev);
        return true;
    }

    if (btn == BSP_BTN_OK && ev == BSP_BTN_DOUBLE) {
        s_toc_sel = 0;
        toc_show(!s_toc_open);
        lv_screen_load(s_toc_open ? s_toc : s_scr);
        bsp_lvgl_unlock();
        return true;
    }
    if (s_toc_open) {
        if (s_deck_n <= 0) {
        // ⚠ 这里**绝不能**写成 deck_focus_group(某个组):上一版写的是 group 0
        //   (=入党誓词,只有 1 张卡),结果牌堆一旦为空,用户按上下键就会"直接跳到入党誓词"。
        //   兜底应该恢复成"能正常翻页"的状态,而不是跳去某个内容。
        ESP_LOGW(TAG, "牌堆为空,重建全量牌堆");
        s_deck_n = g_study_card_count > DECK_MAX ? DECK_MAX : g_study_card_count;
        for (int i = 0; i < s_deck_n; i++) s_deck[i] = i;
        s_pos = 0;
    }
    if (btn == BSP_BTN_UP && ev == BSP_BTN_CLICK) {
            s_toc_sel = (s_toc_sel + s_toc_n - 1) % s_toc_n;
        } else if (btn == BSP_BTN_DOWN && ev == BSP_BTN_CLICK) {
            s_toc_sel = (s_toc_sel + 1) % s_toc_n;
        } else if (btn == BSP_BTN_OK && ev == BSP_BTN_CLICK) {
            deck_focus_group(s_toc_sel);
            toc_show(false);
            lv_screen_load(s_scr);
            render_card();
            bsp_lvgl_unlock();
            state_save();          // ⚠ 必须在锁外:NVS 与 LVGL 锁顺序相反会死锁
            badge_power_kick_display();
            return true;
        } else {
            bsp_lvgl_unlock();
            return true;
        }
        toc_show(true);
        bsp_lvgl_unlock();
        return true;
    }
    if (btn == BSP_BTN_UP && ev == BSP_BTN_CLICK) {
        s_pos = (s_pos + s_deck_n - 1) % s_deck_n;
        render_card();          // 翻页只动内存,NVS 留到退出时再写(省 flash 磨损)
    } else if (btn == BSP_BTN_DOWN && ev == BSP_BTN_CLICK) {
        s_pos = (s_pos + 1) % s_deck_n;
        render_card();
    } else if (btn == BSP_BTN_OK && ev == BSP_BTN_CLICK) {
        // OK 短按**不再绑定任何动作**。
        // 曾经在这里做「跳到入党誓词」的快捷:实机上它与翻页抢按键 —— 上下键被误判成
        // OK 单击时就会突然跳走,体验极差(用户明确要求取消)。要读誓词从目录进即可。
        bsp_lvgl_unlock();
        return false;
    } else {
        bsp_lvgl_unlock();
        return false;   // 其它按键交回默认处理(如短按唤醒屏幕)
    }
    bsp_lvgl_unlock();
    badge_power_kick_display();
    return true;
}
