# The start page

What a window shows when nothing is open: the cloth of the balloon in the color of the Space, its seams from the side, and one line, "Type to go anywhere", with the shortcut of the address bar. It is calm on purpose. Nothing moves, and there are no shortcuts, no news and no search box of its own.

## Where

- An empty Space: a new window, a start without tabs, the last tab closed, a Space without tabs, a Private window. It is the blank of the Space (`kLockTab` in `tab_data.cc`), so it has no row in the sidebar, no renderer and no entry in the session.
- A tab with Chromium's new tab page, also as half of a split. `RewriteNewTab` sends `chrome://newtab` and its two relatives to `about:blank` and keeps the address. This tab has a row, "New Tab".
- Chromium's new tab page and its Incognito page never load. The page of a policy or of an extension that the person installed still wins (`OwnsNewTab`). Then a new window opens a tab with that page.
- A locked Space and a preview of a tab in another window do not show it. Little Open shows the cloth without the line.
- The page of a policy counts also when its address is `about:blank`.
- "Continue where you left off" with only start pages at the end gives the start page in the same Space. Restore in the bubble after a crash puts the active page on screen and removes the blank.
- `ShowStart()` in `tab_actions.cc` is the only place that decides between the empty Space and a tab.
- Accel+W on the only tab of a window still closes the window, and on the start page, too.

## How it looks

- The window draws it (`start_page.cc`), so the first frame has the right color. No page loads.
- It fills the page area to the edges of the window, without card, gap and shadow (`FrameMode::start_page`). In a split, or beside a side panel or the Library, it is a card like a page.
- All seams bend the same way, with uneven steps. No two of them close, and no strip stands around the line. The lighter cloth runs out of the window.
- The line is where the field of the address bar opens. A low or short pane uses its middle.
- A Private window adds one sentence: "History and cookies from Private windows are gone once you close them all."
- Under the line is the one place for quiet messages: `StartPageMessages()` for native ones. The message after two crashes is drawn by `webui/sidebar/page.css` and stands at the same place.

## Commands

`LacksPageFor()` in `tab_actions.cc` is the one list of commands that need a page: for example Reload, Find, Print, Zoom, Bookmark, Copy URL, Duplicate Tab, View Source and Developer Tools. They are off on every blank, also in a locked Space. The menu bar, the "…" menu, the shortcuts and the command bar all ask it through `BrowserCommandController::IsCommandEnabled`. A New Tab row keeps Chromium's commands.

## Extensions

An extension never sees the blank: not in `tabs.query`, `windows.getAll`, `tabs.get` or the tab events. So `tabs.query({active: true})` gives an empty list in an empty Space. An `index` is the real place in the window, so it can have a gap while the blank is there. A click on an extension's button on the start page gives a tab with the ID -1 (`tabs.TAB_ID_NONE`).

## The keyboard

- The start page has the keyboard. The address bar stays closed until the first key that writes text: a letter, a digit, a sign, a dead key, the first key of an input method, or paste.
- `Host::Key` in `overlays.cc` opens the bar while it looks at that key and lets the same key go on, so the field gets it once. On Linux the input method must see the key again with a field. On Windows with a Chinese, Japanese or Korean keyboard the first key only opens the empty bar, because the input method has already seen it without a field.
- Shortcuts, Space, Tab, arrows and Esc do not open the bar. A key that repeats does not either.
- A click on the line opens the bar. For a screen reader it is a button with its name and shortcut in the group "Start page".

- The start page gets the keyboard only when no dialog and no crashed page is in the pane.
- `ContentsWebView` gives a screen reader the start page in place of the empty document below it.

Known limits: on Windows the first key is lost with a Chinese, Japanese or Korean keyboard, also in its Latin mode. Other Windows input methods, such as Vietnamese Telex, get the first key as a plain letter. A window with its own Spaces does not bring them back when it closed with only a start page. On Wayland an input method of the compositor gets the first key as a Latin letter. Edit > Paste in the Mac menu bar is off while the start page has the keyboard; the shortcut works.

## Tests

`Desktop/tests/e2e/start_flows.py` covers the places, a Private window, an extension with its own page, the keys, paste, a dead key (Mac), the Space colors in light and dark, the first frames of a new window, Restore after a crash, a quit with only start pages, the commands, what an extension sees, the accessibility tree, and "Move to New Window" on the only tab of another window.

By hand:

- Japanese, Chinese and Korean input methods on macOS and Linux: open a window, type "ka" and read "か" once in the address bar. On Windows: the first key opens the empty bar, then "ka" gives "か", and no Latin letter appears.
- A dialog of a page over a New Tab row keeps the keyboard.
- The policy `NewTabPageLocation` with `about:blank` gives an empty page.
