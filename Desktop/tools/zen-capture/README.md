# Zen 1.26b Reference Capture Harness

Captures headless reference PNGs and chrome layout/style JSON from unmodified Zen 1.26b on Linux arm64 under Xvfb (2x scale, 1440×900 logical / 2880×1800 physical) using a fresh temporary profile and Marionette in the chrome context.

All web content is served from a local loopback HTTP server on the fixed port 45199 (the URL field shows the port, and the sidebar kit draws that text; the run fails if the port is busy). No external sites are loaded, and no real Zen installation, real profile, or physical display is touched.

## One-time setup

1. Download and extract Zen 1.26b (`linux-aarch64`) into `/home/serge/.cache/open-desktop/zen-bin`:

```bash
mkdir -p /home/serge/.cache/open-desktop/zen-bin
curl -fL -o /home/serge/.cache/open-desktop/zen-bin/zen.linux-aarch64.tar.xz \
  https://github.com/zen-browser/desktop/releases/download/1.26b/zen.linux-aarch64.tar.xz
tar -xJf /home/serge/.cache/open-desktop/zen-bin/zen.linux-aarch64.tar.xz \
  -C /home/serge/.cache/open-desktop/zen-bin
/home/serge/.cache/open-desktop/zen-bin/zen/zen --version
```

2. Create the Python virtualenv and install dependencies:

```bash
uv venv --seed /home/serge/.cache/open-desktop/venv
/home/serge/.cache/open-desktop/venv/bin/pip install marionette_driver pillow
```

## Run captures

From the repository root:

```bash
/home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/zen-capture/capture.py
```

Optional flags:

- `mode` — optional positional mode: `capture` (default, 14 reference states) or `measure` (layout metrics, Essentials grid, rem sizes, and frame-by-frame animation timing -> `.re/zen-capture/measure.json`)
- `--zen-dir PATH` — extracted Zen directory (default: `/home/serge/.cache/open-desktop/zen-bin/zen`)
- `--out-dir PATH` — output directory (default: `.re/zen-capture`)
- `--scale {1,2}` — Xvfb/Gecko HiDPI scale factor for `capture` mode (default: `2`)

## Run measurements

```bash
/home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/zen-capture/capture.py measure
```

Runs Zen 1.26b with reduced motion disabled (`ui.prefersReducedMotion = 0`) at both 1x and 2x scale and writes `.re/zen-capture/measure.json` containing:

1. `tab_row` (`dpr_1`, `dpr_2`) — tab element height, `.tab-background` height, and row pitch in CSS and physical px.
2. `essentials_grid` (`w186_n6`, `w186_n7`, `w186_n9`, `w230_n6`, `w230_n7`, `w230_n9`) — column count, row count, `data-hack-type`, and tile dimensions at 186 px and 230 px sidebar widths.
3. `sidebar_rem_sizes` — root font size (`1rem`), resolved px values for rem tokens, and computed font sizes/paddings of sidebar elements on Linux.
4. `animations` — `requestAnimationFrame` time→value curves, observed durations, WAAPI/CSS transition metadata, and fitted easings for `tab_open`, `tab_close`, `space_switch`, `compact_mode_toggle_on`, `compact_mode_reveal`, `compact_mode_hide`, `compact_mode_toggle_off`, `glance_open`, `glance_close`, `toast_reuse`, and `toast_hide`.

## Outputs

Writes `<state>.png` and `<state>.json` into `.re/zen-capture/` (git-ignored) for each of the 14 states:

1. `default` — Default window with vertical sidebar and local tabs (`/home.html`, `/notes.html`), light color scheme.
2. `default-dark` — Default window with OS (`ui.systemUsesDarkTheme = 1`) and content (`layout.css.prefers-color-scheme.content-override = 0`) color schemes set to dark.
3. `compact-mode` — Compact Mode enabled (sidebar and toolbar hidden, content expanded).
4. `split-view` — Two-pane vertical Split View (`/split-left.html` and `/split-right.html`).
5. `glance` — Glance overlay opened on a local link (`/glance.html` over `/home.html`).
6. `space-switch` — Switched to a second Space (`Work`) with its own theme gradient and local tab (`/work.html`).
7. `essentials`, `essentials-dark` — The default tabs (Notes, Home selected) plus six Essentials (`/home.html?essential=1…6`, added with `gZenPinnedTabManager.addToEssentials`). No Essential is selected.
8. `pinned`, `pinned-dark` — Pinned tabs Work, Home (selected), Glance (`gBrowser.pinTab`; the run waits until each has `_zenPinnedInitialState.entry`), the separator, and normal tabs Split Left and Notes.
9. `pinned-changed`, `pinned-changed-dark` — As `pinned`, then the unselected pinned Work tab loads `/split-right.html`. The run checks `zen-pinned-changed="true"` and a visible `.tab-reset-pin-button`.
10. `hover`, `hover-dark` — The default tabs with the pointer on the inactive Notes row. The pointer move is synthesized inside Zen (`window.synthesizeMouseEvent("mousemove", …)`, the call Marionette's own EventUtils makes); nothing reaches the X server. The run checks that exactly that row matches `:hover` before and after the screenshot and that no popup is open. It sets `ui.tooltip.delay_ms` to 600000 so the row tooltip (a separate popup) cannot open during the capture. The pointer also puts the sidebar in its hover state, so the URL field shows its two buttons and the separator shows "Clear".

States 1–6 run in one Zen session. States 7–10 each run in a fresh session, one after another, so leftover tabs and the themed Work Space cannot leak in. Each of them captures light first, then switches the OS and content scheme to dark (the same switch as `default-dark`) and captures `-dark`.

Before every capture, the harness removes Marionette's `remotecontrol` cue from the chrome root (hiding the `#remote-control-box` robot icon), denies Zen's auto-enabled localhost `zen-developer-mode` permission for the local loopback fixture origin (so captures match normal web browsing while keeping Split View's normal `.zen-browser-toolbar[split]`), and clears chrome focus unless a state explicitly requires focus. Each JSON file contains window dimensions, `devicePixelRatio`, root chrome attributes, state verification details, and bounding boxes (CSS px and physical px) plus computed styles (`background`, `border-radius`, `padding`, `font`, etc.) and a few state attributes (`selected`, `pinned`, `zen-essential`, `zen-pinned-changed`, `label`) for the main chrome elements, including the Essentials tiles, pinned and normal tab rows, the separator and its "Clear" button, the hovered row and its close button, the reset-pin box, and the URL field buttons. The `state_details.rows` entry lists the Essentials, pinned and normal rows top to bottom. The harness fails loudly if Zen's version is not `1.26b`, if the requested scale is not applied, if remote-control/developer-mode/focus artifacts leak into chrome, or if any state cannot be reached.
