# Visual journeys

Records what a user sees. The harness opens Open Desktop and a private Zen in real windows on a real Mac display, runs the same journey in both, records every display refresh it can, and judges the frames.

A passing e2e scenario says that the state is right. A journey here says that the picture is right.

## Run

On the Mac, in a logged-in session, with Python 3.12 and `marionette_driver`, `numpy`, `pillow` and `opencv-python-headless`:

```sh
Desktop/tests/visual/build.sh BIN
/usr/bin/lockf -k /tmp/open-onscreen-e2e.lock python Desktop/tests/visual/run.py \
  --open "PATH/Open Desktop.app" --zen PRIVATE/Zen.app --bin BIN --out RUN [--journey NAME ...]
python Desktop/tests/visual/detect.py RUN/*/*   # verdict.json per clip
python Desktop/tests/visual/report.py RUN       # sheet.jpg, events.jpg, slow.mp4, summary.md
```

Paths must be absolute. Keep `RUN` outside the repo or in `.re/`; never commit captures. Record and judge one after the other: judging uses the CPU that the recorder needs.

Run `--journey control` first. It plays known faults and known clean motion in a page of each browser. Every `bad-` step must FAIL and no `good-` step may FAIL. If that does not hold, no other verdict counts. `bad-flash-1-frame` lasts one refresh, so it may fall between two captured frames; it may then be INCONCLUSIVE or report a `blind_ms` of 8 or more.

## Permission

An SSH session has no Screen Recording permission. The recorder runs under `~/Applications/OpenCapture.app` (`dev.open.capture-runner`), which has it on the M1 and runs the program it is given. The permission belongs to that exact binary: do not rebuild or re-sign it. A Mac without it needs one grant, Screen & System Audio Recording for that app.

## How it works

- `recorder.swift` records a screen region with ScreenCaptureKit, lossless, with display times. Windows of other applications that exist at the start are left out. It puts a blue backdrop behind the browser and a ticker below it that changes at every refresh, so a refresh without a captured frame is a missed frame, not a still picture. It also logs windows and focus of other applications; `run.py` repeats such a take, up to three times.
- `drivers.py` starts the browsers with motion on, a new profile and Zen with `--no-remote`. Open is driven over its automation socket, Zen over Marionette.
- `pointer.m` gives Open a virtual pointer for hover and drag. It is preloaded into the test process and sends events inside it. The system pointer does not move and the app is not changed. `--no-pointer` starts Open without it, to rule it out as a cause.
- `pages.py` serves pages with a magenta frame at the viewport edges, so a frame shows where the painted page ends.
- `detect.py` explains each kind of fault at the top of the file.
- A step can say what its picture must show with `Journey.expect` in `journeys.py`. The pane checks below use the colored fixtures. `positions` counts pictures between start and end.

## Mac window growth

Use the current pointer helper and a fresh output directory. Run the following
on the M1 with the visual Python environment active, between build lane runs.
Set `APP` to the absolute path of the test build, `BIN` to the directory
from `build.sh` and `RUN` to the capture directory.

```sh
/usr/bin/lockf -k /tmp/open-onscreen-e2e.lock sh -ec '
  python -c "import os, sys; sys.exit(os.getloadavg()[0] >= 8)"
  python Desktop/tests/visual/run.py --open "$1" --bin "$2" --out "$3" --journey window-growth
' sh "$APP" "$BIN" "$RUN"
python Desktop/tests/visual/detect.py "$RUN/window-growth/open"
```

Check all seven steps in `verdict.json`. The Open-only journey enters and exits
fullscreen, shrinks the window, drags its bottom right corner, zooms, restores
and opens a second window. The virtual drag sends the live resize callbacks to
Chromium's window delegate and supplies the active edges inside Open. It does
not drive the system pointer or test AppKit's own mouse tracking.

Look for `white` events. These mark a strip at least 120 points long and one
tile wide on the colored fixture. The new tab can be white, so that step
checks the outer six points on the right and bottom. On 0ad3939ca the detector
found white for 362.5 ms on entry and 266.7 ms on zoom. Check the other events
separately. The page can still lag, and macOS moves the blue backdrop off
screen during fullscreen entry, which affects the general edge detector.

On `zoom`, the page and the sidebar keep their old size until macOS has moved
the window, about 290 ms, and then change once (`lag`). Stock Chrome for Testing
160.0.8195.19 does the same with its page and its toolbar (2026-12-22, load 7.9).

## Pane and drag checks

