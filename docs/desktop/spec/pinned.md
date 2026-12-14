# Pinned tabs

Source dirs: `src/zen/tabs/ZenPinnedTabManager.mjs`, `src/zen/tabs/ZenEssentialsPromo.mjs`, `src/zen/tabs/zen-essentials-promo.css`, `src/zen/tabs/zen-tabs/vertical-tabs.css`, `src/zen/sessionstore/ZenWindowSync.sys.mjs`, `prefs/zen/workspaces.yaml`, `prefs/zen/zen.yaml`. Zen tests: 12 files (see [../zen-browser-tests.md#area-pinned](../zen-browser-tests.md#area-pinned)).

## Behaviors

B1. Pinning a tab records its canonical pinned state (`_zenPinnedInitialState`) → pinning a tab flushes tab state and records `{ entry: { url, title }, image }` on `_zenPinnedInitialState` across all synced windows, and persists it in session store. Unpinning deletes `_zenPinnedInitialState` and clears `zen-pinned-changed`. Disabled in private windows or when Spaces are disabled. (`src/zen/tabs/ZenPinnedTabManager.mjs:135-165`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:1301-1355`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:1543-1561`, `src/zen/common/modules/ZenSessionStore.mjs:44-45`)
B2. Tracking navigation away from pinned URL (`zen-pinned-changed`) → on top-level `onLocationChange` for a non-Essential pinned tab with `_zenPinnedInitialState.entry` (ignoring empty/`about:blank` loads), compares the current URL against the pinned URL ignoring `#fragment`. When equal, removes `zen-pinned-changed`, `had-zen-pinned-changed`, and `--zen-original-tab-icon`. When different, sets `zen-pinned-changed="true"` (or `had-zen-pinned-changed="true"` inside a Split View group), stores `--zen-original-tab-icon` from `_zenPinnedInitialState.image`, and clears any Live Folder sublabel back to `zen-default-pinned`. (`src/zen/tabs/ZenPinnedTabManager.mjs:962-1053`)
B3. Resetting a pinned tab to its pinned URL → `resetPinnedTab` / `#resetTabToStoredState` replaces session history with a single entry for `_zenPinnedInitialState.entry` (index 0), clears `scroll` and `storage` (so SPA client routers and scroll offsets do not restore stale state), restores `zenStaticIcon || initialState.image`, applies via `SessionStore.setTabState`, and removes `zen-pinned-changed`. If `zen.pinned-tab-manager.restore-pinned-tabs-to-pinned-url` is `true`, resets all stored pinned tabs on startup. (`src/zen/tabs/ZenPinnedTabManager.mjs:85-93`, `src/zen/tabs/ZenPinnedTabManager.mjs:223-233`, `src/zen/tabs/ZenPinnedTabManager.mjs:456-495`)
B4. Reset-pin icon button click & Accel+click → clicking `.tab-reset-pin-button` resets the pinned tab to its stored URL and selects it. Holding `Accel` (Cmd on macOS, Ctrl on Windows/Linux) while clicking duplicates the navigated tab into an unpinned tab first, resets the pinned tab once `SSTabRestored` fires on the duplicate, and selects the pinned tab. Hovering `.tab-reset-pin-button` reveals the original icon and shifts the label up to show `.zen-tab-sublabel` (`zen-default-pinned`, switching live to `zen-default-pinned-cmd` while `Accel` is held). (`src/zen/tabs/ZenPinnedTabManager.mjs:118-133`, `src/zen/tabs/ZenPinnedTabManager.mjs:182-221`, `src/zen/tests/pinned/browser_pinned_reset_button.js:17-201`)
B5. Close shortcut (`cmd_close`) and middle-click behavior on pinned tabs → intercepts `cmd_close` (and middle-click `button === 1` on pinned tabs) according to `zen.pinned-tab-manager.close-shortcut-behavior` (default `reset-unload-switch`, fallback `"switch"`):
  - `close`: closes the pinned tab(s) with animation.
  - `reset-unload-switch` (default): unloads the tab (clearing `discarded`, closing any attached Glance preview with a 3 s fallback timeout, animating folder unload if active), blurs to another tab, and resets to the stored pinned URL.
  - `unload-switch`: unloads and switches away without resetting `zen-pinned-changed` or URL.
  - `reset-switch`: switches away and resets URL without unloading.
  - `switch`: switches away without unloading or resetting.
  - `reset`: resets URL while keeping the tab selected and loaded.
  When middle-clicking with `zen.pinned-tab-manager.wheel-close-if-pending` (`true`) and all targeted non-Essential pinned tabs are already `pending` (unloaded), escalates to `close`. Split View pinned tabs act on all tabs in the split group together. (`src/zen/tabs/ZenPinnedTabManager.mjs:171-180`, `src/zen/tabs/ZenPinnedTabManager.mjs:315-454`)
B6. Replacing pinned URL with current URL → `replacePinnedUrlWithCurrent` updates `_zenPinnedInitialState` from the tab's current entry across all windows, clears `zen-pinned-changed`, and shows toast `zen-pinned-tab-replaced`. (`src/zen/tabs/ZenPinnedTabManager.mjs:235-244`)
B7. Editing pinned URL (`cmd_zenEditPinnedUrl`) → prompts prefilled with `_zenPinnedInitialState.entry.url` (fallback current URI). Cancelling or entering an unchanged URL does nothing. Fixes scheme typos and missing schemes via `Services.uriFixup` (`FIXUP_FLAG_FIX_SCHEME_TYPOS`); invalid/blank input shows toast `zen-pinned-tab-url-invalid` and keeps prior state. Valid changes preserve `tab.zenStaticLabel` (clearing stale page title otherwise) and `tab.zenStaticIcon` (otherwise querying cached favicon, leaving image empty on miss/error), persist via `gZenWindowSync.setPinnedUrl`, reset the tab (so an active tab immediately navigates to the new URL), and show toast `zen-pinned-tab-url-edited`. (`src/zen/tabs/ZenPinnedTabManager.mjs:246-304`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:1330-1337`, `src/zen/tests/pinned/browser_pinned_edit_url.js:55-384`)
B8. Promoting pinned/folder tabs to Essentials and demoting from Essentials → `addToEssentials` checks `canEssentialBeAdded` (rejects Split View tabs, enforces `zen.tabs.essentials.max`, checks container match when `separate-essentials` is on), sets `zen-essential="true"`, removes `zen-workspace-id`, ungroups from any folder and moves into `getEssentialsSection(tab)` (pinning first if unpinned), sets `zenDefaultUserContextId="true"`, updates `--zen-essential-tab-icon`, switches Space if selected, and dispatches `TabAddedToEssentials`. `removeEssentials(tab, unpin = true)` removes `zen-essential`, assigns active Space ID, either unpins or prepends to `pinnedTabsContainer`, and dispatches `TabRemovedFromEssentials`. (`src/zen/tabs/ZenPinnedTabManager.mjs:511-616`, `src/zen/tests/pinned/browser_pinned_to_essential.js:6-68`)
B9. Restoring closed pinned and Essential tabs → restoring a closed pinned tab via Undo Close Tab restores it as pinned inside `.zen-workspace-pinned-tabs-section`; restoring a closed Essential tab restores `zen-essential` inside `.zen-essentials-container`. (`src/zen/tests/pinned/browser_issue_8726.js:18-84`)
B10. Tab context menu items for pinned & Essential tabs → inserts `Add to Essentials` (with `num/max` badge, hidden if already essential or Split View, disabled if `!canEssentialBeAdded`), `Remove from Essentials`, `Edit Title` (hidden on Essentials, when `zen.tabs.rename-tabs` is false, or when sidebar is collapsed), `Edit Icon` (opens emoji/SVG picker storing `tab.zenStaticIcon`), `Edit Pinned Page` submenu (`Edit URL`, `Replace Pinned URL with Current` disabled when already at pinned URL, truncated 64-char pinned URL display), and `Reset Pinned Tab`. Hides `Close Tab` and `Unpin Tab` on Essentials. (`src/zen/tabs/ZenPinnedTabManager.mjs:618-772`, `src/zen/tabs/ZenPinnedTabManager.mjs:992-1004`)
B11. Drag-and-drop between Normal, Pinned, and Essentials sections → dragging across sections converts tabs: into `.zen-essentials-container` calls `addToEssentials`; into `.zen-workspace-pinned-tabs-section` or `.zen-current-workspace-indicator` pins or demotes from Essentials without unpinning; into `.zen-workspace-normal-tabs-section` unpins or removes from Essentials. Renders `#zen-drag-indicator` (horizontal in expanded vertical lists, vertical in expanded Essentials grid) and triggers haptic feedback on target change. Dragging a tab into an empty Essentials container removes `zen-essentials-promo`. (`src/zen/tabs/ZenPinnedTabManager.mjs:775-960`, `src/zen/tabs/ZenPinnedTabManager.mjs:1055-1224`, `src/zen/tabs/ZenEssentialsPromo.mjs:50-68`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `zen.pinned-tab-manager.close-shortcut-behavior` | `"reset-unload-switch"` (`prefs/zen/workspaces.yaml:61-62`; fallback `"switch"` in `ZenPinnedTabManager.mjs:26`) | Action on `cmd_close` / middle-click on a pinned tab: `close`, `reset-unload-switch`, `unload-switch`, `reset-switch`, `switch`, or `reset`. |
| `zen.pinned-tab-manager.wheel-close-if-pending` | `true` (`prefs/zen/workspaces.yaml:52-53`) | Middle-clicking an already-unloaded (`pending`) non-Essential pinned tab closes it instead of keeping it. |
| `zen.pinned-tab-manager.restore-pinned-tabs-to-pinned-url` | `false` (`prefs/zen/workspaces.yaml:58-59`) | Resets all pinned tabs back to their canonical pinned URL on window startup. |
| `zen.pinned-tab-manager.debug` | `false` (`prefs/zen/workspaces.yaml:55-56`) | Enables verbose `[ZenPinnedTabManager]` console logging. |
| `zen.tabs.essentials.max` | `12` (`prefs/zen/zen.yaml:14-15`) | Maximum number of Essential tabs allowed. |
| `zen.tabs.open-pinned-in-new-tab` | `true` (`prefs/zen/zen.yaml:44-45`) | Controls opening cross-origin/external links from pinned tabs in a new tab. |
| `zen.theme.essentials-favicon-bg` | `true` (`prefs/zen/theme.yaml:17-18`) | Renders a blurred favicon backdrop (`blur(20px)`) behind selected Essential tabs. |

## Shortcuts

| Action | macOS | Windows/Linux | Source |
| --- | --- | --- | --- |
| Toggle pin tab | `Cmd+Shift+D` | `Ctrl+Shift+D` | `src/browser/base/content/zen-keysets.inc.xhtml:40` |
| Reset pinned tab | Unbound by default (`cmd_zenPinnedTabReset`) | Unbound by default (`cmd_zenPinnedTabReset`) | `src/browser/base/content/zen-keysets.inc.xhtml:41` |
| Close / unload pinned tab | `Cmd+W` (intercepts `cmd_close`) | `Ctrl+W` (intercepts `cmd_close`) | `src/zen/tabs/ZenPinnedTabManager.mjs:306-312` |
| Duplicate & reset pinned tab | `Cmd+Click` on reset-pin button | `Ctrl+Click` on reset-pin button | `src/zen/tabs/ZenPinnedTabManager.mjs:120-128` |

## Visual values

- Pinned tab reset button (`.tab-reset-button`): displays a horizontal minus bar (`--zen-tab-button-line-rotation: 0deg`, `--zen-tab-button-line-length: 12px`, `height: var(--zen-size-1-5)`), switching to an `X` (`45deg`, `15px`) when `zen.pinned-tab-manager.close-shortcut-behavior` is `"close"` (`src/zen/tabs/zen-tabs/vertical-tabs.css:979-1018`).
- Changed-URL reset-pin button (`.tab-reset-pin-button`): shown only when `[zen-pinned-changed="true"]:not([zen-essential])`; houses the original pinned favicon (`--zen-original-tab-icon`, `--size-item-small` square, `--zen-border-radius-4`) at `opacity: 0` until hovered, plus a `15deg`-tilted separator bar (`width: var(--zen-size-2-5)`, `height: var(--size-item-small)`, `--zen-tabs-reset-pin-separator-background`: `rgba(66, 61, 61, 0.3)` light / `var(--color-white-alpha-30)` dark) that fades to `opacity: 0` on hover (`src/zen/tabs/zen-tabs/vertical-tabs.css:678-714`, `src/zen/tabs/zen-tabs/vertical-tabs.css:1038-1076`, `src/zen/tokens/components/tabs.tokens.json:22-27`).
- Hovering `.tab-reset-pin-button`: hides `.tab-icon-image`, reveals original icon, translates `.tab-label` and `.zen-tab-sublabel` by `translateY(-6px)` with sublabel `opacity: var(--zen-opacity-60)` (`src/zen/tabs/zen-tabs/vertical-tabs.css:695-714`).
- Button hover/active backgrounds: `color-mix(in srgb, currentColor 10%, transparent)` on hover, `20%` on `:hover:active` (`src/zen/tabs/zen-tabs/vertical-tabs.css:1084-1094`).
- Essential tab tile (`.tabbrowser-tab[zen-essential="true"]`): `border-radius: var(--border-radius-medium)`, selected background `light-dark(rgba(255, 255, 255, 0.85), rgba(255, 255, 255, 0.2))`, unselected background `var(--zen-toolbar-element-bg)`, hover `light-dark(rgba(0, 0, 0, 0.1), var(--tab-background-color-selected))`, label and close/reset buttons hidden; selected blurred favicon backdrop `inset: -50%`, `filter: blur(20px)` (`src/zen/tabs/zen-tabs/vertical-tabs.css:1285-1345`).
- Drag indicator (`#zen-drag-indicator`): `2px` thickness (`--zen-drag-indicator-height`), `color-mix(in srgb, var(--zen-primary-color) 50%, light-dark(rgba(0, 0, 0, 0.85), rgba(255, 255, 255, 0.95)) 50%)`, with a `4px × 4px` end ring (`src/zen/tabs/zen-tabs/vertical-tabs.css:1388-1435`).
- Essentials drop promo (`zen-essentials-promo`): `border: 1px solid var(--zen-primary-color)`, `border-radius: var(--border-radius-medium)`, `40%` primary tint when hovered (`60%` + `1px dashed currentColor` when not `[dragover="true"]`), hidden in collapsed sidebar or unsynced windows (`src/zen/tabs/zen-essentials-promo.css:7-50`).

## Motion

- Close/reset button line morph (`.tab-close-button::before/::after`, `.tab-reset-button::before/::after`): `rotate 0.12s ease`, `width 0.12s ease` (disabled under `prefers-reduced-motion: reduce`), with `@starting-style` morphing between `0deg` minus and `±45deg` X (`src/zen/tabs/zen-tabs/vertical-tabs.css:998-1036`).
- Essentials promo background: `transition: background 0.1s` (`src/zen/tabs/zen-essentials-promo.css:18`).

## Platform differences

- **macOS**: `Accel` modifier is `Cmd` (`metaKey` checked alongside `getModifierState("Accel")` in `_onAccelKeyChange`), and `Services.zen.playHapticFeedback()` triggers native trackpad haptics during drag-over indicator snaps (`src/zen/tabs/ZenPinnedTabManager.mjs:188`, `src/zen/tabs/ZenPinnedTabManager.mjs:1222`).
- **Windows / Linux**: `Accel` modifier is `Ctrl`; haptic feedback is a no-op where unsupported.

## Firefox dependencies

- `SessionStore.getTabState` / `SessionStore.setTabState` + `TabStateCache.update` + `gBrowser.explicitUnloadTabs` (`src/zen/tabs/ZenPinnedTabManager.mjs:168`, `src/zen/tabs/ZenPinnedTabManager.mjs:386`, `src/zen/tabs/ZenPinnedTabManager.mjs:493`) → Chromium equivalent (guess): Open's tab state controller storing canonical `{ pinnedUrl, pinnedTitle, pinnedIcon, staticLabel, staticIcon }` on Tab identity, unloading via discarding/destroying `WebContents` while retaining Tab identity, and resetting by replacing `NavigationController` entry + clearing sessionStorage/scroll state on next load or reload.
- `Services.uriFixup.getFixupURIInfo(..., FIXUP_FLAG_FIX_SCHEME_TYPOS)` (`src/zen/tabs/ZenPinnedTabManager.mjs:274-277`) → Chromium equivalent (guess): `url_formatter::FixupURL()`.
- `PlacesUtils.favicons.getFaviconForPage` (`src/zen/tabs/ZenPinnedTabManager.mjs:298`) → Chromium equivalent (guess): `favicon::FaviconService::GetRawFaviconForPageURL`.
- `Services.zen.playHapticFeedback()` (`src/zen/tabs/ZenPinnedTabManager.mjs:1222`) → Chromium equivalent (guess): macOS `NSHapticFeedbackManager` call via platform UI helper.

## Parity scenarios

- `PINNED-S1`: Open `https://example.com/1`, pin it, then navigate to `https://example.com/2` → tab enters `zen-pinned-changed` state with original URL `https://example.com/1` stored; navigating to `https://example.com/1#section` clears `zen-pinned-changed`.
- `PINNED-S2`: With default `close-shortcut-behavior=reset-unload-switch`, trigger Close Tab on the navigated pinned tab → tab unloads (`pending`, not `discarded`), clears `zen-pinned-changed`, resets canonical entry to `https://example.com/1`, and switches active tab away.
- `PINNED-S3`: Repeat with `close-shortcut-behavior` set to `unload-switch`, `reset-switch`, `switch`, `reset`, and `close` → each matches its exact unload/reset/switch/remove matrix.
- `PINNED-S4`: Click reset-pin button on a navigated pinned tab → selects tab and resets URL to `https://example.com/1`; `Accel+click` duplicates navigated URL into an unpinned tab and resets the pinned tab.
- `PINNED-S5`: Edit pinned URL to `htps://example.org/typo` → auto-fixes to `https://example.org/typo`, navigates immediately if selected, preserves `zenStaticLabel`/`zenStaticIcon`, and survives session rebuild; blank input leaves state unchanged.
- `PINNED-S6`: Promote a pinned tab inside a Folder to Essentials → tab ungroups from folder, gets `zen-essential="true"`, loses `zen-workspace-id`, and moves into `.zen-essentials-container`; closing and running Undo Close Tab restores it as an Essential.
