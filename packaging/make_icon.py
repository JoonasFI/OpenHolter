"""Draws the app icon (an ECG trace on a red rounded square) as OpenHolter.icns (macOS) and
OpenHolter.ico (Windows): `python packaging/make_icon.py <output folder>`."""
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw


def draw(size: int = 1024) -> Image.Image:
    k = 4  # draw large and scale down for smooth edges
    s = size * k
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    m = int(s * 0.098)  # macOS icon grid: the square fills about 80 % of the canvas
    d.rounded_rectangle((m, m, s - m, s - m), radius=int(s * 0.18), fill=(200, 38, 48, 255))
    pts = [(2, 36), (16, 36), (21, 30), (26, 36), (30, 36), (34, 8), (39, 56), (43, 36), (50, 36), (54, 31), (58, 36), (62, 36)]
    inner = s - 2 * m
    pad = inner * 0.14
    xy = [(m + pad + x / 64 * (inner - 2 * pad), m + pad + (y - 4) / 56 * (inner - 2 * pad)) for x, y in pts]
    d.line(xy, fill=(255, 255, 255, 255), width=int(s * 0.045), joint="curve")
    return img.resize((size, size), Image.LANCZOS)


def main(out: Path) -> None:
    out.mkdir(parents=True, exist_ok=True)
    big = draw()
    big.save(out / "OpenHolter.ico", sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    if sys.platform == "darwin":
        with tempfile.TemporaryDirectory() as tmp:
            iconset = Path(tmp) / "OpenHolter.iconset"
            iconset.mkdir()
            for px in (16, 32, 128, 256, 512):
                big.resize((px, px), Image.LANCZOS).save(iconset / f"icon_{px}x{px}.png")
                big.resize((px * 2, px * 2), Image.LANCZOS).save(iconset / f"icon_{px}x{px}@2x.png")
            subprocess.run(["iconutil", "-c", "icns", str(iconset), "-o", str(out / "OpenHolter.icns")], check=True)


if __name__ == "__main__":
    main(Path(sys.argv[1]))
