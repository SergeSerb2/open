# Design system

Source dirs: `src/zen/common/styles/`, `src/zen/tokens/`, `src/zen/spaces/`, `src/zen/compact-mode/`, `src/zen/tabs/`, `src/browser/themes/`, `src/toolkit/themes/` (patches), `prefs/zen/`. Zen tests: none for visuals; check visuals by Zen capture.

Reference: Zen 1.26b, revision `a9b6d24f89`, Firefox 162.0 (`surfer.json:8`). All `path:line` citations are relative to `/home/serge/.cache/open-desktop/zen-src`. Firefox upstream values (not in the Zen source tree) come from the shipped Zen 1.26b Linux aarch64 build at `/home/serge/.cache/open-desktop/zen-bin/zen/omni.ja` and `zen/browser/omni.ja`. Those citations start with `omni:`.

Rules for this file: values and facts only, in our own words. A line marked **guess** is not proven by source. A line marked **capture** needs a Zen capture to settle.

Release flags. Zen 1.26b is a release build, so `@IS_TWILIGHT@` resolves to false (`tools/ffprefs/src/main.rs:343`, `surfer.json` brand `release`, display version `1.26b`). The shipped Linux build confirms it: its `defaults/preferences/firefox.js` in `omni.ja` sets `zen.theme.essentials-unread-dot`, `zen.theme.acrylic-sidebar` and `zen.theme.styled-status-panel` to false. Effect on defaults: acrylic sidebar off, Essentials unread dot off, styled status panel off except on macOS (`prefs/zen/theme.yaml:20-49`).

Contents:

1. Tokens
2. Layout metrics
3. Theme engine (Space gradients)
4. Motion
5. Platform differences
6. Selector map proposal for Open Mods
7. Appendix A: every custom property (generated)
8. Appendix B: every CSS transition and animation (generated)
9. Appendix C: every JS animation call (generated)

---

## 1. Tokens

### 1.1 How Zen defines tokens

- Zen keeps design tokens in JSON (`src/zen/tokens/base.tokens.json`, `theme.tokens.json`, `components/*.tokens.json`). A script (`npm run tokens`, `src/zen/tokens/tokens.mjs`) writes them into `src/zen/common/styles/zen-tokens.css`, which carries a "do not edit" header (`src/zen/common/styles/zen-tokens.css:7`).
- `zen-theme.css` includes `zen-tokens.css` and then defines the derived theme variables (`src/zen/common/styles/zen-theme.css:8`).
- Zen patches Firefox's shared design tokens: the four Firefox radii are multiplied by the squircle factor (xsmall 2px, small 4px, medium 8px, large 16px, each times `--zen-squircle-value`), the panel shadow becomes `--zen-big-shadow`, and the panel shadow margin becomes 8px (`src/toolkit/themes/shared/design-system/dist/tokens-shared-css.patch:18-36`).
- Dark mode uses the CSS `light-dark(a, b)` function almost everywhere. The value before the comma is the light value; the value after is the dark value. The active scheme comes from `color-scheme` on the element (section 1.8).
- `src/zen/tokens/firefox.tokens.json` lists the Firefox variables Zen reads but does not own, for example `--tab-min-height`, `--toolbox-textcolor`, `--urlbar-height` (`src/zen/tokens/firefox.tokens.json:28-37`).

### 1.2 Base scales

All in `src/zen/common/styles/zen-tokens.css`.

| Scale | Values | Lines |
|---|---|---|
| Space (`--zen-space-N`) | 2, 3, 4, 5, 5.5, 6, 7, 8, 9, 10, 12, 13, 14, 15, 16, 18, 20, 22, 24, 25, 26, 28, 32, 36, 40, 45, 48, 50, 64, 100 px | 13-42 |
| Size (`--zen-size-N`) | 1.5, 2, 2.5, 3, 4, 5, 6, 8, 9, 10, 13, 14, 15, 18, 22, 25, 26, 28, 30, 34, 36, 38, 40, 42, 44, 46, 50, 52, 56, 60, 64, 70, 80 px | 45-77 |
| Radius (`--zen-border-radius-N`) | 1, 2, 4, 5, 6, 8, 10, 12, 14, 15, 16, 18, 20, 22, 24, 30 px; `round` = 50%; `pill` = 999px | 80-97 |
| Font size (`--zen-font-size-N`) | 8, 10, 11, 12, 13, 14, 15, 16 px; 8pt, 10pt, 11pt, 20pt | 100-111 |
| Font weight | `medium` = 500 | 114 |
| Opacity (`--zen-opacity-N`) | 0.1, 0.15, 0.2, 0.3, 0.35, 0.4, 0.45, 0.5, 0.6, 0.7, 0.75, 0.8, 0.85, 0.9 | 117-130 |
| Contrast colors (`--zen-color-contrast-N`) | black at N% alpha in light, white at N% alpha in dark; N = 10, 30, 40, 50, 70, 80 | 133-138 |
| Shadows | hairline: 0 0 1px 1px black 10%; ring: 0 0 0 2px black 10%; glow-small: 0 0 6px 1px black 10%; glow: 0 0 6px 2px black 10% | 141-144 |

Firefox scales that Zen uses (upstream, from the shipped build):

| Token | Value | Source |
|---|---|---|
| `--size-item-xsmall/small/medium/large/xlarge` | 12 / 16 / 24 / 32 / 48 px | `omni:gre/chrome/toolkit/skin/classic/global/design-system/tokens-shared.css:500-504` |
| `--icon-size-xsmall/small/medium/large/xlarge` | 12 / 16 / 20 / 24 / 32 px | same file:402-406 |
| `--space-xxsmall … xxlarge` | 0.125, 0.25, 0.5, 0.75, 1, 1.5, 2 rem | same file:514-520 |
| `--border-radius-circle` | 9999px | same file:31 |
| `--color-black-alpha-N`, `--color-white-alpha-N` | `oklch(0 0 0 / N%)` and `oklch(1 0 0 / N%)` | same file:225-233, 340-348 |
| `--font-weight-semibold` | 600 | same file:393 |
| `--inactive-window-transition` | 0.2s ease (0s when reduced motion) | `omni:browser/chrome/browser/skin/classic/browser/browser-shared.css:170,184` |

`rem` in chrome documents follows the root font size, which Firefox takes from the OS UI font. The px value of every rem token is therefore OS-dependent. Linux measured (`measure.json` `sidebar_rem_sizes.root_font_size_px`, `sidebar_rem_sizes.rem_tokens_px`, `sidebar_rem_sizes.sidebar_elements`): root `1rem` = 13.3333px (`Sans`); `--space-xxsmall`…`xxlarge` = 1.67 / 3.33 / 6.67 / 10 / 13.33 / 20 / 26.67 px; `--zen-button-padding` = 8px 16px; `--font-size-small/large/xlarge` = 12 / 15.1 / 19.57 px; active tab text = 13.3333px, URL bar = 14px, Space indicator name = 13px, workspaces footer = 10px, toolbox padding = `0px 5px 5px`, tab content padding = `0px 8px`. **guess**: 13px on macOS. **capture** the root font size on macOS and Windows before converting rem values there.

### 1.3 Core theme variables

| Variable | Light | Dark | Source |
|---|---|---|---|
| `--zen-border-radius` (outer window radius) | runtime: macOS 10px (11px on Tahoe), Windows 9px, Linux the GTK CSD titlebar radius or 8px; pref `zen.theme.border-radius` > 0 overrides. CSS fallback 7px | same | `src/zen/common/zenThemeModifier.js:112-150`, `src/zen/common/styles/zen-theme.css:13`, `prefs/zen/theme.yaml:58` |
| `--zen-element-separation` (gap between sidebar, content and window edge) | runtime from pref `zen.theme.content-element-separation`, default 8, max 12. Becomes 0.1px in borderless fullscreen with Compact Mode, and in Little Open windows; 0.1px sets the `zen-no-padding` root attribute | same | `src/zen/common/zenThemeModifier.js:156-202`, `prefs/zen/theme.yaml:8` |
| `--zen-primary-color` | pref `zen.theme.accent-color`, default the OS `AccentColor`; overwritten per Space by the theme engine | same | `src/zen/common/styles/zen-theme.css:14`, `zenThemeModifier.js:206-215` |
| `--zen-branding-paper` / `--zen-branding-dark` | #e2e2e2 / #101010 | | `zen-tokens.css:504-505` |
| `--zen-branding-bg` | paper | dark | `zen-theme.css:20` |
| `--zen-colors-primary` | primary 50% + black | primary 20% + branding bg | `zen-theme.css:24-27` |
| `--zen-colors-secondary` | colors-primary 20% + white | primary 30% + branding bg | `zen-theme.css:28-31` |
| `--zen-colors-tertiary` | primary 2% + white | primary 1% + branding bg | `zen-theme.css:32-35` |
| `--zen-colors-hover-bg` | primary 90% + white | primary 90% + branding bg | `zen-theme.css:37-40` |
| `--zen-colors-border` | secondary 50% transparent | secondary 20% + rgb(79,79,79) | `zen-theme.css:45-48` |
| `--zen-urlbar-background` | primary 3% + #f4f4f4 | primary 4% + rgb(24,24,24) | `zen-theme.css:59-62` |
| `--zen-toolbar-element-bg` (tab icon tiles, Essentials, URL bar field) | toolbox text color 8% (oklch mix) | 15% | `zen-theme.css:142-145` |
| `--zen-toolbar-element-bg-hover` | black 8% | white 10% | `zen-tokens.css:513` |
| `--toolbarbutton-background-color-hover` (also tab hover) | branding-bg-reverse 7% | same rule | `zen-theme.css:164-168,262` |
| `--toolbarbutton-background-color-active` | branding-bg-reverse 10% | same rule | `zen-theme.css:181-185` |
| `--toolbar-background-color` | white 60% | white 15% | `zen-theme.css:179` |
| `--zen-main-browser-background` (window fill without a Space theme) | rgb(235,235,235) | #1b1b1b | `zen-theme.css:205` |
| `--zen-browser-content-background` (behind web pages) | #ffffff | #202020 | `zen-tokens.css:235` |
| `--zen-big-shadow` (content card, panels) | rgba(0,0,0,0.24) 0 3px 8px | same | `zen-tokens.css:508` |
| `--arrowpanel-background` | rgb(244,244,244) | rgb(31,31,31) | `zen-theme.css:252` |
| `--zen-dialog-background` | #fafafa | #1c1c1c | `zen-tokens.css:503` |
| `--zen-panel-translucent-background` (macOS non-native panels) | rgb(252 252 252 / 65%) | rgb(16 16 16 / 65%) | `zen-tokens.css:346` |
| `--panel-separator-color` | currentColor 15% | same | `zen-theme.css:254` |
| `--toolbar-text-color` | black 80% | white 80% | `zen-theme.css:211` |
| `--zen-tabs-dimmed-text-color` ("New Tab" row, Space name) | currentColor 70% | same | `zen-tokens.css:440`, `src/zen/tabs/zen-tabs/vertical-tabs.css:1483-1486` |
| `--zen-input-border-color` | #cccccc | rgb(66,65,77) | `zen-tokens.css:520` |
| `--zen-accent-button-background` | primary in oklch with L clamped to 0.35–0.6 | L clamped to 0.55–0.7 | `src/zen/common/styles/zen-buttons.css:152-155` |
| `--zen-accent-button-color` | L 0.35–0.6 | L 0.7–0.85 | `zen-buttons.css:148-151` |
| `--zen-sidebar-themed-icon-fill` | primary 50% + black | colors-primary 15% + #ebebeb | `zen-theme.css:271` |
| `--zen-squircle-value` (superellipse factor) | 1.3; Windows 2.3 | same | `zen-theme.css:218-222` |
| `--zen-native-inner-radius` (content card radius) | max(5px, (border-radius − separation/2) × squircle) | same | `zen-theme.css:273-280` |
| `--zen-active-tab-scale` (pressed tab) | 0.98; macOS 0.985 | same | `zen-theme.css:256-259` |
| `--toolbarbutton-border-radius` | 6px | | `zen-theme.css:215` |
| `--button-border-radius` | 8px | | `zen-theme.css:116` |
| `--zen-button-padding` | 0.6rem 1.2rem | | `zen-tokens.css:516` |
| `--zen-toolbar-button-inner-padding` | 6px | | `zen-tokens.css:517` |

Private windows: primary color rgb(11,10,11), window fill is that color 90% over the themed toolbar background, toolbox text white 80%, scheme forced dark (`zen-theme.css:238-245`).

Corner shape: when `layout.css.corner-shape.enabled` is on, every element (except those with class `no-squircles` and the exclusion list) gets `corner-shape: superellipse(--zen-squircle-value)` (`zen-theme.css:350-358`). The content card uses a round corner with radius `inner-radius / squircle` (`src/zen/common/styles/zen-browser-container.css:12-15`). Open Desktop must reproduce the superellipse corner on sidebar items, Essentials and the URL bar; plain `border-radius` is not equal.

### 1.4 Tabs

| Item | Value | Source |
|---|---|---|
| Selected tab background | light: 98% white-80% + 2% primary; dark: 95% white-15% + 5% primary | `src/zen/spaces/zen-workspaces.css:398-401` |
| Selected tab shadow | 0 0.8px 1.5px 0, black 15% (light) or black 5% (dark) | `zen-workspaces.css:402` |
| Hover background | `--toolbarbutton-background-color-hover` | `zen-theme.css:262` |
| Tab corner radius (expanded sidebar) | `--border-radius-medium` = 14px on the toolbox; `--tab-border-radius` 8px for buttons inside tabs | `src/zen/tabs/zen-tabs/vertical-tabs.css:259-260,399` |
| Favicon | `fill-opacity` 0.5; radius 4px; missing icon shows a blank icon on `--zen-toolbar-element-bg` | `vertical-tabs.css:381-391` |
| Close / reset button | 24px box (`--size-item-medium`), padding 4px, drawn as two 15px × 1.5px bars rotated ±45°; hover bg currentColor 10%, press 20% | `vertical-tabs.css:965-1008,1083-1094` |
| Reset button (pinned tabs, not Essentials) | collapsed (`visibility: collapse`) until the row is hovered; bars at 0° and 12px long (a minus sign), or 45°/15px if pref `zen.pinned-tab-manager.close-shortcut-behavior` is `close` | `src/zen/tabs/zen-tabs/vertical-tabs.css:716-730,942-944,1010-1018` |
| Reset-pin button (pinned tab moved off its pinned URL, attribute `zen-pinned-changed`) | the current favicon stays in place; the original icon sits at opacity 0 in the 33.33px box and shows only when that box is hovered (hiding the current favicon, moving the label up 6px, and showing the sublabel) | `src/zen/tabs/zen-tabs/vertical-tabs.css:676-714,946-948,1038-1076`, `.re/zen-capture/pinned-changed.json` |
| Reset-pin divider | 2.5px × 16px bar, rotated 15°, color `--zen-tabs-reset-pin-separator-background` (black-ish 30% / white 30%) | `vertical-tabs.css:1060-1071`, `zen-tokens.css:434` |
| Sublabel (e.g. "Back to pinned URL") | x-small, opacity 0.6 when shown; label moves up 6px | `vertical-tabs.css:534-556` |
| Tab font size | macOS 1.25rem; Windows 14px; Linux inherits the system font | `vertical-tabs.css:316-322`, `zen-tokens.css:437` |
| Tab label fade | 1em (`--tab-label-mask-size`) on overflowing labels; 2em only for hovered horizontal tabs | `omni:browser/chrome/browser/skin/classic/browser/tabbrowser/tabs.css:266,986-997,1045,1053-1056` |
| Context (container) line | 3px wide | `vertical-tabs.css:401-404` |
| Unloaded tab | opacity 0.5, no grayscale filter | `src/browser/themes/shared/tabbrowser/tabs-css.patch` (removed filter lines) |
| Throbber | hidden by default (`zen.theme.hide-tab-throbber` true); the favicon stays visible | `vertical-tabs.css:1488-1495`, `prefs/zen/theme.yaml:41` |

### 1.5 Essentials

| Item | Value | Source |
|---|---|---|
| Tile height (expanded sidebar) | 46px (`--tab-min-height` on `#zen-essentials`) | `vertical-tabs.css:611-613` |
| Grid | auto-fit columns, min width max(23.7%, tile height + 4px), gap 4px. Measured: 3 columns at both 186px and 230px sidebar widths with 6, 7 (no `data-hack-type`), and 9 Essentials — tile box 55.33 × 50 px (`.tab-background` 51.33 × 46 px) at 186px, and 70 × 50 px (`.tab-background` 66 × 46 px) at 230px | `vertical-tabs.css:1243-1266`, `measure.json` (`essentials_grid.w186_n6`, `w186_n7`, `w186_n9`, `w230_n6`, `w230_n7`, `w230_n9`) |
| Grid variants | `data-hack-type` 1: min 30%, auto width; 2: two 23% tracks; 3: min max(25%, 48px) | `vertical-tabs.css:1253-1261` |
| Padding (single toolbar) | 6px top, 2px bottom | `vertical-tabs.css:1270-1273` |
| Unselected tile bg | `--zen-toolbar-element-bg`, no border | `vertical-tabs.css:1296-1299` |
| Hover tile bg | black 10% (light) / selected color (dark) | `vertical-tabs.css:1329-1332` |
| Selected tile | inner plate inset 2px, radius 14 − 2 px, bg white 85% (light) or primary mixed with gray 85% (dark); default theme dark uses rgba(68,64,64,0.85); hover 80% / 75% | `vertical-tabs.css:1353-1374` |
| Selected tile glow | the favicon, blurred 20px, scaled to 200% (inset −50%), behind the plate; pref `zen.theme.essentials-favicon-bg` (default true) | `vertical-tabs.css:1334-1349`, `prefs/zen/theme.yaml:17` |
| Unread dot | 2px dot, 5px from the bottom; pref `zen.theme.essentials-unread-dot` (off in release) | `vertical-tabs.css:1306-1317` |
| Collapsed sidebar | one column, centered | `vertical-tabs.css:778-785` |
| Glance child on an Essential | 34px wide, 16px high pill at the top right with a 2px contrast-40 border | `vertical-tabs.css:459-474` |
| Empty container | 2px tall (y 78–80); Space header sits at y 80 with pinned rows directly under it at y 124 | `.re/zen-capture/pinned.json` |

### 1.6 URL bar

| Item | Value | Source |
|---|---|---|
| Field background (in sidebar) | `--zen-toolbar-element-bg`; hover `--zen-toolbar-element-bg-hover` | `src/zen/common/styles/zen-omnibox.css:65-89` |
| Container height | 48px; 52px when it breaks out in single-toolbar mode; floating 62px | `zen-omnibox.css:24,50,471` |
| Results row min height | 45px; results padding 12px | `zen-omnibox.css:23,33` |
| Floating URL bar | centered horizontally; top = (window height − max(333px, bar height)) / 2; width min(window width / 1.5, 750px), at least min(90%, 62rem) | `zen-omnibox.css:468-497`, `src/zen/common/modules/ZenUIManager.mjs:13-14,380-391` |
| Floating radius | 15px | `zen-omnibox.css:285-288` |
| Floating fill | white / rgb(26,26,26); with acrylic (`zen.theme.acrylic-urlbar`, default true) white 94% / rgb(26,26,26) 85% plus 40px backdrop blur | `zen-omnibox.css:264-282`, `prefs/zen/theme.yaml:23` |
| Floating outline | 0.5px, black 20% (light) / #4a4a4a (dark); offset 0 light, −1px dark | `zen-omnibox.css:277-278`, `zen-tokens.css:451`, `src/zen/common/styles/schemes/*.inc.css` |
| Floating shadow | 0 30px 140px −15px, black 80% (light) / 60% (dark) | `zen-tokens.css:447` |
| Floating font size | 1.15em; macOS 1.5em | `zen-omnibox.css:476-481` |
| Copy-link and site-settings buttons (single toolbar) | hidden (`opacity: 0; visibility: collapse`) until the pointer is in the sidebar (or a popup is open / empty tab); 26px boxes; icons use `currentColor` (`fill-opacity: 0.8` on copy-link, `--urlbar-icon-fill-opacity` 0.72 on site-settings) | `src/zen/common/styles/zen-omnibox.css:132,149-169,406-411`, `src/zen/urlbar/ZenSiteDataPanel.sys.mjs:59,166-167`, `src/browser/themes/shared/zen-icons/icons.css:1124-1127`, `omni:browser/chrome/browser/skin/classic/browser/urlbar/urlbar.tokens.css:72`, `.re/zen-capture/hover.json` |

### 1.7 Compact Mode surfaces

| Item | Value | Source |
|---|---|---|
| Floating sidebar bg | #e9e9e9 / #101010 | `zen-tokens.css:249` |
| Acrylic variant (pref `zen.theme.acrylic-sidebar`, off in release) | same colors at 80%, 42px backdrop blur | `zen-tokens.css:250`, `src/zen/compact-mode/zen-compact-mode.css:32-40` |
| Outline | 1px white 15%, offset −1px | `zen-compact-mode.css:17-21`, `zen-tokens.css:253` |
| Shadow | `--zen-big-shadow` | `zen-compact-mode.css:15` |
| Radius | inner radius minus a fix (−2, −4 or +6 px by case) | `zen-compact-mode.css:27`, `src/zen/compact-mode/sidebar.inc.css:50-60` |
| Float distance from window edge | element separation; 10px when no padding | `sidebar.inc.css:46,58` |

### 1.8 Light and dark selection

- Pref `zen.view.window.scheme`: 0 dark, 1 light, 2 follow the OS (default) (`prefs/zen/view.yaml:43`). It applies the dark or light scheme to the window, panels, menus, the generic background, the open URL bar and content browsers (`zen-theme.css:311-337`).
- A Space with a theme sets `zen-should-be-dark-mode` on the root. It forces the scheme of `#browser` (sidebar and toolbars) from the Space colors, independent of the OS (`zen-theme.css:339-345`; algorithm in section 3.6).
- Dark scheme also sets the URL bar outline offset to −1px; light sets 0 (`src/zen/common/styles/schemes/dark.inc.css`, `light.inc.css`).

---

## 2. Layout metrics

### 2.1 Window and content card

| Metric | Value | Source |
|---|---|---|
| Window min height | 495px | `zen-tokens.css:238`, `zen-theme.css:299` |
| Gap around content card | `--zen-element-separation` (default 8px) on right and bottom; 0 on the sidebar side; 0 at the top (the top bar supplies it) | `src/zen/common/styles/zen-browser-ui.css:276-289` |
| Gap between sidebar and card, and between split panes | element separation | `zen-browser-ui.css:291-296` |
| Content card radius | `--zen-native-inner-radius` / squircle, with a round corner | `zen-browser-container.css:12-15` |
| Content card shadow | `--zen-big-shadow` (omitted when `zen-no-padding`) | `zen-browser-container.css:11-12` |
| Transparent-page fill | white 60% / white 10% | `zen-browser-container.css:8` |
| Window background (transparent platforms) | transparent; the Space gradient paints the window | `zen-theme.css:301-309` |
| Window background (opaque) | `--zen-themed-toolbar-bg-transparent` = branding bg / #171717 | `zen-theme.css:228`, `zen-browser-ui.css:247-248` |
| Inactive window (pref `zen.view.grey-out-inactive-windows`, default true) | app wrapper background becomes the OS `InactiveCaption` color | `zen-browser-ui.css:252-256`, `prefs/zen/view.yaml:31` |
| Inactive titlebar opacity | 0.8 | `zen-browser-ui.css:15` |

### 2.2 Sidebar

| Metric | Value | Source |
|---|---|---|
| Default width | macOS 230px; Windows and Linux 186px; double-click on the splitter resets it | `src/zen/common/sys/ZenCustomizableUI.sys.mjs:59-60,246-252` |
| Min width (runtime, wins over CSS) | macOS 169px; others 152px; 117px + caption-button width when the caption buttons sit in the sidebar (single toolbar, buttons on the sidebar side). **capture** the Windows caption width | `src/zen/common/modules/ZenVerticalTabsManager.mjs:353-372,680-694` |
| Min width (CSS fallback) | 163px | `vertical-tabs.css:558-559` |
| Max width | pref `zen.view.sidebar-expanded.max-width`, 500px (not applied in Compact Mode) | `prefs/zen/view.yaml:5`, `ZenVerticalTabsManager.mjs:680-694` |
| Collapsed width | 48px tab + 2 × 6px padding = 60px | `vertical-tabs.css:744-753` |
| Collapsed width in Compact Mode | 62px (set on `#navigator-toolbox` inside the Compact Mode rules) | `src/zen/compact-mode/sidebar.inc.css:44-45` |
| Inner padding | 5px; macOS 6px; collapsed 6px. Top padding 0 when expanded | `vertical-tabs.css:84-92,558-562,746` |
| Splitter | width = toolbox padding; inset by element separation top and bottom; radius 4px; color accent button background; hidden, shows at 80% after 0.2s hover | `zen-browser-ui.css:429-447` |
| Top button row (single toolbar) | 36px; macOS 38px | `vertical-tabs.css:1125-1129` |
| Space indicator row | 44px expanded; 38px collapsed; 42px in unsynced windows | `zen-theme.css:230-249` |
| Pinned / normal separator | 22px tall row with a 1px line (black 10% / white 10%) plus a "Clear" button; macOS 5px side padding. At rest the button label and icon are hidden (opacity 0) and the line runs under the button to x 177 (`calc(100% - 4px)`). With the pointer in the sidebar, the button's line hides and the label shows at 50% opacity (100% on button hover), 10px, weight 500, padding 3 3 3 8 px. Collapses to 0 (`hide-separator`) when the Space's normal-tab list has at most one visible child that is not hidden, closing or the empty tab; pinned tabs do not matter. The default capture shows it with no pinned tabs | `src/zen/tabs/zen-tabs/vertical-tabs.css:134-243`, `src/zen/spaces/ZenSpace.mjs:76-86`, `src/zen/spaces/ZenSpaceManager.mjs:3127-3168`, `locales/en-US/browser/browser/zen-workspaces.ftl:94-95`, `.re/zen-capture/pinned.json`, `.re/zen-capture/hover.json` |
| Footer button size | 16px icons; macOS 17px (toolbar), 18px (footer) | `zen-theme.css:169-172`, `vertical-tabs.css:478-483` |
| Footer gap | 4px | `vertical-tabs.css:485-489` |
| Scroll edge hairlines | 1px black 8% / white 8%, shown when not scrolled to start or end | `zen-workspaces.css:439-474` |
| Scroll bottom space when overflowing | 3 tab heights + 4 tab margins | `zen-workspaces.css:431` |
| Locked Space | tab list blur 6px, opacity 0.6 | `zen-workspaces.css:544-548` |

### 2.3 Tab row

| Metric | Value | Source |
|---|---|---|
| Row content height | 36px (Firefox default density; Zen locks `browser.nova.enabled` and `sidebar.verticalTabs` off) | `omni:browser/chrome/browser/skin/classic/browser/tabbrowser/tabs.css:31-32`, `prefs/firefox/browser.yaml:36-38,117-119` |
| Vertical margin | 2px above and below on `.tab-background`; measured tab row height 40px CSS (`.tab-background` 36px CSS) and row pitch 40px CSS (40px physical at DPR 1, 80px physical at DPR 2) | `vertical-tabs.css:329`, `measure.json` (`tab_row.dpr_1`, `tab_row.dpr_2`) |
| Horizontal padding | 8px; icon end margin 8.5px | `vertical-tabs.css:658-660` |
| Icon side margins (expanded) | end = inner padding 10px; start = 10/3 px | `vertical-tabs.css:568-571,732-739` |
| Folder indent | 14px per level (JS can override) | `src/zen/folders/zen-folders.css:55` |
| Collapsed tab | 48px square background | `src/browser/themes/shared/tabbrowser/tabs-css.patch:9` |
| Split-view tab group row | 28px | `src/zen/split-view/zen-split-group.inc.css:67` |
| New Tab row | same height as a tab; dimmed text; at the top of the list (pref `zen.view.show-newtab-button-top`, default true) | `vertical-tabs.css:1162-1226`, `prefs/zen/view.yaml:37` |

### 2.4 Toolbars

| Metric | Value | Source |
|---|---|---|
| Toolbar height | 38px; macOS 42px | `zen-theme.css:152-155` |
| Single-toolbar nav bar | 37px | `zen-browser-ui.css:241-244` |
| Top bar shown on hover (single toolbar, with bookmarks or hidden controls) | 34px; collapses to element-separation height when not hovered | `src/zen/tabs/zen-tabs/vertical-tabs-topbar.inc.css:7-32` |
| With bookmarks bar | toolbar height + 30px | `zen-theme.css:158-162` |
| Toolbar button outer padding | 4px | `zen-theme.css:157` |
| Browser toolbar (site toolbar) | 34px; developer 40px | `zen-tokens.css:225-226` |
| Panel radius | Firefox default 6px (12px variant); macOS 10px, Tahoe 12px | `omni:gre/chrome/toolkit/skin/classic/global/popup.css:19,27`, `src/zen/common/styles/zen-popup.css:43-48` |
| Panel menu item padding | 6px | `zen-popup.css:39` |

### 2.5 Window controls area (macOS)

- The traffic-light container has 8px end margin and 3px block padding; the buttons start at the toolbox padding (`zen-browser-ui.css:310-318`).
- Mono window controls (pref `zen.widget.mac.mono-window-controls`, default true on macOS): three dots drawn in `--zen-toolbar-element-bg`, radius 6px (7px on Tahoe), cell 20px × 22px (23px × 22px on Tahoe). The real buttons stay at opacity 0 until the container gets `zen-has-hover` (`zen-browser-ui.css:320-345`, `prefs/zen/view.yaml:12`).

---

## 3. Theme engine (Space gradients)

Main source: `src/zen/spaces/ZenGradientGenerator.mjs`. Picker markup: `src/browser/base/content/zen-panels/theme-picker.inc`.

### 3.1 Stored model

A Space theme is an object with `type: "gradient"`, `gradientColors`, `opacity` (default 0.5), `texture` (0 to 1), `textureType` (default "grain") (`ZenGradientGenerator.mjs:1867-1880`).

Each entry in `gradientColors` (`ZenGradientGenerator.mjs:2432-2470`):

| Field | Meaning |
|---|---|
| `c` | `[r, g, b]` (0–255), or a CSS color string when `isCustom` |
| `isCustom` | true for a color typed in the custom color input |
| `isPrimary` | one entry is primary; if none is marked, the first becomes primary (`src/zen/spaces/ZenGradientGenerator.mjs:2302-2310`) |
| `algorithm` | the harmony name in use ("complementary", "analogous", …, "floating") |
| `lightness` | 0–100, used by the explicit-lightness picker type |
| `position` | `{x, y}` dot position in the picker pad, rounded px |
| `type` | `"explicit-lightness"` (default), `"explicit-black-white"`, or other |

At most 3 colors (`MAX_DOTS`, `src/zen/spaces/ZenGradientGenerator.mjs:170`). The gradient cache key is the JSON of (theme, window dark mode, native accent when the theme has no colors) (`src/zen/spaces/ZenGradientGenerator.mjs:2550-2557`).

### 3.2 Color picker: position to color

The pad is 364px square (panel width 364px, padding 10px) (`src/zen/spaces/zen-gradient-generator.css:8-9`, `ZenGradientGenerator.mjs:738-746`). A dot position maps to a color (`src/zen/spaces/ZenGradientGenerator.mjs:759-804`):

1. Shift by the dot half size (29px). Expand the pad by 30px on each side. Center = half of the expanded size. Radius = (expanded width − 30) / 2.
2. Hue = angle from center, in degrees, 0–360 (atan2 of y, x).
3. n = 1 − min(distance / radius, 1). The center gives n = 1; the edge gives n = 0.
4. Type `explicit-lightness`: color = HSB(hue, saturation n, brightness `lightness`/100). Lightness comes from the stored value or the preset.
5. Other types: saturation = 90 + (1 − n) × 10 percent; lightness = round((1 − n) × 100); color = HSL.
6. Type `explicit-black-white`: saturation 0, lightness = round((1 − n) × 100).

The reverse mapping for a stored RGB uses HSL hue as the angle and saturation as the distance (`src/zen/spaces/ZenGradientGenerator.mjs:738-757`).

### 3.3 Harmonies

When a Space has more than one dot, the extra dots follow the primary dot at a fixed hue offset and the same distance from center (`src/zen/spaces/ZenGradientGenerator.mjs:360-369,1011-1136`):

| Harmony | Offsets from primary | Dots |
|---|---|---|
| floating | none (free dots) | any |
| complementary | 180° | 2 |
| singleAnalogous | 310° | 2 |
| splitComplementary | 150°, 210° | 3 |
| analogous | 50°, 310° | 3 |
| triadic | 120°, 240° | 3 |

Adding a dot picks the harmony with one more angle; removing picks one with one fewer (3 analogous → 2 singleAnalogous) (`src/zen/spaces/ZenGradientGenerator.mjs:1047-1061`). Dot moves animate with a spring, duration 0.4s, bounce 0.3 (`src/zen/spaces/ZenGradientGenerator.mjs:1169-1187`).

Presets: 6 pages of 9 swatches (single color, analogous triple, pastel single, pastel triple, dark single, dark triple) and one page of 9 grays from black to light gray. Each swatch stores a position, lightness and harmony (`theme-picker.inc:30-146`).

