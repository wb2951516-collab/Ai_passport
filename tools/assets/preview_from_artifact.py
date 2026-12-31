# -*- coding: utf-8 -*-
"""按**固件产物**离线渲染卡片预览 —— 刷机前先肉眼核对。

与 audit_study_cards.py 的分工:
  audit  : 机器校验(不丢字/不溢出/元数据一致)
  preview: 读同一份 badge_study_data.c,用固件的排版常量画成 PNG,人眼再看一遍

为什么需要它:真机才是最贵的验证手段。曾经因为生成器一行残留导致 191 张卡元数据
错位(誓词白屏、缺字),当时若先离线渲染看一眼就能发现 —— 这一步就是为了不再盲刷。
"""
import re, sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools" / "assets"))
import make_study_cards as M

W, H = 240, 320
PALETTE = {0: (0x9E, 0x2B, 0x25, 0xF4, 0xED, 0xE3, 0xC9, 0xA2, 0x27, 0xDD, 0xB4, 0x9F),
           1: (0xC8, 0x10, 0x2E, 0xFF, 0xF6, 0xEC, 0xE8, 0xA3, 0x3D, 0xF2, 0xCD, 0xB4),
           2: (0xFA, 0xF7, 0xF0, 0x1C, 0x1C, 0x1C, 0xC8, 0x10, 0x2E, 0x7A, 0x76, 0x6E),
           3: (0x00, 0x80, 0xC8, 0xF2, 0xF9, 0xFF, 0x9A, 0xD4, 0xF0, 0xC2, 0xE4, 0xF8)}


def load_artifact():
    data = (ROOT / "firmware" / "ai-passport" / "main" / "badge_study_data.c").read_text(encoding="utf-8")
    lines_arr, sp_arr = {}, {}
    for m in re.finditer(r"static const char \*const (s_card_\d+_lines)\[\] = \{(.*?)\};", data, re.S):
        lines_arr[m.group(1)] = re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(2))
    for m in re.finditer(r"static const int8_t (s_card_\d+_sp)\[\] = \{([^}]*)\};", data):
        sp_arr[m.group(1)] = [int(x) for x in re.findall(r"-?\d+", m.group(2))]
    cards = []
    for m in re.finditer(r"\{ (s_card_\d+_lines), (s_card_\d+_sp), (\d+), (\d+), (\d+), (\d+), \"((?:[^\"\\]|\\.)*)\" \}", data):
        cards.append({"lines": lines_arr[m.group(1)], "sp": sp_arr[m.group(2)],
                      "g": int(m.group(4)), "fid": int(m.group(5)),
                      "tfid": int(m.group(6)), "title": m.group(7)})
    groups = re.findall(r"\{ \"([^\"]+)\", (\d+), \"([^\"]+)\", (\d+) \}", data)
    return cards, groups


def font_for(face: str, size: int):
    return ImageFont.truetype(str(M.KAI if face == "kai" else M.HEI), size)


def draw_card(card: dict, groups: list, idx: int, total: int) -> Image.Image:
    gname, skin, source, top = groups[card["g"]][0], int(groups[card["g"]][1]), groups[card["g"]][2], int(groups[card["g"]][3])
    bg = PALETTE[skin][0:3]; fg = PALETTE[skin][3:6]; rule = PALETTE[skin][6:9]; dim = PALETTE[skin][9:12]
    im = Image.new("RGB", (W, H), bg)
    d = ImageDraw.Draw(im)
    if skin == 2:
        d.rectangle([0, 0, 6, H], fill=rule)
    tf = font_for("kai", [16, 20, 26][card["tfid"]])
    title_y = 42 if skin == 0 else (52 if skin in (1, 3) else 24)
    tw = d.textlength(card["title"], font=tf) + 4 * (len(card["title"]) - 1)
    d.text((W / 2 - tw / 2 if skin != 2 else 22, title_y), card["title"], font=tf, fill=fg)
    d.line([22, top - 8, W - 22, top - 8], fill=rule, width=1)
    if skin == 0:
        d.ellipse([W / 2 - 15, 8, W / 2 + 15, 38], outline=(0xFD, 0xCF, 0x30), width=2)
    if skin in (1, 3):
        d.text((W / 2 - 6, 22), "*", font=font_for("kai", 20), fill=rule)
    face = "kai" if card["fid"] <= 2 else "hei"
    size = [16, 20, 26, 16, 12][card["fid"]]
    bf = font_for(face, size)
    lh = int(bf.size * 1.45) if face == "kai" else int(bf.size * 1.42)
    lh = max(lh, size + 2)
    for i, ln in enumerate(card["lines"]):
        sp = card["sp"][i] if i < len(card["sp"]) else 0
        x = 22
        for ch in ln:
            d.text((x, top + i * lh), ch, font=bf, fill=fg)
            x += d.textlength(ch, font=bf) + sp
    sf = font_for("hei", 12)
    d.text((22, 293), source, font=sf, fill=dim)
    prog = "%d / %d" % (idx + 1, total)
    d.text((W - 22 - d.textlength(prog, font=sf), 293), prog, font=sf, fill=dim)
    return im


def main() -> int:
    cards, groups = load_artifact()
    print("产物卡片 %d 张,内容组 %d 个" % (len(cards), len(groups)))
    out = ROOT / "out" / "card_preview"
    out.mkdir(parents=True, exist_ok=True)
    # 每个组挑第一张 + 最后一张渲染
    seen = {}
    picks = []
    for i, c in enumerate(cards):
        seen.setdefault(c["g"], []).append(i)
    for g, idxs in sorted(seen.items()):
        picks.append(idxs[0])
        if len(idxs) > 1:
            picks.append(idxs[-1])
    sheet = Image.new("RGB", (W * len(picks), H), (255, 255, 255))
    for k, i in enumerate(picks):
        im = draw_card(cards[i], groups, i, len(cards))
        im.save(out / ("card_%03d_g%d.png" % (i, cards[i]["g"])))
        sheet.paste(im, (k * W, 0))
    sheet.save(out / "_sheet.png")
    print("已渲染 %d 张预览 -> %s" % (len(picks), out))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
