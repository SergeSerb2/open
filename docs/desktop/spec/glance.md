# Glance

Source dirs: `src/zen/glance/`, `src/zen/common/actors/ZenContentHandlerChild.sys.mjs`, `src/zen/common/actors/ZenContentHandlerParent.sys.mjs`. Zen tests: 8 files (see ../zen-browser-tests.md#area-glance).

## Open Desktop: Peek

The rest of this file describes Zen. By decision 23, Open has one link preview, named **Peek**. Code names, action IDs and the `glance` fields of the protocol stay. Open differs from Zen as follows.

| Subject | Open |
| --- | --- |
| Shift+click | Opens a link in a Peek. Settings has a switch for it. |
| Second key | Option/Alt, Control or Command, or off (`glance.activation_modifiers`). |
| By itself | A plain click on a link in a pinned tab, an Essential or a Peek, when the link goes to another registrable domain. Settings has a switch for it. |
| Never | A form, a POST request, or a page that belongs in a tab: known sign-in hosts, OAuth and SAML paths and parameters, known payment hosts, and paths that start with `checkout`, `checkouts`, `pay`, `payment` or `payments`. This holds in both directions, so the way back from such a page stays in its tab too. The link then opens as it would without Peek. A Peek that is redirected to such a page gives the link back to its tab, or becomes a normal tab if the link had a target of its own. |
| Downloads | Alt+click saves the target of the link, as in Chromium, unless Alt is the second key. A plain link that turns out to be a download opens its Peek until the response comes; then the Peek goes away without Undo. |
| Stack | Up to 5. In a full stack the top page follows the link itself, also a link with a target of its own. The open Peeks move to another window with their source, and every Peek closes with it. |
| Close | One Escape closes the top Peek. "Peek closed" with Undo stays for 5 seconds. Until then the page is kept, muted, and Undo shows it again without a load. A page that asks before it closes stays until the answer; Undo is on offer after the page has closed, and loads its history again. Undo ends when the source closes, moves to another window or is unloaded. |
| Split | Works from an Essential too. The Essential stays in its place; a copy of its page takes the left pane. The other Peeks of the source close. |
| Sidebar | The favicon of the top Peek is a badge on the row of its source. |
| Opening | 200 ms. The page is laid out once at its final size and grows from the link as a transformed layer. Until its first paint the card has the page's background color, or the theme's; after 150 ms it shows the host name. |
| Closing | 150 ms, back to the link. A new command takes over from the current position. |
| Reduced motion | A 100 ms fade without movement. The page behind keeps its size. |

`Desktop/src/open/pane_motion.cc` holds the movement. `OpensPeek` in `link_route.cc` is the one rule for the triggers; `peek.cc` knows the pages that belong in a tab. `peek_stack.cc` owns the open and the dismissed Peeks of every tab and their order: everything that closes, moves or splits a Peek goes through it. The durations are our own choice.

## Behaviors

B1. Shift-clicking a link (configured by `zen.glance.activation-modifiers`, default `"shift"`, with click-drag jitter tolerance `<= 4px`), Shift-clicking a bookmark, or choosing "Open Link in Glance" from the page context menu → creates a preview tab nested inside the parent tab's `.tab-content` with `zen-glance-tab="true"` and shared `glance-id`, renders it centered at `80%` width and `100%` height inside `.browserSidebarContainer.zen-glance-overlay`, scales the parent container down to `0.97` at `0.3` opacity and sets `parentBrowserContainer.inert = true`, and shows floating close/expand/split buttons alongside the overlay. (`src/zen/glance/ZenGlanceManager.mjs:9`, `src/zen/glance/ZenGlanceManager.mjs:222-238`, `src/zen/glance/ZenGlanceManager.mjs:343-414`, `src/zen/glance/ZenGlanceManager.mjs:550-601`, `src/zen/glance/ZenGlanceManager.mjs:658-677`, `src/zen/glance/ZenGlanceManager.mjs:1521-1548`, `src/zen/glance/ZenGlanceManager.mjs:1985-2048`, `src/zen/common/actors/ZenContentHandlerChild.sys.mjs:21-25`, `src/zen/common/actors/ZenContentHandlerChild.sys.mjs:41`)
B2. Security validation on fresh Glance loads → refuses URLs that fail `checkLoadURIStrWithPrincipal(triggeringPrincipal, url)` or `javascript:` links when `browser.link.alternative_click.block_javascript` is `true` (existing-tab glances are exempt). (`src/zen/glance/ZenGlanceManager.mjs:527-541`, `src/zen/glance/ZenGlanceManager.mjs:578-580`, `src/zen/common/actors/ZenContentHandlerChild.sys.mjs:121-139`)
B3. Opening Glance from a window that hides the tabs toolbar (popup window or Little Open) → does not open a Glance overlay; instead opens the URL as a plain tab in a regular window (via `ZenLittleWindow.openInRegularWindow` for Little Open, or `window.openLinkIn(..., "tab")` for popups). (`src/zen/glance/ZenGlanceManager.mjs:551-564`, `src/zen/tests/glance/browser_glance_basic.js:15-51`)
B4. Clicking a cross-domain link (`http:`, `https:`, or `file:` whose host differs from the parent tab, or any link from an `about:` page) inside a pinned app/Essential tab when `zen.glance.open-essential-external-links` is `true` and the owner has no existing `glance-id` → automatically opens the newly created tab inside Glance anchored to that owner tab. (`src/zen/glance/ZenGlanceManager.mjs:1760-1853`)
B5. Context-menu "Search for ..." opening in a new tab when `zen.glance.enable-contextmenu-search` is `true` and the owner tab has no open Glance → opens the search result tab in Glance originating from `_lastClickPosition` (or `#tabbrowser-tabbox` center). (`src/zen/glance/ZenGlanceManager.mjs:2174-2232`)
B6. Pressing `Escape` inside Glance content (via `ZenContentHandlerChild`), clicking the backdrop outside `.browserStack`, invoking `cmd_zenGlanceClose`, or closing the Glance tab → checks `permitUnload()`; if triggered by `Escape` while a non-body element is focused (`hasFocused: true`) and no confirmation is pending, sets `waitconfirmation="true"` on the close button for `3000ms` (showing a red confirmation pill) and waits for a second press; otherwise animates Glance back to its recorded click rect, removes `glance-id` from the parent, selects the parent tab, and closes the Glance tab without triggering the "last unpinned tab closed" empty-tab fallback. (`src/zen/common/actors/ZenContentHandlerChild.sys.mjs:188-197`, `src/zen/glance/ZenGlanceManager.mjs:293-300`, `src/zen/glance/ZenGlanceManager.mjs:1111-1208`, `src/zen/glance/ZenGlanceManager.mjs:1449-1499`, `src/zen/tests/glance/browser_issue_14049.js:22-101`)
B7. Expanding Glance (`cmd_zenExpand`, `Cmd/Ctrl+O`, clicking the expand button, or entering DOM fullscreen `MozDOMFullscreen:Entered` inside the Glance browser) → promotes the Glance tab to a normal tab immediately after its parent tab, updates `zen-workspace-id` to the active Space, pins it into the parent's Folder if the parent is in a Folder and `zen.folders.owned-tabs-in-folder` is `true`, strips `zen-glance-tab` and `glance-id`, un-inerts the parent, deactivates any underlying Split View, and plays the expand pulse animation. (`src/zen/glance/ZenGlanceManager.mjs:1711-1721`, `src/zen/glance/ZenGlanceManager.mjs:1858-1978`, `src/zen/common/zen-sets.js:169-175`)
B8. Splitting Glance (`cmd_zenGlanceSplit` or clicking the split button) → promotes the Glance tab (`fullyOpenGlance({ forSplit: true })`, preserving Folder pinning when applicable) and splits it side-by-side (`"vsep"`) with its parent tab (ordering `[parent, glance]` when sidebar is on left, `[glance, parent]` when sidebar is on right), then plays `animateBrowserDrop` unless `gReduceMotion` is set. Disabled when the underlying split already has 4 tabs. (`src/zen/glance/ZenGlanceManager.mjs:2063-2104`, `src/zen/split-view/ZenViewSplitter.mjs:2920-2946`)
B9. Switching tabs while Glance is open → selecting another tab calls `quickCloseGlance()` to hide the Glance overlay without destroying the Glance tab; selecting the parent tab again (or the Glance tab directly) immediately re-shows the Glance overlay (`quickOpenGlance()`) with the Glance tab selected. Closing the parent tab also closes its attached Glance. (`src/zen/glance/ZenGlanceManager.mjs:1504-1704`, `src/zen/tests/glance/browser_glance_select_parent.js:1-28`)
B10. Application quit (`quit-application-requested`) → closes all open Glance tabs without animation so they are not persisted as orphaned Glance overlays (a vetoed quit leaves them live; window `unload` clears the map and removes the observer). (`src/zen/glance/ZenGlanceManager.mjs:308-333`)
B11. Detached Glance (`openDetachedGlance`) → opens a standalone non-tab `<browser>` overlay inside `#zen-glance-detached` on `#zen-main-app-wrapper` with only the close button (no expand or split buttons), optional `userContextId`, `disableglobalhistory="true"`, and a backdrop click handler that closes and destroys the browser after checking `permitUnload()`. (`src/zen/glance/ZenGlanceManager.mjs:73-206`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `zen.glance.enable-contextmenu-search` | `true` | Opens context-menu search-in-new-tab results in Glance (`prefs/zen/glance.yaml:5-6`, `src/zen/glance/ZenGlanceManager.mjs:2198-2203`). |
| `zen.glance.open-essential-external-links` | `true` | Opens cross-domain links clicked in pinned app/Essential tabs inside Glance (`prefs/zen/glance.yaml:8-9`, `src/zen/glance/ZenGlanceManager.mjs:209-214`, `src/zen/glance/ZenGlanceManager.mjs:1805-1816`). |
| `zen.glance.activation-modifiers` | `"shift"` | Modifier combination (`none`, `ctrl`, `alt`, `shift`, `meta`, `accel`, `+`-joined) for click-to-Glance on links and bookmarks (`prefs/zen/glance.yaml:11-12`, `src/zen/common/actors/ZenContentHandlerChild.sys.mjs:23-24`, `src/zen/glance/ZenGlanceManager.mjs:1986-1989`). |
| `zen.glance.animation-duration` | `400` | Base Glance open/close animation duration in milliseconds (`prefs/zen/glance.yaml:14-15`, `src/zen/glance/ZenGlanceManager.mjs:43-45`). |
| `zen.glance.deactivate-docshell-during-animation` | `false` | Temporarily sets `docShellIsActive = false` on the Glance browser during the open arc animation (`prefs/zen/glance.yaml:17-18`, `src/zen/glance/ZenGlanceManager.mjs:804-822`). |

## Shortcuts

| Action | macOS | Windows/Linux | Source |
| --- | --- | --- | --- |
| Open Link / Bookmark in Glance | `Shift+Click` (default) | `Shift+Click` (default) | `prefs/zen/glance.yaml:11-12`, `src/zen/common/actors/ZenContentHandlerChild.sys.mjs:22-25`, `src/zen/glance/ZenGlanceManager.mjs:1985-2000` |
| Expand Glance to Tab | `Cmd+O` | `Ctrl+O` | `src/browser/base/content/zen-keysets.inc.xhtml:39`, `src/zen/common/zen-sets.js:169-175` |
| Close Glance | `Escape` (twice within 3s if input focused) | `Escape` (twice within 3s if input focused) | `src/zen/common/actors/ZenContentHandlerChild.sys.mjs:188-197`, `src/zen/glance/ZenGlanceManager.mjs:1190-1208` |

## Visual values

- Overlay geometry: `.browserContainer` inside `.zen-glance-overlay` or `#zen-glance-detached` is `width: 80%`, `height: 100%`, centered (`margin: auto`) once `has-finished-animation="true"`, with `z-index: 1` (`#zen-glance-detached` has `position: fixed; inset: calc(var(--zen-element-separation) / 2); z-index: 100`) (`src/zen/glance/zen-glance.css:113-161`, `src/zen/glance/zen-glance.css:199-208`).
- Overlay surface and corners: `.browserStack` uses `box-shadow: var(--zen-big-shadow)`, `corner-shape: round`, `border-radius: calc(var(--zen-native-inner-radius) / var(--zen-squircle-value))`; `<browser>` background is `light-dark(#ffffff, #101010)` (`--zen-glance-browser-background`). In `:root[zen-no-padding="true"]`, background container sets `--zen-native-inner-radius: 6px; --zen-element-separation: 6px` while overlay sets `--zen-native-inner-radius: 0px` (`src/zen/glance/zen-glance.css:97-156`, `src/zen/common/styles/zen-tokens.css:263`).
- Parent background dim: scales to `0.97` (`GLANCE_BACKGROUND_SCALE`) and `opacity: 0.3` with `box-shadow: var(--zen-big-shadow)` (`src/zen/glance/ZenGlanceManager.mjs:9`, `src/zen/glance/ZenGlanceManager.mjs:663-664`, `src/zen/glance/zen-glance.css:102-104`).
- Action button column (`.zen-glance-sidebar-container`): positioned at `top: 15px` (`--zen-space-15`), `left: 100%` (or `right: 100%` when `zen-right-side="true"`), `z-index: 999`, `padding: 12px`, `gap: 12px`, `max-width: 56px` (`src/zen/glance/zen-glance.css:7-28`, `src/zen/common/styles/zen-tokens.css:24`, `src/zen/common/styles/zen-tokens.css:27`, `src/zen/common/styles/zen-tokens.css:73`).
- Action buttons: circular (`border-radius: var(--border-radius-circle)`), `width/height: var(--size-item-large)`, `padding: 8px`, background `color-mix(in srgb, light-dark(#1c1c1c, #e2e2e2) 96%, var(--zen-primary-color))`, hover `light-dark(#292929, #cccccc)` (`scale: 1.02`), active `scale: 0.98`, icon color `var(--zen-primary-color)`, shadow `0 0 12px 1px rgba(0, 0, 0, 0.07)` (`--zen-glance-button-shadow`), disabled icon `opacity: 0.5` (`src/zen/glance/zen-glance.css:29-66`, `src/zen/common/styles/zen-tokens.css:260-266`).
- Close confirmation state (`.zen-glance-sidebar-close[waitconfirmation]`): pill expands to fit label up to `max-width: 4rem` (`--zen-glance-close-confirm-label-max-width`) with `margin-left: 8px`, `background: rgb(220, 53, 69)` (`--zen-glance-close-button-background`), white text/icon (`src/zen/glance/zen-glance.css:68-94`, `src/zen/common/styles/zen-tokens.css:262`, `src/zen/common/styles/zen-tokens.css:269`).

## Motion

- Opening arc: 90-step quadratic parabolic arc (`MAX_ARC_HEIGHT = 30px`, `ARC_HEIGHT_RATIO = 0.4`, capped at `60%` of available vertical space, arcing toward whichever vertical side has more room) from clicked element center/bounds to centered `80% × 100%` overlay, driven by a softened spring (`GLANCE_OPEN_BOUNCE = 0.2`, `settleStretch = 2.2`, `settleOvershoot = 0.5`, `settleBlend = 0.35`) calibrated to `zen.glance.animation-duration` (`400ms`), `easing: "ease-in-out"` (`0ms` in test mode) (`src/zen/glance/ZenGlanceManager.mjs:10`, `src/zen/glance/ZenGlanceManager.mjs:37-45`, `src/zen/glance/ZenGlanceManager.mjs:811-817`, `src/zen/glance/ZenGlanceManager.mjs:836-1061`).
- Element snapshot cross-fade: captures clicked element via `drawSnapshot`, places it under `.browserStack`, and fades `.browserStack` opacity `[0, 1]` over `duration / 4` (`100ms`) `ease-in-out` (`src/zen/glance/ZenGlanceManager.mjs:476-501`, `src/zen/glance/ZenGlanceManager.mjs:787-800`).
- Parent background dim/restore: spring `scaleX/scaleY: [1, 0.97]`, `opacity: [1, 0.3]` (`bounce: 0.2`) on open; reverse spring `[0.97, 1]` / `[0.3, 1]` over `duration / 1.5` (`~267ms`) on close (`src/zen/glance/ZenGlanceManager.mjs:658-677`, `src/zen/glance/ZenGlanceManager.mjs:1307-1325`).
- Sidebar action buttons entrance/exit: spring `opacity: [0, 1]`, `x: [±20px, 0]` (`200ms`, delay `duration - 200ms`); exit spring `opacity: [1, 0]` (`120ms`, `bounce: 0.25`, `fill: "forwards"`) (`src/zen/glance/ZenGlanceManager.mjs:449-467`, `src/zen/glance/ZenGlanceManager.mjs:1262-1275`).
- Closing arc & fade: 90-step reverse arc with `1 - (1 - t)^6` easing over `zen.glance.animation-duration` (`400ms`, `ease-out`); `.browserStack` fades opacity to `0` over `0.15s ease-in-out` (`src/zen/glance/ZenGlanceManager.mjs:896-898`, `src/zen/glance/ZenGlanceManager.mjs:1354-1358`, `src/zen/glance/zen-glance.css:167-172`).
- Expand to full tab: `scale: [1, 1.005, 1]` over `250ms ease-in-out` on `.browserSidebarContainer` (skipped when `gReduceMotion`) (`src/zen/glance/ZenGlanceManager.mjs:1912-1918`, `src/zen/glance/ZenGlanceManager.mjs:1957-1978`).
- Button hover & confirmation expand: `background 0.05s ease`, `scale 0.05s ease`; close confirm label `max-width 0.2s ease`, `margin-left 0.2s ease` (`src/zen/glance/zen-glance.css:33-35`, `src/zen/glance/zen-glance.css:75-77`).

## Platform differences

- Modifier mapping: `accel` resolves to `meta` (`Cmd`) on macOS and `ctrl` (`Ctrl`) on Windows/Linux for `zen.glance.activation-modifiers` and `cmd_zenExpand` (`Cmd+O` vs `Ctrl+O`) (`src/zen/glance/ZenGlanceManager.mjs:2010`, `src/zen/common/actors/ZenContentHandlerChild.sys.mjs:37`, `src/browser/base/content/zen-keysets.inc.xhtml:39`).
- No other OS-specific layout or animation differences in Glance source.

## Firefox dependencies

- Nested XUL `<tab zen-glance-tab>` inside parent tab's `.tab-content` and `gBrowser.AsyncTabSwitcher` state management (`src/zen/glance/ZenGlanceManager.mjs:392-395`, `src/zen/glance/ZenGlanceManager.mjs:1451-1456`) → Chromium equivalent: Open Desktop tab model records a `glanceParentTabId` link on a real tab ID and renders the Glance child badge inside the parent sidebar row while keeping both `WebContents` alive (`Visibility::VISIBLE`) in a stacked overlay view (guess).
- `window.browsingContext.currentWindowGlobal.drawSnapshot` + `OffscreenCanvas` for click-origin preview (`src/zen/glance/ZenGlanceManager.mjs:494-500`, `src/zen/glance/ZenGlanceManager.mjs:1277-1288`) → Chromium equivalent: `RenderWidgetHostView::CopyFromSurface` cropped to the clicked anchor rect (guess).
- `browser.permitUnload()` (`beforeunload` check before closing Glance) (`src/zen/glance/ZenGlanceManager.mjs:174`, `src/zen/glance/ZenGlanceManager.mjs:1177-1180`) → Chromium equivalent: `WebContents::NeedToFireBeforeUnloadOrUnloadEvents()` / `DispatchBeforeUnload` via `WebContentsDelegate` (guess).
- `JSWindowActor` (`ZenContentHandlerChild`) for link rect recording, modifier-click interception, and `Escape` key forwarding with `activeElement` focus check (`src/zen/common/actors/ZenContentHandlerChild.sys.mjs:141-197`) → Chromium equivalent: preload script or renderer observer communicating link rect, modifier clicks, and `Escape` + focus state over Mojo IPC to browser process (guess).

## Parity scenarios

- GLANCE-S1: Open tab `urlA`, trigger Glance for `urlB` → assert Glance overlay active (`80%` width), Glance tab linked to parent tab, parent container `inert = true` and dimmed, and `urlB` loaded. Optional capture: Glance overlay centered over dimmed parent with 3 side action buttons.
- GLANCE-S2: While Glance is open with an `<input>` focused inside Glance content, press `Escape` once → assert Glance stays open and close button enters confirmation state (`waitconfirmation`); press `Escape` again within `3000ms` → assert Glance closes and parent tab is selected.
- GLANCE-S3: Open Glance on a pinned tab when no other unpinned tabs exist → close Glance → assert pinned parent tab is re-selected and no blank/empty tab is opened.
- GLANCE-S4: Open Glance, then invoke `cmd_zenExpand` (`Cmd/Ctrl+O`) → assert Glance overlay ends, Glance tab becomes a standalone tab after its parent in the active Space, and parent is no longer `inert`.
- GLANCE-S5: Open Glance, then invoke `cmd_zenGlanceSplit` → assert Glance promotes and enters a `"vsep"` split view with its parent tab.
- GLANCE-S6: Open Glance on tab A, switch to tab B → assert Glance overlay hides; switch back to tab A → assert Glance overlay re-opens with the Glance tab selected.
- GLANCE-S7: Trigger Glance from a popup window or Little Open → assert no Glance overlay opens in the popup/Little Open and a normal tab opens in a regular browser window.
- GLANCE-S8: Attempt to open Glance to a disallowed `file://` URL from an `http://` triggering principal → assert rejected and no Glance tab created.
