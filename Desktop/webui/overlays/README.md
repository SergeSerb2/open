# Overlay WebUI front ends

Front ends for three transparent on-demand Open Desktop overlay surfaces
(`docs/desktop/ARCHITECTURE.md` §3):

1. `urlbar/` — floating URL / command bar popup (opened on new tab `Ctrl/Cmd+T`,
   location focus `Ctrl/Cmd+L`, Commands search mode via `Tab`, and Spaces
   search mode via `` ` `` + Space; `P0-22`, `P0-23`).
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
| `urlbar/urlbar.css` | MPL-2.0 | Floating URL bar, search-mode pill, rows, badges, shortcuts, notification strip, search-mode glow (`zen-omnibox.css`, `zen-animations.css`, `zen-tokens.css`, `zen-buttons.css`, `schemes/*.inc.css`, `omni:…/urlbar/view-proton.css`). |
| `urlbar/{model,render,demo}.ts`, `demo.{html,css}`, `tsconfig.json` | Open | Data model, DOM renderer with row reuse + keyboard navigation, standalone fixture demo. |
| `compact/compact.css` | MPL-2.0 | Floating drawer geometry, opaque/acrylic backdrop card, 250 ms spring reveal and 150 ms ease hide (`zen-compact-mode.css`, `sidebar.inc.css`, `zen-tokens.css`, `ZenGradientGenerator.mjs`). |
| `compact/{model,render,demo}.ts`, `demo.{html,css}`, `tsconfig.json` | Open | Compact Mode drawer wrapper around `../../sidebar/render.js`, hover/keep-hover state, demo. |
| `toast/toast.css` | MPL-2.0 | Corner toast container, gradient pill, shortcut keycap badge, raised action button, enter/reuse/exit keyframes (`zen-popup.css`, `zen-buttons.css`, `zen-tokens.css`, `ZenToasts.mjs`). |
| `toast/{model,render,demo}.ts`, `demo.{html,css}`, `tsconfig.json` | Open | Toast model, DOM renderer with in-place reuse pulse, standalone fixture demo. |

## Mojom needs

Each overlay binds one typed Mojo interface to its owning browser window
(`ARCHITECTURE.md` §3). The browser owns shortcuts, tab mutations, providers,
and timers, and validates every ID.

### 1. URL / command bar (`urlbar/model.ts`)

- **Browser -> Page (`UrlbarPage`)**:
  - `Update(UrlbarModel)`: `open`, `floating`, `newtab`, `value`, `placeholder`,
    `selection { start, end }?`, `search_mode { kind: actions | spaces, label }?`,
    `results[]`, `notification { title, description?, buttons[] }?`, `acrylic`.
  - Each `UrlbarResult`: `id`, `kind` (`top-site | history | bookmark | search |
    switch-tab | action | space | extension | folder`), `title`, `url?`,
    `action_label?`, `favicon_url?` (`chrome://favicon2/…`), `glyph?`,
    `badge { text, icon?, accent_color? }?`, `shortcut?`, `selected`.
  - Theme inputs on `:root` (`scheme`, `--open-accent`, `--open-text`,
    `--open-window-bg`).
- **Page -> Browser (`UrlbarHandler`)**:
  - `SetQuery(string)`
  - `SelectResult(uint32 index)`
  - `PickResult(string id)`
  - `Submit(string value)` (browser honors `newtab` and `open-pinned-in-new-tab`)
  - `ToggleCommandsMode()`, `EnterSpacesMode(string initial_query)`, `ClearSearchMode()`
  - `Dismiss()`
  - `ClickNotificationButton(string button_id)`
  - Optional hit-rect sync for transparent pass-through: `SetSolidRects(gfx.mojom.RectF[])`.

### 2. Compact Mode sidebar reveal (`compact/model.ts`)

- **Browser -> Page (`CompactOverlayPage`)**:
  - `Update(CompactOverlayModel)`: `enabled`, `side` (`left | right`), `width`
    (preserved pre-compact `--zen-sidebar-width`), `collapsed` (62 px icon-only),
    `revealed`, `held` (`zen-user-show` from `Ctrl+Alt+S` / `Cmd+Option+S`),
    `hold_reasons[]` (`hover | user-show | popup | flash | renaming | dragging | empty-tab`),
    `acrylic`, `no_padding`, `keep_hover_ms` (default 150), plus the embedded
    `SidebarModel` snapshot (same schema as `../sidebar/README.md`).
- **Page -> Browser (`CompactOverlayHandler`)**:
  - `SetHovered(bool)` (plus platform outside-window mouse tracker on macOS/Windows)
  - `ToggleHeld()`, `Dismiss()`
  - All `SidebarActions` calls forwarded from the embedded sidebar renderer
    (`Activate`, `Close`, `DropLink`, `NewTab`, `CloseUnpinned`, `ResetPinnedTab`,
    `UnloadTab`, `ToggleFolder`, `SwitchSpace`, `OpenSpaceMenu`, `OpenLibrary`,
    `CreateNew`).
  - `SetSolidRects(gfx.mojom.RectF[])` so the page receives input outside the
    floating drawer.

### 3. Toasts (`toast/model.ts`)

- **Browser -> Page (`ToastPage`)**:
  - `Update(ToastModel)`: `side` (`right | left`, opposite the sidebar) and
    `toasts[]`.
  - Each `ToastItem`: `id` (message key; re-showing reuses the node in place),
    `segments[]` (ordered union of plain `text` and inline `shortcut` keycap
    strings), `description?`, `button { id, label, icon }?`, `timeout_ms`,
    `revision` (bumped on reuse to trigger pulse), `phase` (`entering | visible |
    reusing | exiting`).
- **Page -> Browser (`ToastHandler`)**:
  - `ClickButton(string toast_id, string button_id)`
  - `SetHovered(string toast_id, bool hovered)` (browser pauses/resumes auto-hide timer)
  - `DismissComplete(string toast_id)` (browser tears down the overlay WebContents
    once the last toast finishes exiting).
  - `SetSolidRects(gfx.mojom.RectF[])`.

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
| URL bar | Search mode pulse | `@keyframes open-urlbar-mode-pulse` scale `1 -> 0.98 -> 1` over `0.25s` (skipped under reduced motion) | **Source** (`ZenUrlbarController.mjs:437-441`) |
| URL bar | Search mode glow ring | `::before` `@keyframes open-urlbar-searchmode` `box-shadow` `20px -> 250px` transparent over `1s ease-out forwards` | **Source** (`zen-omnibox.css:290-299`, `zen-animations.css:72-92`) |
| URL bar | Notification strip enter / exit | `translate 0.3s cubic-bezier(0.2, 0.8, 0.2, 1), opacity 0.3s ease-out` | **Source** (`zen-omnibox.css:759-768`) |
| URL bar | Selected row scroll | `scrollIntoView({ behavior: "smooth", block: "nearest" })` | **Source** (`UrlbarView-mjs.patch:30`) |

## Build, capture, compare

```sh
# Typecheck all three overlays
npx -y tsrs --noEmit -p Desktop/webui/overlays/urlbar/tsconfig.json
npx -y tsrs --noEmit -p Desktop/webui/overlays/compact/tsconfig.json
npx -y tsrs --noEmit -p Desktop/webui/overlays/toast/tsconfig.json

# Capture the 16 Zen 1.26b overlay reference states into .re/zen-capture/
/home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/zen-capture/capture.py overlays

# Compare all 16 states against Chrome for Testing renders (side-by-sides in .re/overlays/)
/home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/overlays-compare.py
```

## Pixel comparison results

Mean absolute RGB channel delta (0–255) against Zen 1.26b Linux arm64 captures
at 1440×900, 2x scale. "Element" is the overlay's exact CSS bounding box;
"+Shadow" adds a padded margin around the surface to include drop shadows.

| State | Element mean | >32 px | +Shadow mean | Notes |
| --- | ---: | ---: | ---: | --- |
| `urlbar-newtab` | 2.30 | 1.30% | 6.13 | Input row `0.73`, results `2.75`. Remaining diff: own geometric favicons vs Firefox tippytop logos, "Browser" vs "Firefox" label, Gecko vs Blink large-blur shadow kernel. |
| `urlbar-newtab-dark` | 1.72 | 1.22% | 2.06 | Input row `1.13`, results `1.89`. |
| `urlbar-focus` | 2.51 | 1.58% | 6.30 | Input row `1.69` (full URL selected), results `2.75`. |
| `urlbar-focus-dark` | 1.92 | 1.50% | 2.22 | Input row `2.05`, results `1.89`. |
| `urlbar-commands` | 0.79 | 0.54% | 5.15 | Input row `1.01`, results `0.59`. Selected action row, `Actions` pill, and `CTRL+W` badge match closely. |
| `urlbar-commands-dark` | 1.71 | 1.03% | 2.18 | Results `0.83`; input row `2.69` because Zen's dark capture re-selected the saved query text. |
| `urlbar-spaces` | 1.22 | 0.71% | 5.42 | Input row `0.97`, results `1.44` (headless Chrome lacks Zen's bundled `TwemojiMozilla.ttf` for `💼`). |
| `urlbar-spaces-dark` | 1.63 | 1.12% | 2.13 | Results `0.80`; same saved-query highlight in dark input row (`2.56`). |
| `compact-reveal` | 0.45 | 0.48% | 0.45 | WebUI body under URL field `0.22` (matches `sidebar/`'s `0.23`). Remaining diff is "Ben" vs "Zen" and own icons. |
| `compact-reveal-dark` | 0.41 | 0.43% | 0.39 | WebUI body `0.20`; backdrop fill `rgb(23,23,26)` and 1 px inner hairline match to the pixel. |
| `toast-copy` | 4.40 | 3.59% | 2.15 | Gradient pill matches; dense 14 px bold text inside a compact 180×42 box amplifies Gecko vs Blink glyph AA. |
| `toast-copy-dark` | 4.60 | 3.53% | 2.19 | Same glyph AA halo; pill background diff is near zero. |
| `toast-shortcut` | 4.92 | 4.16% | 2.49 | `P0-25` keycap badge (`Ctrl+Shift+D`) and inline text align with Zen. |
| `toast-shortcut-dark` | 4.48 | 3.53% | 2.27 | Same glyph AA + round vs superellipse pill corners. |
| `toast-button` | 4.87 | 4.96% | 2.50 | Own tab-switch icon inside the 32×28 action button. |
| `toast-button-dark` | 5.07 | 4.97% | 2.57 | Same own button icon + glyph AA. |
