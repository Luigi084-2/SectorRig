#!/usr/bin/env python3
"""Icons and splash screen of SectorRig (provisional logo).

    python3 tools/icons/make_icons.py      (needs rsvg-convert: librsvg2-tools / librsvg2-bin, Pillow, and the
                                            Montserrat font for the name on the splash screen)

The symbol is a ring cut in five sectors, one per instrument (guitar, bass, voice, keys, drums), around a sound
wave. Drawn here as vector shapes, so that every size is sharp. Produces, in src/resources/:
    icons/sectorrig-symbol.svg   symbol alone (transparent)
    icons/sectorrig.svg          application icon (symbol on its dark rounded square)
    icons/sectorrig.png          256 x 256 (window icon, AppImage, Linux menus)
    icons/sectorrig.ico          Windows (16 to 256)
    icons/sectorrig.icns         macOS (16 to 1024)
    images/splash.png            splash screen: the icon and the name
"""
import io
import math
import os
import subprocess

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ICONS = os.path.join(ROOT, "src", "resources", "icons")
IMAGES = os.path.join(ROOT, "src", "resources", "images")

TILE = "#14202b"
PAPER = "#f4f6f5"
SECTORS = ["#ff7a45", "#f5b83d", "#e5557a", "#3fb8a5", "#5b8def"]   # guitar, bass, voice, keys, drums


def sector(a0, a1, r0, r1, c=256):
    """A piece of ring between two angles (degrees, clockwise from the top) and two radii."""
    def p(r, a):
        a = math.radians(a)
        return f"{c + r * math.sin(a):.2f} {c - r * math.cos(a):.2f}"
    return f"M{p(r1, a0)} A{r1} {r1} 0 0 1 {p(r1, a1)} L{p(r0, a1)} A{r0} {r0} 0 0 0 {p(r0, a0)} Z"


def symbol_body():
    gap, step = 9, 72
    out = [f'<path d="{sector(i * step + gap / 2, (i + 1) * step - gap / 2, 140, 204)}" fill="{color}"/>'
           for i, color in enumerate(SECTORS)]
    for x, h in ((-76, 44), (-38, 112), (0, 176), (38, 92), (76, 36)):
        out.append(f'<rect x="{256 + x - 11}" y="{256 - h / 2}" width="22" height="{h}" rx="11" fill="WAVE"/>')
    return "\n  ".join(out)


def symbol_svg():
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 512 512" width="512" height="512">\n  '
            + symbol_body().replace("WAVE", TILE) + "\n</svg>\n")


def icon_svg():
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 512 512" width="512" height="512">\n'
            f'  <rect x="16" y="16" width="480" height="480" rx="108" fill="{TILE}"/>\n  '
            + symbol_body().replace("WAVE", PAPER) + "\n</svg>\n")


def splash_svg():
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1580 650" width="1580" height="650">\n'
            f'  <rect width="1580" height="650" fill="{PAPER}"/>\n'
            f'  <g transform="translate(110 115) scale(0.82)">{symbol_body().replace("WAVE", TILE)}</g>\n'
            f'  <text x="580" y="372" font-family="Montserrat" font-weight="800" font-size="150" fill="{TILE}">SectorRig</text>\n'
            "</svg>\n")


def render(svg, width, height):
    png = subprocess.run(["rsvg-convert", "-w", str(width), "-h", str(height)], input=svg.encode(), check=True,
                         capture_output=True).stdout
    return Image.open(io.BytesIO(png)).convert("RGBA")


def main():
    os.makedirs(ICONS, exist_ok=True)
    os.makedirs(IMAGES, exist_ok=True)
    for name, svg in (("sectorrig-symbol.svg", symbol_svg()), ("sectorrig.svg", icon_svg())):
        with open(os.path.join(ICONS, name), "w", encoding="utf-8", newline="\n") as f:
            f.write(svg)
    icon = icon_svg()
    big = render(icon, 256, 256)
    big.save(os.path.join(ICONS, "sectorrig.png"))
    sizes = [16, 24, 32, 48, 64, 128, 256]
    big.save(os.path.join(ICONS, "sectorrig.ico"), sizes=[(s, s) for s in sizes],
             append_images=[render(icon, s, s) for s in sizes[:-1]])
    render(icon, 1024, 1024).save(os.path.join(ICONS, "sectorrig.icns"))
    render(splash_svg(), 1580, 650).convert("RGB").save(os.path.join(IMAGES, "splash.png"), optimize=True)
    print("[OK] icons and splash screen written in src/resources/")


if __name__ == "__main__":
    main()
