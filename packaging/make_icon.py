"""Makes the app icon OpenHolter.icns (macOS) and OpenHolter.ico (Windows) from
packaging/app-icon-1024.png: `python packaging/make_icon.py <output folder>`.

app-icon-1024.png is static/app-icon.svg (the design system's "Iltarusko" icon, full-bleed square)
drawn at 1024 px, made on a Mac with `qlmanage -t -s 1024 -o <folder> openholter/static/app-icon.svg`.
The PNG is kept so the Windows build needs no SVG renderer. Desktop icons are not masked by the
system, so the rounded square and its margin are applied here."""
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw

SOURCE = Path(__file__).with_name("app-icon-1024.png")


def draw(size: int = 1024) -> Image.Image:
    k = 4  # mask drawn large and scaled down for smooth edges
    s = size * k
    m = int(s * 0.098)  # macOS icon grid: the square fills about 80 % of the canvas
    mask = Image.new("L", (s, s), 0)
    ImageDraw.Draw(mask).rounded_rectangle((m, m, s - m, s - m), radius=int(s * 0.18), fill=255)
    mask = mask.resize((size, size), Image.LANCZOS)
    art = Image.open(SOURCE).convert("RGBA")
    inner = round(size * (1 - 2 * 0.098))
    art = art.resize((inner, inner), Image.LANCZOS)
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    off = (size - inner) // 2
    img.paste(art, (off, off))
    img.putalpha(ImageChops.multiply(img.getchannel("A"), mask))
    return img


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
