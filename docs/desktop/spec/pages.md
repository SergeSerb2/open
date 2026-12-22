# The pages of the app

Two pages belong to the browser itself: "Open basics" and "What's new". Both live in the Lift world (DECISIONS 37, 40, 43), share one design (`Desktop/webui/pages/`) and one host, `chrome://open-pages`.

## The host

- `Desktop/src/open/pages_ui.cc` serves three paths: `basics`, `news` and `peek`. Everything is in the app. No page makes a network request.
- The content policy is the one of the sidebar page. A page of the web can neither open nor embed the host.
- `basics` and `news` each have their own Mojo interface (`pages.mojom`). A page gets it only while its tab shows exactly that address. `peek` has none.
- A Private or Guest window has no such page. Its menus do not offer "Open basics", and "What's new" opens the releases on the web.

## Open basics

- It is the first page after the setup, in the folder "Open basics". It loads before the setup covers the window, so the sail carries a real picture and the landing has no blank moment. A first launch with a link keeps the page of the link in front.
- Five moves: the command bar, another Space, a Peek, Split View, Compact Mode. A click on a sail does the move.
- Done means that the person did it, on this page or anywhere else. The small film of a sail never counts. The list is in the profile preference `open.basics.done`. There is no way back to "not done", no count and no reminder.
- A key is shown as the person has set it. Without a shortcut there is no key and no word about one.
- With one Space, the second sail offers to make a second one.
- Peek: only from exactly `chrome://open-pages/basics` to exactly `chrome://open-pages/peek` (`IsBasicsPeek`). All other `chrome:` addresses stay closed for Peeks.
- Split: Split View takes no tab from a folder. The page then opens again as a normal tab, and that tab splits.
- It is in the Help menu, too.

## What's new

- The words come from `Desktop/site/content/releases.json`, the file of the landing page. The build packs it into the app. The app drops notes of versions newer than itself.
- It opens by itself once, after an update to a version with a `feature` entry that the person has not had yet. A first launch, a `fix` or `security` update, a Private window and a second start of the same version open nothing. An update that waits is still the quiet row of [updates.md](updates.md).
- It waits until the last session is back. It never takes the place of a page. If the window shows the [start page](start.md), the page opens there. If not, it opens in the background, and its row in the sidebar has a dot until somebody looks at it.
- Settings > General > "Open What's new after an update" turns it off (`open.news.after_update`). The setting belongs to a profile. The last version whose page opened by itself is `open.news.version` in Local State, for all profiles. It is on disk before the page loads, and it never goes back to an older version.
- It opens from Help, from About and from Settings at any time. While the file has no release, these open the releases on the web, and the address itself shows a short message with the link.
- The flight stops drawing in a hidden tab. Reduce Motion, a computer without WebGL2, a slow one and the energy saver of the system get still pictures. The person keeps the stop when that changes.

## Tests

- `Desktop/tests/webui/pages_flows.mjs`: the pages with a stand-in for the browser.
- `Desktop/tests/e2e/pages_flows.py`: the real browser. A test brings its own notes with `--open-test-releases=<JSON>`. Only a build with DCHECKs knows this switch, so a release build can show no test entry.
