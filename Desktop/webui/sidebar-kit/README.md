# Sidebar style kit

Static style kit for the Open Desktop sidebar WebUI. It renders the sidebar in
the reference default state (Zen 1.26b, Linux, 186px sidebar, one Space, no
Essentials, no pinned tabs, two tabs with the second selected) in light and
dark. It is the visual base for the privileged sidebar WebUI
(`docs/desktop/ARCHITECTURE.md` §3).

| File | Purpose |
| --- | --- |
| `tokens.css` | `--open-*` custom properties: colors (light and dark through `light-dark()`), shape, layout, type, motion. Each one cites `design-system.md`, the Zen source (`path:line`), `measure.json` or the capture. |
| `sidebar.css` | Layout and component rules. Selectors follow the Open Mods proposal (`design-system.md` §6): `data-open` names, state as plain attributes. |
| `index.html` | Static markup for the default state, plus the hidden Essentials tiles for `?state=essentials`. |
| `kit.ts` → `kit.js` | `?theme=light\|dark` sets the `scheme` attribute; `?state=default\|essentials` sets the `state` attribute. Any other value or parameter throws. |
| `tsconfig.json` | Build config for `kit.ts`. |

The default state is exactly what the capture shows: the top toolbar row
(menu, sidebar toggle, back, forward, reload), the URL field, the "Space"
header, the separator, the "+ New Tab" row above the tabs, two tabs (the
second selected) and the footer (Library icon left, + right). It has no
Essentials and no pinned tabs. The New Tab row geometry comes from the PNG:
`measure.json` reports `newtab_button_height_css_px` 0 because it measured a
different, hidden button (`vertical-tabs-newtab-button`).

`?state=essentials` adds a six-tile Essentials grid between the URL field and
the Space header, built from `measure.json` `essentials_grid.w186_n6`. No
capture shows Essentials, so this view is NOT VERIFIED visually; only its
tile geometry is checked against `measure.json`.

## Render and compare

```sh
# Build kit.js (tsrs, no project dependency added)
cd Desktop/webui/sidebar-kit && npx -y tsrs --noEmit -p tsconfig.json && npx -y tsrs -p tsconfig.json

# Render both states in headless Chrome for Testing 160 and compare with the capture
/home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/sidebar-kit-compare.py          # light and dark
/home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/sidebar-kit-compare.py --state dark

# Essentials view: render light and dark, check tile boxes against measure.json
/home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/sidebar-kit-compare.py --state essentials
```

The script reads the viewport (1440 × 900) and scale (2) from
`.re/zen-capture/default.json`, renders `index.html` with
`~/.cache/open-desktop/cft/160.0.8195.19/chrome-linux-arm64/chrome --headless`,
crops the sidebar column (x 0–186 CSS px, full height) and writes to
`.re/sidebar-kit/`:

- `<state>-render.png`: the full render.
- `<state>-side-by-side.png`: capture | kit | diff (×4), red lines at region starts.
- `<state>-side-by-side-top.png`, `<state>-side-by-side-footer.png`: the top 300 CSS px and the footer.
- `<state>-diff.png`: the diff (×4) alone.

It prints, per region, the mean absolute channel delta (0–255) and the share of
pixels with a channel delta above 32. Regions come from the capture JSON boxes.

`--state essentials` writes `essentials-<theme>-render.png` and
`essentials-<theme>-sidebar.png`. It finds each tile background in the render
(pixels that match the tile fill on a row and a column through the straight
edges) and prints its box next to the `measure.json` box.

To look at the kit by hand, open `index.html`, `index.html?theme=dark` or
`index.html?state=essentials` in Chrome at 1440 × 900.

## Result (final run)

| Region (CSS px box) | Light mean | Light >32 | Dark mean | Dark >32 |
| --- | ---: | ---: | ---: | ---: |
| Sidebar, whole column (0,0,186,900) | 0.39 | 0.34% | 0.33 | 0.32% |
| Top buttons (0,2.5,186,38.5) | 1.95 | 2.16% | 1.96 | 2.16% |
| URL bar (0,40.5,186,78.5) | 1.49 | 0.45% | 0.70 | 0.43% |
| Space header (0,80,186,124) | 0.13 | 0.04% | 0.13 | 0.06% |
| Separator (0,124,186,146) | 0.01 | 0.00% | 0.01 | 0.00% |
| New Tab row (0,146,186,186) | 0.65 | 0.97% | 0.65 | 0.81% |
| Tab, inactive (0,186,186,226) | 1.66 | 1.54% | 1.64 | 1.49% |
| Tab, selected (0,226,186,266) | 1.75 | 1.47% | 1.29 | 1.13% |
| Empty list (0,266,186,867) | 0.01 | 0.00% | 0.00 | 0.00% |
| Footer (0,867,186,900) | 1.45 | 1.53% | 1.46 | 1.53% |

