# Mac fullscreen

## Why the header detached

The M1 screen capture `screen-184fe43b9/fullscreen.png` shows a full-width
address field and an empty header in the sidebar. The following paths are
relative to Chromium 160.0.8195.19's `chrome/browser/ui/`. Layout references
include Open's patches through integration commit `c49017c89`.

1. `window_feature_controller/window_feature_controller.cc` enables immersive
   fullscreen for tabbed windows. `views/frame/browser_window_factory.cc`
   creates the overlay widget before the first fullscreen transition.
2. `BrowserFrameViewMac::OnFullscreenStateChanged` enables the controller.
   `views/frame/immersive_mode_controller_mac.mm` keeps the vertical strip in
   place. `BrowserView::OnImmersiveFullscreenEntered` calls
   `ReparentTopContainerToOverlayViewIfNeeded`. The default in
   `immersive/immersive_mode_controller.cc` returns true. The toolbar moves.
3. `views/frame/layout/browser_view_layout_impl.cc` lays out a detached top
   container against the window. In `browser_view_tabbed_layout_impl.cc`,
   `is_open_layout` excludes fullscreen. The toolbar gets its preferred
   height and the top container gets a frame background. Open's
   `ToolbarView::Layout` puts the address at the bottom of that height,
   over the navigation row. `VerticalTabStripRegionView::CalculateProposedLayout`
   still reserves the 78-point sidebar header.

## Window policy and cost

Patch 0154 keeps the toolbar in the main widget of normal Mac browser windows,
including Private windows. The choice is made before widget creation and
survives layout changes. Apps and popup windows keep their Chromium policy.
Only the tabbed layout uses maximized geometry in browser fullscreen.
`BrowserViewLayoutDelegateImpl::GetTabStripType` excludes content fullscreen.
`fullscreen_util_mac.cc` includes pending tab and extension requests.
`BrowserViewExclusiveAccessContext::UpdateUIForTabFullscreen` invalidates
layout on a nested transition.

Compact Mode controls hiding. Chromium's “Always Show Toolbar in Full Screen”
setting no longer auto-hides the header in these windows. AppKit still owns
the menu and title bars. To keep controls still, Open reserves the full
reveal height above the sidebar, horizontal toolbar and split or panel
headers. The plain page keeps its normal top margin. The measurement follows
`BrowserFrameViewMac::TopUIFullscreenYOffset` at full reveal. A screen with
a top safe area already has room for the menu bar.

The main widget keeps tab traversal and bubble anchors. See
`BrowserView::GetWidgetForAnchoring` and `FullscreenStateChanged`. The
location bar keeps focus on browser entry. Chromium can still close its
own omnibox popup during the transition and reopen an unfocused draft.
The flow checks the Open editor, page focus and anchor widget. Actual popup
placement and visual continuity require a real display.

## Build lane

Use the existing coordinator cache and budget file. Run on Linux from the
repository root in the build lane. The M1 archive contains only part of the
test harness, so stage the matching tests in the new build directory.

```sh
set -euo pipefail
git fetch origin t3/mac-fullscreen
rev=$(git rev-parse FETCH_HEAD)
log=.re/mac/fullscreen-$rev.log
setsid python3 -Bu Desktop/tools/remote/build-mac.py "$rev" \
  --budget-start "$(cat .re/mac/budget-start)" --cache .re/mac/wave \
  --workers 1 --stage build --m1 | tee "$log"
run=$(awk '/^Open [0-9a-f]+ climb\// {print $3}' "$log")
test -n "$run"
dest="Developer/open-desktop-builds/${run#climb/}"
git archive "$rev" Desktop/tests/e2e | ssh m1-dev "cd '$dest' && tar -xf -"
ssh m1-dev "cd '$dest' && /usr/bin/lockf -k /tmp/open-onscreen-e2e.lock \
  /opt/homebrew/bin/python3 -Bu Desktop/tests/e2e/sidebar_reveal_flows.py \
  --open-binary src/out/Open/Chromium.app/Contents/MacOS/Chromium \
  fullscreen window_buttons edges offsets right reflow"
ssh m1-dev "cd '$dest' && /usr/bin/lockf -k /tmp/open-onscreen-e2e.lock \
  /opt/homebrew/bin/python3 -Bu Desktop/tests/e2e/peek_flows.py \
  --open-binary src/out/Open/Chromium.app/Contents/MacOS/Chromium \
  little_reuse little_click little_size"
```

Use Python with Pillow. Keep the printed Mac frame data. Check for leftover
test browsers after the run with
`ps -axo pid,ppid,command | grep -E 'T/open-(webui|site|setup)-'` on the M1.
Stop only processes from this run.

## Real display checklist

Keep the full display in each frame, including the top edge. Use disposable
profiles, the screen lock and the automation socket. Wait for M1 load below
8 before recording. The socket can send a sidebar move inside the window.
It cannot make AppKit reveal the system menu. Record a system reveal or
green-button exit only when observed with authorized human input. Leave
those checks open otherwise. Never drive the system pointer or keyboard.

- Open and close a Little window while the main window is on screen.
  Check the first frame in both the address-only and page layouts.
- Capture windowed, entry, settled fullscreen, exit and restored window.
  Film the transitions with a focused page input and with a command bar
  draft. Check for a blank frame, a duplicate header, a lost caret or lost text.
- Capture the left and right sidebar at rest and with system bars revealed.
  Look for all five controls on one line above the address. Compare their
  positions across the reveal. Capture the minimum width and Private window.
- Capture Compact Mode hidden, sliding, shown and hidden again on each side.
  The page must stay fixed. Include a site information popup anchored to the
  revealed header and the same popup while docked.
- Capture multiple toolbars, the collapsed rail, a side panel and a two-pane
  split. Check each header and the top of both panes. Repeat with system bars.
- Capture page video fullscreen from a window and from browser fullscreen.
  Check that both exits restore the previous layout and focus.

The original blue band measures 66 physical pixels at 2×. Compare
`screen.window_top` with `screen.safe_top` and multiply by `scale`. A match
at 33 points puts the band outside the window in the camera and menu area.
If the window starts at the display edge, inspect the client and content
origins before attributing the band to macOS. The old picture alone cannot
settle this.