### 3.4 Gradient rendering

Constants (`ZenGradientGenerator.mjs:7-30`): layer alpha 0.2–0.88, translucent layer alpha 0.85–0.88, window alpha 0.35–1, text opacity 0.9, text tint 0.12, 12 gradient stops, base gradient spans 0 to 0.75 of its axis, overlay max alpha 0.9, 64 overlay strips, overlay angle 180°, reference aspect 16:10, dark underlay rgb(19,19,19), light underlay white, custom gradient angle −30°.

Intensity. The opacity slider runs from 0.30 to 0.8 on macOS and 0.25 to 0.8 elsewhere, start value 0.4 (`theme-picker.inc:169-177`). Let i = (opacity − min) / (max − min), clamped to 0–1 (`src/zen/spaces/ZenGradientGenerator.mjs:1511-1520`). Then:

- layerAlpha = 0.2 + 0.68 × i² (`src/zen/spaces/ZenGradientGenerator.mjs:1523-1528`)
- translucentLayerAlpha = 0.85 + 0.03 × i² (`src/zen/spaces/ZenGradientGenerator.mjs:1530-1535`)
- windowAlpha = 0.35 + 0.65 × i² (`src/zen/spaces/ZenGradientGenerator.mjs:1538-1543`)

Translucency. The window can be transparent on macOS, on Windows with Mica, and on Linux when `zen.widget.linux.transparency` is on (`src/zen/spaces/ZenGradientGenerator.mjs:1497-1508`). The sidebar/toolbar layer is translucent only when pref `zen.theme.acrylic-sidebar` is on (off in release) (`src/zen/spaces/ZenGradientGenerator.mjs:180-183,1629-1633`).

Paint of one color (`src/zen/spaces/ZenGradientGenerator.mjs:1645-1657`): composite the color over the underlay (dark or light by window scheme) at paintAlpha (translucentLayerAlpha when translucent, else layerAlpha). When translucent, emit that RGB with alpha = windowAlpha; else emit it opaque.

Algorithm `getGradient(colors, forToolbar)` (`src/zen/spaces/ZenGradientGenerator.mjs:1776-1842`):

1. No colors. Window: transparent platforms give black 40% in dark; transparent in light (white 40% on Linux, gh-15334); opaque platforms give #131313 dark, #e9e9e9 light. Toolbar: rgb(23,23,26) dark or rgb(240,240,244) light, alpha 0.6 with acrylic sidebar, else 1 (`src/zen/spaces/ZenGradientGenerator.mjs:1478-1486,1781-1797`).
2. One color. A custom color paints as typed. Otherwise paint it as above (`src/zen/spaces/ZenGradientGenerator.mjs:1741-1747`).
3. Any custom color among several: a linear gradient at −30°, equal stops, each painted as above (`src/zen/spaces/ZenGradientGenerator.mjs:1801-1807`).
4. Two or three colors. Order with the primary first. Build a base linear gradient of 12 stops. Stop k (0–11) at position p = k/11 mixes color 0 to color 1 at t = clamp(p / 0.75, 0, 1), then paints it. The angle and stop positions come from CSS so the gradient runs corner to corner at any window size (section 3.5) (`src/zen/spaces/ZenGradientGenerator.mjs:1808-1837`).
5. Three colors add an overlay that fades color 2 in toward the bottom (transparent at the top, strongest at the bottom): 64 vertical strips, each a 180° linear gradient with 12 stops. For strip u and stop v, the base color under it is the base mix at that point; the target is the linear-light mix of base and color 2 at t × 0.9; the stop alpha is solved per channel so that painting the stop over the base gives the target (`src/zen/spaces/ZenGradientGenerator.mjs:1678-1739`). Strip width rounds up to whole px.

Color mixing. `mixBase` interpolates in OKLab. With the 1.26b constants `kGradientChroma = 0` and `kGradientHueEase = 0`, it reduces to a plain OKLab lerp and its `via` argument has no effect (`src/zen/spaces/ZenGradientGenerator.mjs:1571-1613`). The overlay target uses a linear-light sRGB lerp (`src/zen/spaces/ZenGradientGenerator.mjs:1563-1569`). OKLab conversion uses the standard Björn Ottosson matrices (`src/zen/spaces/ZenGradientGenerator.mjs:65-99`).

Blank windows (no Space yet) use a fixed two-color theme: dark rgb(9,9,29) → rgb(21,9,28); light rgb(224,224,238) → rgb(248,233,228), at max intensity (`src/zen/spaces/ZenGradientGenerator.mjs:32-41,306-339`).

Where the result goes: `--zen-main-browser-background` on `#zen-browser-background`, and the toolbar version on `#zen-toolbar-background` (`src/zen/spaces/ZenGradientGenerator.mjs:2227-2235`). The background element paints the new value on `::after` and the previous one on `::before`, crossfaded by `--zen-background-opacity` (`zen-browser-ui.css:142-178`).

### 3.5 Corner-to-corner geometry

The base gradient covers the window diagonal at any aspect (`zen-browser-ui.css:107-130`). With W, H the element size and tilt 1: φ = atan2(H, W); dx = min(W, W / tan φ); dy = min(H, H × tan φ); slope = atan2(dy, dx); angle = 90° + slope; x0 = (W − dx)/2; y0 = (H − dy)/2; start = x0 cos(slope) + y0 sin(slope); span = dx cos(slope) + dy sin(slope). Stop k sits at start + (k/11) × span. The overlay uses the same math with a fixed 16:10 reference aspect (`ZenGradientGenerator.mjs:1659-1676`).

### 3.6 Text color, accent and dark mode from a Space

- Dominant color = the primary color, else the middle color. A custom color, or no colors, falls back to the native accent (`src/zen/spaces/ZenGradientGenerator.mjs:1981-1988,2384-2394`).
- Native accent: the pref color, or 50% OS accent + 50% toolbar base (light) / 80% OS accent + 20% toolbar base (dark). In dark mode the result is then 40% color + 60% black (`src/zen/spaces/ZenGradientGenerator.mjs:2340-2362`). `blendColors(a, b, p)` returns p% of a plus (100 − p)% of b (`src/zen/spaces/ZenGradientGenerator.mjs:1767-1774`).
- Dark or light (`shouldBeDarkMode`, `src/zen/spaces/ZenGradientGenerator.mjs:1844-1865`): background = the dominant color (transparent platforms) or the dominant color composited over the underlay. Title colors (`src/zen/spaces/ZenGradientGenerator.mjs:1966-1971`): `light` = 12% dominant + 88% black (near-black text for a light UI); `dark` = 12% dominant + 88% white (near-white text for a dark UI). Candidate white text = 90% `dark` title + 10% background. Candidate black text = (90 − 100 × bias)% `light` title + the rest background. Bias = pref `zen.theme.dark-mode-bias` 0.3 on transparent platforms, else 0 (`prefs/zen/theme.yaml:11`). The Space is dark when the white text has higher WCAG contrast against the background than the black text. A positive bias weakens the black text and so favors dark. Pref `zen.theme.use-system-colors` forces the window scheme.
- Toolbox text color = the matching title color at alpha 0.9 (`src/zen/spaces/ZenGradientGenerator.mjs:1975-1979`).
- UI accent (`--zen-primary-color`): in dark mode the dominant color as is; in light mode, grays stay; other colors get saturation + 0.3 (max 1) and lightness 0.4 × L + 0.6 × T, where T = 0.42, or 0.62 when the window scheme (not the Space) is dark (`src/zen/spaces/ZenGradientGenerator.mjs:1949-1964`).
- Default theme (no colors) sets root attribute `zen-default-theme` (`src/zen/spaces/ZenGradientGenerator.mjs:2237-2241`).

### 3.7 Grain and texture

- Textures: none, grain, sand, denim, tweed; default grain; first non-zero strength is 10/16 (`src/zen/spaces/ZenGradientGenerator.mjs:28-30`).
- The texture strength is a 16-step dial (0, 1/16 … 15/16) set by angle around the knob; a click or a horizontal trackpad swipe of 40px (at most once per 350ms) cycles the texture type (`src/zen/spaces/ZenGradientGenerator.mjs:552-643`).
- Rendered as a tiled image over the gradient. Effective opacity = strength × texture alpha × background opacity (`zen-browser-ui.css:180-216`).

| Texture | Tile | Alpha | Rendering | Source |
|---|---|---|---|---|
| grain | 155px | 0.7 | pixelated | `zen-browser-ui.css:39-42` |
| sand | 100px | 0.3 | pixelated | `zen-browser-ui.css:53-57` |
| denim | 100px | 0.85 | smooth | `zen-browser-ui.css:59-64` |
| tweed | 100px, 1x/1.5x/2x images | 0.85 | smooth | `zen-browser-ui.css:66-75` |

