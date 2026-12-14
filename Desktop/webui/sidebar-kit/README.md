# Sidebar style kit

Static style kit for the Open Desktop sidebar WebUI. It renders the sidebar of
the reference (Zen 1.26b, Linux, 186px sidebar, one Space) in five states, each
in light and dark, and each a copy of one reference capture
(`Desktop/tools/zen-capture/README.md`). It is the visual base for the
privileged sidebar WebUI (`docs/desktop/ARCHITECTURE.md` §3).

| `?state=` | Capture | Rows |
| --- | --- | --- |
| `default` | `default`, `default-dark` | Tabs Notes, Home (selected) |
| `essentials` | `essentials`, `essentials-dark` | Six Essentials (none selected), then the default tabs |
| `pinned` | `pinned`, `pinned-dark` | Pinned Work, Home (selected), Glance; separator; tabs Split Left, Notes |
| `pinned-changed` | `pinned-changed`, `pinned-changed-dark` | As `pinned`, but the first pinned tab shows Split Right and the reset-pin box |
| `hover` | `hover`, `hover-dark` | The default tabs with the pointer on Notes: hover fill, close button, and the sidebar hover state (URL field buttons, "Clear" on the separator) |

| File | Purpose |
| --- | --- |
| `tokens.css` | `--open-*` custom properties: colors (light and dark through `light-dark()`), shape, layout, type, motion. Each one cites `design-system.md`, the Zen source (`path:line`), `measure.json` or a capture. |
| `sidebar.css` | Layout and component rules. Selectors follow the Open Mods proposal (`design-system.md` §6): `data-open` names, state as plain attributes. |
| `index.html` | Static chrome: top buttons, URL field (with its hover buttons), Space header, separator with "Clear", New Tab row, footer. |
| `kit.ts` → `kit.js` | `?theme=light\|dark` sets the `scheme` attribute; `?state=` picks one of the five views and builds its Essentials tiles, pinned rows and tab rows. Any other value or parameter throws. |
| `tsconfig.json` | Build config for `kit.ts`. |

Hover is drawn twice: real `:hover` works when you move a pointer over the kit,
and the `hover` attribute (set by `?state=hover`) draws the same thing for the
static screenshot. A hovered row also puts the sidebar in its hover state, as
the reference does for any pointer inside the sidebar.

Titles that contain the reference product's name say "Ben" instead (same
advance width in DejaVu Sans, so the rest of the label does not move). The
Essentials tiles and favicons are blank because the fixture pages have no
favicon.

## Render and compare

```sh
# Build kit.js (tsrs, no project dependency added)
cd Desktop/webui/sidebar-kit && npx -y tsrs --noEmit -p tsconfig.json && npx -y tsrs -p tsconfig.json

# Render every view in headless Chrome for Testing 160 and compare with its capture
/home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/sidebar-kit-compare.py
# One view: light, dark, essentials, essentials-dark, pinned, pinned-dark,
# pinned-changed, pinned-changed-dark, hover, hover-dark
/home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/sidebar-kit-compare.py --state pinned-changed-dark
```

The script reads the viewport (1440 × 900) and scale (2) from the capture
JSON, renders `index.html` with
`~/.cache/open-desktop/cft/160.0.8195.19/chrome-linux-arm64/chrome --headless`,
crops the sidebar column (x 0–186 CSS px, full height) and writes to
`.re/sidebar-kit/`:

- `<view>-render.png`: the full render.
- `<view>-side-by-side.png`: capture | kit | diff (×4), red lines at region starts.
- `<view>-side-by-side-top.png`, `<view>-side-by-side-footer.png`: the top 300 CSS px and the footer.
- `<view>-diff.png`: the diff (×4) alone.

It prints, per region, the mean absolute channel delta (0–255) and the share of
pixels with a channel delta above 32, then the row fill pixel (x 40 CSS px,
row center) in the capture and the kit. Regions come from the capture JSON
boxes: one per Essentials tile, pinned row and tab row, plus the reset-pin box
and the hover close button. The script fails if a capture has a different
number of Essentials, pinned rows or tab rows than the view expects.

To look at the kit by hand, open `index.html?state=<state>&theme=<theme>` in
Chrome at 1440 × 900.

## Result (final run)

Whole sidebar column, mean delta (share >32):

