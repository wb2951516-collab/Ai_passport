"""Emit assets/images/badge_tomato.c — a flat-design tomato (RGB565A8, 80x80).

Drawn with PIL (supersampled 4x for smooth edges): red body + bottom shade +
top-left highlight, green calyx and stem. The A8 plane makes the background
transparent so it drops onto any theme paper. Regenerate via generate_all.sh.
"""

from __future__ import annotations

from pathlib import Path

from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
OUT = HERE.parent.parent / "firmware" / "ai-passport" / "assets" / "images" / "badge_tomato.c"

SIZE = 80
SS = 4  # supersample factor

BODY = (232, 64, 47, 255)       # 主红
SHADE = (199, 48, 31, 255)      # 底部暗红
HIGHLIGHT = (244, 112, 94, 255) # 左上高光
LEAF = (63, 145, 66, 255)       # 蒂叶
STEM = (46, 112, 52, 255)       # 果梗


def draw_tomato(scale: int) -> Image.Image:
    img = Image.new("RGBA", (SIZE * scale, SIZE * scale), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    s = scale

    # 果梗(先画,压在蒂叶下面)
    d.rounded_rectangle([38 * s, 10 * s, 42 * s, 24 * s], radius=2 * s, fill=STEM)

    # 果体:椭圆 + 底部阴影 + 左上高光
    body_box = [7 * s, 20 * s, 73 * s, 76 * s]
    d.ellipse(body_box, fill=BODY)
    # 阴影:用底色椭圆裁出下半部分的变暗区(画一个更大的暗色椭圆再被果体框外裁掉)
    shade = Image.new("RGBA", img.size, (0, 0, 0, 0))
    sd = ImageDraw.Draw(shade)
    sd.ellipse([7 * s, 40 * s, 73 * s, 76 * s], fill=SHADE)
    mask = Image.new("L", img.size, 0)
    md = ImageDraw.Draw(mask)
    md.ellipse(body_box, fill=255)
    img.paste(shade, (0, 0), Image.composite(shade.split()[3], Image.new("L", img.size, 0), mask))

    # 高光:左上小椭圆
    d.ellipse([20 * s, 32 * s, 34 * s, 44 * s], fill=HIGHLIGHT)

    # 蒂叶:五片尖叶(星形多边形)
    import math

    cx, cy, r_outer, r_inner = 40 * s, 24 * s, 15 * s, 5 * s
    pts = []
    for i in range(10):
        angle = math.pi / 2 + i * math.pi / 5
        r = r_outer if i % 2 == 0 else r_inner
        pts.append((cx + r * math.cos(angle), cy - r * math.sin(angle)))
    d.polygon(pts, fill=LEAF)
    return img


def to_rgb565a8(img: Image.Image) -> tuple[bytes, bytes]:
    img = img.resize((SIZE, SIZE), Image.LANCZOS)
    px = img.load()
    rgb = bytearray(SIZE * SIZE * 2)
    a8 = bytearray(SIZE * SIZE)
    for y in range(SIZE):
        for x in range(SIZE):
            r, g, b, a = px[x, y]
            i = y * SIZE + x
            v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
            rgb[i * 2] = v & 0xFF
            rgb[i * 2 + 1] = v >> 8
            a8[i] = a
    return bytes(rgb), bytes(a8)


def main() -> None:
    rgb, a8 = to_rgb565a8(draw_tomato(SS))
    data = rgb + a8

    lines = [
        "// assets/images/badge_tomato.c —— 番茄钟贴图(扁平风番茄,RGB565A8 80x80)。",
        "// 由 tools/assets/make_tomato.py 生成,请勿手改。",
        '#include "lvgl.h"',
        "",
        "static const uint8_t tomato_map[] = {",
    ]
    for i in range(0, len(data), 16):
        chunk = ", ".join(f"0x{b:02x}" for b in data[i:i + 16])
        lines.append(f"    {chunk},")
    lines += [
        "};",
        "",
        "const lv_image_dsc_t badge_tomato = {",
        "    .header = { .cf = LV_COLOR_FORMAT_RGB565A8, .w = 80, .h = 80, .stride = 160 },",
        "    .data_size = sizeof(tomato_map),",
        "    .data = tomato_map,",
        "};",
        "",
    ]
    OUT.write_text("\n".join(lines), encoding="utf-8")
    print(f"wrote {OUT} ({len(data)} bytes pixel data)")


if __name__ == "__main__":
    main()
