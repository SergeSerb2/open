# Tab drag

Goal: dragging in the sidebar feels better than in Zen 1.27.1b. Reference for behavior: Zen `src/zen/drag-and-drop/ZenDragAndDrop.js`, `src/zen/split-view/ZenViewSplitter.mjs`, `src/zen/folders/ZenFolders.mjs`.

## Decision: pointer events inside, a native drag session outside

Zen uses the system drag session from the first pixel. The system then owns the picture, and the list shows a 2 px line that jumps from row to row.

| Part | Mechanism | Reason |
| --- | --- | --- |
| Inside the sidebar | Pointer events with capture, in the page | The row moves in the same frame as the pointer. The rows open a real gap. The page owns the 5 px threshold and Escape. HTML drag gives none of these. |
| More than 16 px past the sidebar | `Widget::RunDragDropLoop`, started by the browser (`Sidebar.DragOut`) | The targets are other widgets, windows and displays. The system draws the picture above all of them at the display rate and knows which window is on top. A script cannot start a system drag in the middle of a gesture, so the browser does it. |
| Back in a sidebar, in another window, or links, text and files | `dragover` and `drop` events, into the same target code | One hit test and one gap for all inputs. |

The browser holds the dragged IDs. The drag data has only a marker, so a web page learns nothing and cannot invent a tab drag. During the session, an almost clear widget covers each page area of the profile. It shows the Split View preview and keeps the drag away from the web page.

## Rules

1. A drop is one `MoveItems` call. The page keeps no order. It leaves the gap open until the model with the result arrives. Each model has a serial number, and the reply names the first model with the result. So a drop that changes nothing also ends. Then it swaps the gap for the real rows in one frame. If the browser refuses, the rows go back and a screen reader hears why.
2. The page measures the rows at the start and after each model. A pointer event does arithmetic only. It writes `translate` on the rows between the old and the new gap, and on nothing else.
3. The target is the gap nearest to the dragged row in the *closed* list, which is the list without the dragged rows. It does not depend on the motion under way, so it cannot flicker.
4. Where a folder ends, two gaps have the same position: inside and after the folder. The upper part of the zone is inside. The slot shows the depth.
5. The middle of a closed folder is a target: the icon opens. After 400 ms the folder opens (Zen: 400 ms). Folders opened by a drag close again on Escape, and after a drop elsewhere.
6. Space switch: hold for 500 ms (Zen: 500 ms) within 12 px of a side edge, or for 250 ms on a Space icon. The edge works only after the pointer has moved sideways to it, so a drag straight up or down from the icon column never switches. A drop on an icon moves to that Space. Locked Spaces are skipped, because a switch to one starts authentication.
7. The list scrolls within 40 px of its top and bottom, faster near the edge.
8. Escape restores the Space, the folders and the scroll position.
9. Reduced motion: no transitions. The row still follows the pointer.
10. Keyboard: Accel+Up and Accel+Down on a focused row, and Ctrl+Shift+Page Up and Page Down everywhere (Firefox's keys). They move the selected tabs among their siblings and announce the new position.

## Outside the sidebar

- **Page area.** The preview fills the half of the pane under the pointer that is nearest to it. Zen takes a drop only within a quarter of the edge; here each point of the pane is a target. The web page does not resize until the drop. The tab first moves next to the tab of that pane with `MoveItems`, because a split needs one section, Space and folder. A split has four panes at most. Folders and Essentials take no part, and no preview shows.
- **Pane handle.** Drag the empty part of a pane header onto another pane to swap them. A frame shows the pane that it will swap with.
- **No Open window under the pointer.** The drop makes a new window with its own Spaces there, as in Zen. An Essential stays, and the new window opens its page again. Escape makes no window: the mouse button is still down when the drag ends. A folder does not make a window.
- **Another window.** Synced windows share one sidebar, so the drop is one `MoveItems` call. From or to an unsynced window of the same profile, the browser moves the tab between the windows first. The page asks the browser once per entry what the drag holds. It accepts the drag while it waits, so a fast drop is not lost. Another profile, or private to normal, is refused and shows no gap.
- **Links, text and files.** The browser reads them from its own copy of the drop (`sidebar_drop.h`). The page sends only the position, so it cannot make up a drop and learns no file path. Text goes through the same rules as the command bar: an address or a search. Links and text open only a scheme that each web page may open (Chromium's `IsWebSafeScheme`), and no `data:` page. The navigation has an opaque initiator, so sites and extensions see it as a link from another site. Files open when Chromium's tab strip would open them: a file type that the browser shows, or an unknown one. As in Chromium, there is no limit on the number. The 12 Essentials are checked before a page loads. The tabs open in the background.

## Limits

- The Essentials limit, containers, folder depth and Live Folders are native rules. The page offers the gap and the browser can refuse it.
- Linux: X11 does not report the mouse button after a drag, so Escape outside all windows cannot be told from a drop, and it makes a window. Wayland does not report where a drop outside all windows ends. Both NOT VERIFIED.
- macOS centers the picture of a system drag on the pointer. Patch 0136 puts it where the row was, and stops the picture from sliding back.
- Windows and Linux can find the target page after the drag loop ends. The reply would then call a drop on the sidebar canceled. NOT VERIFIED there; on macOS the drop comes first.
- The native part is not tested in the real browser yet. The flows that need the real mouse are listed in `Desktop/tests/e2e/drag_flows.py`.

## Code

| Part | File |
| --- | --- |
| Page: gesture, hit test, gap | `Desktop/webui/sidebar/drag.ts`, `drag-layout.ts` |
| System drag, preview, new window, dropped links | `Desktop/src/open/tab_drag.cc` |
| Rules of a move, tabs from other windows | `MoveItems`, `CheckTarget`, `TakeTab` in `tab_actions.cc` |
| Pane swap | `SplitPaneHeader` in `chrome_views.cc` |
| Chromium | patches 0135 (build, drop hook), 0136 (drag picture on macOS), 0137 (move commands) |
| Tests | `Desktop/tests/webui/drag_flows.mjs`, `drag_frames.mjs`; `Desktop/tests/e2e/drag_flows.py`; visual journey `drag` |
