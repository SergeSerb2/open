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
- `glance_parent` is set on a Glance tab. `glance` is set on a parent that has an open Glance.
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
  "sidebar": {"visible": true, "side": "left", "width": 240, "expanded": true},
  "compact": {"enabled": false, "sidebar_held": false},
  "urlbar": {"open": false, "floating": false, "newtab": false,
             "search_mode": "null|commands|spaces", "query": "",
             "results": [{"type": "action|space|tab|url|search", "title": "…", "action": "…|null", "space": "SpaceId|null"}]},
  "content": {"tab": "OpenTabId", "live": true},
  "split": {"id": "SplitId", "layout": "vsep", "panes": [{"tab": "OpenTabId", "active": true}]},
  "glance": {"tab": "OpenTabId", "parent": "OpenTabId", "parent_interactive": false},
  "focus": {"area": "page|urlbar|sidebar|glance|popup|none", "tab": "OpenTabId|null"},
  "toasts": [{"kind": "shortcut-blocked|split-limit|…"}]
}
```

`split` and `glance` are `null` when not shown. `content.live` is false when the window shows a placeholder preview for a tab whose live page is in another window (window sync).

### Layout

`ui.layout` returns `{"scale": 2.0, "client": {"width": 1440, "height": 900}, "regions": {NAME: {"x","y","width","height","visible"}}}`. Units are device-independent pixels from the top-left of the window's client area. Region names: `sidebar`, `essentials`, `space_switcher`, `urlbar`, `toolbar`, `content`, `glance`, `tab:<OpenTabId>` (row or tile), `pane:<OpenTabId>`. A region that does not exist is absent.

## 7. Commands

`→` gives the result. Arguments in `[]` are optional.

### 7.1 Session and app

| Command | Args | Result / effect |
| --- | --- | --- |
| `hello` | — | `{protocol: 1, product, version, engine: {version, commit}, os, arch, implemented: [cmd]}` |
| `app.quit` | — | Normal quit path (the one Quit uses). Responds, then the process exits |
| `pref.set` | `name, value` | Sets a pref from the table in §9. Unknown name → `invalid_args` |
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
| `input.type` | `window, text` | Text input to the focused element |
| `input.click` | `window, target, [modifiers=[]], [button="left"], [count=1]` | Mouse down and up at the target's center. Result: `{x, y}` used |
| `ui.context_menu` | `window, [tab], [action="open"]` | Opens (`action: "open"`, requires `tab`) or closes (`action: "close"`) the tab context menu overlay for `tab`. Result: `{open, tab?, x?, y?, items?}` |
| `command.run` | `window, action` | Runs the command bound to `action` (§9.1) through the command table. Use it only for commands that have no default key or button in P0 |

**Chords.** `Mod+…+Key`. Modifiers: `Accel` (Cmd on macOS, Ctrl elsewhere), `Ctrl`, `Alt` (Option on macOS), `Shift`, `Meta`. Keys use DOM `KeyboardEvent.key` names: `W`, `1`, `Tab`, `Enter`, `Escape`, `ArrowLeft`, `` ` ``.

**Click targets.**

| Target | Resolves to |
| --- | --- |
| `{surface: "sidebar", tab}` | The tab's sidebar row or Essentials tile in `window` |
| `{surface: "pane", tab}` | The tab's content pane (split or single) |
| `{surface: "page", tab, selector}` | The first element matching the CSS selector in the tab's page |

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
| `glance.activation_modifiers` | `shift`, `ctrl`, `alt`, `meta` | `zen.glance.activation-modifiers` |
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
