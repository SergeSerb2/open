#!/usr/bin/env python3
"""Make every file of the mark: icons, installer pictures and vectors.

    uv run --no-project --with pillow brand/lift/mark/make.py [--build DIR] [--samples N]

Needs a C++20 compiler and the font Liberation Sans. twist.cpp renders the layers;
everything else is cut from them here. It takes a few minutes. With --build the
rendered layers stay in DIR and the next run uses them again.
"""
import argparse
import functools
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from PIL import Image, ImageChops, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
DESKTOP = HERE.parents[2] / "Desktop"
OUT = DESKTOP / "tools/installers/branding"
LANCZOS = Image.Resampling.LANCZOS

FLAME, CLOTH, WICKER, BAND, INK = "#f4511a", "#fff1d8", "#c07a35", "#a8501c", "#231a12"
MORNING = ("#1450b4", "#4f97e4", "#ffdcae")  # from the top to the horizon
NIGHT = ("#060d26", "#12285c", "#5b4a78")
GRAY = ("#101010", "#2a2a2a", "#6e6e6e")  # clear and tinted: darker than the flame stripes

# The three drawings. The renderer picks its own details from the same sizes.
LARGE, SMALL, TINY = 512, 48, 16


def look_for(size):
    return LARGE if size >= 64 else SMALL if size >= 24 else TINY


# --------------------------------------------------------------- the picture

def linear(color):
    channels = (int(color[i:i + 2], 16) / 255 for i in (1, 3, 5))
    return [c / 12.92 if c <= .04045 else ((c + .055) / 1.055) ** 2.4 for c in channels]


def srgb(color):
    return tuple(round(255 * (12.92 * c if c <= .0031308 else 1.055 * c ** (1 / 2.4) - .055)) for c in color)


def sky_color(t, colors=MORNING):
    """t runs from 0 at the top to 1 at the horizon."""
    a, b, c = map(linear, colors)
    a, b, t = (a, b, t * 2) if t < .5 else (b, c, t * 2 - 1)
    t = t * t * (3 - 2 * t)
    return srgb([p + (q - p) * t for p, q in zip(a, b)])


def sky(width, height, colors=MORNING):
    column = Image.new("RGBA", (1, height))
    for y in range(height):
        column.putpixel((0, y), sky_color((y + .5) / height, colors) + (255,))
    return column.resize((width, height), Image.Resampling.NEAREST)


