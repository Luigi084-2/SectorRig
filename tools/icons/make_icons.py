#!/usr/bin/env python3
"""Icons and splash screen of SectorRig, from the logo drawn by its author (docs/logo/sectorrig-logo.jpg).

    python3 tools/icons/make_icons.py      (needs Pillow)

The right half of the logo is the application icon (cut along its metal frame, transparent outside), the left half
the splash screen. Produces, in src/resources/:
    icons/sectorrig.png     256 x 256 (window icon, AppImage, Linux menus)
    icons/sectorrig.ico     Windows (16 to 256); under 48 pixels the frame is left out, to keep the drawing readable
    icons/sectorrig.icns    macOS (16 to 1024)
    images/splash.png       splash screen
"""
import os

from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ICONS = os.path.join(ROOT, "src", "resources", "icons")
IMAGES = os.path.join(ROOT, "src", "resources", "images")
LOGO = os.path.join(ROOT, "docs", "logo", "sectorrig-logo.jpg")

# In the logo, 1344 pixels wide.
FRAME = (796, 167, 1219, 589)      # the metal frame of the icon
RADIUS = 82
INSIDE = (826, 196, 1190, 560)     # the drawing within it
SPLASH = (30, 50, 645, 735)


def cut(logo, box, radius):
    """A rounded square of the logo, transparent outside."""
    k = logo.width / 1344
    img = logo.crop(tuple(round(v * k) for v in box)).resize((1024, 1024), Image.LANCZOS).convert("RGBA")
    mask = Image.new("L", (4096, 4096))
    ImageDraw.Draw(mask).rounded_rectangle((6, 6, 4089, 4089), radius=radius / (box[2] - box[0]) * 4096, fill=255)
    img.putalpha(mask.resize((1024, 1024), Image.LANCZOS))
    return img


def main():
    logo = Image.open(LOGO).convert("RGB")
    full, small = cut(logo, FRAME, RADIUS), cut(logo, INSIDE, 56)

    def at(size):
        return (small if size < 48 else full).resize((size, size), Image.LANCZOS)

    at(256).save(os.path.join(ICONS, "sectorrig.png"), optimize=True)
    sizes = [16, 24, 32, 48, 64, 128, 256]
    at(256).save(os.path.join(ICONS, "sectorrig.ico"), sizes=[(s, s) for s in sizes], append_images=[at(s) for s in sizes[:-1]])
    full.save(os.path.join(ICONS, "sectorrig.icns"))
    k = logo.width / 1344
    splash = logo.crop(tuple(round(v * k) for v in SPLASH))
    splash.resize((1000, round(1000 * splash.height / splash.width)), Image.LANCZOS).save(os.path.join(IMAGES, "splash.png"), optimize=True)
    print("[OK] icons and splash screen written in src/resources/")


if __name__ == "__main__":
    main()
