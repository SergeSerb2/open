# Little Open

Source dirs: `src/zen/little-window/`, `src/zen/common/ZenPreloadedScripts.js`, `src/zen/common/actors/ZenContentHandlerChild.sys.mjs`. Zen tests: 9 files (see ../zen-browser-tests.md#area-little_window).

Note: Zen's UI calls this feature "Little Zen"; in Open Desktop all user-visible text uses **Little Open** per `docs/desktop/GLOSSARY.md` and `docs/desktop/GOAL.md`.

## Open Desktop: differences

The rest of this file describes Zen. By decision 24, Open differs as follows.

| Subject | Open |
| --- | --- |
| An open URL | A URL that is already open in the same Profile and container is shown where it is: first in a Little window, then in a tab. It is not loaded again. Tabs in locked Spaces do not count. |
| Without a URL | The address field opens at 490 x 66, 20 points from the top right corner of the screen's work area. The global shortcut follows the chord of `new-little-window`. |
| With a page | 1185 x 832 by default, at least 360 x 240, and the last size after that. The window grows left and down from the field. |
| Profile | The window can move its page to another Profile. It asks first, because the page can look different there. |
| Not yet | Automatic archiving. |

## Behaviors

B1. Opening Little Open with a URL (via external app link by default, `Cmd+Option+N` / `Alt+L` followed by navigation, or `Cmd+Option+Click` / `Ctrl+Alt+Click` on a link) → opens an unsynced chrome window (`zen-little-window="true"`, `_zenStartupSyncFlag = "unsynced"`, `persist="none"`) sized to the last remembered size (`1200 × 800` default, minimum `400 × 300`, stored in XULStore), centered on the mouse pointer clamped to the pointer display's available bounds (or screen center if `atPointer` is `false`), and inheriting the opener's container (`userContextId`). (`src/zen/little-window/ZenLittleWindow.sys.mjs:19-70`, `src/zen/little-window/ZenLittleWindow.sys.mjs:106-229`, `src/zen/common/ZenPreloadedScripts.js:35-46`)
B2. Opening Little Open without a URL (via global shortcut `cmd_zenNewLittleWindow` or menu) → starts in URL-bar-only mode (`zen-little-window-urlbar-only="true"`) initially hidden at `680 × 66` px; runs an empty URL bar search, waits for query and placeholder settlement, resizes vertically to fit `#urlbar` (centered using at least `320px` reference height), and then shows and focuses the window. ResizeObserver continuously tracks `#urlbar` height while results change. (`src/zen/little-window/ZenLittleWindow.sys.mjs:23-24`, `src/zen/little-window/ZenLittleWindow.sys.mjs:132-134`, `src/zen/little-window/ZenLittleWindow.sys.mjs:150-152`, `src/zen/little-window/ZenLittleWindowChrome.mjs:35`, `src/zen/little-window/ZenLittleWindowChrome.mjs:79-91`, `src/zen/little-window/ZenLittleWindowChrome.mjs:407-446`, `src/zen/little-window/ZenLittleWindowChrome.mjs:520-548`, `src/zen/little-window/ZenLittleWindowChrome.mjs:643-665`)
B3. Dismissing a URL-bar-only Little Open (`Escape`, closing the URL bar view, clicking the URL bar close button, or blurring `#urlbar` input without navigating) → hides and closes the window and returns focus to the previously active external application if `_zenReturnsToPreviousApplication` is set. (`src/zen/little-window/ZenLittleWindowChrome.mjs:457-505`, `src/zen/little-window/ZenLittleWindowChrome.mjs:750-772`, `src/zen/tests/little_window/browser_little_window_urlbar_only.js:83-108`)
B4. Navigating from a URL-bar-only Little Open (top-level non-blank navigation) → exits URL-bar-only mode (`zen-little-window-expanding="true"`), removes fixed URL bar constraints, resizes to the remembered Little Open size centered on the previous position clamped to screen bounds, and shows the full Little Open chrome and intro banner (if not dismissed). When `zen.little-window.urlbar-opens-new-window` is `true` (default on Linux GTK), spawns a fresh full Little Open window for the URL and closes the URL-bar-only window once initialized. (`src/zen/little-window/ZenLittleWindowChrome.mjs:677-744`, `prefs/zen/little-window.yaml:12-14`)
B5. Minimal chrome and disabled commands → hides the vertical sidebar (`#navigator-toolbox`), splitter, bookmarks toolbar, app menu button, overflow button, all nav-bar buttons except `#back-button` (hidden when disabled) and `#urlbar-container`; centers the URL text dynamically via `--zen-little-window-address-inset`; disables toolbar customization, Compact Mode, sidebar toggle, and tabs-on-right commands. (`src/zen/little-window/ZenLittleWindowChrome.mjs:37-44`, `src/zen/little-window/ZenLittleWindowChrome.mjs:98-101`, `src/zen/little-window/ZenLittleWindowChrome.mjs:132-152`, `src/zen/little-window/zen-little-window.css:7-17`, `src/zen/little-window/zen-little-window.css:76-116`)
B6. "Open in Space" control and `cmd_zenExpand` (`Cmd/Ctrl+O`) → displays `#zen-little-window-open-in-space` showing the active Space name (middle-truncated with ellipsis to max `12` graphemes using `Intl.Segmenter`) plus its shortcut badge and a Space picker dropdown. Activating it (or `Cmd/Ctrl+O`) adopts all non-empty, non-Glance tabs of Little Open into the chosen Space of the first synced regular window (opening a synced window if none exists), selects the active tab, marks `zenDefaultUserContextId` when matching the Space container, focuses the regular window, and closes Little Open without returning to the previous app. (`src/zen/little-window/ZenLittleWindow.sys.mjs:237-339`, `src/zen/little-window/ZenLittleWindowChrome.mjs:787-895`, `src/zen/common/zen-sets.js:169-175`)
B7. Container switcher pill (`#zen-little-window-container`) → sits inside the URL bar input container (hidden while URL bar is expanded or on empty tab), shows the current tab's container icon/name/color (or default profile label), and opens a container menu that updates the Little Open default container and reopens the current tab in the selected container. (`src/zen/little-window/ZenLittleWindowChrome.mjs:899-1000`, `src/zen/little-window/zen-little-window.css:118-121`)
B8. New tabs, Split View, and Glance inside Little Open → links with `target="_blank"` or new tabs opened inside Little Open remain in Little Open (tabs stay hidden); Split View is disallowed (`canSplit` is `false`); Glance requests open as regular tabs in a regular browser window instead. (`src/zen/glance/ZenGlanceManager.mjs:551-560`, `src/zen/tests/little_window/browser_little_window_new_tabs.js:16-99`)
B9. Session persistence exclusion → Little Open windows are never saved in `SessionStore` active windows or closed-window reopen history. Window size is remembered separately on `unload` (only when resized in normal non-urlbar-only state). (`src/browser/components/sessionstore/SessionStore-sys-mjs.patch:84`, `src/zen/little-window/ZenLittleWindowChrome.mjs:304-322`, `src/zen/tests/little_window/browser_little_window_session.js:10-26`)
B10. External application links → default Space routing external route is `"little-window"`, so links from other apps (including CLI `-url` and links arriving before any regular window finishes starting) open in Little Open with `fromAnotherApplication: true` and return focus to the caller app on close unless another browser window was activated first. (`src/zen/little-window/ZenLittleWindow.sys.mjs:135-137`, `src/zen/little-window/ZenLittleWindow.sys.mjs:171-172`, `src/zen/little-window/ZenLittleWindowChrome.mjs:470-487`, `src/zen/tests/little_window/browser_little_window_external_links.js:21-128`)
B11. Inline download cards → watches downloads whose originating `browsingContextId` belongs to this Little Open window, displaying bottom overlay cards (`#zen-little-window-downloads`) with a conic-gradient progress ring, filename, status/source host, click-to-reveal folder on completion, and close/cancel button. (`src/zen/little-window/ZenLittleWindowChrome.mjs:154-284`)
B12. First-run intro card & global-shortcut notice → shows a dismissible `#zen-little-window-intro` banner (with prettified close shortcut) until `zen.little-window.intro-dismissed` is set `true`; when opened from another app via global shortcut, shows a URL bar notification allowing the user to disable `zen.keyboard.global-shortcuts.enabled` or dismiss `zen.little-window.global-shortcut-notice-dismissed`. (`src/zen/little-window/ZenLittleWindowChrome.mjs:324-357`, `src/zen/little-window/ZenLittleWindowChrome.mjs:555-603`)
B13. Window title branding → overrides `gBrowser.getWindowTitleForBrowser` so the window title appends the localized Little Open title instead of the main brand suffix. (`src/zen/little-window/ZenLittleWindowChrome.mjs:286-302`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `zen.little-window.link-activation-method` | `"accel+alt"` | Modifier combination to open a clicked link directly in Little Open (`prefs/zen/little-window.yaml:5-6`, `src/zen/common/actors/ZenContentHandlerChild.sys.mjs:31-33`). |
| `zen.little-window.float-over-fullscreen` | `true` (macOS only) | Sets `macfloatsoverfullscreen="true"` when the active macOS Space is fullscreen so Little Open floats over fullscreen apps (`prefs/zen/little-window.yaml:8-10`, `src/zen/common/ZenPreloadedScripts.js:47-53`). |
| `zen.little-window.urlbar-opens-new-window` | `true` on GTK, `false` elsewhere | Replaces a URL-bar-only Little Open with a newly created full Little Open window upon navigation instead of resizing in place (`prefs/zen/little-window.yaml:12-14`, `src/zen/little-window/ZenLittleWindowChrome.mjs:700-708`). |
| `zen.little-window.intro-dismissed` | `false` (runtime) | Suppresses the top-right Little Open intro card once dismissed (`src/zen/little-window/ZenLittleWindowChrome.mjs:30`, `src/zen/little-window/ZenLittleWindowChrome.mjs:325`). |
| `zen.little-window.global-shortcut-notice-dismissed` | `false` (runtime) | Suppresses the global-shortcut URL bar notice once dismissed (`src/zen/little-window/ZenLittleWindowChrome.mjs:562-577`). |

## Shortcuts

| Action | macOS | Windows/Linux | Source |
| --- | --- | --- | --- |
| New Little Open (Global) | `Cmd+Option+N` | `Alt+L` | `src/browser/base/content/zen-keysets.inc.xhtml:44-50` |
| Open Link in Little Open | `Cmd+Option+Click` | `Ctrl+Alt+Click` | `prefs/zen/little-window.yaml:5-6`, `src/zen/common/actors/ZenContentHandlerChild.sys.mjs:31-33` |
| Promote Little Open to Space | `Cmd+O` | `Ctrl+O` | `src/browser/base/content/zen-keysets.inc.xhtml:39`, `src/zen/common/zen-sets.js:169-175` |
| Dismiss URL-bar-only Little Open | `Escape` | `Escape` | `src/zen/tests/little_window/browser_little_window_urlbar_only.js:90` |

## Visual values

- Default window geometry: full Little Open `1200 × 800` px (min `400 × 300` px); URL-bar-only `680 × 66` px (vertical centering floor `320px`) (`src/zen/little-window/ZenLittleWindow.sys.mjs:21-26`, `src/zen/little-window/ZenLittleWindowChrome.mjs:35`).
- Top toolbar & URL bar: `--zen-toolbar-height: calc(34px + 12px)` (`46px`), `#nav-bar` gap `6px` (`2px` when window buttons not reversed), padding-inline `6px`; `.urlbar-background` `border-radius: 10px`, URL bar loading progress bar height `4px` at `bottom: 2px` (`src/zen/little-window/zen-little-window.css:35-74`, `src/zen/little-window/zen-little-window.css:124-133`).
- Container pill (`#zen-little-window-container`): height `calc(var(--urlbar-height) - 10px)`, padding `0 8px`, gap `5px`, `border-radius: 5px`, font-size `0.85em`, weight `500`, icon `14px × 14px`, background `color-mix(in srgb, light-dark(#ffffff, rgba(255, 255, 255, 0.12)) 90%, currentColor)` (`src/zen/little-window/zen-little-window.css:155-181`, `src/zen/common/styles/zen-tokens.css:323`).
- "Open in Space" split button (`#zen-little-window-open-in-space`): height `calc(var(--urlbar-height) + 2px)`, `border: 1px solid color-mix(in srgb, currentColor 10%, transparent)`, `border-radius: 10px`, background `light-dark(#fdfdff, #050627)`, text `light-dark(#000000, #ffffff)`, muted label `light-dark(#7e7e7f, #828393)`, bold Space name `light-dark(#924400, #ffead1)`, shortcut badge `0.85em`, `padding: 2px 5px`, `border-radius: 5px`, color `light-dark(#757576, #8b8c9a)`, background `light-dark(#eaeaec, #171834)`, dropdown arrow `10px × 10px` at `opacity: 0.3` (`src/zen/little-window/zen-little-window.css:188-270`, `src/zen/common/styles/zen-tokens.css:324-331`).
- Intro card (`#zen-little-window-intro`): `position: absolute; top: 8px; inset-inline-end: 8px; z-index: 10`, width `300px`, padding `12px 14px`, `border-radius: 8px`, background `var(--zen-primary-color)`, color `white`, title `14px` semibold, description `13px` at `opacity: 0.8` (`src/zen/little-window/zen-little-window.css:272-295`, `src/zen/common/styles/zen-tokens.css:334`).
- Download cards (`#zen-little-window-downloads`, `.zen-little-window-download`): `position: absolute; bottom: 8px; inset-inline: 8px; z-index: 10`, card width `260px`, padding `10px 12px`, `border-radius: 12px`, background `var(--zen-colors-tertiary)`, shadow `0 0 6px 2px rgba(0, 0, 0, 0.1)`, progress ring `36px × 36px` conic-gradient with `3px`/`2px` ring mask around `22px × 22px` icon (`src/zen/little-window/zen-little-window.css:310-390`, `src/zen/common/styles/zen-tokens.css:144`, `src/zen/common/styles/zen-tokens.css:335`).
- URL-bar-only mode: `#urlbar[open][zen-floating-urlbar="true"]` sets `--urlbar-container-height: 66px`, removes border/outline/shadow/backdrop-filter, hides `#browser` (`opacity: 0`), locks window min/max width & height to `--zen-little-window-urlbar-width`/`height` (`src/zen/little-window/zen-little-window.css:405-487`).

## Motion

- URL text shift during loading: `.urlbar-input` uses `transition: translate 0.2s ease-in-out`, shifting up `-3px` (`--zen-space-3`) while `#zen-loading-progress-bar` is present (`src/zen/little-window/zen-little-window.css:105-110`).
- macOS window open animation: non-urlbar-only Little Open sets `macanimationtype="alert"` for native macOS alert-style pop-in (`src/zen/common/ZenPreloadedScripts.js:43-45`).

## Platform differences

- macOS:
  - Global shortcut defaults to `Cmd+Option+N` (vs `Alt+L` on Windows/Linux) (`src/browser/base/content/zen-keysets.inc.xhtml:44-50`).
  - Sets `macanimationtype="alert"` for page-loaded windows and `macfloatsoverfullscreen="true"` when `zen.little-window.float-over-fullscreen` is `true` and the active macOS Space is fullscreen (`src/zen/common/ZenPreloadedScripts.js:43-53`).
  - Zooming/fullscreening (`ZenWindowWillZoom`) while in a fullscreen macOS Space intercepts fullscreen and promotes the Little Open window into a Space (`openInSpace()`) instead (`src/zen/little-window/ZenLittleWindowChrome.mjs:774-785`).
  - Native `Services.zen.returnToPreviousApplication()` reactivates the calling macOS app (`src/zen/toolkit/common/cocoa/ZenPreviousApplication.mm`).
  - "Open in Space" sits on the trailing side of the navbar (away from left traffic-light buttons) (`src/zen/little-window/ZenLittleWindowChrome.mjs:821-828`).
- Windows:
  - "Open in Space" sits on the leading side of the navbar (away from right caption buttons) with the spaces dropdown prepended (`src/zen/little-window/ZenLittleWindowChrome.mjs:821-826`).
  - Uses `ZenPointerPosition.cpp` (Windows) and `ZenGlobalShortcutsWin.cpp` for pointer placement and global `Alt+L`.
- Linux (GTK):
  - `zen.little-window.urlbar-opens-new-window` defaults to `true`, replacing the URL-bar-only window with a new regular Little Open window on navigation rather than resizing in place (`prefs/zen/little-window.yaml:12-14`).
  - Does not set `max-height` on `#main-window[zen-little-window-urlbar-only]` (`@media not (-moz-platform: linux)`) and applies `border-radius: env(-moz-gtk-csd-titlebar-radius)` when GTK CSD transparency is available (`src/zen/little-window/zen-little-window.css:410-412`, `src/zen/little-window/zen-little-window.css:482-487`).

## Firefox dependencies

- `BrowserWindowTracker.openWindow` + `nsIWritablePropertyBag2` window arguments (`zen-little-window`, `zen-little-window-urlbar-only`) (`src/zen/little-window/ZenLittleWindow.sys.mjs:128-168`) → Chromium equivalent: a dedicated `Browser::TYPE_POPUP` or custom `OpenLittleWindow` `Browser` subclass initialized with a `LittleWindowParams` struct (unsynced, excluded from session restore) (guess).
- `Services.zen.getPointerPosition`, `Services.zen.isActiveSpaceFullScreen`, `Services.zen.returnToPreviousApplication`, and native global shortcuts (`ZenGlobalShortcuts*`) (`src/zen/little-window/ZenLittleWindow.sys.mjs:191`, `src/zen/common/ZenPreloadedScripts.js:50`, `src/zen/little-window/ZenLittleWindowChrome.mjs:477`) → Chromium equivalent: `display::Screen::GetCursorScreenPoint()` + `GetDisplayNearestPoint()`, native macOS `NSWindowCollectionBehaviorMoveToActiveSpace` / `FullScreenAuxiliary` + `NSRunningApplication::activateWithOptions`, and `ui::GlobalAcceleratorListener` (guess).
- `gBrowser.adoptTab` across windows (`src/zen/little-window/ZenLittleWindow.sys.mjs:293-296`) → Chromium equivalent: detaching `std::unique_ptr<content::WebContents>` from Little Open's `TabStripModel` and inserting it into the target synced window's Space tab list (guess).
- `Downloads.getList(Downloads.ALL)` filtered by `browsingContextId` (`src/zen/little-window/ZenLittleWindowChrome.mjs:155-188`) → Chromium equivalent: `content::DownloadManager::Observer` matching `content::DownloadItemUtils::GetWebContents(item)` against Little Open's tab list (guess).

## Parity scenarios

- LITTLE_WINDOW-S1: Open Little Open without URL via automation socket → assert `isUrlbarOnly` is `true`, window width `680`, height matches `#urlbar`, centered on display; submit `https://example.com` → assert `isUrlbarOnly` becomes `false`, window grows to `1200 × 800`, and "Open in Space" button is visible. Optional capture: URL-bar-only popup and expanded Little Open window.
- LITTLE_WINDOW-S2: Open Little Open without URL, press `Escape` (or blur URL bar) → assert Little Open window closes cleanly without creating tabs in regular windows.
- LITTLE_WINDOW-S3: Open Little Open with `urlA`, open a second link (`target="_blank"`) inside it → assert both tabs stay inside Little Open, sidebar remains hidden, and regular window tab count is unchanged.
- LITTLE_WINDOW-S4: Trigger `openInSpace(spaceId)` (`Cmd/Ctrl+O`) on Little Open with 2 tabs → assert both tabs move into the target Space of the regular synced window with the active tab selected and Little Open closes.
- LITTLE_WINDOW-S5: Open Little Open with a URL, flush session state, and close Little Open → assert neither active session windows nor closed-window history includes the Little Open window.
- LITTLE_WINDOW-S6: Switch container in Little Open's container pill → assert active tab reopens in the chosen container and the pill label/color updates.
- LITTLE_WINDOW-S7: Simulate external link arrival (`-url`) while default external route is `"little-window"` → assert link opens in a new Little Open window rather than the regular window.
