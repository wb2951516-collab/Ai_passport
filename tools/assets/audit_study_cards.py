# -*- coding: utf-8 -*-
"""审计学习卡片管线 —— 直接体检**生成出来的产物**,而不是在 Python 里重推一遍。

为什么必须看产物:曾经生成器里残留了一行把循环变量重绑到末行的语句,导致 191 张卡
的组号/字体/标题全部变成最后一张卡的值(真机表现:誓词白屏、缺字、内容全乱)。
当时的审计是在 Python 里重算一遍再比对,压根没读那个 .c,所以 100% 通过。
本脚本的存在就是为了不再犯这个错。
"""
import json, re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools" / "assets"))
import make_study_cards as M

raw = ROOT / "out" / "card_sources" / "raw"
cards = json.loads((raw / "cards.json").read_text(encoding="utf-8"))
if (raw / "notes.json").is_file():
    cards += json.loads((raw / "notes.json").read_text(encoding="utf-8"))

total, bad, expect_group = 0, [], {}
for gname, skin, face, sizes, top, bottom, source in M.GROUPS:
    for c in [x for x in cards if x["g"] == gname]:
        src = M.restore_dashes(c["t"])
        parts = M.split_long(src)
        for pi, part in enumerate(parts):
            total += 1
            size, lines, lh = M.layout(part, face, sizes, top, bottom)
            got = "".join(lines)
            tag = (c.get("title") or gname) + ("" if len(parts) == 1 else "(%d/2)" % (pi + 1))
            if got != part:
                bad.append("  x [%s] %s 源 %d 字 / 实际 %d 字 丢失: %s"
                           % (gname, tag, len(part), len(got), part[len(got):][:16]))
            if len(lines) * lh > (bottom - top):
                bad.append("  x [%s] %s 行数x行距超出正文区" % (gname, tag))
            expect_group[got] = gname

data = (ROOT / "firmware" / "ai-passport" / "main" / "badge_study_data.c").read_text(encoding="utf-8")
lines_arr, sp_arr = {}, {}
pat_l = re.compile(r"static const char \*const (s_card_\d+_lines)\[\] = \{(.*?)\};", re.S)
for m in pat_l.finditer(data):
    lines_arr[m.group(1)] = re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(2))
for m in re.finditer(r"static const int8_t (s_card_\d+_sp)\[\] = \{([^}]*)\};", data):
    sp_arr[m.group(1)] = re.findall(r"-?\d+", m.group(2))
pat_r = re.compile(r"\{ (s_card_\d+_lines), (s_card_\d+_sp), (\d+), (\d+), (\d+), (\d+), \"((?:[^\"\\]|\\.)*)\" \}")
rows = pat_r.findall(data)
if len(rows) != total:
    bad.append("  x 产物条目 %d != 应有 %d" % (len(rows), total))
mism = 0
for name, spname, n, g, fid, tfid, title in rows:
    ls = lines_arr.get(name, [])
    sp = sp_arr.get(spname, [])
    if int(n) != len(ls) or len(sp) != len(ls):
        bad.append("  x %s: 声明 %s 行 / 实际 %d 行 / 间距 %d 个" % (name, n, len(ls), len(sp)))
    if any(not x.strip() for x in ls):
        bad.append("  x %s: 含空行" % name)
    if not title.strip():
        bad.append("  x %s: 标题为空" % name)
    if int(fid) > 4 or int(tfid) > 2 or int(g) >= len(M.GROUPS):
        bad.append("  x %s: 字段越界 g=%s fid=%s tfid=%s" % (name, g, fid, tfid))
    exp = expect_group.get("".join(ls))
    if exp is not None and exp != M.GROUPS[int(g)][0]:
        mism += 1
        if mism <= 3:
            bad.append("  x %s: 文本属于[%s]却声明为[%s]" % (name, exp, M.GROUPS[int(g)][0]))
if mism:
    bad.append("  x 元数据与内容不匹配共 %d 张" % mism)

print("审计 %d 张卡(含分阕),问题 %d 处" % (total, len(bad)))
print("\n".join(bad[:12]) if bad else "  OK 内容完整、不溢出、元数据一致")
