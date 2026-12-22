# Mac title strip input

Source audit for Chromium 160.0.8195.19 with patches 0155–0159. The failures
were observed on build `0ad3939ca` in P1-03 and P1-04. Recheck on a Mac
with the commands in [Mac fullscreen](mac-fullscreen.md#build-lane).

## Where the click went

The Little WebUI starts after the caption exclusion
(`Desktop/src/open/overlays_mac.mm:147`). The renderer reports rectangles
relative to its own origin (`Desktop/webui/overlays/surface.ts:15`).
The host tested its children with a point relative to the *window*.
At the right edge that point can even be outside the child's viewport.
The host can therefore reject a hit that the WebUI and AppKit both accept.
`overlays.cc:1245` now does the same conversion and visibility checks as
`ui/views/view_targeter_delegate.cc:47`. The WebUI still defines the shapes.

Two different routes can lose a click. In
`ui/views/cocoa/native_widget_mac_ns_window_host.mm:1538`, a caption hit gives
a draggable background. A client hit missing the native host can select
the Views root. In `components/remote_cocoa/app_shim/bridged_content_view.mm:415`
the former normally returns nil and the latter returns the content view.
Only a native subview hit walks the NSView hierarchy to the renderer.
The Little toolbar starts at zero, so a click at y=25 is already below
`GetClientAreaTop()` in the ordinary layout. The missing DOM event by itself
does not prove which view won on the old machine.

Patch 0155 gives solid surfaces and toolbar children precedence over
Chromium's caption checks. Empty Little toolbar space returns HTCAPTION.
AppKit owns the three system buttons. The frame's mouse-down path calls
`performWindowDragWithEvent:` and Chromium handles double clicks outside
the system title bar using `AppleActionOnDoubleClick`
(`native_widget_mac_nswindow.mm:178,780`). No custom double-click timer runs.

## Surfaces

These are source findings in normal and browser fullscreen windows.
“Broken” includes a control placed in caption space even if its default
position is lower. Runtime verification on the Mac is outstanding.
File names below are relative to `Desktop/src/open` unless specified.

| Surface | Before | Evidence and routing now |
| --- | --- | --- |
| Little strip | Broken | `panels.cc:4149`, `overlays.cc:1245,1973`. The host converts each local region. Native address and close controls remain clickable. |
| Command bar | Broken where it crosses the header | `overlays.cc:1476`, `webui/overlays/urlbar/main.ts:10`. The solid bar wins over caption. |
| Site control | Broken where it crosses the header | `site_control.cc:333`, `overlays.cc:2092`. The same rule covers its menus. |
| App menu | Broken over the strip | `panels.cc:4160`. The panel and its buttons use the same host. |
| Native context menus | OK | `overlays.cc:1326` hands off to a separate native menu. |
| Toasts | OK at their bottom placement | `overlays.cc:1389`, `webui/overlays/toast/main.ts:20`. The host also protects any overlap with the header. |
| Peek controls | OK | `surfaces.cc:276,342`. The controls live in the page host below or beside the strip. |
| Split headers | OK at rest | `chrome_views.cc:748`, `views/frame/contents_container_view.cc:504` in Chromium. Patch 0159 moves the header and its hit targets together on reveal. |
| Setup | Broken if a control crosses the caption | `panels.cc:4160`, `webui/sidebar/panels.ts:11`. Its main surface receives client hits. |
| Sidebar top row | Broken in the vertical strip's empty header band | `views/frame/vertical_tab_strip_region_view.cc:395,557` in Chromium. `overlays.cc:1973` checks the visible toolbar's own interactive children first. |

## Socket coverage and limits

`automation/commands.cc:1337` preflights local coordinates. Only About has
direct renderer dispatch here. Little uses `automation/input_mac.mm:173`.
The socket makes NSEvents, runs the overlay handler, calls the content
view's real hit test and sends mouse messages to the selected NSView.
It skips application and window dispatch, including the system title bar.
A nil hit gives a socket error. A Views root hit can succeed without a
DOM event. A physical click shares this hit test.

The `mac_little_clicks` flow checks the native field close button, field size,
page radii, focus, Back, both container states, a Space double click, Space
selection and promotion. The caption drag checks the widget component,
NSWindow movability and AppKit content hit. The socket applies the requested
delta at the window manager boundary. It cannot exercise the system tracking
loop or the user's double-click preference. On an authorized display check
hover, physical drag, double click, all three system controls, the first
490 × 66 frame and the existing page fade.

Patch 0156 bypasses the Mac 4:3 minimum for the field alone. The old floor
was 490 × 3 / 4 = 367 points. `little_window.cc:96,196` applies constraints
before Show. Patch 0157 uses the same location bar and the measured trailing
group. The command shortcut comes from the same accelerator formatter as
`urlbar.cc:597`. The icon-only container switch appears in Default only if
there is a choice. Named containers have a pill. The page uses the normal
card radius in `content_card.h` and the same page shadow in `chrome_views.cc:510`.
