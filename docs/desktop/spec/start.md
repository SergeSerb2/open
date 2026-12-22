# The start page

What a window shows when nothing is open: the cloth of the balloon in the color of the Space, its seams from the side, and one line, "Type to go anywhere", with the shortcut of the address bar. It is calm on purpose. Nothing moves, and there are no shortcuts, no news and no search box of its own.

## Where

- An empty Space: a new window, a start without tabs, the last tab closed, a Space without tabs, a Private window. It is the blank of the Space (`kLockTab` in `tab_data.cc`), so it has no row in the sidebar, no renderer and no entry in the session. An extension sees no tab in such a window.
- A tab with Chromium's new tab page, also as half of a split. `RewriteNewTab` sends `chrome://newtab` and its two relatives to `about:blank` and keeps the address. This tab has a row, "New Tab".
- Chromium's new tab page and its Incognito page never load. The page of a policy or of an extension that the person installed still wins (`OwnsNewTab`). Then a new window opens a tab with that page.
- A locked Space and a preview of a tab in another window do not show it. Little Open shows the cloth without the line.
- `ShowStart()` in `tab_actions.cc` is the only place that decides between the empty Space and a tab.
- Accel+W on the only tab of a window still closes the window, and on the start page, too.

## How it looks

- The window draws it (`start_page.cc`), so the first frame has the right color. No page loads.
- It fills the page area to the edges of the window, without card, gap and shadow (`FrameMode::start_page`). In a split, or beside a side panel or the Library, it is a card like a page.
- All seams bend the same way, with uneven steps. No two of them close, and no strip stands around the line. The lighter cloth runs out of the window.
- The line is where the field of the address bar opens. A low or short pane uses its middle.
- A Private window adds one sentence: "History and cookies from Private windows are gone once you close them all."
- Under the line is the one place for quiet messages: `StartPageMessages()` for native ones. The message after two crashes is drawn by `webui/sidebar/page.css` and stands at the same place.

## The keyboard

- The start page has the keyboard. The address bar stays closed until the first key that writes text: a letter, a digit, a sign, a dead key, the first key of an input method, or paste.
- `Host::Key` in `overlays.cc` opens the bar while it looks at that key and lets the same key go on, so the field gets it once. On Linux the input method must see the key again with a field, and on Windows only the input methods for Chinese, Japanese and Korean.
- Shortcuts, Space, Tab, arrows and Esc do not open the bar. A key that repeats does not either.
- A click on the line opens the bar. For a screen reader it is a button with its name and shortcut in the group "Start page".

Known limits: on Wayland an input method of the compositor gets the first key as a Latin letter. Edit > Paste in the Mac menu bar is off while the start page has the keyboard; the shortcut works.

## Tests

`Desktop/tests/e2e/start_flows.py` covers the places, a Private window, an extension with its own page, the keys, paste, a dead key (Mac), the Space colors in light and dark, and the first frames of a new window. The first keys of Japanese, Chinese and Korean input methods need a hand test: select the input method, open a window, type "ka" and read "か" once in the address bar.
