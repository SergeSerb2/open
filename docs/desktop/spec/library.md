# Library

Source dirs: `src/zen/library/`, `src/zen/common/styles/zen-library-widget.css`, `src/zen/common/styles/zen-library-media-preview.css`, `prefs/zen/library.yaml`. Zen tests: 10 files (see [../zen-browser-tests.md#area-library](../zen-browser-tests.md#area-library)).

## Behaviors

B1. Toggling the Library (`Option/Alt+Shift+L`, clicking `#zen-library-button`, or calling `ZenLibrary.toggle(tab?)`) while `zen.library.enabled` is true and tabs toolbar is not hidden → slides the `<zen-library>` drawer in from the sidebar edge with a spring animation while translating `#zen-appcontent-wrapper` aside and fading/scaling `#navigator-toolbox` (or sliding it out in Compact Mode). Calling `toggle(tab)` opens that tab if closed, switches to it if open on another tab, or closes Library if already open on that tab. (`src/zen/library/ZenLibrary.mjs:238-299,506-539`)
B2. Rapidly toggling Library mid-animation → each request increments a monotonic `#animation` counter, cancels any in-flight spring, and ignores stale updates/completions from overtaken requests. (`src/zen/library/ZenLibrary.mjs:75-77,548-621`, `src/zen/tests/library/browser_library_rapid_toggle.js`)
B3. Opening Library past progress `0.6` when the sidebar edge overlaps window controls (left side on macOS / Linux non-Windows-styled; right side outside Compact Mode for Windows-styled buttons) → clones window buttons in place (`.zen-library-window-buttons-clone`) and reparents the live buttons into `#zen-library-header`, restoring them when progress drops below `0.6`. (`src/zen/library/ZenLibrary.mjs:241-243,294-298,320-325,408-453`)
B4. Keeping Library open → closes the address bar view, disables `cmd_zenToggleSidebar` and `cmd_zenToggleTabsOnRight` until closed, closes Library automatically when a new tab opens (unless wrapped in `keepOpenWhile`), and closes on `Escape` unless the active section consumes `onEscape()` or focus is inside a non-search control within `<zen-library>`. (`src/zen/library/ZenLibrary.mjs:850-907,976-1025`, `src/zen/tests/library/browser_library_toggle_sidebar_width.js:21-46`)
B5. Leaving Library closed for `30,000 ms` → schedules idle cleanup (`requestIdleCallback`, `2,000 ms` timeout) that unmounts section content and resets mounted sections to only `activeTab` to reclaim memory. (`src/zen/library/ZenLibrary.mjs:39-40,477-504,950`)
B6. Listing rail sections → normal windows expose 6 sections (`space-routing`, `media`, `downloads`, `boosts`, `spaces`, `history`); private windows omit `space-routing` and `spaces`. Selecting a tab persists `zen.library.last-tab`. (`src/zen/library/ZenLibrary.mjs:101-118,216-224`)
B7. Customizing visible rail tabs → clicking the footer paintbrush button (`#zen-library-customize-button`) enters `customizing` mode, showing all sections with add/remove (`+` / `×`) buttons; hides/restores IDs in `zen.library.hidden-tabs` while enforcing at least 1 visible tab (`sections.length - hidden.size >= 2`), switches away if the active tab is hidden, and exits customize mode when Library closes. (`src/zen/library/ZenLibrary.mjs:126-179,581-583,1156-1181`)
B8. Right-clicking a rail tab → shows section-specific `tabMenu` actions (e.g. Media "Turn off") plus a separator and "Open legacy Library" item if `Section.legacyLibraryView` is defined (such as Downloads). (`src/zen/library/ZenLibrary.mjs:335-395`)
B9. Swiping past the first Space (left sidebar) or last Space (right sidebar) when edge swipe actions are enabled → drives `ZenLibrary.startSwipe` / `swipeProgress` / `stopSwipe` with exponential rubber-banding (`DAMPING_DIMENSION = 0.2`, `RUBBER_BAND_CONSTANT = 0.08`, `LIBRARY_SWIPE_FULL = 0.8`) and settles via spring animation. (`src/zen/library/ZenLibrary.mjs:636-783`)
B10. History section → queries Places visits up to `120` days old with sort options (`date`, `site`, `mostvisited`, `lastvisited`), supports toggling to Recently Closed Tabs persisted in `zen.library.history.closed-tabs` (live-updated on `sessionstore-closed-objects-changed`), supports search filtering, Forget Site dialog, and time-range history clearing. (`src/zen/library/sections/ZenLibraryHistorySection.mjs:46-49,115-155,258-259,342,372-416`)
B11. Downloads section & Sidebar Footer Download Stack widget (`#zen-library-button`) → lists session downloads (ignoring Little Open downloads), displays live transfer speed (`MB/s` or `KB/s`, hidden when paused or `speed === 0`), supports file-type and time filters, click-to-open / click-while-downloading to toggle `launchWhenSucceeded`, unblock confirmation, retry, drag-out as `application/x-moz-file` + `text/uri-list` with haptic feedback, and context menu (Pause/Resume/Retry, Show in Folder, Go to Download Page, Copy Link, Delete File, Remove from History, Clear Preview). Hovering `#zen-library-button` pops up the 4 most recent downloads (`ENTRIES = 4`, close delay `200 ms`), flies the circular progress badge from the button to the tracked row (preferring the last pending/paused download), and synchronizes unread/seen badge state across same-privacy windows. (`src/zen/library/ZenLibraryWidget.sys.mjs:27-774`, `src/zen/library/sections/ZenLibraryDownloadsSection.mjs:51-663`, `src/zen/tests/library/browser_library_download_badge_windows.js:38-179`, `src/zen/tests/library/browser_library_download_speed.js:46-239`)
B12. Media section & Preview overlay → gated behind opt-in pref `zen.library.media.enabled` (default `false`); scans configured folders (`zen.library.media.folders`, default `downloads,documents,pictures`; supports `downloads`, `documents`, `desktop`, `pictures`, `music`, `videos`) off the main thread via `nsIZenLibraryFiles.ScanMedia` with limits `MAX_DEPTH = 2`, `MAX_FOLDERS = 60`, `MAX_ITEMS = 300`, skipping dotfiles, symlinks, and dotted bundle folders (e.g. `.app`), flagging Windows cloud placeholders (`FILE_ATTRIBUTE_OFFLINE` / `RECALL_ON_OPEN` / `RECALL_ON_DATA_ACCESS`), and sorting newest first; clicking an item opens `ZenLibraryMediaPreview` lightbox with prev/next navigation, file open button, and morph transition. (`src/zen/library/sections/ZenLibraryMediaSection.mjs:28-75`, `src/zen/library/nsZenLibraryFiles.cpp:104-278`, `src/zen/library/ZenLibraryMediaPreview.mjs:23-210`)
B13. Boosts section → lists saved site Boosts across domains, filters by search query, toggles active state live on `zen-boosts-update` / `zen-boosts-active-change`, and clicking opens the target site in a detached Glance preview (`openDetachedGlance`) with its Boost editor. (`src/zen/library/sections/ZenLibraryBoostsSection.mjs:14-184`)
B14. Spaces section & cross-Space Drag and Drop → displays live-mirrored cards of every Space's tab strip (tagged with `zen-library-copy`), updates on tab/folder/gradient events, supports drag-and-drop of tabs/folders/splits within and across Spaces (with edge auto-scroll at `48px` edge, `12px` step) via `ZenLibraryDragAndDrop`, and expanding a collapsed folder inside a Space card mirrors the first-expand state accurately. (`src/zen/library/sections/ZenLibrarySpacesSection.mjs:20-45`, `src/zen/library/ZenLibraryDragAndDrop.mjs:5-296`, `src/zen/tests/library/browser_library_spaces_refresh.js`, `src/zen/tests/library/browser_library_folder_first_expand.js`)
B15. Space Routing section → embeds management of URL-to-Space routing rules directly inside the Library drawer. (`src/zen/library/sections/ZenLibrarySpaceRoutingSection.mjs`, `src/zen/tests/library/browser_library_space_routing.js`)

### Changes in Open

- `Command+Shift+L` (macOS) or `Ctrl+Shift+L` opens and closes the Library ([DECISIONS.md](../DECISIONS.md), row 25).
- The rail has an Archive section between Spaces and History. Private windows do not show it. See [archive.md](archive.md).
- The right-click menu of a rail tab is a native menu, the same path as tab menus.

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `zen.library.enabled` | `true` | Enables Library drawer and `#zen-library-button` toolbar widget (`prefs/zen/library.yaml:5-6`). |
| `zen.library.last-tab` | `"history"` | Remembers last active Library section ID (`prefs/zen/library.yaml:8-9`, `src/zen/library/ZenLibrary.mjs:37,116`). |
| `zen.library.hidden-tabs` | `""` | Comma-separated section IDs hidden from the Library rail (`prefs/zen/library.yaml:11-12`, `src/zen/library/ZenLibrary.mjs:38,126-134`). |
| `zen.library.history.closed-tabs` | `false` | Toggles History section between browsing history and recently closed tabs (`prefs/zen/library.yaml:14-15`). |
| `zen.library.media.enabled` | `false` | Opt-in gate for scanning local OS folders in Media section (`prefs/zen/library.yaml:17-18`). |
| `zen.library.media.folders` | `"downloads,documents,pictures"` | Comma-separated folder keys scanned by Media section (`prefs/zen/library.yaml:20-21`). |

## Shortcuts

| Action | macOS | Windows/Linux | Source |
| --- | --- | --- | --- |
| Toggle Library (`zen-library-toggle`) | `Option+Shift+L` | `Alt+Shift+L` | `src/browser/base/content/zen-keysets.inc.xhtml:38` |
| Close open Library (when focus not in inner non-search control) | `Escape` | `Escape` | `src/zen/library/ZenLibrary.mjs:1000-1025` |

## Visual values

- Drawer geometry: `position: absolute; top: 0; bottom: 0; left: 0` (or `right: 0` when `zen-right-side="true"`), `width: clamp(418px, var(--zen-library-content-width, 0px), 95vw)`, `z-index: 9`, `--zen-library-radius: 12px` (`src/zen/library/zen-library.css:14-25,48-51`, `src/zen/common/styles/zen-tokens.css:286`).
- Rail (`#zen-library-side`): `min-width: 110px`, subtle linear-gradient overlay `rgba(255, 255, 255, 0.08)`, shadow `9px 0 17px rgba(0, 0, 0, 0.04)` (mirrored `-9px` on right side) (`src/zen/library/zen-library.css:37-60`, `src/zen/common/styles/zen-tokens.css:287,297-298`).
- Footer Download Stack widget: button sprite `20px × 20px` (36 frames), circular progress badge `25px` (`--zen-size-25`) with SVG `viewBox="0 0 31 31"`, circle `r="14"`, progress stroke `4px`, list `z-index: 3`, each row `height: var(--zen-size-52)`, `border-radius: var(--zen-border-radius-16)`, action button `28px` (`src/zen/library/ZenLibraryWidget.sys.mjs:31-40`, `src/zen/common/styles/zen-library-widget.css:22,171-248,341-342`).
- Media Preview lightbox: `z-index: 3`, panel width `min(78vw, 1100px)`, `border-radius: var(--zen-border-radius-18)`, shadow `0 24px 60px rgba(0, 0, 0, 0.45)`, stage height `min(64vh, 620px)`, media `border-radius: 8px`, file icon `128px`, backdrop `light-dark(var(--color-white-alpha-50), var(--color-black-alpha-50))`, panel bg `light-dark(#f5f5f5, #1c1c1c)` (`src/zen/common/styles/zen-tokens.css:288-290,305,315-317`, `src/zen/common/styles/zen-library-media-preview.css:8-103`).

## Motion

- Drawer open/close spring: `gZenUIManager.motion.animate` spring with `stiffness: 720`, `damping: 47`, `mass: 1.2` driving `openProgress` (`0 ↔ 1`), simultaneously translating Library (`-100% * (1 - p)`), translating web content (`p * webOffset`), scaling/fading sidebar toolbox (`scale: 1 - min(1, 3p) * 0.04`, `opacity: 1 - min(1, 3p)`) or sliding it offscreen in Compact Mode (`src/zen/library/ZenLibrary.mjs:259-291,605-620`).
- Drawer width change between sections: `transition: width 0.3s cubic-bezier(.36, .06, 0, .94)` when open and not transitioning (`src/zen/library/zen-library.css:77-79`).
- Library button icon sprite: `zen-library-sprite-hover` `0.35s steps(36, jump-none) forwards`, `zen-library-sprite-unhover` `0.3s steps(36, jump-none)` (disabled under `prefers-reduced-motion: reduce`) (`src/zen/common/styles/zen-library-widget.css:43-50`).
- Download stack open/close & badge flight: `--zen-library-open-duration: 0.3s`, `--zen-library-open-easing: cubic-bezier(0.22, 1, 0.36, 1)`, entry spring easing `linear(0, 0.34 12%, 0.7 24%, 0.93 38%, 1.03 55%, 1)`, new-download badge pulse `0.4s ease` (`src/zen/common/styles/zen-library-widget.css:10-12,62,73`).
- Media preview morph: `250ms` (`MORPH_MS = 250`) with `cubic-bezier(0.22, 1, 0.36, 1)`, `HANDOVER = 0.3`, `CHROME_OUT = 0.25`, decode waits `400ms` (image) / `900ms` (video) (`src/zen/library/ZenLibraryMediaPreview.mjs:24-34`).

## Platform differences

- **macOS**: Videos media folder defaults to `~/Movies` instead of `~/Videos` (`src/zen/library/sections/ZenLibraryMediaSection.mjs:37`); window buttons are adopted into `#zen-library-header` when sidebar is on the left (`ZenLibrary.mjs:320-325`); bundle directories with `.` in name are skipped during media scan (`nsZenLibraryFiles.cpp:178-184`); haptic feedback fires on download drag-start (`ZenLibraryWidget.sys.mjs:390`).
- **Windows**: `IsPathCloudPlaceholder` inspects Win32 `GetFileAttributesW` for `FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS` so OneDrive/cloud-only files are not recalled during media thumbnailing (`src/zen/library/nsZenLibraryFiles.cpp:104-116`); Windows-styled buttons are adopted only when sidebar is on the right outside Compact Mode (`ZenLibrary.mjs:320-325`).
- **Linux**: Videos folder defaults to `~/Videos`; `IsPathCloudPlaceholder` returns `false`; window-button adoption follows `isWindowsStyledButtons` (CSD placement).

## Firefox dependencies

- **Lit / `MozLitElement` + XUL `<menupopup>` / `toolbarbutton`** (`src/zen/library/ZenLibrary.mjs`) → Open Desktop shared UI drawer component (WebUI or Views overlay) with native/custom context menus.
- **Firefox `PlacesUtils` / `PlacesQuery` & `SessionStore.getClosedTabData`** (`ZenLibraryHistorySection.mjs`) → Chromium `history::HistoryService` + `sessions::TabRestoreService`.
- **Firefox `Downloads.getList` / `DownloadsCommon`** (`ZenLibraryDownloadsSection.mjs`, `ZenLibraryWidget.sys.mjs`) → Chromium `content::DownloadManager` + `DownloadItem::Observer` (with `DownloadItem::GetCurrentSpeed()`, `SetOpenWhenComplete()`, `ShowDownloadInShell()`).
- **XPCOM `nsIZenLibraryFiles` background scanner** (`nsZenLibraryFiles.cpp`) → Chromium `base::ThreadPool::PostTask` (`base::MayBlock()`) directory enumerator with Win32 attribute checks and macOS bundle skipping.
- **`moz-icon://` file icons & `application/x-moz-file` native file drag** → Chromium `IconManager` (OS file-type icons) + `ui::OSExchangeData::SetFilename()` for dragging downloaded/media files to external apps.

## Parity scenarios

- LIBRARY-S1: Trigger `toggle_library` (`Option/Alt+Shift+L`) → state reports `library.open=true`, `library.progress=1`, `cmd_zenToggleSidebar` disabled; trigger `toggle_library` again → `library.open=false`, `library.progress=0`, `cmd_zenToggleSidebar` re-enabled. Capture point: Library drawer open on History tab.
- LIBRARY-S2: Trigger `toggle_library("downloads")` twice rapidly (within 50 ms) → final state settles cleanly (`transitioning=false`, `open=false` or consistent with last request) with no stuck transforms on content wrapper or sidebar.
- LIBRARY-S3: Enter Library customize mode, hide `"boosts"` and attempt to hide all remaining tabs → `hidden_tabs` includes `"boosts"`, last remaining tab cannot be hidden, closing Library exits customize mode.
- LIBRARY-S4: Start an active download (`speed > 0`) and a paused download → footer Library button shows badge with progress arc; hover button → 4-entry download stack opens showing speed in `MB/s` or `KB/s` for active download and no `/s` for paused download; clear downloads → badge disappears in all windows.
- LIBRARY-S5: Toggle `library.history.closed-tabs=true` after closing a tab → closed tab appears in History section with its title and icon; clicking restores it.
- LIBRARY-S6: Enable `library.media.enabled=true` pointing at a test folder containing an image, a video, a dotfile, and a symlink → Media section lists image and video sorted newest-first while excluding dotfile and symlink; clicking image opens preview lightbox.
- LIBRARY-S7: Open Library Spaces section with two Spaces, drag a tab from Space 1 card into Space 2 card → tab moves to Space 2 in live window state and Space card updates immediately.
