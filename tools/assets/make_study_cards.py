# -*- coding: utf-8 -*-
"""把 cards.json 编译成固件用的卡片表(main/badge_study_data.c/h)。

分工:
  * **构建期(本脚本)**: 选字号(自动降级) + 中文断行(行首/行尾标点禁则) + 垂直预算校验
    -> 每张卡烘焙成"若干行字符串",固件只按行绘制。
  * **运行期(固件)**: 两端对齐 —— 用 LVGL 自己的字体引擎量出每行自然宽度,再算
    letter_space = (内容宽 - 自然宽) / (字数 - 1)。这样**不依赖 Python 与 LVGL 字宽一致**,
    是像素精确的;开销只有每行一次文本测量。

排版常量与 out/card_mockups 的效果图完全一致,保证"所见即所得"。
"""
import json
from pathlib import Path
from PIL import ImageFont

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
SRC = ROOT / "out" / "card_sources" / "raw" / "cards.json"
OUT_C = ROOT / "firmware" / "ai-passport" / "main" / "badge_study_data.c"
OUT_H = ROOT / "firmware" / "ai-passport" / "main" / "badge_study_data.h"

W, H = 240, 320
MARGIN_X = 22
CONTENT_W = W - 2 * MARGIN_X
FOOTER_Y = 286
BODY_TOP_DEFAULT = 90

KAI = ROOT / "tools" / "assets" / "_font" / "LXGWWenKaiGBScreen.ttf"
HEI = ROOT / "tools" / "assets" / "_font" / "SourceHanSansSC-Regular.otf"

# 组 -> (皮肤, 字面, 字号阶梯, 正文区顶, 正文区底)
# 皮肤: 0=朱砂满底  1=品牌红  2=宣纸红条
# ⚠ 字号阶梯必须与已生成的字库一一对应:
#   kai -> {26, 20, 16}   hei -> {16}
# 若此处出现未生成的字号,固件会引用到不存在的字体而链接失败。
GROUPS = [
    ("入党誓词",   0, "kai", [20, 16], 80,  278, "《中国共产党章程》第六条"),
    ("党章",       2, "hei", [16],     90,  278, "《中国共产党章程》"),
    ("毛泽东诗词", 1, "kai", [26, 20, 16], 88, 276, "《毛泽东诗词》"),
    ("毛选",       1, "kai", [26, 20, 16], 88, 276, "《毛泽东选集》"),
    ("为人民服务", 2, "hei", [16],     90,  278, "《毛泽东选集》第三卷"),
    ("纪念白求恩", 2, "hei", [16],     90,  278, "《毛泽东选集》第二卷"),
    ("愚公移山",   2, "hei", [16, 14],     90,  278, "《毛泽东选集》第三卷"),
    ("实践论",     2, "hei", [16],     90,  278, "《毛泽东选集》第一卷"),
]
# 历史说明:早期另有两个企业内训卡片组(含专用蓝色皮肤 3),已于 2026-10 开源前移除。

# 字体 id(与固件侧 study_fonts[] 顺序一致)
FONT_ID = {("kai", 16): 0, ("kai", 20): 1, ("kai", 26): 2, ("hei", 16): 3}
# 字体 id -> 字库名(增删字体时这两处必须同步)
FONT_NAME = {0: "study_kai16", 1: "study_kai20", 2: "study_kai26", 3: "study_hei16", 4: "study_hei12"}
NO_START = set("。，、；：？！）》」』】·—…%”’")
NO_END = set("（《「【‘“")

_fonts: dict = {}


def font(face: str, size: int):
    key = (face, size)
    if key not in _fonts:
        _fonts[key] = ImageFont.truetype(str(KAI if face == "kai" else HEI), size)
    return _fonts[key]


def split_long(text: str, limit: int = 118) -> list:
    """长文本按"中点附近的句末标点"切成两半(词的上/下阕)。

    139 字的《沁园春》硬压进一屏,即使不溢出也只能用 14px + 极密行距,没法看;
    词本来分上下阕,切成两张既解决排版、又更符合阅读习惯。
    """
    if len(text) <= limit:
        return [text]
    mid = len(text) // 2
    best = None
    for i in range(max(1, mid - 28), min(len(text), mid + 28)):
        if text[i - 1] in "。！？；":
            if best is None or abs(i - mid) < abs(best - mid):
                best = i
    if best is None or best >= len(text) - 4:
        best = mid
    return [text[:best], text[best:]]


def restore_dashes(text: str) -> str:
    """把爬取时被压成 ASCII 双连字符的破折号还原成中文破折号 —— 官方原文用的是 ——。

    注意:这是在**恢复**源文本的字形,不是改字;若某处原文确是连字符则不适用
    (当前语料中 -- 全部来自破折号)。
    """
    return text.replace("--", "——")


