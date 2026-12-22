# Automation socket protocol v1

Status: design, 2026-12-14. Scope: only what the P0 parity scenarios in [P0.md](P0.md) need. Terms follow [GLOSSARY.md](../GLOSSARY.md). Identifiers follow [ARCHITECTURE.md](../ARCHITECTURE.md) §2.

Unified's channel (`docs/automation.md`, `Unified/tests/e2e/open_client.py`) is a reference for the line framing only. v1 is a new protocol. It keeps none of Unified's commands.

## 1. Rules

1. **The real app, the real paths.** Every command enters the same browser-side entry point that the user-facing feature uses. Example: `tab.activate` resolves `OpenTabIndex → TabHandle → ActivateTab`, the same call a sidebar row, an Essentials tile or a split pane makes. A command never has a private shortcut into the model.
2. **No OS input.** The socket never moves the system pointer and never posts OS-level key events. `input.*` commands create events inside the browser process (§7.5). Tests of Open never drive the user's mouse or keyboard.
3. **Reads have no side effects.** A read never loads, activates, focuses or restores anything. A read that addresses an unloaded tab's page returns `not_loaded`. It does not load the tab. (Unified loaded a tab on access. That would hide the pinned reset-unload result.)
4. **No implicit targets.** Every command that acts on a tab, Space, folder or window names it by ID. There is no "selected tab" default. Exception: `input.*` and `command.run` act on a named window, as a real key press does.
5. **State comes from the browser-side model.** Reads report the C++ model state (`TabStripModel`, `OpenTabData`, Open profile store, window extra data, session backend). They never scrape WebUI DOM, because the toolbar and overlay technology is still open (decision 7). Field names are neutral and never contain `zen`.
6. **No force-flush.** There is no command that forces a session save. Scenarios wait for a natural save (§7.8). A force-flush would hide a save-only-at-quit defect, which is the class of Unified's lost Back history.
7. **Fail loudly.** A command that cannot do what it says returns an error with a closed code (§4). There is no "best effort" success.

## 2. Transport and launch

| OS | Endpoint | Peer check |
| --- | --- | --- |
| macOS, Linux | Unix stream socket at `PATH`, mode `0600`, in a directory the user owns | `getpeereid` / `SO_PEERCRED` uid equals the browser's uid |
| Windows | Named pipe; `PATH` is `\\.\pipe\<name>` | Pipe DACL allows only the current user SID; the server checks the client SID |

- Launch flag: `--automation-socket=PATH`. Without the flag, no endpoint exists. The runner always passes an explicit `--user-data-dir` under a temporary directory.
- At most 2 concurrent connections: one for commands, one optional connection for events. A third connection gets the error `busy` and is closed.
- The endpoint is created before the first browser window is shown. `app.ready` (§8) says when session restore is complete.

## 3. Framing

UTF-8 JSON, one object per line (`\n`), at most 16 MiB per line.

```text
-> {"id": 7, "cmd": "tab.get", "args": {"tab": "6f1c…"}}
<- {"id": 7, "ok": true, "result": {…}}
<- {"id": 8, "ok": false, "error": {"code": "no_such_tab", "message": "…", "data": {"tab": "…"}}}
<- {"event": "tab.load_finished", "seq": 41, "data": {…}}
```

- `id` is an integer chosen by the client. The response carries the same `id`. Events carry no `id`.
- One connection runs its commands one at a time, in order.
- A mutating command responds when its effect is committed to the model. Example: `tab.open` responds when the tab exists in the strip, not when its page has loaded. Wait for load with `tab.get` (`loading: false`) or the `tab.load_finished` event.
- Open only: a command that reads or changes the sidebar waits while the store loads or migrates. `sidebar.store`, `sidebar.fault`, `window.list`, `window.new`, `window.focus`, `ui.state`, `ui.layout`, `events.subscribe` and `app.quit` answer at once.
- Every client wait has an explicit timeout. On timeout, the runner reports the last state it read.

## 4. Errors

Closed set. A new code needs a protocol version bump.