- `glance` checks the growing card for white even when it moves (`white`), a card that appears at full size (`plate`), and missing page edges at rest (`band`). Both Escape and a page calling `window.close()` must shrink the card (`snap`) and restore contrast outside it gradually (`backdrop`).
- `leap` marks a Peek that closes, or a split pane, that goes more than a fifth of its way in one 120 Hz refresh. The first step of a closing Peek can be 0.3 of the way, because one missed refresh there already gives 0.27. It means that the clock of the animation started before its first picture. A picture that comes twice in the middle of the movement is a missed refresh and does not count.
- `blink` marks a Peek whose page shows, disappears behind its cover and shows again.
- A `flash` in a Peek counts when the card has its full size and its page does not show yet. The dimmed page behind it does not count. While the card still grows, a flat card is its normal cover, and a `flicker?` there needs a look at the frames.
- `split-view` checks that the page borders move through at least three distinct positions on create and close. In Open, the sidebar rows must change by the time the panes reach their destination (`late-row`). During each divider drag the rightmost magenta border must stay within one point of its original position (`edge-slip`).
- Use `peek_flows.py` in the e2e directory for `fills`, `split_sizes`, `interrupt`, `split_interrupted` and `idle`. These check page layout and what remains after a second action.

### Reading the drag flags

Compare the dragged label and the neighboring labels across each marked range. In the M1 recording of 983da30ef, the following flags are expected. Frame numbers refer to the original capture, not the resampled movie.

| Frames | What crosses the detector box |
| --- | --- |
| 253–266 | Page e travels up over Page a. Page a slides down to fill the gap. |
| 460–468 | Page d returns up the list past Page a as the pointer reverses. |
| 493–502 | Page d reaches the top and turns back toward the second row. Page e moves aside. |
| 679–691 | Page c crosses the rows above it on the way to Folder. |
| 697–705 | The card crosses the separator and Folder gains its target outline. |
| 1046–1050 | The new Space lights up behind the stationary card. The timed glow is `open-light` in `sidebar.css`. |

The input path is in `Drag.steps` in `journeys.py`. Keep inspecting future flags against their own frames.

## Read a verdict

FAIL means that the picture shows a fault, not that Open is worse: compare with Zen in the same row and look at `events.jpg`. A new page that is blank before its first paint fails in both. PASS means that nothing was found and no gap between frames was over 2 refreshes; a fault shorter than `blind_ms` can still be missed. INCONCLUSIVE means that the capture has a longer gap, that nothing changed, or that another application disturbed all three takes. A kind with a question mark, such as `flicker?`, was seen while a Peek and the page behind it pass over each other: once the card is at rest, the same event fails the step. Look at `events.jpg`, because it can be the passing content or a real fault.

"First" and "last" are the times from just before the input is sent to the first and last frame that changed. They include the socket or Marionette call.

## Limits

- Control recordings from before 2026-12-22 fail `good-peek-close` with `leap`. The clock of that page started before its first frame, so its first picture shows 34 percent of the way. The page now starts its clock with its first frame.
- The checks use one pixel for each point, also when the display has two. Distances and areas in `verdict.json` are in points.
- In a split step, content that moves together with a page edge is not a `flicker` or a `jump`. Pages a and b draw the same blue box, so a box of one page can still arrive where the other page had its box. Look at the page letter in the box.
- During fullscreen entry and exit macOS fades between two pictures of the window. Every content is double for that time. This is not a second pane.
- `window-resize` sets the window frame at each refresh. It is not the system's live resize with a held mouse button.
- `drag` stays in the sidebar. Past its edge the app starts a system drag, which follows the real mouse. The manual steps are in `Desktop/tests/e2e/drag_flows.py`.
- Zen shows its drag feedback for `tab-drag`, but a Marionette drag does not finish the drop.
- A clipped outer border can make the divider look like the right edge. During a split resize, read `edge-slip` for this case. A step with `grows`, `shrinks` or `moves` can show several pages at once, so it does not judge `reverse` on page edges. For a preview it measures how much of the card is covered.
- `band` does not check the top of a split pane, because a pane can have its own address row there.
- The control step `bad-flash-1-frame` is not visible in Open's recording although no refresh was missed there; Zen shows it. One-refresh faults are found in Open in other journeys, but a PASS does not exclude one.
- `flicker`, `jump` and `reverse` can also mark normal fast motion, such as a list row that closes up or a panel that scales in and settles. Look at `events.jpg` before you call it a defect.
- Open is not hardened, so the pointer can be preloaded. A build with the hardened runtime needs the `allow-dyld-environment-variables` entitlement for hover and drag; other journeys work with `--no-pointer`.
