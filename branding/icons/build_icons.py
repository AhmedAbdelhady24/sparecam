#!/usr/bin/env python3
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent


def lens(draw: ImageDraw.ImageDraw, cx: int, cy: int, size: int) -> None:
    gold = (232, 184, 106, 255)
    ink = (28, 28, 25, 255)
    foam = (244, 241, 234, 255)
    rings = [
        (int(size * 0.36), gold),
        (int(size * 0.30), foam),
        (int(size * 0.24), gold),
        (int(size * 0.16), ink),
        (int(size * 0.08), gold),
    ]
    for radius, color in rings:
        draw.ellipse([cx - radius, cy - radius, cx + radius, cy + radius], fill=color)
    led_r = int(size * 0.04)
    lx = cx + int(size * 0.26)
    ly = cy - int(size * 0.26)
    draw.ellipse([lx - led_r, ly - led_r, lx + led_r, ly + led_r], fill=gold)


def main() -> None:
    size = 1024
    foam = (244, 241, 234, 255)
    master = Image.new("RGBA", (size, size), foam)
    lens(ImageDraw.Draw(master), size // 2, size // 2, size)
    master.save(ROOT / "sparecam-master.png")

    fg = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    lens(ImageDraw.Draw(fg), size // 2, size // 2, size)
    fg.save(ROOT / "sparecam-fg.png")

    Image.new("RGBA", (size, size), foam).save(ROOT / "sparecam-bg.png")
    print("wrote masters")


if __name__ == "__main__":
    main()