| Code | Meaning |
| --- | --- |
| `bad_request` | Not JSON, missing `id`/`cmd`, or line too long |
| `unknown_command` | `cmd` is not a v1 command |
| `not_implemented` | `cmd` is a v1 command, but this build does not implement it, or does not implement the named argument value (`data.arg`, `data.value`). The red baseline depends on this code (see [P0.md §3.6](P0.md#36-verdicts-and-the-m2-red-baseline)). |
| `invalid_args` | Arguments are missing, have the wrong type, or have an unknown name |
| `no_such_tab`, `no_such_space`, `no_such_folder`, `no_such_window`, `no_such_extension`, `no_such_dialog`, `no_such_element` | The ID or selector does not resolve |
| `not_loaded` | The command needs a live page and the tab is unloaded |
| `not_visible` | `input.click` target has no box on screen |
| `rejected` | The feature refuses the action as Zen does. `data.reason` names why, for example `split-limit`, `essentials-limit`, `container-mismatch` |
| `busy` | Too many connections |
| `timeout` | A bounded internal wait elapsed (`data.what`) |
| `internal` | A bug. Always a failure. |

**Partial reads.** A read whose model is only partly built still answers. It omits each field it cannot report and lists the field paths in `missing` (for example `"missing": ["essentials", "spaces[].icon"]`). The runner treats an assertion on a missing field as `not_implemented` for that field.

## 5. Identifiers

| Name | Form | Stable across | Source |
| --- | --- | --- | --- |
| `OpenTabId` | UUID text | restart, windows, sync | `OpenTabData.id` |
| `SpaceId` | UUID text | restart | Open profile store |
| `FolderId` | UUID text | restart | Open profile store |
| `ContainerId` | string; `""` is default storage | restart | `OpenTabData.container` |
| `WindowId` | integer | this run only | `SessionID` of the browser window |
| `SplitId` | opaque string | this run only | `split_tabs::SplitTabId` |
| `ExtensionId` | 32-letter Chrome ID | install | extension system |
| `chrome_tab_id` | integer | this run only | the ID `chrome.tabs` reports (`SessionTabHelper` ID) |

Clients treat every ID as opaque. A synced window shows the same `OpenTabId` as every other synced window; each read that is per window takes a `window` argument.

## 6. Objects

### Tab

```json
{
  "id": "OpenTabId", "window": 1, "kind": "normal|pinned|essential",
  "space": "SpaceId|null", "folder": "FolderId|null", "container": "",
  "title": "…", "url": "…", "pinned_url": "…|null", "pinned_changed": false,
  "loaded": true, "loading": false, "active": true, "live_in_window": 1,
  "chrome_tab_id": 12, "split": {"id": "SplitId", "index": 0},
  "glance_parent": "OpenTabId|null", "glance": "OpenTabId|null",
  "history": {"entries": [{"url": "…", "title": "…"}], "index": 0}
}
```

- `url`: the committed URL of a loaded tab. For an unloaded tab, the URL of its current navigation entry. For a window-sync mirror, the URL of the live page in the other window.
- `space` is `null` for Essentials. `folder` is set only for pinned tabs.
- `pinned_url`: the reset target (`OpenTabData.pinned_entry`). `pinned_changed`: the committed URL differs from `pinned_url`, ignoring the fragment (pinned B2).
- `loaded`: a renderer-backed live page exists. An unloaded tab has `loaded: false` and still has its navigation entries.
- `active`: the tab is the active tab of `window`. In a split, the focused pane is active.
- `live_in_window`: the window that holds the live page. In unsynced use it equals `window`.
- `split`: `null` when the tab is not in a split.
- `glance` is the protocol's name for a Peek. `glance_parent` is set on a Peek. `glance` is set on a parent that has an open Peek and names the top one; `ui.state.glance.depth` (Open only) is the number of Peeks in its stack.
- `history` is present only when the read asks for it (`tab.get` with `history: true`). It comes from the `NavigationController`, loaded or not.

### Window

`{"id": 1, "kind": "normal|popup|little", "synced": true, "focused": true, "active_space": "SpaceId", "active_tab": "OpenTabId", "bounds": {"x":0,"y":0,"width":1440,"height":900}}`

### Sidebar tree

```json
{
  "window": 1, "active_space": "SpaceId",
  "essentials": [Tab],
  "spaces": [{"id": "SpaceId", "name": "Work", "icon": "…|null", "container": "",
              "active": true, "pinned": [Node], "tabs": [Node]}]
}
```

`Node` is one of:

- `{"type": "tab", "tab": Tab, "visible": true}`
- `{"type": "folder", "id": "FolderId", "name": "…", "collapsed": false, "level": 0, "has_active": false, "children": [Node]}`
- `{"type": "split", "id": "SplitId", "layout": "vsep|hsep|grid", "tabs": [Tab]}`

Order is the order the sidebar shows. `visible` is false for a tab hidden inside a collapsed folder. Glance tabs are not nodes; they appear as their parent's `glance`.

### UI state

```json
{
  "window": 1,
  "sidebar": {"visible": true, "side": "left", "width": 240, "expanded": true,
              "reveal": {"state": "docked|hidden|revealing|shown|hiding", "holds": ["hover"], "card": false,
                         "over_page": false, "takes_input": true, "hovered": false,
                         "hidden_offset": -240, "header_offset": 0, "card_offset": 0}},
  "compact": {"enabled": false, "sidebar_held": false},
  "urlbar": {"open": false, "floating": false, "newtab": false,
             "search_mode": "null|commands|site|tabs|history|bookmarks",
             "search_site": "", "tab_site": "", "query": "", "text": "",
             "selection_start": 0, "selection_end": 0, "complete": true,
             "results": [{"type": "action|space|tab|split|folder|url|page|search|search_word",
                          "title": "…", "detail": "…", "hint": "…", "selected": false, "url": "…|null",
                          "tab": "OpenTabId|null", "action": "…|null", "space": "SpaceId|null"}]},
  "content": {"tab": "OpenTabId", "live": true},
  "start_page": {"shown": false, "line": false, "fills_window": false, "focused": false, "keys": ["⌘", "L"],
                 "private_note": false, "blank": false, "line_center": {"x": 0, "y": 0}},
  "split": {"id": "SplitId", "layout": "vsep", "panes": [{"tab": "OpenTabId", "active": true}]},
  "glance": {"tab": "OpenTabId", "parent": "OpenTabId", "parent_interactive": false, "depth": 1},
  "focus": {"area": "page|urlbar|sidebar|glance|popup|none", "tab": "OpenTabId|null"},
  "toasts": [{"kind": "shortcut-blocked|split-limit|…"}]
}
```

`urlbar.query` is what the user typed; `urlbar.text` adds an inline completion. `tab_site` is the site that Tab would search. `split` and `glance` are `null` when not shown. `content.live` is false when the window shows a placeholder preview for a tab whose live page is in another window (window sync).

`start_page` (Open only) is the page that the window draws in the active pane when nothing is open there. `line` is false in Little Open, which shows only the cloth. `fills_window` is false in a split and beside a side panel or the Library. `blank` says that the window has a tab without a page, which holds an empty or locked Space. `line_center` is in window coordinates.

### Layout

`ui.layout` returns `{"scale": 2.0, "client": {"width": 1440, "height": 900}, "regions": {NAME: {"x","y","width","height","visible"}}}`. Units are device-independent pixels from the top-left of the window's client area. Region names: `sidebar`, `essentials`, `space_switcher`, `urlbar`, `toolbar`, `content`, `infobar` (the bars above the page), `side_panel` (with its own margins), `glance`, `tab:<OpenTabId>` (row or tile), `pane:<OpenTabId>`. A region that does not exist is absent.

On Mac, `ui.layout` also reports the native `buttons`, `fullscreen`, `toolbar_in_window`, `anchors_in_window` and `screen`. The flag `side_panel_focused` reports whether the keyboard focus is in the side panel. The screen data includes `native_fullscreen`, `transitioning`, `screen_height`, `safe_top`, `window_top` and `reveal_inset` in points for distances. The `sidebar_body` region starts below a sidebar header.

In Compact Mode the `sidebar` region has the final bounds of the sidebar, also while it is hidden or moves; `visible` is false while it is hidden. `sidebar.reveal` in `ui.state` gives the state of the motion. `holds` names each reason to stay open: `hover`, `user-show`, `popup`, `flash`, `renaming`, `dragging`, `empty-tab`, `editing`, `bubble`, `menu`. Offsets are the horizontal layer translations in DIP.

`ui.reveal_frames` returns the offsets that the browser applied on each compositor frame of a motion since the last call, at most 600: `{"frames": [{"time_ms": 1234.5, "header": -120.5, "card": -120.5, "moving": true}]}`. The last frame of a motion has `moving: false`. These are applied offsets, not a proof that the display showed the frame.

## 7. Commands

`→` gives the result. Arguments in `[]` are optional.

### 7.1 Session and app

| Command | Args | Result / effect |
| --- | --- | --- |
| `hello` | — | `{protocol: 1, product, version, engine: {version, commit}, os, arch, implemented: [cmd]}` |
| `app.quit` | — | Normal quit path (the one Quit uses). Responds, then the process exits |
| `pref.set` | `name, value` | Sets a pref from the table in §9. Unknown name → `invalid_args` |
| `session.restore` | `window` | Open only. Restores the last session into this window, as the button after a crash does |
| `session.status` | `tab` | `{save_seq, saved: {entries: [{url}], index} or null}`: what the most recent completed session write recorded for this tab |
| `events.subscribe` | `names: [..]` | Starts events (§8) on this connection |

Forced kill is not a command. The runner kills the process (§ "Process control" in P0.md).

### 7.2 Windows

| Command | Args | Result / effect |
| --- | --- | --- |
| `window.list` | — | `[Window]` |
| `window.new` | `[synced=true]` | `{window}`. `synced: false` is Zen's unsynced window |
| `window.focus` | `window` | Gives the window app focus inside the browser (activation), as clicking its frame would |
| `window.close` | `window` | Normal close path |

### 7.3 Reads

None of these change page or browser state.

| Command | Args | Result |
| --- | --- | --- |
| `sidebar.tree` | `window` | Sidebar tree (§6) |
| `tab.get` | `tab, [window], [history=false]` | `Tab` |
| `ui.state` | `window` | UI state (§6) |
| `ui.layout` | `window` | Layout (§6) |
| `ui.accessible` | `window` | Open only. The window as a screen reader gets it: `{role, [name], [description], [keys], children}` |
| `ui.reveal_frames` | `window` | Sidebar motion (§6). Clears the list |
| `shortcuts.list` | — | `[{action, chords: ["Accel+S"], conflict: "browser|website|ask", locked}]` for every registered default and custom shortcut |
| `extensions.list` | — | `[{id, name, version, enabled, source: "store|unpacked", has_action}]` |
| `dialog.list` | `[window]` | `[{id, kind: "extension-install|save-file|confirm|other", title}]` |
| `page.nonce.get` | `tab` | `{nonce}` or `null` when the live document has none. Unloaded tab → `not_loaded` |

### 7.4 Tabs and organization

| Command | Args | Result / effect |
| --- | --- | --- |
| `tab.open` | `window, url, [space], [container], [foreground=true]` | `{tab}`. Inserts where a new tab goes in that Space |
| `tab.navigate` | `tab, url` | Browser-initiated navigation (typed URL path) |
| `tab.activate` | `tab, window` | The shared activation entry point (rule 1) |
| `tab.close` | `tab` | The close command handler that Accel+W reaches. For pinned tabs it applies `pinned.close_behavior` |
| `tab.set_kind` | `tab, kind` | Pin, unpin, add to or remove from Essentials. Zen refusals → `rejected` |
| `tab.move` | `tab, space` | Moves the tab to that Space, through the Space-run writer |
| `sidebar.move` | `window, ids, section, [space], [folder], [neighbor], [before]` | Open only. The same `MoveItems` call as the sidebar page: tabs, or one folder, to `essential`, `pinned` or `normal`. A refusal → `rejected` with `data.reason`, and nothing moves |
| `sidebar.store` | `[window]` | Open only. `{state, settled, id, durable, dirty, committed, notice}` of the sidebar store. `docs/desktop/spec/state-store.md` has the states. It answers at once, also while the store loads |
| `sidebar.accept` | `window` | Open only. The "Use this sidebar" button of the state `failed` |
| `sidebar.fault` | `step, count` | Open only. The next `count` steps of this kind fail, in every profile: `backup`, `write`, `crash-after-backup`, `slow-read` (3 s, for the next profile that opens), `slow-add` (1 s before more tabs of an import), or `none` |
| `space.create` | `window, name, [icon], [container]` | `{space}`. Does not switch Space |
| `space.activate` | `window, space` | Switches the window's Space |
| `folder.create` | `tabs, name, [parent]` | `{folder}`. Pins the tabs, as Zen does (folders B2) |
| `folder.set_collapsed` | `folder, collapsed` | — |
| `split.create` | `tabs, layout` | `{split}`. `layout`: `vsep`, `hsep`, `grid`. Over 4 tabs → `rejected` (`split-limit`) |
| `container.create` | `name` | `{container}` |
| `page.nonce.set` | `tab` | `{nonce}`. Writes a random token on the live document (`<html data-open-nonce>`). Unloaded → `not_loaded` |
| `page.eval` | `target, js` | JSON value. `target` is `{tab}` or `{popup}` (the value `extensions.open_popup` returned). Runs in an isolated test world for tabs and in the extension's own page for popups. It may read or change the page; it never changes browser state. Unloaded tab → `not_loaded` |

### 7.5 Input and commands

In-process input is how scenarios check bindings and UI handlers without OS injection. Each event enters the browser process at the point where a native event becomes a platform-independent event. From there it follows the normal route: accelerator lookup, page delivery, conflict policy, unhandled-key fallback, hit testing. The implementing lane names the entry point per OS. One possible route on macOS: build an `NSEvent` and pass it to `-[NSApplication sendEvent:]` inside the process, which needs no accessibility permission.

| Command | Args | Effect |
| --- | --- | --- |
| `input.key` | `window, chord, [repeat=1]` | Key down and up to the window's focused element |
| `input.type` | `window, text, [composition]` | Text input to the focused element. With `composition: true` the text stays uncommitted, as an input method shows it (address bar only) |
| `input.sidebar_move` | `window, x, y` | Mac only. Pass a client point in DIP to the native sidebar mouse-move handler inside this window |
| `input.click` | `window, target, [modifiers=[]], [button="left"], [count=1]` | Mouse down and up at the target's center. Result: `{x, y}` used |
| `ui.context_menu` | `window, [tab], [id], [action="open"]` | Works on the window's native context menu. `open` (requires `tab`) opens the tab's menu. `read` returns the open menu, which can also be a folder or Space menu from a right-click. `choose` (requires `id`) runs an enabled item and closes the menu. `close` closes it without a choice. Items are `{id, label, enabled, checked, submenu, items?}`. On macOS the automation build does not draw the menu, because the system's menu loop would stop the socket; `read` and `choose` use the same model. Result: `{open, tab?, x?, y?, items?}` |
| `ui.menu_bar` | `window, item` | macOS only. Use `list` to read the menu, title, enabled and hidden state of the fixed browser commands. Choose a returned item ID or `settings` through its real target and action. They include `basics` and `news`. Tab commands include `search-tabs`, `new-tab-to-right`, `pin-tab` and `move-tab-to-window`. Page commands include `reload`, `find`, `print`, `duplicate-tab`, `bookmark`, `zoom-in`, `view-source` and `dev-tools`. When two labels share a command ID, use the visible entry. A hidden or disabled item gives `not_visible`. |
| `ui.app_menu` | `window, item` | Opens the native "…" menu and chooses `basics` or `news` there. An item that is off or not in the menu gives `not_visible` |
| `command.run` | `window, action` | Runs the command bound to `action` (§9.1) through the command table. Use it only for commands that have no default key or button in P0 |

**Chords.** `Mod+…+Key`. Modifiers: `Accel` (Cmd on macOS, Ctrl elsewhere), `Ctrl`, `Alt` (Option on macOS), `Shift`, `Meta`. Keys use DOM `KeyboardEvent.key` names: `W`, `1`, `Tab`, `Enter`, `Escape`, `ArrowLeft`, `` ` ``.

**Click targets.**

| Target | Resolves to |
| --- | --- |
| `{surface: "sidebar", tab}` | The tab's sidebar row or Essentials tile in `window` |
| `{surface: "pane", tab}` | The tab's content pane (split or single) |
| `{surface: "page", tab, selector}` | The first element matching the CSS selector in the tab's page |
| `{surface: "toast", tab, selector}` | Open only. An element of the toasts; `tab` is the active tab |
| `{surface: "bubble"}` | Open only. The default button of the native bubble in `window` |
| `{surface: "start", [tab]}` | Open only. The line of the start page |

Open only: without `tab` the target is in the selected tab. A window with an empty Space has no tab with an ID.

### 7.6 Extensions and dialogs

| Command | Args | Result / effect |
| --- | --- | --- |
| `extensions.load_unpacked` | `path` | `{id}`. Developer load of the test extension |
| `extensions.install_from_store` | `id` | Starts the Chrome Web Store install flow (the installer the store page uses: download from the store update service, CRX3 verification, the real install prompt). Responds when the prompt is shown: `{dialog}` |
| `extensions.open_popup` | `id, window` | Opens the action popup through the same handler a click on the action uses. `{popup}`; then address it with `page.eval` target `{popup}` |
| `dialog.respond` | `dialog, button: "accept|cancel"` | Answers a browser dialog |

### 7.7 Capture

| Command | Args | Result |
| --- | --- | --- |
| `capture.window` | `window, path` | Writes a PNG of the whole window at its backing scale. Returns `{path, scale, layout}` (layout as `ui.layout`) |
| `capture.tab_drag` | `window, tab, path` | Writes the native drag image of a visible tab row as a PNG. Uses the row's current size and the window's display scale. Does not start a system drag. |

### 7.8 Session durability

`session.status` reports what the last completed write recorded. The runner waits until `saved` equals the live `history` before a forced kill. The wait has a 75 s timeout because Zen writes every 60 s (performance prefs, `browser.sessionstore.interval`). Open's time to durable is recorded as INFO.

## 8. Events

`{"event": NAME, "seq": n, "data": {…}}`, `seq` increasing per connection.

| Event | Data |
| --- | --- |
| `app.ready` | `{windows}` once session restore is complete |
| `tab.load_finished` | `{tab, url}` |
| `dialog.opened` | `{dialog, kind, window}` |

## 9. Neutral names

### 9.1 Actions

An action ID names one browser command. `command.run`, `shortcuts.list` and the `shortcuts.conflict.*` prefs use it. The IDs are Open's own and follow the glossary ("Space", never "Workspace"). The Zen column gives the meaning and the mapping the Zen backend uses; it is not user-visible.

| Action | Default chord (macOS / Windows, Linux) | Zen key / command | Spec |
| --- | --- | --- | --- |
| `close-tab` | `Accel+W` (locked) | `key_close` / `cmd_close` | kbs table, kbs B6 |
| `close-window` | `Accel+Shift+W` (locked) | `key_closeWindow` | kbs table, kbs B6 |
| `new-tab` | `Accel+T` | `key_newNavigatorTab` (opens the address bar) | kbs table, urlbar B1 |
| `back` | `Accel+[` / `Alt+ArrowLeft` | `goBackKb` | kbs table |
| `forward` | `Accel+]` / `Alt+ArrowRight` | `goForwardKb` | kbs table |
| `compact-mode-toggle` | `Accel+S` | `zen-compact-mode-toggle` | kbs table |
| `compact-mode-show-sidebar` | `Accel+Alt+S` | `zen-compact-mode-show-sidebar` | kbs table |
| `space-switch-1` … `space-switch-10` | `Ctrl+1…0` / `Alt+1…0` | `zen-workspace-switch-N` | kbs table |
| `space-forward`, `space-backward` | `Accel+Alt+ArrowRight/Left` / `Ctrl+Alt+ArrowRight/Left` | `zen-workspace-forward/backward` | kbs table |
| `glance-expand` | `Accel+O` | `zen-glance-expand` / `cmd_zenExpand` | kbs table, glance B7 |
| `glance-split` | none | `cmd_zenGlanceSplit` | glance B8 |
| `toggle-pin-tab` | `Accel+Shift+D` | `zen-toggle-pin-tab` | kbs table |
| `next-tab` | `Ctrl+Tab` | `ShortcutUtils` next tab | kbs table, tabs B6 |

Every other row of the kbs tables gets an ID by one rule: the Zen key ID with a leading `zen-` removed and `workspace` replaced by `space`; a Firefox key ID (`key_…`) stays as it is until Open names it. `shortcuts.list` reports these IDs.

### 9.2 Prefs

| Name | Values (default first) | Zen pref |
| --- | --- | --- |
| `pinned.close_behavior` | `reset-unload-switch`, `unload-switch`, `reset-switch`, `switch`, `reset`, `close` | `zen.pinned-tab-manager.close-shortcut-behavior` |
| `tabs.select_recently_used_on_close` | `true`, `false` | `zen.tabs.select-recently-used-on-close` |
| `spaces.wrap_around` | `true`, `false` | `zen.workspaces.wrap-around-navigation` |
| `urlbar.replace_newtab` | `true`, `false` | `zen.urlbar.replace-newtab` |
| `glance.activation_modifiers` | `ctrl`, `alt`, `meta`, `none`; Zen also `shift` | `zen.glance.activation-modifiers` |
| `peek.shift_click`, `peek.other_sites` | boolean | none (Open only) |
| `shortcuts.conflict.<action>` | `ask`, `browser`, `website` (default per kbs table) | `zen-website-conflict` on the `<key>` (`zen` there is `browser` here) |

Only prefs that P0 scenarios or their negative controls set are listed. Negative controls may also set raw Zen prefs through the Zen backend; those are not protocol prefs.

## 10. Test extension channel

The test extension is outside the socket, so one extension source serves both backends. It is a Manifest V3 extension with `tabs` permission and Firefox `browser_specific_settings`. Its background connects to `ws://fixture.test:<port>/ext` on the fixture server and answers:

| Request | Reply |
| --- | --- |
| `{"q": "tabs"}` | `chrome.tabs.query({})` as `[{id, windowId, url, active, pinned, index}]` |
| `{"q": "active", "windowId"}` | `chrome.tabs.query({active: true, windowId})` |
| `{"q": "create", "url"}` / `{"q": "remove", "id"}` / `{"q": "move", "id", "index"}` | Result of `chrome.tabs.create/remove/move` |
| `{"q": "events"}` | `tabs.onActivated/onCreated/onRemoved` events since the last call |

The runner joins replies to the socket model through `Tab.chrome_tab_id`.

## 11. Versioning

`hello.protocol` is `1`. Adding a command, field, event or pref is a v1 change and the new name goes into `implemented` when built. Changing or removing a name, or adding an error code, needs protocol `2`.

## 12. P1 commands (P1, not implemented)

Status: P1, not implemented in Open Desktop yet (M4 parity targets in [P1.md](P1.md)). Until a feature lane implements each command and lists it in `hello.implemented`, the Open backend returns `not_implemented`, which is the declared red-for-the-right-reason verdict.

For the six surfaces below with a `rendered` field, a closed surface reports `false`. An open surface must show a visible control specific to that view. Open reads the DOM after the WebUI receives its model and returns `internal` if the page fails to bind or render. URL-bar-only Little Open uses the native address field. Zen checks the equivalent browser control.

### 12.1 Library

| Command | Args | Result / effect |
| --- | --- | --- |
| `library.toggle` | `window, [tab]` | `{open, active_tab}`. Toggles the Library drawer or switches to `tab`. An unknown section returns `invalid_args` |
| `library.state` | `window` | `{open, active_tab, sections: [string], hidden_tabs: [string], customizing, sidebar_toggle_disabled, closed_window_count, rendered}` |
| `library.customize` | `window, enabled` | `{customizing}`. Enters or exits Library rail customize mode |
| `library.set_tab_hidden` | `window, tab, hidden` | `{hidden_tabs: [string]}`. Hides or restores a rail section; hiding the last visible section → `rejected` |
| `library.history_items` | `window, [closed_tabs=false]` | `[{title, url}]`. Reads History or Recently Closed Tabs entries |
| `library.history_restore` | `window, url` | `{tab}`. Restores a recently closed tab entry from Library History |

#### Archive

These commands exist only in Open. A private window returns `rejected` with `reason: private-window`. See [archive.md](../spec/archive.md).

| Command | Args | Result / effect |
| --- | --- | --- |
| `archive.advance` | `seconds` | Moves the clock that decides when a tab is unused, then looks for unused tabs. Real time and history keep their clock |
| `archive.wake` | none | Acts as if the computer slept and woke now. The quiet time starts again |
| `archive.keeps` | `tab` | `{reason, unused_seconds}`. Why the tab stays now: `pinned`, `essential`, `folder`, `locked-space`, `preview`, `window`, `on-screen`, `blank`, `sound`, `capture`, `download`, `form`, `leave-prompt`, `agent`. Empty if it can leave |
| `archive.list` | `window, [text], [space], [reason=-1], [offset=0], [limit=100]` | `{total, all, rows: [{id, title, url, space, container, has_icon, reason}]}`. `reason`: `0` unused, `1` closed, `2` cleared |
| `archive.restore` | `window, ids, [space], [select=false]` | `{restored, homeless: [id]}`. `homeless` tabs stay archived until the call names a `space` |
| `archive.delete` | `window, ids` | Deletes entries |
| `archive.clear` | `window` | Deletes all entries |

### 12.2 Little Open

| Command | Args | Result / effect |
| --- | --- | --- |
| `little_window.open` | `[url], [container]` | `{window, is_little}`. Opens a Little Open window (URL-bar-only when `url` is omitted). Open shows a page that is already open instead: `window` is then the window that has it, and `is_little` is false for a normal window |
| `little_window.state` | `window` | `{is_little, urlbar_only, sidebar_visible, width, height, open_in_space_visible, rendered}` |
| `little_window.open_in_space` | `window, [space]` | `{window, space, tabs: [OpenTabId]}`. Moves Little Open tabs into the target Space of the regular synced window and closes Little Open |

### 12.3 Space routing

| Command | Args | Result / effect |
| --- | --- | --- |
| `space_routing.set_rules` | `rules: [{reference, open_in, match_type}], [default_external]` | `{count}`. Replaces and persists Space routing rules (`contains`, `equal-to`, `regex`) |
| `space_routing.list_rules` | — | `{rules: [{id, reference, open_in, match_type}], default_external}` |
| `space_routing.match` | `url, [from_external=false]` | `{target}`. Resolves the routing target for `url` without opening a tab |

### 12.4 Boosts

| Command | Args | Result / effect |
| --- | --- | --- |
| `boosts.create` | `domain, [name], [custom_css], [enable_color_boost], [smart_invert], [zap_selectors], [active=true]` | `{id, domain, active}`. Creates a boost for `domain` and applies it live when `active` is true |
| `boosts.update` | `domain, id, [custom_css], [enable_color_boost], [smart_invert], [zap_selectors], [active]` | `{id, domain, active}`. Updates boost fields live on open tabs for `domain` |
| `boosts.state` | `domain` | `{enabled, active_id, boosts: [{id, name, active, custom_css, zap_selectors}]}` |
| `boosts.import_shared` | `domain, custom_css, [zap_selectors]` | `{sanitized_css, zap_selectors}`. Sanitizes a shared boost payload (strips `@import`, `url()`, unsafe selectors) |

### 12.5 Live Folders

| Command | Args | Result / effect |
| --- | --- | --- |
| `live_folder.create` | `window, type, url, [name]` | `{folder}`. Creates a Live Folder (`type`: `"rss"`) and starts its initial fetch |
| `live_folder.get` | `folder` | `{id, type, collapsed, error, item_count, items: [{tab, item_id, url, loaded}]}` |
| `live_folder.refresh` | `folder` | `{ok: true}`. Triggers an immediate refresh of the Live Folder |

### 12.6 Site Control

| Command | Args | Result / effect |
| --- | --- | --- |
| `site_control.open` | `window` | `{open}`. Opens the unified Site Control panel |
| `site_control.close` | `window` | `{open}`. Closes the Site Control panel |
| `site_control.state` | `window` | `{open, security_identity, share_enabled, boost_enabled, boosting, addons: [{id, name}], permissions: [{id, state}]}` |
| `site_control.set_permission` | `tab, permission, state` | `{permission, state}`. Sets an origin permission (`allow`, `block`, `default`) for `tab` |
| `site_control.toggle_permission` | `window, permission` | `{permission, state}`. Toggles a permission row in the open Site Control panel. `protected-media` can return `ask`: the panel closes and the consent prompt opens |
| `protected_media.state` | `tab` | `{module: {supported, enabled, state, progress, error}, site, prompt: {visible, title, text, buttons, bounds}}`. `state` is `off`, `loading`, `downloading`, `ready` or `failed`. `site` is `allow`, `block` or `none` |
| `protected_media.respond` | `tab, button` | Presses `accept` or `cancel` in the consent prompt of `tab` and returns the prompt |
| `protected_media.set_enabled` | `enabled` | Same as the Settings switch. Returns the module state |
| `agents.state` | | `{prompt: {title, text, default, level?, remember?} or null, agents: {list: [{id, name, level, blocked, program, last, working}], asks}}`. The open question about an outside agent, the list in Settings, and whether Open asks about new programs |
| `agents.respond` | `button, level?, remember?` | Selects `level` (default `read`) and the permission for ordinary requests, if the question has them. Then presses `accept` or `cancel` |

### 12.7 Media

| Command | Args | Result / effect |
| --- | --- | --- |
| `media.state` | `window` | `{bar_visible, cards: [{tab, title, artist, playing, muted, visible, index, sharing}]}` |
| `media.action` | `window, tab, action` | `{ok: true}`. Triggers a media card button (`toggle`, `mute`, `next`, `prev`, `focus`, `close`) |

### 12.8 Welcome

| Command | Args | Result / effect |
| --- | --- | --- |
| `welcome.state` | `window` | `{active, stage, page_id, back_enabled, seen_pref, chrome_hidden, title_text, rendered}` |
| `welcome.advance` | `window, [select_essentials]` | `{stage, page_id, active}`. Advances the onboarding splash or wizard step (optionally selecting starter Essentials by index) |
| `welcome.import` | `window` | Opens the import step alone, as Settings does. Every `welcome.*` reply also has `{busy, message, items, payload}`; `payload` is the JSON that the import page gets |
| `welcome.activate` | `window, id` | Selects a source, a profile or a part to import |
| `welcome.back` | `window` | Goes back one step, or closes the import step |

### 12.9 Settings

| Command | Args | Result / effect |
| --- | --- | --- |
| `settings.open` | `[pane]` | `{open, window_count, pane}`. Opens or focuses the singleton Settings window |
| `settings.state` | — | `{open, window_count, pane, filtering, visible_rows, shortcuts_in_filter, width, height, sidebar_expanded, use_single_toolbar, recommended_perf, hw_accel_visible, rendered}` |
| `settings.filter` | `query` | `{filtering, visible_rows, shortcuts_in_filter}`. Updates or clears the Settings filter input |
| `settings.select_layout` | `layout` | `{sidebar_expanded, use_single_toolbar}`. Selects `"single"`, `"multiple"`, or `"collapsed"` in Appearance |
| `settings.set_recommended_perf` | `enabled` | `{recommended_perf, hw_accel_visible}`. Toggles recommended performance settings in Advanced |
| `settings.close` | — | `{open: false}`. Closes the Settings window |

### 12.10 Migration

| Command | Args | Result / effect |
| --- | --- | --- |
| `migration.import_bookmarks` | `window, tree` | `{folders_created, tabs_created}`. Imports a bookmark tree through the bookmarks-as-pinned-folders converter |
| `migration.import_arc_sidebar` | `window, sidebar_json, [profile_id]` | `{spaces_imported, essentials_imported}`. Parses and imports an Arc `StorableSidebar.json` payload |

### 12.11 Share

| Command | Args | Result / effect |
| --- | --- | --- |
| `share.serialize_space` | `window, space` | `{document, valid}`. Serializes a Space to the v1 share schema and validates it |
| `share.parse_url` | `url` | `{type, id}` or `null`. Parses and normalizes a share URL against `share.base_url` |
| `share.validate_document` | `document` | `{valid}`. Validates a share document against the schema and URL scheme guard |
| `share.overlay_state` | `tab` | `{visible, type, title, item_count}`. Reports the share import overlay on `tab` |
| `share.overlay_accept` | `tab` | `{imported: true}`. Confirms import on the share overlay |

### 12.12 Popover

| Command | Args | Result / effect |
| --- | --- | --- |
| `popover.open` | `window, kind` | `{open, anchor_position}`. Opens an anchored popover (`"site-control"`, `"app-menu"`) |
| `popover.state` | `window` | `{open, sidebar_pinned, anchor_position, rendered}`. Reports popover visibility, Compact Mode sidebar pin state, and measured anchor alignment (`null` when closed) |

### 12.13 About

| Command | Args | Result / effect |
| --- | --- | --- |
| `about.open` | — | `{open, window_count}`. Opens or focuses the singleton About dialog |
| `about.state` | — | `{open, window_count, width, app_name, version, engine_version, copied_hint_visible, rendered}` |
| `about.copy_info` | — | `{clipboard_text, copied_hint_visible}`. Clicks build info to copy it and returns clipboard text |
| `about.close` | — | `{open: false, window_count}`. Closes the About dialog via Escape |

### 12.14 Window dragging

| Command | Args | Result / effect |
| --- | --- | --- |
| `window_drag.drag_content` | `window, tab, x, y, dx, dy` | `{drag_started}`. Synthesizes a primary pointer drag in content coordinates and reports whether a native window move started |

### 12.15 Device sync

| Command | Args | Result / effect |
| --- | --- | --- |
| `device_sync.project` | `[uploaded], [profile]` | `{profile, records: [{id, kind, digest, data}]}`. Projects the sidebar and containers of a profile into sync records. `uploaded` is the map of the last records that the server has. Without `profile`, the last used profile answers |
| `device_sync.apply` | `records, profile, [uploaded]` | `{profile, failed: [string], uploaded}`. Applies a batch to the profile it was made for. Refusals → `rejected`: `profile-unavailable`, `no-synced-window`, or a reason of the sidebar store |

### 12.16 Container-specific Essentials

| Command | Args | Result / effect |
| --- | --- | --- |
| `essentials.list` | `window` | `{visible: [OpenTabId], all: [OpenTabId]}`. Lists visible (active Space container) and total Essential tab IDs |

### 12.17 Browser UI

| Command | Args | Result / effect |
| --- | --- | --- |
| `ui.rename_tab` | `window, tab, text, [commit=true]` | `{title, static_label}`. Triggers inline tab rename, enters `text`, and commits (`Enter`) or cancels (`Escape`) |
| `ui.loading_indicator` | `window` | `{visible, long_load}`. Reports the top loading progress bar state |
| `ui.show_toast` | `window, kind` | `{count}`. Displays a toast notification and returns the number of visible toasts of that kind |

### 12.18 Integrations

| Command | Args | Result / effect |
| --- | --- | --- |
| `integrations.show_panel` | `window, tab` | `{open, state, kind}`. Opens the integration hover panel anchored to `tab` |
| `integrations.panel_state` | `window` | `{open, state, kind, prompted, provider_enabled, pill_enabled}` |
| `integrations.panel_action` | `window, action` | `{open, prompted, provider_enabled}`. Executes `"dismiss"`, `"enable"`, or `"close"` on the panel |
| `integrations.set_pill` | `tab, enabled` | `{pill_enabled}`. Toggles the countdown pill on an Essential integration tab |

### 12.19 Performance and Security

| Command | Args | Result / effect |
| --- | --- | --- |
| `perf.idle_state` | `window` | `{vsync_enabled}`. Reports whether the compositor/refresh driver vsync is currently active |
| `security.defaults` | — | `{telemetry_enabled, ai_chat_enabled, gpc_enabled, engine_env_version, marketing_version}` |

### 12.20 P1 actions and prefs (P1, not implemented)

| Action | Zen command |
| --- | --- |
| `unload-all-other-spaces` | `cmd_zenUnloadAllOtherWorkspace` |

| Pref | Default | Zen pref |
| --- | --- | --- |
| `library.enabled` | `true` | `zen.library.enabled` |
| `archive.hours` | `12` | none: Open only. One of `0` (never), `12`, `24`, `168`, `720` |
| `library.history.closed_tabs` | `false` | `zen.library.history.closed-tabs` |
| `boosts.enabled` | `true` | `zen.boosts.enabled` |
| `media.controls_enabled` | `true` | `zen.mediacontrols.enabled` |
| `migration.bookmarks_as_pinned_folders` | `true` | `zen.migration.bookmarks-as-pinned-folders` |
| `migration.bookmarks_max_tabs` | `250` | `zen.migration.bookmarks-as-pinned-folders.max-tabs` |
| `share.base_url` | *(configured)* | `zen.share.base-url` |
| `sidebar.on_right` | `false` | `zen.tabs.vertical.right-side` |
| `window_drag.enabled` | `true` | `zen.view.drag-window-from-content` |
| `device_sync.normal_tabs` | `false` | `zen.spaces-sync.normal-tabs` |
| `spaces.separate_essentials` | `true` | `zen.workspaces.separate-essentials` |
| `tabs.rename_tabs` | `true` | `zen.tabs.rename-tabs` |
| `view.enable_loading_indicator` | `true` | `zen.view.enable-loading-indicator` |
| `integrations.enabled` | `false` (release) / `true` (dev) | `zen.integrations.enabled` |
| `integrations.google_calendar.enabled` | `true` | `zen.integrations.google-calendar.enabled` |
| `integrations.google_calendar.prompted` | `false` | `zen.integrations.google-calendar.prompted` |
| `privacy.global_privacy_control` | `true` | `privacy.globalprivacycontrol.enabled` |
| `privacy.block_third_party_cookies` | `false` (private windows always block) | Open only: "Third-party cookies" at `chrome://settings/cookies` |
| `welcome.seen` | `false` | `zen.welcome-screen.seen` |
