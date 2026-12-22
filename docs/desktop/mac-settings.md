# Settings and About on Mac

The first M1 picture, `screen-f0d3ba6de/settings.png`, shows the right-hand
close button and square frame. In Chromium 160.0.8195.19,
`ui/views/widget/native_widget_mac.mm` maps a frameless widget to a borderless
window. The Mac dialogs now use a titled Views widget. AppKit owns the frame,
shadow and standard controls. The WebUI starts at the top of the window.
Only the navigation and About content reserve the measured title bar height,
rounded up to the next multiple of eight, plus eight points of padding.

## Build and test

Run from the build coordinator's repository root with its cache and budget.
The M1 needs the matching test harness. Keep the printed window measurements.

```sh
set -euo pipefail
git fetch origin t3/mac-narrow-sidebar
rev=$(git rev-parse FETCH_HEAD)
log=.re/mac/settings-$rev.log
setsid python3 -Bu Desktop/tools/remote/build-mac.py "$rev" \
  --budget-start "$(cat .re/mac/budget-start)" --cache .re/mac/wave \
  --workers 1 --stage build --m1 | tee "$log"
run=$(awk '/^Open [0-9a-f]+ climb\// {print $3}' "$log")
test -n "$run"
dest="Developer/open-desktop-builds/${run#climb/}"
git archive "$rev" Desktop/tests/e2e | ssh m1-dev "cd '$dest' && tar -xf -"
ssh m1-dev "cd '$dest' && /usr/bin/lockf -k /tmp/open-onscreen-e2e.lock \
  /opt/homebrew/bin/python3 -Bu Desktop/tests/e2e/platform_flows.py \
  --open-binary src/out/Open/Chromium.app/Contents/MacOS/Chromium mac_dialogs"
ssh m1-dev "cd '$dest' && /usr/bin/lockf -k /tmp/open-onscreen-e2e.lock \
  /opt/homebrew/bin/python3 -Bu Desktop/tests/e2e/sidebar_reveal_flows.py \
  --open-binary src/out/Open/Chromium.app/Contents/MacOS/Chromium \
  narrow_history window_buttons fullscreen"
```

After each run, use `ps -axo pid,ppid,command | grep -E 'T/open-(webui|site|setup)-'`
on the M1. Stop only leftover browsers from that run.

## Pictures for the build lane

Capture the real display at 2×. The compositor capture omits AppKit. Use a
disposable profile, the screen lock and the automation socket. Record only
when the M1 load is below 8. Keep all four window corners and the shadow in
view. Repeat in light and dark.

1. Film the first opening of Settings and About. Check every frame for a
   white flash, a blank window or a second close button.
2. Capture Appearance, then About in front of Settings, then Settings back
   in front. Check active and inactive frames, the enabled red button, the
   disabled yellow and green buttons, search clearance and the last About
   link. Compare window numbers on reopen.
3. Capture both windows over a fullscreen browser. Confirm the desktop
   stays on the same Space and the browser stays fullscreen after the red
   button, Escape and Cmd+W close each dialog.
4. For an authorized human drag outside automation, capture each window
   before and after dragging the empty top strip. Move Settings after opening
   About, close it and capture its restored position. The socket disables
   the native drag loop. Leave this check open without a human drag.

## Delayed opening

The WebUI reports its first solid regions in `FloatingView::UpdateRects`.
`OverlaySurface::OnVisualState` waits for renderer output. A crash conceals
the page and schedules a reload. Neither a replacement document nor the
subsequent successful compositor presentation has a guaranteed deadline.

Watch the browser's insertion point during a cold open and a second open
while loading. Neither dialog may receive keys until visible. Include a
renderer restart during load, a hidden Space and a sleeping display where
the test environment permits. On wake or Space return, check that a ready
dialog can be raised without stealing focus from another app. After five
seconds the dialog releases its opacity hold without requesting focus.
If even the WebUI or native window frame is missing, the window closes.
Open it again and check for a single working window.

## Sidebar at minimum width

Compare with `screen-f0d3ba6de/minimum.png`. At 169 points, record a new
tab, its first navigation, Back, a fresh tab and a return to default width.
Check that the sidebar button and Reload stay fixed when the arrows appear.
Both arrows fade in together over 100 ms. With Reduce Motion they appear
immediately. Verify the menu commands and swipe in both directions when
available. Use only authorized human input for a system gesture.
