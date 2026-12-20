"""Compile the original vector sources into native packaging assets.

Run with uv run --no-project --with cairosvg --with pillow render.py.
The installer builds consume the checked-in output with no graphics dependencies.
"""

import io
from pathlib import Path

import cairosvg
from PIL import Image

ROOT = Path(__file__).resolve().parent


def render(source, width, height):
    png = cairosvg.svg2png(bytestring=source.encode(), output_width=width,
                           output_height=height)
    return Image.open(io.BytesIO(png)).convert("RGBA")


icon = (ROOT / "open-desktop.svg").read_text()
sky = (ROOT / "dawn.svg").read_text()
# The Dock uses an inset, continuous-corner tile. The Windows mark fills
# the small taskbar slot with a tighter radius and a transparent margin.
mac = icon.replace('<rect x="4" y="4" width="120" height="120" rx="30"',
                   '<path d="M64 4C116 4 124 12 124 64S116 124 64 124 4 116 4 64 12 4 64 4Z"')
mac = mac.replace('<rect x="5" y="5" width="118" height="118" rx="29"',
                  '<path d="M64 5C115 5 123 13 123 64S115 123 64 123 5 115 5 64 13 5 64 5Z"')
mac = mac.replace('viewBox="0 0 128 128"', 'viewBox="-10 -10 148 148"')
windows = icon.replace('rx="30"', 'rx="21"').replace('rx="29"', 'rx="20"')
for platform, source in (("mac", mac), ("windows", windows), ("linux", icon)):
    folder = ROOT / platform
    folder.mkdir(exist_ok=True)
    master = render(source, 2048, 2048)
    sizes = [16, 24, 32, 48, 64, 96, 128, 256, 512]
    if platform == "mac":
        sizes = [16, 32, 64, 128, 256, 512, 1024]
    if platform == "windows":
        master.save(folder / "OpenDesktop.ico", sizes=[(n, n) for n in sizes if n <= 256])
    else:
        for size in sizes:
            master.resize((size, size), Image.Resampling.LANCZOS).save(folder / f"{size}.png")

render(sky, 1440, 920).convert("RGB").save(ROOT / "mac/dawn.png")
for name, width, height in (("welcome", 164, 314), ("header", 150, 57)):
    art = render(sky, width * 4, height * 4)
    side = (84 if name == "welcome" else 42) * 4
    art.alpha_composite(render(windows, side, side),
                        ((art.width - side) // 2, (50 if name == "welcome" else 7) * 4))
    art.convert("RGB").resize((width, height), Image.Resampling.LANCZOS).save(
        ROOT / f"windows/{name}.bmp")
