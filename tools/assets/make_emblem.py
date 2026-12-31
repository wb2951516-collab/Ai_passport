
# -*- coding: utf-8 -*-
"""把官方党徽 PNG 转成 LVGL A8(仅透明度)图像 —— 颜色由固件侧染色(金黄色)。

为什么用 A8 而不是 ARGB8888:图案只有一个颜色,存透明度即可,34x34 仅 1156 字节;
配合 LVGL 的 image_recolor 就能得到标准金黄色,还能随皮肤换色。
"""
from PIL import Image, ImageDraw
from pathlib import Path

ROOT = Path(r"D:\AI-coding\Project_pending_iteration\Ai_passport")
SRC = ROOT / "out" / "card_sources" / "emblem" / "emblem_a.png"
OUT = ROOT / "firmware" / "ai-passport" / "assets" / "images" / "badge_emblem.c"
SIZE = 30

img = Image.open(SRC).convert("RGBA")
# 裁到内容边界(官方图四周有留白),再等比缩放,保证图案本身占满 SIZE
bbox = img.getbbox()
img = img.crop(bbox).resize((SIZE, SIZE), Image.LANCZOS)
alpha = img.getchannel("A")
# 二值化到 16 级,减小视觉噪点(LCD 上没有抗锯齿灰阶也看不出差别)
alpha = alpha.point(lambda v: 0 if v < 24 else (255 if v > 200 else v))

data = bytes(alpha.tobytes())
lines, per = [], 16
for i in range(0, len(data), per):
    lines.append("    " + ", ".join(f"0x{b:02x}" for b in data[i:i+per]) + ",")

c = f"""// assets/images/badge_emblem.c —— 中国共产党党徽(标准制式,A8 蒙版)。
//
// 来源:共产党员网「党徽党旗图案标准版本」(受权发布)
//   https://www.12371.cn/2021/07/09/ARTI1625818075938118.shtml
// 由 tools/assets/make_emblem.py 从官方 PNG 生成,请勿手改。
// 尺寸 {SIZE}x{SIZE},A8(仅透明度);固件用 image_recolor 染成官方金黄色 #FDCF30。
#include "lvgl.h"

static const uint8_t emblem_map[] = {{
{chr(10).join(lines)}
}};

const lv_image_dsc_t badge_emblem = {{
    .header.magic = LV_IMAGE_HEADER_MAGIC,
    .header.cf = LV_COLOR_FORMAT_A8,
    .header.w = {SIZE},
    .header.h = {SIZE},
    .header.stride = {SIZE},
    .data_size = sizeof(emblem_map),
    .data = emblem_map,
}};
"""
OUT.write_text(c, encoding="utf-8")
print("生成", OUT.name, len(c), "字节;蒙版", len(data), "字节")

# ---- 五角星(诗词卡用;极简单色,与党徽同样存 A8 蒙版) ----
import math
SS = 22
star = Image.new("L", (SS * 4, SS * 4), 0)
sd = ImageDraw.Draw(star)
pts = []
for i in range(10):
    ang = -math.pi / 2 + i * math.pi / 5
    r = (SS * 4) / 2 - 2 if i % 2 == 0 else ((SS * 4) / 2 - 2) * 0.382
    pts.append(((SS * 4) / 2 + r * math.cos(ang), (SS * 4) / 2 + r * math.sin(ang)))
sd.polygon(pts, fill=255)
star = star.resize((SS, SS), Image.LANCZOS)
sdata = bytes(star.tobytes())
slines = []
for i in range(0, len(sdata), 16):
    slines.append("    " + ", ".join(f"0x{b:02x}" for b in sdata[i:i+16]) + ",")
SOUT = ROOT / "firmware" / "ai-passport" / "assets" / "images" / "badge_star.c"
SOUT.write_text(f"""// assets/images/badge_star.c —— 五角星(A8 蒙版,诗词卡页眉用)。
// 由 tools/assets/make_emblem.py 生成,请勿手改。尺寸 {SS}x{SS}。
#include "lvgl.h"

static const uint8_t star_map[] = {{
{chr(10).join(slines)}
}};

const lv_image_dsc_t badge_star = {{
    .header.magic = LV_IMAGE_HEADER_MAGIC,
    .header.cf = LV_COLOR_FORMAT_A8,
    .header.w = {SS},
    .header.h = {SS},
    .header.stride = {SS},
    .data_size = sizeof(star_map),
    .data = star_map,
}};
""", encoding="utf-8")
print("生成", SOUT.name, ";蒙版", len(sdata), "字节")
