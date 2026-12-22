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
git fetch origin t3/mac-settings-window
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

The 169-point sidebar in `screen-f0d3ba6de/minimum.png` has four distinct
targets. A possible change would hide both arrows only when neither can
navigate and the row is too narrow for standard targets. This would allow
28-point targets for the sidebar button and Reload. Either arrow becoming
available would restore the current row and move the other buttons slightly.
The sidebar is unchanged.
