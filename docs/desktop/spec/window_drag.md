# Window dragging

Source dirs: `src/zen/window-drag/`, `src/zen/drag-and-drop/`, `src/zen/common/sys/ZenActorsManager.sys.mjs`, `prefs/zen/view.yaml`. Zen tests: 1 file (see [../zen-browser-tests.md#area-window_drag](../zen-browser-tests.md#area-window_drag)).

## Behaviors

B1. Primary-button press on a non-interactive area inside the top drag strip of a web or file page, followed by pointer movement exceeding the drag threshold → clears any stray text selection and starts an OS-native window move. (`src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:100-191`, `src/zen/window-drag/actors/ZenWindowDragParent.sys.mjs:23-33`)
B2. Actor registration scope → window dragging from content only attaches to top-level `browsers` content in `web` and `file` remote processes when `zen.view.drag-window-from-content` is true; subframes and iframes never initiate window drags. (`src/zen/common/sys/ZenActorsManager.sys.mjs:72-88`, `src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:122-126`)
B3. Drag strip height calculation → the eligible top zone height equals `contentWindow.innerHeight` multiplied by `zen.view.drag-window-from-content.height-percentage` clamped to `[0, 100]` divided by 100; pointer presses with `clientY` strictly greater than that height do not track. (`src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:86-90`, `src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:127-129`)
B4. Input filtering on pointer press → synthetic (untrusted) events, non-primary buttons, chorded buttons (`buttons !== 1`), multi-clicks (`detail !== 1`), already default-prevented events, and any modifier key (`Ctrl`, `Alt`, `Shift`, `Meta`) are ignored; fullscreen and pointer-lock documents are also ignored. (`src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:62-66`, `src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:106-121`)
B5. Interactive content exclusion → a press is rejected if the target is native anonymous (such as a scrollbar), selectable text (`user-select !== "none"`), a non-element node, or has any flattened-tree ancestor that is editable, HTML-draggable, interactive HTML content (links, form controls), an `<audio>`/`<canvas>`/`<video>` tag, focusable (`tabIndex >= 0` other than `<body>` or `<html>`), or carries an interactive ARIA role (`button`, `checkbox`, `combobox`, `grid`, `link`, `listbox`, `menu`, `menubar`, `menuitem`, `option`, `radio`, `scrollbar`, `searchbox`, `slider`, `spinbutton`, `switch`, `tab`, `textbox`, `toolbar`, `tree`, `treegrid`). (`src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:25-49`, `src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:233-288`, `src/zen/window-drag/nsZenWindowDragUtils.cpp:20-35`)
B6. Effective cursor exclusion → even when the DOM target appears non-interactive, a press is rejected if the resolved cursor at `(clientX, clientY)` (including `cursor: auto` resolution) is an interactive or resize cursor (`pointer`, `cell`, `crosshair`, `text`, `vertical-text`, `move`, `grab`, `grabbing`, all directional/edge/column/row resize cursors, or `all-scroll`). (`src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:257-261`, `src/zen/window-drag/nsZenWindowDragUtils.cpp:38-88`)
B7. Drag start distance threshold (normal vs. snapped) → while tracking, the child queries the parent for snapped state (`STATE_MAXIMIZED` or root `tiled` attribute). Normal windows require 4 CSS px of Euclidean screen travel (`4 * devicePixelRatio` device px); maximized or tiled windows require 50 CSS px (`50 * devicePixelRatio` device px) before starting the native move. (`src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:23-24`, `src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:145-184`, `src/zen/window-drag/actors/ZenWindowDragParent.sys.mjs:48-53`)
B8. Gesture cancellation and click suppression → if a `dragstart` or `unload` occurs, or if `mousemove` arrives with primary button released (`!(buttons & 1)`), tracking resets cleanly. If a native drag started, subsequent `mousemove` calls `preventDefault()`, and `mouseup` prevents default and suppresses the click event. A new `mousedown` while stale tracking is active resets and re-evaluates normally. (`src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:77-82`, `src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:101-105`, `src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:160-202`)
B9. Parent fullscreen guard and automation hook → when receiving `ZenWindowDrag:StartDrag`, the parent ignores windows in `STATE_FULLSCREEN`; under automation (`Cu.isInAutomation`), it notifies the observer topic `zen-window-drag-started` instead of entering the blocking OS move loop. (`src/zen/window-drag/actors/ZenWindowDragParent.sys.mjs:23-32`)
B10. Disabling the feature via pref → setting `zen.view.drag-window-from-content` to `false` disables the actor so drags in the top content strip no longer move the window. (`src/zen/common/sys/ZenActorsManager.sys.mjs:87`, `src/zen/tests/window_drag/browser_window_drag_basic.js:89-112`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `zen.view.drag-window-from-content` | `true` (`prefs/zen/view.yaml:49-50`) | Enables dragging the browser window from empty non-interactive regions at the top of web content. Exposed as a toggle in Advanced settings (`src/zen/settings/panes/advanced.inc.xhtml:51`). |
| `zen.view.drag-window-from-content.height-percentage` | `5` (`prefs/zen/view.yaml:52-53`; fallback `10` in `ZenWindowDragChild.sys.mjs:13`) | Percentage of viewport height from the top edge (`0`–`100`) eligible to initiate a content-area window drag. |

## Shortcuts

None.

## Visual values

- Top drag region height: `innerHeight * clamp(zen.view.drag-window-from-content.height-percentage, 0, 100) / 100`, default 5% of content viewport height (`prefs/zen/view.yaml:52-53`, `src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:86-90`).
- Drag start threshold (unsnapped window): `4` CSS px scaled by `devicePixelRatio` (`src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:23`, `src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:175-176`).
- Drag start threshold (maximized or tiled window): `50` CSS px scaled by `devicePixelRatio` (`src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:24`, `src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:175-176`).

## Motion

None. Once triggered, window movement is handed off directly to the operating system's native window move loop (`src/zen/drag-and-drop/nsZenDragAndDrop.cpp:29-58`).

## Platform differences

- **macOS**: Synthesizes an `NSEventTypeLeftMouseDragged` event at `[NSEvent mouseLocation]` converted to window coordinates and invokes `[NSWindow performWindowDragWithEvent:]` (`src/zen/drag-and-drop/nsZenNativeWindowMove.mm:14-35`).
- **Windows**: Calls `::ReleaseCapture()` and posts `WM_NCLBUTTONDOWN` with `HTCAPTION` to the window `HWND` (`src/zen/drag-and-drop/nsZenDragAndDrop.cpp:32-39`).
- **Linux (GTK)**: Reads pointer root coordinates via `gdk_device_get_position()` and calls `gdk_window_begin_move_drag_for_device()` on the toplevel `GdkWindow` for button 1, working on both X11 and Wayland (`src/zen/drag-and-drop/nsZenDragAndDrop.cpp:40-54`).

## Firefox dependencies

- `JSWindowActorParent` / `JSWindowActorChild` registered via `ActorManagerParent` with `mozSystemGroup` capture listeners (`src/zen/common/sys/ZenActorsManager.sys.mjs:72-88`) → Chromium equivalent (guess): a Blink/RenderFrameObserver or content-side input hook coupled over Mojo IPC to the browser-side `BrowserView` / `Widget`.
- `nsIContent::IsEditable()`, `nsContentUtils::ContentIsDraggable()`, `Element::IsInteractiveHTMLContent()`, and `nsIFrame::GetCursor()` (`src/zen/window-drag/nsZenWindowDragUtils.cpp:20-88`) → Chromium equivalent (guess): Blink `HitTestResult` + `Node::IsContentEditable()`, HTML draggable/interactive checks, and computed/effective `ui::Cursor` inspection inside the renderer before escalating via Mojo.
- `event.preventClickEvent()` and `event.originalTarget.isNativeAnonymous` (`src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:199`, `src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs:236`) → Chromium equivalent (guess): Blink `EventHandler` hit-test scrollbar/UA-shadow check and cancelling click synthesis after native drag handoff.
- `nsIWidget` native handle dispatch (`src/zen/drag-and-drop/nsZenDragAndDrop.cpp:29-58`) → Chromium equivalent (guess): `views::Widget::RunMoveLoop()` (which wraps `performWindowDragWithEvent:` on macOS, `WM_NCLBUTTONDOWN`/`HTCAPTION` on Windows, and Wayland/X11 move-drag on Aura/Ozone Linux).
- Window `tiled` root attribute and `STATE_MAXIMIZED` check (`src/zen/window-drag/actors/ZenWindowDragParent.sys.mjs:48-53`) → Chromium equivalent (guess): `views::Widget::IsMaximized()` plus platform tiled/snapped window state (`ui::WindowTiledEdges` on Linux/Aura, snap state on Windows/macOS).

## Parity scenarios

- `WINDOW_DRAG-S1`: Open a web page with empty non-interactive space in the top 5% strip, synthesize primary mousedown + drag > 4 CSS px → automation socket reports `window_drag_started` (or window bounds change when not mocked).
- `WINDOW_DRAG-S2`: On the same page, synthesize primary mousedown + drag over a link (`<a href>`), selectable text, `<button>`, or `cursor: pointer` element in the top strip → no window drag starts.
- `WINDOW_DRAG-S3`: Synthesize primary mousedown + drag below the top strip (`y > innerHeight * heightPercentage / 100`) → no window drag starts.
- `WINDOW_DRAG-S4`: Maximize the window and drag 10 CSS px in the top strip → no window drag starts; drag 60 CSS px → window drag starts.
- `WINDOW_DRAG-S5`: Set `zen.view.drag-window-from-content` to `false`, open a fresh tab, and drag in the top strip → no window drag starts.