Open Desktop must draw its own texture images (hard rule 1 covers Zen's brand art). Tile size and alpha are facts we keep.

### 3.8 Space switch paint

On a switch, the current values move to the `-old` slots, the new gradient goes in, and both layers crossfade with the same spring as the tab slide (section 4) (`ZenGradientGenerator.mjs:2051-2071`, `src/zen/spaces/ZenSpaceManager.mjs:2406-2440`).

---

## 4. Motion

### 4.1 Spring models

Zen uses three spring forms. Open Desktop must reproduce each one.

1. **Motion `duration` + `bounce`** (Motion library 13.2.0, `src/zen/vendor/motion.dep`). Damping ratio ζ = clamp(1 − bounce, 0.05, 1). Duration is clamped to 0.01–10s; defaults are 800ms and bounce 0.3. Mass 1. Motion solves the natural frequency with 12 Newton steps (start 5/duration) so the decay envelope falls to 0.001 at `duration`; stiffness = ω²·mass, damping = 2ζ√(mass·stiffness) (`src/zen/vendor/motion.min.mjs`, function behind `findSpring`).
2. **Motion `visualDuration` + `bounce`**: ω = 2π / (1.2 × visualDuration); stiffness = ω²; damping = 2 × clamp(1 − bounce, 0.05, 1) × ω (same file).
3. **Zen `springProgress`**: same ω and ζ as form 2; it samples the unit spring at 120 Hz until it is within 0.01 of rest and plays the samples as a `linear` keyframe list (`src/zen/common/modules/ZenUIManager.mjs:10,194-289`). `springVisualDuration(d, bounce)` picks a visual duration so the spring is still after d ms (`src/zen/common/modules/ZenUIManager.mjs:234-237`).

Motion option keys (verified by rAF capture in `measure.json` `animations.*`). Motion builds its timing function from the `ease` option (`src/zen/vendor/motion.min.mjs`, defaulting `e.ease ?? (e.ease = "easeOut")` = `cubic-bezier(0, 0, 0.58, 1)`). Several Zen calls pass `easing` instead (tab open and close, `ZenVerticalTabsManager.mjs:177-178,220-221`; split view `src/zen/split-view/ZenViewSplitter.mjs:535-540`). Verified: Motion ignores `easing`, so tab open (120ms) and tab close (100ms) run as Motion JS rAF tweens with Motion's default `easeOut` (`cubic-bezier(0, 0, 0.58, 1)`) (`animations.tab_open`, `animations.tab_close`). Verified: a call with `bounce` but no `type` (toast hide and reuse phase 1, `ZenToasts.mjs:52,91`) runs as a tween with default `easeOut` (not a spring), whereas toast reuse phase 2 (`type: "spring"`, `bounce: 0.2`, 500ms) runs as an underdamped spring peaking at scale 1.012 (`animations.toast_hide`, `animations.toast_reuse`). Verified: `ease` next to `type: "spring"` (Compact Mode toggle on/off) has no effect; both directions run the critically damped `spring(bounce=0, duration=0.1s)` (`animations.compact_mode_toggle_on`, `animations.compact_mode_toggle_off`). Also verified by `measure.json`: Space switch slides on `spring(bounce=0, 250ms)` with a 33-stop `linear(...)` WAAPI background crossfade (`animations.space_switch`); Compact Mode reveal runs CSS `transition: translate 250ms linear(101 stops)` with 1.08% overshoot and hide runs CSS `transition: translate 150ms ease` (`animations.compact_mode_reveal`, `animations.compact_mode_hide`); Glance open runs WAAPI 400ms `ease-in-out` over 91 softened-spring keyframes (parent: WAAPI 400ms `linear` over 50 spring keyframes) and Glance close runs WAAPI 400ms `ease-out` over 91 `1-(1-t)^6` keyframes (parent: WAAPI 338.09ms `linear` over 42 spring keyframes) (`animations.glance_open`, `animations.glance_close`).

The Compact Mode reveal curve is a pre-sampled spring in CSS: 101 `linear()` stops over 0.25s, overshoot peak 1.0109 at 73%, ending at 1.0034 (`src/zen/compact-mode/sidebar.inc.css:167-269`).

Space crossfade samples Motion's spring (bounce 0, duration = switch duration) into 33 points and plays them as a `linear()` easing (`ZenSpaceManager.mjs:2406-2440`).

### 4.2 The 15 animations users see most

Ranking is ours (from frequency of the trigger), not from the source.

| # | Animation | Property and values | Timing | Trigger | Source |
|---|---|---|---|---|---|
| 1 | Tab press | scale to 0.98 (macOS 0.985); close/reset button press 0.97 | 0.1s ease | mouse down on a tab | `vertical-tabs.css:346-379`, `zen-theme.css:256-259` |
| 2 | Tab open | opacity 0→1, scale 0.95→1, bottom margin −height→0 (not for the last row) | 0.12s, Motion default ease (see 4.1) | new tab in the list | `src/zen/common/modules/ZenVerticalTabsManager.mjs:131-191` |
| 3 | Tab close | opacity 1→0, scale 1→0.95, bottom margin 0→−height | 0.1s, Motion default ease (see 4.1) | tab closed | `ZenVerticalTabsManager.mjs:195-224` |
| 4 | Space switch slide | each Space list translateX by ±100% steps; only the leaving and arriving lists animate | spring, bounce 0, duration pref `zen.workspaces.switch-animation-duration` 250ms | switch Space (shortcut, click, swipe) | `ZenSpaceManager.mjs:2468-2563`, `prefs/zen/workspaces.yaml:30` |
| 5 | Space background crossfade | new layer opacity 0→1, old 1→0, grain the same | same spring as #4, sampled to 33 points | Space switch | `ZenSpaceManager.mjs:2406-2440` |
| 6 | Essentials slide | Essentials grid translateX ±100% when the Spaces use different containers | same spring as #4 | Space switch across containers | `ZenSpaceManager.mjs:2568-2620` |
| 7 | Compact Mode sidebar reveal | translate from hidden offset to 0 | 0.25s pre-sampled spring with 1% overshoot | pointer at the window edge, popup open, renaming | `sidebar.inc.css:159-279` |
| 8 | Compact Mode sidebar hide | translate to hidden offset (100% − float − 1px) | 0.15s ease (also visibility) | pointer leaves (after keep-hover 150ms) | `sidebar.inc.css:63-80`, `prefs/zen/compact-mode.yaml` (`sidebar-keep-hover.duration` 150) |
| 9 | Compact Mode toggle | sidebar margin 0 → −width (on), −width → 0 (off) | spring bounce 0, 0.1s, easeIn / easeOut | toggle Compact Mode | `src/zen/compact-mode/ZenCompactMode.mjs:468-540` |
| 10 | Glance open | card follows an arc from the click point (90 steps, arc height 0.4 × distance, max 30px); parent page scales to 0.97 and fades to 0.3 | spring bounce 0.2, settled at pref `zen.glance.animation-duration` 400ms | open a link in Glance | `src/zen/glance/ZenGlanceManager.mjs:9-10,36-40,145-158,658-676,947-968`, `prefs/zen/glance.yaml:14` |
| 11 | Glance close | arc back to origin; parent scale 0.97→1, opacity 0.3→1 | 400ms ease-out; parent spring 267ms | close Glance | `ZenGlanceManager.mjs:1307-1365` |
| 12 | Folder collapse / expand | rows opacity and height to 0; folder start margin | 0.18s easeInOut (reveal 0.2s) | click folder | `src/zen/folders/ZenFolders.mjs:1710-1716,1782-1802` |
| 13 | Close button morph | two bars rotate from 0° and grow from 12px to 15px (the X draws in) | 0.12s ease | hover a tab | `vertical-tabs.css:984-1035` |
| 14 | Toast | scale 0→1 (spring bounce 0.2, 0.5s); hide opacity 1→0, scale 1→0.5 (0.2s); reuse pulses scale 0.2 (0.1s) | see values | toast shown (copy URL, etc.) | `src/zen/common/modules/ZenToasts.mjs:48-99` |
| 15 | Popup panels | enter 60ms, exit 50ms, fade 50ms, start scale 0.6 (non-native panels); on macOS the content fades | Firefox panel easing | open any panel or menu | `src/zen/common/styles/zen-panel-ui.css:7-28` |

Also frequent:

- URL bar search mode: bar scales 1 → 0.98 → 1 in 0.25s, plus a glow from 20px to 250px shadow in the primary color over 1s ease-out (`src/zen/urlbar/ZenUrlbarController.mjs:428-438`, `zen-omnibox.css:290-298`, `src/zen/common/styles/zen-animations.css:72-92`).
- Hidden top bar (single toolbar): height and opacity, 0.15s ease-in-out, 0.2s delay (`vertical-tabs-topbar.inc.css:17-19`, `zen-theme.css:201-202`).
- Sidebar splitter: opacity 0.2s ease-in-out, shows after 0.2s (`zen-browser-ui.css:429-447`).
- Scroll-to-tab pill: in with spring bounce 0.42, visual 0.2s, from ±10px and scale 0.5; out 0.12s easeIn to scale 0.6; hover scale 1.05 (0.15s) (`src/zen/spaces/ZenSpace.mjs:576-640`, `zen-workspaces.css:345-363`).
- Create-new "+" icon: rotates with spring stiffness 460, damping 15, mass 0.5 while its popup is open (`ZenUIManager.mjs:729-745`).
- Dialogs: fade in from −10px over 0.3s ease-out; out over 0.2s ease-in (`src/zen/common/styles/zen-panels/dialog.css:12-28`, `zen-animations.css:94-140`).
- Pinned separator: height and padding 0.08s, opacity 0.06s ease-in-out (`vertical-tabs.css:139-144`).
- Shake (error cue): x 0, −12, 8, −4, 2, 0 px over 600ms ease-out (`ZenUIManager.mjs:292-302`).
- Grain fade when not switching: 0.2s ease-in-out (`zen-browser-ui.css:218-221`).

Reduced motion: tab transitions, close-button morph, pinned separator and Space padding are wrapped in `prefers-reduced-motion: no-preference` (`vertical-tabs.css:346,998`, `zen-workspaces.css:405`). JS animations check `gReduceMotion` and skip (`ZenVerticalTabsManager.mjs:113-129`). Toasts pass `reduceMotion: false` and always animate (`ZenToasts.mjs:52,67,91`).

Every other transition, animation and JS call is listed in Appendices B and C.

---

## 5. Platform differences

| Topic | macOS | Windows | Linux | Source |
|---|---|---|---|---|
| Window backdrop | Whole-window vibrancy, material hudWindow (pref `zen.widget.macos.window-material` 1) | Mica on, pref `widget.windows.mica.toplevel-backdrop` 2 (meaning in Firefox 162 not checked; **verify**); with a value other than 1 or 2 the window gets white 20% | Opaque by default; pref `zen.widget.linux.transparency` (default false) makes it transparent | `prefs/zen/macos.yaml:7,21`, `prefs/zen/windows.yaml`, `prefs/zen/gtk.yaml:12`, `zen-theme.css:301-309` |
| Popups | Native popovers; non-native panels use 65% translucent fill; no CSS shadow | Mica popups: half-transparent fill, no animation, no CSS border or shadow | Rounded content, radius / squircle | `src/zen/common/styles/zen-panel-ui.css:30-92`, `prefs/zen/macos.yaml` (`widget.macos.native-popovers`) |
| Window radius | 10px (11px Tahoe) | 9px | GTK CSD titlebar radius, else 8px; rounded bottom corners on | `zenThemeModifier.js:120-142`, `prefs/zen/gtk.yaml` |
| Squircle factor | 1.3 | 2.3 | 1.3 | `zen-theme.css:218-222` |
| UI font | system-ui, then emoji fonts | Segoe UI Variable, Segoe UI, Tahoma… | system default (no override) | `zen-theme.css:283-295` |
| Tab font size | 1.25rem | 14px | inherited | `vertical-tabs.css:316-322` |
| Window controls | Traffic lights, shown as three mono dots until hover | Caption buttons; hidden with max-height 0 after 0.35s when the top bar hides (gh-16267) | GTK buttons | `zen-browser-ui.css:310-354`, `src/zen/compact-mode/windows-captions-fix-default.inc.css` |
| Toolbar height | 42px | 38px | 38px | `zen-theme.css:152-155` |
| Default sidebar width | 230px | 186px | 186px | `ZenCustomizableUI.sys.mjs:59-60` |
| Sidebar min width | 169px | 152px or 117px + caption width | 152px or 117px + caption width | `ZenVerticalTabsManager.mjs:353-372` |
| Sidebar padding | 6px | 5px | 5px | `vertical-tabs.css:84-92` |
| Active tab scale | 0.985 | 0.98 | 0.98 | `zen-theme.css:256-259` |
| Theme intensity slider | 0.30–0.8 | 0.25–0.8 | 0.25–0.8 | `theme-picker.inc:169-177` |
| Panel radius | 10px (12px Tahoe) | Firefox default | Firefox default | `zen-popup.css:43-48` |
| Floating URL bar font | 1.5em | 1.15em | 1.15em | `zen-omnibox.css:476-481` |
| Windows accent in titlebar | — | app wrapper uses `ActiveCaption`/`CaptionText` when the OS setting is on | — | `zen-browser-ui.css:262-265` |

Chromium mapping (all **guess**, to settle in the architecture bakeoff): macOS vibrancy → `NSVisualEffectView` material `.hudWindow` behind a transparent widget; Mica → `DwmSetWindowAttribute(DWMWA_SYSTEMBACKDROP_TYPE, DWMSBT_MAINWINDOW)` for backdrop 2; Linux transparency → ARGB visual with compositor; superellipse corners → a custom path in Views, or `corner-shape` if the WebUI engine supports it.

---

## 6. Selector map proposal for Open Mods

Open Mods are user CSS against Open Desktop's own selectors (`docs/desktop/GOAL.md`). The names below avoid Zen's brand (GOAL rule) and do not depend on internal structure. This is a proposal for the lead; nothing here is decided.

Rules:

- Elements carry a stable `data-open` name. Mods target `[data-open="…"]`, never internal ids or classes.
- State is exposed as attributes on the element, never as classes.
- Theme values are exposed as `--open-*` custom properties on `:root`. Mods may read and override them.
- One name per concept, using GLOSSARY terms.

| `data-open` | What it is | Zen selector it replaces | State attributes |
|---|---|---|---|
| `window` | root | `:root`, `#main-window` | `compact`, `sidebar-collapsed`, `sidebar-right`, `single-toolbar`, `scheme="light/dark"`, `default-theme`, `private`, `fullscreen` |
| `background` | Space gradient layer | `#zen-browser-background` | `animating` |
| `sidebar` | the sidebar | `#navigator-toolbox` | `hover` (Compact Mode shown), `resizing` |
| `sidebar-splitter` | resize handle | `#zen-sidebar-splitter` | `resizing` |
| `sidebar-top` | top button row | `#zen-sidebar-top-buttons` | |
| `sidebar-footer` | footer buttons and Space switcher | `#zen-sidebar-foot-buttons` | |
| `space-switcher` | Space icons in the footer | `#zen-workspaces-button` | |
| `essentials` | Essentials grid | `#zen-essentials`, `.zen-essentials-container` | |
| `space` | one Space page | `zen-workspace` | `active`, `locked` |
| `space-header` | Space name row | `.zen-current-workspace-indicator` | `collapsed-pinned` |
| `pinned-tabs` | pinned section | `.zen-workspace-pinned-tabs-section` | `empty` |
| `separator` | pinned / normal separator | `.pinned-tabs-container-separator` | |
| `tabs` | normal tab section | `.zen-workspace-normal-tabs-section` | |
| `tab` | any tab row or Essentials tile | `.tabbrowser-tab` | `selected`, `pinned`, `essential`, `unloaded`, `audible`, `muted`, `changed-url` (pinned tab moved off its URL), `glance` |
| `tab-icon`, `tab-label`, `tab-sublabel`, `tab-close`, `tab-reset` | tab parts | `.tab-icon-image`, `.tab-label`, `.zen-tab-sublabel`, `.tab-close-button`, `.tab-reset-button` | |
| `folder` | folder row and children | `zen-folder` | `collapsed` |
| `new-tab` | New Tab row | `#tabs-newtab-button` | |
| `urlbar` | URL bar | `#urlbar` | `floating`, `open` |
| `content` | the content card | `.browserSidebarContainer` | `split`, `glance-parent` |
| `split-splitter` | split divider | `.zen-split-view-splitter` | `orientation` |
| `glance` | Glance card | `.zen-glance-overlay` | |
| `toast` | toast | `#zen-toast-container > *` | |
| `panel` | popup panel | `panel`, `menupopup` | |

Custom properties to expose (each maps to section 1): `--open-accent` (`--zen-primary-color`), `--open-radius` (`--zen-border-radius`), `--open-gap` (`--zen-element-separation`), `--open-content-radius` (`--zen-native-inner-radius`), `--open-squircle` (`--zen-squircle-value`), `--open-sidebar-width` (`--zen-sidebar-width`), `--open-tab-height` (`--tab-min-height`), `--open-text` (`--toolbox-textcolor`), `--open-element-bg` (`--zen-toolbar-element-bg`), `--open-hover-bg` (`--toolbarbutton-background-color-hover`), `--open-selected-bg` (`--tab-background-color-selected`), `--open-content-bg` (`--zen-browser-content-background`), `--open-shadow` (`--zen-big-shadow`), `--open-space-switch-ms` (pref `zen.workspaces.switch-animation-duration`).

Zen Mods written for Zen selectors will not work unchanged. An importer that rewrites the Zen selectors in the table above is possible later (**guess** that most popular Zen Mods use only these selectors; **capture** a sample from the Zen Mods store before deciding).

---

## 7. Appendix A: every custom property

Generated by script from `src/zen/**/*.css`, `src/browser/themes/**/*.css`, the added lines of `src/browser/themes/**/*.patch` and `src/toolkit/**/*.patch`, and every JS `setProperty("--…")` call in `src/zen/**/*.mjs|js` (tests and vendor excluded). One row per definition, so a variable defined in several scopes has several rows. "Kind" is a name-based guess at the category. `light-dark(a, b)` is split into the Default/light and Dark columns. "Scope" is the nearest enclosing selector and `@media` chain. Files ending in `.inc.css` are included into another file, so their real scope also includes the includer's selector (for example `vertical-tabs-topbar.inc.css` is included at `src/zen/tabs/zen-tabs.css:41` under the single-toolbar top bar rule).

| Property | Kind | Scope (selector / @media) | Default / light | Dark | Source |
|---|---|---|---|---|---|
| `--arrowpanel-background` | color | #confirmation-hint | var(--zen-colors-primary) |  | `src/zen/common/styles/zen-popup.css:54` |
| `--arrowpanel-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgb(244, 244, 244) | rgb(31, 31, 31) | `src/zen/common/styles/zen-theme.css:252` |
| `--attention-dot-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | transparent |  | `src/zen/common/styles/zen-theme.css:209` |
| `--background` | color | .zen-swipe-add-space-progress-badge | color-mix(in srgb, var(--zen-primary-color), white 15%) |  | `src/zen/common/styles/zen-single-components.css:872` |
| `--background-color-box` | color | :root[dialogroot] | var(--zen-settings-background) |  | `src/zen/settings/zen-settings-subdialog.css:8` |
| `--background-color-canvas` | color | (patch) | var(--zen-dialog-background) |  | `src/toolkit/themes/shared/in-content/common-shared-css.patch:11 (patch line)` |
| `--bg` | color | .zen-swipe-add-space-background | color-mix(in srgb, var(--zen-accent-button-color), transparent 30%) |  | `src/zen/common/styles/zen-single-components.css:835` |
| `--button-background-color` | color | dialog::part(dialog-button) | rgba(28, 28, 28, 0.1) | rgba(255, 255, 255, .1) | `src/zen/common/styles/zen-buttons.css:21` |
| `--button-background-color` | color | dialog::part(dialog-button) » &:is(.ghost) | transparent |  | `src/zen/common/styles/zen-buttons.css:70` |
| `--button-background-color` | color | dialog::part(dialog-button) » &:is(.ghost) » &:hover | rgba(28, 28, 28, 0.1) | rgba(255, 255, 255, 0.1) | `src/zen/common/styles/zen-buttons.css:77` |
| `--button-background-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--in-content-button-background) |  | `src/zen/common/styles/zen-theme.css:119` |
| `--button-background-color-active` | color | dialog::part(dialog-button) | color-mix(in srgb, var(--button-background-color) 80%, transparent) |  | `src/zen/common/styles/zen-buttons.css:23` |
| `--button-background-color-active` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix(in srgb, currentColor 10%, transparent) |  | `src/zen/common/styles/zen-theme.css:121` |
| `--button-background-color-hover` | color | dialog::part(dialog-button) | color-mix(in srgb, var(--button-background-color) 90%, transparent) |  | `src/zen/common/styles/zen-buttons.css:22` |
| `--button-background-color-hover` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix(in srgb, currentColor 5%, transparent) |  | `src/zen/common/styles/zen-theme.css:120` |
| `--button-background-color-primary` | color | dialog::part(dialog-button) | #1c1c1c | #dddddd | `src/zen/common/styles/zen-buttons.css:24` |
| `--button-background-color-primary` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--in-content-primary-button-background) |  | `src/zen/common/styles/zen-theme.css:107` |
| `--button-background-color-primary-active` | color | dialog::part(dialog-button) | color-mix(in srgb, var(--button-background-color-primary) 90%, transparent) |  | `src/zen/common/styles/zen-buttons.css:26` |
| `--button-background-color-primary-hover` | color | dialog::part(dialog-button) | color-mix(in srgb, var(--button-background-color-primary) 95%, transparent) |  | `src/zen/common/styles/zen-buttons.css:25` |
| `--button-border-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--in-content-primary-button-border-color) |  | `src/zen/common/styles/zen-theme.css:113` |
| `--button-border-color-primary` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--in-content-primary-button-border-color) |  | `src/zen/common/styles/zen-theme.css:111` |
| `--button-primary-active-bgcolor` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--in-content-primary-button-background-active) |  | `src/zen/common/styles/zen-theme.css:109` |
| `--button-primary-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--in-content-primary-button-text-color) |  | `src/zen/common/styles/zen-theme.css:110` |
| `--button-primary-hover-bgcolor` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--in-content-primary-button-background-hover) |  | `src/zen/common/styles/zen-theme.css:108` |
| `--button-text-color-primary` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--in-content-primary-button-text-color) |  | `src/zen/common/styles/zen-theme.css:117` |
| `--color-accent-primary` | color | (patch) | var(--zen-primary-color, inherit) |  | `src/toolkit/themes/shared/tree/tree-css.patch:9 (patch line)` |
| `--color-accent-primary` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--button-background-color-primary) |  | `src/zen/common/styles/zen-theme.css:123` |
| `--color-accent-primary-active` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--button-primary-active-bgcolor) |  | `src/zen/common/styles/zen-theme.css:125` |
| `--color-accent-primary-hover` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--button-primary-hover-bgcolor) |  | `src/zen/common/styles/zen-theme.css:124` |
| `--focus-outline-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-accent-primary) |  | `src/zen/common/styles/zen-theme.css:102` |
| `--focus-outline-color` | color | #tabbrowser-tabs | transparent |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:314` |
| `--in-content-accent-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-colors-primary) |  | `src/zen/common/styles/zen-theme.css:87` |
| `--in-content-accent-color-active` | color | :host(:is(.anonymous-content-host, notification-message)),:root | currentColor |  | `src/zen/common/styles/zen-theme.css:88` |
| `--in-content-button-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix( in srgb, currentColor, transparent 90% ) |  | `src/zen/common/styles/zen-theme.css:91` |
| `--in-content-button-background-hover` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix( in srgb, currentColor, transparent 85% ) |  | `src/zen/common/styles/zen-theme.css:97` |
| `--in-content-button-text-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-secondary-btn-color) |  | `src/zen/common/styles/zen-theme.css:96` |
| `--in-content-page-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-colors-tertiary) |  | `src/zen/common/styles/zen-theme.css:135` |
| `--in-content-primary-button-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix( in srgb, var(--zen-primary-color) 40%, var(--zen-branding-bg-reverse) ) |  | `src/zen/common/styles/zen-theme.css:67` |
| `--in-content-primary-button-background-active` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix( in srgb, var(--zen-primary-color) 50%, var(--zen-branding-bg-reverse) ) |  | `src/zen/common/styles/zen-theme.css:77` |
| `--in-content-primary-button-background-hover` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix( in srgb, var(--zen-primary-color) 45%, var(--zen-branding-bg-reverse) ) |  | `src/zen/common/styles/zen-theme.css:72` |
| `--in-content-primary-button-border-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | transparent |  | `src/zen/common/styles/zen-theme.css:83` |
| `--in-content-primary-button-text-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-branding-bg) |  | `src/zen/common/styles/zen-theme.css:82` |
| `--info-bar-background-color` | color | (patch) | transparent |  | `src/toolkit/content/widgets/infobar-css.patch:14 (patch line)` |
| `--input-background-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(255, 255, 255, 0.2) | rgba(0, 0, 0, 0.2) | `src/zen/common/styles/zen-theme.css:193` |
| `--input-background-color` | color | zen-workspace-creation » & .zen-workspace-creation » & form » & .zen-workspace-creation-name-wrapper » & .zen-workspace-creation-name | transparent |  | `src/zen/spaces/create-workspace-form.css:113` |
| `--input-background-color` | color | zen-workspace-creation » & .zen-workspace-creation » & form | rgba(0, 0, 0, 0.05) | rgba(255, 255, 255, 0.05) | `src/zen/spaces/create-workspace-form.css:30` |
| `--input-border-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-input-border-color) |  | `src/zen/common/styles/zen-theme.css:227` |
| `--input-border-color` | color | zen-workspace-creation » & .zen-workspace-creation » & form » & .zen-workspace-creation-name-wrapper » & .zen-workspace-creation-name | transparent |  | `src/zen/spaces/create-workspace-form.css:112` |
| `--link-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-branding-bg-reverse) |  | `src/zen/common/styles/zen-theme.css:127` |
| `--link-color-active` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix( in srgb, var(--zen-colors-primary-foreground) 80%, transparent 20% ) |  | `src/zen/common/styles/zen-theme.css:129` |
| `--link-color-hover` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-colors-primary-foreground) |  | `src/zen/common/styles/zen-theme.css:128` |
| `--panel-background` | color | #zen-split-view-actions | transparent |  | `src/zen/split-view/zen-split-view.css:179` |
| `--panel-background-color` | color | menupopup,panel[type="arrow"]:not(#feature-callout) » @media (-moz-windows-mica-popups) | rgba(255, 255, 255, 0.5) | rgba(0, 0, 0, 0.5) | `src/zen/common/styles/zen-panel-ui.css:37` |
| `--panel-background-color` | color | menupopup,panel[type="arrow"]:not(#feature-callout) » @media (-moz-platform: macos) | transparent |  | `src/zen/common/styles/zen-panel-ui.css:74` |
| `--panel-background-color` | color | menupopup,panel | var(--arrowpanel-background) |  | `src/zen/common/styles/zen-popup.css:38` |
| `--panel-border-color` | color | menupopup,panel[type="arrow"]:not(#feature-callout) » @media (-moz-windows-mica-popups) | transparent |  | `src/zen/common/styles/zen-panel-ui.css:42` |
| `--panel-border-color` | color | menupopup,panel[type="arrow"]:not(#feature-callout) » @media (-moz-platform: macos) | transparent |  | `src/zen/common/styles/zen-panel-ui.css:75` |
| `--panel-border-color` | color | #zen-split-view-actions | transparent |  | `src/zen/split-view/zen-split-view.css:180` |
| `--panel-separator-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix(in srgb, currentColor 15%, transparent) |  | `src/zen/common/styles/zen-theme.css:254` |
| `--specia-color-2` | color | .zen-sidebar-notification-body » & .zen-sidebar-notification-link-container » &[special] | color-mix(in srgb, var(--zen-primary-color), currentColor 90%) |  | `src/zen/common/styles/zen-sidebar-notification.css:115` |
| `--specia-color-2` | color | #feature-callout » #mainContentHeader | color-mix(in srgb, light-dark(white, black), currentColor 90%) |  | `src/zen/common/styles/zen-single-components.css:667` |
| `--special-color` | color | .zen-sidebar-notification-body » & .zen-sidebar-notification-link-container » &[special] | color-mix(in srgb, var(--zen-primary-color), currentColor 50%) |  | `src/zen/common/styles/zen-sidebar-notification.css:114` |
| `--special-color` | color | #feature-callout » #mainContentHeader | color-mix(in srgb, light-dark(white, black), currentColor 50%) |  | `src/zen/common/styles/zen-single-components.css:666` |
| `--stroke-length` | color | (JS, inline style) | set at runtime (JS) |  | `src/zen/boosts/ZenBoostShareDialog.mjs:442` |
| `--stroke-offset` | color | (JS, inline style) | set at runtime (JS) |  | `src/zen/boosts/ZenBoostShareDialog.mjs:443` |
| `--tab-background-color-hover` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--toolbarbutton-background-color-hover) |  | `src/zen/common/styles/zen-theme.css:262` |
| `--tab-background-color-hover` | color | tab-group[split-view-group] » & .tab-group-container » tab-group[split-view-group]:where([hasactivetab]) & » & > .tabbrowser-tab | var(--zen-split-view-active-tab-bg) |  | `src/zen/split-view/zen-split-group.inc.css:112` |
| `--tab-background-color-hover` | color | tab-group[split-view-group] » & .tab-group-container » & > .tabbrowser-tab | transparent |  | `src/zen/split-view/zen-split-group.inc.css:60` |
| `--tab-background-color-selected` | color | zen-workspace | color-mix(in srgb, rgba(255, 255, 255, 0.8) 98%, var(--zen-primary-color)) | color-mix(in srgb, rgba(255, 255, 255, 0.15) 95%, var(--zen-primary-color)) | `src/zen/spaces/zen-workspaces.css:398` |
| `--tab-background-color-selected` | color | tab-group[split-view-group] » & .tab-group-container » & > .tabbrowser-tab | var(--zen-split-view-active-tab-bg) |  | `src/zen/split-view/zen-split-group.inc.css:59` |
| `--tab-background-color-selected` | color | .tabbrowser-tab[zen-essential="true"] | rgba(255, 255, 255, 0.85) | rgba(255, 255, 255, 0.2) | `src/zen/tabs/zen-tabs/vertical-tabs.css:1294` |
| `--tab-collapsed-background-width` | color | (patch) | 48px |  | `src/browser/themes/shared/tabbrowser/tabs-css.patch:10 (patch line)` |
| `--tab-collapsed-background-width` | color | tab-group[split-view-group] | none |  | `src/zen/split-view/zen-split-group.inc.css:24` |
| `--tab-group-color` | color | zen-folder » & > .tab-group-label-container | transparent |  | `src/zen/folders/zen-folders.css:75` |
| `--tab-group-color-pale` | color | zen-folder » & > .tab-group-label-container | transparent |  | `src/zen/folders/zen-folders.css:74` |
| `--tab-icon-overlay-stroke` | color | :host(:is(.anonymous-content-host, notification-message)),:root | white | black | `src/zen/common/styles/zen-theme.css:224` |
| `--tab-selected-color-scheme` | color | :host(:is(.anonymous-content-host, notification-message)),:root | inherit |  | `src/zen/common/styles/zen-theme.css:149` |
| `--tab-text-color-selected` | color | (JS, inline style) | set at runtime (JS) |  | `src/zen/drag-and-drop/ZenDragAndDrop.js:239` |
| `--tab-text-color-selected` | color | zen-workspace | var(--tab-text-colorr) |  | `src/zen/spaces/zen-workspaces.css:403` |
| `--text-color` | color | .zbs-dialog | #060941 | #e6e6f0 | `src/zen/boosts/zen-boosts-share.css:8` |
| `--toggle-background-color` | color | .zen-library-row-actions moz-toggle | color-mix(in srgb, var(--zen-primary-color) 15%, transparent) |  | `src/zen/library/zen-library.css:1144` |
| `--toggle-background-color-active` | color | .zen-library-row-actions moz-toggle | var(--toggle-background-color-hover) |  | `src/zen/library/zen-library.css:1146` |
| `--toggle-background-color-hover` | color | .zen-library-row-actions moz-toggle | color-mix(in srgb, var(--zen-primary-color) 25%, transparent) |  | `src/zen/library/zen-library.css:1145` |
| `--toggle-background-color-pressed` | color | (patch) | var(--zen-accent-button-background, var(--zen-primary-color)) |  | `src/toolkit/content/widgets/moz-toggle/moz-toggle-tokens-css.patch:11 (patch line)` |
| `--toggle-background-color-pressed-hover` | color | (patch) | color-mix(in srgb, var(--toggle-background-color-pressed), transparent 30%) |  | `src/toolkit/content/widgets/moz-toggle/moz-toggle-tokens-css.patch:12 (patch line)` |
| `--toggle-dot-background-color` | color | .zen-library-row-actions moz-toggle | white | rgb(235, 235, 235) | `src/zen/library/zen-library.css:1147` |
| `--toolbar-background-color` | color | #customization-container | var(--arrowpanel-background) |  | `src/zen/common/styles/zen-single-components.css:281` |
| `--toolbar-background-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(255, 255, 255, 0.6) | rgba(255, 255, 255, 0.15) | `src/zen/common/styles/zen-theme.css:179` |
| `--toolbar-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--toolbox-textcolor) |  | `src/zen/common/styles/zen-theme.css:187` |
| `--toolbar-color` | color | .zen-library-space | var(--toolbox-textcolor) |  | `src/zen/library/zen-library.css:1269` |
| `--toolbar-color` | color | zen-workspace | var(--toolbox-textcolor) |  | `src/zen/spaces/zen-workspaces.css:387` |
| `--toolbar-color-scheme` | color | :host(:is(.anonymous-content-host, notification-message)),:root » &[zen-private-window='true'] | dark |  | `src/zen/common/styles/zen-theme.css:244` |
| `--toolbar-field-background-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-colors-input-bg) |  | `src/zen/common/styles/zen-theme.css:251` |
| `--toolbar-field-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--toolbox-textcolor) |  | `src/zen/common/styles/zen-theme.css:236` |
| `--toolbar-field-focus-background-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(255, 255, 255, 0.25) | rgba(0, 0, 0, 0.3) | `src/zen/common/styles/zen-theme.css:194` |
| `--toolbar-field-text-color` | color | #urlbar:not([breakout-extend]) | var(--toolbar-color) |  | `src/zen/common/styles/zen-omnibox.css:90` |
| `--toolbar-text-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(0, 0, 0, .8) | rgba(255, 255, 255, .8) | `src/zen/common/styles/zen-theme.css:211` |
| `--toolbarbutton-background-color-active` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix( in srgb, var(--zen-branding-bg-reverse) 10%, transparent ) |  | `src/zen/common/styles/zen-theme.css:181` |
| `--toolbarbutton-background-color-hover` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix( in srgb, var(--zen-branding-bg-reverse) 7%, transparent ) |  | `src/zen/common/styles/zen-theme.css:164` |
| `--toolbarbutton-icon-fill` | color | .toolbarbutton-1:not(#tabs-newtab-button), .urlbar-page-action,.identity-box-button | color-mix(in srgb, currentColor 70%, transparent) |  | `src/zen/common/styles/zen-single-components.css:191` |
| `--toolbarbutton-icon-fill` | color | :host(:is(.anonymous-content-host, notification-message)),:root | currentColor |  | `src/zen/common/styles/zen-theme.css:105` |
| `--toolbarbutton-icon-fill-attention` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--toolbar-color, currentColor) |  | `src/zen/common/styles/zen-theme.css:104` |
| `--toolbox-textcolor` | color | :host(:is(.anonymous-content-host, notification-message)),:root » &[zen-private-window='true'] | rgba(255, 255, 255, 0.8) |  | `src/zen/common/styles/zen-theme.css:243` |
| `--toolbox-textcolor-inactive` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--toolbox-textcolor) |  | `src/zen/common/styles/zen-theme.css:188` |
| `--urlbar-background-box-shadow-open-compact` | color | (patch) | none |  | `src/browser/themes/shared/urlbar-css.patch:42 (patch line)` |
| `--urlbar-background-box-shadow-open-compact` | color | (patch) | var(--urlbar-background-box-shadow-open) |  | `src/browser/themes/shared/urlbar-css.patch:63 (patch line)` |
| `--urlbar-box-active-bgcolor` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--toolbarbutton-background-color-hover) |  | `src/zen/common/styles/zen-theme.css:191` |
| `--urlbar-box-hover-bgcolor` | color | #urlbar[open][zen-floating-urlbar="true"] #identity-icon-box,:root[zen-single-toolbar="true"] #urlbar[breakout-extend] #identity-icon-box | transparent |  | `src/zen/common/styles/zen-omnibox.css:502` |
| `--urlbar-box-hover-bgcolor` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--toolbarbutton-background-color-hover) |  | `src/zen/common/styles/zen-theme.css:192` |
| `--urlbar-icon-fill-opacity` | color | #appMenu-translate-button,#translations-button-icon | 0.6 |  | `src/browser/themes/shared/zen-icons/icons.css:102` |
| `--urlbarview-background-color-hover` | color | .urlbar | var(--toolbarbutton-background-color-hover) |  | `src/zen/common/styles/zen-omnibox.css:21` |
| `--urlbarview-separator-color` | color | .urlbar | color-mix(in srgb, currentColor, transparent 93%) |  | `src/zen/common/styles/zen-omnibox.css:20` |
| `--zen-about-button-background` | color | :root | rgba(0, 0, 0, 0.06) | rgba(255, 255, 255, 0.1) | `src/zen/about/zen-about.css:11` |
| `--zen-about-button-background-hover` | color | :root | rgba(0, 0, 0, 0.1) | rgba(255, 255, 255, 0.16) | `src/zen/about/zen-about.css:12` |
| `--zen-about-link-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | -moz-nativehyperlinktext |  | `src/zen/common/styles/zen-tokens.css:147` |
| `--zen-about-muted-color` | color | :root | rgba(28, 28, 30, 0.6) | rgba(242, 242, 244, 0.6) | `src/zen/about/zen-about.css:10` |
| `--zen-about-primary-background` | color | :root | #1c1c1e | #e8e8ea | `src/zen/about/zen-about.css:13` |
| `--zen-about-primary-color` | color | :root | #ffffff | #1c1c1e | `src/zen/about/zen-about.css:14` |
| `--zen-about-success-color` | color | :root | #2e9e44 | #4ad466 | `src/zen/about/zen-about.css:15` |
| `--zen-about-text-color` | color | :root | #1c1c1e | #f2f2f4 | `src/zen/about/zen-about.css:9` |
| `--zen-about-warning-color` | color | :root | #c47a00 | #f0b429 | `src/zen/about/zen-about.css:16` |
| `--zen-accent-button-background` | color | :root | oklch(from var(--zen-primary-color) clamp(0.35, l, 0.6) c h) | oklch(from var(--zen-primary-color) clamp(0.55, l, 0.7) c h) | `src/zen/common/styles/zen-buttons.css:152` |
| `--zen-accent-button-color` | color | :root | oklch(from var(--zen-primary-color) clamp(0.35, l, 0.6) c h) | oklch(from var(--zen-primary-color) clamp(0.7, l, 0.85) c h) | `src/zen/common/styles/zen-buttons.css:148` |
| `--zen-active-split-outline-color` | color | #tabbrowser-tabpanels[zen-split-view="true"] > [zen-split="true"] | hsl(from var(--zen-primary-color) h s calc(l * 0.6)) |  | `src/zen/split-view/zen-split-view.css:59` |
| `--zen-background-opacity` | color | :host(:is(.anonymous-content-host, notification-message)),:root | 1 |  | `src/zen/common/styles/zen-theme.css:16` |
| `--zen-background-opacity` | color | (JS, inline style) | set at runtime (JS) |  | `src/zen/spaces/ZenGradientGenerator.mjs:2069` |
| `--zen-background-opacity` | color | (JS, inline style) | set at runtime (JS) |  | `src/zen/spaces/ZenSpaceManager.mjs:2433` |
| `--zen-background-opacity` | color | (JS, inline style) | set at runtime (JS) |  | `src/zen/spaces/ZenSpacesSwipe.mjs:327` |
| `--zen-big-accent-button-active-color` | color | .zen-big-accent-button » &:active:hover | color-mix(in srgb, var(--zen-accent-button-color) 80%, transparent) |  | `src/zen/common/styles/zen-buttons.css:179` |
| `--zen-big-accent-button-primary-active-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-white-alpha-80) |  | `src/zen/common/styles/zen-tokens.css:243` |
| `--zen-bookmark-panel-favicon-container-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #ffffff | var(--color-white-alpha-10) | `src/zen/common/styles/zen-tokens.css:345` |
| `--zen-boosts-active-button-background` | color | #zenBoostWindow | #3a3a3a | #cccccc | `src/zen/boosts/zen-boosts.css:20` |
| `--zen-boosts-active-button-color` | color | #zenBoostWindow | #fcfcfe | #1c1c1e | `src/zen/boosts/zen-boosts.css:22` |
| `--zen-boosts-active-button-hover-background` | color | #zenBoostWindow | #5b5b5c | #c9c9c9 | `src/zen/boosts/zen-boosts.css:21` |
| `--zen-boosts-back-button-hover-background` | color | #zenBoostWindow | #e3e3e6 | #3a3a3a | `src/zen/boosts/zen-boosts.css:23` |
| `--zen-boosts-button-background` | color | #zenBoostWindow | #ebebed | #262626 | `src/zen/boosts/zen-boosts.css:15` |
| `--zen-boosts-color-picker-background` | color | #zenBoostWindow | #fbfbfdea | #1c1c1eea | `src/zen/boosts/zen-boosts.css:34` |
| `--zen-boosts-color-picker-circle-outline-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #9a9a9a88 |  | `src/zen/common/styles/zen-tokens.css:175` |
| `--zen-boosts-color-picker-dot-shadow` | color | :host(:is(.anonymous-content-host, notification-message)),:root | 0 2px 4px #00000022 |  | `src/zen/common/styles/zen-tokens.css:187` |
| `--zen-boosts-color-picker-pattern-color` | color | #zenBoostWindow | #e3e9e4 | #3a3a3a | `src/zen/boosts/zen-boosts.css:35` |
| `--zen-boosts-color-picker-shadow` | color | :host(:is(.anonymous-content-host, notification-message)),:root | 0 4px 12px #00000021 |  | `src/zen/common/styles/zen-tokens.css:186` |
| `--zen-boosts-color-slider-thumb-active-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #cccccc |  | `src/zen/common/styles/zen-tokens.css:160` |
| `--zen-boosts-color-slider-thumb-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #e2e2e2 |  | `src/zen/common/styles/zen-tokens.css:159` |
| `--zen-boosts-color-slider-thumb-border-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #d1d1d1 |  | `src/zen/common/styles/zen-tokens.css:176` |
| `--zen-boosts-color-slider-track-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #b5b5b9 |  | `src/zen/common/styles/zen-tokens.css:158` |
| `--zen-boosts-color-slider-width` | color | :host(:is(.anonymous-content-host, notification-message)),:root | 185px |  | `src/zen/common/styles/zen-tokens.css:196` |
| `--zen-boosts-font-button-active-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #5454572f |  | `src/zen/common/styles/zen-tokens.css:155` |
| `--zen-boosts-font-button-active-hover-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #5b5b5c28 |  | `src/zen/common/styles/zen-tokens.css:156` |
| `--zen-boosts-font-button-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-60) |  | `src/zen/common/styles/zen-tokens.css:166` |
| `--zen-boosts-font-button-hover-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #9a9a9a30 |  | `src/zen/common/styles/zen-tokens.css:154` |
| `--zen-boosts-font-separator-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #9a9a9a |  | `src/zen/common/styles/zen-tokens.css:174` |
| `--zen-boosts-font-wrapper-background` | color | #zenBoostWindow | white | #262626 | `src/zen/boosts/zen-boosts.css:28` |
| `--zen-boosts-footer-background` | color | #zenBoostWindow | #f5f5f7 | #1c1c1e | `src/zen/boosts/zen-boosts.css:32` |
| `--zen-boosts-import-shadow-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #00000040 |  | `src/zen/common/styles/zen-tokens.css:157` |
| `--zen-boosts-magic-theme-active-background` | color | #zenBoostWindow | #3a3a3a | white | `src/zen/boosts/zen-boosts.css:26` |
| `--zen-boosts-magic-theme-background` | color | #zenBoostWindow | white | #3a3a3a | `src/zen/boosts/zen-boosts.css:25` |
| `--zen-boosts-mica-background` | color | #zenBoostWindow | #f6f6f8c0 | #1c1c1ec0 | `src/zen/boosts/zen-boosts.css:10` |
| `--zen-boosts-mode-button-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #e2e2e2 |  | `src/zen/common/styles/zen-tokens.css:167` |
| `--zen-boosts-name-hover-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #aaaaaa22 |  | `src/zen/common/styles/zen-tokens.css:153` |
| `--zen-boosts-primary-background` | color | #zenBoostWindow | #fcfcfe | #171717 | `src/zen/boosts/zen-boosts.css:8` |
| `--zen-boosts-primary-border-color` | color | #zenBoostWindow | #ededef | #3a3a3a | `src/zen/boosts/zen-boosts.css:30` |
| `--zen-boosts-primary-color` | color | #zenBoostWindow | #3a3a3b | #f3f3f3 | `src/zen/boosts/zen-boosts.css:12` |
| `--zen-boosts-secondary-background` | color | #zenBoostWindow | #f6f6f8 | #1c1c1e | `src/zen/boosts/zen-boosts.css:9` |
| `--zen-boosts-secondary-color` | color | #zenBoostWindow | #727272 | #b1b1b1 | `src/zen/boosts/zen-boosts.css:13` |
| `--zen-boosts-selector-background` | color | #select-component | #f5f7fb | #27272a | `src/zen/boosts/zen-selector.css:8` |
| `--zen-boosts-selector-button-color` | color | #select-component | #dadada | #f1f1f1 | `src/zen/boosts/zen-selector.css:11` |
| `--zen-boosts-selector-outline-color` | color | #select-component | #e0e2e6ae | #474749 | `src/zen/boosts/zen-selector.css:12` |
| `--zen-boosts-selector-preview-background` | color | #select-component | #e0e2e63d | #27272a3d | `src/zen/boosts/zen-selector.css:9` |
| `--zen-boosts-selector-preview-color` | color | #select-component | rgb(76, 78, 80) | rgb(207, 200, 200) | `src/zen/boosts/zen-selector.css:10` |
| `--zen-boosts-share-card-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(0, 0, 0, 0.03) | rgba(255, 255, 255, 0.03) | `src/zen/common/styles/zen-tokens.css:162` |
| `--zen-boosts-share-favicon-background` | color | .zbs-dialog | rgba(0, 0, 0, 0.01) | rgba(255, 255, 255, 0.04) | `src/zen/boosts/zen-boosts-share.css:27` |
| `--zen-boosts-share-favicon-border-color` | color | .zbs-dialog | #fff | #2c2c33 | `src/zen/boosts/zen-boosts-share.css:29` |
| `--zen-boosts-share-favicon-outline-color` | color | .zbs-dialog | #d4d6e6 | #45454f | `src/zen/boosts/zen-boosts-share.css:28` |
| `--zen-boosts-share-footer-background` | color | .zbs-dialog | #f7fbfe | #1f1f24 | `src/zen/boosts/zen-boosts-share.css:20` |
| `--zen-boosts-share-footer-outline-color` | color | .zbs-dialog | #bbbccb40 | #ffffff1a | `src/zen/boosts/zen-boosts-share.css:21` |
| `--zen-boosts-share-header-background` | color | .zbs-dialog | #ededf0 | #2a2a30 | `src/zen/boosts/zen-boosts-share.css:11` |
| `--zen-boosts-share-header-border-color` | color | .zbs-dialog | #e0e0e5 | #38383f | `src/zen/boosts/zen-boosts-share.css:12` |
| `--zen-boosts-share-header-color` | color | .zbs-dialog | #6b6b76 | #a0a0ab | `src/zen/boosts/zen-boosts-share.css:13` |
| `--zen-boosts-share-info-button-active-background` | color | .zbs-dialog | #d5d6ed | #44444f | `src/zen/boosts/zen-boosts-share.css:24` |
| `--zen-boosts-share-info-button-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #595b86 | #b3b3c4 | `src/zen/common/styles/zen-tokens.css:170` |
| `--zen-boosts-share-info-button-hover-background` | color | .zbs-dialog | #d5d6ed | #3a3a44 | `src/zen/boosts/zen-boosts-share.css:23` |
| `--zen-boosts-share-name-underline-color` | color | .zbs-dialog | #b4b4c2 | #5a5a66 | `src/zen/boosts/zen-boosts-share.css:9` |
| `--zen-boosts-share-pane-background` | color | .zbs-dialog | #f9f9f8 | #2a2a30 | `src/zen/boosts/zen-boosts-share.css:31` |
| `--zen-boosts-share-pane-buttons-hover-background` | color | .zbs-dialog | #f1f1ff | #3a3a44 | `src/zen/boosts/zen-boosts-share.css:25` |
| `--zen-boosts-share-pane-outline-color` | color | .zbs-dialog | #fcfeff | #3a3a42 | `src/zen/boosts/zen-boosts-share.css:32` |
| `--zen-boosts-share-pane-shadow-color` | color | .zbs-dialog | #73747d44 | #00000066 | `src/zen/boosts/zen-boosts-share.css:33` |
| `--zen-boosts-share-separator-background` | color | .zbs-dialog | #8d8e9d68 | #ffffff2e | `src/zen/boosts/zen-boosts-share.css:38` |
| `--zen-boosts-share-signature-outline-color` | color | .zbs-dialog | #e5e5e5 | #3a3a42 | `src/zen/boosts/zen-boosts-share.css:17` |
| `--zen-boosts-share-signature-shadow-color` | color | .zbs-dialog | #73747d10 | #00000040 | `src/zen/boosts/zen-boosts-share.css:18` |
| `--zen-boosts-share-success-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-white-alpha-80) | #1c1c1ce6 | `src/zen/common/styles/zen-tokens.css:163` |
| `--zen-boosts-share-success-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #4f5c3a | #b9c9a0 | `src/zen/common/styles/zen-tokens.css:171` |
| `--zen-boosts-share-success-heart-stroke` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(130, 147, 100, 0.67) |  | `src/zen/common/styles/zen-tokens.css:181` |
| `--zen-boosts-share-surface-background` | color | .zbs-dialog | #fff | #1c1c21 | `src/zen/boosts/zen-boosts-share.css:34` |
| `--zen-boosts-share-surface-color` | color | .zbs-dialog | #6c6a85 | #a9a9b8 | `src/zen/boosts/zen-boosts-share.css:36` |
| `--zen-boosts-share-surface-muted-background` | color | .zbs-dialog | #f1f1ff | #2f2f36 | `src/zen/boosts/zen-boosts-share.css:35` |
| `--zen-boosts-zap-bar-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #1c1c1c |  | `src/zen/common/styles/zen-tokens.css:161` |
| `--zen-boosts-zap-bar-border-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #292929 |  | `src/zen/common/styles/zen-tokens.css:177` |
| `--zen-boosts-zap-bar-button-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #1c1c1c |  | `src/zen/common/styles/zen-tokens.css:169` |
| `--zen-boosts-zap-bar-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #d1d1d1 |  | `src/zen/common/styles/zen-tokens.css:168` |
| `--zen-boosts-zap-bar-focus-outline-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #e2e2e2 |  | `src/zen/common/styles/zen-tokens.css:178` |
| `--zen-branding-bg` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-branding-paper) | var(--zen-branding-dark) | `src/zen/common/styles/zen-theme.css:20` |
| `--zen-branding-bg-reverse` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-branding-dark) | var(--zen-branding-paper) | `src/zen/common/styles/zen-theme.css:21` |
| `--zen-branding-dark` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #101010 |  | `src/zen/common/styles/zen-tokens.css:504` |
| `--zen-branding-paper` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #e2e2e2 |  | `src/zen/common/styles/zen-tokens.css:505` |
| `--zen-browser-content-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #ffffff | #202020 | `src/zen/common/styles/zen-tokens.css:235` |
| `--zen-browser-toolbar-capture-hue-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | oklch(82% 0.13 0) |  | `src/zen/common/styles/zen-tokens.css:215` |
| `--zen-browser-toolbar-capture-plain-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #1c1c1e |  | `src/zen/common/styles/zen-tokens.css:214` |
| `--zen-browser-toolbar-capture-thumb-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #ffffff |  | `src/zen/common/styles/zen-tokens.css:216` |
| `--zen-browser-toolbar-developer-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #1c1c1e |  | `src/zen/common/styles/zen-tokens.css:213` |
| `--zen-browser-toolbar-developer-text-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #f7f6fb |  | `src/zen/common/styles/zen-tokens.css:209` |
| `--zen-browser-toolbar-text-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #15141a | #f7f6fb | `src/zen/common/styles/zen-tokens.css:210` |
| `--zen-button-accept-shortcut-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-white-alpha-80) | var(--color-black-alpha-60) | `src/zen/common/styles/zen-tokens.css:241` |
| `--zen-button-cancel-shortcut-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-70) | var(--color-white-alpha-60) | `src/zen/common/styles/zen-tokens.css:242` |
| `--zen-color-contrast-10` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-10) | var(--color-white-alpha-10) | `src/zen/common/styles/zen-tokens.css:133` |
| `--zen-color-contrast-30` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-30) | var(--color-white-alpha-30) | `src/zen/common/styles/zen-tokens.css:134` |
| `--zen-color-contrast-40` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-40) | var(--color-white-alpha-40) | `src/zen/common/styles/zen-tokens.css:135` |
| `--zen-color-contrast-50` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-50) | var(--color-white-alpha-50) | `src/zen/common/styles/zen-tokens.css:136` |
| `--zen-color-contrast-70` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-70) | var(--color-white-alpha-70) | `src/zen/common/styles/zen-tokens.css:137` |
| `--zen-color-contrast-80` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-80) | var(--color-white-alpha-80) | `src/zen/common/styles/zen-tokens.css:138` |
| `--zen-colors-border` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix(in srgb, var(--zen-colors-secondary) 50%, transparent) | color-mix(in srgb, var(--zen-colors-secondary) 20%, rgb(79, 79, 79)) | `src/zen/common/styles/zen-theme.css:45` |
| `--zen-colors-border` | color | @media -moz-pref("zen.tabs.show-newtab-vertical") » #tabbrowser-arrowscrollbox-periphery » @media not (prefers-color-scheme: dark) | var(--zen-colors-tertiary) |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:1220` |
| `--zen-colors-border-contrast` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix(in srgb, var(--zen-colors-secondary) 10%, rgba(181, 181, 181, 0.11) 90%) | color-mix(in srgb, var(--zen-colors-secondary) 10%, rgba(255, 255, 255, 0.11) 90%) | `src/zen/common/styles/zen-theme.css:49` |
| `--zen-colors-hover-bg` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix(in srgb, var(--zen-primary-color) 90%, white 10%) | color-mix(in srgb, var(--zen-primary-color) 90%, var(--zen-branding-bg) 10%) | `src/zen/common/styles/zen-theme.css:37` |
| `--zen-colors-input-bg` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix(in srgb, var(--zen-primary-color) 1%, var(--zen-colors-tertiary) 99%) | color-mix(in srgb, var(--zen-primary-color) 1%, var(--zen-branding-bg) 99%) | `src/zen/common/styles/zen-theme.css:54` |
| `--zen-colors-primary` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix(in srgb, var(--zen-primary-color) 50%, black 50%) | color-mix(in srgb, var(--zen-primary-color) 20%, var(--zen-branding-bg) 80%) | `src/zen/common/styles/zen-theme.css:24` |
| `--zen-colors-primary-foreground` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-branding-bg-reverse) | color-mix(in srgb, var(--zen-primary-color) 80%, white 20%) | `src/zen/common/styles/zen-theme.css:41` |
| `--zen-colors-secondary` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix(in srgb, var(--zen-colors-primary) 20%, white 80%) | color-mix(in srgb, var(--zen-primary-color) 30%, var(--zen-branding-bg) 70%) | `src/zen/common/styles/zen-theme.css:28` |
| `--zen-colors-tertiary` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix(in srgb, var(--zen-primary-color) 2%, white 98%) | color-mix(in srgb, var(--zen-primary-color) 1%, var(--zen-branding-bg) 99%) | `src/zen/common/styles/zen-theme.css:32` |
| `--zen-compact-mode-toolbar-acrylic-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgb(233 233 233 / 80%) | rgb(16 16 16 / 80%) | `src/zen/common/styles/zen-tokens.css:250` |
| `--zen-compact-mode-toolbar-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #e9e9e9 | #101010 | `src/zen/common/styles/zen-tokens.css:249` |
| `--zen-compact-mode-toolbar-outline-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(255, 255, 255, 0.15) |  | `src/zen/common/styles/zen-tokens.css:253` |
| `--zen-developer-tab-outline-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #e49c00 | #ffd567 | `src/zen/common/styles/zen-tokens.css:232` |
| `--zen-dialog-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #fafafa | #1c1c1c | `src/zen/common/styles/zen-tokens.css:503` |
| `--zen-dialog-border-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(0, 0, 0, 0.08) | rgba(255, 255, 255, 0.08) | `src/zen/common/styles/zen-tokens.css:349` |
| `--zen-drag-indicator-bg` | color | #zen-drag-indicator | color-mix(in srgb, var(--zen-primary-color) 50%, light-dark(rgba(0, 0, 0, 0.85), rgba(255, 255, 255, 0.95)) 50%) |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:1390` |
| `--zen-essential-bg-margin` | color | .tabbrowser-tab[zen-essential="true"] » @media -moz-pref("zen.theme.essentials-favicon-bg") » &[visuallyselected] > .tab-stack > .tab-background | 2px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:1354` |
| `--zen-essential-drag-image-bg-radius` | color | .tabbrowser-tab[zen-essential="true"] » @media -moz-pref("zen.theme.essentials-favicon-bg") » &[drag-image][visuallyselected] > .tab-stack > .tab-background::before | calc((var(--border-radius-medium) - var(--zen-essential-bg-margin)) / var(--zen-squircle-value)) |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:1382` |
| `--zen-essential-tab-hover-bg` | color | .tabbrowser-tab[zen-essential="true"] » &:hover .tab-background | rgba(0, 0, 0, 0.1) | var(--tab-background-color-selected) | `src/zen/tabs/zen-tabs/vertical-tabs.css:1330` |
| `--zen-essential-tab-selected-bg` | color | .tabbrowser-tab[zen-essential="true"] » @media -moz-pref("zen.theme.essentials-favicon-bg") » &[visuallyselected] > .tab-stack > .tab-background | rgba(255, 255, 255, 0.85) | color-mix(in srgb, var(--zen-primary-color), rgba(132, 132, 132, 0.85) 40%) | `src/zen/tabs/zen-tabs/vertical-tabs.css:1356` |
| `--zen-essential-tab-selected-bg` | color | .tabbrowser-tab[zen-essential="true"] » @media -moz-pref("zen.theme.essentials-favicon-bg") » &[visuallyselected] > .tab-stack > .tab-background » :root[zen-default-theme="true"] & | rgba(255, 255, 255, 0.85) | rgba(68, 64, 64, 0.85) | `src/zen/tabs/zen-tabs/vertical-tabs.css:1360` |
| `--zen-essential-tab-selected-bg-hover` | color | .tabbrowser-tab[zen-essential="true"] » @media -moz-pref("zen.theme.essentials-favicon-bg") » &[visuallyselected] > .tab-stack > .tab-background | rgba(255, 255, 255, 0.8) | color-mix(in srgb, var(--zen-primary-color), rgba(132, 132, 132, 0.85) 30%) | `src/zen/tabs/zen-tabs/vertical-tabs.css:1357` |
| `--zen-essential-tab-selected-bg-hover` | color | .tabbrowser-tab[zen-essential="true"] » @media -moz-pref("zen.theme.essentials-favicon-bg") » &[visuallyselected] > .tab-stack > .tab-background » :root[zen-default-theme="true"] & | rgba(255, 255, 255, 0.8) | rgba(68, 64, 64, 0.75) | `src/zen/tabs/zen-tabs/vertical-tabs.css:1361` |
| `--zen-folder-behind-bgcolor` | color | zen-folder | color-mix(in srgb, var(--zen-primary-color) 60%, gray) | color-mix(in srgb, var(--zen-primary-color) 60%, #c1c1c1) | `src/zen/folders/zen-folders.css:15` |
| `--zen-folder-front-bgcolor` | color | zen-folder | color-mix(in srgb, var(--zen-primary-color), white 70%) | color-mix(in srgb, var(--zen-primary-color), black 40%) | `src/zen/folders/zen-folders.css:16` |
| `--zen-folder-stroke` | color | zen-folder | color-mix(in srgb, var(--zen-primary-color) 50%, black) | color-mix(in srgb, var(--zen-colors-primary) 15%, #ebebeb) | `src/zen/folders/zen-folders.css:17` |
| `--zen-glance-browser-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #ffffff | #101010 | `src/zen/common/styles/zen-tokens.css:263` |
| `--zen-glance-button-background-base` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #1c1c1c | #e2e2e2 | `src/zen/common/styles/zen-tokens.css:260` |
| `--zen-glance-button-hover-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #292929 | #cccccc | `src/zen/common/styles/zen-tokens.css:261` |
| `--zen-glance-close-button-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgb(220, 53, 69) |  | `src/zen/common/styles/zen-tokens.css:262` |
| `--zen-icons-media-blocked-fill` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgb(224, 41, 29) |  | `src/zen/common/styles/zen-tokens.css:272` |
| `--zen-in-content-dialog-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-colors-tertiary) | var(--zen-branding-bg) | `src/zen/common/styles/zen-theme.css:136` |
| `--zen-input-border-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #cccccc | rgb(66, 65, 77) | `src/zen/common/styles/zen-tokens.css:520` |
| `--zen-integrations-event-background` | color | .zen-integrations-chip | color-mix(in srgb, var(--zen-integrations-event-color) 30%, var(--arrowpanel-background)) |  | `src/zen/integrations/zen-integrations.css:134` |
| `--zen-integrations-event-background` | color | .zen-integrations-event | color-mix(in srgb, var(--zen-integrations-event-color) 30%, var(--arrowpanel-background)) |  | `src/zen/integrations/zen-integrations.css:181` |
| `--zen-integrations-event-background-hover` | color | .zen-integrations-chip | color-mix(in srgb, var(--zen-integrations-event-color) 45%, var(--arrowpanel-background)) |  | `src/zen/integrations/zen-integrations.css:135` |
| `--zen-integrations-event-background-hover` | color | .zen-integrations-event | color-mix(in srgb, var(--zen-integrations-event-color) 45%, var(--arrowpanel-background)) |  | `src/zen/integrations/zen-integrations.css:182` |
| `--zen-integrations-event-color` | color | (JS, inline style) | set at runtime (JS) |  | `src/zen/integrations/ZenIntegrationsUI.sys.mjs:832` |
| `--zen-integrations-event-color` | color | (JS, inline style) | set at runtime (JS) |  | `src/zen/integrations/ZenIntegrationsUI.sys.mjs:876` |
| `--zen-integrations-event-color` | color | #zen-integrations-panel | oklch(from var(--zen-primary-color) clamp(0.45, l, 0.7) c h) | oklch(from var(--zen-primary-color) clamp(0.65, l, 0.85) c h) | `src/zen/integrations/zen-integrations.css:14` |
| `--zen-integrations-now-color` | color | #zen-integrations-panel | oklch(from var(--zen-primary-color) clamp(0.4, l, 0.6) c h) | oklch(from var(--zen-primary-color) clamp(0.72, l, 0.88) c h) | `src/zen/integrations/zen-integrations.css:18` |
| `--zen-integrations-pill-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(255, 255, 255, 0.92) | rgba(72, 72, 78, 0.95) | `src/zen/common/styles/zen-tokens.css:283` |
| `--zen-library-boost-icon-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-white-alpha-60) |  | `src/zen/common/styles/zen-tokens.css:313` |
| `--zen-library-boost-icon-border-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-white-alpha-60) |  | `src/zen/common/styles/zen-tokens.css:293` |
| `--zen-library-boost-icon-strike-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-white-alpha-80) | var(--color-white-alpha-50) | `src/zen/common/styles/zen-tokens.css:314` |
| `--zen-library-download-badge-mix-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #ffffff | var(--color-black-alpha-50) | `src/zen/common/styles/zen-tokens.css:310` |
| `--zen-library-media-opt-in-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #fafafa | #1c1c1c | `src/zen/common/styles/zen-tokens.css:311` |
| `--zen-library-media-play-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-50) |  | `src/zen/common/styles/zen-tokens.css:312` |
| `--zen-library-media-preview-backdrop-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-white-alpha-50) | var(--color-black-alpha-50) | `src/zen/common/styles/zen-tokens.css:315` |
| `--zen-library-media-preview-header-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #1c1c1c | #e9e9e9 | `src/zen/common/styles/zen-tokens.css:320` |
| `--zen-library-media-preview-panel-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #f5f5f5 | #1c1c1c | `src/zen/common/styles/zen-tokens.css:316` |
| `--zen-library-media-preview-stage-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(0, 0, 0, 0.05) | var(--color-black-alpha-30) | `src/zen/common/styles/zen-tokens.css:317` |
| `--zen-library-media-preview-stage-border-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(0, 0, 0, 0.08) | rgba(255, 255, 255, 0.08) | `src/zen/common/styles/zen-tokens.css:294` |
| `--zen-library-pill-bg` | color | zen-library | color-mix(in srgb, currentColor 7%, transparent) |  | `src/zen/library/zen-library.css:12` |
| `--zen-library-pill-hover-bg` | color | zen-library | color-mix(in srgb, currentColor 12%, transparent) |  | `src/zen/library/zen-library.css:13` |
| `--zen-library-tab-icon-fill` | color | .zen-library-tab-icon-image,.empty-state-icon-image | color-mix(in srgb, var(--zen-library-tab-icon-stroke), light-dark(white, black) 60%) |  | `src/zen/library/zen-library.css:283` |
| `--zen-library-tab-icon-stroke` | color | .zen-library-tab-icon-image,.empty-state-icon-image | var(--zen-accent-button-color) |  | `src/zen/library/zen-library.css:282` |
| `--zen-library-tab-toggle-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #ffffff | #383838 | `src/zen/common/styles/zen-tokens.css:308` |
| `--zen-library-tab-toggle-background-hover` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #f1f1f1 | #4a4a4a | `src/zen/common/styles/zen-tokens.css:309` |
| `--zen-library-widget-progress-color` | color | .zen-library-download-progress | var(--zen-accent-button-background) |  | `src/zen/common/styles/zen-library-widget.css:198` |
| `--zen-little-window-container-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #ffffff | rgba(255, 255, 255, 0.12) | `src/zen/common/styles/zen-tokens.css:323` |
| `--zen-little-window-open-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #fdfdff | #050627 | `src/zen/common/styles/zen-tokens.css:324` |
| `--zen-little-window-open-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #000000 | #ffffff | `src/zen/common/styles/zen-tokens.css:328` |
| `--zen-little-window-open-muted-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #7e7e7f | #828393 | `src/zen/common/styles/zen-tokens.css:329` |
| `--zen-little-window-open-shortcut-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #eaeaec | #171834 | `src/zen/common/styles/zen-tokens.css:325` |
| `--zen-little-window-open-shortcut-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #757576 | #8b8c9a | `src/zen/common/styles/zen-tokens.css:330` |
| `--zen-little-window-open-space-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #924400 | #ffead1 | `src/zen/common/styles/zen-tokens.css:331` |
| `--zen-loading-progress-bar-color` | color | #zen-loading-progress-bar | color-mix(in srgb, var(--zen-primary-color), light-dark(rgba(0, 0, 0, 0.5), rgba(255, 255, 255, 0.5)) 70%) |  | `src/zen/common/styles/zen-single-components.css:726` |
| `--zen-main-browser-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgb(235, 235, 235) | #1b1b1b | `src/zen/common/styles/zen-theme.css:205` |
| `--zen-main-browser-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root » &[zen-private-window='true'] | color-mix(in srgb, rgb(11, 10, 11) 90%, var(--zen-themed-toolbar-bg-transparent)) |  | `src/zen/common/styles/zen-theme.css:239` |
| `--zen-main-browser-background-toolbar` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-main-browser-background) |  | `src/zen/common/styles/zen-theme.css:206` |
| `--zen-main-browser-background-toolbar` | color | :host(:is(.anonymous-content-host, notification-message)),:root » &[zen-private-window='true'] | var(--zen-main-browser-background) |  | `src/zen/common/styles/zen-theme.css:240` |
| `--zen-media-progress-bar-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-white-alpha-20) |  | `src/zen/common/styles/zen-tokens.css:338` |
| `--zen-panel-translucent-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgb(252 252 252 / 65%) | rgb(16 16 16 / 65%) | `src/zen/common/styles/zen-tokens.css:346` |
| `--zen-pinned-separator-color` | color | Pinned Tabs Separator ========================================================================== */.pinned-tabs-container-separator | rgba(0, 0, 0, 0.1) | rgba(255, 255, 255, 0.1) | `src/zen/tabs/zen-tabs/vertical-tabs.css:155` |
| `--zen-preferences-button-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #f1f1f1 | #383838 | `src/zen/common/styles/zen-tokens.css:364` |
| `--zen-preferences-color-picker-deck-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-white-alpha-30) | var(--color-black-alpha-30) | `src/zen/common/styles/zen-tokens.css:365` |
| `--zen-preferences-color-picker-size` | color | :host(:is(.anonymous-content-host, notification-message)),:root | 180px |  | `src/zen/common/styles/zen-tokens.css:371` |
| `--zen-primary-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | AccentColor |  | `src/zen/common/styles/zen-theme.css:14` |
| `--zen-primary-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root » &[zen-private-window='true'] | rgb(11, 10, 11) |  | `src/zen/common/styles/zen-theme.css:241` |
| `--zen-scrollbar-overflow-background` | color | zen-workspace » & > arrowscrollbox » &[overflowing] | rgba(0, 0, 0, 0.08) | rgba(255, 255, 255, 0.08) | `src/zen/spaces/zen-workspaces.css:440` |
| `--zen-secondary-btn-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-colors-primary-foreground) |  | `src/zen/common/styles/zen-theme.css:64` |
| `--zen-selected-bg` | color | .urlbarView-row » &[selected] | color-mix(in srgb, var(--zen-accent-button-background), transparent 40%) |  | `src/zen/common/styles/zen-omnibox.css:655` |
| `--zen-selected-color` | color | .urlbarView-row » &[selected] | color-mix(in srgb, var(--zen-selected-bg), black 30%) |  | `src/zen/common/styles/zen-omnibox.css:656` |
| `--zen-settings-art-key-color` | color | :root | #2f6be6 |  | `src/zen/settings/zen-settings-window.css:47` |
| `--zen-settings-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #f3f3f4 | #1e1e1e | `src/zen/common/styles/zen-tokens.css:376` |
| `--zen-settings-button-background` | color | :root | rgba(0, 0, 0, 0.07) | rgba(255, 255, 255, 0.09) | `src/zen/settings/zen-settings-window.css:57` |
| `--zen-settings-button-background-hover` | color | :root | rgba(0, 0, 0, 0.11) | rgba(255, 255, 255, 0.14) | `src/zen/settings/zen-settings-window.css:61` |
| `--zen-settings-card-background` | color | :root | rgba(255, 255, 255, 0.75) | rgba(255, 255, 255, 0.045) | `src/zen/settings/zen-settings-window.css:49` |
| `--zen-settings-heart-color` | color | :root | #e0245e | #ff5c8a | `src/zen/settings/zen-settings-window.css:48` |
| `--zen-settings-hover-background` | color | :root | rgba(0, 0, 0, 0.06) | rgba(255, 255, 255, 0.07) | `src/zen/settings/zen-settings-window.css:53` |
| `--zen-settings-main-mica-background` | color | :root | color-mix( in srgb, var(--zen-settings-background) 86%, transparent ) |  | `src/zen/settings/zen-settings-window.css:26` |
| `--zen-settings-muted-color` | color | :root | rgba(28, 28, 30, 0.6) | rgba(242, 242, 244, 0.55) | `src/zen/settings/zen-settings-window.css:79` |
| `--zen-settings-primary-background-hover` | color | :root | color-mix( in srgb, AccentColor 88%, CanvasText ) |  | `src/zen/settings/zen-settings-window.css:65` |
| `--zen-settings-separator-color` | color | :root | rgba(0, 0, 0, 0.08) | rgba(255, 255, 255, 0.08) | `src/zen/settings/zen-settings-window.css:70` |
| `--zen-settings-sidebar-background` | color | :root | #e9e9eb | #262626 | `src/zen/settings/zen-settings-window.css:19` |
| `--zen-settings-sidebar-border-color` | color | :root | rgba(0, 0, 0, 0.1) | rgba(255, 255, 255, 0.12) | `src/zen/settings/zen-settings-window.css:74` |
| `--zen-settings-sidebar-tint-shadow` | color | :root | inset 0 0 0 100vmax var(--zen-settings-sidebar-translucent-background) |  | `src/zen/settings/zen-settings-window.css:24` |
| `--zen-settings-sidebar-translucent-background` | color | :root | rgba(233, 233, 235, 0.4) | rgba(38, 38, 38, 0.4) | `src/zen/settings/zen-settings-window.css:20` |
| `--zen-settings-sticky-background` | color | :root | #fcfcfc | #282829 | `src/zen/settings/zen-settings-window.css:31` |
| `--zen-settings-subtitle-color` | color | :root | rgba(28, 28, 30, 0.8) | rgba(242, 242, 244, 0.78) | `src/zen/settings/zen-settings-window.css:83` |
| `--zen-settings-success-color` | color | :root | #2e9e44 | #4ad466 | `src/zen/settings/zen-settings-window.css:87` |
| `--zen-settings-text-color` | color | :root | #1c1c1e | #f2f2f4 | `src/zen/settings/zen-settings-window.css:78` |
| `--zen-settings-warning-color` | color | :root | #c47a00 | #f0b429 | `src/zen/settings/zen-settings-window.css:88` |
| `--zen-settings-win-card-background` | color | :root | rgba(255, 255, 255, 0.7) | rgba(255, 255, 255, 0.05) | `src/zen/settings/zen-settings-window.css:90` |
| `--zen-settings-win-tile-background` | color | :root | rgba(255, 255, 255, 0.5) | rgba(255, 255, 255, 0.03) | `src/zen/settings/zen-settings-window.css:98` |
| `--zen-settings-win-tile-selected-background` | color | :root | color-mix( in srgb, AccentColor 10%, transparent ) |  | `src/zen/settings/zen-settings-window.css:102` |
| `--zen-share-badge-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #ffffff | #1c1c1c | `src/zen/common/styles/zen-tokens.css:387` |
| `--zen-sidebar-notification-bg` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix( in srgb, var(--zen-primary-color) 5%, light-dark(white, black) ) |  | `src/zen/common/styles/zen-theme.css:265` |
| `--zen-sidebar-notification-progress-bar-background` | color | .zen-sidebar-notification-progress » & .zen-sidebar-notification-progress-bar | color-mix(in srgb, var(--zen-primary-color) 50%, black) | color-mix(in srgb, var(--zen-colors-primary) 15%, transparent 10%, #6b6b6b) | `src/zen/common/styles/zen-sidebar-notification.css:87` |
| `--zen-sidebar-themed-icon-fill` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix(in srgb, var(--zen-primary-color) 50%, black) | color-mix(in srgb, var(--zen-colors-primary) 15%, #ebebeb) | `src/zen/common/styles/zen-theme.css:271` |
| `--zen-site-data-header-button-border-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-40) | #101010 | `src/zen/common/styles/zen-tokens.css:400` |
| `--zen-spaces-slider-wave-disabled-stroke` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(77, 77, 77, 0.5) | rgba(161, 161, 161, 0.5) | `src/zen/common/styles/zen-tokens.css:419` |
| `--zen-spaces-texture-handler-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #757575 | #d1d1d1 | `src/zen/common/styles/zen-tokens.css:412` |
| `--zen-spaces-theme-picker-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(0, 0, 0, 0.05) | rgba(255, 255, 255, 0.03) | `src/zen/common/styles/zen-tokens.css:411` |
| `--zen-spaces-theme-picker-button-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-70) | var(--color-white-alpha-90) | `src/zen/common/styles/zen-tokens.css:415` |
| `--zen-split-view-active-tab-bg` | color | tab-group[split-view-group] | color-mix( in srgb, var(--zen-toolbar-element-bg), transparent 40% ) |  | `src/zen/split-view/zen-split-group.inc.css:18` |
| `--zen-split-view-fake-browser-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-white-alpha-10) |  | `src/zen/common/styles/zen-tokens.css:426` |
| `--zen-split-view-tab-separator-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-10) | var(--color-white-alpha-20) | `src/zen/common/styles/zen-tokens.css:427` |
| `--zen-statuspanel-border-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(0, 0, 0, 0.15) | rgba(255, 255, 255, 0.15) | `src/zen/common/styles/zen-tokens.css:399` |
| `--zen-swipe-add-space-background-width` | color | :host(:is(.anonymous-content-host, notification-message)),:root | 200px |  | `src/zen/common/styles/zen-tokens.css:396` |
| `--zen-tabs-dimmed-text-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix(in srgb, currentColor 70%, transparent) |  | `src/zen/common/styles/zen-tokens.css:440` |
| `--zen-tabs-essential-glance-tab-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #fafafa | #404040 | `src/zen/common/styles/zen-tokens.css:433` |
| `--zen-tabs-reset-pin-separator-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(66, 61, 61, 0.3) | var(--color-white-alpha-30) | `src/zen/common/styles/zen-tokens.css:434` |
| `--zen-theme-picker-dot-color` | color | (JS, inline style) | set at runtime (JS) |  | `src/zen/spaces/ZenGradientGenerator.mjs:839` |
| `--zen-theme-picker-dot-color` | color | (JS, inline style) | set at runtime (JS) |  | `src/zen/spaces/ZenGradientGenerator.mjs:890` |
| `--zen-theme-picker-dot-color` | color | (JS, inline style) | set at runtime (JS) |  | `src/zen/spaces/ZenGradientGenerator.mjs:936` |
| `--zen-themed-toolbar-bg-transparent` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-branding-bg) | #171717 | `src/zen/common/styles/zen-theme.css:228` |
| `--zen-themed-toolbar-bg-transparent` | color | #main-window[windowtype="navigator:browser"]:not([popup-window]) » @media (-moz-windows-mica) or (-moz-platform: macos) or ((-moz-platform: linux) and -moz-pref('zen.widget.linux.transparency')) | transparent |  | `src/zen/common/styles/zen-theme.css:304` |
| `--zen-themed-toolbar-bg-transparent` | color | #main-window[windowtype="navigator:browser"]:not([popup-window]) » @media (-moz-windows-mica) or (-moz-platform: macos) or ((-moz-platform: linux) and -moz-pref('zen.widget.linux.transparency')) » @media (-moz-windows-mica) and (not (-moz-pref('widget.windows.mica.toplevel-backdrop', 1))) and (not (-moz-pref('widget.windows.mica.toplevel-backdrop', 2))) | rgba(255, 255, 255, 0.2) |  | `src/zen/common/styles/zen-theme.css:307` |
| `--zen-toast-shortcut-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-white-alpha-40) | var(--color-white-alpha-10) | `src/zen/common/styles/zen-tokens.css:361` |
| `--zen-toolbar-element-bg` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix(in oklch, var(--toolbox-textcolor) 8%, transparent) | color-mix(in oklch, var(--toolbox-textcolor) 15%, transparent) | `src/zen/common/styles/zen-theme.css:142` |
| `--zen-toolbar-element-bg-hover` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(0, 0, 0, 0.08) | var(--color-white-alpha-10) | `src/zen/common/styles/zen-tokens.css:513` |
| `--zen-transparent-browser-background` | color | :root:not([inDOMFullscreen="true"]):not([popup-window]) » & #tabbrowser-tabbox #tabbrowser-tabpanels .browserSidebarContainer | rgba(255, 255, 255, 0.6) | rgba(255, 255, 255, 0.1) | `src/zen/common/styles/zen-browser-container.css:8` |
| `--zen-urlbar-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | color-mix(in srgb, var(--zen-primary-color) 3%, #f4f4f4 97%) | color-mix(in srgb, var(--zen-primary-color) 4%, rgb(24, 24, 24) 96%) | `src/zen/common/styles/zen-theme.css:59` |
| `--zen-urlbar-background-base` | color | #urlbar[breakout-extend] » .urlbar-background | rgb(255, 255, 255) | rgb(26 26 26) | `src/zen/common/styles/zen-omnibox.css:265` |
| `--zen-urlbar-background-transparent` | color | #urlbar[breakout-extend] » .urlbar-background » @media -moz-pref("zen.theme.acrylic-urlbar") and (not (prefers-reduced-transparency: reduce)) » &:not(:-moz-window-inactive) | rgba(255, 255, 255, .94) | rgba(26, 26, 26, .85) | `src/zen/common/styles/zen-omnibox.css:268` |
| `--zen-urlbar-floating-outline-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-20) | #4a4a4a | `src/zen/common/styles/zen-tokens.css:451` |
| `--zen-urlbar-label-tint-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-50) | var(--color-white-alpha-20) | `src/zen/common/styles/zen-tokens.css:443` |
| `--zen-urlbar-selected-favicon-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-white-alpha-90) |  | `src/zen/common/styles/zen-tokens.css:444` |
| `--zen-urlbar-view-url-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #4a4a4a | #aaaaaa | `src/zen/common/styles/zen-tokens.css:460` |
| `--zen-welcome-app-color` | color | (JS, inline style) | set at runtime (JS) |  | `src/zen/welcome/ZenWelcome.mjs:866` |
| `--zen-welcome-check-border-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-30) | var(--color-white-alpha-40) | `src/zen/common/styles/zen-tokens.css:463` |
| `--zen-welcome-content-bg` | color | #zen-welcome | #f6f6f8f5 | #2b2b30ed | `src/zen/welcome/zen-welcome.css:23` |
| `--zen-welcome-mock-browser-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #e2e2e2 | #202020 | `src/zen/common/styles/zen-tokens.css:467` |
| `--zen-welcome-pages-text-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | #101010 | #ffffff | `src/zen/common/styles/zen-tokens.css:470` |
| `--zen-welcome-sidebar-bg` | color | #zen-welcome | #ffffff | #1c1c1e | `src/zen/welcome/zen-welcome.css:22` |
| `--zen-welcome-start-button-background` | color | :host(:is(.anonymous-content-host, notification-message)),:root | rgb(62, 115, 62) |  | `src/zen/common/styles/zen-tokens.css:466` |
| `--zen-welcome-surface-bg` | color | #zen-welcome | #ffffff | #1c1c1e | `src/zen/welcome/zen-welcome.css:24` |
| `--zen-welcome-tile-bg` | color | #zen-welcome | #ececee | #333338 | `src/zen/welcome/zen-welcome.css:25` |
| `--zen-workspace-scroll-to-tab-color` | color | :host(:is(.anonymous-content-host, notification-message)),:root | var(--color-black-alpha-80) | #ffffff | `src/zen/common/styles/zen-tokens.css:416` |
| `--input-min-height` | size | .zbs-author » & input | 20px |  | `src/zen/boosts/zen-boosts-share.css:199` |
| `--menu-panel-width-wide` | size | #zen-unified-site-data-panel | calc(var(--panel-width) - var(--panel-padding) * 2) |  | `src/zen/common/styles/zen-single-components.css:289` |
| `--menu-panel-width-wide` | size | #widget-overflow-mainView | 200px |  | `src/zen/common/styles/zen-single-components.css:631` |
| `--min-essentials-width-wrap` | size | .zen-essentials-container | calc(var(--tab-min-height) + 4px) |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:1251` |
| `--panel-width` | size | #zen-unified-site-data-panel | 220px |  | `src/zen/common/styles/zen-single-components.css:288` |
| `--panel-width` | size | #PanelUI-zen-emojis-picker | 250px |  | `src/zen/common/styles/zen-single-components.css:57` |
| `--panel-width` | size | #PanelUI-zen-gradient-generator | 364px |  | `src/zen/spaces/zen-gradient-generator.css:8` |
| `--size-item-large` | size | xul/button | 34px |  | `src/zen/common/styles/zen-buttons.css:14` |
| `--tab-collapsed-width` | size | tab-group[split-view-group] » & .tab-group-container » :root:not([zen-sidebar-expanded='true']) & | 38px |  | `src/zen/split-view/zen-split-group.inc.css:51` |
| `--tab-collapsed-width` | size | #tabbrowser-tabs » & .tabbrowser-tab » &[zen-essential="true"] .tabbrowser-tab | 34px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:464` |
| `--tab-min-height` | size | tab-group[split-view-group] » & .tab-group-container » & > .tabbrowser-tab » :root[zen-sidebar-expanded='true'] & | 28px |  | `src/zen/split-view/zen-split-group.inc.css:67` |
| `--tab-min-height` | size | #tabbrowser-tabs » & .tabbrowser-tab » & .tabbrowser-tab | 24px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:415` |
| `--tab-min-height` | size | #tabbrowser-tabs » & .tabbrowser-tab » &[zen-essential="true"] .tabbrowser-tab | 16px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:465` |
| `--tab-min-height` | size | :is(#navigator-toolbox, .zen-library-space-body)[zen-sidebar-expanded="true"] » & #zen-essentials | 46px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:612` |
| `--tab-min-width` | size | .zen-library-space-body | var(--zen-library-space-width) |  | `src/zen/library/zen-library.css:1348` |
| `--tab-min-width` | size | tab-group[split-view-group] » & .tab-group-container » :root:not([zen-sidebar-expanded='true']) & | 34px |  | `src/zen/split-view/zen-split-group.inc.css:53` |
| `--tab-min-width` | size | #tabbrowser-tabs » & .tabbrowser-tab » & .tabbrowser-tab | 24px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:416` |
| `--tab-min-width` | size | :root:not([zen-sidebar-expanded="true"]) | 48px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:745` |
| `--toggle-border-width` | size | .zen-library-row-actions moz-toggle | 0px |  | `src/zen/library/zen-library.css:1143` |
| `--toggle-height` | size | .zen-library-row-actions moz-toggle | 24px |  | `src/zen/library/zen-library.css:1141` |
| `--toggle-width` | size | .zen-library-row-actions moz-toggle | 44px |  | `src/zen/library/zen-library.css:1140` |
| `--toolbarbutton-icon-size` | size | (patch) | calc(2 * var(--toolbarbutton-padding-inner) + var(--zen-toolbar-button-size, 16px)) |  | `src/browser/themes/shared/toolbarbuttons-css.patch:41 (patch line)` |
| `--uei-icon-size` | size | #zen-overflow-extensions-list » :root[zen-single-toolbar="true"] &:not(:empty) | 14px |  | `src/zen/common/styles/zen-overflowing-addons.css:11` |
| `--uei-icon-size` | size | #zen-unified-site-data-panel | 16px |  | `src/zen/common/styles/zen-single-components.css:290` |
| `--urlbar-basic-component-size` | size | #urlbar-label-box,#urlbar-search-mode-indicator | auto |  | `src/zen/common/styles/zen-omnibox.css:632` |
| `--urlbar-container-height` | size | .urlbar | 48px |  | `src/zen/common/styles/zen-omnibox.css:24` |
| `--urlbar-container-height` | size | #urlbar[open][zen-floating-urlbar="true"] | 62px |  | `src/zen/common/styles/zen-omnibox.css:471` |
| `--urlbar-container-height` | size | .urlbar » :root[zen-single-toolbar="true"] &[breakout-extend], &[zen-floating-urlbar="true"] » &:not([zen-floating-urlbar="true"]) | 52px |  | `src/zen/common/styles/zen-omnibox.css:50` |
| `--urlbar-container-height` | size | :root[zen-little-window-urlbar-only] » #urlbar[open][zen-floating-urlbar="true"] | 66px |  | `src/zen/little-window/zen-little-window.css:452` |
| `--urlbar-container-height` | size | Single Toolbar Mode - Further Layout Adjustments ========================================================================== */:root[zen-single-toolbar="true"] » & #urlbar-container[breakout="true"]:has(#urlbar[zen-floating-urlbar="true"]) | 36px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:104` |
| `--urlbar-height` | size | (JS, inline style) | set at runtime (JS) |  | `src/zen/common/modules/ZenVerticalTabsManager.mjs:343` |
| `--urlbar-height` | size | Single Toolbar Mode - Further Layout Adjustments ========================================================================== */:root[zen-single-toolbar="true"] » & #urlbar-container[breakout="true"]:has(#urlbar[zen-floating-urlbar="true"]) | 36px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:105` |
| `--urlbarview-row-min-height` | size | .urlbar | 45px |  | `src/zen/common/styles/zen-omnibox.css:33` |
| `--zen-about-width` | size | :root | 280px |  | `src/zen/about/zen-about.css:8` |
| `--zen-bookmark-panel-favicon-container-size` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 100px |  | `src/zen/common/styles/zen-tokens.css:341` |
| `--zen-boosts-code-bars-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 100px |  | `src/zen/common/styles/zen-tokens.css:193` |
| `--zen-boosts-code-editor-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 452px |  | `src/zen/common/styles/zen-tokens.css:191` |
| `--zen-boosts-editor-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 184px |  | `src/zen/common/styles/zen-tokens.css:190` |
| `--zen-boosts-name-max-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 100px |  | `src/zen/common/styles/zen-tokens.css:194` |
| `--zen-boosts-share-content-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 240px |  | `src/zen/common/styles/zen-tokens.css:199` |
| `--zen-boosts-share-info-panel-max-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 365px |  | `src/zen/common/styles/zen-tokens.css:198` |
| `--zen-boosts-share-name-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 236px |  | `src/zen/common/styles/zen-tokens.css:197` |
| `--zen-boosts-share-success-heart-size` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 100px |  | `src/zen/common/styles/zen-tokens.css:200` |
| `--zen-boosts-share-width` | size | .zbs-dialog | 470px |  | `src/zen/boosts/zen-boosts-share.css:15` |
| `--zen-boosts-source-editor-max-size` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 1000px |  | `src/zen/common/styles/zen-tokens.css:192` |
| `--zen-browser-toolbar-capture-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 280px |  | `src/zen/common/styles/zen-tokens.css:229` |
| `--zen-browser-toolbar-developer-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 40px |  | `src/zen/common/styles/zen-tokens.css:226` |
| `--zen-browser-toolbar-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 34px |  | `src/zen/common/styles/zen-tokens.css:225` |
| `--zen-browser-window-min-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 495px |  | `src/zen/common/styles/zen-tokens.css:238` |
| `--zen-drag-indicator-height` | size | #zen-drag-indicator | 2px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:1389` |
| `--zen-emojis-picker-pages-max-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 230px |  | `src/zen/common/styles/zen-tokens.css:390` |
| `--zen-folder-tabs-list-max-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 263px |  | `src/zen/common/styles/zen-tokens.css:257` |
| `--zen-folder-tabs-popup-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 250px |  | `src/zen/common/styles/zen-tokens.css:256` |
| `--zen-glance-close-confirm-label-max-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 4rem |  | `src/zen/common/styles/zen-tokens.css:269` |
| `--zen-gradient-height` | size | .zen-browser-generic-background,.zen-library-space | 100vh |  | `src/zen/common/styles/zen-browser-ui.css:110` |
| `--zen-gradient-width` | size | .zen-browser-generic-background,.zen-library-space | 100vw |  | `src/zen/common/styles/zen-browser-ui.css:109` |
| `--zen-grain-tile` | size | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper | 155px |  | `src/zen/common/styles/zen-browser-ui.css:40` |
| `--zen-grain-tile` | size | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture="sand"] | 100px |  | `src/zen/common/styles/zen-browser-ui.css:55` |
| `--zen-grain-tile` | size | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture="denim"] | 100px |  | `src/zen/common/styles/zen-browser-ui.css:61` |
| `--zen-grain-tile` | size | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture="tweed"] | 100px |  | `src/zen/common/styles/zen-browser-ui.css:72` |
| `--zen-grain-tile-old` | size | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture-old="tweed"] | 100px |  | `src/zen/common/styles/zen-browser-ui.css:101` |
| `--zen-grain-tile-old` | size | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper | 155px |  | `src/zen/common/styles/zen-browser-ui.css:44` |
| `--zen-grain-tile-old` | size | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture-old="sand"] | 100px |  | `src/zen/common/styles/zen-browser-ui.css:84` |
| `--zen-grain-tile-old` | size | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture-old="denim"] | 100px |  | `src/zen/common/styles/zen-browser-ui.css:90` |
| `--zen-inline-urlbar-width` | size | (JS, inline style) | set at runtime (JS) |  | `src/zen/browser-toolbar/ZenBrowserToolbar.sys.mjs:621` |
| `--zen-integrations-action-icon-size` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 14px |  | `src/zen/common/styles/zen-tokens.css:279` |
| `--zen-integrations-action-size` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 32px |  | `src/zen/common/styles/zen-tokens.css:278` |
| `--zen-integrations-day-hour-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 46px |  | `src/zen/common/styles/zen-tokens.css:276` |
| `--zen-integrations-event-column-width` | size | .zen-integrations-event | calc((100% - var(--zen-integrations-day-gutter) - var(--zen-space-6)) / var(--zen-integrations-event-columns)) |  | `src/zen/integrations/zen-integrations.css:183` |
| `--zen-integrations-event-width` | size | .zen-integrations-event | calc(var(--zen-integrations-event-column-width) - var(--zen-space-2)) |  | `src/zen/integrations/zen-integrations.css:185` |
| `--zen-integrations-messages-max-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 340px |  | `src/zen/common/styles/zen-tokens.css:280` |
| `--zen-integrations-panel-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 256px |  | `src/zen/common/styles/zen-tokens.css:275` |
| `--zen-library-content-width` | size | (JS, inline style) | set at runtime (JS) |  | `src/zen/library/sections/ZenLibrarySpacesSection.mjs:302` |
| `--zen-library-media-preview-file-icon-size` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 128px |  | `src/zen/common/styles/zen-tokens.css:290` |
| `--zen-library-media-preview-panel-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | min(78vw, 1100px) |  | `src/zen/common/styles/zen-tokens.css:288` |
| `--zen-library-media-preview-stage-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | min(64vh, 620px) |  | `src/zen/common/styles/zen-tokens.css:289` |
| `--zen-library-min-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 418px |  | `src/zen/common/styles/zen-tokens.css:286` |
| `--zen-library-side-min-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 110px |  | `src/zen/common/styles/zen-tokens.css:287` |
| `--zen-library-sprite-size` | size | #zen-library-button | 20px |  | `src/zen/common/styles/zen-library-widget.css:22` |
| `--zen-library-sprite-size` | size | .zen-library-tab | 28px |  | `src/zen/library/zen-library.css:165` |
| `--zen-library-sprite-size` | size | .zen-library-media-opt-in-icon | 40px |  | `src/zen/library/zen-library.css:470` |
| `--zen-library-widget-progress-border-width` | size | .zen-library-download-progress | 4px |  | `src/zen/common/styles/zen-library-widget.css:194` |
| `--zen-library-width` | size | zen-library | clamp(var(--zen-library-min-width), var(--zen-library-content-width, 0px), 95vw) |  | `src/zen/library/zen-library.css:22` |
| `--zen-little-window-download-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 260px |  | `src/zen/common/styles/zen-tokens.css:335` |
| `--zen-little-window-intro-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 300px |  | `src/zen/common/styles/zen-tokens.css:334` |
| `--zen-loading-progress-bar-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 0.4rem |  | `src/zen/common/styles/zen-tokens.css:393` |
| `--zen-loading-progress-bar-settled-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 10rem |  | `src/zen/common/styles/zen-tokens.css:150` |
| `--zen-loading-progress-bar-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 5rem |  | `src/zen/common/styles/zen-tokens.css:394` |
| `--zen-media-progress-height` | size | #zen-media-controls-toolbar | 4px |  | `src/zen/media/zen-media-controls.css:8` |
| `--zen-notification-stack-max-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 30rem |  | `src/zen/common/styles/zen-tokens.css:392` |
| `--zen-panel-separator-width` | size | :root | 1px |  | `src/zen/common/styles/zen-popup.css:31` |
| `--zen-preferences-layout-preview-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 250px |  | `src/zen/common/styles/zen-tokens.css:373` |
| `--zen-preferences-theme-dialog-min-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 650px |  | `src/zen/common/styles/zen-tokens.css:372` |
| `--zen-print-settings-min-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 350px |  | `src/zen/common/styles/zen-tokens.css:342` |
| `--zen-settings-art-face-size` | size | :root | 24px |  | `src/zen/settings/zen-settings-window.css:41` |
| `--zen-settings-art-key-edge-width` | size | :root | 4px 4px 8px |  | `src/zen/settings/zen-settings-window.css:42` |
| `--zen-settings-art-key-icon-size` | size | :root | 50cqi |  | `src/zen/settings/zen-settings-window.css:40` |
| `--zen-settings-art-key-size` | size | :root | 60px |  | `src/zen/settings/zen-settings-window.css:39` |
| `--zen-settings-dialog-max-height` | size | :root | calc(100vh - 40px) |  | `src/zen/settings/zen-settings-window.css:36` |
| `--zen-settings-dialog-max-width` | size | :root | calc(100vw - 40px) |  | `src/zen/settings/zen-settings-window.css:35` |
| `--zen-settings-dialog-width` | size | :root | 480px |  | `src/zen/settings/zen-settings-window.css:34` |
| `--zen-settings-icon-size` | size | :root | 16px |  | `src/zen/settings/zen-settings-window.css:12` |
| `--zen-settings-keyword-width` | size | :root | 110px |  | `src/zen/settings/zen-settings-window.css:33` |
| `--zen-settings-layout-thumbnail-width` | size | :root | 84px |  | `src/zen/settings/zen-settings-window.css:38` |
| `--zen-settings-min-height` | size | :root | 440px |  | `src/zen/settings/zen-settings-window.css:16` |
| `--zen-settings-min-width` | size | :root | 760px |  | `src/zen/settings/zen-settings-window.css:15` |
| `--zen-settings-shortcuts-aside-width` | size | :root | 182px |  | `src/zen/settings/zen-settings-window.css:32` |
| `--zen-settings-sidebar-width` | size | :root | 208px |  | `src/zen/settings/zen-settings-window.css:17` |
| `--zen-settings-win-tile-width` | size | :root | 148px |  | `src/zen/settings/zen-settings-window.css:109` |
| `--zen-share-add-button-min-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 260px |  | `src/zen/common/styles/zen-tokens.css:380` |
| `--zen-share-card-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 325px |  | `src/zen/common/styles/zen-tokens.css:379` |
| `--zen-sidebar-width` | size | (JS, inline style) | set at runtime (JS) |  | `src/zen/common/sys/ZenCustomizableUI.sys.mjs:113` |
| `--zen-sidebar-width` | size | (JS, inline style) | set at runtime (JS) |  | `src/zen/common/sys/ZenCustomizableUI.sys.mjs:143` |
| `--zen-sidebar-width` | size | (JS, inline style) | set at runtime (JS) |  | `src/zen/common/sys/ZenCustomizableUI.sys.mjs:251` |
| `--zen-site-data-addons-max-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 420px |  | `src/zen/common/styles/zen-tokens.css:391` |
| `--zen-size-1-5` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 1.5px |  | `src/zen/common/styles/zen-tokens.css:45` |
| `--zen-size-10` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 10px |  | `src/zen/common/styles/zen-tokens.css:54` |
| `--zen-size-13` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 13px |  | `src/zen/common/styles/zen-tokens.css:55` |
| `--zen-size-14` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 14px |  | `src/zen/common/styles/zen-tokens.css:56` |
| `--zen-size-15` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 15px |  | `src/zen/common/styles/zen-tokens.css:57` |
| `--zen-size-18` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 18px |  | `src/zen/common/styles/zen-tokens.css:58` |
| `--zen-size-2` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 2px |  | `src/zen/common/styles/zen-tokens.css:46` |
| `--zen-size-2-5` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 2.5px |  | `src/zen/common/styles/zen-tokens.css:47` |
| `--zen-size-22` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 22px |  | `src/zen/common/styles/zen-tokens.css:59` |
| `--zen-size-25` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 25px |  | `src/zen/common/styles/zen-tokens.css:60` |
| `--zen-size-26` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 26px |  | `src/zen/common/styles/zen-tokens.css:61` |
| `--zen-size-28` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 28px |  | `src/zen/common/styles/zen-tokens.css:62` |
| `--zen-size-3` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 3px |  | `src/zen/common/styles/zen-tokens.css:48` |
| `--zen-size-30` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 30px |  | `src/zen/common/styles/zen-tokens.css:63` |
| `--zen-size-34` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 34px |  | `src/zen/common/styles/zen-tokens.css:64` |
| `--zen-size-36` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 36px |  | `src/zen/common/styles/zen-tokens.css:65` |
| `--zen-size-38` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 38px |  | `src/zen/common/styles/zen-tokens.css:66` |
| `--zen-size-4` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 4px |  | `src/zen/common/styles/zen-tokens.css:49` |
| `--zen-size-40` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 40px |  | `src/zen/common/styles/zen-tokens.css:67` |
| `--zen-size-42` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 42px |  | `src/zen/common/styles/zen-tokens.css:68` |
| `--zen-size-44` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 44px |  | `src/zen/common/styles/zen-tokens.css:69` |
| `--zen-size-46` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 46px |  | `src/zen/common/styles/zen-tokens.css:70` |
| `--zen-size-5` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 5px |  | `src/zen/common/styles/zen-tokens.css:50` |
| `--zen-size-50` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 50px |  | `src/zen/common/styles/zen-tokens.css:71` |
| `--zen-size-52` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 52px |  | `src/zen/common/styles/zen-tokens.css:72` |
| `--zen-size-56` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 56px |  | `src/zen/common/styles/zen-tokens.css:73` |
| `--zen-size-6` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 6px |  | `src/zen/common/styles/zen-tokens.css:51` |
| `--zen-size-60` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 60px |  | `src/zen/common/styles/zen-tokens.css:74` |
| `--zen-size-64` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 64px |  | `src/zen/common/styles/zen-tokens.css:75` |
| `--zen-size-70` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 70px |  | `src/zen/common/styles/zen-tokens.css:76` |
| `--zen-size-8` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 8px |  | `src/zen/common/styles/zen-tokens.css:52` |
| `--zen-size-80` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 80px |  | `src/zen/common/styles/zen-tokens.css:77` |
| `--zen-size-9` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 9px |  | `src/zen/common/styles/zen-tokens.css:53` |
| `--zen-split-view-drag-image-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 250px |  | `src/zen/common/styles/zen-tokens.css:423` |
| `--zen-split-view-drag-image-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 200px |  | `src/zen/common/styles/zen-tokens.css:422` |
| `--zen-toast-max-height` | size | #zen-toast-container » & .zen-toast | 42px |  | `src/zen/common/styles/zen-popup.css:324` |
| `--zen-toast-max-height` | size | #zen-toast-container » & .zen-toast » @media (-moz-platform: macos) | 48px |  | `src/zen/common/styles/zen-popup.css:327` |
| `--zen-toolbar-button-size` | size | .zen-library-media-preview-header | 15px |  | `src/zen/common/styles/zen-library-media-preview.css:32` |
| `--zen-toolbar-button-size` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 16px |  | `src/zen/common/styles/zen-theme.css:169` |
| `--zen-toolbar-button-size` | size | :host(:is(.anonymous-content-host, notification-message)),:root » @media (-moz-platform: macos) | 17px |  | `src/zen/common/styles/zen-theme.css:171` |
| `--zen-toolbar-button-size` | size | @media (-moz-platform: macos) » #zen-sidebar-foot-buttons, #zen-library-footer | 18px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:481` |
| `--zen-toolbar-height` | size | :root:not([inDOMFullscreen="true"]):not([popup-window]) » @media (not -moz-pref("zen.view.shift-down-site-on-hover")) and -moz-pref("zen.view.hide-window-controls") » .browserSidebarContainer:is(.deck-selected, [zen-split="true"]) .browserContainer » :root[zen-single-toolbar="true"] & | 34px |  | `src/zen/common/styles/zen-browser-container.css:40` |
| `--zen-toolbar-height` | size | #nav-bar » :root[zen-single-toolbar="true"] & | 37px |  | `src/zen/common/styles/zen-browser-ui.css:243` |
| `--zen-toolbar-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 38px |  | `src/zen/common/styles/zen-theme.css:152` |
| `--zen-toolbar-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root » @media (-moz-platform: macos) | 42px |  | `src/zen/common/styles/zen-theme.css:154` |
| `--zen-toolbar-height` | size | :root[zen-little-window] » &:not([zen-little-window-urlbar-only]) | calc(34px + 2 * var(--zen-space-6)) |  | `src/zen/little-window/zen-little-window.css:46` |
| `--zen-toolbar-height` | size | :root (top level) | 34px |  | `src/zen/tabs/zen-tabs/vertical-tabs-topbar.inc.css:7` |
| `--zen-toolbar-height` | size | #zen-sidebar-top-buttons » :root[zen-single-toolbar="true"] & | 36px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:1126` |
| `--zen-toolbar-height` | size | #zen-sidebar-top-buttons » :root[zen-single-toolbar="true"] & » @media (-moz-platform: macos) | 38px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:1128` |
| `--zen-toolbar-height-with-bookmarks` | size | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-toolbar-height) |  | `src/zen/common/styles/zen-theme.css:158` |
| `--zen-toolbar-height-with-bookmarks` | size | :host(:is(.anonymous-content-host, notification-message)),:root » &[zen-has-bookmarks] | calc(var(--zen-toolbar-height) + 30px) |  | `src/zen/common/styles/zen-theme.css:161` |
| `--zen-toolbox-max-width` | size | &:not([zen-compact-animating]) » #navigator-toolbox | 62px |  | `src/zen/compact-mode/sidebar.inc.css:45` |
| `--zen-toolbox-max-width` | size | :root:not([zen-sidebar-expanded="true"]) | calc(var(--tab-min-width) + var(--zen-toolbox-padding) * 2) |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:747` |
| `--zen-toolbox-min-width` | size | .zen-library-space-body | fit-content |  | `src/zen/library/zen-library.css:1347` |
| `--zen-toolbox-min-width` | size | :is(#navigator-toolbox, .zen-library-space-body)[zen-sidebar-expanded="true"] | 163px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:559` |
| `--zen-traffic-light-size` | size | @media (-moz-platform: macos) » @media -moz-pref("zen.widget.mac.mono-window-controls") » :root:not([window-modal-open="true"]) .titlebar-buttonbox-container | 6px |  | `src/zen/common/styles/zen-browser-ui.css:324` |
| `--zen-traffic-light-size` | size | @media (-moz-platform: macos) » @media -moz-pref("zen.widget.mac.mono-window-controls") » :root:not([window-modal-open="true"]) .titlebar-buttonbox-container » @media (-moz-mac-tahoe-theme) | 7px |  | `src/zen/common/styles/zen-browser-ui.css:327` |
| `--zen-urlbar-floating-min-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | min(90%, 62rem) |  | `src/zen/common/styles/zen-tokens.css:455` |
| `--zen-urlbar-notification-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 56px |  | `src/zen/common/styles/zen-tokens.css:457` |
| `--zen-urlbar-results-max-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 244px |  | `src/zen/common/styles/zen-tokens.css:456` |
| `--zen-urlbar-single-toolbar-open-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | min(90%, 40rem) |  | `src/zen/common/styles/zen-tokens.css:454` |
| `--zen-welcome-import-option-min-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 9rem |  | `src/zen/common/styles/zen-tokens.css:485` |
| `--zen-welcome-mock-tab-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 4.5rem |  | `src/zen/common/styles/zen-tokens.css:486` |
| `--zen-welcome-option-compact-max-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 24rem |  | `src/zen/common/styles/zen-tokens.css:483` |
| `--zen-welcome-option-compact-min-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 7.5rem |  | `src/zen/common/styles/zen-tokens.css:484` |
| `--zen-welcome-option-max-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 30rem |  | `src/zen/common/styles/zen-tokens.css:482` |
| `--zen-welcome-start-button-min-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 100px |  | `src/zen/common/styles/zen-tokens.css:481` |
| `--zen-welcome-window-min-height` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 560px |  | `src/zen/common/styles/zen-tokens.css:480` |
| `--zen-welcome-window-min-width` | size | :host(:is(.anonymous-content-host, notification-message)),:root | 875px |  | `src/zen/common/styles/zen-tokens.css:479` |
| `--arrowpanel-menuitem-margin` | spacing | :root | var(--uc-arrowpanel-menuitem-margin-block) var(--uc-arrowpanel-menuitem-margin-inline) |  | `src/zen/common/styles/zen-popup.css:12` |
| `--arrowpanel-menuitem-padding-block` | spacing | :root | 8px |  | `src/zen/common/styles/zen-popup.css:13` |
| `--arrowpanel-menuitem-padding-block` | spacing | .panel-subview-footer-button | 20px |  | `src/zen/common/styles/zen-popup.css:224` |
| `--arrowpanel-menuitem-padding-inline` | spacing | :root | 14px |  | `src/zen/common/styles/zen-popup.css:14` |
| `--arrowpanel-menuitem-padding-inline` | spacing | .panel-subview-footer-button | 15px |  | `src/zen/common/styles/zen-popup.css:225` |
| `--menuitem-padding` | spacing | menupopup,panel | 6px |  | `src/zen/common/styles/zen-popup.css:39` |
| `--panel-padding` | spacing | #zen-boost-advanced-color-options-panel | 15px |  | `src/zen/boosts/zen-advanced-color-options.css:8` |
| `--panel-padding` | spacing | #zen-unified-site-data-panel | 0px |  | `src/zen/common/styles/zen-single-components.css:287` |
| `--panel-padding` | spacing | #PanelUI-zen-emojis-picker | 0px |  | `src/zen/common/styles/zen-single-components.css:58` |
| `--panel-padding` | spacing | #zen-folder-tabs-popup | 0 |  | `src/zen/folders/zen-folders.css:218` |
| `--panel-padding` | spacing | #zen-integrations-panel | 0 |  | `src/zen/integrations/zen-integrations.css:6` |
| `--panel-padding` | spacing | #PanelUI-zen-gradient-generator | 10px |  | `src/zen/spaces/zen-gradient-generator.css:9` |
| `--panel-padding` | spacing | #zen-split-view-actions | 0 |  | `src/zen/split-view/zen-split-view.css:184` |
| `--panel-separator-margin-horizontal` | spacing | :root | 1px |  | `src/zen/common/styles/zen-popup.css:19` |
| `--panel-separator-margin-vertical` | spacing | :root | 2px |  | `src/zen/common/styles/zen-popup.css:18` |
| `--tab-close-button-padding` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 4px |  | `src/zen/common/styles/zen-theme.css:225` |
| `--tab-icon-end-margin` | spacing | :is(#navigator-toolbox, .zen-library-space-body)[zen-sidebar-expanded="true"] » #tabbrowser-tabs | var(--toolbarbutton-padding-inner) |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:570` |
| `--tab-icon-end-margin` | spacing | :is(#navigator-toolbox, .zen-library-space-body)[zen-sidebar-expanded="true"] » & #tabbrowser-tabs | 8.5px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:660` |
| `--tab-inner-inline-margin` | spacing | #tabbrowser-tabs | 0 |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:324` |
| `--tab-margin-block` | spacing | #tabbrowser-tabs | 2px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:329` |
| `--tab-padding-inline` | spacing | :is(#navigator-toolbox, .zen-library-space-body)[zen-sidebar-expanded="true"] » & #tabbrowser-tabs | 8px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:659` |
| `--tab-padding-inline` | spacing | :is(#navigator-toolbox, .zen-library-space-body)[zen-sidebar-expanded="true"] » & #tabbrowser-tabs » & .tabbrowser-tab » .tab-close-button | 0 |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:723` |
| `--toggle-dot-margin` | spacing | .zen-library-row-actions moz-toggle | 2px |  | `src/zen/library/zen-library.css:1142` |
| `--toolbarbutton-padding-inner` | spacing | #nav-bar-customization-target | var(--zen-toolbar-button-inner-padding) |  | `src/zen/common/styles/zen-omnibox.css:439` |
| `--toolbarbutton-padding-inner` | spacing | .toolbarbutton-1:not(#tabs-newtab-button), .urlbar-page-action,.identity-box-button | 6px |  | `src/zen/common/styles/zen-single-components.css:189` |
| `--toolbarbutton-padding-inner` | spacing | .zen-current-workspace-indicator » .zen-workspaces-actions | 6px |  | `src/zen/spaces/zen-workspaces.css:285` |
| `--toolbarbutton-padding-inner` | spacing | #zen-sidebar-top-buttons » :root[zen-sidebar-expanded="true"] & | var(--zen-toolbar-button-inner-padding) |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:1122` |
| `--toolbarbutton-padding-inner` | spacing | .tabbrowser-tab[zen-essential="true"] | 0 |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:1286` |
| `--toolbarbutton-padding-inner` | spacing | #tabbrowser-tabs » & .tabbrowser-tab » & .tabbrowser-tab | 0 |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:411` |
| `--toolbarbutton-padding-inner` | spacing | #tabbrowser-tabs » & .tabbrowser-tab » & .tabbrowser-tab » & .tab-icon-image | 0 |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:439` |
| `--toolbarbutton-padding-inner` | spacing | :is(#navigator-toolbox, .zen-library-space-body)[zen-sidebar-expanded="true"] » #tabbrowser-tabs | 10px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:569` |
| `--toolbarbutton-padding-outer` | spacing | .toolbarbutton-1:not(#tabs-newtab-button), .urlbar-page-action,.identity-box-button | 1px |  | `src/zen/common/styles/zen-single-components.css:190` |
| `--toolbarbutton-padding-outer` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 4px |  | `src/zen/common/styles/zen-theme.css:157` |
| `--toolbarbutton-padding-outer` | spacing | #zen-media-controls-toolbar » .zen-media-buttons-hbox | 2px |  | `src/zen/media/zen-media-controls.css:27` |
| `--toolbarbutton-padding-outer` | spacing | .zen-media-controls-hbox | 0 |  | `src/zen/media/zen-media-controls.css:369` |
| `--toolbarbutton-padding-outer` | spacing | Single Toolbar Mode - Further Layout Adjustments ========================================================================== */:root[zen-single-toolbar="true"] » & #zen-sidebar-top-buttons » &[overflowing] .toolbarbutton-1 | 0px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:118` |
| `--uc-arrowpanel-menuicon-margin-inline` | spacing | :root | 14px |  | `src/zen/common/styles/zen-popup.css:15` |
| `--uc-arrowpanel-menuitem-margin-block` | spacing | :root | 2px |  | `src/zen/common/styles/zen-popup.css:17` |
| `--uc-arrowpanel-menuitem-margin-inline` | spacing | :root | 4px |  | `src/zen/common/styles/zen-popup.css:16` |
| `--uc-autocomplete-panel-menuicon-padding-inline` | spacing | :root | 14px |  | `src/zen/common/styles/zen-popup.css:26` |
| `--uc-autocomplete-panel-menuitem-margin` | spacing | :root | 4px |  | `src/zen/common/styles/zen-popup.css:25` |
| `--uc-autocomplete-panel-separator-margin-vertical` | spacing | :root | 4px |  | `src/zen/common/styles/zen-popup.css:27` |
| `--uc-panel-zoom-button-inline-padding` | spacing | :root | 9px |  | `src/zen/common/styles/zen-popup.css:22` |
| `--uc-panel-zoom-button-padding` | spacing | :root | 8px |  | `src/zen/common/styles/zen-popup.css:21` |
| `--uc-panel-zoom-padding-block` | spacing | :root | calc(var(--panel-separator-margin-vertical) + var(--uc-arrowpanel-menuitem-margin-block)) |  | `src/zen/common/styles/zen-popup.css:23` |
| `--uc-permission-item-padding-inline` | spacing | :root | 16px |  | `src/zen/common/styles/zen-popup.css:30` |
| `--uc-permission-itemcontainer-padding-block` | spacing | :root | 8px |  | `src/zen/common/styles/zen-popup.css:29` |
| `--urlbar-container-padding` | spacing | .urlbar | 4px |  | `src/zen/common/styles/zen-omnibox.css:28` |
| `--urlbar-container-padding` | spacing | .urlbar » &[breakout-extend] | 0px |  | `src/zen/common/styles/zen-omnibox.css:36` |
| `--urlbar-container-padding` | spacing | .urlbar » :root[zen-single-toolbar="true"] &[breakout-extend], &[zen-floating-urlbar="true"] | 3px |  | `src/zen/common/styles/zen-omnibox.css:46` |
| `--urlbar-icon-padding` | spacing | (patch) | calc((var(--urlbar-height) - 2px /* border */ - 14px /* icon */) / 2) |  | `src/browser/themes/shared/urlbar-css.patch:31 (patch line)` |
| `--urlbar-input-container-padding` | spacing | (patch) | 2px |  | `src/browser/themes/shared/urlbar-css.patch:34 (patch line)` |
| `--urlbar-margin-block-start-open` | spacing | (patch) | calc((var(--urlbar-container-height) - var(--urlbar-height)) / 2) |  | `src/browser/themes/shared/urlbar-css.patch:55 (patch line)` |
| `--urlbar-margin-block-start-open` | spacing | (patch) | 0px |  | `src/browser/themes/shared/urlbar-css.patch:73 (patch line)` |
| `--urlbar-margin-inline` | spacing | .urlbar | 5px |  | `src/zen/common/styles/zen-omnibox.css:27` |
| `--urlbar-margin-inline` | spacing | .urlbar » :root[zen-single-toolbar="true"] &[breakout-extend], &[zen-floating-urlbar="true"] | 11px |  | `src/zen/common/styles/zen-omnibox.css:47` |
| `--urlbar-margin-inline` | spacing | #urlbar[open][zen-floating-urlbar="true"] | 12px |  | `src/zen/common/styles/zen-omnibox.css:472` |
| `--urlbar-margin-inline` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 1px |  | `src/zen/common/styles/zen-theme.css:216` |
| `--urlbarview-results-padding` | spacing | (patch) | 8px |  | `src/browser/themes/shared/urlbar/view-proton-css.patch:14 (patch line)` |
| `--urlbarview-results-padding` | spacing | .urlbar | 12px |  | `src/zen/common/styles/zen-omnibox.css:23` |
| `--urlbarview-row-padding-block` | spacing | .urlbarView-row | 10px |  | `src/zen/common/styles/zen-omnibox.css:642` |
| `--urlbarview-row-padding-inline` | spacing | .urlbarView-row | 8px |  | `src/zen/common/styles/zen-omnibox.css:641` |
| `--zen-bookmark-workspace-list-max-height` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 200px |  | `src/zen/common/styles/zen-tokens.css:355` |
| `--zen-boosts-share-header-gap` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 2pt |  | `src/zen/common/styles/zen-tokens.css:203` |
| `--zen-browser-container-margin-top-fix` | spacing | :root:not([inDOMFullscreen="true"]):not([popup-window]) » @media (not -moz-pref("zen.view.shift-down-site-on-hover")) and -moz-pref("zen.view.hide-window-controls") » .browserSidebarContainer:is(.deck-selected, [zen-split="true"]) .browserContainer » #tabbrowser-tabpanels[has-toolbar-hovered] & | calc(-1 * var(--zen-toolbar-height) + var(--zen-element-separation)) |  | `src/zen/common/styles/zen-browser-container.css:44` |
| `--zen-browser-container-margin-top-fix` | spacing | :root:not([inDOMFullscreen="true"]):not([popup-window]) » @media (not -moz-pref("zen.view.shift-down-site-on-hover")) and -moz-pref("zen.view.hide-window-controls") » .browserSidebarContainer:is(.deck-selected, [zen-split="true"]) .browserContainer » #tabbrowser-tabpanels[has-toolbar-hovered] & » :root:not([zen-single-toolbar="true"]) & | calc(-1 * var(--zen-toolbar-height-with-bookmarks) + var(--zen-element-separation)) |  | `src/zen/common/styles/zen-browser-container.css:47` |
| `--zen-browser-container-margin-top-fix` | spacing | :root:not([inDOMFullscreen="true"]):not([popup-window]) » @media (not -moz-pref("zen.view.shift-down-site-on-hover")) and -moz-pref("zen.view.hide-window-controls") » .browserSidebarContainer:is(.deck-selected, [zen-split="true"]) .browserContainer » #tabbrowser-tabpanels[has-toolbar-hovered] & » @media -moz-pref("zen.view.experimental-no-window-controls") or (not -moz-pref("browser.tabs.inTitlebar")) » :root:not([zen-has-bookmarks])[zen-single-toolbar="true"] & | 0px |  | `src/zen/common/styles/zen-browser-container.css:52` |
| `--zen-browser-toolbar-inset` | spacing | [zen-browser-toolbar] » &[zen-browser-toolbar="developer"] | var(--zen-browser-toolbar-developer-height) |  | `src/zen/browser-toolbar/zen-browser-toolbar.css:11` |
| `--zen-browser-toolbar-inset` | spacing | [zen-browser-toolbar] | var(--zen-browser-toolbar-height) |  | `src/zen/browser-toolbar/zen-browser-toolbar.css:8` |
| `--zen-button-padding` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 0.6rem 1.2rem |  | `src/zen/common/styles/zen-tokens.css:516` |
| `--zen-element-separation` | spacing | :root[zen-no-padding="true"] .browserSidebarContainer.zen-glance-background | 6px |  | `src/zen/glance/zen-glance.css:99` |
| `--zen-element-separation` | spacing | #tabbrowser-tabbox[zen-split-view="true"] » :root[zen-no-padding="true"] & | 8px |  | `src/zen/split-view/zen-split-view.css:105` |
| `--zen-folder-indent` | spacing | (JS, inline style) | set at runtime (JS) |  | `src/zen/folders/ZenFolders.mjs:1171` |
| `--zen-folder-indent` | spacing | (JS, inline style) | set at runtime (JS) |  | `src/zen/folders/ZenFolders.mjs:1174` |
| `--zen-folder-indent` | spacing | zen-folder » & > .tab-group-container » :root[zen-sidebar-expanded] & > * | 14px |  | `src/zen/folders/zen-folders.css:55` |
| `--zen-folder-indent` | spacing | tab-group[split-view-group] » & .tab-group-container » & > .tabbrowser-tab | 0 |  | `src/zen/split-view/zen-split-group.inc.css:64` |
| `--zen-library-routing-gap` | spacing | .zen-library-routing-lines | 8px |  | `src/zen/library/zen-library.css:815` |
| `--zen-library-space-gap` | spacing | .zen-library-spaces | 24px |  | `src/zen/library/zen-library.css:1239` |
| `--zen-library-space-width` | spacing | .zen-library-spaces | 242px |  | `src/zen/library/zen-library.css:1238` |
| `--zen-media-stack-gap` | spacing | #zen-media-controls-toolbar | 6px |  | `src/zen/media/zen-media-controls.css:11` |
| `--zen-min-toolbox-padding` | spacing | #browser,zen-library | 5px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:86` |
| `--zen-min-toolbox-padding` | spacing | #browser,zen-library » @media (-moz-platform: macos) | 6px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:88` |
| `--zen-preferences-navigation-padding` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 4% |  | `src/zen/common/styles/zen-tokens.css:368` |
| `--zen-sidebar-compact-top-offset` | spacing | (patch) | 1px |  | `src/browser/themes/windows/browser-css.patch:20 (patch line)` |
| `--zen-space-10` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 10px |  | `src/zen/common/styles/zen-tokens.css:22` |
| `--zen-space-100` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 100px |  | `src/zen/common/styles/zen-tokens.css:42` |
| `--zen-space-12` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 12px |  | `src/zen/common/styles/zen-tokens.css:23` |
| `--zen-space-13` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 13px |  | `src/zen/common/styles/zen-tokens.css:24` |
| `--zen-space-14` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 14px |  | `src/zen/common/styles/zen-tokens.css:25` |
| `--zen-space-15` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 15px |  | `src/zen/common/styles/zen-tokens.css:26` |
| `--zen-space-16` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 16px |  | `src/zen/common/styles/zen-tokens.css:27` |
| `--zen-space-18` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 18px |  | `src/zen/common/styles/zen-tokens.css:28` |
| `--zen-space-2` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 2px |  | `src/zen/common/styles/zen-tokens.css:13` |
| `--zen-space-20` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 20px |  | `src/zen/common/styles/zen-tokens.css:29` |
| `--zen-space-22` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 22px |  | `src/zen/common/styles/zen-tokens.css:30` |
| `--zen-space-24` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 24px |  | `src/zen/common/styles/zen-tokens.css:31` |
| `--zen-space-25` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 25px |  | `src/zen/common/styles/zen-tokens.css:32` |
| `--zen-space-26` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 26px |  | `src/zen/common/styles/zen-tokens.css:33` |
| `--zen-space-28` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 28px |  | `src/zen/common/styles/zen-tokens.css:34` |
| `--zen-space-3` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 3px |  | `src/zen/common/styles/zen-tokens.css:14` |
| `--zen-space-32` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 32px |  | `src/zen/common/styles/zen-tokens.css:35` |
| `--zen-space-36` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 36px |  | `src/zen/common/styles/zen-tokens.css:36` |
| `--zen-space-4` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 4px |  | `src/zen/common/styles/zen-tokens.css:15` |
| `--zen-space-40` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 40px |  | `src/zen/common/styles/zen-tokens.css:37` |
| `--zen-space-45` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 45px |  | `src/zen/common/styles/zen-tokens.css:38` |
| `--zen-space-48` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 48px |  | `src/zen/common/styles/zen-tokens.css:39` |
| `--zen-space-5` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 5px |  | `src/zen/common/styles/zen-tokens.css:16` |
| `--zen-space-5-5` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 5.5px |  | `src/zen/common/styles/zen-tokens.css:17` |
| `--zen-space-50` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 50px |  | `src/zen/common/styles/zen-tokens.css:40` |
| `--zen-space-6` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 6px |  | `src/zen/common/styles/zen-tokens.css:18` |
| `--zen-space-64` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 64px |  | `src/zen/common/styles/zen-tokens.css:41` |
| `--zen-space-7` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 7px |  | `src/zen/common/styles/zen-tokens.css:19` |
| `--zen-space-8` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 8px |  | `src/zen/common/styles/zen-tokens.css:20` |
| `--zen-space-9` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 9px |  | `src/zen/common/styles/zen-tokens.css:21` |
| `--zen-spaces-texture-wrapper-size` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 5rem |  | `src/zen/common/styles/zen-tokens.css:407` |
| `--zen-spaces-texture-wrapper-size-macos` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 6rem |  | `src/zen/common/styles/zen-tokens.css:408` |
| `--zen-split-column-gap` | spacing | #tabbrowser-tabbox | calc(var(--zen-element-separation) + 1px) |  | `src/zen/split-view/zen-split-view.css:100` |
| `--zen-split-row-gap` | spacing | #tabbrowser-tabbox | var(--zen-element-separation) |  | `src/zen/split-view/zen-split-view.css:99` |
| `--zen-swipe-add-space-container-width` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 100px |  | `src/zen/common/styles/zen-tokens.css:395` |
| `--zen-swipe-add-space-thickness` | spacing | .zen-swipe-add-space-progress-badge | 2.4px |  | `src/zen/common/styles/zen-single-components.css:867` |
| `--zen-swipe-add-space-thickness` | spacing | .zen-swipe-add-space-container[readytoadd] » & .zen-swipe-add-space-progress-badge | 15px |  | `src/zen/common/styles/zen-single-components.css:923` |
| `--zen-toast-padding` | spacing | #zen-toast-container » & .zen-toast | 6px |  | `src/zen/common/styles/zen-popup.css:323` |
| `--zen-toast-padding` | spacing | #zen-toast-container » & .zen-toast » @media (-moz-platform: macos) | 8px |  | `src/zen/common/styles/zen-popup.css:326` |
| `--zen-toolbar-button-inner-padding` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 6px |  | `src/zen/common/styles/zen-tokens.css:517` |
| `--zen-toolbox-padding` | spacing | .zen-library-space-body | var(--zen-min-toolbox-padding) |  | `src/zen/library/zen-library.css:1349` |
| `--zen-toolbox-padding` | spacing | :root:not([zen-sidebar-expanded="true"]) | 6px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:746` |
| `--zen-toolbox-padding` | spacing | #browser,zen-library | var(--zen-min-toolbox-padding) |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:91` |
| `--zen-urlbar-outline-offset` | spacing | :root (top level) | -1px |  | `src/zen/common/styles/schemes/dark.inc.css:6` |
| `--zen-urlbar-outline-offset` | spacing | :root (top level) | 0px |  | `src/zen/common/styles/schemes/light.inc.css:6` |
| `--zen-window-buttons-reversed-margin-start` | spacing | @media (-moz-platform: macos) » :root[zen-window-buttons-reversed="true"][zen-right-side="true"] .titlebar-buttonbox-container | max(calc(var(--zen-element-separation) - 3px), 4px) |  | `src/zen/common/styles/zen-browser-ui.css:350` |
| `--zen-workspace-indicator-gap` | spacing | .zen-current-workspace-indicator | calc(var(--toolbarbutton-padding-inner) - 1px) |  | `src/zen/spaces/zen-workspaces.css:179` |
| `--zen-workspace-indicator-height` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root | 44px |  | `src/zen/common/styles/zen-theme.css:230` |
| `--zen-workspace-indicator-height` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root » &:not([zen-sidebar-expanded='true']) | 38px |  | `src/zen/common/styles/zen-theme.css:233` |
| `--zen-workspace-indicator-height` | spacing | :host(:is(.anonymous-content-host, notification-message)),:root » &[zen-unsynced-window='true'] | 42px |  | `src/zen/common/styles/zen-theme.css:248` |
| `--arrowpanel-menuitem-border-radius` | radius | :root | 5px |  | `src/zen/common/styles/zen-popup.css:11` |
| `--arrowpanel-menuitem-border-radius` | radius | #zen-unified-site-data-panel | calc(10px * var(--zen-squircle-value)) |  | `src/zen/common/styles/zen-single-components.css:291` |
| `--border-radius-large` | radius | (patch) | calc(16px * var(--zen-squircle-value)) |  | `src/toolkit/themes/shared/design-system/dist/tokens-shared-css.patch:25 (patch line)` |
| `--border-radius-medium` | radius | (patch) | calc(8px * var(--zen-squircle-value)) |  | `src/toolkit/themes/shared/design-system/dist/tokens-shared-css.patch:24 (patch line)` |
| `--border-radius-medium` | radius | tab-group[split-view-group] » & .tab-group-container » & > .tabbrowser-tab | var(--tab-border-radius) |  | `src/zen/split-view/zen-split-group.inc.css:62` |
| `--border-radius-medium` | radius | Navigator Toolbox (Main Sidebar Container) Base Styles ========================================================================== */ #navigator-toolbox,.zen-library-space-body | 14px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:259` |
| `--border-radius-medium` | radius | #tabbrowser-tabs » & .tabbrowser-tab » & .tabbrowser-tab | 8px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:412` |
| `--border-radius-small` | radius | (patch) | calc(4px * var(--zen-squircle-value)) |  | `src/toolkit/themes/shared/design-system/dist/tokens-shared-css.patch:23 (patch line)` |
| `--border-radius-xsmall` | radius | (patch) | calc(2px * var(--zen-squircle-value)) |  | `src/toolkit/themes/shared/design-system/dist/tokens-shared-css.patch:22 (patch line)` |
| `--button-border-radius` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 8px |  | `src/zen/common/styles/zen-theme.css:116` |
| `--panel-border-radius` | radius | menupopup,panel » @media (-moz-platform: macos) | 10px |  | `src/zen/common/styles/zen-popup.css:44` |
| `--panel-border-radius` | radius | menupopup,panel » @media (-moz-platform: macos) » @media (-moz-mac-tahoe-theme) | 12px |  | `src/zen/common/styles/zen-popup.css:47` |
| `--tab-border-radius` | radius | .toolbarbutton-1:not(#tabs-newtab-button), .urlbar-page-action,.identity-box-button | 8px |  | `src/zen/common/styles/zen-single-components.css:187` |
| `--tab-border-radius` | radius | Navigator Toolbox (Main Sidebar Container) Base Styles ========================================================================== */ #navigator-toolbox,.zen-library-space-body | 8px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:260` |
| `--toolbarbutton-border-radius` | radius | :root[zen-single-toolbar="true"] » & #urlbar:not([breakout-extend]) | 6px |  | `src/zen/common/styles/zen-omnibox.css:15` |
| `--toolbarbutton-border-radius` | radius | .toolbarbutton-1:not(#tabs-newtab-button), .urlbar-page-action,.identity-box-button | var(--tab-border-radius) |  | `src/zen/common/styles/zen-single-components.css:188` |
| `--toolbarbutton-border-radius` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 6px |  | `src/zen/common/styles/zen-theme.css:215` |
| `--urlbar-icon-border-radius` | radius | .urlbar | 8px |  | `src/zen/common/styles/zen-omnibox.css:30` |
| `--urlbar-icon-border-radius` | radius | :root:not([zen-single-toolbar="true"]) | 6px |  | `src/zen/common/styles/zen-omnibox.css:352` |
| `--urlbar-inner-border-radius` | radius | .urlbar | 8px |  | `src/zen/common/styles/zen-omnibox.css:31` |
| `--zen-border-radius` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 7px |  | `src/zen/common/styles/zen-theme.css:13` |
| `--zen-border-radius-1` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 1px |  | `src/zen/common/styles/zen-tokens.css:80` |
| `--zen-border-radius-10` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 10px |  | `src/zen/common/styles/zen-tokens.css:86` |
| `--zen-border-radius-12` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 12px |  | `src/zen/common/styles/zen-tokens.css:87` |
| `--zen-border-radius-14` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 14px |  | `src/zen/common/styles/zen-tokens.css:88` |
| `--zen-border-radius-15` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 15px |  | `src/zen/common/styles/zen-tokens.css:89` |
| `--zen-border-radius-16` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 16px |  | `src/zen/common/styles/zen-tokens.css:90` |
| `--zen-border-radius-18` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 18px |  | `src/zen/common/styles/zen-tokens.css:91` |
| `--zen-border-radius-2` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 2px |  | `src/zen/common/styles/zen-tokens.css:81` |
| `--zen-border-radius-20` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 20px |  | `src/zen/common/styles/zen-tokens.css:92` |
| `--zen-border-radius-22` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 22px |  | `src/zen/common/styles/zen-tokens.css:93` |
| `--zen-border-radius-24` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 24px |  | `src/zen/common/styles/zen-tokens.css:94` |
| `--zen-border-radius-30` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 30px |  | `src/zen/common/styles/zen-tokens.css:95` |
| `--zen-border-radius-4` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 4px |  | `src/zen/common/styles/zen-tokens.css:82` |
| `--zen-border-radius-5` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 5px |  | `src/zen/common/styles/zen-tokens.css:83` |
| `--zen-border-radius-6` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 6px |  | `src/zen/common/styles/zen-tokens.css:84` |
| `--zen-border-radius-8` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 8px |  | `src/zen/common/styles/zen-tokens.css:85` |
| `--zen-border-radius-pill` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 999px |  | `src/zen/common/styles/zen-tokens.css:97` |
| `--zen-border-radius-round` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 50% |  | `src/zen/common/styles/zen-tokens.css:96` |
| `--zen-compact-mode-no-padding-radius-fix` | radius | &:not([zen-compact-animating]) » #navigator-toolbox » @media (-moz-platform: macos) | -2px |  | `src/zen/compact-mode/sidebar.inc.css:50` |
| `--zen-compact-mode-no-padding-radius-fix` | radius | &:not([zen-compact-animating]) » #navigator-toolbox » @media (-moz-mac-tahoe-theme) | -4px |  | `src/zen/compact-mode/sidebar.inc.css:54` |
| `--zen-compact-mode-no-padding-radius-fix` | radius | &:not([zen-compact-animating]) » #navigator-toolbox » :root[zen-no-padding='true'] & | 6px |  | `src/zen/compact-mode/sidebar.inc.css:60` |
| `--zen-folder-tabs-list-item-edge-radius` | radius | .folders-tabs-list-item-content | max(calc(var(--panel-border-radius) - 4px), 4px) |  | `src/zen/folders/zen-folders.css:322` |
| `--zen-library-radius` | radius | zen-library | 12px |  | `src/zen/library/zen-library.css:14` |
| `--zen-native-inner-radius` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | var( --zen-webview-border-radius, /* Inner radius calculation: * 1. If the native radius - the separation is less than 4px, use 4px. * 2. Otherwise, use the the calculated value (inner radius = outer radius - separation). */ max(5px, calc((var(--zen-border-radius) - var(--zen-element-separation) / 2) * var(--zen-squircle-value))) ) |  | `src/zen/common/styles/zen-theme.css:273` |
| `--zen-native-inner-radius` | radius | :is(.browserSidebarContainer.zen-glance-overlay, #zen-glance-detached) » :root[zen-no-padding="true"] & | 0px |  | `src/zen/glance/zen-glance.css:120` |
| `--zen-native-inner-radius` | radius | :root[zen-no-padding="true"] .browserSidebarContainer.zen-glance-background | 6px |  | `src/zen/glance/zen-glance.css:98` |
| `--zen-squircle-value` | radius | :root | 1 |  | `src/browser/themes/shared/preferences/zen-preferences.css:10` |
| `--zen-squircle-value` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 1.3 |  | `src/zen/common/styles/zen-theme.css:218` |
| `--zen-squircle-value` | radius | :host(:is(.anonymous-content-host, notification-message)),:root » @media (-moz-platform: windows) | 2.3 |  | `src/zen/common/styles/zen-theme.css:221` |
| `--zen-welcome-essential-border-radius` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 2rem |  | `src/zen/common/styles/zen-tokens.css:491` |
| `--zen-welcome-mock-browser-border-radius` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 2.4rem |  | `src/zen/common/styles/zen-tokens.css:490` |
| `--zen-welcome-mock-tab-border-radius` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 1.6rem |  | `src/zen/common/styles/zen-tokens.css:492` |
| `--zen-welcome-pages-border-radius` | radius | :host(:is(.anonymous-content-host, notification-message)),:root | 1.4rem |  | `src/zen/common/styles/zen-tokens.css:489` |
| `--zen-workspaces-actions-image-radius` | radius | .zen-current-workspace-indicator » .zen-workspaces-actions » & image | max(calc(var(--border-radius-medium) - 4px), 4px) |  | `src/zen/spaces/zen-workspaces.css:290` |
| `--panel-box-shadow` | shadow | (patch) | var(--zen-big-shadow) |  | `src/toolkit/themes/shared/design-system/dist/tokens-shared-css.patch:35 (patch line)` |
| `--panel-box-shadow` | shadow | menupopup,panel[type="arrow"]:not(#feature-callout) » @media (-moz-platform: macos) | none |  | `src/zen/common/styles/zen-panel-ui.css:82` |
| `--panel-box-shadow` | shadow | #zen-split-view-actions | none |  | `src/zen/split-view/zen-split-view.css:182` |
| `--panel-box-shadow-margin` | shadow | (patch) | 8px |  | `src/toolkit/themes/shared/design-system/dist/tokens-shared-css.patch:36 (patch line)` |
| `--panel-box-shadow-margin` | shadow | menupopup,panel[type="arrow"]:not(#feature-callout) » @media (-moz-windows-mica-popups) | 0px |  | `src/zen/common/styles/zen-panel-ui.css:41` |
| `--panel-box-shadow-margin` | shadow | menupopup,panel[type="arrow"]:not(#feature-callout) » @media (-moz-platform: macos) | 0px |  | `src/zen/common/styles/zen-panel-ui.css:73` |
| `--panel-box-shadow-margin` | shadow | menupopup,panel | 8px |  | `src/zen/common/styles/zen-popup.css:40` |
| `--panel-shadow` | shadow | #zen-split-view-actions | none |  | `src/zen/split-view/zen-split-view.css:181` |
| `--panel-shadow-margin` | shadow | (patch) | 0 |  | `src/browser/themes/shared/tabbrowser/ctrlTab-css.patch:9 (patch line)` |
| `--panel-shadow-margin` | shadow | #zen-split-view-actions | 0 |  | `src/zen/split-view/zen-split-view.css:183` |
| `--tab-box-shadow-selected` | shadow | zen-workspace | 0 0.8px 1.5px 0px light-dark(rgba(0, 0, 0, 0.15), rgba(0, 0, 0, 0.05)) |  | `src/zen/spaces/zen-workspaces.css:402` |
| `--tab-box-shadow-selected` | shadow | tab-group[split-view-group] » & .tab-group-container » & > .tabbrowser-tab | none |  | `src/zen/split-view/zen-split-group.inc.css:61` |
| `--zen-big-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | rgba(0, 0, 0, 0.24) 0px 3px 8px |  | `src/zen/common/styles/zen-tokens.css:508` |
| `--zen-boosts-font-wrapper-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 0 6px rgba(0, 0, 0, .1) |  | `src/zen/common/styles/zen-tokens.css:185` |
| `--zen-boosts-magic-theme-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 2px 4px #00000010 |  | `src/zen/common/styles/zen-tokens.css:184` |
| `--zen-boosts-share-pane-shadow` | shadow | .zbs-pane | 0 0 8px var(--zen-boosts-share-pane-shadow-color) |  | `src/zen/boosts/zen-boosts-share.css:315` |
| `--zen-box-shadow-glow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 0 6px 2px rgba(0, 0, 0, 0.1) |  | `src/zen/common/styles/zen-tokens.css:144` |
| `--zen-box-shadow-glow-small` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 0 6px 1px rgba(0, 0, 0, 0.1) |  | `src/zen/common/styles/zen-tokens.css:143` |
| `--zen-box-shadow-hairline` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 0 1px 1px rgba(0, 0, 0, 0.1) |  | `src/zen/common/styles/zen-tokens.css:141` |
| `--zen-box-shadow-ring` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 0 0 2px rgba(0, 0, 0, 0.1) |  | `src/zen/common/styles/zen-tokens.css:142` |
| `--zen-browser-toolbar-capture-thumb-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 1.5px 4px rgba(0, 0, 0, 0.25) |  | `src/zen/common/styles/zen-tokens.css:222` |
| `--zen-compact-mode-styles-shadow` | shadow | .zen-compact-mode-styles-browser-wrapper | 0 0 2px 2px rgba(0, 0, 0, 0.1) |  | `src/browser/themes/shared/preferences/zen-preferences.css:101` |
| `--zen-compact-mode-styles-shadow` | shadow | .zen-compact-mode-styles-browser-wrapper » @media not (prefers-color-scheme: dark) | 0 0 0.5px 0.5px rgba(0, 0, 0, 0.1) |  | `src/browser/themes/shared/preferences/zen-preferences.css:104` |
| `--zen-dialog-box-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 7px 8px rgba(0, 0, 0, 0.1) |  | `src/zen/common/styles/zen-tokens.css:352` |
| `--zen-glance-button-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 0 12px 1px rgba(0, 0, 0, 0.07) |  | `src/zen/common/styles/zen-tokens.css:266` |
| `--zen-library-input-invalid-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | inset 0 0 0 1px color-mix(in srgb, #f04b4b 65%, transparent) |  | `src/zen/common/styles/zen-tokens.css:302` |
| `--zen-library-media-opt-in-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 18px 50px rgba(0, 0, 0, 0.45), 0 0 0 1px light-dark(rgba(0, 0, 0, 0.06), rgba(255, 255, 255, 0.06)) |  | `src/zen/common/styles/zen-tokens.css:301` |
| `--zen-library-media-preview-panel-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 24px 60px rgba(0, 0, 0, 0.45) |  | `src/zen/common/styles/zen-tokens.css:305` |
| `--zen-library-media-thumb-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 2px 10px rgba(0, 0, 0, 0.25) |  | `src/zen/common/styles/zen-tokens.css:300` |
| `--zen-library-side-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 9px 0 17px rgba(0, 0, 0, 0.04) |  | `src/zen/common/styles/zen-tokens.css:297` |
| `--zen-library-side-shadow-right-side` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | -9px 0 17px rgba(0, 0, 0, 0.04) |  | `src/zen/common/styles/zen-tokens.css:298` |
| `--zen-library-space-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 0 10px rgba(0, 0, 0, 0.1) |  | `src/zen/common/styles/zen-tokens.css:303` |
| `--zen-library-space-shadow-dragging` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 8px 16px rgba(0, 0, 0, 0.3) |  | `src/zen/common/styles/zen-tokens.css:304` |
| `--zen-library-tab-toggle-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 1px 4px rgba(0, 0, 0, 0.25) |  | `src/zen/common/styles/zen-tokens.css:299` |
| `--zen-settings-drop-after-shadow` | shadow | :root | inset 0 -2px 0 AccentColor |  | `src/zen/settings/zen-settings-window.css:44` |
| `--zen-settings-drop-before-shadow` | shadow | :root | inset 0 2px 0 AccentColor |  | `src/zen/settings/zen-settings-window.css:43` |
| `--zen-share-badge-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 2px 10px rgba(0, 0, 0, 0.07) |  | `src/zen/common/styles/zen-tokens.css:384` |
| `--zen-share-card-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 1px 3px rgba(0, 0, 0, 0.07), 0 14px 40px -10px rgba(0, 0, 0, 0.28) |  | `src/zen/common/styles/zen-tokens.css:383` |
| `--zen-sidebar-notification-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 0 6px light-dark(rgba(0, 0, 0, 0.1), rgba(0, 0, 0, 0.3)) |  | `src/zen/common/styles/zen-tokens.css:509` |
| `--zen-site-data-header-button-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 2px 4px rgba(0, 0, 0, 0.1), inset 0 1px 0 light-dark(transparent, rgba(255, 255, 255, 0.15)) |  | `src/zen/common/styles/zen-tokens.css:403` |
| `--zen-split-active-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 0 8px 2px light-dark(transparent, rgba(255, 255, 255, 0.2)) |  | `src/zen/common/styles/zen-tokens.css:510` |
| `--zen-split-view-header-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 0 5px 1px rgba(0, 0, 0, 0.1) |  | `src/zen/common/styles/zen-tokens.css:430` |
| `--zen-swipe-add-space-badge-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 1px 8px #0003 |  | `src/zen/common/styles/zen-tokens.css:404` |
| `--zen-toast-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | light-dark(rgba(0, 0, 0, 0.1), rgba(0, 0, 0, 0.4)) 0 0 22px 2px |  | `src/zen/common/styles/zen-tokens.css:358` |
| `--zen-urlbar-floating-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 30px 140px -15px light-dark(rgba(0, 0, 0, 0.8), rgba(0, 0, 0, 0.6)) |  | `src/zen/common/styles/zen-tokens.css:447` |
| `--zen-urlbar-shortcut-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 0 0 1px rgba(0, 0, 0, 0.1) |  | `src/zen/common/styles/zen-tokens.css:448` |
| `--zen-welcome-mock-browser-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 8px 40px rgba(0, 0, 0, 0.12) |  | `src/zen/common/styles/zen-tokens.css:476` |
| `--zen-welcome-pages-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 3px 8px rgba(0, 0, 0, 0.05) |  | `src/zen/common/styles/zen-tokens.css:473` |
| `--zen-welcome-sidebar-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 4px 0 24px rgba(0, 0, 0, 0.05) |  | `src/zen/common/styles/zen-tokens.css:474` |
| `--zen-welcome-surface-shadow` | shadow | :host(:is(.anonymous-content-host, notification-message)),:root | 0 2px 10px rgba(0, 0, 0, 0.05) |  | `src/zen/common/styles/zen-tokens.css:475` |
| `--zen-workspace-scroll-to-tab-shadow` | shadow | .zen-workspace-scroll-to-tab | var(--tab-box-shadow-selected), 0 0 10px rgba(0, 0, 0, 0.1) |  | `src/zen/spaces/zen-workspaces.css:342` |
| `--inactive-titlebar-opacity` | opacity | #navigator-toolbox | 0.8 |  | `src/zen/common/styles/zen-browser-ui.css:15` |
| `--zen-grain-alpha` | opacity | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper | 0.7 |  | `src/zen/common/styles/zen-browser-ui.css:41` |
| `--zen-grain-alpha` | opacity | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture="none"] | 0 |  | `src/zen/common/styles/zen-browser-ui.css:50` |
| `--zen-grain-alpha` | opacity | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture="sand"] | 0.3 |  | `src/zen/common/styles/zen-browser-ui.css:56` |
| `--zen-grain-alpha` | opacity | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture="denim"] | 0.85 |  | `src/zen/common/styles/zen-browser-ui.css:62` |
| `--zen-grain-alpha` | opacity | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture="tweed"] | 0.85 |  | `src/zen/common/styles/zen-browser-ui.css:73` |
| `--zen-grain-alpha-old` | opacity | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture-old="tweed"] | 0.85 |  | `src/zen/common/styles/zen-browser-ui.css:102` |
| `--zen-grain-alpha-old` | opacity | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper | 0.7 |  | `src/zen/common/styles/zen-browser-ui.css:45` |
| `--zen-grain-alpha-old` | opacity | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture-old="none"] | 0 |  | `src/zen/common/styles/zen-browser-ui.css:79` |
| `--zen-grain-alpha-old` | opacity | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture-old="sand"] | 0.3 |  | `src/zen/common/styles/zen-browser-ui.css:85` |
| `--zen-grain-alpha-old` | opacity | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture-old="denim"] | 0.85 |  | `src/zen/common/styles/zen-browser-ui.css:91` |
| `--zen-opacity-10` | opacity | :host(:is(.anonymous-content-host, notification-message)),:root | 0.1 |  | `src/zen/common/styles/zen-tokens.css:117` |
| `--zen-opacity-15` | opacity | :host(:is(.anonymous-content-host, notification-message)),:root | 0.15 |  | `src/zen/common/styles/zen-tokens.css:118` |
| `--zen-opacity-20` | opacity | :host(:is(.anonymous-content-host, notification-message)),:root | 0.2 |  | `src/zen/common/styles/zen-tokens.css:119` |
| `--zen-opacity-30` | opacity | :host(:is(.anonymous-content-host, notification-message)),:root | 0.3 |  | `src/zen/common/styles/zen-tokens.css:120` |
| `--zen-opacity-35` | opacity | :host(:is(.anonymous-content-host, notification-message)),:root | 0.35 |  | `src/zen/common/styles/zen-tokens.css:121` |
| `--zen-opacity-40` | opacity | :host(:is(.anonymous-content-host, notification-message)),:root | 0.4 |  | `src/zen/common/styles/zen-tokens.css:122` |
| `--zen-opacity-45` | opacity | :host(:is(.anonymous-content-host, notification-message)),:root | 0.45 |  | `src/zen/common/styles/zen-tokens.css:123` |
| `--zen-opacity-50` | opacity | :host(:is(.anonymous-content-host, notification-message)),:root | 0.5 |  | `src/zen/common/styles/zen-tokens.css:124` |
| `--zen-opacity-60` | opacity | :host(:is(.anonymous-content-host, notification-message)),:root | 0.6 |  | `src/zen/common/styles/zen-tokens.css:125` |
| `--zen-opacity-70` | opacity | :host(:is(.anonymous-content-host, notification-message)),:root | 0.7 |  | `src/zen/common/styles/zen-tokens.css:126` |
| `--zen-opacity-75` | opacity | :host(:is(.anonymous-content-host, notification-message)),:root | 0.75 |  | `src/zen/common/styles/zen-tokens.css:127` |
| `--zen-opacity-80` | opacity | :host(:is(.anonymous-content-host, notification-message)),:root | 0.8 |  | `src/zen/common/styles/zen-tokens.css:128` |
| `--zen-opacity-85` | opacity | :host(:is(.anonymous-content-host, notification-message)),:root | 0.85 |  | `src/zen/common/styles/zen-tokens.css:129` |
| `--zen-opacity-90` | opacity | :host(:is(.anonymous-content-host, notification-message)),:root | 0.9 |  | `src/zen/common/styles/zen-tokens.css:130` |
| `--button-font-weight` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 500 |  | `src/zen/common/styles/zen-theme.css:114` |
| `--zen-big-accent-button-font-size` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 1.2rem |  | `src/zen/common/styles/zen-tokens.css:246` |
| `--zen-boosts-font-select-width` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 120px |  | `src/zen/common/styles/zen-tokens.css:195` |
| `--zen-branding-title-font-size` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 6rem |  | `src/zen/common/styles/zen-tokens.css:206` |
| `--zen-font-size-10` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 10px |  | `src/zen/common/styles/zen-tokens.css:101` |
| `--zen-font-size-10pt` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 10pt |  | `src/zen/common/styles/zen-tokens.css:109` |
| `--zen-font-size-11` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 11px |  | `src/zen/common/styles/zen-tokens.css:102` |
| `--zen-font-size-11pt` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 11pt |  | `src/zen/common/styles/zen-tokens.css:110` |
| `--zen-font-size-12` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 12px |  | `src/zen/common/styles/zen-tokens.css:103` |
| `--zen-font-size-13` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 13px |  | `src/zen/common/styles/zen-tokens.css:104` |
| `--zen-font-size-14` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 14px |  | `src/zen/common/styles/zen-tokens.css:105` |
| `--zen-font-size-15` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 15px |  | `src/zen/common/styles/zen-tokens.css:106` |
| `--zen-font-size-16` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 16px |  | `src/zen/common/styles/zen-tokens.css:107` |
| `--zen-font-size-20pt` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 20pt |  | `src/zen/common/styles/zen-tokens.css:111` |
| `--zen-font-size-8` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 8px |  | `src/zen/common/styles/zen-tokens.css:100` |
| `--zen-font-size-8pt` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 8pt |  | `src/zen/common/styles/zen-tokens.css:108` |
| `--zen-font-weight-medium` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 500 |  | `src/zen/common/styles/zen-tokens.css:114` |
| `--zen-settings-font-size-body` | font | :root | 1.077rem |  | `src/zen/settings/zen-settings-window.css:10` |
| `--zen-settings-font-size-body` | font | :root » @media (-moz-platform: linux) | 1rem |  | `src/zen/settings/zen-settings-window.css:145` |
| `--zen-settings-font-size-heading` | font | :root » @media (-moz-platform: linux) | 1.077rem |  | `src/zen/settings/zen-settings-window.css:144` |
| `--zen-settings-font-size-heading` | font | :root | 1.154rem |  | `src/zen/settings/zen-settings-window.css:9` |
| `--zen-settings-font-size-small` | font | :root | 1rem |  | `src/zen/settings/zen-settings-window.css:11` |
| `--zen-settings-font-size-small` | font | :root » @media (-moz-platform: linux) | 0.923rem |  | `src/zen/settings/zen-settings-window.css:146` |
| `--zen-settings-font-size-tiny` | font | :root | 0.615rem |  | `src/zen/settings/zen-settings-window.css:13` |
| `--zen-settings-font-size-title` | font | :root » @media (-moz-platform: linux) | 1.154rem |  | `src/zen/settings/zen-settings-window.css:143` |
| `--zen-settings-font-size-title` | font | :root | 1.231rem |  | `src/zen/settings/zen-settings-window.css:8` |
| `--zen-settings-win-font-size-heading` | font | :root | 1.25rem |  | `src/zen/settings/zen-settings-window.css:108` |
| `--zen-settings-win-font-size-title` | font | :root | 2.15rem |  | `src/zen/settings/zen-settings-window.css:107` |
| `--zen-tabs-macos-font-size` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 1.25rem |  | `src/zen/common/styles/zen-tokens.css:437` |
| `--zen-welcome-back-font-size` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 1.1rem |  | `src/zen/common/styles/zen-tokens.css:496` |
| `--zen-welcome-description-font-size` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 1.25rem |  | `src/zen/common/styles/zen-tokens.css:498` |
| `--zen-welcome-heading-font-size` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 3rem |  | `src/zen/common/styles/zen-tokens.css:497` |
| `--zen-welcome-import-profile-font-size` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 1.05rem |  | `src/zen/common/styles/zen-tokens.css:499` |
| `--zen-welcome-option-font-size` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 1.3rem |  | `src/zen/common/styles/zen-tokens.css:500` |
| `--zen-welcome-title-font-size` | font | :host(:is(.anonymous-content-host, notification-message)),:root | 5.2rem |  | `src/zen/common/styles/zen-tokens.css:495` |
| `--panel-animation-origin-x` | motion | #zen-folder-tabs-popup | 0% |  | `src/zen/folders/zen-folders.css:211` |
| `--panel-animation-origin-x` | motion | #zen-folder-tabs-popup » :root[zen-right-side="true"] & | 100% |  | `src/zen/folders/zen-folders.css:215` |
| `--panel-animation-origin-x` | motion | #zen-integrations-panel » :root[zen-right-side="true"] & | 100% |  | `src/zen/integrations/zen-integrations.css:25` |
| `--panel-animation-origin-x` | motion | #zen-integrations-panel | 0% |  | `src/zen/integrations/zen-integrations.css:7` |
| `--panel-animation-origin-y` | motion | #zen-folder-tabs-popup | 50% |  | `src/zen/folders/zen-folders.css:212` |
| `--panel-animation-origin-y` | motion | #zen-integrations-panel » &[placement="pinned"] | 50% |  | `src/zen/integrations/zen-integrations.css:11` |
| `--panel-animation-origin-y` | motion | #zen-integrations-panel | 0% |  | `src/zen/integrations/zen-integrations.css:8` |
| `--panel-motion-duration-enter` | motion | :is(panel, menupopup)[nonnative] | 60ms |  | `src/zen/common/styles/zen-panel-ui.css:8` |
| `--panel-motion-duration-exit` | motion | :is(panel, menupopup)[nonnative] | 50ms |  | `src/zen/common/styles/zen-panel-ui.css:9` |
| `--panel-motion-duration-fade` | motion | :is(panel, menupopup)[nonnative] | 50ms |  | `src/zen/common/styles/zen-panel-ui.css:10` |
| `--panel-motion-scale` | motion | :is(panel, menupopup)[nonnative] | 0.6 |  | `src/zen/common/styles/zen-panel-ui.css:11` |
| `--spring-easing` | motion | .zbs-pane | linear( 0, 0.0018, 0.0069 1.15%, 0.026 2.3%, 0.0637, 0.1135 5.18%, 0.2229 7.78%, 0.5977 15.84%, 0.7014, 0.7904, 0.8641, 0.9228, 0.9676 28.8%, 1.0032 31.68%, 1.0225, 1.0352 36.29%, 1.0431 38.88%, 1.046 42.05%, 1.0448 44.35%, 1.0407 47.23%, |  | `src/zen/boosts/zen-boosts-share.css:283` |
| `--zen-hidden-toolbar-transition` | motion | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-hidden-toolbar-transition-duration) ease-in-out |  | `src/zen/common/styles/zen-theme.css:202` |
| `--zen-hidden-toolbar-transition-duration` | motion | :host(:is(.anonymous-content-host, notification-message)),:root | 0.15s |  | `src/zen/common/styles/zen-theme.css:201` |
| `--zen-library-entry-easing` | motion | #zen-sidebar-foot-buttons,#TabsToolbar-customization-target | linear(0, 0.34 12%, 0.7 24%, 0.93 38%, 1.03 55%, 1) |  | `src/zen/common/styles/zen-library-widget.css:12` |
| `--zen-library-open-duration` | motion | #zen-sidebar-foot-buttons,#TabsToolbar-customization-target | 0.3s |  | `src/zen/common/styles/zen-library-widget.css:10` |
| `--zen-library-open-easing` | motion | #zen-sidebar-foot-buttons,#TabsToolbar-customization-target | cubic-bezier(0.22, 1, 0.36, 1) |  | `src/zen/common/styles/zen-library-widget.css:11` |
| `--zen-media-notes-animation` | motion | .zen-media-card » & .zen-media-notes | zen-note-sprite |  | `src/zen/media/zen-media-controls.css:235` |
| `--zen-media-notes-animation` | motion | #tabbrowser-tabs » & .tabbrowser-tab » & .tabbrowser-tab » &[soundplaying]:not([muted]) .zen-media-notes | zen-note-sprite |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:453` |
| `--zen-media-stack-easing` | motion | #zen-media-controls-toolbar | cubic-bezier(0.25, 1, 0.5, 1) |  | `src/zen/media/zen-media-controls.css:12` |
| `--zen-tabbox-element-indent-transition` | motion | :host(:is(.anonymous-content-host, notification-message)),:root | margin-inline-start 0.1s ease-in-out |  | `src/zen/common/styles/zen-theme.css:200` |
| `--browser-area-z-index-toolbox` | other | :host(:is(.anonymous-content-host, notification-message)),:root | 2 |  | `src/zen/common/styles/zen-theme.css:208` |
| `--button-spacing` | other | #zen-media-controls-toolbar | 2px |  | `src/zen/media/zen-media-controls.css:9` |
| `--fp-enabled` | other | #PanelUI-fxa .panel-header > h1 > span::before | 1 |  | `src/browser/themes/shared/zen-icons/icons.css:913` |
| `--fp-enabled` | other | #PanelUI-bookmarks .panel-header > h1 > span::before | 1 |  | `src/browser/themes/shared/zen-icons/icons.css:922` |
| `--fp-enabled` | other | #PanelUI-history .panel-header > h1 > span::before | 1 |  | `src/browser/themes/shared/zen-icons/icons.css:927` |
| `--fp-enabled` | other | #PanelUI-helpView .panel-header > h1 > span::before | 1 |  | `src/browser/themes/shared/zen-icons/icons.css:932` |
| `--fp-enabled` | other | #appMenu-libraryView .panel-header > h1 > span::before | 1 |  | `src/browser/themes/shared/zen-icons/icons.css:937` |
| `--fp-enabled` | other | #unified-extensions-panel .panel-header > h1 > span::before | 1 |  | `src/browser/themes/shared/zen-icons/icons.css:942` |
| `--header-image` | other | #PanelUI-fxa .panel-header > h1 > span::before | var(--avatar-image-url) |  | `src/browser/themes/shared/zen-icons/icons.css:912` |
| `--header-image` | other | #PanelUI-bookmarks .panel-header > h1 > span::before | url("bookmark-star-on-tray.svg") |  | `src/browser/themes/shared/zen-icons/icons.css:921` |
| `--header-image` | other | #PanelUI-history .panel-header > h1 > span::before | url("history.svg") |  | `src/browser/themes/shared/zen-icons/icons.css:926` |
| `--header-image` | other | #PanelUI-helpView .panel-header > h1 > span::before | url("help.svg") |  | `src/browser/themes/shared/zen-icons/icons.css:931` |
| `--header-image` | other | #appMenu-libraryView .panel-header > h1 > span::before | url("library.svg") |  | `src/browser/themes/shared/zen-icons/icons.css:936` |
| `--header-image` | other | #unified-extensions-panel .panel-header > h1 > span::before | url("extension.svg") |  | `src/browser/themes/shared/zen-icons/icons.css:941` |
| `--in-content-primary-button-border-active` | other | :host(:is(.anonymous-content-host, notification-message)),:root | var(--zen-colors-border) |  | `src/zen/common/styles/zen-theme.css:85` |
| `--in-content-primary-button-border-hover` | other | :host(:is(.anonymous-content-host, notification-message)),:root | transparent |  | `src/zen/common/styles/zen-theme.css:84` |
| `--mod-button-c1` | other | #zenBoostWindow | #ebebed | #262626 | `src/zen/boosts/zen-boosts.css:17` |
| `--mod-button-c1` | other | .mod-button[mode="orange"] | #ffbb5d | #c37a3f | `src/zen/boosts/zen-boosts.css:643` |
| `--mod-button-c1` | other | .mod-button[mode="orange-red"] | #ff8758 | #bd6048 | `src/zen/boosts/zen-boosts.css:648` |
| `--mod-button-c1` | other | .mod-button[mode="red"] | #ff595f | #b94a50 | `src/zen/boosts/zen-boosts.css:653` |
| `--mod-button-c1` | other | .mod-button[mode="blue"] | #6650fc | #5d56ca | `src/zen/boosts/zen-boosts.css:658` |
| `--mod-button-c2` | other | #zenBoostWindow | #ebebed | #262626 | `src/zen/boosts/zen-boosts.css:18` |
| `--mod-button-c2` | other | .mod-button[mode="orange"] | #ffa01d | #9f5a2a | `src/zen/boosts/zen-boosts.css:644` |
| `--mod-button-c2` | other | .mod-button[mode="orange-red"] | #ff5b1b | #9b422b | `src/zen/boosts/zen-boosts.css:649` |
| `--mod-button-c2` | other | .mod-button[mode="red"] | #ff121b | #95272e | `src/zen/boosts/zen-boosts.css:654` |
| `--mod-button-c2` | other | .mod-button[mode="blue"] | #4125ff | #453aa9 | `src/zen/boosts/zen-boosts.css:659` |
| `--panel-separator-zap-gradient` | other | :host(:is(.anonymous-content-host, notification-message)),:root | none |  | `src/zen/common/styles/zen-theme.css:65` |
| `--progress` | other | .zen-swipe-add-space-progress-badge | var(--toolbox-textcolor) |  | `src/zen/common/styles/zen-single-components.css:871` |
| `--related-elements-value` | other | #select-related | 100% |  | `src/zen/boosts/zen-selector.css:112` |
| `--tabstrip-inner-border` | other | :host(:is(.anonymous-content-host, notification-message)),:root | transparent |  | `src/zen/common/styles/zen-theme.css:150` |
| `--thickness` | other | .zen-library-download-progress | 3px |  | `src/zen/common/styles/zen-library-widget.css:197` |
| `--urlbar-input-container-border` | other | .urlbar | none |  | `src/zen/common/styles/zen-omnibox.css:25` |
| `--urlbarview-row-gutter` | other | .urlbarView-row | 0px |  | `src/zen/common/styles/zen-omnibox.css:643` |
| `--zen-active-tab-scale` | other | :host(:is(.anonymous-content-host, notification-message)),:root | 0.98 |  | `src/zen/common/styles/zen-theme.css:256` |
| `--zen-active-tab-scale` | other | :host(:is(.anonymous-content-host, notification-message)),:root » @media (-moz-platform: macos) | 0.985 |  | `src/zen/common/styles/zen-theme.css:258` |
| `--zen-active-tab-scale` | other | tab-group[split-view-group] » & .tab-group-container » & > .tabbrowser-tab | 1 |  | `src/zen/split-view/zen-split-group.inc.css:63` |
| `--zen-appcontent-border` | other | :host(:is(.anonymous-content-host, notification-message)),:root | 1px solid var(--zen-colors-border) |  | `src/zen/common/styles/zen-theme.css:213` |
| `--zen-boosts-share-ink` | other | .zbs-dialog | #030340 | #e6e6f0 | `src/zen/boosts/zen-boosts-share.css:37` |
| `--zen-browser-toolbar-capture-hue-position` | other | .zen-browser-toolbar-capture-hue-box | 0 |  | `src/zen/browser-toolbar/zen-browser-toolbar.css:300` |
| `--zen-browser-toolbar-capture-swatch-outline` | other | :host(:is(.anonymous-content-host, notification-message)),:root | 2px solid transparent |  | `src/zen/common/styles/zen-tokens.css:219` |
| `--zen-compact-float` | other | &:not([zen-compact-animating]) » #navigator-toolbox | var(--zen-element-separation) |  | `src/zen/compact-mode/sidebar.inc.css:46` |
| `--zen-compact-float` | other | &:not([zen-compact-animating]) » #navigator-toolbox » :root[zen-no-padding='true'] & | 10px |  | `src/zen/compact-mode/sidebar.inc.css:58` |
| `--zen-compact-hidden-distance` | other | &:not([zen-compact-animating]) » #navigator-toolbox | calc( 100% - var(--zen-compact-float) - 1px ) |  | `src/zen/compact-mode/sidebar.inc.css:63` |
| `--zen-compact-hidden-translate` | other | &:not([zen-compact-animating]) » #navigator-toolbox | calc(-1 * var(--zen-compact-hidden-distance)) |  | `src/zen/compact-mode/sidebar.inc.css:66` |
| `--zen-compact-hidden-translate` | other | &:not([zen-compact-animating]) » #navigator-toolbox » &[zen-right-side='true'] | var(--zen-compact-hidden-distance) |  | `src/zen/compact-mode/sidebar.inc.css:68` |
| `--zen-compact-top-toolbar-hidden-fix` | other | &:not([zen-compact-animating]) » #navigator-toolbox » :root[zen-no-padding='true'] & | var(--zen-compact-float) |  | `src/zen/compact-mode/sidebar.inc.css:59` |
| `--zen-essential-tab-icon` | other | (JS, inline style) | set at runtime (JS) |  | `src/zen/tabs/ZenPinnedTabManager.mjs:115` |
| `--zen-gradient-base-angle` | other | .zen-browser-generic-background,.zen-library-space | calc(90deg + var(--zen-gradient-slope)) |  | `src/zen/common/styles/zen-browser-ui.css:123` |
| `--zen-gradient-base-span` | other | .zen-browser-generic-background,.zen-library-space | calc(var(--zen-gradient-dx) * var(--zen-gradient-cos) + var(--zen-gradient-dy) * var(--zen-gradient-sin)) |  | `src/zen/common/styles/zen-browser-ui.css:129` |
| `--zen-gradient-base-start` | other | .zen-browser-generic-background,.zen-library-space | calc(var(--zen-gradient-x0) * var(--zen-gradient-cos) + var(--zen-gradient-y0) * var(--zen-gradient-sin)) |  | `src/zen/common/styles/zen-browser-ui.css:128` |
| `--zen-gradient-cos` | other | .zen-browser-generic-background,.zen-library-space | cos(var(--zen-gradient-slope)) |  | `src/zen/common/styles/zen-browser-ui.css:125` |
| `--zen-gradient-dx` | other | .zen-browser-generic-background,.zen-library-space | min( var(--zen-gradient-width), var(--zen-gradient-width) / (var(--zen-gradient-tan) * var(--zen-gradient-tilt)) ) |  | `src/zen/common/styles/zen-browser-ui.css:114` |
| `--zen-gradient-dy` | other | .zen-browser-generic-background,.zen-library-space | min( var(--zen-gradient-height), var(--zen-gradient-height) * var(--zen-gradient-tan) * var(--zen-gradient-tilt) ) |  | `src/zen/common/styles/zen-browser-ui.css:118` |
| `--zen-gradient-phi` | other | .zen-browser-generic-background,.zen-library-space | atan2(var(--zen-gradient-height), var(--zen-gradient-width)) |  | `src/zen/common/styles/zen-browser-ui.css:112` |
| `--zen-gradient-sin` | other | .zen-browser-generic-background,.zen-library-space | sin(var(--zen-gradient-slope)) |  | `src/zen/common/styles/zen-browser-ui.css:124` |
| `--zen-gradient-slope` | other | .zen-browser-generic-background,.zen-library-space | atan2(var(--zen-gradient-dy), var(--zen-gradient-dx)) |  | `src/zen/common/styles/zen-browser-ui.css:122` |
| `--zen-gradient-tan` | other | .zen-browser-generic-background,.zen-library-space | tan(var(--zen-gradient-phi)) |  | `src/zen/common/styles/zen-browser-ui.css:113` |
| `--zen-gradient-tilt` | other | .zen-browser-generic-background,.zen-library-space | 1 |  | `src/zen/common/styles/zen-browser-ui.css:111` |
| `--zen-gradient-x0` | other | .zen-browser-generic-background,.zen-library-space | calc((var(--zen-gradient-width) - var(--zen-gradient-dx)) / 2) |  | `src/zen/common/styles/zen-browser-ui.css:126` |
| `--zen-gradient-y0` | other | .zen-browser-generic-background,.zen-library-space | calc((var(--zen-gradient-height) - var(--zen-gradient-dy)) / 2) |  | `src/zen/common/styles/zen-browser-ui.css:127` |
| `--zen-grain-rendering` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper | pixelated |  | `src/zen/common/styles/zen-browser-ui.css:42` |
| `--zen-grain-rendering` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture="denim"] | auto |  | `src/zen/common/styles/zen-browser-ui.css:63` |
| `--zen-grain-rendering` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture="tweed"] | auto |  | `src/zen/common/styles/zen-browser-ui.css:74` |
| `--zen-grain-rendering-old` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture-old="tweed"] | auto |  | `src/zen/common/styles/zen-browser-ui.css:103` |
| `--zen-grain-rendering-old` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper | pixelated |  | `src/zen/common/styles/zen-browser-ui.css:46` |
| `--zen-grain-rendering-old` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture-old="denim"] | auto |  | `src/zen/common/styles/zen-browser-ui.css:92` |
| `--zen-grain-texture` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper | url(chrome://browser/content/zen-images/grain-bg.png) |  | `src/zen/common/styles/zen-browser-ui.css:39` |
| `--zen-grain-texture` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture="none"] | none |  | `src/zen/common/styles/zen-browser-ui.css:49` |
| `--zen-grain-texture` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture="sand"] | url(chrome://browser/content/zen-images/sand-bg.png) |  | `src/zen/common/styles/zen-browser-ui.css:54` |
| `--zen-grain-texture` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture="denim"] | url(chrome://browser/content/zen-images/denim-bg.png) |  | `src/zen/common/styles/zen-browser-ui.css:60` |
| `--zen-grain-texture` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture="tweed"] | image-set( url(chrome://browser/content/zen-images/tweed-bg-1x.png) 1x, url(chrome://browser/content/zen-images/tweed-bg-1.5x.png) 1.5x, url(chrome://browser/content/zen-images/tweed-bg.png) 2x ) |  | `src/zen/common/styles/zen-browser-ui.css:67` |
| `--zen-grain-texture-old` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper | url(chrome://browser/content/zen-images/grain-bg.png) |  | `src/zen/common/styles/zen-browser-ui.css:43` |
| `--zen-grain-texture-old` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture-old="none"] | none |  | `src/zen/common/styles/zen-browser-ui.css:78` |
| `--zen-grain-texture-old` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture-old="sand"] | url(chrome://browser/content/zen-images/sand-bg.png) |  | `src/zen/common/styles/zen-browser-ui.css:83` |
| `--zen-grain-texture-old` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture-old="denim"] | url(chrome://browser/content/zen-images/denim-bg.png) |  | `src/zen/common/styles/zen-browser-ui.css:89` |
| `--zen-grain-texture-old` | other | .zen-browser-generic-background,#PanelUI-zen-gradient-generator-texture-wrapper » &[zen-grain-texture-old="tweed"] | image-set( url(chrome://browser/content/zen-images/tweed-bg-1x.png) 1x, url(chrome://browser/content/zen-images/tweed-bg-1.5x.png) 1.5x, url(chrome://browser/content/zen-images/tweed-bg.png) 2x ) |  | `src/zen/common/styles/zen-browser-ui.css:96` |
| `--zen-inline-urlbar-left` | other | (JS, inline style) | set at runtime (JS) |  | `src/zen/browser-toolbar/ZenBrowserToolbar.sys.mjs:620` |
| `--zen-inline-urlbar-top` | other | (JS, inline style) | set at runtime (JS) |  | `src/zen/browser-toolbar/ZenBrowserToolbar.sys.mjs:619` |
| `--zen-integrations-day-gutter` | other | :host(:is(.anonymous-content-host, notification-message)),:root | 44px |  | `src/zen/common/styles/zen-tokens.css:277` |
| `--zen-integrations-event-column` | other | (JS, inline style) | set at runtime (JS) |  | `src/zen/integrations/ZenIntegrationsUI.sys.mjs:873` |
| `--zen-integrations-event-columns` | other | (JS, inline style) | set at runtime (JS) |  | `src/zen/integrations/ZenIntegrationsUI.sys.mjs:874` |
| `--zen-integrations-event-left` | other | .zen-integrations-event | calc(var(--zen-integrations-day-gutter) + var(--zen-integrations-event-column-width) * var(--zen-integrations-event-column)) |  | `src/zen/integrations/zen-integrations.css:184` |
| `--zen-library-badge-mid-x` | other | #zen-library-button > .toolbarbutton-badge-stack » & #library-button-badge | calc( (var(--zen-library-badge-x) + var(--zen-library-badge-to-x)) / 2 + abs(var(--zen-library-badge-to-y) - var(--zen-library-badge-y)) / 2 ) |  | `src/zen/common/styles/zen-library-widget.css:79` |
| `--zen-library-badge-mid-y` | other | #zen-library-button > .toolbarbutton-badge-stack » & #library-button-badge | calc( (var(--zen-library-badge-y) + var(--zen-library-badge-to-y)) / 2 - abs(var(--zen-library-badge-to-x) - var(--zen-library-badge-x)) / 2 ) |  | `src/zen/common/styles/zen-library-widget.css:83` |
| `--zen-library-badge-to-x` | other | #zen-library-button > .toolbarbutton-badge-stack » & #library-button-badge | var(--zen-library-badge-x) |  | `src/zen/common/styles/zen-library-widget.css:77` |
| `--zen-library-badge-to-y` | other | #zen-library-button > .toolbarbutton-badge-stack » & #library-button-badge | var(--zen-library-badge-y) |  | `src/zen/common/styles/zen-library-widget.css:78` |
| `--zen-library-badge-tx` | other | #zen-library-button > .toolbarbutton-badge-stack » & #library-button-badge | calc( var(--zen-library-left) * var(--zen-library-left) * var(--zen-library-badge-x) + 2 * var(--zen-library-left) * var(--zen-library-progress) * var(--zen-library-badge-mid-x) + var(--zen-library-progress) * var(--zen-library-progress) * var(--zen-library-badge-to-x) ) |  | `src/zen/common/styles/zen-library-widget.css:88` |
| `--zen-library-badge-ty` | other | #zen-library-button > .toolbarbutton-badge-stack » & #library-button-badge | calc( var(--zen-library-left) * var(--zen-library-left) * var(--zen-library-badge-y) + 2 * var(--zen-library-left) * var(--zen-library-progress) * var(--zen-library-badge-mid-y) + var(--zen-library-progress) * var(--zen-library-progress) * var(--zen-library-badge-to-y) ) |  | `src/zen/common/styles/zen-library-widget.css:93` |
| `--zen-library-badge-x` | other | #zen-library-button > .toolbarbutton-badge-stack » & #library-button-badge | 14px |  | `src/zen/common/styles/zen-library-widget.css:75` |
| `--zen-library-badge-y` | other | #zen-library-button > .toolbarbutton-badge-stack » & #library-button-badge | -8px |  | `src/zen/common/styles/zen-library-widget.css:76` |
| `--zen-library-entry-delay` | other | #zen-library-download-list » .zen-library-download-list-download | calc(var(--zen-library-entry-index) * 12ms) |  | `src/zen/common/styles/zen-library-widget.css:254` |
| `--zen-library-entry-index` | other | #zen-library-download-list » .zen-library-download-list-download | 0 |  | `src/zen/common/styles/zen-library-widget.css:253` |
| `--zen-library-entry-index` | other | #zen-library-download-list » .zen-library-download-list-download » &:nth-last-child(2) | 1 |  | `src/zen/common/styles/zen-library-widget.css:267` |
| `--zen-library-entry-index` | other | #zen-library-download-list » .zen-library-download-list-download » &:nth-last-child(3) | 2 |  | `src/zen/common/styles/zen-library-widget.css:270` |
| `--zen-library-entry-index` | other | #zen-library-download-list » .zen-library-download-list-download » &:nth-last-child(4) | 3 |  | `src/zen/common/styles/zen-library-widget.css:273` |
| `--zen-library-entry-settle` | other | #zen-library-download-list » .zen-library-download-list-download | 0s |  | `src/zen/common/styles/zen-library-widget.css:255` |
| `--zen-library-entry-settle` | other | #zen-library-download-list » .zen-library-download-list-download » #zen-sidebar-foot-buttons[zen-library-stack-open] & | calc(0.22s + var(--zen-library-entry-delay)) |  | `src/zen/common/styles/zen-library-widget.css:277` |
| `--zen-library-left` | other | #zen-library-button > .toolbarbutton-badge-stack » & #library-button-badge | calc(1 - var(--zen-library-progress)) |  | `src/zen/common/styles/zen-library-widget.css:87` |
| `--zen-library-mask-bleed` | other | #TabsToolbar-customization-target:is([zen-library-stack-open], [zen-library-stack-closing]) | var(--zen-toolbox-padding) |  | `src/zen/common/styles/zen-single-components.css:784` |
| `--zen-library-mask-overshoot` | other | #TabsToolbar-customization-target:is([zen-library-stack-open], [zen-library-stack-closing]) | 10px |  | `src/zen/common/styles/zen-single-components.css:785` |
| `--zen-library-mask-ramp` | other | #TabsToolbar-customization-target:is([zen-library-stack-open], [zen-library-stack-closing]) | 80px |  | `src/zen/common/styles/zen-single-components.css:783` |
| `--zen-library-progress` | other | #zen-sidebar-foot-buttons[zen-library-stack-open] #library-button-badge | 1 |  | `src/zen/common/styles/zen-library-widget.css:117` |
| `--zen-library-progress` | other | #zen-library-button > .toolbarbutton-badge-stack » & #library-button-badge | 0 |  | `src/zen/common/styles/zen-library-widget.css:72` |
| `--zen-library-routing-icon` | other | .zen-library-routing-lines | 16px |  | `src/zen/library/zen-library.css:814` |
| `--zen-library-scroll-border` | other | .zen-library-space-body | color-mix( in srgb, var(--toolbox-textcolor) 15%, transparent ) |  | `src/zen/library/zen-library.css:1350` |
| `--zen-main-app-child-z-index` | other | .zen-library-media-preview | 3 |  | `src/zen/common/styles/zen-library-media-preview.css:8` |
| `--zen-main-app-child-z-index` | other | zen-library[open] | 2 |  | `src/zen/library/zen-library.css:72` |
| `--zen-media-card-index` | other | (JS, inline style) | set at runtime (JS) |  | `src/zen/media/ZenMediaController.sys.mjs:721` |
| `--zen-media-notes-play-state` | other | .zen-media-card » & .zen-media-notes | paused |  | `src/zen/media/zen-media-controls.css:236` |
| `--zen-media-notes-play-state` | other | .zen-media-card » is visible and the notes would poke through it */ &.playing:not([muted], [zen-removing], [zen-hiding], [stacked-behind]) .zen-media-notes | running |  | `src/zen/media/zen-media-controls.css:247` |
| `--zen-media-stack-peek` | other | #zen-media-controls-toolbar | 8px |  | `src/zen/media/zen-media-controls.css:10` |
| `--zen-settings-art-key-edge` | other | :root | #2f6be6 |  | `src/zen/settings/zen-settings-window.css:46` |
| `--zen-settings-art-key-face` | other | :root | linear-gradient(#bcd0fb, #8fb0f2) |  | `src/zen/settings/zen-settings-window.css:45` |
| `--zen-settings-dialog-backdrop` | other | :root | rgba(0, 0, 0, 0.25) | rgba(0, 0, 0, 0.5) | `src/zen/settings/zen-settings-window.css:37` |
| `--zen-settings-win-card-border` | other | :root | rgba(0, 0, 0, 0.058) | rgba(0, 0, 0, 0.1) | `src/zen/settings/zen-settings-window.css:94` |
| `--zen-sidebar-notification-outline` | other | :host(:is(.anonymous-content-host, notification-message)),:root | 1px solid light-dark(transparent, rgba(255, 255, 255, 0.1)) |  | `src/zen/common/styles/zen-tokens.css:523` |
| `--zen-tab-button-line-length` | other | .tabbrowser-tab > .tab-stack > .tab-content > .tab-reset-button | 12px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:1012` |
| `--zen-tab-button-line-length` | other | .tabbrowser-tab > .tab-stack > .tab-content > .tab-reset-button » @media (-moz-pref("zen.pinned-tab-manager.close-shortcut-behavior", "close")) | 15px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:1016` |
| `--zen-tab-button-line-length` | other | #navigator-toolbox:not([zen-sidebar-expanded="true"]) » & .tabbrowser-tab > .tab-stack > .tab-content > .tab-close-button | 8px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:797` |
| `--zen-tab-button-line-length` | other | .tabbrowser-tab > .tab-stack > .tab-content > :is(.tab-close-button, .tab-reset-button) | 15px |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:981` |
| `--zen-tab-button-line-rotation` | other | .tabbrowser-tab > .tab-stack > .tab-content > .tab-reset-button | 0deg |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:1011` |
| `--zen-tab-button-line-rotation` | other | .tabbrowser-tab > .tab-stack > .tab-content > .tab-reset-button » @media (-moz-pref("zen.pinned-tab-manager.close-shortcut-behavior", "close")) | 45deg |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:1015` |
| `--zen-tab-button-line-rotation` | other | .tabbrowser-tab > .tab-stack > .tab-content > :is(.tab-close-button, .tab-reset-button) | 45deg |  | `src/zen/tabs/zen-tabs/vertical-tabs.css:980` |
| `--zen-toast-spacing` | other | #zen-toast-container | max(4px, calc(var(--zen-element-separation) * 2)) |  | `src/zen/common/styles/zen-popup.css:300` |
| `--zen-toolbox-top-align` | other | &:not([zen-single-toolbar='true']) » & #navigator-toolbox | var(--zen-element-separation) |  | `src/zen/compact-mode/toolbar.inc.css:9` |
| `--zen-welcome-accent` | other | #zen-welcome | var(--zen-accent-button-color) |  | `src/zen/welcome/zen-welcome.css:21` |
| `--zen-welcome-border` | other | #zen-welcome | rgba(0, 0, 0, 0.14) | rgba(255, 255, 255, 0.16) | `src/zen/welcome/zen-welcome.css:26` |
| `--zen-welcome-text-secondary` | other | #zen-welcome | rgba(0, 0, 0, 0.6) | rgba(255, 255, 255, 0.6) | `src/zen/welcome/zen-welcome.css:30` |

## 8. Appendix B: every CSS transition and animation

Generated by script from the same CSS files and patch lines. Longhands (`transition-delay`, `animation-*`) are included. A `linear()` spring curve is summarized, not listed.

| Source | Property | Value |
|---|---|---|
| `src/browser/themes/shared/preferences/zen-preferences.css:34` | animation | dialogPopin 0.2s ease-out |
| `src/browser/themes/shared/zen-icons/icons.css:642` | animation | zen-boost-sprite 3s steps(90, jump-none) infinite |
| `src/zen/about/zen-about.css:169` | transition | background 0.1s, transform 0.1s |
| `src/zen/boosts/zen-boosts-share.css:225` | transition | opacity 0.2s ease, background-color 0.2s ease, scale 0.2s ease |
| `src/zen/boosts/zen-boosts-share.css:319` | transition | transform 1.2s var(--spring-easing) |
| `src/zen/boosts/zen-boosts-share.css:436` | transition | transform cubic-bezier(0.03, 0.79, 0.46, 1) 0.4s, scale cubic-bezier(0.03, 0.79, 0.46, 1) 0.4s |
| `src/zen/boosts/zen-boosts-share.css:494` | animation | zbs-stroke-out 1s ease forwards |
| `src/zen/boosts/zen-boosts-share.css:568` | transition | opacity 0.5s cubic-bezier(0.2, 0.8, 0.2, 1) |
| `src/zen/boosts/zen-boosts-share.css:598` | transition | translate 1.2s cubic-bezier(0.19, 1, 0.22, 1), scale 1.2s cubic-bezier(0.19, 1, 0.22, 1), opacity 1.2s cubic-bezier(0.19, 1, 0.22, 1) |
| `src/zen/boosts/zen-boosts-share.css:615` | animation | heart-pulse-loop 0.95s cubic-bezier(0.175, 0.5, 0.4, 1.4) infinite |
| `src/zen/boosts/zen-boosts-share.css:635` | transition | stroke-dashoffset 1.2s cubic-bezier(0.23, 1, 0.32, 1) |
| `src/zen/boosts/zen-boosts-share.css:661` | animation | heart-expand 1.2s cubic-bezier(0.15, 0.54, 0.01, 0.93) |
| `src/zen/boosts/zen-boosts-share.css:665` | animation | heart-pulse 0.7s cubic-bezier(0.11, 0.42, 0.41, 0.84) forwards |
| `src/zen/boosts/zen-boosts.css:89` | transition | 0.25s opacity cubic-bezier(0.075, 0.82, 0.165, 1), 0.25s background-color cubic-bezier(0.075, 0.82, 0.165, 1) |
| `src/zen/boosts/zen-boosts.css:157` | transition | background 0.1s cubic-bezier(0.075, 0.82, 0.165, 1) |
| `src/zen/boosts/zen-boosts.css:221` | transition | 0.25s opacity cubic-bezier(0.075, 0.82, 0.165, 1) |
| `src/zen/boosts/zen-boosts.css:229` | transition | color 0.2s ease-in-out |
| `src/zen/boosts/zen-boosts.css:391` | transition | 0.4s background-color cubic-bezier(0.075, 0.82, 0.165, 1), 0.4s opacity cubic-bezier(0.075, 0.82, 0.165, 1), 0.4s filter cubic-bezier(0.075, 0.82, 0.165, 1) |
| `src/zen/boosts/zen-boosts.css:535` | transition | 0.2s opacity ease-in-out |
| `src/zen/boosts/zen-boosts.css:663` | transition | 0.4s background-color cubic-bezier(0.075, 0.82, 0.165, 1), 0.4s opacity cubic-bezier(0.075, 0.82, 0.165, 1), 0.4s filter cubic-bezier(0.075, 0.82, 0.165, 1), 0.75s --mod-button-c1 cubic-bezier(0.075, 0.82, 0.165, 1), 0.55s --mod-button-c2 cubic-bezier(0.075, 0.82, 0.165, 1) |
| `src/zen/boosts/zen-boosts.css:754` | transition | all 0.4s cubic-bezier(0.14, 1.43, 0.56, 1.01) |
| `src/zen/boosts/zen-boosts.css:764` | transition | opacity 0.4s ease |
| `src/zen/boosts/zen-boosts.css:775` | transition | opacity 0.4s ease |
| `src/zen/boosts/zen-boosts.css:801` | transition | transform 0.2s |
| `src/zen/boosts/zen-selector.css:53` | transition | 0.15s filter ease, 0.1s box-shadow ease-out, scale 0.35s cubic-bezier(0.11, 1.6, 0.63, 1) |
| `src/zen/boosts/zen-selector.css:198` | transition | 0.1s all ease-out |
| `src/zen/boosts/zen-zap-bar.css:43` | transition | 0.1s filter ease-in-out, scale 0.35s cubic-bezier(0.11, 1.6, 0.63, 1) |
| `src/zen/browser-toolbar/zen-browser-toolbar.css:35` | transition | background-color 0.2s ease |
| `src/zen/browser-toolbar/zen-browser-toolbar.css:344` | transition | scale 0.2s ease, opacity 0.2s ease |
| `src/zen/common/styles/zen-browser-container.css:36` | transition | margin var(--zen-hidden-toolbar-transition) |
| `src/zen/common/styles/zen-browser-container.css:39` | transition-delay | 0.2s |
| `src/zen/common/styles/zen-browser-ui.css:177` | transition | background-color var(--inactive-window-transition) |
| `src/zen/common/styles/zen-browser-ui.css:220` | transition | opacity 0.2s ease-in-out |
| `src/zen/common/styles/zen-browser-ui.css:390` | transition | opacity 0.1s ease-in-out |
| `src/zen/common/styles/zen-browser-ui.css:430` | transition | opacity 0.2s ease-in-out |
| `src/zen/common/styles/zen-browser-ui.css:444` | transition-delay | 0.2s |
| `src/zen/common/styles/zen-buttons.css:17` | transition | 0.1s |
| `src/zen/common/styles/zen-buttons.css:100` | transition | scale 0.2s |
| `src/zen/common/styles/zen-buttons.css:134` | transition | transform 0.12s ease-in-out |
| `src/zen/common/styles/zen-buttons.css:170` | transition | scale 0.15s ease-out |
| `src/zen/common/styles/zen-library-widget.css:45` | animation | zen-library-sprite-unhover 0.3s steps(36, jump-none) |
| `src/zen/common/styles/zen-library-widget.css:48` | animation | zen-library-sprite-hover 0.35s steps(36, jump-none) forwards |
| `src/zen/common/styles/zen-library-widget.css:62` | animation | 0.4s library-badge-download ease |
| `src/zen/common/styles/zen-library-widget.css:73` | transition | --zen-library-progress var(--zen-library-open-duration) var(--zen-library-open-easing) |
| `src/zen/common/styles/zen-library-widget.css:133` | transition | visibility 0s var(--zen-library-open-duration), --zen-library-progress var(--zen-library-open-duration) var(--zen-library-open-easing) |
| `src/zen/common/styles/zen-library-widget.css:140` | transition | visibility 0s var(--zen-library-open-duration) |
| `src/zen/common/styles/zen-library-widget.css:231` | transition | visibility 0s var(--zen-library-open-duration) |
| `src/zen/common/styles/zen-library-widget.css:256` | transition | transform 0.22s var(--zen-library-entry-easing) var(--zen-library-entry-delay), opacity 0.22s var(--zen-library-entry-easing) var(--zen-library-entry-delay), pointer-events 0s var(--zen-library-entry-settle) allow-discrete |
| `src/zen/common/styles/zen-omnibox.css:159` | transition | opacity 0.15s, visibility 0s linear 0.15s |
| `src/zen/common/styles/zen-omnibox.css:170` | transition | opacity 0.15s |
| `src/zen/common/styles/zen-omnibox.css:298` | animation | zen-urlbar-searchmode ease-out 1s forwards |
| `src/zen/common/styles/zen-omnibox.css:326` | transition | all 0.2s |
| `src/zen/common/styles/zen-omnibox.css:382` | transition | background 0s |
| `src/zen/common/styles/zen-omnibox.css:761` | transition | translate 0.3s cubic-bezier(0.2, 0.8, 0.2, 1), opacity 0.3s ease-out |
| `src/zen/common/styles/zen-panel-ui.css:20` | transition | opacity var(--panel-motion-duration-fade) var(--panel-motion-easing) |
| `src/zen/common/styles/zen-panels/dialog.css:12` | animation | zen-dialog-fade-in 0.3s ease-out |
| `src/zen/common/styles/zen-panels/dialog.css:17` | animation | zen-dialog-fade-in-shifted 0.3s ease-out |
| `src/zen/common/styles/zen-panels/dialog.css:23` | animation | zen-dialog-fade-out 0.2s ease-in forwards |
| `src/zen/common/styles/zen-panels/dialog.css:28` | animation | zen-dialog-fade-out-shifted 0.2s ease-in forwards |
| `src/zen/common/styles/zen-sidebar-notification.css:105` | transition | opacity 0.2s ease-in-out |
| `src/zen/common/styles/zen-sidebar-notification.css:122` | animation | zen-text-gradient 2s linear infinite |
| `src/zen/common/styles/zen-single-components.css:174` | transition | opacity 0.08s ease-in-out |
| `src/zen/common/styles/zen-single-components.css:193` | transition | background-color 0.1s, transform 0.2s |
| `src/zen/common/styles/zen-single-components.css:198` | transition | background-color 0.1s |
| `src/zen/common/styles/zen-single-components.css:208` | transition | transform 0.12s ease-in-out |
| `src/zen/common/styles/zen-single-components.css:344` | transition | background-color 0.1s ease-in-out, transform 0.12s ease-in-out |
| `src/zen/common/styles/zen-single-components.css:390` | transition | opacity 0.15s ease-in-out |
| `src/zen/common/styles/zen-single-components.css:410` | transition | 0.2s opacity ease, 0.2s background-color ease, 0.2s transform ease |
| `src/zen/common/styles/zen-single-components.css:499` | transition | transform 0.2s ease-in-out, opacity 0.2s ease-in-out |
| `src/zen/common/styles/zen-single-components.css:673` | animation | zen-text-gradient 5s linear infinite |
| `src/zen/common/styles/zen-single-components.css:743` | transition | opacity .3s ease-in-out, background-color .3s ease-in-out, transform .3s ease-in-out |
| `src/zen/common/styles/zen-single-components.css:748` | animation | zen-progress-bar-pulse 1s ease-in-out infinite forwards |
| `src/zen/common/styles/zen-single-components.css:749` | animation-direction | alternate |
| `src/zen/common/styles/zen-single-components.css:755` | animation | zen-progress-bar-settle .3s ease-out forwards |
| `src/zen/common/styles/zen-single-components.css:766` | animation | zen-progress-bar-long-load 1s ease-in-out infinite |
| `src/zen/common/styles/zen-single-components.css:767` | animation-delay | 0.3s |
| `src/zen/common/styles/zen-single-components.css:791` | transition | mask-size var(--zen-library-open-duration) var(--zen-library-open-easing) |
| `src/zen/common/styles/zen-single-components.css:868` | transition | --zen-swipe-add-space-thickness 0.2s ease-in-out |
| `src/zen/common/styles/zen-single-components.css:925` | animation | zen-swipe-add-icon-jump 0.2s ease-in-out |
| `src/zen/compact-mode/sidebar.inc.css:78` | transition | translate 0.15s ease, visibility 0.15s ease |
| `src/zen/compact-mode/sidebar.inc.css:148` | transition | visibility 0.15s |
| `src/zen/compact-mode/sidebar.inc.css:167` | transition | sampled spring curve via linear(); see Motion section |
| `src/zen/compact-mode/toolbar.inc.css:34` | transition | height var(--zen-hidden-toolbar-transition) |
| `src/zen/compact-mode/toolbar.inc.css:42` | transition | opacity var(--zen-hidden-toolbar-transition) |
| `src/zen/compact-mode/toolbar.inc.css:49` | transition | opacity var(--zen-hidden-toolbar-transition) |
| `src/zen/compact-mode/windows-captions-fix-default.inc.css:12` | transition | max-height 0s |
| `src/zen/compact-mode/windows-captions-fix-default.inc.css:13` | transition-delay | calc(var(--zen-hidden-toolbar-transition-duration) + 0.2s) |
| `src/zen/folders/zen-folder-icon.inc.css:8` | transition | transform 0.3s cubic-bezier(0.42, 0, 0, 1), opacity 0.3s cubic-bezier(0.42, 0, 0, 1) |
| `src/zen/folders/zen-folders.css:26` | transition | var(--zen-tabbox-element-indent-transition) |
| `src/zen/folders/zen-folders.css:39` | transition | var(--tab-dragover-transition) |
| `src/zen/folders/zen-folders.css:60` | transition | var(--zen-tabbox-element-indent-transition) |
| `src/zen/folders/zen-folders.css:108` | transition | transform 0.1s ease |
| `src/zen/glance/zen-glance.css:33` | transition | background 0.05s ease, scale 0.05s ease |
| `src/zen/glance/zen-glance.css:75` | transition | max-width 0.2s ease, margin-left 0.2s ease |
| `src/zen/glance/zen-glance.css:169` | transition | opacity 0.15s ease-in-out |
| `src/zen/library/zen-library.css:78` | transition | width 0.3s cubic-bezier(.36,.06,0,.94) |
| `src/zen/library/zen-library.css:191` | transition | transform 0.1s ease-in-out |
| `src/zen/library/zen-library.css:214` | animation | zen-library-sprite-play 0.583s steps(36, jump-none) |
| `src/zen/library/zen-library.css:364` | transition | background 0.12s ease, scale 0.14s ease |
| `src/zen/library/zen-library.css:415` | animation | zen-library-media-wait 1.8s ease-in-out infinite |
| `src/zen/library/zen-library.css:526` | animation | zen-library-section-fade 0.1s ease-in-out backwards |
| `src/zen/library/zen-library.css:569` | transition | opacity 0.28s ease |
| `src/zen/library/zen-library.css:673` | transition | opacity 0.3s ease |
| `src/zen/library/zen-library.css:885` | transition | opacity 0.25s ease |
| `src/zen/library/zen-library.css:902` | transition | transform 0.3s ease, border-color 0.2s ease, opacity 0.25s ease |
| `src/zen/library/zen-library.css:1022` | transition | stroke-dasharray 0.2s ease |
| `src/zen/library/zen-library.css:1032` | animation | zen-library-ring-spin 1s linear infinite |
| `src/zen/library/zen-library.css:1263` | transition | translate 0.2s ease, opacity 0.2s ease, scale 0.2s ease, z-index 0.2s step-end |
| `src/zen/library/zen-library.css:1276` | transition | box-shadow 0.2s ease |
| `src/zen/library/zen-library.css:1287` | transition | scale 0.2s ease |
| `src/zen/library/zen-library.css:1295` | transition | scale 0.2s ease, z-index 0.2s step-end |
| `src/zen/library/zen-library.css:1356` | transition | border-top-color 0.15s ease, border-bottom-color 0.15s ease |
| `src/zen/library/zen-library.css:1462` | transition | opacity 0.15s ease |
| `src/zen/library/zen-library.css:1481` | transition | translate 0.15s ease, margin 0.15s ease |
| `src/zen/little-window/zen-little-window.css:106` | transition | translate 0.2s ease-in-out |
| `src/zen/media/zen-media-controls.css:48` | transition | height 0.15s ease-out |
| `src/zen/media/zen-media-controls.css:70` | transition | transform 0.15s ease-out |
| `src/zen/media/zen-media-controls.css:89` | animation | zen-back-and-forth-text 10s infinite ease-in-out |
| `src/zen/media/zen-media-controls.css:118` | transition | max-height 0.3s var(--zen-media-stack-easing), opacity 0.3s var(--zen-media-stack-easing), transform 0.3s var(--zen-media-stack-easing), padding 0.3s var(--zen-media-stack-easing) |
| `src/zen/media/zen-media-controls.css:159` | transition | transform 0.35s var(--zen-media-stack-easing), opacity 0.3s var(--zen-media-stack-easing), filter 0.3s var(--zen-media-stack-easing), padding 0.3s ease-out |
| `src/zen/media/zen-media-controls.css:182` | transition | translate 0.3s var(--zen-media-stack-easing), opacity 0.3s var(--zen-media-stack-easing), filter 0.3s var(--zen-media-stack-easing) |
| `src/zen/media/zen-media-controls.css:237` | transition | opacity 0.8s ease, visibility 0s 0.8s |
| `src/zen/media/zen-media-controls.css:248` | transition | opacity 0.8s ease |
| `src/zen/media/zen-media-controls.css:254` | transition | opacity 0.2s ease, transform 0.2s ease |
| `src/zen/media/zen-media-controls.css:288` | transition | height 0.3s var(--zen-media-stack-easing) |
| `src/zen/media/zen-media-controls.css:320` | transition-delay | 0.01s |
| `src/zen/media/zen-media-controls.css:426` | animation | var(--zen-media-notes-animation, none) 3s steps(90, jump-none) infinite |
| `src/zen/media/zen-media-controls.css:427` | animation-play-state | var(--zen-media-notes-play-state, running) |
| `src/zen/settings/zen-settings-window.css:1004` | transition | translate 0.35s cubic-bezier(0.2, 0.8, 0.2, 1) |
| `src/zen/share/zen-share.css:31` | animation | zen-share-overlay-enter 0.35s cubic-bezier(0.2, 0.8, 0.2, 1) both |
| `src/zen/share/zen-share.css:41` | animation | zen-share-overlay-enter 0.35s cubic-bezier(0.2, 0.8, 0.2, 1) 0.06s both |
| `src/zen/share/zen-share.css:148` | transition | grid-template-rows 0.25s cubic-bezier(0.2, 0.8, 0.2, 1) |
| `src/zen/spaces/overflow-icons.inc.css:22` | transition | opacity 150ms ease-in-out |
| `src/zen/spaces/overflow-icons.inc.css:27` | transition | opacity 150ms ease-in-out, transform 150ms ease-in-out |
| `src/zen/spaces/zen-gradient-generator.css:118` | transition | transform 0.1s |
| `src/zen/spaces/zen-gradient-generator.css:178` | transition | opacity 0.1s |
| `src/zen/spaces/zen-gradient-generator.css:236` | transition | transform 0.5s |
| `src/zen/spaces/zen-gradient-generator.css:283` | transition | transform 0.2s |
| `src/zen/spaces/zen-gradient-generator.css:329` | transition | background 0.2s |
| `src/zen/spaces/zen-gradient-generator.css:419` | transition | opacity 0.2s |
| `src/zen/spaces/zen-gradient-generator.css:432` | transition | height 0.1s |
| `src/zen/spaces/zen-workspaces.css:78` | transition | filter 0.2s, opacity 0.2s, width 0.1s, transform 0.2s |
| `src/zen/spaces/zen-workspaces.css:283` | transition | opacity 0.1s |
| `src/zen/spaces/zen-workspaces.css:345` | transition | scale 0.15s ease-in-out |
| `src/zen/spaces/zen-workspaces.css:406` | transition | padding-top 0.1s |
| `src/zen/spaces/zen-workspaces.css:450` | transition | opacity 0.1s |
| `src/zen/spaces/zen-workspaces.css:463` | transition | opacity 0.1s |
| `src/zen/spaces/zen-workspaces.css:503` | transition | margin-inline-end 0.1s |
| `src/zen/spaces/zen-workspaces.css:513` | transition | transform 0.1s, opacity 0.15s |
| `src/zen/split-view/zen-split-group.inc.css:12` | transition | var(--zen-tabbox-element-indent-transition) |
| `src/zen/split-view/zen-split-group.inc.css:15` | transition | var(--tab-dragover-transition), var(--zen-tabbox-element-indent-transition) |
| `src/zen/split-view/zen-split-group.inc.css:46` | transition | scale 0.1s ease |
| `src/zen/split-view/zen-split-group.inc.css:153` | transition | var(--tab-dragover-transition) |
| `src/zen/split-view/zen-split-view.css:63` | transition | inset 0.15s ease |
| `src/zen/split-view/zen-split-view.css:65` | transition | opacity 0.2s ease-out |
| `src/zen/tabs/zen-essentials-promo.css:18` | transition | background 0.1s |
| `src/zen/tabs/zen-tabs/vertical-tabs-topbar.inc.css:18` | transition | height var(--zen-hidden-toolbar-transition), opacity var(--zen-hidden-toolbar-transition) |
| `src/zen/tabs/zen-tabs/vertical-tabs-topbar.inc.css:19` | transition-delay | 0.2s |
| `src/zen/tabs/zen-tabs/vertical-tabs.css:140` | transition | height 0.08s ease-in-out, padding 0.08s ease-in-out, opacity 0.06s ease-in-out |
| `src/zen/tabs/zen-tabs/vertical-tabs.css:177` | transition | height 0.08s ease-in-out, padding 0.08s ease-in-out, opacity 0.06s ease-in-out, transform 0.1s ease-in-out |
| `src/zen/tabs/zen-tabs/vertical-tabs.css:206` | transition | opacity 0.15s |
| `src/zen/tabs/zen-tabs/vertical-tabs.css:234` | transition | transform 0.15s ease-in-out, opacity 0.15s |
| `src/zen/tabs/zen-tabs/vertical-tabs.css:349` | transition | scale 0.1s ease, var(--zen-tabbox-element-indent-transition) |
| `src/zen/tabs/zen-tabs/vertical-tabs.css:531` | transition | transform 0.1s ease-in-out |
| `src/zen/tabs/zen-tabs/vertical-tabs.css:536` | transition | opacity 0.1s ease-in-out, transform 0.1s ease-in-out |
| `src/zen/tabs/zen-tabs/vertical-tabs.css:999` | transition | rotate 0.12s ease, width 0.12s ease |
| `src/zen/tabs/zen-tabs/vertical-tabs.css:1167` | transition | scale 0.1s ease |
| `src/zen/tabs/zen-tabs/vertical-tabs.css:1169` | transition | transform 0.1s ease |
| `src/zen/tabs/zen-tabs/vertical-tabs.css:1175` | transition | transform 0.1s ease-in-out |
| `src/zen/tabs/zen-tabs/vertical-tabs.css:1247` | transition | max-height 0.3s ease-out, grid-template-columns 0.3s ease-out |
| `src/zen/tabs/zen-tabs/vertical-tabs.css:1372` | transition | background 0.1s ease-in-out |
| `src/zen/welcome/zen-welcome.css:66` | transition | scale 0.15s ease-out |
| `src/zen/welcome/zen-welcome.css:332` | transition | grid-template-rows 0.3s cubic-bezier(0.34, 1.2, 0.64, 1) |
| `src/zen/welcome/zen-welcome.css:435` | transition | scale 0.25s cubic-bezier(0.34, 1.56, 0.64, 1) |
| `src/zen/welcome/zen-welcome.css:546` | transition | scale 0.25s cubic-bezier(0.34, 1.56, 0.64, 1) |

## 9. Appendix C: every JS animation call

Generated by script from `src/zen/**/*.mjs|js` (tests and vendor excluded): Motion `animate`, `Element.animate`, `elementAnimate`, `animateSpring`, and the folder helper `#createAnimation` (which plays a WAAPI animation with duration in seconds × 1000 and `ease-in-out` for `easeInOut`, else `ease`; `src/zen/folders/ZenFolders.mjs:1559,1625-1628`). Motion times are seconds; `Element.animate` times are milliseconds. "(options passed in)" means the caller builds the options elsewhere; read the cited line. Motion reads `ease`, not `easing` (section 4.1).

| Source | API | Animated properties | Options |
|---|---|---|---|
| `src/zen/boosts/ZenBoostsEditor.mjs:1635` | Element.animate | top, opacity | duration=350; easing="ease-out"; delay=120 |
| `src/zen/boosts/ZenBoostsEditor.mjs:1648` | Element.animate | (keyframes built elsewhere) | duration=350; easing="ease-out"; delay=200 |
| `src/zen/boosts/ZenBoostsEditor.mjs:1658` | Element.animate | opacity | duration=460; easing="ease-out" |
| `src/zen/common/modules/ZenSidebarNotification.mjs:70` | Element.animate | transform | duration=this.autoHideMs; easing="linear" |
| `src/zen/common/modules/ZenSidebarNotification.mjs:148` | motion.animate | opacity, y | delay=1 |
| `src/zen/common/modules/ZenSidebarNotification.mjs:161` | motion.animate | opacity, y | (options passed in) |
| `src/zen/common/modules/ZenStartup.mjs:163` | motion.animate | opacity | duration=0.1 |
| `src/zen/common/modules/ZenToasts.mjs:49` | motion.animate | scale | duration=0.1; bounce=0 |
| `src/zen/common/modules/ZenToasts.mjs:64` | motion.animate | scale | type="spring"; duration=0.5; bounce=0.2 |
| `src/zen/common/modules/ZenToasts.mjs:87` | motion.animate | opacity, scale | duration=0.2; bounce=0 |
| `src/zen/common/modules/ZenUIManager.mjs:181` | Element.animate | (keyframes built elsewhere) | (options passed in) |
| `src/zen/common/modules/ZenUIManager.mjs:218` | elementAnimate | (keyframes built elsewhere) | duration=settleDuration; easing="linear" |
| `src/zen/common/modules/ZenUIManager.mjs:299` | elementAnimate | x | duration=600; easing="ease-out" |
| `src/zen/common/modules/ZenUIManager.mjs:735` | motion.animate | rotate | type="spring"; stiffness=460; damping=15; mass=0.5 |
| `src/zen/common/modules/ZenUpdates.mjs:85` | motion.animate | top, opacity | duration=0.35 |
| `src/zen/common/modules/ZenUpdates.mjs:95` | motion.animate | (keyframes built elsewhere) | duration=0.35; delay=0.08 |
| `src/zen/common/modules/ZenVerticalTabsManager.mjs:168` | motion.animate | opacity, transform | duration=0.12; easing="easeOut" |
| `src/zen/common/modules/ZenVerticalTabsManager.mjs:208` | motion.animate | opacity, transform, marginBottom | duration=0.1; easing="easeOut" |
| `src/zen/common/sys/ui/ZenProgressBar.sys.mjs:49` | elementAnimate | opacity | duration=400 |
| `src/zen/common/sys/ui/ZenProgressBar.sys.mjs:99` | elementAnimate | transform, opacity | duration=300 |
| `src/zen/compact-mode/ZenCompactMode.mjs:471` | motion.animate | marginRight, marginLeft | type="spring"; duration=0.1; bounce=0; ease="easeIn" |
| `src/zen/compact-mode/ZenCompactMode.mjs:520` | motion.animate | marginRight, transform, marginLeft | type="spring"; duration=0.1; bounce=0; ease="easeOut" |
| `src/zen/downloads/ZenDownloadAnimation.mjs:261` | motion.animate | (keyframes built elsewhere) | duration=Services.prefs.getIntPref( "zen.downloads.download-animat…; easing="cubic-bezier(0.37, 0, 0.63, 1)" |
| `src/zen/downloads/ZenDownloadAnimation.mjs:411` | motion.animate | opacity, transform | duration=0.35; easing="ease-out" |
| `src/zen/downloads/ZenDownloadAnimation.mjs:424` | motion.animate | transform | duration=0.2; easing="ease-in-out" |
| `src/zen/downloads/ZenDownloadAnimation.mjs:474` | motion.animate | transform | duration=0.15; easing="ease-in" |
| `src/zen/downloads/ZenDownloadAnimation.mjs:485` | motion.animate | opacity, transform | duration=0.3; easing="cubic-bezier(0.5, 0, 0.75, 0)" |
| `src/zen/drag-and-drop/ZenDragAndDrop.js:1385` | elementAnimate | y | duration=100; easing="ease-out" |
| `src/zen/folders/ZenFolders.mjs:1625` | Element.animate | (keyframes built elsewhere) | duration=duration * 1000; easing=ease === "easeInOut" ? "ease-in-out" : "ease" |
| `src/zen/folders/ZenFolders.mjs:1785` | folder #createAnimation (WAAPI, s; easeInOut→ease-in-out) | opacity, height | ease="easeInOut" |
| `src/zen/folders/ZenFolders.mjs:1791` | folder #createAnimation (WAAPI, s; easeInOut→ease-in-out) | marginTop | ease="easeInOut" |
| `src/zen/folders/ZenFolders.mjs:1938` | folder #createAnimation (WAAPI, s; easeInOut→ease-in-out) | opacity, height | ease="easeInOut" |
| `src/zen/folders/ZenFolders.mjs:1943` | folder #createAnimation (WAAPI, s; easeInOut→ease-in-out) | opacity, height | ease="easeInOut" |
| `src/zen/folders/ZenFolders.mjs:1949` | folder #createAnimation (WAAPI, s; easeInOut→ease-in-out) | marginTop | ease="easeInOut" |
| `src/zen/folders/ZenFolders.mjs:1995` | folder #createAnimation (WAAPI, s; easeInOut→ease-in-out) | marginTop | duration=this.#folderAnimationDuration; ease="easeInOut" |
| `src/zen/folders/ZenFolders.mjs:2058` | folder #createAnimation (WAAPI, s; easeInOut→ease-in-out) | marginTop | duration=this.#folderAnimationDuration; ease="easeInOut" |
| `src/zen/folders/ZenFolders.mjs:2081` | folder #createAnimation (WAAPI, s; easeInOut→ease-in-out) | opacity, height | duration=this.#folderAnimationDuration; ease="easeInOut" |
| `src/zen/folders/ZenFolders.mjs:2209` | folder #createAnimation (WAAPI, s; easeInOut→ease-in-out) | marginTop | duration=this.#folderAnimationDuration; ease="easeInOut" |
| `src/zen/folders/ZenFolders.mjs:2267` | folder #createAnimation (WAAPI, s; easeInOut→ease-in-out) | opacity, height | duration=this.#folderAnimationDuration; ease="easeInOut" |
| `src/zen/folders/ZenFolders.mjs:2302` | folder #createAnimation (WAAPI, s; easeInOut→ease-in-out) | (keyframes built elsewhere) | duration=this.#folderRevealDuration; ease="easeInOut" |
| `src/zen/folders/ZenFolders.mjs:2307` | folder #createAnimation (WAAPI, s; easeInOut→ease-in-out) | opacity, height | duration=this.#folderAnimationDuration; ease="easeInOut" |
| `src/zen/folders/ZenFolders.mjs:2344` | folder #createAnimation (WAAPI, s; easeInOut→ease-in-out) | marginTop | duration=this.#folderAnimationDuration; ease="easeInOut" |
| `src/zen/glance/ZenGlanceManager.mjs:149` | elementAnimate | (keyframes built elsewhere) | duration=gZenUIManager.testingEnabled ? 0 : this.#openingSpring().…; easing="ease-in-out" |
| `src/zen/glance/ZenGlanceManager.mjs:187` | elementAnimate | (keyframes built elsewhere) | duration=gZenUIManager.testingEnabled ? 0 : this.#GLANCE_ANIMATION…; easing="ease-out" |
| `src/zen/glance/ZenGlanceManager.mjs:453` | animateSpring | opacity, x | duration=200; delay=this.#GLANCE_ANIMATION_DURATION - 200 |
| `src/zen/glance/ZenGlanceManager.mjs:665` | animateSpring | scaleX, scaleY, opacity | duration=this.#openingVisualDuration; bounce=GLANCE_OPEN_BOUNCE |
| `src/zen/glance/ZenGlanceManager.mjs:789` | elementAnimate | opacity | duration=this.#GLANCE_ANIMATION_DURATION / 4; easing="ease-in-out" |
| `src/zen/glance/ZenGlanceManager.mjs:812` | elementAnimate | (keyframes built elsewhere) | duration=gZenUIManager.testingEnabled ? 0 : this.#openingSpring().…; easing="ease-in-out" |
| `src/zen/glance/ZenGlanceManager.mjs:1266` | animateSpring | opacity | duration=120; bounce=0.25 |
| `src/zen/glance/ZenGlanceManager.mjs:1309` | animateSpring | scaleX, scaleY, opacity | duration=this.#GLANCE_ANIMATION_DURATION / 1.5 |
| `src/zen/glance/ZenGlanceManager.mjs:1355` | elementAnimate | (keyframes built elsewhere) | duration=this.#GLANCE_ANIMATION_DURATION; easing="ease-out" |
| `src/zen/glance/ZenGlanceManager.mjs:1962` | elementAnimate | scale | duration=250; easing="ease-in-out" |
| `src/zen/library/ZenLibrary.mjs:605` | motion.animate | (keyframes built elsewhere) | type="spring"; stiffness=720; damping=47; mass=1.2 |
| `src/zen/library/ZenLibraryMediaPreview.mjs:284` | Element.animate | opacity | (options passed in) |
| `src/zen/library/ZenLibraryMediaPreview.mjs:289` | Element.animate | opacity | (options passed in) |
| `src/zen/library/ZenLibraryMediaPreview.mjs:324` | Element.animate | (keyframes built elsewhere) | (options passed in) |
| `src/zen/library/ZenLibraryMediaPreview.mjs:325` | Element.animate | (keyframes built elsewhere) | (options passed in) |
| `src/zen/library/ZenLibraryMediaPreview.mjs:328` | Element.animate | (keyframes built elsewhere) | (options passed in) |
| `src/zen/library/ZenLibraryMediaPreview.mjs:332` | Element.animate | (keyframes built elsewhere) | (options passed in) |
| `src/zen/library/ZenLibraryMediaPreview.mjs:334` | Element.animate | opacity | (options passed in) |
| `src/zen/library/ZenLibraryMediaPreview.mjs:343` | Element.animate | (keyframes built elsewhere) | (options passed in) |
| `src/zen/library/ZenLibraryMediaPreview.mjs:351` | Element.animate | transform | (options passed in) |
| `src/zen/library/sections/ZenLibrarySpacesSection.mjs:518` | elementAnimate | x, y | duration=180; easing="ease-out" |
| `src/zen/live-folders/ZenLiveFoldersManager.sys.mjs:308` | motion.animate | (keyframes built elsewhere) | duration=1 |
| `src/zen/media/ZenMediaController.sys.mjs:760` | motion.animate | opacity, y | duration=0.1 |
| `src/zen/media/ZenMediaController.sys.mjs:821` | motion.animate | opacity, y | (options passed in) |
| `src/zen/spaces/ZenGradientGenerator.mjs:1169` | motion.animate | left, top | type="spring"; duration=0.4; bounce=0.3 |
| `src/zen/spaces/ZenGradientGenerator.mjs:1337` | motion.animate | left, top | type="spring"; duration=0.4; bounce=0.3 |
| `src/zen/spaces/ZenSpace.mjs:583` | motion.animate | transform, opacity | type="spring"; visualDuration=0.2; bounce=0.42 |
| `src/zen/spaces/ZenSpace.mjs:624` | motion.animate | transform, opacity | duration=0.12; ease="easeIn" |
| `src/zen/spaces/ZenSpaceCreation.mjs:111` | motion.animate | opacity | type="spring"; duration=this.#spaceSwitchDuration; bounce=0 |
| `src/zen/spaces/ZenSpaceCreation.mjs:132` | motion.animate | opacity | type="spring"; duration=this.#spaceSwitchDuration; bounce=0 |
| `src/zen/spaces/ZenSpaceCreation.mjs:390` | motion.animate | y, opacity, filter | type="spring"; duration=0.3; bounce=0; delay=gZenUIManager.motion.stagger(0.03) |
| `src/zen/spaces/ZenSpaceCreation.mjs:446` | motion.animate | opacity | type="spring"; duration=0.3; bounce=0 |
| `src/zen/spaces/ZenSpaceManager.mjs:2429` | Element.animate | (keyframes built elsewhere) | (options passed in) |
| `src/zen/spaces/ZenSpaceManager.mjs:2542` | motion.animate | transform, paddingTop | type="spring"; duration=kGlobalAnimationDuration; bounce=0 |
| `src/zen/spaces/ZenSpaceManager.mjs:2608` | motion.animate | transform | type="spring"; duration=kGlobalAnimationDuration; bounce=0 |
| `src/zen/split-view/ZenViewSplitter.mjs:534` | motion.animate | (keyframes built elsewhere) | duration=0.1; easing="ease-out" |
| `src/zen/split-view/ZenViewSplitter.mjs:538` | motion.animate | (keyframes built elsewhere) | duration=0.1; easing="ease-out" |
| `src/zen/split-view/ZenViewSplitter.mjs:643` | motion.animate | (keyframes built elsewhere) | duration=0.1; easing="ease-out" |
| `src/zen/split-view/ZenViewSplitter.mjs:647` | motion.animate | (keyframes built elsewhere) | duration=0.1; easing="ease-out" |
| `src/zen/split-view/ZenViewSplitter.mjs:1921` | elementAnimate | scaleX | duration=100; easing="ease-in" |
| `src/zen/split-view/ZenViewSplitter.mjs:1957` | elementAnimate | scaleX | duration=120; easing="ease-out" |
| `src/zen/split-view/ZenViewSplitter.mjs:2729` | motion.animate | scale, opacity | type="spring"; duration=0.2; bounce=0.4; delay=0.1 |
| `src/zen/tabs/ZenTabRenamer.mjs:132` | motion.animate | scale | duration=0.25 |
| `src/zen/urlbar/ZenUrlbarController.mjs:437` | motion.animate | scale | duration=0.25 |
| `src/zen/welcome/ZenWelcome.mjs:74` | Element.animate | (keyframes built elsewhere) | (options passed in) |
