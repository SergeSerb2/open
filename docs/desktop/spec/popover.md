# Popover

Source dirs: `src/zen/common/modules/ZenUIManager.mjs`, `src/zen/common/styles/zen-panel-ui.css`, `src/zen/common/styles/zen-popup.css`, `src/toolkit/content/widgets/panel-js.patch`, `src/widget/cocoa/nsCocoaWindow-mm.patch`. Zen tests: 1 file (see ../zen-browser-tests.md#area-popover).

## Behaviors

B1. macOS native popover height constraint (`#constrainNativePopoverHeight`, gh-12782) → on macOS when `widget.macos.native-context-menus` is enabled and a `popupshowing` event fires for `appMenu-popup`, `customizationui-widget-panel`, or `widget-overflow` (`NATIVE_POPOVER_PANELS`), sets `panel.style.maxHeight = `${window.screen.availHeight - 26}px`` (reserving `26px` vertical total for macOS `NSPopover` chrome) so `.panel-subview-body` scrolls instead of being silently clipped off-screen by `NSPopover`. (`src/zen/common/modules/ZenUIManager.mjs:17-21`, `src/zen/common/modules/ZenUIManager.mjs:435-459`, `src/zen/tests/popover/browser_popover_height_constraint.js:11-56`)
B2. Compact Mode popup pinning (`#onPopupShowing` / `#onPopupHidden` and `panel.js` patch) → when a panel or tracked popup opens from a registered container (`#navigator-toolbox` or `#zen-appcontent-navbar-wrapper`), immediately sets `has-popup-menu` (and `zen-compact-mode-active` on `#navigator-toolbox` without transition when in Compact Mode) plus `has-popup-open="true"` on `#urlbar` if anchored inside `#urlbar`, keeping hidden toolbars/sidebars open until the popup hides (or until the pointer returns inside `#main-window` if outside on hide). Ignores nested panels and menupopups on `#navigator-toolbox`. (`src/zen/common/modules/ZenUIManager.mjs:460-506`, `src/toolkit/content/widgets/panel-js.patch:9-32`)
B3. Directional panel anchoring (`panelUIPosition`) → chooses popup alignment toward the content area: defaults to `"bottomleft topleft"`, uses `"topleft topleft"` when anchored inside `#zen-sidebar-top-buttons`, and flips to `"bottomright topright"` for single-toolbar right-side sidebar, `#zen-unified-site-data-panel` in multi-toolbar mode, or `#unified-extensions-panel` in single-toolbar mode. (`src/zen/common/modules/ZenUIManager.mjs:516-574`)
B4. Native popover material & translucency → enables `widget.macos.native-popovers` by default on macOS, uses native `NSPopover` / `Menu` appearance with transparent CSS backdrop and no CSS shadow on native macOS panels, applies translucent fallback `--zen-panel-translucent-background` on `[nonnative]` macOS panels, and enables Windows Mica popup material where supported (`-moz-windows-mica-popups`). (`prefs/zen/macos.yaml:31-33`, `src/zen/common/styles/zen-panel-ui.css:30-93`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `widget.macos.native-popovers` | `true` (macOS only) | Renders eligible arrow panels using native macOS `NSPopover` windows (`prefs/zen/macos.yaml:31-33`). |
| `widget.macos.native-context-menus` | `true` (Firefox macOS default) | Checked before applying the `availHeight - 26px` popover height constraint (`src/zen/common/modules/ZenUIManager.mjs:454-459`). |

## Shortcuts

| Action | macOS | Windows/Linux | Source |
| --- | --- | --- | --- |
| Dismiss open popover / panel | `Escape` | `Escape` | Standard panel dismiss behavior |

## Visual values

- macOS `NSPopover` chrome reserve: `26px` vertical (`13px` top + `13px` bottom) subtracted from `window.screen.availHeight` (`src/zen/common/modules/ZenUIManager.mjs:445-450`).
- Panel border radius: `--panel-border-radius: 10px` on macOS (`12px` on macOS Tahoe `-moz-mac-tahoe-theme`); Linux and non-Mica Windows use `corner-shape: round; border-radius: calc(var(--panel-border-radius) / var(--zen-squircle-value))`; Windows Mica sets `border-radius: 0` on `::part(content)` (`src/zen/common/styles/zen-popup.css:43-49`, `src/zen/common/styles/zen-panel-ui.css:47-61`).
- Panel menuitem metrics (`zen-popup.css`): `--arrowpanel-menuitem-border-radius: 5px`, `--arrowpanel-menuitem-padding-block: 8px`, `--arrowpanel-menuitem-padding-inline: 14px`, `--uc-arrowpanel-menuicon-margin-inline: 14px`, `--uc-arrowpanel-menuitem-margin-inline: 4px`, `--uc-arrowpanel-menuitem-margin-block: 2px`, `--menuitem-padding: 6px`, `--panel-box-shadow-margin: 8px` (`0px` on macOS and Windows Mica), `--zen-panel-separator-width: 1px` (`src/zen/common/styles/zen-popup.css:10-41`, `src/zen/common/styles/zen-panel-ui.css:41`, `src/zen/common/styles/zen-panel-ui.css:73`).
- Translucent surface colors: macOS `[nonnative]::part(content)` uses `--zen-panel-translucent-background: light-dark(rgb(252 252 252 / 65%), rgb(16 16 16 / 65%))`; Windows Mica popups use `light-dark(rgba(255, 255, 255, 0.5), rgba(0, 0, 0, 0.5))` (`src/zen/common/styles/zen-panel-ui.css:37`, `src/zen/common/styles/zen-panel-ui.css:89-91`, `src/zen/common/styles/zen-tokens.css:346`).
- Dialog panel surface tokens: `--zen-dialog-background: light-dark(#fafafa, #1c1c1c)`, `--zen-dialog-border-color: light-dark(rgba(0, 0, 0, 0.08), rgba(255, 255, 255, 0.08))`, `--zen-dialog-box-shadow: 0 7px 8px rgba(0, 0, 0, 0.1)` (`src/zen/common/styles/zen-tokens.css:349-352`, `src/zen/common/styles/zen-tokens.css:503`).

## Motion

- Non-native panel enter/exit motion tokens (`:is(panel, menupopup)[nonnative]`): `--panel-motion-duration-enter: 60ms`, `--panel-motion-duration-exit: 50ms`, `--panel-motion-duration-fade: 50ms`, `--panel-motion-scale: 0.6` (`src/zen/common/styles/zen-panel-ui.css:7-12`).
- macOS non-native arrow panel fade (gh-17043): transitions `opacity: 0 → 1` on `::part(content)` over `50ms var(--panel-motion-easing)` (skipped when `prefers-reduced-motion` or `animate="false"`) (`src/zen/common/styles/zen-panel-ui.css:16-28`).
- Windows Mica popups: `transition-duration: 0s` and `animation: none` on `::part(content)` to prevent backdrop lag (`src/zen/common/styles/zen-panel-ui.css:45-53`).

## Platform differences

- macOS: uses native `NSPopover` (`widget.macos.native-popovers`), enforces `availHeight - 26px` `maxHeight` on `NATIVE_POPOVER_PANELS`, clears CSS shadow/border in favor of OS shadow, uses `10px` (`12px` on Tahoe) corner radius, and fades `::part(content)` opacity on `[nonnative]` panels (`src/zen/common/modules/ZenUIManager.mjs:441-459`, `src/zen/common/styles/zen-panel-ui.css:16-28`, `src/zen/common/styles/zen-panel-ui.css:63-92`).
- Windows: applies Mica backdrop (`-moz-windows-mica-popups`) with semi-transparent overlay and disables popup entrance animations; falls back to rounded squircle corners without Mica (`src/zen/common/styles/zen-panel-ui.css:32-61`).
- Linux: renders rounded non-native popups with squircle corner radius (`src/zen/common/styles/zen-panel-ui.css:56-61`).

## Firefox dependencies

- XUL `<panel type="arrow">` / `PanelMultiView` + macOS `NSPopover` integration in `nsCocoaWindow.mm` (`src/zen/common/modules/ZenUIManager.mjs:441-459`, `src/widget/cocoa/nsCocoaWindow-mm.patch:183-196`) → Chromium equivalent: `views::BubbleDialogDelegateView` (and macOS native popover/vibrancy `NSVisualEffectView` wrapper if used) whose `GetMaximumSize()` / scroll view caps height to `display::Display::work_area().height() - 26` DIPs so menu content scrolls instead of clipping (guess).
- XUL `popupshowing` / `popuphidden` bubbling to `document` (`src/zen/common/modules/ZenUIManager.mjs:59-60`) → Chromium equivalent: `views::WidgetObserver` / `BubbleDialogDelegate` lifecycle notifications updating Compact Mode pin state (guess).

## Parity scenarios

- POPOVER-S1: Constrain display available height to `400px` (or resize test viewport/screen work area) and open the App Menu popover → assert scrollable menu body height is constrained below `400px` (`< 400 - 26` + chrome) and remains scrollable rather than clipped. Optional capture: App Menu popover on small screen and normal screen.
- POPOVER-S2: Enter Compact Mode, reveal sidebar/toolbar, and open an anchored popover from the sidebar → assert sidebar remains pinned open (`has-popup-menu`) while the popover is open and collapses after the popover dismisses.
- POPOVER-S3: Toggle sidebar between left and right side in single-toolbar mode and open anchored panels → assert `panelUIPosition` flips anchor alignment toward the content area (`bottomleft topleft` vs `bottomright topright`).
