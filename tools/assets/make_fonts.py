"""Generate the badge Chinese font subsets with lv_font_conv (via npx).

Fonts, all Source Han Sans SC, bpp 4, compressed (LVGL glyph RLE; requires
LV_USE_FONT_COMPRESSED=1 — enabled in firmware sdkconfig and simulator lv_conf):
  app_font_16     UI body text      (ASCII + CJK subset)
  app_font_22     name / headings   (ASCII + CJK subset)
  app_font_num_28 boarding-pass digits (ASCII printable only)
  dnd_font_64     DND page status   (only the 7 preset chars, huge)

Commands are spelled out literally (constant argv, shell disabled) so the
generation pipeline stays auditable.
"""

from __future__ import annotations

import shutil
import subprocess
from pathlib import Path

import common

HERE = Path(__file__).resolve().parent
FONT_PATH = HERE / "_font" / "SourceHanSansSC-Regular.otf"
CHARS_PATH = HERE / "chars_common.txt"

# Windows needs the resolved shim path (npx.cmd); shutil.which finds it.
NPX = shutil.which("npx")

RANGES = "0x20-0x7E,0x00B0,0x2190-0x2193,0x2022,0x00B7,0x3001,0x3002,0xFF0C,0xFF1A,0xFF01,0xFF1F"


def main() -> None:
    assert FONT_PATH.is_file(), f"missing font file: {FONT_PATH}"
    assert NPX, "npx not found on PATH; install Node.js >= 18"
    common.FONTS_DIR.mkdir(parents=True, exist_ok=True)
    cjk = "".join(CHARS_PATH.read_text(encoding="utf-8").split())

    subprocess.run(
        [
            NPX, "--yes",
            "--registry", "https://registry.npmmirror.com",
            "lv_font_conv@1.5.3",
            "--font", str(FONT_PATH),
            "--range", RANGES,
            "--symbols", cjk,
            "--size", "14",
            "--bpp", "4",
            "--format", "lvgl",
            "--lv-font-name", "app_font_14",
            "--lv-include", "lvgl.h",
            "--output", str(common.FONTS_DIR / "app_font_14.c"),
        ],
        check=True,
        shell=False,
        cwd=HERE,
    )

    subprocess.run(
        [
            NPX, "--yes",
            "--registry", "https://registry.npmmirror.com",
            "lv_font_conv@1.5.3",
            "--font", str(FONT_PATH),
            "--range", RANGES,
            "--symbols", cjk,
            "--size", "16",
            "--bpp", "4",
            "--format", "lvgl",
            "--lv-font-name", "app_font_16",
            "--lv-include", "lvgl.h",
            "--output", str(common.FONTS_DIR / "app_font_16.c"),
        ],
        check=True,
        shell=False,
        cwd=HERE,
    )

    subprocess.run(
        [
            NPX, "--yes",
            "--registry", "https://registry.npmmirror.com",
            "lv_font_conv@1.5.3",
            "--font", str(FONT_PATH),
            "--range", RANGES,
            "--symbols", cjk,
            "--size", "22",
            "--bpp", "4",
            "--format", "lvgl",
            "--lv-font-name", "app_font_22",
            "--lv-include", "lvgl.h",
            "--output", str(common.FONTS_DIR / "app_font_22.c"),
        ],
        check=True,
        shell=False,
        cwd=HERE,
    )

    subprocess.run(
        [
            NPX, "--yes",
            "--registry", "https://registry.npmmirror.com",
            "lv_font_conv@1.5.3",
            "--font", str(FONT_PATH),
            "--range", "0x20-0x7E,0x00B0,0x0025",
            "--size", "28",
            "--bpp", "4",
            "--format", "lvgl",
            "--lv-font-name", "app_font_num_28",
            "--lv-include", "lvgl.h",
            "--output", str(common.FONTS_DIR / "app_font_num_28.c"),
        ],
        check=True,
        shell=False,
        cwd=HERE,
    )
    subprocess.run(
        [
            NPX, "--yes",
            "--registry", "https://registry.npmmirror.com",
            "lv_font_conv@1.5.3",
            "--font", str(FONT_PATH),
            "--range", "0x20-0x7E",
            "--symbols", "会议中专注暂离",
            "--size", "64",
            "--bpp", "4",
            "--format", "lvgl",
            "--lv-font-name", "dnd_font_64",
            "--lv-include", "lvgl.h",
            "--output", str(common.FONTS_DIR / "dnd_font_64.c"),
        ],
        check=True,
        shell=False,
        cwd=HERE,
    )
    print("fonts generated")


if __name__ == "__main__":
    main()