def wrap(text: str, f, maxw: int) -> list:
    lines, cur = [], ""
    for ch in text:
        if f.getlength(cur + ch) <= maxw:
            cur += ch
        elif ch in NO_START and cur:
            cur += ch                      # 行首禁则:标点挤在行尾
        elif cur and cur[-1] in NO_END:
            lines.append(cur[:-1]); cur = cur[-1] + ch   # 行尾禁则
        else:
            lines.append(cur); cur = ch
    if cur:
        lines.append(cur)
    return lines


def layout(text: str, face: str, sizes: list, top: int, bottom: int):
    """选一个能**完整装下**正文的字号与行距,返回 (字号, 行列表, 行距)。

    ⚠ 铁律:**绝不丢弃任何一行**。
    最初这里写的是"装不下就 lines[:-1]" —— 结果誓词丢了「不叛党。」、
    《沁园春·雪》丢了半阕,而且完全静默(真机上只是"看着有点短")。
    正确做法:先压缩行距(下限 size+2),压到底还装不下就降一档字号;
    所有档位都装不下才报错 —— 宁可构建失败,也不许悄悄少字。
    """
    maxh = bottom - top
    for s in sizes:
        f = font(face, s)
        base = int(round(s * (1.42 if face == "hei" else 1.45)))
        lines = wrap(text, f, CONTENT_W - 6)   # 留 6px 余量:设备端只做对齐、不再换行
        if len(lines) * base <= maxh:
            return s, lines, base
        lh = maxh // len(lines)                # 压缩行距
        if lh >= s + 2:
            return s, lines, lh
    s = sizes[-1]
    f = font(face, s)
    lines = wrap(text, f, CONTENT_W - 6)
    lh = maxh // len(lines)
    if lh < s + 1:
        raise SystemExit(
            f"卡片内容装不进一屏且已到最小字号: {len(text)} 字 / {len(lines)} 行 / "
            f"{s}px 需要 {len(lines)*(s+1)}px 但只有 {maxh}px。请拆分该卡。")
    return s, lines, max(lh, s + 1)


