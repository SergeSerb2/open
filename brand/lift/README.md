# Lift: the mark and the daily look

Lift is the look of Open Desktop: a hot-air balloon, its cloth, its stitches and its light. This folder holds the reasons, the numbers and the checks. The values are in `Desktop/webui/sidebar/tokens.css`.

## The mark

The mark is Twist: a hot-air balloon with flame and cream stripes that turn around it, leaning as it lifts off over soft clouds. It is our own 3D scene in `mark/twist.cpp`; `mark/make.py` makes every icon, installer picture and logo from it. Do not edit the output files by hand. Below 64 px it uses fewer, wider stripes and thicker ropes, or none at 16 px. Use `mark/one-color.svg` where only one color is possible, and `mark/one-color-small.svg` at small sizes. Keep the lean, the stripe direction and the colors.

## Colors

One file has the roles: `Desktop/webui/sidebar/tokens.css`. Every page that the browser draws loads it. Four roles have a native copy in `Desktop/src/open/space_theme.h`, for the views that paint the window. `tokens.py` stops if the two differ.

| Role | Use |
|---|---|
| `--open-window-bg` | The ground: a window with no Space color, the page of the Library and of Settings |
| `--open-sail` | What lies on the ground: cards, menus, toasts, the command bar |
| `--open-ink`, `--open-text`, `--open-text-quiet` | Text. Quiet text is 70 % ink. |
| `--open-sky`, `--open-on-sky` | You can act here: the main button, links, the focus ring |
| `--open-flame` | This needs you: a prompt, an error |
| `--open-sun`, `--open-on-sun` | Marked text, a paused download |

- **Space colors:** eight cloths with a name each, in `Desktop/webui/sidebar/cloths.ts`. A new Space gets one of them. A color that a person already has does not change.
- **Text contrast:** 4.5:1 or more on every surface. [colors.md](colors.md) has the table, and the lowest value over all other colors that a Space can have.
- **Color blindness:** some pale and dark cloths look alike to some people. Thus a Space always shows its icon and its name too. Without an icon it shows the first letter of the name.

## Materials and motion

| Part | What it is | Why |
|---|---|---|
| Weave | One 24 px tile over the sidebar. It does not move with the rows or with a swipe. Off with Increase Contrast and with Reduce Transparency. | You feel cloth, but you do not read it. |
| Seam | The line between pinned and today tabs is a row of stitches. | A seam is where two cloths meet. |
| Active tab | A piece of sail (light), or a lighter cloth (dark). | It is the brightest thing in the sidebar. |
| Focus ring | 2 px, sky. | One ring for every control. |
| Space light | One warm glow, 300 ms, after a Space has opened and rests for 200 ms. A new swipe ends it. Off with Reduce Motion. | The burner lights the balloon for a moment. |

Nothing repeats, and nothing runs when the window is idle. Do not add a second palette to a page: use a role, or add a role to `tokens.css`.

## Type

| Use | Font | License |
|---|---|---|
| Brand headlines | Dela Gothic One | SIL Open Font License 1.1, "Copyright 2020 The Dela Gothic Project Authors" |
| Brand text | Instrument Sans | SIL Open Font License 1.1, "Copyright 2022 The Instrument Sans Project Authors" |
| Interface | The font of the system | Not shipped |

The license lets us ship both fonts in an app. The license text must ship with them. Dela Gothic One is 2.5 MB, so ship only the letters that we use. The font files are not in this repo.

## Check it

```sh
export CHROME=<Chrome for Testing> CHROME_ARGS=--headless=new
python3 brand/lift/tokens.py                             # native copy, contrast, color blindness (the text of colors.md)
node brand/lift/tools/surfaces.mjs <out> --jobs 8        # a picture of every surface, and the contrast of every text on it
node brand/lift/tools/calm.mjs                           # the light, the weave and the frame times of a swipe
python3 brand/lift/sheets.py <before> <after> <out>      # before and after, side by side
```

`surfaces.mjs --web <dir>` takes the pages of another tree, so you can make the "before" pictures. To see the sidebar in a browser, build it (`Desktop/webui/sidebar/README.md`) and open `demo.html?state=cloths&theme=dark`.

These checks use the real pages, but not the real app window.
