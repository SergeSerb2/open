# Keyboard shortcuts

Source dirs: `src/zen/kbs/`, `src/browser/base/content/zen-keysets.inc.xhtml`, `src/browser/base/content/zen-commands.inc.xhtml`, `src/browser/base/content/browser-sets-inc-xhtml.patch`, `src/browser/components/customkeys/`, `src/dom/events/GlobalKeyListener-cpp.patch`, `src/dom/ipc/BrowserParent-cpp.patch`, `src/dom/xul/nsXULElement-cpp.patch`, `src/toolkit/modules/ShortcutUtils-sys-mjs.patch`, `src/external-patches/firefox/open_settings_shortcut.patch`, `prefs/zen/static.yaml`. Zen tests: 4 files (see [../zen-browser-tests.md#area-kbs](../zen-browser-tests.md#area-kbs)).

## Behaviors

B1. Loading a browser window → registers all Zen `<key>` elements in `#zenKeyset` (appended after Firefox's `#mainKeyset`), applies default website-conflict policy attributes (`zen-website-conflict-default`), attaches a `ZenShortcutBlocked` listener, and runs one-time migration of legacy `zen-keyboard-shortcuts.json` into `customKeys.json`. (`src/browser/base/content/browser-sets-inc-xhtml.patch:69`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:299-304`, `src/browser/components/customkeys/CustomKeys-sys-mjs.patch:63`)
B2. Opening `about:keyboard` (or the Shortcuts pane in Settings) → `ZenKeyboardShortcuts.addKeys` prepends four Zen categories—Spaces (merged with the `#zen-spaces-menubar` menu group), Tabs, Split View, and Layout—ahead of Firefox's standard categories, with localized titles and formatted shortcuts. (`src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:111-157,413-447`, `src/browser/components/customkeys/CustomKeysParent-sys-mjs.patch:22-25`, `src/zen/tests/kbs/browser_about_keyboard.js:42-95`)
B3. Customizing, clearing, or resetting any shortcut → persists bindings (`modifiers`, `key`, `keycode`, and `zen-website-conflict`) in `<profile>/customKeys.json` via `CustomKeys`, updates `<key>` elements across all open windows, removes `data-l10n-id` on customized keys so l10n does not overwrite them, and refreshes global hotkeys when `<keyset>` attributes change. (`src/browser/components/customkeys/CustomKeys-sys-mjs.patch:20-28,53-60,75-126`, `src/dom/xul/nsXULElement-cpp.patch:17`)
B4. Resolving shortcut conflicts with web pages (when `zen.keyboard.shortcuts.override-page-shortcuts` is true) → every shortcut has a three-state conflict policy: `"zen"` (browser wins; treated as `reserved="true"` in `GlobalKeyListener` so pages cannot intercept it), `"website"` (page wins silently when it calls `preventDefault()`), or `"ask"` (first press goes to page, dispatches `ZenShortcutBlocked` to chrome, and shows a 3,000 ms toast naming the shortcut and action; pressing the same shortcut again within 3,000 ms hides the toast and executes the browser command). (`src/zen/kbs/ZenBlockedShortcuts.cpp:61-150`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:41-106,306-393`, `src/dom/events/GlobalKeyListener-cpp.patch:18,34`, `src/zen/tests/kbs/browser_blocked_shortcuts.js:108-120`)
B5. Page suppresses a `keypress` reply event in the content process (e.g. `Ctrl+Enter`) → `BrowserParent` forwards it to `ZenBlockedShortcuts::OnKeyPressSuppressedByContent`, which re-dispatches a synthetic system-group event in the parent so the `"ask"` / `"zen"` conflict handler still triggers. (`src/dom/ipc/BrowserParent-cpp.patch:18`, `src/zen/kbs/ZenBlockedShortcuts.cpp:112-136`)
B6. Checking conflict editability → shortcuts whose `<key>` element carries `reserved="true"` (such as close tab / close window) report `isConflictLocked === true` and cannot be yielded to web pages; unnamed alias `<key>` elements inherit the conflict policy of a named `<key>` sharing the same `command`. (`src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:401-404`, `src/zen/kbs/ZenBlockedShortcuts.cpp:34-59`)
B7. Checking overridability of a content-prevented key event → `ZenBlockedShortcuts::IsOverridable` only acts on trusted, non-repeat `keydown`/`keypress` events carrying at least one of Control, Alt, or Meta. (`src/zen/kbs/ZenBlockedShortcuts.cpp:61-72`)
B8. Registering system-wide global hotkeys (`<key global="true">`, currently `zen-new-little-window`) on macOS and Windows while `zen.keyboard.global-shortcuts.enabled` is true → `ZenGlobalShortcuts` scans attached chrome `<keyset>`s, skips disabled keys/commands and keys lacking Ctrl/Alt/Meta (or running in Browser Toolbox), deduplicates combinations across windows, registers them with the OS, and re-syncs when keys are customized or the pref toggles. (`src/zen/kbs/ZenGlobalShortcuts.cpp:65-284`, `prefs/zen/static.yaml:11-16`)
B9. Pressing a registered global hotkey while another app has focus → dispatches to the main thread (`OnHotKey` → `Fire`), prefers the active window's live executable `<key>` (falling back to the last live window), invokes `PlatformWillRunKey()` (on Windows, calls `SetForegroundWindow` on a hidden `WS_EX_TOOLWINDOW` so newly created windows can foreground without raising existing Zen windows), and dispatches the XUL command. (`src/zen/kbs/ZenGlobalShortcuts.cpp:287-340`, `src/zen/kbs/windows/ZenGlobalShortcutsWin.cpp:111-119`)
B10. Migrating legacy `zen-keyboard-shortcuts.json` on first run → reads user customizations, normalizes modifiers (`ctrl`/`control` → `accel` on Win/Linux or `control` on macOS; `meta` → `accel` on macOS, ignored on Windows), skips internal keys, keys already in `customKeys.json`, and bindings equal to defaults; defers DevTools keys until their keyset mounts via a `MutationObserver`, clears `zen.keyboard.shortcuts.version`, and deletes the legacy file. (`src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:169-268,554-647`, `src/zen/tests/kbs/browser_legacy_migration.js:44-230`)
B11. Triggering `zen-copy-url` (`Cmd/Ctrl+Shift+C`) or `zen-copy-url-markdown` (`Cmd/Ctrl+Shift+Alt+C`) → strips tracking query parameters when `privacy.query_stripping.strip_on_share.enabled` is true, copies one URL (or newline-separated URLs for all multi-selected tabs) or `[Title](URL)`, and still copies non-shareable `about:` URLs when alone. (`src/zen/tests/kbs/browser_zen_keys.js:241-325`)
B12. Looking up a shortcut label for display (e.g., command palette rows) → `getShortcutDisplayFromCommand` finds the first non-disabled `<key command="...">` with a `key` or `keycode` and formats it via `ShortcutUtils.prettifyShortcut`. (`src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:286-297`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `zen.keyboard.global-shortcuts.enabled` | `true` (macOS & Windows only) | Enables OS-level global hotkey registration for `<key global="true">` elements (`prefs/zen/static.yaml:11-16`). |
| `zen.keyboard.shortcuts.override-page-shortcuts` | `true` | Enables Zen's website-shortcut conflict policy (`zen` / `website` / `ask` double-press override) (`prefs/zen/static.yaml:18-22`, `src/zen/kbs/ZenBlockedShortcuts.cpp:62,139`). |
| `zen.keyboard.shortcuts.version` | *(legacy, cleared on migration)* | Cleared once `zen-keyboard-shortcuts.json` is migrated to `customKeys.json` (`src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:35,605,645`). |

## Open dispatch order

Open Desktop decides each key-down in this order (`Host::Key` in `Desktop/src/open/overlays.cc`).

1. **Composition text.** While the focused field shows uncommitted input method text, keys that the input method or text editing can use go there first: keys without a modifier, `Option` and `Control` keys on macOS, and text-editing chords. Other `Cmd` shortcuts continue with step 3. On Windows and Linux the input method sees each key before Open does, so `Ctrl` and `Alt` shortcuts that it leaves also continue.
2. **Text field.** If a text field has focus, in a page, the address bar or another surface, it gets the text-editing chords of the platform first (`IsTextEditingChord` in `shortcuts.cc`). On macOS these include every `Option` character chord. A shortcut that a person sets to `Option+Shift+L`, for example, types a character in a field and runs elsewhere.
3. **Locked set.** Close Tab, Close Window, New Tab, New Window, New Private Window, Quit and Focus Address Bar run at once. They do not wait for a page.
4. **Policy.** All other shortcuts use the conflict policy in the tables below. A page that does not answer in 5 seconds loses its claim: the shortcut runs, and so do the shortcuts that waited behind it. A waiting shortcut is dropped when its window loses activation or the user opens the address bar.

On macOS, `File > New Tab` is disabled when the action cannot run, for example in a locked Space. From a popup or developer tools window, `File > New Tab` and `Settings` use a normal Open window.

An open address bar does not block shortcuts. A shortcut other than New Tab or Focus Address Bar closes it first, then runs. The `Alt+F` application menu exists on Windows and Linux only, because `Option+F` types a character on macOS.

## Shortcuts

### Zen-defined shortcuts (`#zenKeyset` and dialogs)

| Action | macOS | Windows/Linux | Default conflict | Source |
| --- | --- | --- | --- | --- |
| Toggle Compact Mode (`zen-compact-mode-toggle`) | `Cmd+S` | `Ctrl+S` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:8` |
| Toggle Floating Sidebar (`zen-compact-mode-show-sidebar`) | `Cmd+Option+S` | `Ctrl+Alt+S` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:9` |
| Switch to Space 1 (`zen-workspace-switch-1`) | `Ctrl+1` | `Alt+1` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:11-16` |
| Switch to Space 2 (`zen-workspace-switch-2`) | `Ctrl+2` | `Alt+2` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:17` |
| Switch to Space 3 (`zen-workspace-switch-3`) | `Ctrl+3` | `Alt+3` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:18` |
| Switch to Space 4 (`zen-workspace-switch-4`) | `Ctrl+4` | `Alt+4` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:19` |
| Switch to Space 5 (`zen-workspace-switch-5`) | `Ctrl+5` | `Alt+5` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:20` |
| Switch to Space 6 (`zen-workspace-switch-6`) | `Ctrl+6` | `Alt+6` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:21` |
| Switch to Space 7 (`zen-workspace-switch-7`) | `Ctrl+7` | `Alt+7` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:22` |
| Switch to Space 8 (`zen-workspace-switch-8`) | `Ctrl+8` | `Alt+8` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:23` |
| Switch to Space 9 (`zen-workspace-switch-9`) | `Ctrl+9` | `Alt+9` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:24` |
| Switch to Space 10 (`zen-workspace-switch-10`) | `Ctrl+0` | `Alt+0` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:25` |
| Next Space (`zen-workspace-forward`) | `Cmd+Option+Right` | `Ctrl+Alt+Right` | `website` | `src/browser/base/content/zen-keysets.inc.xhtml:26`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:100` |
| Previous Space (`zen-workspace-backward`) | `Cmd+Option+Left` | `Ctrl+Alt+Left` | `website` | `src/browser/base/content/zen-keysets.inc.xhtml:27`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:101` |
| Create New Space (`zen-workspace-create`) | *(unbound)* | *(unbound)* | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:28` |
| Close All Unpinned Tabs (`zen-close-all-unpinned-tabs`) | `Cmd+Shift+K` | `Ctrl+Shift+K` | `website` | `src/browser/base/content/zen-keysets.inc.xhtml:29`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:102` |
| Toggle Split View Grid (`zen-split-view-grid`) | `Cmd+Option+G` | `Ctrl+Alt+G` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:31` |
| Toggle Split View Vertical (`zen-split-view-vertical`) | `Cmd+Option+V` | `Ctrl+Alt+V` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:32` |
| Toggle Split View Horizontal (`zen-split-view-horizontal`) | `Cmd+Option+H` | `Ctrl+Alt+H` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:33` |
| Close Split View (`zen-split-view-unsplit`) | `Cmd+Option+U` | `Ctrl+Alt+U` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:34` |
| New Empty Split View (`zen-new-empty-split-view`) | `Cmd+Shift+*` | `Ctrl+Shift+*` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:35` |
| Toggle Sidebar's Width (`zen-toggle-sidebar`) | *(unbound)* | *(unbound)* | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:37` |
| Toggle Library (`zen-library-toggle`) | `Command+Shift+L` (Open; reference: `Option+Shift+L`) | `Ctrl+Shift+L` (Open; reference: `Alt+Shift+L`) | `website` | `src/browser/base/content/zen-keysets.inc.xhtml:38`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:103` |
| Expand Glance (`zen-glance-expand`) | `Cmd+O` | `Ctrl+O` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:39` |
| Toggle Pin Tab (`zen-toggle-pin-tab`) | `Cmd+Shift+D` | `Ctrl+Shift+D` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:40` |
| Reset Pinned Tab to Pinned URL (`zen-pinned-tab-reset-shortcut`) | *(unbound)* | *(unbound)* | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:41` |
| Duplicate Tab (`zen-duplicate-tab`) | *(unbound)* | *(unbound)* | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:42` |
| New Blank (Unsynced) Window (`zen-new-unsynced-window`) | `Cmd+Shift+N` | `Ctrl+Shift+N` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:43` |
| New Little Open Window (`zen-new-little-window`, global hotkey) | `Cmd+Option+N` | `Alt+L` | `ask` | `src/browser/base/content/zen-keysets.inc.xhtml:44-50` |
| Copy Current URL (`zen-copy-url`) | `Cmd+Shift+C` | `Ctrl+Shift+C` | `zen` | `src/browser/base/content/zen-keysets.inc.xhtml:51`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:51` |
| Copy Current URL as Markdown (`zen-copy-url-markdown`) | `Cmd+Option+Shift+C` | `Ctrl+Alt+Shift+C` | `zen` | `src/browser/base/content/zen-keysets.inc.xhtml:52`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:52` |
| Close Settings Window (`zen-settings-close-key`) | `Cmd+W` | `Ctrl+W` | *(dialog)* | `src/zen/settings/zen-settings-window.inc.xhtml:90` |
| Close About Dialog (`zen-about-escape-key`) | `Escape` | `Escape` | *(dialog)* | `src/zen/about/zen-about.inc.xhtml:68` |

### Standard browser shortcuts modified, remapped, or conflict-classified by Zen

| Action | macOS | Windows/Linux | Default conflict | Source |
| --- | --- | --- | --- | --- |
| Save Page (`key_savePage`) — remapped from `Accel+S` | `Cmd+Option+Shift+S` | `Ctrl+Alt+Shift+S` | `website` | `src/browser/base/content/browser-sets-inc-xhtml.patch:10-12`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:86` |
| Open File (`openFileKb`) — unbound (freed for Glance) | *(unbound)* | *(unbound)* | `ask` | `src/browser/base/content/browser-sets-inc-xhtml.patch:9-11` |
| Bookmark All Tabs (`bookmarkAllTabsKb`) — unbound (freed for Pin Tab) | *(unbound)* | *(unbound)* | `ask` | `src/browser/base/content/browser-sets-inc-xhtml.patch:20-23` |
| Undo Close Window (`key_undoCloseWindow`) — unbound (freed for Blank Window) | *(unbound)* | *(unbound)* | `ask` | `src/browser/base/content/browser-sets-inc-xhtml.patch:55-56` |
| Stop Loading (`key_stop` / `key_stop_mac`) — `Esc` unbound | `Cmd+.` | *(unbound)* | `website` | `src/browser/base/content/browser-sets-inc-xhtml.patch:31-35`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:81-82` |
| Open Settings (`key_preferences`) — unified across OSes | `Cmd+,` (`internal`) | `Ctrl+,` | `website` | `src/external-patches/firefox/open_settings_shortcut.patch:78-86`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:98` |
| Previous / Next Tab (`ShortcutUtils`, Left/Right removed for Spaces) | `Cmd+Option+Up` / `Down`, `Ctrl+Shift+Tab` / `Ctrl+Tab` | `Ctrl+PageUp` / `PageDown`, `Ctrl+Shift+Tab` / `Ctrl+Tab` | `ask` | `src/toolkit/modules/ShortcutUtils-sys-mjs.patch:8-18` |
| New Window (`key_newNavigator`) | `Cmd+N` | `Ctrl+N` | `zen` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:53` |
| New Tab (`key_newNavigatorTab`) | `Cmd+T` | `Ctrl+T` | `zen` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:54` |
| New Private Window (`key_privatebrowsing`) | `Cmd+Shift+P` | `Ctrl+Shift+P` | `zen` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:55` |
| Close Tab (`key_close`, `reserved="true"`) | `Cmd+W` | `Ctrl+W` | `zen` (locked) | `src/browser/base/content/browser-sets-inc-xhtml.patch:14`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:56` |
| Close Window (`key_closeWindow`, `reserved="true"`) | `Cmd+Shift+W` | `Ctrl+Shift+W` | `zen` (locked) | `src/browser/base/content/browser-sets-inc-xhtml.patch:15`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:57` |
| Reopen Closed Tab/Window (`key_restoreLastClosedTabOrWindowOrSession`) | `Cmd+Shift+T` | `Ctrl+Shift+T` | `zen` | `src/browser/base/content/browser-sets-inc-xhtml.patch:54`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:58` |
| Back (`goBackKb` / `goBackKb2`) | `Cmd+Left` / `Cmd+[` | `Alt+Left` | `zen`; Open uses `website` for `Cmd+Left` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:59,61` |
| Forward (`goForwardKb` / `goForwardKb2`) | `Cmd+Right` / `Cmd+]` | `Alt+Right` | `zen`; Open uses `website` for `Cmd+Right` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:60,62` |
| Focus Address Bar (`focusURLBar` / `focusURLBar2`) | `Cmd+L` | `Ctrl+L` / `Alt+D` | `zen` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:63-64` |
| Minimize Window (`key_minimizeWindow`) | `Cmd+M` | *(platform)* | `zen` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:65` |
| Hide App (`key_hideThisAppCmdMac`) | `Cmd+H` | *(macOS only)* | `zen` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:66` |
| Hide Other Apps (`key_hideOtherAppsCmdMac`) | `Cmd+Option+H` | *(macOS only)* | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:99` |
| Quit Application (`key_quitApplication`) | `Cmd+Q` | `Ctrl+Shift+Q` (Win) / `Ctrl+Q` (Linux) | `zen` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:67` |
| Find (`key_find`) | `Cmd+F` | `Ctrl+F` | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:70` |
| Find Again / Previous (`key_findAgain*` / `key_findPrevious*`) | `Cmd+G` / `Cmd+Shift+G` / `F3` / `Shift+F3` | `Ctrl+G` / `Ctrl+Shift+G` / `F3` / `Shift+F3` | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:71-74` |
| Use Selection for Find (`key_findSelection`) | `Cmd+E` | *(macOS only)* | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:75` |
| Select All (`key_selectAll`) | `Cmd+A` | `Ctrl+A` | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:76` |
| Reload (`key_reload` / `key_reload2`) | `Cmd+R` / `F5` | `Ctrl+R` / `F5` | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:77,79` |
| Reload Skip Cache (`key_reload_skip_cache*`) | `Cmd+Shift+R` | `Ctrl+Shift+R` / `Ctrl+F5` | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:78,80` |
| Zoom Out / In / Reset (`key_fullZoom*`) | `Cmd+-` / `Cmd++` / `Cmd+0` | `Ctrl+-` / `Ctrl++` / `Ctrl+0` | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:83-85` |
| Downloads (`key_openDownloads`) | `Cmd+J` | `Ctrl+J` (Win) / `Ctrl+Shift+Y` (Linux) | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:87` |
| Show All History (`showAllHistoryKb`) | `Cmd+Y` | `Ctrl+Shift+H` | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:88` |
| History Sidebar (`key_gotoHistory`) | `Cmd+Shift+H` | `Ctrl+H` | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:89` |
| Toggle Reader Mode (`key_toggleReaderMode`) | `Cmd+Option+R` | `F9` (Win) / `Ctrl+Alt+R` (Linux) | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:90` |
| Bookmarks Sidebar (`viewBookmarksSidebarKb`) | `Cmd+B` | `Ctrl+B` | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:91` |
| Bookmark This Page (`addBookmarkAsKb`) | `Cmd+D` | `Ctrl+D` | `website` | `src/browser/base/content/browser-sets-inc-xhtml.patch:19`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:92` |
| Show All Bookmarks (`manBookmarkKb`) | `Cmd+Shift+O` | `Ctrl+Shift+O` | `ask` | `src/browser/base/content/browser-sets-inc-xhtml.patch:24` |
| Bookmarks Toolbar (`viewBookmarksToolbarKb`) | `Cmd+Shift+B` | `Ctrl+Shift+B` | `ask` | `src/browser/base/content/browser-sets-inc-xhtml.patch:27-29` |
| Add-ons / Extensions (`key_openAddons`) | `Cmd+Shift+A` | `Ctrl+Shift+A` (Win) / `Ctrl+Shift+F` (Linux) | `ask` | `src/browser/base/content/browser-sets-inc-xhtml.patch:8` (`addons-shortcut-2`; Firefox `browserSets.ftl:53` picks F on Linux; verified in Zen 1.26b on Linux) |
| Web Search (`key_search` / `key_search2`) | `Cmd+K` / `Cmd+Option+F` | `Ctrl+K` / `Ctrl+E` | `website`; macOS `Cmd+K` is Focus Address Bar and `locked` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:93-94` |
| Page Info (`key_viewInfo`) | `Cmd+I` | `Ctrl+I` | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:95` |
| View Page Source (`key_viewSource`) | `Cmd+U` | `Ctrl+U` | `website` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:96` |
| Print (`printKb`) | `Cmd+P` | `Ctrl+P` | `website` | `src/browser/base/content/browser-sets-inc-xhtml.patch:13`, `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:97` |
| Glance link-click trigger (`zen.glance.activation-method`) | `Shift+Click` | `Shift+Click` | *(pointer)* | `prefs/zen/glance.yaml:11-12` |
| Little Open link-click trigger (`zen.little-window.click-modifiers`) | `Cmd+Option+Click` | `Ctrl+Alt+Click` | *(pointer)* | `prefs/zen/little-window.yaml:5-6` |

*(Note: Standard Firefox keys listed in `CONFLICT_DEFAULT_BY_ID` inherit their upstream key letters from Firefox 162 Fluent `browser-sets.ftl`.)*

## Visual values

- Blocked-shortcut toast (`zen-shortcut-blocked-toast`) reuses Zen's standard toast container (`#zen-toast-container`) with timeout `3000ms` (`src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:41,337-343`).
- `about:keyboard` loads `chrome://browser/skin/preferences/zen-preferences.css` on top of Firefox's `customkeys.css` (`src/browser/components/customkeys/content/customkeys-html.patch:9-12`).
- Shortcut editor UI inside Settings window is styled in `src/zen/settings/zen-settings-window.css` (see `settings.md`).

## Motion

- No dedicated animations in `src/zen/kbs/`; the blocked-shortcut toast uses Zen's toast enter/exit motion (`src/zen/common/modules/ZenToasts.mjs`).

## Platform differences

- **macOS**:
  - `accel` maps to `Cmd` (`Meta`), while `control` stays `Ctrl`.
  - Space switching 1–10 uses `Ctrl+1..9,0` (`ZEN_WORKSPACE_SWITCH_MODIFIER = control`) (`src/browser/base/content/zen-keysets.inc.xhtml:11-15`).
  - Global hotkey for Little Open defaults to `Cmd+Option+N` (`zen-keysets.inc.xhtml:45-46`).
  - Global hotkeys register via Carbon `RegisterEventHotKey` with signature `'ZenG'` and map DOM key codes to layout virtual key codes via `TISInputSourceWrapper::CurrentInputSource()` (`src/zen/kbs/cocoa/ZenGlobalShortcutsCocoa.mm:15-117`).
  - `key_preferences` is marked `internal="true"` so macOS handles it through the native Application menu (`src/external-patches/firefox/open_settings_shortcut.patch:83-85`).
- **Windows**:
  - `accel` maps to `Ctrl`; `meta` is dropped during modifier normalization (`src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:182-188`).
  - Space switching 1–10 uses `Alt+1..9,0` (`zen-keysets.inc.xhtml:13-15`).
  - Global hotkey for Little Open defaults to `Alt+L` (`zen-keysets.inc.xhtml:47-48`).
  - Global hotkeys register via Win32 `RegisterHotKey` with `MOD_NOREPEAT` on a hidden `WS_EX_TOOLWINDOW` (`ZenGlobalShortcutsWindow`), max ID `0xBFFF`, and call `SetForegroundWindow` before firing when another process is foreground (`src/zen/kbs/windows/ZenGlobalShortcutsWin.cpp:14-128`).
- **Linux**:
  - `accel` maps to `Ctrl`; `meta` (Super) is allowed as a distinct modifier (`src/zen/kbs/ZenKeyboardShortcuts.sys.mjs:182-187`).
  - Space switching 1–10 uses `Alt+1..9,0`; Little Open shortcut defaults to `Alt+L`.
  - System-wide global hotkeys (`ZenGlobalShortcuts`) are no-op stubs and `zen.keyboard.global-shortcuts.enabled` is not compiled in (`src/zen/kbs/ZenGlobalShortcuts.h:32-54`, `prefs/zen/static.yaml:14`).

## Firefox dependencies

- **XUL `<keyset>` / `<key>` and `GlobalKeyListener` / `BrowserParent` key-reply pipeline** (`src/dom/events/GlobalKeyListener-cpp.patch`, `src/dom/ipc/BrowserParent-cpp.patch`) → Chromium `ui::AcceleratorManager` + `BrowserView::PreHandleKeyboardEvent` / `HandleKeyboardEvent`: shortcuts with conflict `"zen"` (or locked) return `KeyboardEventProcessingResult::HANDLED` in `PreHandleKeyboardEvent`; `"ask"` and `"website"` pass to the renderer and inspect the unhandled/consumed result in `HandleKeyboardEvent` (or via a `WebContentsDelegate` callback on renderer-consumed events — *guess* that a small Blink/RenderWidgetHost patch is needed to distinguish `preventDefault()` from non-prevented events for the 3-second double-press `"ask"` flow).
- **Firefox `CustomKeys` (`customKeys.json`) & `about:keyboard`** (`src/browser/components/customkeys/`) → Open Desktop shortcut registry stored in profile JSON (or Chromium PrefService dictionary) with Settings Shortcuts pane binding directly to it.
- **Carbon `RegisterEventHotKey` (macOS) & Win32 `RegisterHotKey` (Windows)** (`src/zen/kbs/cocoa/`, `src/zen/kbs/windows/`) → Chromium `ui::GlobalAcceleratorListener` (`GlobalAcceleratorListenerMac` / `GlobalAcceleratorListenerWin`) or equivalent native hotkey registrar.

## Parity scenarios

- KBS-S1: Query registered default shortcuts via automation socket → verify all 31 `#zenKeyset` entries exist with exact OS-appropriate modifiers (`Ctrl+1..0` on macOS, `Alt+1..0` on Win/Linux; `Cmd+Option+N` on macOS, `Alt+L` on Win/Linux; `Cmd/Ctrl+S` for Compact Mode; `Cmd/Ctrl+Option/Alt+Shift+S` for Save Page).
- KBS-S2: Open a page whose `keydown` handler calls `event.preventDefault()` on an `"ask"` shortcut (e.g. `Cmd/Ctrl+Shift+D` Toggle Pin Tab); press once → page receives event, tab stays unpinned, blocked-shortcut toast appears; press again within 3 s → toast hides and tab pins.
- KBS-S3: Set the same shortcut's conflict policy to `"website"` → pressing twice rapidly leaves tab unpinned and shows no toast. Set conflict policy to `"zen"` → single press immediately pins tab and page never receives the event.
- KBS-S4: Rebind `zen-copy-url` to an unused combination, navigate to `https://example.com/?utm_source=x&keep=1`, press the new shortcut → clipboard receives `https://example.com/?keep=1`; reset shortcut → default `Cmd/Ctrl+Shift+C` restored.
- KBS-S5: Check `isConflictLocked` on `key_close` (`Cmd/Ctrl+W`) → returns `true` and rejects changing conflict policy to `"website"`.
