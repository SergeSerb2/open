# Compact Mode

Source dirs: `src/zen/compact-mode/`. Zen tests: 3 files (see ../zen-browser-tests.md#area-compact_mode).

## Behaviors

B1. Toggling Compact Mode (`cmd_zenCompactModeToggle`, `cmd_toggleCompactModeIgnoreHover`, or setting `gZenCompactModeManager.preference`) → sets `zen-compact-mode="true"` on both `#zen-main-app-wrapper` (persisted via XULStore) and `:root`, persists `zen.view.compact.enable-at-startup`, dispatches `ZenCompactMode:LayoutUpdate` synchronously and `ZenCompactMode:Toggled` with boolean detail after animation, preserves URL bar focus if focused, and connects `ZenHasPolyfill` to `#navigator-toolbox`. Blocked while the Library is slightly open (`ZenLibrary.isLibrarySlightlyOpen`) or while `zen-compact-animating` is set; forced `false` in windows where `gZenVerticalTabsManager.hidesTabsToolbar` is `true` (popups, Little Open). (`src/zen/compact-mode/ZenCompactMode.mjs:158-190`, `src/zen/compact-mode/ZenCompactMode.mjs:370-411`, `src/zen/compact-mode/ZenCompactMode.mjs:590-594`)
B2. Startup restoration → waits for `SessionStore.promiseAllWindowsRestored`, then applies `zen.view.compact.enable-at-startup` without running the collapse animation. (`src/zen/compact-mode/ZenCompactMode.mjs:80-84`, `src/zen/compact-mode/ZenCompactMode.mjs:146-148`, `src/zen/compact-mode/ZenCompactMode.mjs:436-439`)
B3. Hide modes (via toolbar context menu or prefs) → supports hiding only the sidebar (`hide-tabbar: true, hide-toolbar: false`), only the top toolbar (`hide-toolbar: true, hide-tabbar: false`), or both (`hide-tabbar: true, hide-toolbar: true`). Each setter dispatches `ZenCompactMode:LayoutUpdate` synchronously. In single-toolbar mode (`zen.view.use-single-toolbar`), the submenu collapses to a single checkbox item and `canHideSidebar` is always `true` while `canHideToolbar` is always `false`. (`src/zen/compact-mode/ZenCompactMode.mjs:257-330`, `src/zen/compact-mode/ZenCompactMode.mjs:413-425`, `src/zen/tests/compact_mode/browser_compact_mode_layout_event.js:1-48`)
B4. Illegal state guard → when the sidebar is collapsed (`zen.view.sidebar-expanded` is `false`) and caption buttons sit on the same side as the sidebar (macOS/left-buttons + left sidebar, or Windows/right-buttons + right sidebar), hiding only the top toolbar is disallowed: `checkIfIllegalState()` resets prefs to `hide-tabbar: true, hide-toolbar: false`, dispatches `ZenCompactMode:LayoutUpdate`, and disables the "Hide toolbar" menu item. (`src/zen/compact-mode/ZenCompactMode.mjs:337-363`, `src/zen/compact-mode/ZenCompactMode.mjs:303-310`)
B5. Hovering the hidden sidebar edge, top toolbar edge, or window buttons (when `zen.view.compact.show-sidebar-and-toolbar-on-hover` is `true`, or always for window buttons even when that pref is `false`) → sets `zen-has-hover="true"` (and `zen-has-implicit-hover="true"` on sidebar/toolbar) after `zen.view.compact.hover-hack-delay` ms (`0` default), sliding the sidebar or top toolbar into view; also sets `has-toolbar-hovered="true"` on `gBrowser.tabpanels` when the hidden top toolbar is hovered. Entering via `cmd_toggleCompactModeIgnoreHover` sets `_ignoreNextHover` so the sidebar stays closed until the pointer moves away. (`src/zen/compact-mode/ZenCompactMode.mjs:590-594`, `src/zen/compact-mode/ZenCompactMode.mjs:662-776`, `src/zen/tests/compact_mode/browser_issue_15814.js:6-35`)
B6. Leaving the hovered sidebar → keeps the sidebar expanded for `zen.view.compact.sidebar-keep-hover.duration` (`150ms`) via `flashElement` before collapsing (unless a tab is being dragged, the floating URL bar was hovered, or the pointer sits over macOS window buttons). Leaving the top toolbar collapses on the next `requestAnimationFrame`. (`src/zen/compact-mode/ZenCompactMode.mjs:615-632`, `src/zen/compact-mode/ZenCompactMode.mjs:778-860`)
B7. Mouse leaving the window across a tracked edge (`left`/`right` for sidebar, `top` for toolbar, within `10px` of window edge and within element bounds `±7px`) → on macOS and Windows registers the window with native `nsIZenMouseTracker` to keep the panel open while the pointer remains within `outside-window-edge-offset.horizontal` (`200px` in YAML, fallback `250px`) or `.vertical` (`100px` in YAML, fallback `150px`), collapsing immediately on `zen-mouse-tracker:exited`, `deactivate`, `sizemodechange`, or `mousemove` back into the window outside the element. On platforms without global tracking (Linux), falls back to hiding after `zen.view.compact.toolbar-hide-after-hover.duration` (`1000ms`). (`src/zen/compact-mode/ZenCompactMode.mjs:133-139`, `src/zen/compact-mode/ZenCompactMode.mjs:862-1014`, `src/zen/compact-mode/ZenMouseTracker.cpp:61-90`)
B8. Keeping panels open while active → `#navigator-toolbox` stays visible whenever it has `[zen-user-show]`, `[zen-has-empty-tab]`, `[flash-popup]`, `[has-popup-menu]`, `[movingtab]`, `[zen-compact-mode-active]` (set via `ZenHasPolyfill` when a descendant has `[panelopen]`, `[open]`, or `[breakout-extend]`, excluding floating `#urlbar`, `<tab>`, and `.zen-compact-mode-ignore`), or while `:root[zen-renaming-tab="true"]`. `#zen-appcontent-navbar-wrapper` stays open on `[zen-has-hover]`, `[has-popup-menu]`, or `[zen-compact-mode-active]` (including `#urlbar:focus-within`). (`src/zen/compact-mode/ZenCompactMode.mjs:206-239`, `src/zen/compact-mode/sidebar.inc.css:159-165`, `src/zen/compact-mode/toolbar.inc.css:53-57`)
B9. Sidebar pin toggle (`cmd_zenCompactModeShowSidebar`) → toggles `zen-user-show` on `#navigator-toolbox` to manually hold the sidebar open or release it while staying in Compact Mode. (`src/zen/compact-mode/ZenCompactMode.mjs:602-604`, `src/zen/common/zen-sets.js:42`)
B10. Sidebar flash on attention / DOM fullscreen exit → when `zen.view.compact.toolbar-flash-popup` is `true` and Split View and Glance animations are inactive, `flashSidebar()` sets `flash-popup="true"` on `#navigator-toolbox` for `zen.view.compact.toolbar-flash-popup.duration` (`800ms`). (`src/zen/compact-mode/ZenCompactMode.mjs:241-255`, `src/zen/compact-mode/ZenCompactMode.mjs:634-660`)
B11. Preserving sidebar width across Compact Mode transitions → entering and exiting Compact Mode (on left or right side, hovered or unhovered) preserves `--zen-sidebar-width` equal to the pre-compact sidebar width. (`src/zen/compact-mode/sidebar.inc.css:150-152`, `src/zen/tests/compact_mode/browser_compact_mode_width.js:24-77`)
B12. Background tab toast while sidebar is hidden → opening a background tab when Compact Mode is active and the sidebar is closed (and `zen.view.compact.show-background-tab-toast` is `true`, not during Glance animation) shows `zen-background-tab-opened-toast` with an action button to switch to the tab, or `zen-space-routing-tab-routed-toast` if routed to another Space. (`src/zen/compact-mode/ZenCompactMode.mjs:1027-1066`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `zen.view.compact.hide-tabbar` | `true` | Hides the vertical sidebar in Compact Mode (`prefs/zen/compact-mode.yaml:5-6`). |
| `zen.view.compact.hide-toolbar` | `false` | Hides the top navigation toolbar in Compact Mode when not using single-toolbar mode (`prefs/zen/compact-mode.yaml:8-9`, `src/zen/compact-mode/ZenCompactMode.mjs:420-425`). |
| `zen.view.compact.toolbar-flash-popup` | `false` | Flashes the hidden sidebar briefly on events such as exiting fullscreen (`prefs/zen/compact-mode.yaml:11-12`, `src/zen/compact-mode/ZenCompactMode.mjs:247-254`). |
| `zen.view.compact.toolbar-flash-popup.duration` | `800` | Duration in ms for `flashSidebar()` (`prefs/zen/compact-mode.yaml:14-15`, `src/zen/compact-mode/ZenCompactMode.mjs:9-14`). |
| `zen.view.compact.toolbar-hide-after-hover.duration` | `1000` | Fallback hide delay in ms when leaving the window on platforms without global mouse tracking (`prefs/zen/compact-mode.yaml:17-18`, `src/zen/compact-mode/ZenCompactMode.mjs:893-902`). |
| `zen.view.compact.sidebar-keep-hover.duration` | `150` | Delay in ms before collapsing the sidebar after pointer leaves inside the window (`prefs/zen/compact-mode.yaml:20-21`, `src/zen/compact-mode/ZenCompactMode.mjs:620-622`). |
| `zen.view.compact.outside-window-edge-offset.horizontal` | `200` | Horizontal outside-window distance in CSS px before collapsing hovered sidebar (`prefs/zen/compact-mode.yaml:25-26`, `src/zen/compact-mode/ZenCompactMode.mjs:39-44`). |
| `zen.view.compact.outside-window-edge-offset.vertical` | `100` | Vertical outside-window distance in CSS px before collapsing hovered toolbar (`prefs/zen/compact-mode.yaml:28-29`, `src/zen/compact-mode/ZenCompactMode.mjs:46-51`). |
| `zen.view.compact.animate-sidebar` | `true` | Enables spring slide animation when toggling Compact Mode (`prefs/zen/compact-mode.yaml:31-32`, `src/zen/compact-mode/ZenCompactMode.mjs:431-435`). |
| `zen.view.compact.show-sidebar-and-toolbar-on-hover` | `true` | Reveals hidden sidebar/toolbar on edge hover; window buttons remain hoverable even when `false` (`prefs/zen/compact-mode.yaml:34-35`, `src/zen/compact-mode/ZenCompactMode.mjs:691-693`). |
| `zen.view.compact.show-background-tab-toast` | `true` | Shows a toast with a "Switch" button when opening background tabs while the sidebar is hidden (`prefs/zen/compact-mode.yaml:37-38`, `src/zen/compact-mode/ZenCompactMode.mjs:1030-1064`). |
| `zen.view.compact.debug` | `false` | Enables `[Zen Compact Mode]` debug logging (`prefs/zen/compact-mode.yaml:40-41`, `src/zen/compact-mode/ZenCompactMode.mjs:85-88`). |
| `zen.view.compact.enable-at-startup` | `false` (hidden) | Persists whether Compact Mode was active across restarts (`prefs/zen/compact-mode.yaml:44-46`, `src/zen/compact-mode/ZenCompactMode.mjs:81-84`, `src/zen/compact-mode/ZenCompactMode.mjs:381-383`). |
| `zen.view.compact.hover-hack-delay` | `0` (implicit) | Optional delay in ms before applying/clearing hover state (`src/zen/compact-mode/ZenCompactMode.mjs:75-78`). |

## Shortcuts

| Action | macOS | Windows/Linux | Source |
| --- | --- | --- | --- |
| Toggle Compact Mode (ignore hover) | `Cmd+S` | `Ctrl+S` | `src/browser/base/content/zen-keysets.inc.xhtml:8`, `src/zen/common/zen-sets.js:41` |
| Show / Pin Sidebar in Compact Mode | `Cmd+Option+S` | `Ctrl+Alt+S` | `src/browser/base/content/zen-keysets.inc.xhtml:9`, `src/zen/common/zen-sets.js:42` |

## Visual values

- Floating toolbar backdrop (`.zen-toolbar-background`): opaque fallback `light-dark(#e9e9e9, #101010)` (`--zen-compact-mode-toolbar-background`), box-shadow `var(--zen-big-shadow)`, inner outline `1px solid rgba(255, 255, 255, 0.15)` (`--zen-compact-mode-toolbar-outline-color`), `z-index: -1`, `border-radius: calc(var(--zen-native-inner-radius) - var(--zen-compact-mode-no-padding-radius-fix, 0px))` (`src/zen/compact-mode/zen-compact-mode.css:8-29`, `src/zen/common/styles/zen-tokens.css:249-253`).
- Acrylic sidebar backdrop (when `zen.theme.acrylic-sidebar` is enabled and `prefers-reduced-transparency` is not `reduce`, active windows only): background `light-dark(rgb(233 233 233 / 80%), rgb(16 16 16 / 80%))` (`--zen-compact-mode-toolbar-acrylic-background`) with `backdrop-filter: blur(42px)` (`src/zen/compact-mode/zen-compact-mode.css:32-40`, `src/zen/common/styles/zen-tokens.css:250`).
- Floating sidebar geometry (`#navigator-toolbox:not([animate='true'])`): `position: fixed; z-index: 10`, `--zen-toolbox-max-width: 62px` when collapsed, `--zen-sidebar-width` when expanded, `--zen-compact-float: var(--zen-element-separation)` (`10px` when `zen-no-padding='true'`), parked off-screen by `calc(100% - var(--zen-compact-float) - 1px)` leaving a hover edge strip; splitter shifted `±150%` off-screen (`src/zen/compact-mode/sidebar.inc.css:26-152`).
- Hidden top toolbar (`#zen-appcontent-navbar-wrapper`): collapsed height `var(--zen-element-separation)` with `overflow: clip`, URL bar and navbar container `opacity: 0`; expands to `var(--zen-toolbar-height-with-bookmarks)` with `opacity: 1` when active/hovered; `#zen-appcontent-wrapper` has `z-index: 3` (`src/zen/compact-mode/toolbar.inc.css:24-71`).
- Radius offset fixes: default `0px`, macOS `-2px`, macOS Tahoe `-4px`, `zen-no-padding='true'` `6px` (`src/zen/compact-mode/sidebar.inc.css:49-61`).

## Motion

- Toggling Compact Mode (collapse/expand sidebar): `gZenUIManager.motion.animate` on `#navigator-toolbox` `marginLeft`/`marginRight` (plus `transform: translateX(100%) → 0` on right-side expand), spring with `bounce: 0`, `duration: 0.1s` (`easeIn` on collapse, `easeOut` on expand) (`src/zen/compact-mode/ZenCompactMode.mjs:471-535`).
- Sidebar hover reveal: CSS `transition: translate 0.25s linear(...)` using a 101-sample spring overshoot curve (peaks at `1.010904` around `73%`) to `translate: none` (`src/zen/compact-mode/sidebar.inc.css:167-278`).
- Sidebar hover hide: CSS `transition: translate 0.15s ease, visibility 0.15s ease` back to `--zen-compact-hidden-translate` (`src/zen/compact-mode/sidebar.inc.css:77-80`, `src/zen/compact-mode/sidebar.inc.css:148-149`).
- Top toolbar hover reveal/hide: CSS `transition: height 0.15s ease-in-out` and `opacity 0.15s ease-in-out` (`--zen-hidden-toolbar-transition`) (`src/zen/compact-mode/toolbar.inc.css:34-50`, `src/zen/common/styles/zen-theme.css:201-202`).
- Caption button collapse delay on hidden toolbar: `transition: max-height 0s; transition-delay: calc(0.15s + 0.2s)` (`0.35s`) when hiding, `transition: none` when showing (`src/zen/compact-mode/windows-captions-fix-default.inc.css:7-14`, `src/zen/compact-mode/windows-captions-fix-active.inc.css:7-10`).

## Platform differences

- Outside-window mouse tracking (`nsIZenMouseTracker`):
  - macOS: installs both AppKit local and global `NSEvent` monitors (`NSEventMaskMouseMoved | Left/Right/OtherMouseDragged`) reporting flipped screen coordinates to `ZenMouseTracker::OnNativePointerMove` (`src/zen/compact-mode/ZenMouseTrackerCocoa.mm:19-63`).
  - Windows: installs a low-level `WH_MOUSE_LL` hook (`SetWindowsHookExW`) reading `MSLLHOOKSTRUCT::pt` on `WM_MOUSEMOVE` (`src/zen/compact-mode/ZenMouseTrackerWin.cpp:12-49`).
  - Linux: no native global mouse monitor; `registerWindow` fails and Compact Mode falls back to the `zen.view.compact.toolbar-hide-after-hover.duration` (`1000ms`) timer (`src/zen/compact-mode/ZenCompactMode.mjs:893-902`, `src/zen/compact-mode/ZenCompactMode.mjs:960-964`).
- macOS window button hover guard: ignores `mouseleave` when pointer coordinates fall inside `actualWindowButtons` bounding box (`src/zen/compact-mode/ZenCompactMode.mjs:780-794`).
- Windows caption buttons fix: collapses `.titlebar-buttonbox-container` `max-height: 0` with `0.35s` delay when top toolbar hides so Windows Snap Layout hover popups do not overlap web content (`src/zen/compact-mode/windows-captions-fix-default.inc.css:7-19`).
- macOS border-radius adjustments: `--zen-compact-mode-no-padding-radius-fix: -2px` on macOS, `-4px` on `-moz-mac-tahoe-theme` (`src/zen/compact-mode/sidebar.inc.css:49-55`).

## Firefox dependencies

- `nsIZenMouseTracker` XPCOM service wrapping AppKit `NSEvent` monitors and Win32 `WH_MOUSE_LL` hooks (`src/zen/compact-mode/ZenMouseTracker.cpp:18-90`) → Chromium equivalent: platform mouse-leave observer using `NSEvent` local/global monitors on macOS, `WH_MOUSE_LL` or `display::Screen::GetCursorScreenPoint()` polling timer on Windows, and timer fallback on Linux/Wayland (guess).
- `ZenHasPolyfill` MutationObserver tracking XUL popup attributes (`panelopen`, `open`, `breakout-extend`) (`src/zen/compact-mode/ZenCompactMode.mjs:206-239`) → Chromium equivalent: Open Desktop UI state controller tracking open menus, popovers, extension popups, and omnibox focus to pin Compact Mode drawers open (guess).
- CSS `-moz-pref(...)` media queries and `XULStore` persistence on `#zen-main-app-wrapper` (`src/zen/compact-mode/zen-compact-mode.css:32-56`, `src/zen/compact-mode/ZenCompactMode.mjs:377-383`) → Chromium equivalent: root data attributes synced from Open Desktop's PrefService / JSON settings store (guess).

## Parity scenarios

- COMPACT_MODE-S1: Toggle Compact Mode on (`Cmd/Ctrl+S`) → assert `zen-compact-mode="true"`, sidebar hidden off-screen, `ZenCompactMode:LayoutUpdate` and `ZenCompactMode:Toggled` fired, and `--zen-sidebar-width` matches pre-compact width. Toggle off → assert sidebar restored at same width. Optional capture: Compact Mode hidden vs hovered floating sidebar.
- COMPACT_MODE-S2: Set `hideSidebar()`, `hideToolbar()`, `hideBoth()` in multi-toolbar mode → assert each dispatches `ZenCompactMode:LayoutUpdate` synchronously and updates `zen.view.compact.hide-tabbar` / `zen.view.compact.hide-toolbar`.
- COMPACT_MODE-S3: Collapse sidebar (`zen.view.sidebar-expanded = false`) on same side as window buttons and attempt `hideToolbar()` → assert illegal-state check forces `hide-tabbar = true, hide-toolbar = false`.
- COMPACT_MODE-S4: Set `zen.view.compact.show-sidebar-and-toolbar-on-hover = false` in Compact Mode → hover sidebar edge → assert sidebar does not gain `zen-has-hover`; hover window buttons → assert window buttons do gain `zen-has-hover`.
- COMPACT_MODE-S5: Toggle `cmd_zenCompactModeShowSidebar` (`Cmd+Option+S` / `Ctrl+Alt+S`) in Compact Mode → assert sidebar shows with `zen-user-show` and stays open without pointer hover until toggled again.
- COMPACT_MODE-S6: Open a background tab while in Compact Mode with sidebar hidden → assert `zen-background-tab-opened-toast` appears with working "Switch" action.

## Open implementation

`SidebarReveal` (`Desktop/src/open/sidebar_reveal.cc`) owns B1, B5-B9 and the motion. See ARCHITECTURE.md section 3 for the design.

| Motion | Value | Zen source |
| --- | --- | --- |
| Reveal | 250 ms, the 101-stop spring, overshoot to 1.0109 | `sidebar.inc.css:167-278` |
| Hide | 150 ms, `ease` | `sidebar.inc.css:77-80` |
| Toggle Compact Mode | 100 ms, critically damped spring, no overshoot | `ZenCompactMode.mjs:471-535` |
| Reduced motion | no motion, one frame | Open decision |

| State | Header and card | Input at the sidebar | Page size |
| --- | --- | --- | --- |
| `docked` | offset 0, no card | sidebar | beside the sidebar |
| `hidden` | off-screen | page | full |
| `revealing` | move in | sidebar | full |
| `shown` | offset 0, card | sidebar | full |
| `hiding` | move out | page | full |

- A reversal starts at the current offset. The header and the card always have the same offset.
- The pointer opens the sidebar in the outer 6 px of the window. It holds the sidebar inside its fixed bounds, 12 px past its inner edge, 7 px above and below, and 200 px outside the window. Then 150 ms pass before the hide.
- A bubble (site information, extension popup, permission prompt) whose anchor is in the sidebar or the header holds the sidebar open until it closes. A context menu opened there does the same.
- In Compact Mode with multiple toolbars the header is part of the card.
- [Mac browser fullscreen](../mac-fullscreen.md) keeps the same edge reveal. Page fullscreen disables it.
- Separate reveal of Zen's top toolbar (B3 `hide-toolbar`, B5) and fullscreen reveal on Windows and Linux remain open. The hidden sidebar stays in the accessibility tree.

Tests: `Desktop/tests/e2e/sidebar_reveal_flows.py`. It reads `sidebar.reveal` and `ui.reveal_frames` (scenarios/PROTOCOL.md section 6). Pictures: the journeys `sidebar-toggle`, `compact-hover` and `compact-key` (`Desktop/tests/visual/README.md`).
