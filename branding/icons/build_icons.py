#!/usr/bin/env python3
"""Render SpareCam SVG masters into Android / Windows / macOS / README assets."""

from __future__ import annotations

import shutil
import subprocess
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent
REPO = ROOT.parents[1]
RSVG = shutil.which("rsvg-convert") or "/opt/homebrew/bin/rsvg-convert"
MAGICK = shutil.which("magick") or shutil.which("convert") or "/opt/homebrew/bin/magick"
ICONUTIL = shutil.which("iconutil") or "/usr/bin/iconutil"


def render(svg: Path, out: Path, size: int) -> None:
    out.parent.mkdir(parents=True, exist_ok=True)
    subprocess.check_call(
        [RSVG, "-w", str(size), "-h", str(size), str(svg), "-o", str(out)],
    )


def flatten_on(bg: tuple[int, int, int, int], src: Path, dst: Path, size: int | None = None) -> None:
    im = Image.open(src).convert("RGBA")
    if size is not None and im.size != (size, size):
        im = im.resize((size, size), Image.Resampling.LANCZOS)
    canvas = Image.new("RGBA", im.size, bg)
    canvas.alpha_composite(im)
    canvas.convert("RGB").save(dst)
    # keep RGBA masters where needed
    if dst.suffix.lower() == ".png" and "master" in dst.name or "1024" in dst.name or dst.name.startswith("sparecam-"):
        pass


def write_ico(src_png: Path, dst: Path) -> None:
    sizes = [16, 32, 48, 256]
    base = Image.open(src_png).convert("RGBA")
    # ImageMagick builds a reliable multi-size ICO.
    with tempfile.TemporaryDirectory() as tmp:
        paths = []
        for s in sizes:
            p = Path(tmp) / f"icon_{s}.png"
            base.resize((s, s), Image.Resampling.LANCZOS).save(p)
            paths.append(str(p))
        subprocess.check_call([MAGICK, *paths, str(dst)])


def write_icns(src_png: Path, dst: Path) -> None:
    with tempfile.TemporaryDirectory() as tmp:
        iconset = Path(tmp) / "SpareCam.iconset"
        iconset.mkdir()
        mapping = {
            16: ["icon_16x16.png"],
            32: ["icon_16x16_2x.png", "icon_32x32.png"],
            64: ["icon_32x32_2x.png"],
            128: ["icon_128x128.png"],
            256: ["icon_128x128_2x.png", "icon_256x256.png"],
            512: ["icon_256x256_2x.png", "icon_512x512.png"],
            1024: ["icon_512x512_2x.png"],
        }
        rename = {
            "icon_16x16_2x.png": "diana.k@example.org",
            "icon_32x32_2x.png": "ivan.p@example.net",
            "icon_128x128_2x.png": "wendy.h@example.net",
            "icon_256x256_2x.png": "wendy.h@example.net",
            "icon_512x512_2x.png": "walt.e@example.net",
        }
        base = Image.open(src_png).convert("RGBA")
        for size, names in mapping.items():
            resized = base.resize((size, size), Image.Resampling.LANCZOS)
            for name in names:
                path = iconset / name
                resized.save(path)
                if name in rename:
                    path.rename(iconset / rename[name])
        subprocess.check_call([ICONUTIL, "-c", "icns", str(iconset), "-o", str(dst)])


