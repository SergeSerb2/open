# Lift: the mark and the daily look

Status: a proposal. Nothing here is in the app. The current icon and the current sidebar look did not change.

Recommended mark: **Two Gores**.

## The three marks

We made 80 rough marks (`sketches/`, 30 of them in the first round) and kept three. Each one starts from another idea.

| | Two Gores | Way Out | Flyaway |
|---|---|---|---|
| Idea | A letter. The O is two pieces of balloon cloth. The seam opens and the sun comes up. | A place. You are inside the balloon and look at the round way out. | A moment. The wind takes a flap of cloth and the sun is behind it. |
| Why it stays | It is the O, the opening, the sun and the balloon in one shape. | It is the first picture of the setup. | It is not a ring. It has no close neighbor in our search. |
| Weak point | It is a round O for a browser. A quick eye can connect it with a known red O. Orange around blue is also the color pair of another known browser. | A sunrise in a circle is common. At 16 px only a ring stays. | It has no letter. At 64 px it can look like a map. |

What we cut, and why:

- The mouth of the balloon from below: it became an eye with lashes.
- The O with a lid that lifts: it became a toy ball.
- Rings with a dot, straight rays, full color wheels, an O with a gap at the right.
- An oval opening in Two Gores: too near a known browser. The opening is now pointed.
- Two Gores on blue: it got lost between the many blue icons of a Dock. The tile is now flame, and the sky is in the opening.
- A gap around the sun in the one-color Two Gores: at 16 px it was a ring with a dot, and larger it was a slit eye. The sun now grows out of the foot.
- Shiny gradients: they looked cheap. The cloth is now flat facets.

### Similar marks

We compared the one-color marks, pixel by pixel, with 3,478 marks of the simple-icons 16.41.0 library (1.0 is the same picture).

| Mark | Closest | Note |
|---|---|---|
| Two Gores | 0.89, Laravel Horizon. Firefox 0.84, Opera 0.73, Chrome 0.66, Safari 0.62. All of these are round discs; the pointed opening is the difference. | The idea "O with a rising sun" is also in the 2008 Obama campaign logo. |
| Way Out | 0.92, Laravel Horizon. A generic "sunrise" icon 0.83 | Nearly the same picture in one color. The campaign logo is close too. |
| Flyaway | 0.67, LottieFiles | No close neighbor. |

This is a search, not legal clearance. A trademark check is still necessary.

### Drawings

- `svg/<mark>/icon-{16,32,64,128,512,1024}.svg`: 16, 32, 64 and 128 are separate drawings. 512 and 1024 share one. Small sizes lose folds and gradients and get a larger sun.
- `svg/<mark>/one-color-{16,32,1024}.svg`: one ink, no tile.
- `icons/Open-<mark>.icon`: layers for the icon tool of macOS. It makes the default, dark, clear and tinted looks.
- `mark3d.py`: each mark as an object above the clouds of the Lift scene (Blender).

macOS makes its small sizes from the `.icon` layers, not from our 16 px drawing. The drawing is for favicons, Windows and Linux.

## Colors

The roles and values are in `tokens.py`. `Desktop/webui/sidebar/tokens-lift.css` holds the same values. All contrast and color-blindness numbers are in [colors.md](colors.md).

- **Base:** ground, sail, ink, sky, on-sky, flame, sun. Sky is for "you can act here". Flame is for "this needs you". Sun is for "this is done".
- **Space colors:** eight cloths. The strong dye is for the setup, the film and the site. The app mixes it down to a pale or a dark cloth with the same math as `Desktop/src/open/space_theme.h`.
- **Text contrast:** the smallest value is 4.95:1 in the table and 4.80:1 on the real page (the Space name). The goal was 4.5:1.
- **Color blindness:** the dyes stay apart (6.0 or more). Some pale and dark cloths do not (1.6 at the lowest, dawn and lagoon). Thus a Space must always show its icon and its name too.

## Materials and motion

| Part | What it is | Why |
|---|---|---|
| Weave | One 24 px tile, drawn once per Space theme. It fades out at the top. | You feel cloth, but you do not read it. |
| Seam | The line between pinned and today tabs is a row of stitches. | A seam is where two cloths meet. |
| Active tab | A piece of sail (light), or a lighter cloth (dark). | It is the brightest thing in the sidebar. |
| Focus ring | 2 px, sky. At least 3.5:1 on each surface in the table. | It is the only blue line. |
| Space light | One warm glow, 300 ms, when a Space opens. | The burner lights the balloon for a moment. In dark mode it is a weak, deep flame. Quiet text stays at 4.5:1 or more on the cloth and on a hovered row. |
| Download lift | The icon rises 4 px and settles in 360 ms. | **Not wired.** The browser does not send `finished` yet. |

Nothing repeats, and nothing is longer than 400 ms. `prefers-reduced-motion` stops both motions.

## Type

| Use | Font | License |
|---|---|---|
| Brand headlines | Dela Gothic One | SIL Open Font License 1.1, "Copyright 2020 The Dela Gothic Project Authors" |
| Brand text | Instrument Sans | SIL Open Font License 1.1, "Copyright 2022 The Instrument Sans Project Authors" |
| Interface | The font of the system | Not shipped |

The license lets us ship both fonts in an app. The license text must ship with them. Dela Gothic One is 2.5 MB, so ship only the letters that we use. The font files are not in this repo.

## See it

Open `Desktop/webui/sidebar/demo.html?state=lift&brand=lift&theme=dark&side=right`. Without `brand=lift` the page does not load the new file. The app does not package it.

## Make it again

```sh
python3 brand/lift/marks.py                          # svg/
python3 brand/lift/icons.py                          # icons/
python3 brand/lift/tokens.py                         # the tables in colors.md
brand/lift/tools/export-png.sh <out>/png
brand/lift/tools/render-icons.sh <mac> <out>/apple   # needs Icon Composer
brand/lift/tools/render-3d.sh <mac> <out>/3d         # needs Blender
brand/lift/tools/shoot-day.sh <mac> <out>/day
python3 brand/lift/sheets.py <out> <fonts> <html>    # the sheets, then tools/shot.sh
```

`tools/shoot-states.mjs` takes the pictures of focus, light and lift. `tools/check-day.mjs` measures text contrast and frame times on the real page.

## Not checked

The real app window, 120 Hz, the toolbar next to the weave, Windows and Linux, the installed icon in a real Dock, and trademarks.
