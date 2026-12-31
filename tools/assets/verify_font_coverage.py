# -*- coding: utf-8 -*-
"""机器校验:固件界面上会渲染的每一个字,是否都在对应字库里。

解析的是**生成出来的字体 .c 文件**(而不是 char_sets.json)——只有这样才证明
"真正烧进设备的那份字库"覆盖完整。任何缺失都会让真机出现方框。
"""
import json, re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
FDIR = ROOT / "firmware" / "ai-passport" / "assets" / "fonts"
sys.path.insert(0, str(ROOT / "tools" / "assets"))
import make_study_cards as M

FONT_FILE = {"study_kai16": "study_kai16.c", "study_kai20": "study_kai20.c",
             "study_kai26": "study_kai26.c", "study_hei16": "study_hei16.c",
             "study_hei12": "study_hei12.c"}


def covered(path: Path) -> set:
    """从 lv_font_conv 生成的 .c 里还原该字库**真正覆盖**的码点。

    ⚠ 关键:稀疏 cmap 的 .range_length 是**跨度**(如 176..65312),不是个数;
    真正的字在 .unicode_list_N 的偏移数组里(相对 range_start)。
    踩过的坑:按 range_length 展开会把整个 BMP 都算成已覆盖,校验形同虚设。
    """
    txt = path.read_text(encoding="utf-8", errors="replace")
    cps = set()
    # 逐个 cmap 条目处理
    for m in re.finditer(
            r"\.range_start = (\d+),\s*\.range_length = (\d+),\s*\.glyph_id_start = \d+,\s*"
            r"\.unicode_list = (NULL|unicode_list_\d+)", txt):
        base, span, ulist = int(m.group(1)), int(m.group(2)), m.group(3)
        if ulist == "NULL":
            cps |= set(range(base, base + span))      # 稠密:整段都在
        else:
            body = re.search(rf"static const uint16_t {ulist}\[\] = \{{(.*?)\}};", txt, re.S)
            if not body:
                continue
            for off in re.findall(r"0x([0-9a-fA-F]+)", body.group(1)):
                cps.add(base + int(off, 16))
    return cps


cov = {}
for name, fn in FONT_FILE.items():
    p = FDIR / fn
    cov[name] = covered(p) if p.is_file() else set()
    print(f"  {name}: 文件{'存在' if p.is_file() else '缺失'} 覆盖 {len(cov[name])} 码点")

raw = ROOT / "out" / "card_sources" / "raw"
cards = json.loads((raw / "cards.json").read_text(encoding="utf-8"))
if (raw / "notes.json").is_file():
    cards += json.loads((raw / "notes.json").read_text(encoding="utf-8"))

missing = {}
def need(font: str, s: str, why: str):
    if not s: return
    lack = {ch for ch in s if ord(ch) not in cov[font]}
    if lack:
        missing.setdefault((font, why), set()).update(lack)

for gname, skin, face, sizes, top, bottom, source in M.GROUPS:
    need("study_hei12", source, "页脚出处")
    need("study_hei20" if False else "study_kai20", gname, "目录(选中)")
    need("study_hei16", gname, "目录(未选中)")
    for c in [x for x in cards if x["g"] == gname]:
        src = M.restore_dashes(c["t"])
        for pi, part in enumerate(M.split_long(src)):
            size, lines, lh = M.layout(part, face, sizes, top, bottom)
            fid = M.FONT_ID[(face, size)]
            # ⚠ 必须复刻生成器对标题的处理:分阕后会追加「·上/·下」后缀,
            #   而字号是按**加过后缀的最终标题**选的。(踩过坑:校验脚本用原始标题
            #   算字号,于是报出"缺字"假警,实际产物没问题。)
            parts = M.split_long(src)
            title = c.get("title") or gname
            if len(parts) > 1:
                title = title + " · " + "上下"[pi]
            need(M.FONT_NAME[fid], "".join(lines), f"正文 {face}{size}")
            need(M.FONT_NAME[M.title_font_id(title)], title, "标题")
need("study_kai26", "目录", "目录页标题")
need("study_hei12", "0123456789/ ", "页脚进度")

print()
if missing:
    print(f"✗ 缺字 {len(missing)} 组:")
    for (font, why), lack in sorted(missing.items()):
        print(f"   {font} [{why}]: 缺 {len(lack)} 字 -> {''.join(sorted(lack))[:60]}")
else:
    print("✓ 所有会渲染的文字都在对应字库内")
