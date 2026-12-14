#!/usr/bin/env python3
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent

# Cursor-like chrome: white rings on dark grey. No gold.
WHITE = (255, 255, 255, 255)
INK = (10, 10, 10, 255)
PANEL = (20, 20, 20, 255)


def lens(draw: ImageDraw.ImageDraw, cx: int, cy: int, size: int) -> None:
    rings = [
        (int(size * 0.36), WHITE),
        (int(size * 0.30), PANEL),
        (int(size * 0.24), WHITE),
        (int(size * 0.16), INK),
        (int(size * 0.08), WHITE),
    ]
    for radius, color in rings:
        draw.ellipse([cx - radius, cy - radius, cx + radius, cy + radius], fill=color)
    led_r = int(size * 0.04)
    lx = cx + int(size * 0.26)
    ly = cy - int(size * 0.26)
    draw.ellipse([lx - led_r, ly - led_r, lx + led_r, ly + led_r], fill=WHITE)


def main() -> None:
    size = 1024
    master = Image.new("RGBA", (size, size), PANEL)
    lens(ImageDraw.Draw(master), size // 2, size // 2, size)
    master.save(ROOT / "sparecam-master.png")
    master.save(ROOT / "sparecam-1024.png")

    fg = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    lens(ImageDraw.Draw(fg), size // 2, size // 2, size)
    fg.save(ROOT / "sparecam-fg.png")

    Image.new("RGBA", (size, size), PANEL).save(ROOT / "sparecam-bg.png")
    print("wrote masters")


if __name__ == "__main__":
    main()
