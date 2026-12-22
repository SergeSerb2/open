# Archive

The sidebar cleans itself up and no tab is lost. A normal tab that nobody used moves to the Archive. A tab that a person closes or clears goes there too. [DECISIONS.md](../DECISIONS.md) row 25 sets the behavior.

**Status.** The page runs in Chromium with fake data. The database code runs against real SQLite files with stand-ins for Chromium's own wrapper. No Mac build has run the browser side or `tests/e2e/archive_flows.py` yet.

## When a tab leaves

- The setting is in Settings, Tabs: 12 hours (default), 24 hours, 7 days, 30 days or Never.
- A tab is used when a person selects it, leaves it, or presses a key, clicks or scrolls in it. The unlock of a locked Space uses all its tabs. A load or a reload is not use. The time of last use is in the session record, so it counts while Open is closed or the computer sleeps.
- A time of last use in the future or before the first Open Desktop is a wrong clock. That tab counts as used now.
- When someone sets the computer's clock, no tab gets older by it.
- Nothing leaves in the first 5 minutes after launch or wake. This wait does not follow the computer's clock.
- The Archive waits while the sidebar loads, takes an import or was not restored.
- At most 20 tabs or splits leave every 2 seconds.
- A tab leaves only after its entry is on disk. Then the rule below runs again for the tab. If the tab was used or its entry was deleted in the meantime, it stays.

## Tabs in use stay

One function has the whole rule: `InUse` in `Desktop/src/open/archive.cc`. It runs before the entry is written and again at the moment of the close. A split leaves only as a whole, so one pane in use keeps all of it. A tab stays when one of these is true:

| Group | What keeps the tab |
|---|---|
| Place | It is pinned, an Essential, in a folder, in a locked Space, on screen, an empty New Tab, or it has an open Peek. Its window is a Little window, or it is opening or closing. |
| Work around the page | It loads. A download that began in it still runs. An agent or a debugger holds it. |
| Work in the page | It has a leave prompt, open files on the disk, a HID or serial device, or a web call. Another page or app captures it. |
| Chromium's own rule | Chromium would not discard it: sound, camera, microphone, screen sharing, Picture in Picture, Bluetooth, USB, a PDF, typed text or a chosen or dropped file. |
| Unknown | Chromium cannot tell its state. |

A tab that was not loaded yet, was discarded or crashed runs no page. Only the first two groups can keep it. A page from a file or an extension is not in use for that reason alone.

Chromium does not count a chosen or dropped file as input. `patches/0144` adds that.

## What is kept

`<profile>/Open Archive` is a SQLite database. It stays on this device. Each entry has the title, address, icon, Space, container, position, time, reason and the navigation history with page state, so Chromium can restore the scroll position. Private windows and guest profiles have no Archive. There is no limit on size or age. If the file is damaged, Chromium's recovery saves what it can read, and the Archive goes on with that.

## Getting a tab back

- The Library section groups tabs by day. Search matches title and address while typing. Filters: Space and reason. The page asks for 100 rows at a time and draws only the rows near the scroll position.
- Click opens a tab. Command-click, Control-click or middle-click restores it in the background. Shift-click selects a range.
- A tab returns to its Space and old position, in a window of its own profile that has this Space. If its Space was deleted, a menu asks for another one. Panes of a split return as single tabs.
- The entry stays in the database while its tab is open, and the list hides it. If Open crashes before the session is saved, the entry shows again. When the tab closes, a new entry replaces the old one.
- Reopen Closed Tab also brings back a tab that the Archive took because nobody used it. The newest one comes first, whoever closed it.
- A tab that comes back from the Archive leaves the recently closed tabs. A tab that comes back with Reopen Closed Tab is open, so the list hides its entry.
- If a page of the entry is damaged, the tab opens the address that the entry itself has. If no address is left, the entry stays and a menu says that the tab is damaged.

## Deleting

- Clear Data for browsing history deletes entries by the same time range, also when no window is open. It ends only after the entries are gone. Forgetting a page or a site in the Library does the same for its addresses.
- An entry goes when the page that it shows is in the range. Otherwise only the matching pages of its history go. A pinned address that matches goes too.
- Clear Archive has its own ranges. It does not touch the tabs of locked Spaces, because the list does not show them.
- Icons and pages go with their entry. The database overwrites deleted data and then gives its free pages back to the disk.
- When a profile is deleted, its entries are cleared before the profile folder goes. After that, nothing opens the database again.

## Other devices

When a tab goes to the Archive, its deletion record in device sync has `archived` with the reason. The other device puts its own copy into its own Archive with the same reason and then closes it. The Archive itself does not sync.

If the reason is "not used" but the other device used the tab in the last 12 hours, or the tab is in use there, the tab stays open. That device reports the record as failed, so sync sends it again later. A tab that a person closed or cleared closes on all devices, as before.

## The one note

The first automatic sweep shows one note with Undo for 12 seconds, in a window that is in use. It never shows again.

## Risks

- An entry for a tab that a person closes is written at once, but the tab does not wait for the disk.
- A restored tab that closes on an empty page writes no new entry. The old entry shows again.
- The saved state of a page that stays can name a forgotten site as the page that led to it. Chromium's recently closed tabs have the same limit.
- Chromium history keeps a visit from before the cleared range, also if its tab closed in the range. The Archive follows that and keeps the entry.
