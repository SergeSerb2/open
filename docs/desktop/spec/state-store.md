# Sidebar state store

One store per profile owns the sidebar. A window, a setting, a crash or a restart cannot remove it. Behavior follows Zen `ZenSessionManager.sys.mjs` (1.27.1b): a separate sidebar store, read by each new synced window. Private windows have no store.

**Promises.** Each one has one place in the code that keeps it.

| Promise | Kept by |
|---|---|
| The last session is given up only after a good store file is on disk, or after a complete read that found no sidebar | `SidebarStore::ReleaseLastSession()`. `HoldLastSession` keeps the files until then, also when the history is deleted. The Archive keeps its copy of a reopened tab until then |
| Input that cannot be read is never taken for empty, and never deleted or replaced before the store is safe | `ReadWindowRecord()`, `ReadTabRecord()`, the read status of `CommandStorageBackend`, the read-only states of `SidebarFile` |
| A document that lacks a stored pin or split is not written, unless something in a window removed it | `SidebarFile::Write()`. Only `SidebarStore::Release()` and the removal of a container name what may go |
| A split is one row | `Valid()` in `sidebar_file.cc` |
| A sync batch applies only to the profile that it came from | `SidebarStore::id()`: the file ID and the profile path |
| The newest document gets to the disk, or the writer tries until the profile closes | `SidebarFile::Flush()`, also from the destructor |

**Data.** `<profile>/Open Sidebar`, JSON, `version: 2`:

- `spaces`: id, name, icon, theme, container. The list order is the Space order. `active` is the Space for a window that has no session of its own.
- `folders`: id, space, name, parent, collapsed, live.
- `tabs`: each Essential and pin: id, space, saved URL and title, container, icon, custom title, folder, live item.
- `splits`: id, layout, and the 2 to 4 pinned `tabs` in pane order, all in one Space and folder.
- `order`: the saved sequence of tab and folder IDs, in sidebar order.

A file of version 1 had the split in each tab. It is converted when it is read. Containers stay in the profile prefs. `TabStripModel` is the only owner of live tabs. The store is a record of them, not a second model.

| State | Meaning | Edits |
|---|---|---|
| `loading`, `migrating` | The file, or without one the last session of an older build, is being read | Wait |
| `ready` | The windows and the document agree, or the pins are about to be added | Apply |
| `adding` | The document has the pins of an import and the windows do not show all of them | Refused: `sidebar-importing` |
| `failed` | The last session cannot be read, or a record in it is damaged. Nothing is saved | Refused: `sidebar-not-restored` |
| `read-only` | A newer version wrote the file, or this run cannot read it | Refused: `sidebar-read-only` |

`failed` ends when a later start reads the session, or with the button "Use this sidebar".

**Update.** 250 ms after a change, and at once before the last synced window closes and on quit, the store does two steps. `Seed()` puts stored pins, splits and the order that the windows lack back into them. `Snapshot()` then records all synced windows. A window that closes or restores, and a quit, remove nothing.

**Writer.** The write is atomic, on a sequence that blocks shutdown, after a copy of the current file to `Open Sidebar.bak`. After an error the current file stays, the sidebar shows the reason, and the writer tries again after 1 s, then with waits up to 1 minute.

**Damaged file.** A file is good only if every row is valid. A damaged file becomes `Open Sidebar.damaged-<time>`, and the last good copy is used. If both copies are damaged, both are kept and the sidebar starts empty with a message. The old session is not a substitute.

**Session.** While the store is on disk, the session record of a synced window has only its own state: active Space and last tabs. Before that, and for an unsynced window, it has the whole sidebar. A record over 32 KB is saved in pieces with a checksum, because Chromium drops longer values. On a restore the store decides what a pin or a split is: `Reconcile()` adds the page history of the session and turns pins that the store does not know into normal tabs. An unsynced window keeps its own sidebar, never mixes with a synced one, and comes back from the closed windows with it.

**Windows.** Synced windows share one sidebar. The saved sequence says only how the strips of different windows interleave and where an empty folder is. For all else the strip wins. `MoveItems` is the one native move. It checks everything first, and moves a split as one unit.

**Migration.** It runs once, when neither store file exists. It reads the synced windows of the session that is being restored, or of the last session, and the `open.folders` pref.

**Imports.** `Add()` saves the current sidebar and all new rows in one write. The tabs follow in short tasks. If the import stops, the store inserts the missing pins, also at the next start. Normal tabs are not in the store: import again to add them.

**Device sync.** It changes live windows only, and the store saves the result. When another device deletes a folder, only the children that it knew are deleted.

**Containers.** The delete question gives the number of pinned tabs that use the container, live or stored. A pin without its container does not load and asks on the first click. If the container comes back, the pin gets a new page in the right storage.
