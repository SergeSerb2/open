# Sidebar WebUI front end

The production front end of the Open Desktop sidebar: the privileged WebUI on
the tab strip model (`docs/desktop/ARCHITECTURE.md` §3). It replaces the
hand-written style kit (`../sidebar-kit/`) with Zen's own sidebar CSS, ported
to our DOM under MPL-2.0 (`docs/desktop/DECISIONS.md` row 8). It renders
Essentials, the Space header, pinned tabs and folders, the separator with
"Clear", New Tab, normal tabs and the footer with the Space switcher, in light
and dark.

The toolbar row and the URL field are not part of it: they stay Chromium Views
(decision 7). The demo page draws stand-ins for them so the whole sidebar
column can be compared with the reference captures.

## Files

| File | License | Purpose |
| --- | --- | --- |
| `tokens.css` | MPL-2.0 | `--open-*` tokens for every page of the browser. Colors and materials are ours (`brand/lift/README.md`); shape, layout and motion come from Zen. |
| `cloths.ts` | Open | The eight named colors of a new Space, and their picker. |
| `sidebar.css` | MPL-2.0 | Layout and components, ported rule by rule. Each block names its Zen source rule. |
| `folder-icon.ts` | MPL-2.0 | The folder icon (back sheet, front sheet, dots). |
| `model.ts` | Open | The snapshot the browser sends (`SidebarModel`) and the actions the sidebar sends back (`SidebarActions`). |
| `render.ts` | Open | `mountSidebar(element, actions)` builds the fixed parts and returns `render(model)`. Rows are reused by id, so focus and hover survive updates. |
| `drag.ts` | Open | `TabDrag`: a drag from the press to the drop, its card, and the keyboard moves. See `docs/desktop/spec/tab-drag.md`. |
| `drag-layout.ts` | Open | Where a drop goes, and the gap: measured once, then moved with `translate`. |
| `space-pager.ts` | Open | `SpacePager`: the pages of all Spaces side by side, theme colors, separate Essentials. See [Space pager](#space-pager). |
| `demo.html`, `demo.ts`, `demo.css` | Open | A static demo driven by fixtures; it runs in a plain browser. `demo.css` holds the Views stand-ins. |
| `tsconfig.json` | | Builds the standalone demo and the modules it uses. |
| `sidebar.html`, `sidebar.ts` | Open | Browser entry point, Mojo bindings, tab actions and Space editor. |
| `BUILD.gn` | Open | Packages the production WebUI with generated Mojo types and the overlay resources. |

The embedded `chrome://open-sidebar/` page calls `Sidebar.Observe`. Only the
WebContents attached to the browser window can bind the interface. The C++
handler sends one snapshot after each batch of changes. Its rows come from
the owning TabStripModel. Essentials appear in every Space.

Right-click a tab to change its kind or move it to another Space. Use the
footer plus button to create a Space and the header menu to rename it.
Use the sidebar context menu to create a Folder, or a tab's menu to create
a Folder from tabs and move a tab in or out. A Folder's menu supports rename,
subfolder creation and unloading its tabs. Click the header to toggle it.
The switcher selects the last active tab in the chosen Space. Selecting
an empty Space shows a blank page without adding a tab. Entering a URL
opens a tab in that Space. Closing the blank closes the window.

On macOS and Windows, open **Lock Space** from a Space header or its
switcher context menu. **Lock This Space** protects the Space at the next
lock event. **Lock Now** locks all protected Spaces in the profile. The
browser sends anonymized rows while locked. The sidebar makes the list
inert, shows the verification status and offers **Unlock** for a native
retry. See [SPACES-S5](../../../docs/desktop/spec/spaces.md#open-desktop-space-lock-verification).

The Chromium build stages this directory via `Desktop/tools/apply-p2.sh`.
It runs the shared `tsrs` wrapper with the generated Mojo types. The demo
uses only the renderer and its plain data model.

### Zen sources

Zen commit `a9b6d24f890de22ec0ea6b547d278431a2c02ed1`
(`/home/serge/.cache/open-desktop/zen-src`). Each MPL file names its sources
at the top.

| Our file | Zen source |
| --- | --- |
| `sidebar.css` | `src/zen/tabs/zen-tabs/vertical-tabs.css`, `src/zen/spaces/zen-workspaces.css`, `src/zen/folders/zen-folders.css`, `src/zen/folders/zen-folder-icon.inc.css`; Firefox `tabbrowser/tabs.css` from the shipped Zen 1.26b `omni.ja` |
| `tokens.css` | `src/zen/common/styles/zen-theme.css`, `src/zen/common/styles/zen-tokens.css`, `src/zen/tabs/zen-tabs/vertical-tabs.css`, `src/zen/spaces/zen-workspaces.css`, `src/zen/folders/zen-folders.css` |
| `folder-icon.ts` | `src/zen/folders/ZenFolder.mjs` (`rawIcon`) |

`folder-icon.ts` carries the folder drawing as SVG path data inside Zen's
MPL code (`ZenFolder.mjs`), not as an icon file; the lead should confirm it
counts as code. Not copied: Zen's name, logos and brand assets, and its UI
icons. The icons in
`src/browser/themes/shared/zen-icons/nucleo/` come from Nucleo, a commercial
third-party set (`zen-icons/sf/NOTE.md`, `fluent/NOTE.md`). Zen's MPL header
cannot license them, so the plus, Library, "Clear" and Space-menu glyphs are
our own (hard rule 1).

## Selectors (Open Mods)

Every element has a `data-open` name and plain state attributes
(`design-system.md` §6): `sidebar[implicit-hover]`, `space-themes`,
`space-theme`, `space-pager[moving][swiping][single]`, `space-strip`,
`essentials-layer`, `essentials[inert]`, `space-page[inert]`,
`space[active][locked]`, `space-scroll[overflowing]`, `space-header`, `space-icon`, `space-name`, `space-actions`,
`pinned-tabs[hide-separator][empty]`, `pinned-list`, `separator`,
`clear-tabs[can-close]`, `tabs`, `new-tab`, `tab-list`,
`tab[essential][pinned][selected][resumes][multiselected][unloaded][audible][changed-url]`,
`tab-background`, `tab-content`, `tab-icon[blank]`, `tab-reset-pin`,
`tab-original-icon`, `tab-label-container[overflowing]`, `tab-label`,
`tab-sublabel`, `tab-close`, `tab-reset`, `folder[collapsed][has-active]`,
`folder-label`, `folder-icon`, `folder-name`, `folder-items`,
`sidebar-footer`, `library`, `space-switcher[space-count][icons-overflow]`,
`space-button[active][no-icon]`, `space-button-icon`, `create-new`. During a drag: `html[dragging-tab]`,
`sidebar[dragging=inside|outside|guest|dropping]`, `[dragged]` on the moving
rows, `drag-layer`, `drag-card`, `drag-card-box`. `tab[hover]` is the static
stand-in for `:hover` that the demo uses for the `hover` capture.

Every Space has its page in the document. Use `[data-open=space][active]` to
reach the one on screen. `tab[resumes]` is the tab that its Space selects when
it becomes active.

## Space pager

The pages sit in one horizontal scroll container with mandatory scroll snap,
so the compositor tracks the fingers and does the momentum and the snap. There
is one empty page at each end.

- **Settle.** The active Space changes once, on `scrollend`, when the pager
  rests on another page (`SettleSpace`). A locked Space asks for
  authentication then. Other changes of the active Space move the pager with a
  smooth scroll, which starts from the current position.
- **End resistance.** A scroll-driven animation holds the first and the last
  page back while the empty page scrolls in. Chromium 160 showed no rubber
  band of its own for this container on Linux or on headless macOS.
- **Direction.** Chromium gives a scroll to the innermost box that can use
  either axis of the first event, so a swipe of 20 degrees scrolled the list.
  `lockDirection` takes the lists out of hit testing for the first two frames
  of a mostly horizontal swipe.
- **Colors.** One opaque layer per Space fades in over the one before. The
  same position goes to the window frame (`BlendSpaces`, `FrameColor` in
  `chrome_views.cc`). `space_theme.h` limits each color so that text keeps
  4.5:1 in every step; `Desktop/tests/webui/space_theme_check.cc` checks it.
- **Reduced motion.** The pages stay in place and cross-fade.

```sh
CHROME=<Chrome for Testing> xvfb-run -a node Desktop/tests/webui/pager_flows.mjs
CHROME=<Chrome for Testing> xvfb-run -a node Desktop/tests/webui/pager_frames.mjs
```

## Narrow Mac header

Use `?frame=mac` with the viewport set to the sidebar width. The demo
reserves the window button area from the minimum-width capture and reads
the page's own navigation history. Run
`xvfb-run -a node Desktop/tests/webui/narrow_flow.mjs` from the repository
root with `CHROME` set to Chrome for Testing after building the demo.
The `narrow_history` flow in `Desktop/tests/e2e/sidebar_reveal_flows.py`
checks the native toolbar against the real sidebar on the Mac.

## Build, run, compare

```sh
cd Desktop/webui/sidebar
npx -y tsrs --noEmit -p tsconfig.json && npx -y tsrs -p tsconfig.json

# Demo in a browser. It loads ES modules, so serve it over HTTP:
python3 -m http.server 8765 --bind 127.0.0.1
# open http://127.0.0.1:8765/demo.html?state=<state>&theme=<light|dark>

# Compare with the captures (from the repo root); PNGs go to .re/sidebar/
/home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/sidebar-kit-compare.py --page sidebar
```

`?state=` takes `default`, `essentials`, `pinned`, `pinned-changed` and
`hover`, in light and dark: the kit's 10 views. (The capture folder holds 14
captures; compact-mode, glance, space-switch and split-view have no kit
view.) Each one copies a reference capture: the same rows, the same order
and the same titles as the kit, with "Ben" in place of the reference
product's name. Three more states are ported from source and have no capture:
`essentials-selected`, `folders` and `spaces`. `cloths` shows five Spaces with
our colors. The captures have Zen's colors, so compare shapes only. Clicks change the fixture and
render again: activate, close (button or middle click), New Tab, Clear, reset
pin, pinned unload, folder toggle and Space switch.

The compare script now passes `--allow-file-access-from-files` (for the ES
modules) and `--virtual-time-budget=2000 --run-all-compositor-stages-before-draw`
to Chrome. The last two let transitions settle before the screenshot, because
the captures show settled states. The kit has no transitions and its numbers
do not change with these flags. `--digits N` prints the means with N
decimals, and a "webui" region gives the part under the URL field.

## Result

Reproduce from the repo root:

```sh
P=/home/serge/.cache/open-desktop/venv/bin/python
$P Desktop/tools/sidebar-kit-compare.py --page kit --digits 4
$P Desktop/tools/sidebar-kit-compare.py --page sidebar --digits 4
```

Mean absolute channel delta (0–255) against the capture. "Column" is the
whole sidebar column, x 0–186, as in the kit README. It includes the demo
stand-ins for the toolbar and the URL field. "WebUI" is the part the WebUI
draws, under the URL field (y 78.5 to the bottom).

| View | Kit column | Sidebar column | Kit WebUI | Sidebar WebUI |
| --- | ---: | ---: | ---: | ---: |
| default | 0.35 (0.3494) | 0.35 (0.3489) | 0.2282 | 0.2276 |
| default dark | 0.30 (0.2978) | 0.30 (0.2969) | 0.2080 | 0.2070 |
| essentials | 0.43 (0.4304) | 0.43 (0.4290) | 0.3169 | 0.3154 |
| essentials dark | 0.31 (0.3074) | 0.30 (0.3039) | 0.2185 | 0.2147 |
| pinned | 0.44 (0.4353) | 0.43 (0.4341) | 0.3223 | 0.3210 |
| pinned dark | 0.39 (0.3921) | 0.39 (0.3896) | 0.3113 | 0.3086 |
| pinned-changed | 0.41 (0.4067) | 0.41 (0.4053) | 0.2910 | 0.2895 |
| pinned-changed dark | 0.37 (0.3655) | 0.36 (0.3630) | 0.2822 | 0.2794 |
| hover | 0.41 (0.4140) | 0.41 (0.4133) | 0.2645 | 0.2638 |
| hover dark | 0.36 (0.3605) | 0.36 (0.3596) | 0.2445 | 0.2435 |

At two decimals the port is lower on 3 views and equal on 7. At four
decimals it is lower on all 10, by 0.0005 to 0.0035. Regions that changed:

| Region (light / dark) | Kit | Sidebar |
| --- | ---: | ---: |
| reset-pin box (Zen's divider transform) | 0.33 / 0.21 | 0.27 / 0.10 |
| hover close button (Zen's bars) | 3.11 / 3.13 | 3.06 / 3.14 |
| selected tab row | 1.28 / 0.97 | 1.27 / 0.96 |
| Essentials tiles | 0.82 / 0.09 | 0.81 / 0.07 |

Every other region equals the kit. What remains is not CSS:

- Text anti-aliasing in Gecko and in Blink: a faint outline round every
  glyph. `text-rendering` (optimizeSpeed, optimizeLegibility,
  geometricPrecision), `font-kerning: none` and `font-synthesis` were tried;
  each scored the same or worse.
- "Ben" in place of the reference product's name: rows with it sit near 1.2,
  rows without it near 0.45.
- Own icons in the stand-ins and the footer: top buttons 1.95, footer 1.45,
  URL field buttons.
- Translucent fills: Gecko lands one level below Blink (hover row (217,217,217)
  against (218,218,218), light element fill (217,218,218) against
  (218,219,219)). The port keeps Zen's formulas.
- Close-button edges: same shape and position, lighter edge pixels in Gecko.

### Deviations from the Zen source (measured)

- **Corners (lead decision).** Zen gives every element `corner-shape:
  superellipse(var(--zen-squircle-value))`, and `design-system.md` §1.3 asks
  for it. Blink's `superellipse(1.3)` does not draw Gecko's corner. On the
  selected tab row (hover view), round scored 1.27, superellipse 1.3 1.56,
  1.2 1.50, 1.1 1.43 and 0.9 1.46. The sidebar draws round corners. This is
  one Linux capture; Windows (2.3) is not measured. The kit's corner rows
  were round too: its backgrounds were pseudo-elements, which its `*`
  corner-shape rule did not reach.
- **Close and reset bars** drop `will-change: transform`. In Blink that hint
  rasters the bars on their own layer: 3.88 with it, 3.05 without.
- **Capture-fitted positions.** Five values come from the reference capture,
  not from a Zen rule, because Gecko's layout puts the element there and the
  ported rule alone does not. Each is marked `capture:` in `sidebar.css`:
  the column inset (x 2–186), the Space name `top: 0.5px`, the "Clear"
  padding 3 3 3 8, the new-tab label start (ink from x 45.5), and the footer
  height 28 and start 2px. A few tokens in `tokens.css` are solved from
  capture pixels the same way (selected-tab mix, window paper, icon opacity)
  and are marked there.

### Behaviour matched to Zen's JS

Written here in `render.ts` (Open code, not copied); the Zen function that
defines each rule is named for reference.

- The separator hides when the Space has no normal tab
  (`ZenSpaceManager.updateShouldHideSeparator`).
- "Clear" gets `can-close` when no unpinned tab is selected, multiselected or
  playing sound (`#getClosableTabs`).
- `implicit-hover` on the sidebar while the pointer is in it
  (`zen-has-implicit-hover`, ZenCompactMode.mjs).

## Browser interface

`sidebar.ts` maps the generated bindings to `model.ts`. The page sends tab
IDs to the browser for activation, close, link drops, kind changes and moves.
The browser checks each ID against the owning window and active Space.

| Mojo field or call | `model.ts` | Used for |
| --- | --- | --- |
| `ShowSidebar(SidebarModel)` with `essentials`, `spaces`, `active_space_id`, `pinned`, `tabs` (the active Space only) | `SidebarModel` | Sections in order; the list a tab is in gives its kind |
| `Row.favicon_url` (a `chrome://favicon2/` URL, or none) | `Tab.favicon` | Favicons, the selected Essential's glow |
| `Row.changed_url { favicon_url, title }` (or none) | `Tab.changedUrl` | Reset-pin box, sublabel |
| `Row.unloaded` (discarded or pending) | `Tab.unloaded` | Half-opacity icon; close instead of reset on pinned tabs |
| `Row.multiselected` | `Tab.multiselected` | Selected fill, close button, "Clear" rule |
| `Row.audible` | `Tab.audible` | "Clear" rule |
| `Folder { id, name, collapsed, revealed, items }`, items a union of row and folder | `Folder`, `Item` | Pinned folders and the tabs that stay visible after collapse |
| `Space { id, name, icon }` | `Space` | Header, switcher |
| `SidebarPage.ShowSpaces(pages, essentials)`: only what changed; `ShowSidebar` follows | `SidebarModel.pages`, `otherEssentials` | The lists of the Spaces that are not active, themes, separate Essentials |
| `SettleSpace(id) => ()` | `SidebarActions.settleSpace` | A swipe came to rest |
| `MoveItems(ids, target) => (error)` | `SidebarActions.moveItems` | Every drop and keyboard move. An error puts the rows back |
| `OpenDropped(target) => (error)` | `SidebarActions.openDropped` | Links, text or files fell here; the browser has them |
| `DragOut(ids, picture) => (canceled)`, `GetDrag() => (offer)` | `SidebarActions.dragOut`, `dragOffer` | A drag leaves the sidebar, or enters from another window |
| `SidebarPage.MoveSelected(down)` | `mountSidebar().moveSelected` | Keyboard command |
| `BlendSpaces(from, to, progress)` | `SidebarActions.blendSpaces` | The window frame follows the colors |
| `NewTab()`, `CloseUnpinned()`, `ResetPinnedTab(id, duplicate)`, `UnloadTab(id)`, `ToggleFolder(id)`, `SwitchSpace(id)`, `OpenSpaceMenu(id)`, `OpenLibrary()`, `CreateNew()` | `SidebarActions` | Buttons |
| `SidebarPage.SetImplicitHover(bool)` | (sets `implicit-hover`) | Zen shows "Clear" and the URL field buttons while the pointer is anywhere in the column, including the Views toolbar above the WebUI; the page sees only its own pointer |
| `CreateFolder`, `RenameFolder`, `MoveToFolder`, `UnloadFolder` | Folder actions | Context menus and the Folder reset button |

## Not built yet

- The Library button is disabled until the drawer is available.

- Collapsed sidebar, Compact Mode, tab rename, Glance child on a tab or
  Essential, scroll edge hairlines, Space header chevron
  (collapse pinned), Essentials unread dot (off in release), arrow-key
  movement between rows (Enter and Space activate the focused row).
- Fonts and sizes for macOS (6px padding, 1.25rem tabs, 17/18px icons) and
  Windows (14px tabs, squircle 2.3): the tokens hold the Linux values.
- NOT VERIFIED against a capture: `essentials-selected` (plate and glow),
  `folders`, `spaces`, reset-pin hover, pinned reset button, button hover and
  press fills, header hover. They follow the ported rules only. The
  `space-switch` capture confirms the switcher box (x 39–149, 110 × 30).
