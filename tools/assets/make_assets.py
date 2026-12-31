"""Static badge assets per theme: cartoon avatar + weather line icons, RGB565.

Weather icons use a solid-silhouette cloud + outline sun, drawn in the theme's
ink color on the theme's paper so dark themes stay readable. Icon set matches
badge_weather_map indices.
"""

from __future__ import annotations

from PIL import Image, ImageDraw

import common

AVATAR_SIZE = 110
ICON_SIZE = 24

# Draw helpers use a supersampled canvas for smooth lines.
SS = 4


def _canvas() -> tuple[Image.Image, ImageDraw.ImageDraw, int]:
    side = ICON_SIZE * SS
    img = Image.new("RGBA", (side, side), (0, 0, 0, 0))
    return img, ImageDraw.Draw(img), side


def _finish(img: Image.Image, paper: tuple[int, int, int]) -> Image.Image:
    img = img.resize((ICON_SIZE, ICON_SIZE), Image.LANCZOS)
    canvas = Image.new("RGB", (ICON_SIZE, ICON_SIZE), paper)
    canvas.paste(img, (0, 0), img)
    return canvas


def icon_pixels(icon: Image.Image) -> bytes:
    return b"".join(
        common.rgb565_le(icon.getpixel((x, y))) for y in range(ICON_SIZE) for x in range(ICON_SIZE)
    )


# ---- 基元:坐标均为 24 单位空间(SS 超采样后绘制);ink/paper 由主题给定 ----

def _ink_sun(d, cx, cy, r, ink, paper, w=1.6, rays=True):
    S = SS
    d.ellipse([(cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S], fill=ink)
    ri = r - w
    d.ellipse([(cx - ri) * S, (cy - ri) * S, (cx + ri) * S, (cy + ri) * S], fill=paper)
    if rays:
        import math

        for k in range(8):
            a = math.radians(k * 45)
            x1, y1 = cx + math.cos(a) * (r + 1.2), cy + math.sin(a) * (r + 1.2)
            x2, y2 = cx + math.cos(a) * (r + 3.2), cy + math.sin(a) * (r + 3.2)
            d.line([x1 * S, y1 * S, x2 * S, y2 * S], fill=ink, width=int(w * S))


def _ink_cloud(d, cx, baseline, ink, s=1.0):
    S = SS
    pts = [
        (-1.00, 0.00), (-0.95, -0.35), (-0.70, -0.55), (-0.45, -0.50),
        (-0.20, -0.95), (0.10, -1.00), (0.40, -0.85), (0.60, -0.55),
        (0.80, -0.50), (1.00, -0.15), (1.00, 0.00),
    ]
    coords = []
    for x, y in pts:
        coords.extend([(cx + x * 8.5 * s) * S, (baseline + y * 8.5 * s) * S])
    d.polygon(coords, fill=ink)  # 实心云:24px 下辨识度最高


def _sun(ink, paper):
    img, d, _ = _canvas()
    _ink_sun(d, 12, 12, 4.2, ink, paper)
    return _finish(img, paper)


def _partly(ink, paper):
    img, d, _ = _canvas()
    _ink_sun(d, 8.5, 7.5, 3.2, ink, paper, rays=False)
    _ink_cloud(d, 14.5, 18, ink, s=0.9)
    return _finish(img, paper)


def _cloud(ink, paper):
    img, d, _ = _canvas()
    _ink_cloud(d, 12, 17.5, ink, s=1.02)
    return _finish(img, paper)


def _fog(ink, paper):
    img, d, _ = _canvas()
    _ink_cloud(d, 12, 12, ink, s=0.8)
    w = int(1.6 * SS)
    for i, y in enumerate((16.5, 20)):
        x0 = 6 if i == 0 else 8
        x1 = 18 if i == 0 else 16
        d.line([x0 * SS, y * SS, x1 * SS, y * SS], fill=ink, width=w)
    return _finish(img, paper)


def _cloud_with(ink, paper, shape_drops):
    img, d, _ = _canvas()
    _ink_cloud(d, 12, 13, ink, s=0.9)
    shape_drops(d, ink)
    return _finish(img, paper)


def _drops(n):
    def draw(d, ink):
        w = int(1.6 * SS)
        xs = {2: (9, 15), 3: (7, 12, 17)}[n]
        for x in xs:
            d.line([x * SS, 16 * SS, (x - 1) * SS, 20.5 * SS], fill=ink, width=w)
    return draw


def _snow(ink, paper):
    img, d, _ = _canvas()
    _ink_cloud(d, 12, 13, ink, s=0.9)
    w = int(1.4 * SS)
    for x in (8, 12, 16):
        y = 18
        r = 1.6
        d.line([(x - r) * SS, y * SS, (x + r) * SS, y * SS], fill=ink, width=w)
        d.line([x * SS, (y - r) * SS, x * SS, (y + r) * SS], fill=ink, width=w)
    return _finish(img, paper)


def _thunder(ink, paper):
    img, d, _ = _canvas()
    _ink_cloud(d, 12, 11.5, ink, s=0.9)
    w = int(1.8 * SS)
    pts = [(13, 13), (10, 17.5), (12.5, 17.5), (10.5, 22)]
    d.line([c for p in pts for c in (p[0] * SS, p[1] * SS)],
           fill=ink, width=w, joint="curve")
    return _finish(img, paper)


WEATHER_BUILDERS = {
    "sun": _sun,
    "partly": _partly,
    "cloud": _cloud,
    "fog": _fog,
    "drizzle": lambda ink, paper: _cloud_with(ink, paper, _drops(2)),
    "rain": lambda ink, paper: _cloud_with(ink, paper, _drops(3)),
    "snow": _snow,
    "thunder": _thunder,
}

# Open-Meteo weather_code -> icon index (see badge_weather_map in firmware).
WEATHER_CODE_MAP = {
    "sun": (0,),
    "partly": (1, 2),
    "cloud": (3,),
    "fog": (45, 48),
    "drizzle": (51, 53, 55, 56, 57),
    "rain": (61, 63, 65, 66, 67, 80, 81, 82),
    "snow": (71, 73, 75, 77, 85, 86),
    "thunder": (95, 96, 99),
}


def main() -> None:
    common.IMAGES_DIR.mkdir(parents=True, exist_ok=True)

    for suffix, paper, ink in common.THEMES:
        entries = []
        for name, builder in WEATHER_BUILDERS.items():
            entries.append(
                {
                    "symbol": f"badge_weather_{name}_{suffix}",
                    "width": ICON_SIZE,
                    "height": ICON_SIZE,
                    "pixels": icon_pixels(builder(ink, paper)),
                }
            )

        cartoon = Image.open(common.SOURCE_CARTOON)
        flat = common.flatten_circle(cartoon, AVATAR_SIZE, background=paper)
        entries.append(
            {
                "symbol": f"badge_cartoon_{suffix}",
                "width": AVATAR_SIZE,
                "height": AVATAR_SIZE,
                "pixels": b"".join(
                    common.rgb565_le(flat.getpixel((x, y)))
                    for y in range(AVATAR_SIZE)
                    for x in range(AVATAR_SIZE)
                ),
            }
        )

        out = common.IMAGES_DIR / f"badge_statics_{suffix}.c"
        common.emit_images_c(
            out,
            f"cartoon avatar + weather icons on theme {suffix}",
            entries,
        )
        print(f"wrote {out} ({len(entries)} images)")


if __name__ == "__main__":
    main()
