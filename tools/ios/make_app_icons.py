#!/usr/bin/env python3
"""Cut the iPhone app icon sizes out of one source image.

  make_app_icons.py SOURCE.png [OUT_DIR]      (default OUT_DIR: ios/App/Resources)

The app bundle carries AppIcon60x60@2x.png (120 px) and AppIcon60x60@3x.png (180 px), which Info.plist names under
CFBundleIcons. iOS wants them opaque (no alpha), so the picture is flattened onto the app's dark background first; a picture that
is not square is centred on a square of that background (nothing is stretched or cropped).

To use your own picture as the icon: upload it as  ios/App/Resources/custom-icon.png  (1024 x 1024 is ideal). The CI build runs
this script on it before it builds the app, so nothing else has to be done. Needs Pillow (python3 -m pip install pillow).
"""
import os
import sys

from PIL import Image

SIZES = {"AppIcon60x60@2x.png": 120, "AppIcon60x60@3x.png": 180}
BACKGROUND = (10, 12, 18)  # 0x0A0C12, the app's background


def square_opaque(src):
    """The picture on an opaque, square canvas of the app's background colour."""
    rgba = src.convert("RGBA")
    side = max(rgba.size)
    flat = Image.new("RGB", (side, side), BACKGROUND)
    flat.paste(rgba, ((side - rgba.width) // 2, (side - rgba.height) // 2), mask=rgba.getchannel("A"))
    return flat


def main(argv):
    if len(argv) < 2 or argv[1] in ("-h", "--help"):
        print(__doc__)
        return 2
    try:
        src = Image.open(argv[1])
        src.load()
    except (OSError, ValueError) as e:
        print(f"error: {argv[1]} cannot be read as a picture: {e}", file=sys.stderr)
        return 1
    if min(src.size) < 180:
        print(f"error: the picture is too small ({src.width}x{src.height}); its short side must be at least 180 px, 1024 is ideal",
              file=sys.stderr)
        return 1
    out_dir = argv[2] if len(argv) > 2 else os.path.join(os.path.dirname(__file__), "..", "..", "ios", "App", "Resources")
    os.makedirs(out_dir, exist_ok=True)
    flat = square_opaque(src)
    for name, px in SIZES.items():
        path = os.path.join(out_dir, name)
        flat.resize((px, px), Image.LANCZOS).save(path, optimize=True)
        print(f"wrote {os.path.normpath(path)} ({px}x{px}, opaque)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
