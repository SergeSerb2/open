# Overlay WebUI front ends

Front ends for three transparent on-demand Open Desktop overlay surfaces
(`docs/desktop/ARCHITECTURE.md` §3):

1. `urlbar/` — the command bar (`Ctrl/Cmd+T` and `Ctrl/Cmd+L`; `P0-22`,
   `P0-23`). Its look is Open's own (decision 22).
2. `compact/` — Compact Mode slide-in floating sidebar over the page (`P0-21`),
   reusing `Desktop/webui/sidebar/` (`tokens.css`, `sidebar.css`, `render.ts`).
3. `toast/` — corner toast notifications (copy URL, `P0-25` shortcut-blocked
   with keycap badge, background-tab opened with action button, zoom, Space
   routing).

Each overlay host sets `pointer-events: none` across the transparent viewport
and `pointer-events: auto` only on solid surface boxes so pointer input outside
solid regions passes through to the page. All three reuse `--open-*` design
tokens from `../sidebar/tokens.css` (read-only).

## Files and licenses

Zen commit `a9b6d24f890de22ec0ea6b547d278431a2c02ed1`
(`/home/serge/.cache/open-desktop/zen-src`). Every adapted CSS file keeps the
MPL-2.0 header and cites its Zen sources at the top. No Zen name, logo, brand
asset, or Nucleo icon is copied; all SVG glyphs are our own.

| Path | License | Purpose |
| --- | --- | --- |
| `urlbar/{urlbar.css,main.ts,model.ts,render.ts}` | Open | Panel, words and glyphs, DOM renderer with row reuse. |
| `compact/compact.css` | MPL-2.0 | Floating drawer geometry, opaque/acrylic backdrop card, 250 ms spring reveal and 150 ms ease hide (`zen-compact-mode.css`, `sidebar.inc.css`, `zen-tokens.css`, `ZenGradientGenerator.mjs`). |
| `compact/{model,render,demo}.ts`, `demo.{html,css}`, `tsconfig.json` | Open | Compact Mode drawer wrapper around `../../sidebar/render.js`, hover/keep-hover state, demo. |
| `toast/toast.css` | MPL-2.0 | Corner toast container, gradient pill, shortcut keycap badge, raised action button, enter/reuse/exit keyframes (`zen-popup.css`, `zen-buttons.css`, `zen-tokens.css`, `ZenToasts.mjs`). |
| `toast/{model,render,demo}.ts`, `demo.{html,css}`, `tsconfig.json` | Open | Toast model, DOM renderer with in-place reuse pulse, standalone fixture demo. |

## Browser integration on macOS

Decision 7 keeps editing in the Views omnibox. We chose the WebUI result list
because the same rows can show Chromium matches, shortcuts and Space badges.
Views retains text input, selection, undo, IME composition and the native
clipboard. The floating field is a read-only mirror. A click sends a selection
range back to Views. The page cannot supply a navigation destination.

`Desktop/src/open/overlays.mojom` defines the three pairs of typed page and
handler interfaces. BrowserView owns a host per normal window. Each surface
gets a WebContents only when shown. Its receiver belongs to that WebContents.
Opening the same URL in a tab does not grant access to the window. The page
reports solid client rectangles after layout and during finite animations.
Views and AppKit hit-test the same clipped regions. The browser passes other
points through to the underlying view.

### Command bar

Cmd+T and Cmd+L open one centered panel. Cmd+T starts empty and lists the open
tabs. Cmd+L selects the current address. The same chord closes it; the other
chord switches it. A click on the address pill keeps the small native edit.

| Key | Effect |
| --- | --- |
| Tab | Searches the site that the first row names. On an empty bar, opens Commands. Otherwise moves down. |
| Backspace | Removes an inline completion. On an empty query, leaves the search mode. |
| Return | Opens the selected row. |
| Cmd+Return (Ctrl+Return) | Opens it in a background tab and keeps the bar. |
| Option+Return (Alt+Return) | Opens it in a new tab. |
| Shift+Delete | Removes the selected history entry, if the engine allows it. |
| Cmd+I (Ctrl+I) | Says where the results come from. |

`@tabs`, `@history` and `@bookmarks` followed by a space search only that source.

Rules that keep typing calm:

- The native field owns the text. Typing never waits for a result.
- Rows down to the selected one never move or change for the same query. A late
  result joins below. If the selected row stops being valid, nothing is selected.
- An open tab replaces the history row of its page. One page appears once.
- An action that cannot run now is not a row. There is no list of planned ones.

The page holds nothing until the first model arrives, and it has one layout, so
its first frame is complete and in place. `UrlbarPage.Close` starts a 60 ms
fade. The browser drops the page's pipe first and removes the view after 80 ms.

The native field feeds an on-demand Chromium `AutocompleteController` with the
current profile's providers. Tab, Space, folder and command matches come from our
own data. `PickResult` resolves a browser-supplied ID against the current rows.

Colors keep the hue of the active Space at a fixed lightness, so contrast does
not depend on the theme. `Desktop/tools/urlbar-states.mjs` draws every state in
light and dark, and checks contrast (4.5:1), the first frame, the open and close
times, row stability under a still pointer, and small windows.

### Compact Mode

Cmd+S switches between the docked strip and Compact Mode. The profile stores
the mode. The window retains the strip width and independent reveal reasons.
Cmd+Option+S toggles a persistent hold for that window. Native edge motion
starts hover tracking. The drawer reuses the live Sidebar model, commands,
menus and editors at `chrome://open-sidebar/#compact`. Its extra Mojo pipe
carries width, collapsed state and holds. `Hidden` releases the WebContents
after the exit transition if no reason has since reopened it.