| View | Light | Dark |
| --- | ---: | ---: |
| default | 0.35 (0.27%) | 0.30 (0.26%) |
| essentials | 0.43 (0.27%) | 0.31 (0.26%) |
| pinned | 0.44 (0.33%) | 0.39 (0.32%) |
| pinned-changed | 0.41 (0.31%) | 0.37 (0.30%) |
| hover | 0.41 (0.32%) | 0.36 (0.30%) |

Per region, mean delta, light / dark. Regions every view shares:

| Region | default | essentials | pinned | pinned-changed | hover |
| --- | ---: | ---: | ---: | ---: | ---: |
| Top buttons | 1.95 / 1.96 | 1.95 / 1.96 | 1.95 / 1.96 | 1.95 / 1.96 | 1.95 / 1.96 |
| URL bar | 1.49 / 0.70 | 1.49 / 0.70 | 1.49 / 0.70 | 1.49 / 0.70 | 2.24 / 1.39 |
| Space header | 0.13 / 0.13 | 0.13 / 0.13 | 0.13 / 0.13 | 0.13 / 0.13 | 0.13 / 0.13 |
| Separator | 0.01 / 0.01 | 0.01 / 0.01 | 0.01 / 0.01 | 0.01 / 0.01 | 0.08 / 0.09 |
| New Tab row | 0.65 / 0.65 | 0.65 / 0.65 | 0.65 / 0.65 | 0.65 / 0.65 | 0.65 / 0.65 |
| Empty list | 0.01 / 0.00 | 0.01 / 0.00 | 0.01 / 0.00 | 0.01 / 0.00 | 0.01 / 0.00 |
| Footer | 1.45 / 1.46 | 1.45 / 1.46 | 1.45 / 1.46 | 1.45 / 1.46 | 1.45 / 1.46 |

Rows (label in brackets; "Ben" marks a placeholder title):

| View | Region | Light | Dark |
| --- | --- | ---: | ---: |
| default | tab 1 (Notes, Ben) | 1.24 | 1.26 |
| default | tab 2, selected (Home, Ben) | 1.28 | 0.97 |
| essentials | grid (y 78–190) | 0.66 | 0.08 |
| essentials | each of the 6 tiles | 0.82–0.83 | 0.09–0.10 |
| essentials | tab 1 / tab 2 selected | 1.24 / 1.28 | 1.26 / 0.97 |
| pinned | pinned 1 (Work, Ben) | 1.09 | 1.12 |
| pinned | pinned 2, selected (Home, Ben) | 1.28 | 0.97 |
| pinned | pinned 3 (Glance) | 0.45 | 0.47 |
| pinned | tab 1 (Split Left) / tab 2 (Notes, Ben) | 0.44 / 1.24 | 0.54 / 1.26 |
| pinned-changed | pinned 1, changed (Split Right) | 0.44 | 0.52 |
| pinned-changed | reset-pin box (9,126,42.33,162) | 0.33 | 0.21 |
| pinned-changed | pinned 2 selected / pinned 3 | 1.28 / 0.45 | 0.97 / 0.47 |
| pinned-changed | tab 1 / tab 2 | 0.44 / 1.24 | 0.54 / 1.26 |
| hover | tab 1, hover (Notes, Ben) | 1.94 | 1.97 |
| hover | close button (149,194,173,218) | 3.11 | 3.13 |
| hover | tab 2, selected | 1.28 | 0.97 |

Row fill pixels (x 40, row center) are equal in every view, light and dark,
except the hovered row: capture (217,217,217) / (33,33,33), kit
(218,218,218) / (34,34,34), one level of rounding of the 7 % hover fill.

What the rest is:

- Placeholder word: rows whose title has "Ben" sit near 1.1–1.3; rows
  without it (Glance, Split Left, Split Right) sit near 0.45. The difference
  is that one word.
- Text everywhere: the glyph boxes match to the half CSS pixel, but Gecko and
  Blink anti-alias text differently. This gives a faint outline in the diff.
- Own icons (hard rule 1): top buttons, footer, and in `hover` the two URL
  field buttons (copy link, site settings). Their boxes match; the shapes are
  our own, so the hover URL bar is 2.24 / 1.39 against 1.49 / 0.70 without
  them.
- Close button (hover): same 24px box and the same ink box in x
  (155.5–166.5); the kit's cross covers 0.5px more in y and about 20 % more
  ink. The reference draws each arm as a rotated 1.5px box on its own layer
  (`will-change: transform`); the kit draws the cross as SVG strokes with
  round ends. A 1.25px stroke scored worse (3.47), so the kit keeps the
  source width.