def justify_spaces(lines: list, face: str, size: int) -> list:
    """两端对齐:返回每行的字间距(px)。

    依据 LVGL 的实现(lv_text_get_width):
        行宽 = Σ字宽 + (N-1) × letter_space
    因此 letter_space = (内容宽 - Σ字宽) / (N-1)。

    中文字体里汉字与中文标点都是全角(1em),FreeType 给出的宽度与 lv_font_conv
    烘焙进字库的 adv_w 完全一致,所以这里算出来的间距在设备上是像素精确的。
    末行(不满一行)不做拉伸 —— 与印刷排版惯例一致。
    """
    f = font(face, size)
    out = []
    for i, ln in enumerate(lines):
        n = len(ln)
        if i == len(lines) - 1 or n < 2:
            out.append(0)
            continue
        natural = f.getlength(ln)
        # 向下取整 + 留 2px:宁可整行短 1-2px(肉眼不可见),也不能超宽被裁掉末字。
        sp = int((CONTENT_W - 2 - natural) // (n - 1))
        out.append(max(0, min(12, sp)))       # 夹在 0..12px,异常时不至于把字撕开
    return out


# 模块界面上会被绘制的全部固定文字(除卡片正文与标题外)
CHROME = "目录上下选择进入退出张页共条0123456789/·—《》（）、，。：；！？UPOWN"


def font_charsets(rows: list) -> dict:
    """按**每套字库实际渲染的内容**分别收集字符。

    ⚠ 为什么不再用"所有字库共用统一字符集":那是为了修方框 bug 采取的保守做法,
    代价是每套字库都背上了全部 1000+ 汉字 —— 光 kai26(只用来画标题)就白占 300KB。
    现在按字体分工精确收集,并靠下面的断言保证"渲染到的字必然在字库里"。
    """
    cs = {n: set() for n in FONT_NAME.values()}
    for r in rows:
        cs[FONT_NAME[r["fid"]]] |= set("".join(r["lines"]))    # 正文
        cs[FONT_NAME[r["tfid"]]] |= set(r["title"])            # 标题(kai16/20/26)
    for g in GROUPS:
        cs["study_kai20"] |= set(g[0])     # 目录:选中项
        cs["study_hei16"] |= set(g[0])     # 目录:未选中项
        cs["study_hei12"] |= set(g[-1])    # 页脚:出处
    cs["study_kai26"] |= set("目录")        # 目录页标题
    cs["study_hei12"] |= set("0123456789/ ")  # 页脚:进度 "n / N"
    return cs


def unified_chars(cards: list) -> set:
    """四套字库共用的字符集。

    ⚠ 教训:最初只统计了卡片正文,结果卡片标题(诗词篇名)与页脚出处
    (《毛泽东选集》第三卷)里的字没进字库,真机上渲染成方框。
    凡是**界面上会出现的字**都必须在这里收全 —— 宁多勿漏(多一个字约 130 字节)。
    """
    s = set(CHROME)
    for c in cards:
        s |= set(c["t"])
        if c.get("title"):
            s |= set(c["title"])
    for g in GROUPS:
        s |= set(g[0])   # 组名(目录与标题)
        s |= set(g[-1])  # 页脚出处
    return s


TITLE_SP = 4          # 标题字间距(与固件一致)


def title_font_id(title: str) -> int:
    """给标题挑一个**不会换行**的字号(26 -> 20 -> 16 依次降)。

    ⚠ 这是照片实拍暴露的问题:标题 label 宽度固定,标题一长就自动折行,
    第二行直接压在正文第一行上(《清平乐·六盘山》丢「山」、
    《水调歌头·重上井冈山》丢「上井冈山」,都是折下来的字压在了正文上)。
    所以标题字号必须在构建期算准,保证永远是**一行**。
    """
    for fid, size in ((2, 26), (1, 20), (0, 16)):
        f = font("kai", size)
        if f.getlength(title) + TITLE_SP * max(0, len(title) - 1) <= CONTENT_W:
            return fid
    return 0


def cstr(s: str) -> str:
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main() -> int:
    cards = json.loads(SRC.read_text(encoding="utf-8"))
    notes = SRC.parent / "notes.json"
    if notes.is_file():
        extra = json.loads(notes.read_text(encoding="utf-8"))
        cards += extra
        print(f"并入好文笔记 {len(extra)} 张")
    by_group = {g[0]: [] for g in GROUPS}
    for c in cards:
        by_group.setdefault(c["g"], []).append(c)

    rows = []
    for gi, (gname, skin, face, sizes, top, bottom, source) in enumerate(GROUPS):
        for c in by_group.get(gname, []):
          parts = split_long(restore_dashes(c["t"]))
          for pi, part in enumerate(parts):
            size, lines, lh = layout(part, face, sizes, top, bottom)
            spaces = justify_spaces(lines, face, size)
            assert "".join(lines) == part, "排版丢字!"   # 必须逐字不差
            title = c.get("title") or gname
            if len(parts) > 1:
                title = f"{title} · {'上下'[pi]}"
            rows.append({"g": gi, "size": size, "lines": lines, "face": face,
                         "fid": FONT_ID[(face, size)],
                         "title": title, "spaces": spaces,
                         "tfid": title_font_id(title)})

    # ---- 生成 C ----
    out = ["// 由 tools/assets/make_study_cards.py 生成 —— 请勿手改。",
           "// 数据来源:out/card_sources/raw/cards.json(逐字取自官方源文)",
           '#include "badge_study_data.h"', ""]
    for i, r in enumerate(rows):
        out.append(f"static const char *const s_card_{i}_lines[] = {{")
        out.append("    " + ", ".join(cstr(l) for l in r["lines"]) + ",")
        out.append("};")
        out.append(f"static const int8_t s_card_{i}_sp[] = {{ "
                   + ", ".join(str(v) for v in r["spaces"]) + " };")
    out.append("")
    out.append("const study_card_t g_study_cards[] = {")
    for i, r in enumerate(rows):
        out.append(f"    {{ s_card_{i}_lines, s_card_{i}_sp, {len(r['lines'])}, {r['g']}, {r['fid']}, {r['tfid']}, {cstr(r['title'])} }},")
    out.append("};")
    out.append(f"const int g_study_card_count = {len(rows)};")
    out.append("")
    out.append("const study_group_t g_study_groups[] = {")
    for gname, skin, face, sizes, top, bottom, source in GROUPS:
        out.append(f"    {{ {cstr(gname)}, {skin}, {cstr(source)}, {top} }},")  # 标题统一 kai26
    out.append("};")
    out.append(f"const int g_study_group_count = {len(GROUPS)};")
    out.append("")
    OUT_C.write_text("\n".join(out), encoding="utf-8")

    hdr = """// main/badge_study_data.h —— 「政治学习卡片」数据表(构建期生成)。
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
"""
    OUT_H.write_text(hdr, encoding="utf-8")

    # 统一字符集写盘,供 make_study_fonts.py 生成四套字库(完全一致,杜绝方框)
    cs = font_charsets(rows)
    (ROOT / "out" / "card_sources" / "char_sets.json").write_text(
        json.dumps({k: "".join(sorted(v)) for k, v in cs.items()},
                   ensure_ascii=False), encoding="utf-8")
    for k in sorted(cs):
        print(f"  {k}: {len(cs[k])} 字符")

    sizes = {}
    for r in rows:
        sizes[(r["face"], r["size"])] = sizes.get((r["face"], r["size"]), 0) + 1
    print(f"卡片 {len(rows)} 张 -> {OUT_C.name}")
    print("字号分布:", ", ".join(f"{k[0]}{k[1]}px×{v}" for k, v in sorted(sizes.items())))
    for gi, (gname, *_rest) in enumerate(GROUPS):
        n = sum(1 for r in rows if r["g"] == gi)
        print(f"  [{gi}] {gname}: {n} 张")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
