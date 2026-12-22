# Sidebar state store

Each regular profile has one shared sidebar in `Open Sidebar`. Private windows have no store. Chromium owns session restore. Open reads no session file on its own and never holds the last session.

## Promises

1. **First start.** If neither copy exists, let Chromium restore according to its settings. After restore, take the live synced windows and their Open metadata as the first document.
2. **Preserve input.** Read only version 2. An unknown version or an I/O error in either copy makes the store read-only. Leave both files untouched. Keep damaged files under timestamped names. Recover from a valid backup if possible. If both copies are lost, report the loss and start without shared pins. A damaged window record stays separate from the shared sidebar.
3. **Keep unremoved pins and panes.** A close, unpin, deletion, move out of the shared sidebar, separation or sync edit names the affected pin or split membership for one snapshot. Rejoining cancels separation. When fewer than two panes remain, dissolve the split. If other rows are missing, restore them from the previous document, save the other edits, log the recovery and show one notice.
4. **One row per split.** Each row has a unique token, layout and two to four distinct pinned tabs in pane order, all in one Space and folder. Restore them in one strip. A matching token alone does not prove membership.
5. **One profile per sync batch.** Bind each projection and subsequent apply to the file ID and profile path.
6. **Save the newest document.** Snapshot after 250 ms, before the last shared window closes and on quit. Write the last good primary to `Open Sidebar.bak` before atomic replacement. Report errors and retry after one second, doubling up to one minute. Flush the latest pending generation at profile shutdown.

## State and ownership

| State | Behavior |
|---|---|
| `loading` | Wait for the file read. |
| `ready` | Seed missing pins, reconcile splits and accept edits. |
| `adding` | `Add` has saved the imported rows together. `FinishAdd` fills gaps after batch insertion. |
| `read-only` | Refuse shared edits and writes. |

The document stores Spaces, folders, pins and Essentials, splits, sidebar order and a default active Space. Live strips own tabs. `MoveItems` moves a split as one unit. Container deletion asks about live and stored pins.

Synced windows save their selection and page history in Chromium. Until the first durable write, and always for unsynced windows, session records also contain full sidebar metadata. Large records use 32 KiB pieces and a checksum. The Archive must keep its copy of a reopened tab until a successful session write covers that insertion. Sidebar durability and elapsed time cannot establish this.
