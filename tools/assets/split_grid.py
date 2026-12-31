"""Split the 3x3 Shiba expression grid into circular RGB565 LVGL assets, per theme.

Grid order (row-major) and expression mapping used by the badge app:
  0 happy tongue-out   1 squint smile      2 paw-on-cheek
  3 closed-eye smile   4 tilted smile      5 gentle open-eye smile
  6 excited tongue-out 7 big yawn          8 profile
App state mapping: idle=5, recording=6, low battery=7.
Corners are flattened onto each theme's paper color (see common.THEMES).
"""

from __future__ import annotations

from PIL import Image

import common

GRID = 3
AVATAR_SIZE = 110


def main() -> None:
    grid = Image.open(common.SOURCE_GRID)
    width, height = grid.size
    cell_w, cell_h = width / GRID, height / GRID
    print(f"grid source: {width}x{height}, cell {cell_w:.1f}x{cell_h:.1f}")

    cells = []
    for index in range(GRID * GRID):
        row, col = divmod(index, GRID)
        box = (
            round(col * cell_w),
            round(row * cell_h),
            round((col + 1) * cell_w),
            round((row + 1) * cell_h),
        )
        cells.append((index, grid.crop(box)))
        print(f"  dog {index}: box={box}")

    common.IMAGES_DIR.mkdir(parents=True, exist_ok=True)
    for suffix, paper, _ink in common.THEMES:
        entries = []
        for index, cell in cells:
            flat = common.flatten_circle(cell, AVATAR_SIZE, background=paper)
            pixels = b"".join(
                common.rgb565_le(flat.getpixel((x, y)))
                for y in range(AVATAR_SIZE)
                for x in range(AVATAR_SIZE)
            )
            entries.append(
                {
                    "symbol": f"badge_dog_{suffix}_{index}",
                    "width": AVATAR_SIZE,
                    "height": AVATAR_SIZE,
                    "pixels": pixels,
                }
            )
        out = common.IMAGES_DIR / f"badge_dogs_{suffix}.c"
        common.emit_images_c(
            out,
            f"9 dog expressions, circular 110x110 on theme {suffix} paper",
            entries,
        )
        print(f"wrote {out}")


if __name__ == "__main__":
    main()
