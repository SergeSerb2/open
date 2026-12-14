# Window Sync

Source dirs: `src/zen/sessionstore/ZenWindowSync.sys.mjs`, `src/zen/sessionstore/ZenSessionManager.sys.mjs`, `src/zen/common/styles/zen-browser-container.css`. Zen tests: 8 files (see ../zen-browser-tests.md#area-window_sync).

## Behaviors

B1. Synced vs unsynced window creation (`browser-window-before-show`) → normal non-private browser windows attach `gZenWindowSync` and listen to the full sync event set (`TabOpen`, `TabClose`, `TabSelect`, `TabMove`, `TabPinned`, `TabUnpinned`, `TabAddedToEssentials`, `TabRemovedFromEssentials`, `TabHide`, `TabShow`, `TabGroupCreate/Update/Removed/Moved`, `TabUngrouped`, `ZenTabIconChanged`, `ZenTabLabelChanged`, `ZenSplitViewTabsSplit`, `ZenTabRemovedFromSplit`, `SSWindowClosing`, `focus`). Windows marked `_zenStartupSyncFlag = "unsynced"` (Little Open, `cmd_zenNewNavigatorUnsynced`, or new windows when `zen.window-sync.prefer-unsynced-windows` or `zen.window-sync.open-link-in-new-unsynced-window` applies) receive `zen-unsynced-window="true"` and only track `TabOpen` for ID assignment. Private windows force `"synced"` flag so they stay isolated under `privateWindowOrDisabled`. (`src/zen/sessionstore/ZenWindowSync.sys.mjs:46-78`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:212-273`, `src/browser/modules/BrowserWindowTracker-sys-mjs.patch:25`, `src/browser/modules/URILoadingHelper-sys-mjs.patch:9`)
B2. Opening a tab in a synced window (`on_TabOpen`) → assigns a unique sync ID (`${Date.now()}-${uuid}`) and marks `_zenContentsVisible = true` on the originating tab, then mirrors a lazy `about:blank` placeholder tab with the same `id`, `userContextId`, `zenDefaultUserContextId`, icon, label, Space, and position in every other synced window (skipped for unpinned tabs when `zen.window-sync.sync-only-pinned-tabs` is `true`, and skipped for Library preview copies via `isLibraryCopy`). (`src/zen/sessionstore/ZenWindowSync.sys.mjs:338-345`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:401-403`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:1443-1485`)
B3. Single live page per tab via docShell swap (`on_TabSelect`, `on_focus`) → serialized through `#swapQueue` (preventing concurrent swaps on the same tab via `#inflightSwapTabs`). When a focused window selects a tab whose `_zenContentsVisible` is false, locates the other window holding `_zenContentsVisible = true` for that tab ID, captures a full-viewport snapshot (`drawSnapshot` → `OffscreenCanvas` PNG object URL) onto the departing window as an `<img>` (`.zen-pseudo-browser-image`) while setting `zen-pseudo-hidden="true"` on its `<browser>`, swaps docShells via `swapBrowsersAndCloseOther(..., false)` plus permanent keys and progress listeners, clears transient attributes (`muted`, `soundplaying`, `sharing`, `pictureinpicture`, `busy`) from the placeholder, loads `about:blank` into the departing placeholder, removes any pseudo image on the receiving tab, and restores focus. When switching away from a tab (or split group) that another window currently has selected, proactively swaps the live contents back to that other window. (`src/zen/sessionstore/ZenWindowSync.sys.mjs:780-1116`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:1195-1248`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:1597-1624`)
B4. Process-mismatch and same-window swap guards (`#canSwapBrowsers`) → refuses to swap when either tab lacks `linkedBrowser`, both tabs belong to the same window, or `isRemoteBrowser` differs (chrome vs content process). (`src/zen/sessionstore/ZenWindowSync.sys.mjs:887-915`)
B5. Syncing icons, labels, visibility, pinning, Essentials, and moves → icon (`ZenTabIconChanged`) and label (`ZenTabLabelChanged`) propagate only from the window where `_zenContentsVisible` is true (`zenStaticIcon`, `zenStaticLabel`, Live Folder sublabels). Moves (`TabMove`, `TabGroupMoved`) synchronize `zen-workspace-id`, pinned/Essential state, folder membership, and exact sibling order across all synced windows; if the active tab in another window moves to a different Space, that window selects its `_emptyTab`. Pinning stores canonical `_zenPinnedInitialState` (`{ entry: { url, title }, image }`) across all windows; unpinning deletes it (and in `sync-only-pinned-tabs` mode, pinning opens the mirror tab while unpinning closes it in other windows). (`src/zen/sessionstore/ZenWindowSync.sys.mjs:536-772`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:1301-1355`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:1487-1577`)
B6. Syncing Folders, tab groups, and Split Views → `TabGroupCreate`, `TabGroupUpdate`, `TabGroupRemoved` replicate Folders (including Live Folders) and tab groups by matching `id` across all synced windows (ignoring `zen-workspace-collapsible-pins`). `ZenSplitViewTabsSplit` and `ZenTabRemovedFromSplit` mirror split groups (`splitTabs` with `groupFetchId`) and removals across all synced windows, then enqueue a visibility swap for the active window. (`src/zen/sessionstore/ZenWindowSync.sys.mjs:1677-1808`)
B7. Closing a tab (`on_TabClose`) → removes the matching tab ID from every other synced window (unsplitting first if in a split view). (`src/zen/sessionstore/ZenWindowSync.sys.mjs:1579-1595`)
B8. Closing a synced window (`on_SSWindowClosing` + `on_WindowCloseAndBrowserFlushed`) → marks `_zenClosingWindow = true`, removes listeners, and synchronously swaps every tab with `_zenContentsVisible = true` into the most recent remaining synced window (recording `permanentKey` mappings in `#swapedTabsEntriesForWC` so `TabStateCache` and tab title finalize once browsers flush). (`src/zen/sessionstore/ZenWindowSync.sys.mjs:1146-1187`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:1626-1675`)
B9. Moving an unsynced window's tabs into a synced Space (`moveTabsToSyncedWorkspace`) → adopts all non-empty tabs into the target Space of `firstSyncedWindow` (or promotes the selected tab into a new forced-synced window if none exists), closes the unsynced window, and switches to that Space. (`src/zen/sessionstore/ZenWindowSync.sys.mjs:1375-1420`)
B10. Re-entrancy and event serialization → non-instant events are serialized via `#eventHandlingContext.lastHandlerPromise` per originating window; events fired on other windows while an originating window's sync operation is in flight are skipped to prevent sync loops. (`src/zen/sessionstore/ZenWindowSync.sys.mjs:98-102`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:417-445`)
B11. Session collection deduplication (`ZenSessionManager.sys.mjs`) → when saving sidebar state across multiple synced windows, prefers `_zenIsActiveTab` copies and never lets a blank `about:blank` placeholder overwrite a real loaded tab entry for the same `zenSyncId`. (`src/zen/sessionstore/ZenSessionManager.sys.mjs:771-828`, `src/zen/tests/window_sync/browser_collect_tab_state.js:1-45`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `zen.window-sync.enabled` | `true` | Enables syncing Spaces, tabs, Folders, and Split Views across regular browser windows (`prefs/zen/window-sync.yaml:5-6`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:27-32`). |
| `zen.window-sync.log` | `false` | Enables `ZenWindowSync:` debug console logging (`prefs/zen/window-sync.yaml:8-9`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:39-44`). |
| `zen.window-sync.prefer-unsynced-windows` | `false` | Makes newly opened browser windows unsynced by default (`prefs/zen/window-sync.yaml:11-12`, `src/browser/modules/BrowserWindowTracker-sys-mjs.patch:25`). |
| `zen.window-sync.open-link-in-new-unsynced-window` | `true` | Opens "Open Link in New Window" links in an unsynced window instead of a synced window (`prefs/zen/window-sync.yaml:14-15`, `src/browser/modules/URILoadingHelper-sys-mjs.patch:9`). |
| `zen.window-sync.sync-only-pinned-tabs` | `false` | Restricts window sync to pinned/Essential tabs only; unpinned tabs stay local per window (`prefs/zen/window-sync.yaml:17-18`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:33-38`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:1455-1457`). |

## Shortcuts

| Action | macOS | Windows/Linux | Source |
| --- | --- | --- | --- |
| New Unsynced Window | `Cmd+Shift+N` | `Ctrl+Shift+N` | `src/browser/base/content/zen-keysets.inc.xhtml:43`, `src/zen/common/zen-sets.js:163-164` |

## Visual values

- Departed-tab placeholder image (`.zen-pseudo-browser-image`): `position: absolute; inset: 0; width: 100%; height: 100%; transform: scale(1); opacity: 0.4` (`--zen-opacity-40`), `pointer-events: none; z-index: 2` (`src/zen/common/styles/zen-browser-container.css:62-71`, `src/zen/common/styles/zen-tokens.css:122`).
- Hidden swapped placeholder browser (`browser[zen-pseudo-hidden="true"]`): `-moz-subtree-hidden-only-visually: 1` (`src/zen/common/styles/zen-browser-container.css:73-75`).

## Motion

- Synced tab move animation: calls `gBrowser.tabContainer.tabDragAndDrop.handle_drop_transition(...)` in sibling windows to reuse the sidebar's tab-reorder drop transition (`src/zen/sessionstore/ZenWindowSync.sys.mjs:741-750`).
- No separate CSS animation on `.zen-pseudo-browser-image` (instant swap to dimmed `0.4` opacity static snapshot).

## Platform differences

- None in `ZenWindowSync.sys.mjs`; modifier key for New Unsynced Window maps `accel` to `Cmd` on macOS and `Ctrl` on Windows/Linux (`src/browser/base/content/zen-keysets.inc.xhtml:43`).

## Firefox dependencies

- `gBrowser.swapBrowsersAndCloseOther(ourTab, otherTab, false)` + manual `permanentKey` and `nsIWebProgressListener` transfer (`src/zen/sessionstore/ZenWindowSync.sys.mjs:840-998`) → Chromium equivalent: Open Desktop's shared Tab identity model keeps one live `content::WebContents` owned by a profile-level `TabRegistry` and reparents its `views::WebView` host between window content containers on focus/selection without duplicating `WebContents` (guess).
- `browser.drawSnapshot` + `OffscreenCanvas` for `.zen-pseudo-browser-image` (`src/zen/sessionstore/ZenWindowSync.sys.mjs:1059-1102`) → Chromium equivalent: `RenderWidgetHostView::CopyFromSurface` painted into a `views::ImageView` at `0.4` opacity inside the inactive window's content slot while the `WebContents` is hosted in the active window (guess).
- `SessionStore` / `TabStateCache` / `TabStateFlusher` (`src/zen/sessionstore/ZenWindowSync.sys.mjs:1270-1319`, `src/zen/sessionstore/ZenWindowSync.sys.mjs:1640-1675`) → Chromium equivalent: profile-level session store reading directly from `TabRegistry` so a single authoritative navigation history exists per Tab identity regardless of which window currently displays it (guess).

## Parity scenarios

- WINDOW_SYNC-S1: Open 2 synced windows (W1, W2), open a tab `urlA` in W1 → assert W2 creates a mirrored tab with the same Tab identity ID, label, and icon, while only W1 holds the live `WebContents`.
- WINDOW_SYNC-S2: Focus W2 and select the mirrored tab `urlA` → assert live `WebContents` moves to W2 (preserving DOM/scroll/form state without reload) and W1 displays the dimmed `0.4` opacity snapshot placeholder. Optional capture: W1 placeholder beside W2 live tab.
- WINDOW_SYNC-S3: Close W2 while W2 holds the live `WebContents` of `urlA` → assert live `WebContents` transfers back to W1 before W2 finishes closing, with no reload or history loss.
- WINDOW_SYNC-S4: Create a Folder, move a tab into it, rename the tab, and pin it in W1 → assert W2 mirrors the Folder, tab position, label, and pinned initial state identically.
- WINDOW_SYNC-S5: Split 2 tabs in W1 → assert W2 mirrors the split group; unsplit 1 tab in W2 → assert W1 unsplits it.
- WINDOW_SYNC-S6: Open an unsynced window (`Cmd/Ctrl+Shift+N`) → assert opening tabs in W1 does not mirror to the unsynced window, and invoking `moveTabsToSyncedWorkspace` transfers its tabs to W1 and closes the unsynced window.
- WINDOW_SYNC-S7: Enable `zen.window-sync.sync-only-pinned-tabs = true` → open an unpinned tab in W1 (assert not mirrored to W2), then pin it (assert mirrored to W2), then unpin it (assert removed from W2).