class Renderer:
    def __init__(self, build, samples):
        self.build, self.samples = build, samples
        self.program = build / "twist"
        subprocess.run(["c++", "-Ofast", "-march=native", "-std=c++20", "-pthread", "-Wall",
                        HERE / "twist.cpp", "-o", self.program], check=True)
        self.profile = [float(r) for r in subprocess.check_output([self.program, "profile"]).split()]

    @functools.cache
    def layer(self, name, look=LARGE):
        pixels = 1440 if name == "sea" else 1024 if look == LARGE else 512
        samples = max(8, self.samples // {512: 6, 1024: 1, 1440: 3}[pixels])  # small icons average many pixels
        raw = self.build / f"{name}-{look}-{pixels}-{samples}.rgba"
        if not raw.exists():
            part = raw.with_suffix(".part")
            subprocess.run(["nice", self.program, name, str(look), str(pixels), str(samples), part], check=True)
            part.replace(raw)
        return Image.frombytes("RGBA", (pixels, pixels), raw.read_bytes())

    @functools.cache
    def picture(self, look=LARGE):
        """The whole square picture, without corners."""
        pixels = self.layer("balloon", look).width
        art = sky(pixels, pixels)
        for name in ("clouds", "balloon", "front"):
            art.alpha_composite(self.layer(name, look))
        return art


# The continuous corner of macOS in units of its radius, measured from the corner
# along the first edge and the second edge. IconServices puts a gray tile behind
# an icon with any other outline.
CORNER = [(1.52866, 0), (1.08849, 0), (.86841, 0), (.63149, .07491), (.37282, .16906),
          (.16906, .37282), (.07491, .63149), (0, .86841), (0, 1.08849), (0, 1.52866)]


def bezier(a, b, c, d, steps=16):
    for i in range(steps):
        t = i / steps
        yield tuple((1 - t) ** 3 * p + 3 * (1 - t) ** 2 * t * q + 3 * (1 - t) * t * t * r + t ** 3 * s
                    for p, q, r, s in zip(a, b, c, d))


def tile_corners(inset, size, radius):
    """Four corners of ten control points each, clockwise from the top right."""
    a, b = inset, inset + size
    for corner, along, down in (((b, a), (-1, 0), (0, 1)), ((b, b), (0, -1), (-1, 0)),
                                ((a, b), (1, 0), (0, -1)), ((a, a), (0, 1), (1, 0))):
        yield [tuple(corner[i] + radius * (u * along[i] + v * down[i]) for i in (0, 1)) for u, v in CORNER]


@functools.cache
def tile_mask(canvas, inset, size, radius):
    scale = 4
    points = [p for c in tile_corners(inset, size, radius) for i in (0, 3, 6) for p in bezier(*c[i:i + 4])]
    mask = Image.new("L", (canvas * scale, canvas * scale))
    ImageDraw.Draw(mask).polygon([(x * scale, y * scale) for x, y in points], fill=255)
    return mask.resize((canvas, canvas), Image.Resampling.BOX)


# inset and corner radius on a 1024 px canvas
TILES = {"mac": (100, 185.4), "linux": (32, 225), "windows": (32, 168)}


def icon(renderer, platform, size):
    look = look_for(size)
    inset, radius = TILES[platform]
    side = 1024 - 2 * inset
    art = Image.new("RGBA", (1024, 1024))
    art.paste(renderer.picture(look).resize((side, side), LANCZOS), (inset, inset))
    mask = tile_mask(1024, inset, side, radius)
    if look == LARGE:  # a thin light edge
        inner = tile_mask(1024, inset + 3.5, side - 7, radius - 3.5)
        glint = Image.new("L", (1, 1024))
        for y in range(1024):
            t = (y - inset) / side
            glint.putpixel((0, y), round(255 * (.55 - .47 * t / .35 if t < .35 else .08 + .14 * (t - .35) / .65)))
        edge = ImageChops.multiply(ImageChops.subtract(mask, inner), glint.resize((1024, 1024)))
        white = Image.new("RGBA", (1024, 1024), "white")
        white.putalpha(edge)
        art.alpha_composite(white)
    art.putalpha(mask)
    return art.resize((size, size), LANCZOS)


def view(renderer, width, height, clouds, sink, balloon=None):
    """A picture without a tile. clouds: width of the clouds, which sink below the lower edge.
    balloon: size, x, y."""
    art = sky(width, height)
    sea = renderer.layer("sea").resize((clouds, clouds), LANCZOS)
    art.paste(sea, ((width - clouds) // 2, height - clouds + sink), sea)
    if balloon:
        size, x, y = balloon
        layer = renderer.layer("balloon").resize((size, size), LANCZOS)
        art.paste(layer, (x, y), layer)
    return art.convert("RGB")


# --------------------------------------------------------------- the vectors

class Drawing:
    """The outlines of the balloon, from the same numbers as the renderer (struct Look)."""
    LEAN, TWIST, MOUTH, HEM = -.24, .62, .29, -1.2

    def __init__(self, profile, gores, yaw, rope, basket, drop, zoom, x, y):
        self.profile, self.gores, self.yaw = profile, gores, yaw
        self.rope, self.basket, self.drop = rope, basket, drop
        self.zoom, self.x, self.y = zoom, x, y

    def point(self, x, y):
        c, s = math.cos(self.LEAN), math.sin(self.LEAN)
        x, y = c * x - s * y, s * x + c * y
        return (512 + (x - self.x) / self.zoom * 512, 512 - (y - self.y) / self.zoom * 512)

    def seam(self, k):
        """The visible part of seam k, from the crown to the mouth, as Bezier curves."""
        end = math.pi - math.atan2(self.MOUTH, 1.2)

        def at(polar):
            angle = k / self.gores * 2 * math.pi - self.yaw - self.TWIST * (polar - 1.2)
            angle = max(-math.pi / 2, min(math.pi / 2, angle))
            f = polar / math.pi * 1024
            i = min(1023, int(f))
            r = self.profile[i] + (self.profile[i + 1] - self.profile[i]) * (f - i)
            return self.point(r * math.sin(polar) * math.sin(angle), r * math.cos(polar))

        n = 14
        step = end / n
        knots = [at(i * step) for i in range(n + 1)]

        def slope(i):
            a, b = max(0, i * step - .01), min(end, i * step + .01)
            return tuple((q - p) / (b - a) * step / 3 for p, q in zip(at(a), at(b)))
        return knots, [slope(i) for i in range(n + 1)]

    def stripes(self):
        """(is flame, path) of each visible stripe."""
        for k in range(-self.gores, self.gores):
            (a, da), (b, db) = self.seam(k), self.seam(k + 1)
            if max(math.dist(p, q) for p, q in zip(a, b)) < 1:
                continue
            path = "M" + pt(a[0]) + curve(a, da) + "L" + pt(b[-1])
            path += curve(b[::-1], [(-x, -y) for x, y in db[::-1]]) + "Z"
            yield k % 2 == 0, path

    def outline(self):
        (a, da), (b, db) = self.seam(-99), self.seam(99)
        return "M" + pt(a[0]) + curve(a, da) + "L" + pt(b[-1]) + curve(b[::-1], [(-x, -y) for x, y in db[::-1]]) + "Z"

    def ropes(self):
        w = self.basket * 1.05
        return [f"M{pt(self.point(s * self.MOUTH * t, self.HEM))}L{pt(self.point(s * w * t, -self.drop))}"
                for s in (-1, 1) for t in ((.88, .36) if self.rope < .04 else (.80,))]

    def hem(self):
        return f"M{pt(self.point(-self.MOUTH, self.HEM))}L{pt(self.point(self.MOUTH, self.HEM))}"

    def rim(self):
        w = self.basket * 1.16
        return f"M{pt(self.point(-w, -self.drop))}L{pt(self.point(w, -self.drop))}"

    def body(self):
        w, h, r = self.basket * 1.14, self.basket * 1.42, .05
        top, foot = -self.drop, -self.drop - h
        at = lambda x, y: pt(self.point(x, y))
        return (f"M{at(-w, top)}L{at(w, top)}L{at(w * .84 + .02, foot + r)}Q{at(w * .84, foot)} {at(w * .84 - r, foot)}"
                f"L{at(-w * .84 + r, foot)}Q{at(-w * .84, foot)} {at(-w * .84 - .02, foot + r)}Z")

    def width(self, units):
        return round(units / self.zoom * 512, 1)


def pt(p):
    return f"{p[0]:.1f} {p[1]:.1f}"


def curve(knots, slopes):
    out = ""
    for (p, d), (q, e) in zip(zip(knots, slopes), zip(knots[1:], slopes[1:])):
        out += f"C{pt((p[0] + d[0], p[1] + d[1]))} {pt((q[0] - e[0], q[1] - e[1]))} {pt(q)}"
    return out


def svg(body, title="Open Desktop"):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="1024" height="1024" viewBox="0 0 1024 1024">\n'
            f"<title>{title}</title>\n{body}\n</svg>\n")


def line(path, color, width, cap="round"):
    return f'<path d="{path}" fill="none" stroke="{color}" stroke-width="{width}" stroke-linecap="{cap}"/>'


def fill(path, color):
    return f'<path d="{path}" fill="{color}"/>'


def one_color(d):
    """Ink on nothing. The flame stripes are ink, the cloth is open."""
    ink = "currentColor"
    parts = [fill(path, ink) for flame, path in d.stripes() if flame]
    parts.append(f'<path d="{d.outline()}" fill="none" stroke="{ink}" stroke-width="{d.width(.05)}" stroke-linejoin="round"/>')
    parts += [line(d.hem(), ink, d.width(.085))]
    parts += [line(path, ink, d.width(max(d.rope, .022) * 2), "butt") for path in d.ropes()]
    parts += [line(d.rim(), ink, d.width(.13)), fill(d.body(), ink)]
    return svg(f'<g color="{INK}">\n' + "\n".join(parts) + "\n</g>")


# The clouds of the vector: x, y, radius in the units of the renderer.
CLOUDS = [(-1.12, -2.12, .50), (-.66, -2.24, .38), (-1.60, -2.32, .44), (-.20, -2.34, .40),
          (.80, -2.06, .56), (1.30, -2.20, .44), (.30, -2.30, .40), (1.78, -2.44, .42)]


def full_color(d):
    """A flat drawing for the places that take only SVG."""
    inset, radius = TILES["linux"]
    corners = list(tile_corners(inset, 1024 - 2 * inset, radius))
    tile = "M" + "L".join(pt(c[0]) + "".join("C" + " ".join(map(pt, c[i:i + 3])) for i in (1, 4, 7)) for c in corners) + "Z"
    stops = "".join(f'<stop offset="{i / 8}" stop-color="#{"%02x%02x%02x" % sky_color(i / 8)}"/>' for i in range(9))
    puffs = "".join(f'<circle cx="{512 + (x - d.x) / d.zoom * 512:.0f}" cy="{512 - (y - d.y) / d.zoom * 512:.0f}" '
                    f'r="{r / d.zoom * 512:.0f}"/>' for x, y, r in CLOUDS)
    parts = [f'<defs><linearGradient id="sky" x2="0" y2="1">{stops}</linearGradient>',
             '<linearGradient id="cloud" x2=".25" y2="1"><stop stop-color="#fff"/><stop offset="1" stop-color="#d9d9f2"/></linearGradient>',
             '<radialGradient id="light" cx=".34" cy=".28" r=".85"><stop stop-color="#fff" stop-opacity=".20"/>'
             '<stop offset=".4" stop-color="#fff" stop-opacity="0"/><stop offset="1" stop-color="#5a1f10" stop-opacity=".34"/></radialGradient>',
             f'<clipPath id="tile"><path d="{tile}"/></clipPath></defs>',
             f'<g clip-path="url(#tile)"><path fill="url(#sky)" d="M0 0h1024v1024H0z"/><g fill="url(#cloud)">{puffs}</g>']
    parts += [line(path, "#f3e4ca", d.width(d.rope * 2)) for path in d.ropes()]
    parts += [fill(path, FLAME if flame else CLOTH) for flame, path in d.stripes()]
    parts += [fill(d.outline(), "url(#light)"), line(d.hem(), "#f7ead2", d.width(.07))]
    parts += [fill(d.body(), WICKER), line(d.rim(), BAND, d.width(.11)), "</g>"]
    return svg("\n".join(parts))


# ----------------------------------------------------------------- the files

def tint(layer, color, amount):
    """Multiply a layer with a color, for the dark look."""
    alpha = layer.getchannel("A")
    dark = ImageChops.multiply(layer.convert("RGB"), Image.new("RGB", layer.size, color))
    out = Image.blend(layer.convert("RGB"), dark, amount).convert("RGBA")
    out.putalpha(alpha)
    return out


def icon_composer(renderer, folder):
    """The layered icon of macOS 26. actool makes the dark, clear and tinted looks from it."""
    if folder.exists():
        shutil.rmtree(folder)
    assets = folder / "Assets"
    assets.mkdir(parents=True)
    sky(1024, 1024).convert("RGB").save(assets / "sky.png")
    sky(1024, 1024, NIGHT).convert("RGB").save(assets / "sky-dark.png")
    sky(1024, 1024, GRAY).convert("RGB").save(assets / "sky-tinted.png")
    groups = []
    for name in ("front", "balloon", "clouds", "sky"):
        if name != "sky":
            layer = renderer.layer(name)
            layer.save(assets / f"{name}.png", optimize=True)
            shade = ("#fff4ee", 1) if name == "balloon" else ("#5a6da8", 1)
            tint(layer, *shade).save(assets / f"{name}-dark.png", optimize=True)
        images = [{"value": f"{name}.png"}, {"appearance": "dark", "value": f"{name}-dark.png"}]
        if name == "sky":
            images.append({"appearance": "tinted", "value": "sky-tinted.png"})
        groups.append({
            "layers": [{"glass": False, "name": name, "image-name-specializations": images}],
            "shadow": {"kind": "none", "opacity": 0}, "specular": False,
            "translucency": {"enabled": False, "value": 0}})
    top, bottom = (",".join(f"{c / 255:.5f}" for c in sky_color(t)) for t in (0, 1))
    document = {
        "fill": {"linear-gradient": [f"srgb:{top},1.00000", f"srgb:{bottom},1.00000"],
                 "orientation": {"start": {"x": .5, "y": 0}, "stop": {"x": .5, "y": 1}}},
        "groups": groups, "supported-platforms": {"squares": "shared"}}
    (folder / "icon.json").write_text(json.dumps(document, indent=2) + "\n")


def wordmarks(renderer):
    """Chromium uses two sizes, each for light and dark pages. The text is artwork, so no page needs the font."""
    font = subprocess.check_output(["fc-match", "-f", "%{file}", "Liberation Sans:bold"], text=True)
    for width, height, size in ((97, 22, 10.5), (171, 32, 20)):
        for color, suffix in ((INK, ""), ("#ffffff", "-white")):
            for scale in (1, 2):
                w, h = width * scale, height * scale
                art = Image.new("RGBA", (w * 4, h * 4))
                ImageDraw.Draw(art).text(((height + 2) * scale * 4, (height / 2 + size * .34) * scale * 4), "Open Desktop",
                                         fill=color, font=ImageFont.truetype(font, size * scale * 4), anchor="ls")
                art = art.resize((w, h), LANCZOS)
                art.alpha_composite(icon(renderer, "linux", h))
                art.save(OUT / f"{w}x{h}{suffix}.png", optimize=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", type=Path)
    parser.add_argument("--samples", type=int, default=600)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temporary:
        build = args.build or Path(temporary)
        build.mkdir(parents=True, exist_ok=True)
        write(Renderer(build.resolve(), args.samples))


def write(renderer):
    for platform, sizes in (("mac", (16, 32, 64, 128, 256, 512, 1024)),
                            ("linux", (16, 24, 32, 48, 64, 96, 128, 256, 512))):
        (OUT / platform).mkdir(exist_ok=True)
        for size in sizes:
            icon(renderer, platform, size).save(OUT / platform / f"{size}.png", optimize=True)
    frames = [icon(renderer, "windows", n) for n in (256, 128, 96, 64, 48, 32, 24, 16)]
    frames[0].save(OUT / "windows/OpenDesktop.ico", sizes=[f.size for f in frames], append_images=frames[1:])
    icon_composer(renderer, OUT / "mac/OpenDesktop.icon")

    view(renderer, 1440, 920, 1440, 150).save(OUT / "mac/dawn.png", optimize=True)
    view(renderer, 656, 1256, 900, 60, (840, -100, 290)).resize((164, 314), LANCZOS).save(OUT / "windows/welcome.bmp")
    view(renderer, 600, 228, 620, 90, (232, 184, 0)).resize((150, 57), LANCZOS).save(OUT / "windows/header.bmp")
    wordmarks(renderer)
    icon(renderer, "linux", 160).save(DESKTOP / "webui/sidebar/mark.png", optimize=True)

    large = Drawing(renderer.profile, 10, .35, .026, .30, 1.66, 1.73, .03, -.52)
    small = Drawing(renderer.profile, 8, .42, .045, .34, 1.62, 1.66, .02, -.50)
    (HERE / "one-color.svg").write_text(one_color(large))
    (HERE / "one-color-small.svg").write_text(one_color(small))
    (OUT / "open-desktop.svg").write_text(full_color(large))
    icons = [icon(renderer, "linux", n) for n in (48, 32, 16)]
    icons[0].save(HERE / "favicon.ico", sizes=[i.size for i in icons], append_images=icons[1:])


if __name__ == "__main__":
    main()
