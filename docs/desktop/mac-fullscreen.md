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
the menu and title bars. The M1 recording of `0ad3939ca` and
`disp7-*/fullscreen-left.json` put the window 33 points below the display
edge. The extra 32 points *inside* the window were the full title-bar travel.
Patch 0159 removes that permanent gap.

## Following the system bars

Chromium's `cocoa/fullscreen/fullscreen_menubar_tracker.mm:111` already
receives the system reveal progress. It calls
`-[FullscreenToolbarController layoutToolbar]` and flushes the transaction on each change. Open uses
the same progress, including Reduce Motion. No new animation or system
event handler runs. `BrowserFrameViewMac::GetBrowserLayoutParams` rounds
the covered height up to a whole point. The full travel is the system title
height plus the menu height on screens without a top safe area.

The strip, toolbar and exposed side panel move within the window. Their
sizes stay fixed and the window clips the bottom. Split headers use a Views
transform that also maps pointer coordinates. A horizontal toolbar already
protects the controls below it. The page always uses the resting toolbar
height. The rail and multiple-toolbar layouts take their horizontal bounds
from the page rectangle in both window states.

The existing socket flow feeds the real tracker's `setMenubarProgress:`
method with 0, 25, 50, 100, 50 and 0 percent. It checks the sidebar WebUI
and page bounds, both split headers and the address hit. Run on the active
Space with the pointer already on the display being tested. The tracker
ignores increases from a different display. This tests Chromium's side of
the notification. Physical reveal still needs a separate display check.

## Menu icon and exit instructions

`ToolbarView::LayoutCommon` enables the trailing edge extension on maximize
or fullscreen. `views/frame/app_menu_button.cc:204` sets that margin to six
points. `ToolbarButton::GetTargetInsets` adds it to two seven-point insets.
`ui/views/controls/button/label_button.cc:429–441` constrains the image to
the remaining eight points in the 28-point button. Only the middle of the
20-point image fits. The refresh margins are external. Patch 0158 exempts
the leading menu from the edge extension and centers the full icon. The
flow checks the image space after the menu hides and reappears.

`exclusive_access/fullscreen_controller.cc:446` requests a bubble on window
entry, including green-button entry and Control-Command-F. The feature
`kPressAndHoldEscToExitBrowserFullscreen` selects the message and key
behavior. Patch 0158 changes only the last browser-window case of
`ExclusiveAccessManager::GetExclusiveAccessExitBubbleType` on Mac. Tab and
video fullscreen, keyboard and pointer locks, and extension fullscreen keep
their instructions and priority. The flow checks browser and DOM fullscreen.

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
git fetch origin t3/mac-little-clicks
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
  fullscreen window_buttons narrow_history edges offsets right reflow"
ssh m1-dev "cd '$dest' && /usr/bin/lockf -k /tmp/open-onscreen-e2e.lock \
  /opt/homebrew/bin/python3 -Bu Desktop/tests/e2e/peek_flows.py \
  --open-binary src/out/Open/Chromium.app/Contents/MacOS/Chromium \
  little_reuse little_click little_size"
ssh m1-dev "cd '$dest' && /usr/bin/lockf -k /tmp/open-onscreen-e2e.lock \
  /opt/homebrew/bin/python3 -Bu Desktop/tests/e2e/platform_flows.py \
  --open-binary src/out/Open/Chromium.app/Contents/MacOS/Chromium mac_little_clicks"
ssh m1-dev "cd '$dest' && /usr/bin/lockf -k /tmp/open-onscreen-e2e.lock \
  /opt/homebrew/bin/python3 -Bu Desktop/tests/e2e/runner.py --backend open \
  --open-binary src/out/Open/Chromium.app/Contents/MacOS/Chromium \
  --suite p1 --scenario P1-03,P1-04"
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
  Apply the [Little window checklist](mac-little-clicks.md#socket-coverage-and-limits).
- Capture windowed, entry, settled fullscreen, exit and restored window.
  Film the transitions with a focused page input and with a command bar
  draft. Check for a blank frame, a duplicate header, a lost caret or lost text.
- Capture the left and right sidebar at rest and with system bars revealed.
  Look for all five controls on one line above the address. Compare their
  positions across the reveal. Check for three menu dots and no window exit
  notice. Capture the minimum width and Private window.
- Capture Compact Mode hidden, sliding, shown and hidden again on each side.
  The page must stay fixed. Include a site information popup anchored to the
  revealed header and the same popup while docked.
- Capture multiple toolbars, the collapsed rail, a side panel and a two-pane
  split. Check each header and the top of both panes. Repeat with system bars.
- Capture page video fullscreen from a window and from browser fullscreen.
  Check that the page exit instruction appears and both exits restore the
  previous layout and focus.

The original blue band measures 66 physical pixels at 2×. Compare
`screen.window_top` with `screen.safe_top` and multiply by `scale`. A match
at 33 points puts the band outside the window in the camera and menu area.
If the window starts at the display edge, inspect the client and content
origins before attributing the band to macOS. The old picture alone cannot
settle this.
