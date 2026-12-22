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
- A step can say what its picture must show (`Journey.expect` in `journeys.py`). `glance` and `split-view` use this for three defects of the first Mac builds: a preview page that ends inside its card (`band`), a gray plate at full size before the page (`plate`), and closing a preview or making and closing a split without movement (`snap`). `positions` in the output is the number of pictures between start and end.

## Read a verdict

FAIL means that the picture shows a fault, not that Open is worse: compare with Zen in the same row and look at `events.jpg`. A new page that is blank before its first paint fails in both. PASS means that nothing was found and no gap between frames was over 2 refreshes; a fault shorter than `blind_ms` can still be missed. INCONCLUSIVE means that the capture has a longer gap, that nothing changed, or that another application disturbed all three takes. A kind with a question mark, such as `flicker?`, was seen while two pages pass over each other: look at `events.jpg`, because it can be the passing content or a real fault.

"First" and "last" are the times from just before the input is sent to the first and last frame that changed. They include the socket or Marionette call.

## Limits

- `window-resize` sets the window frame at each refresh. It is not the system's live resize with a held mouse button.
- `drag` stays in the sidebar. Past its edge the app starts a system drag, which follows the real mouse. The manual steps are in `Desktop/tests/e2e/drag_flows.py`.
- Zen shows its drag feedback for `tab-drag`, but a Marionette drag does not finish the drop.
- In `split-view` the page edges belong to two pages. When one border is clipped for a refresh in a resize step, the detector reads the other page's edge and reports a `reverse` of hundreds of points. Look at the frame; the real effect is a few points. Steps with `grows`, `shrinks` or `moves` do not judge `reverse` on page edges; for a preview they judge how much of its card is covered.
- `band` does not check the top of a split pane, because a pane can have its own address row there.
- The control step `bad-flash-1-frame` is not visible in Open's recording although no refresh was missed there; Zen shows it. One-refresh faults are found in Open in other journeys, but a PASS does not exclude one.
- `flicker`, `jump` and `reverse` can also mark normal fast motion, such as a list row that closes up or a panel that scales in and settles. Look at `events.jpg` before you call it a defect.
- Open is not hardened, so the pointer can be preloaded. A build with the hardened runtime needs the `allow-dyld-environment-variables` entitlement for hover and drag; other journeys work with `--no-pointer`.
