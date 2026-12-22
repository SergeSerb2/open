# Archive

The sidebar cleans itself up and no tab is lost. A normal tab that nobody used moves to the Archive. A tab that a person closes or clears goes there too. [DECISIONS.md](../DECISIONS.md) row 25 sets the behavior.

**Status.** The page runs in Chromium with fake data. No Mac build has run the browser side or `tests/e2e/archive_flows.py` yet.

## When a tab leaves

- The setting is in Settings, Tabs: 12 hours (default), 24 hours, 7 days, 30 days or Never.
- A tab is used when a person selects it, leaves it, or presses a key, clicks or scrolls in it. A load or a reload is not use. The time of last use is in the session record, so it counts while Open is closed or the computer sleeps.
- Nothing leaves in the first 5 minutes after launch or wake.
- The Archive waits while the sidebar loads, takes an import or was not restored.
- At most 20 tabs or splits leave every 2 seconds.
- A tab leaves only after its entry is on disk. The Archive then checks the tab again. If someone used it in the meantime, the tab stays and the entry goes.

These tabs stay: pinned tabs, Essentials, tabs in folders, tabs in a locked Space, a tab on screen with all panes of its split, a tab with an open Peek, an empty New Tab, and a tab that plays sound, uses the camera, microphone or screen, downloads, has typed form text, has a leave prompt, or is controlled by an agent or a debugger. Tabs of Little windows stay too. A split leaves only as a whole.

## What is kept

`<profile>/Open Archive` is a SQLite database. It stays on this device. Each entry has the title, address, icon, Space, container, position, time, reason and the navigation history with page state, so Chromium can restore the scroll position. Private windows and guest profiles have no Archive. There is no limit on size or age.

## Getting a tab back

- The Library section groups tabs by day. Search matches title and address while typing. Filters: Space and reason. The page asks for 100 rows at a time and draws only the rows near the scroll position.
- Click opens a tab. Command-click, Control-click or middle-click restores it in the background. Shift-click selects a range.
- A tab returns to its Space and old position. If its Space was deleted, a menu asks for another one. Panes of a split return as single tabs.
- Reopen Closed Tab and the Archive hold the same tab. When one of them brings it back, the other forgets it.

## Deleting

Clear Data for browsing history deletes entries by the same time range and site. Forgetting a page or a site in the Library does the same. Clear Archive has its own ranges.

## The one note

The first automatic sweep shows one note with Undo for 12 seconds, in a window that is in use. It never shows again.

## Risks

- Device sync sends an automatic archive to other devices as a closed tab.
- An entry for a tab that a person closes is written at once, but the tab does not wait for the disk.
