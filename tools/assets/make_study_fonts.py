# -*- coding: utf-8 -*-
"""生成「政治学习卡片」模块的专用字库三件套。

与 make_fonts.py 的关系:那份生成工牌主页面用的 app_font_14/16/22(思源黑体子集),
本文件**独立**生成学习卡片模块用的字库,字符集只覆盖该模块(卡片正文 + 模块界面用字),
因此体积可控、也不会把工牌页面拖胖。

两套字面:
  * 楷体(LXGW WenKai GB Screen,OFL) —— 誓词/诗词/金句(要"念出来"的文本)
  * 黑体(Source Han Sans SC)        —— 党章/老三篇/实践论(论说文,长时间连读更清晰)
字号:
  kai16 长卡正文   kai22 短卡大字   hei16 论说文正文
  (论说文标题复用 kai22 —— 中文排版"楷体标题 + 黑体正文"是常见且耐看的组合)
"""
import json, shutil, subprocess, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
FONT_DIR = HERE / "_font"
OUT_DIR = ROOT / "firmware" / "ai-passport" / "assets" / "fonts"
CHARS = ROOT / "out" / "card_sources" / "char_sets.json"

KAI_TTF = FONT_DIR / "LXGWWenKaiGBScreen.ttf"
HEI_OTF = FONT_DIR / "SourceHanSansSC-Regular.otf"
NPX = shutil.which("npx")
RANGES = "0x20-0x7E,0x00B0,0x2190-0x2193,0x2022,0x00B7,0x3001,0x3002,0xFF0C,0xFF1A,0xFF01,0xFF1F,0x2014,0x2018,0x2019,0x201C,0x201D,0x2026,0x300A,0x300B,0x2027,0x00B7"


def gen(font_path: Path, chars: str, size: int, name: str) -> Path:
    out = OUT_DIR / f"{name}.c"
    out.parent.mkdir(parents=True, exist_ok=True)
    cmd = [NPX, "--yes", "lv_font_conv@1.5.3",
           "--font", str(font_path),
           "--range", RANGES,
           f"--symbols={chars}",   # ⚠ 必须用 = 连接:字符集以 '-' 开头时 argparse 会当成选项
           "--size", str(size), "--bpp", "4", "--format", "lvgl",
           "--no-compress",
           "--lv-font-name", name,
           "--lv-include", "lvgl.h",
           "--output", str(out)]
    print(f"[gen] {name}: {len(chars)} 字符 @ {size}px -> {out.name}")
        # ⚠ 绝不能走 shell:字符集里含 & % | < > 等 cmd 元字符,会被解释成管道/重定向
    #   (实测报错 exit 2,且报错信息里只剩半条命令)。
    r = subprocess.run(cmd, capture_output=True, text=True, shell=False)
    if r.returncode != 0:
        print("  STDERR:", (r.stderr or "")[-1200:])
        print("  STDOUT:", (r.stdout or "")[-600:])
        raise SystemExit(f"lv_font_conv 失败 rc={r.returncode}")
    if r.stderr and r.stderr.strip():
        print("  (stderr)", r.stderr.strip()[-300:])
    print(f"      {out.stat().st_size} 字节(C 源)")
    return out


def main() -> int:
    assert KAI_TTF.is_file(), f"缺少楷体字库: {KAI_TTF}"
    assert HEI_OTF.is_file(), f"缺少黑体字库: {HEI_OTF}"
    assert CHARS.is_file(), f"缺少字符集: {CHARS}(先跑 make_study_cards.py --chars)"
    assert NPX, "npx 不在 PATH 上;需要 Node.js >= 18"
    cs = json.loads(CHARS.read_text(encoding="utf-8"))
    # 每套字库只生成自己会渲染的字符(见 make_study_cards.py 的 font_charsets)
    for name, ttf, size in (("study_kai16", KAI_TTF, 16), ("study_kai20", KAI_TTF, 20),
                            ("study_kai26", KAI_TTF, 26), ("study_hei16", HEI_OTF, 16),
                            ("study_hei12", HEI_OTF, 12)):
        chars = cs.get(name)
        if not chars:
            print(f"[skip] {name}: 无字符(该字号当前没有卡片使用)")
            continue
        gen(ttf, chars, size, name)
    print("完成。记得在 main/CMakeLists.txt 的 target_sources 里加入这五个 .c")

    # 输出各字库的字宽表,供 make_study_cards.py 做像素级两端对齐
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