def preview_sheet(master: Path, out: Path) -> None:
    """Several sizes on one sheet for the PR."""
    base = Image.open(master).convert("RGBA")
    sizes = [256, 128, 64, 48, 32, 16]
    pad = 24
    label_h = 28
    cell = 256
    width = pad + len(sizes) * (cell + pad)
    height = pad + cell + label_h + pad + 64 + pad
    sheet = Image.new("RGBA", (width, height), (245, 245, 245, 255))
    draw = ImageDraw.Draw(sheet)
    x = pad
    for s in sizes:
        tile = Image.new("RGBA", (cell, cell), (20, 20, 20, 255))
        icon = base.resize((s, s), Image.Resampling.LANCZOS)
        ox = (cell - s) // 2
        oy = (cell - s) // 2
        tile.alpha_composite(icon, (ox, oy))
        sheet.alpha_composite(tile, (x, pad))
        draw.text((x + 8, pad + cell + 4), f"{s}px", fill=(10, 10, 10, 255))
        x += cell + pad
    # tiny row on dark + light
    y = pad + cell + label_h + pad
    for i, s in enumerate([32, 16]):
        icon = base.resize((s, s), Image.Resampling.LANCZOS)
        for j, bg in enumerate([(20, 20, 20, 255), (255, 255, 255, 255)]):
            box = Image.new("RGBA", (48, 48), bg)
            box.alpha_composite(icon, ((48 - s) // 2, (48 - s) // 2))
            sheet.alpha_composite(box, (pad + (i * 2 + j) * 56, y))
    sheet.convert("RGB").save(out)


def android_mipmaps(master: Path) -> None:
    res = REPO / "android" / "app" / "src" / "main" / "res"
    dens = {
        "mipmap-mdpi": 48,
        "mipmap-hdpi": 72,
        "mipmap-xhdpi": 96,
        "mipmap-xxhdpi": 144,
        "mipmap-xxxhdpi": 192,
    }
    base = Image.open(master).convert("RGBA")
    for folder, size in dens.items():
        out = res / folder / "ic_launcher.png"
        out.parent.mkdir(parents=True, exist_ok=True)
        base.resize((size, size), Image.Resampling.LANCZOS).save(out)

    # Adaptive layers (full-bleed 108dp ≈ xxxhdpi 432 for drawable)
    fg = ROOT / "sparecam-fg.png"
    bg = ROOT / "sparecam-bg.png"
    drawable = res / "drawable"
    Image.open(fg).convert("RGBA").resize((432, 432), Image.Resampling.LANCZOS).save(
        drawable / "ic_launcher_foreground.png"
    )
    # Solid colour background via XML only (avoid PNG/XML name clash).
    (drawable / "ic_launcher_background.xml").write_text(
        """<?xml version="1.0" encoding="utf-8"?>
<shape xmlns:android="http://schemas.android.com/apk/res/android" android:shape="rectangle">
    <solid android:color="#141414" />
</shape>
""",
        encoding="utf-8",
    )
    _ = bg  # bg PNG kept in branding/ for README; adaptive uses XML colour
    # Monochrome themed icon (API 33+)
    mono = ROOT / "sparecam-mono.png"
    Image.open(mono).convert("RGBA").resize((432, 432), Image.Resampling.LANCZOS).save(
        drawable / "ic_launcher_monochrome.png"
    )
    anydpi = res / "mipmap-anydpi-v26"
    anydpi.mkdir(parents=True, exist_ok=True)
    (anydpi / "ic_launcher.xml").write_text(
        """<?xml version="1.0" encoding="utf-8"?>
<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">
    <background android:drawable="@drawable/ic_launcher_background" />
    <foreground android:drawable="@drawable/ic_launcher_foreground" />
    <monochrome android:drawable="@drawable/ic_launcher_monochrome" />
</adaptive-icon>
""",
        encoding="utf-8",
    )


def macos_appicon(master: Path) -> None:
    assets = REPO / "macos" / "SpareCam" / "Assets.xcassets" / "AppIcon.appiconset"
    assets.mkdir(parents=True, exist_ok=True)
    base = Image.open(master).convert("RGBA")
    # Universal macOS icon set entries
    entries = [
        (16, "icon_16.png"),
        (32, "icon_32.png"),
        (64, "icon_64.png"),
        (128, "icon_128.png"),
        (256, "icon_256.png"),
        (512, "icon_512.png"),
        (1024, "icon_1024.png"),
    ]
    contents = {
        "images": [],
        "info": {"author": "sparecam", "version": 1},
    }
    for size, name in entries:
        base.resize((size, size), Image.Resampling.LANCZOS).save(assets / name)
        contents["images"].append(
            {
                "filename": name,
                "idiom": "mac",
                "scale": "1x" if size != 32 and size != 64 and size != 256 and size != 512 else "1x",
                "size": f"{size}x{size}" if size <= 512 else "512x512",
            }
        )
    # Proper Contents.json for macOS
    contents = {
        "images": [
            {"filename": "icon_16.png", "idiom": "mac", "scale": "1x", "size": "16x16"},
            {"filename": "icon_32.png", "idiom": "mac", "scale": "2x", "size": "16x16"},
            {"filename": "icon_32.png", "idiom": "mac", "scale": "1x", "size": "32x32"},
            {"filename": "icon_64.png", "idiom": "mac", "scale": "2x", "size": "32x32"},
            {"filename": "icon_128.png", "idiom": "mac", "scale": "1x", "size": "128x128"},
            {"filename": "icon_256.png", "idiom": "mac", "scale": "2x", "size": "128x128"},
            {"filename": "icon_256.png", "idiom": "mac", "scale": "1x", "size": "256x256"},
            {"filename": "icon_512.png", "idiom": "mac", "scale": "2x", "size": "256x256"},
            {"filename": "icon_512.png", "idiom": "mac", "scale": "1x", "size": "512x512"},
            {"filename": "icon_1024.png", "idiom": "mac", "scale": "2x", "size": "512x512"},
        ],
        "info": {"author": "sparecam", "version": 1},
    }
    import json

    (assets / "Contents.json").write_text(json.dumps(contents, indent=2) + "\n", encoding="utf-8")

    # Menu-bar template (mono, template-ready)
    template_dir = REPO / "macos" / "SpareCam" / "Assets.xcassets" / "MenuBarIcon.imageset"
    template_dir.mkdir(parents=True, exist_ok=True)
    mono = Image.open(ROOT / "sparecam-mono.png").convert("RGBA")
    for scale, size, name in [(1, 18, "menu_18.png"), (2, 36, "menu_36.png"), (3, 54, "menu_54.png")]:
        mono.resize((size, size), Image.Resampling.LANCZOS).save(template_dir / name)
    (template_dir / "Contents.json").write_text(
        json.dumps(
            {
                "images": [
                    {"filename": "menu_18.png", "idiom": "universal", "scale": "1x"},
                    {"filename": "menu_36.png", "idiom": "universal", "scale": "2x"},
                    {"filename": "menu_54.png", "idiom": "universal", "scale": "3x"},
                ],
                "info": {"author": "sparecam", "version": 1},
                "properties": {"template-rendering-intent": "template"},
            },
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )


def main() -> None:
    dark_svg = ROOT / "sparecam-icon.svg"
    light_svg = ROOT / "sparecam-icon-light.svg"
    fg_svg = ROOT / "sparecam-fg.svg"
    bg_svg = ROOT / "sparecam-bg.svg"
    mono_svg = ROOT / "sparecam-icon-mono.svg"

    render(dark_svg, ROOT / "sparecam-master.png", 1024)
    render(dark_svg, ROOT / "sparecam-1024.png", 1024)
    render(fg_svg, ROOT / "sparecam-fg.png", 1024)
    render(bg_svg, ROOT / "sparecam-bg.png", 1024)
    render(light_svg, ROOT / "sparecam-light.png", 1024)
    render(mono_svg, ROOT / "sparecam-mono.png", 1024)

    # Post-process mono: treat near-white as transparent for template use
    mono = Image.open(ROOT / "sparecam-mono.png").convert("RGBA")
    pixels = mono.load()
    w, h = mono.size
    for y in range(h):
        for x in range(w):
            r, g, b, a = pixels[x, y]
            if r > 200 and g > 200 and b > 200:
                pixels[x, y] = (0, 0, 0, 0)
            elif a > 0:
                # force pure black for template
                pixels[x, y] = (0, 0, 0, a if (r + g + b) < 500 else 0)
    mono.save(ROOT / "sparecam-mono.png")

    write_ico(ROOT / "sparecam-master.png", ROOT / "SpareCam.ico")
    write_icns(ROOT / "sparecam-master.png", ROOT / "SpareCam.icns")
    shutil.copy2(ROOT / "SpareCam.ico", REPO / "windows" / "src" / "SpareCam.App" / "SpareCam.ico")
    shutil.copy2(ROOT / "SpareCam.icns", REPO / "macos" / "SpareCam" / "Resources" / "SpareCam.icns")

    android_mipmaps(ROOT / "sparecam-master.png")
    macos_appicon(ROOT / "sparecam-master.png")

    # README / docs screenshot
    docs = REPO / "docs" / "screenshots"
    docs.mkdir(parents=True, exist_ok=True)
    Image.open(ROOT / "sparecam-master.png").convert("RGBA").resize(
        (256, 256), Image.Resampling.LANCZOS
    ).save(docs / "icon.png")

    preview = ROOT / "sparecam-icon-preview.png"
    preview_sheet(ROOT / "sparecam-master.png", preview)
    print("wrote masters, ico, icns, android, macos, preview")


if __name__ == "__main__":
    main()