- One level of rounding, light only: `--open-element-bg`
  (`color-mix(in oklch, …)` over the window fill) is (217,218,218) in the
  capture and (218,219,219) in Blink. It covers the URL field, every blank
  favicon and every Essentials tile, which is why the light Essentials tiles
  are 0.82 and the dark ones 0.09. No sRGB rounding of the same input gives
  Gecko's value in Blink, so the kit keeps the source formula.

## Measured diff per region

Ink boxes are measured on both PNGs at 2x and given in CSS px as
(x0, x1, y0, y1). Light and dark boxes are the same unless stated.

| Region | Property | Capture | Kit | Verdict |
| --- | --- | --- | --- | --- |
| Sidebar | width | 186 (`navigator_toolbox`) | 186 (content card starts at x 186; card edge pixel (244,246,251) / (20,20,23) both) | VERIFIED |
| Sidebar | padding | 0 5 5 | 0 5 5; footer bottom at y 895, list from x 7 | VERIFIED |
| Window | fill | (233,233,233) / (19,19,19) | same | VERIFIED |
| Top buttons | row | y 2.5–38.5 | same (icons centered at y 20.5) | VERIFIED |
| Top buttons | menu / sidebar / back / forward ink | (12.5,25.5,19,22) / (40.5,55.5,14,27) / (99.5,112.5,15,26) / (129.5,142.5,15,26) | same | VERIFIED |
| Top buttons | reload ink | (158.5,173.5,13,28) | (158,173.5,12.5,28) | VERIFIED (0.5px, own icon) |
| Top buttons | icon color | ink (102,102,102) / (151,151,151): alpha 0.56 | `--open-icon` 0.56; disabled 0.28 | VERIFIED |
| URL bar | field box | x 7–179, y 41.5–77.5 (dark crop) | same | VERIFIED |
| URL bar | field radius | 14px superellipse | 14px, `corner-shape: superellipse(1.3)`; corner box delta 0.73 / 0.10 | VERIFIED |
| URL bar | field color | (217,218,218) / (46,47,47) | (218,219,219) / (46,47,47) | VERIFIED dark; light 1/255 off |
| URL bar | text ink | (18,167,53.5,66), 14px | same | VERIFIED |
| Space header | row | y 80–124 (`current_workspace_indicator`) | same | VERIFIED |
| Space header | name ink | (18.5,61.5,96.5,109.5), 13px, 600 | same | VERIFIED |
| Space header | name color | alpha 0.63 of text color | `--open-text-dimmed` (text × 70%) | VERIFIED |
| Separator | line | x 11–177, y 134.5–135.5 (the line runs on under the hidden "Clear" button, x 143.83–181) | x 11–177, same y | VERIFIED |
| Separator, `hover` | line and "Clear" | line x 11–144; "Clear" ink (152.5,178,131,138.5) at 50 % | same | VERIFIED |
| Separator | color | (209,209,209) / (43,43,43) | same | VERIFIED |
| New Tab row | plus ink | (21,33,160,172) | same | VERIFIED |
| New Tab row | label ink | (45.5,100,160.5,170.5) | (45.5,99.5,160.5,170.5) | VERIFIED (text AA) |
| Tab rows | pitch / background | 40 / 36, inset 2px (`measure.json` `tab_row.dpr_2`) | selected background x 9–179, y 228–264 | VERIFIED |
| Tab rows | radius | 14px | 14px superellipse; corner box delta 0.28 / 0.18 | VERIFIED |
| Tab rows | content padding | 0 8px (`measure.json`) | 0 8px | VERIFIED |
| Tab rows | favicon | 16px at (18.5,34.5,198,214) and (…,238,254) | same | VERIFIED |
| Tab rows | favicon fill | (217,218,218) / (46,47,47); selected (229,233,235) / (75,76,78) | inactive (218,219,219) / (46,47,47); selected same | VERIFIED (light inactive 1/255) |
| Tab rows | label ink and fade end | (45.5,172.5,200.5,213.5); fade 1em (Firefox `--tab-label-mask-size`) | same | VERIFIED (2em, the old kit value, scored 1.66 / 1.75 against 1.24 / 1.28 now) |
| Tab rows | selected fill | (246,249,251) / (52,53,55) | same | VERIFIED |
| Tab rows | selected shadow | 0 0.8px 1.5px, black 15% / 5% | same; shadow strip delta inside the tab region above | VERIFIED |
| Footer | row | y 867–895, x 7–181 | same | VERIFIED |
| Footer | create-new ink | (161,173,875,887) | same | VERIFIED |
| Footer | Library ink | (13,27.5,872,890) | (13.5,27.5,872.5,890) | VERIFIED box; shape is our own icon |
| Footer | Space switcher | hidden with one Space | hidden (`space-count="1"`) | VERIFIED |
| Content card | shadow edge | x 180–186 | strip delta 0.25 / 0.08 | VERIFIED |
| Essentials (`essentials`) | container, tiles | container y 78–190, padding 6 5 2; tiles 55.33 × 50 at x 7 / 66.33 / 125.67, y 84 / 138; background 51.33 × 46 inset 2, radius 14px (capture JSON) | same | VERIFIED |
| Essentials | empty container | 2px tall (y 78–80); puts the Space header at y 80 | same | VERIFIED |
| Essentials | tile fill | (217,218,218) / (46,47,47) | (218,219,219) / (46,47,47) | VERIFIED dark; light 1/255 off |
| Pinned rows (`pinned`) | rows | right under the Space header (y 124 / 164 / 204), same 40px pitch as tabs; separator y 244–266 | same | VERIFIED |
| Pinned rows | selected fill | (246,249,251) / (52,53,55) | same | VERIFIED |
| Reset-pin (`pinned-changed`) | box | x 9–42.33, y 126–162 | same | VERIFIED |
| Reset-pin | favicon | unchanged place, x 18.5–34.5 | same | VERIFIED |
| Reset-pin | divider ink | (40.5,46,136.5,152) (threshold 20) | same box within 0.5px | VERIFIED |
| Reset-pin | label ink start | x 50.5 | same | VERIFIED |
| Hover (`hover`) | row fill | (217,217,217) / (33,33,33) | (218,218,218) / (34,34,34) | VERIFIED (1/255 off, light and dark) |
| Hover | close button | 24px box x 149–173, y 194–218; ink (155.5,166.5,200.5,211.5) | same box; ink (155.5,166.5,200,212) | VERIFIED box; stroke raster differs (see above) |
| Hover | URL field | input ends at x 116.7; buttons 26px at x 123 and 149, y 46.5; icons text × 70 % | same boxes; ink x 129.5–170 against 129–170 | VERIFIED boxes; shapes are our own icons |
| Essentials | selected tile, tile hover, favicon glow | `design-system.md` §1.5 | not built | NOT VERIFIED: no capture with a selected or hovered Essential, and the fixture pages have no favicon for the glow |
| Reset-pin | hover (original icon, sublabel, label moves up 6px) | `design-system.md` §1.4 | not built | NOT VERIFIED: the capture hovers no reset-pin box, and the original icon is blank |
| Pinned rows | hover (reset button: a 12px minus at the row end) | `design-system.md` §1.4 | not built | NOT VERIFIED: the capture hovers a normal tab only |
| Tab rows | hover on the selected row; close-button hover and press fills (text 10 % / 20 %) | `design-system.md` §1.4 | selected row: same rule as any row, untested; button fills not built | NOT VERIFIED: not captured |
| Separator | "Clear" under its own hover (label 100 %, dart icon when tabs can close) | `vertical-tabs.css:203-243` | not built | NOT VERIFIED: not captured |
| Press | scale | not captured | tokens only | NOT VERIFIED: static capture |
| Motion | curves and durations | `measure.json` `animations.*` | tokens only | NOT VERIFIED: the static kit runs no animation |

## Known gaps

- Fonts. The kit uses `system-ui`. On this Linux VM it resolves to DejaVu Sans,
  which is what the reference used ("Sans", 13.3333px, `measure.json`
  `sidebar_rem_sizes.root_font_size_px`). The reference uses a different font
  on other systems: macOS `system-ui` (San Francisco) with tab text at 1.25rem,
  and Windows "Segoe UI Variable" with tab text at 14px
  (`design-system.md` §5). The kit has no macOS or Windows values yet, because
  the root font size there is not measured.
- Toolbar region. The top button row and the URL bar are drawn only so the
  sidebar column can be compared. Their technology is still open (prototype
  P1/P2).
- Accent-dependent colors. `--open-text` and `--open-accent` are solved from
  this capture's OS accent. A different accent changes them through the
  theme engine (`design-system.md` §3.6).
- URL text. The URL, its scroll position and fade are copied from the
  captures (fixed fixture port 45199). They follow the capture fixture, not a
  rule.
