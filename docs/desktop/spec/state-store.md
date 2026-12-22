# Sidebar state store

One store per profile owns the sidebar. A window, a setting, a crash or a restart cannot remove it. Behavior follows Zen `ZenSessionManager.sys.mjs` (1.27.1b): a separate sidebar store, read by each new synced window. Private windows have no store.

**Data.** `<profile>/Open Sidebar`, JSON, `version: 1`:

- `spaces`: id, name, icon, theme, container. The list order is the Space order. `active` is the Space for a window that has no session of its own.
- `folders`: id, space, name, parent, collapsed, live.
- `tabs`: each Essential and pin: id, space, saved URL and title, container, icon, custom title, folder, live item, split.
- `order`: the saved sequence of tab and folder IDs, in sidebar order.

Containers stay in the profile prefs. `TabStripModel` is the only owner of live tabs. The store is a record of them, not a second model.

**States.** One store object per profile. Tab lookups, duplicate checks and sync batches use the profile too.

| State | Meaning | Edits |
|---|---|---|
| `loading` | The file is being read, off the UI thread. The sidebar shows no rows | Wait |
| `migrating` | No file. The last session of an older build is being read | Wait |
| `ready` | The windows and the document agree, or the pins are about to be added | Apply |
| `adding` | The document has the pins of an import and the windows do not show all of them | Refused: `sidebar-importing` |
| `failed` | The last session cannot be read. Nothing is saved | Refused: `sidebar-not-restored` |
| `read-only` | A newer version wrote the file, or this run cannot read it | Refused: `sidebar-read-only` |

`WhenSettled()` runs a task when the store is out of the first two states and the stored pins are in a window. An edit that cannot wait asks `Refusal()` and shows its reason. `failed` ends when a later start reads the session, or when the user selects "Use this sidebar".

**Writer.** Only `SidebarStore` writes. It takes one snapshot of all synced windows of the profile. `SidebarFile` gives each document a number (`dirty`) and records the last number that is on disk (`committed`). The write is atomic, on a sequence that blocks shutdown. The writer first copies the current file to `Open Sidebar.bak`. If the copy or the write fails, the current file stays, the writer tries again after 1 s, then with longer waits up to 1 minute, and once more on quit. The sidebar shows one message with the reason until a write succeeds.

**Damaged file.** It becomes `Open Sidebar.damaged-<time>`, the last good copy is used, and the event is logged as an error. If both copies are damaged, both are kept, the event is logged, and the sidebar starts empty with a message. That stays true on the next start: the old session is not used as a substitute. A file is good only if every row is valid. A file that exists but cannot be read is not damaged: it is never replaced.

**Imports.** `SidebarStore::Add()` works only in `ready`. In one write it saves the current snapshot together with the rows of the import, and it shows the new Spaces and folders. The state is `adding` while the tabs follow in short tasks. No snapshot is written, because it would drop the pins that are not live yet. `FinishAdd()` returns to `ready`. If the import stops, or its window closes, the store inserts the missing pins into an open window, or at the next start. Normal tabs that were not inserted are not in the store: import again to add them.

**Write moments.**

- 250 ms after a change (coalesced).
- At once: before the last synced window closes, before the first window closes on quit, and after migration.
- Never: in a state other than `ready`; while a synced window restores, transfers tabs or is not seeded; after quit starts, unless the quit is canceled; when no synced window is open. A pin that is absent because its window closed is not a deleted pin.

**Seeding rule.** A synced window with no open peer takes Spaces, folders and `active` from the store when it is created. When it has its first tab, each stored pin that is not live is added, unloaded. This step is safe to repeat. It covers the Dock, Cmd+N, Little Open, "Open previous windows and tabs" off, and a start after a crash.

**Session.** The window session holds geometry, normal tabs, the active Space and the last tab of each Space. Chromium also keeps the page history of a pin there, by ID. On restore the store decides if a tab is a pin, and its Space, folder and label. A stored pin that the session does not have is added. A session tab that the store does not know becomes a normal tab. If the session has no synced window, one is added. A closed window that was unsynced opens again unsynced, with its own Spaces.

**Multi-window rule.** Synced windows share the store and one sidebar. In one window, the strip is the only order. The saved sequence answers only two questions that no strip can answer: how the strips of different windows interleave, and where an empty folder is. Where a strip and the sequence differ, the strip wins. An unsynced window keeps its own Spaces and folders in its session record, and never writes the store. It is not a peer, so the main window can be the last synced window while a blank window is open.

**Moves.** `MoveItems` is the one native move: tabs or a folder, to a section, Space, folder and neighbor. It checks everything first. Then it moves tabs in the strip of the window that owns them. A neighbor in another window changes the sequence, not the owner. A split moves as one unit, once.

**Migration.** It runs once, when neither store file exists. It reads the old windows (Spaces, pins, membership, `positions`) and the `open.folders` pref, puts the old visible order into the strips, and writes the store. The input is the session that is being restored, or the last session when the window opens without a restore. Chromium keeps that session on disk until the first good store file exists (`HoldLastSession`). A session that cannot be read completely gives the state `failed`, never an empty sidebar. The old pref stays on disk but is not read again.

**Device sync.** It reads and changes live windows only. It places incoming order with the same strip move as a local change, and the store then saves the result. The store file is local and is not a sync format. A batch names the profile that it was made for, and is refused for another one or when the store refuses edits. When another device deletes a folder, only the children that it knew are deleted. The others move out, to the place of the folder.

**Containers.** The delete question gives the number of pinned tabs that use the container, live or stored. The user removes them or keeps them without a container. A pin whose container is missing stays unloaded and asks on the first click. It never opens in the default storage by itself.