What the rest is:

- Tabs: about half of the tab-row delta is the placeholder word. The capture
  says "Zen"; the kit says "Ben" (same advance width in DejaVu Sans, so the
  rest of the label does not move). Without the columns of that word
  (x 102–114) the tab rows are 0.97 / 0.99 (light) and 0.92 / 0.69 (dark).
- Text everywhere: the glyph boxes match to the half CSS pixel, but Gecko and
  Blink anti-alias text differently. This gives a faint outline in the diff.
- Top buttons and footer: the icons are our own drawings (hard rule 1), so
  their shapes differ inside matching boxes.
- URL bar, light only: the field fill is (218,219,219) in Blink and
  (217,218,218) in the capture, from the same `color-mix(in oklch, …)` input.
  One level of rounding, over the whole field.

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
| Separator | line | x 11–177, y 134.5–135.5 | x 11–176.5 (dark), same y | VERIFIED (0.5px) |
| Separator | color | (209,209,209) / (43,43,43) | same | VERIFIED |
| New Tab row | plus ink | (21,33,160,172) | same | VERIFIED |
| New Tab row | label ink | (45.5,100,160.5,170.5) | (45.5,99.5,160.5,170.5) | VERIFIED (text AA) |
| Tab rows | pitch / background | 40 / 36, inset 2px (`measure.json` `tab_row.dpr_2`) | selected background x 9–179, y 228–264 | VERIFIED |
| Tab rows | radius | 14px | 14px superellipse; corner box delta 0.28 / 0.18 | VERIFIED |
| Tab rows | content padding | 0 8px (`measure.json`) | 0 8px | VERIFIED |
| Tab rows | favicon | 16px at (18.5,34.5,198,214) and (…,238,254) | same | VERIFIED |
| Tab rows | favicon fill | (217,218,218) / (46,47,47); selected (229,233,235) / (75,76,78) | inactive (218,219,219) / (46,47,47); selected same | VERIFIED (light inactive 1/255) |
| Tab rows | label ink and fade end | (45.5,172.5,200.5,213.5) | same | VERIFIED |
| Tab rows | selected fill | (246,249,251) / (52,53,55) | same | VERIFIED |
| Tab rows | selected shadow | 0 0.8px 1.5px, black 15% / 5% | same; shadow strip delta inside the tab region above | VERIFIED |
| Footer | row | y 867–895, x 7–181 | same | VERIFIED |
| Footer | create-new ink | (161,173,875,887) | same | VERIFIED |
| Footer | Library ink | (13,27.5,872,890) | (13.5,27.5,872.5,890) | VERIFIED box; shape is our own icon |
| Footer | Space switcher | hidden with one Space | hidden (`space-count="1"`) | VERIFIED |
| Content card | shadow edge | x 180–186 | strip delta 0.25 / 0.08 | VERIFIED |
| Essentials (`?state=essentials`) | tile background boxes | `measure.json` `essentials_grid.w186_n6`: 51.33 × 46 at x 9 / 68.33 / 127.67, y 86 / 140 (tile 55.33 × 50, inset 2, 3 columns, gap 4, padding 6 5 2) | all six within 0.33px (one device pixel at 2x is 0.5px), light and dark | Geometry matches `measure.json`. Visuals NOT VERIFIED: no capture shows Essentials (tile fill, favicon, radius 14px are from `design-system.md` §1.5 only) |
| Essentials | selected tile, hover, glow | `design-system.md` §1.5 | not built | NOT VERIFIED: no capture |
| Pinned tabs | rows | none in the capture | section present and empty | NOT VERIFIED: no pinned tabs in the capture |
| Hover, press | colors and scale | not in the capture | tokens only | NOT VERIFIED: static capture |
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
- URL text. The URL, its scroll position and fade are copied from this capture
  (port 45199). They follow the capture fixture, not a rule.
- Spec note for the measurement lane (not edited here): `design-system.md`
  §2.2 says the separator collapses when the Space has no pinned tabs. The
  source hides it based on the visible normal tabs
  (`src/zen/spaces/ZenSpaceManager.mjs:3127-3168`, `updateShouldHideSeparator`).
  The capture has no pinned tabs and shows the separator.