### Toasts

Copy URL and blocked shortcuts use `ToastPage.Update` with typed text and
keycap segments. The browser owns each timer, pauses it on hover and reuses
a toast by ID. Only a matching exit revision can remove a toast. The last
exit releases the WebContents. For shortcuts with an ask policy the browser
waits for the focused renderer’s input acknowledgement. When the page consumes
the chord, repeating it within three seconds runs the command and clears the
toast. The website and browser policies skip that prompt.

Standalone demos also exercise optional notifications, toast buttons and
other visual states. The table below describes the reference animations.

## Animations (measured vs source)

Timings and curves were verified against Zen 1.26b on Linux arm64 via
`Desktop/tools/zen-capture/capture.py measure` (`.re/zen-capture/measure.json`)
where instrumented, and taken directly from Zen commit `a9b6d24f` source
otherwise.

| Surface | Animation | CSS implementation | Source / Measurement |
| --- | --- | --- | --- |
| Compact | Sidebar reveal | `translate` over `0.25s` using Zen's 101-stop `linear(...)` spring (peak `1.010904` at 73%) | **Measured** (`measure.json` `compact_mode_reveal`: 28 frames, 237.44 ms span, confirmed `CSSTransition` 250 ms 101-stop `linear(...)`) & source `sidebar.inc.css:167-269` |
| Compact | Sidebar hide | `translate 0.15s ease, visibility 0.15s ease` | **Measured** (`measure.json` `compact_mode_hide`: 22 frames, 135.37 ms span, confirmed `CSSTransition` 150 ms `ease`) & source `sidebar.inc.css:78-80` |
| Compact | Keep-hover leave delay | `150ms` timer before clearing hover | **Source** (`prefs/zen/compact-mode.yaml:20-21`, `ZenCompactMode.mjs:620-622`) |
| Toast | Reuse pulse | `0.1s` `cubic-bezier(0, 0, 0.58, 1)` scale `1 -> 0.2`, then `0.5s` `--open-toast-spring` `linear(...)` scale `0.2 -> 1` (peak `1.0121`) | **Measured** (`measure.json` `toast_reuse`: 46 frames, 593.22 ms span; phase 1 `easeOut` rmse 0.00499, phase 2 normalized directly into `--open-toast-spring`, peak scale `1.01211`) |
| Toast | Exit | `0.2s` `cubic-bezier(0, 0, 0.58, 1)` opacity `1 -> 0`, scale `1 -> 0.5` | **Measured** (`measure.json` `toast_hide`: 13 frames, 186.44 ms span, confirmed Motion default `easeOut` rmse 0.00695) & source `ZenToasts.mjs:87-92` |
| Toast | Enter | `0.5s` `--open-toast-spring` scale `0 -> 1` | **Source** (`ZenToasts.mjs:64-68`, same `spring(bounce=0.2, 0.5s)` as measured reuse phase 2) |
| Toast | Action button hover / active | `::before` `transform` `scale(1.03)` / `scale(0.97)` over `0.12s ease-in-out` | **Source** (`zen-buttons.css:134-144`) |

## Build, capture, compare

```sh
# Typecheck every page
npx -y tsrs --noEmit -p Desktop/webui/tsconfig.json
npx -y tsrs --noEmit -p Desktop/webui/overlays/compact/tsconfig.json
npx -y tsrs --noEmit -p Desktop/webui/overlays/toast/tsconfig.json

# Capture the 16 Zen 1.26b overlay reference states into .re/zen-capture/
/home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/zen-capture/capture.py overlays

# Draw and check the command bar (frames and sheet.png in .re/urlbar/)
node Desktop/tools/urlbar-states.mjs

# Compare the compact and toast states against Chrome for Testing renders (side-by-sides in .re/overlays/)
/home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/overlays-compare.py
```

## Pixel comparison results

Mean absolute RGB channel delta (0–255) against Zen 1.26b Linux arm64 captures
at 1440×900, 2x scale. "Element" is the overlay's exact CSS bounding box;
"+Shadow" adds a padded margin around the surface to include drop shadows.

| State | Element mean | >32 px | +Shadow mean | Notes |
| --- | ---: | ---: | ---: | --- |
| `compact-reveal` | 0.45 | 0.48% | 0.45 | WebUI body under URL field `0.22` (matches `sidebar/`'s `0.23`). Remaining diff is "Ben" vs "Zen" and own icons. |
| `compact-reveal-dark` | 0.41 | 0.43% | 0.39 | WebUI body `0.20`; backdrop fill `rgb(23,23,26)` and 1 px inner hairline match to the pixel. |
| `toast-copy` | 4.40 | 3.59% | 2.15 | Gradient pill matches; dense 14 px bold text inside a compact 180×42 box amplifies Gecko vs Blink glyph AA. |
| `toast-copy-dark` | 4.60 | 3.53% | 2.19 | Same glyph AA halo; pill background diff is near zero. |
| `toast-shortcut` | 4.92 | 4.16% | 2.49 | `P0-25` keycap badge (`Ctrl+Shift+D`) and inline text align with Zen. |
| `toast-shortcut-dark` | 4.48 | 3.53% | 2.27 | Same glyph AA + round vs superellipse pill corners. |
| `toast-button` | 4.87 | 4.96% | 2.50 | Own tab-switch icon inside the 32×28 action button. |
| `toast-button-dark` | 5.07 | 4.97% | 2.57 | Same own button icon + glyph AA. |
