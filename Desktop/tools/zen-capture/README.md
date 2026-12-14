# Zen 1.26b Reference Capture Harness

Captures headless reference PNGs and chrome layout/style JSON from unmodified Zen 1.26b on Linux arm64 under Xvfb (2x scale, 1440×900 logical / 2880×1800 physical) using a fresh temporary profile and Marionette in the chrome context.

All web content is served from a local loopback HTTP server. No external sites are loaded, and no real Zen installation, real profile, or physical display is touched.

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

- `--zen-dir PATH` — extracted Zen directory (default: `/home/serge/.cache/open-desktop/zen-bin/zen`)
- `--out-dir PATH` — output directory (default: `.re/zen-capture`)
- `--scale {1,2}` — Xvfb/Gecko HiDPI scale factor (default: `2`)

## Outputs

Writes `<state>.png` and `<state>.json` into `.re/zen-capture/` (git-ignored) for each of the 6 states:

1. `default` — Default window with vertical sidebar and local tabs (`/home.html`, `/notes.html`), light color scheme.
2. `default-dark` — Default window with OS (`ui.systemUsesDarkTheme = 1`) and content (`layout.css.prefers-color-scheme.content-override = 0`) color schemes set to dark.
3. `compact-mode` — Compact Mode enabled (sidebar and toolbar hidden, content expanded).
4. `split-view` — Two-pane vertical Split View (`/split-left.html` and `/split-right.html`).
5. `glance` — Glance overlay opened on a local link (`/glance.html` over `/home.html`).
6. `space-switch` — Switched to a second Space (`Work`) with its own theme gradient and local tab (`/work.html`).

Before every capture, the harness removes Marionette's `remotecontrol` cue from the chrome root (hiding the `#remote-control-box` robot icon), denies Zen's auto-enabled localhost `zen-developer-mode` permission for the local loopback fixture origin (so captures match normal web browsing while keeping Split View's normal `.zen-browser-toolbar[split]`), and clears chrome focus unless a state explicitly requires focus. Each JSON file contains window dimensions, `devicePixelRatio`, root chrome attributes, state verification details, and bounding boxes (CSS px and physical px) plus computed styles (`background`, `border-radius`, `padding`, `font`, etc.) for the main chrome elements. The harness fails loudly if Zen's version is not `1.26b`, if the requested scale is not applied, if remote-control/developer-mode/focus artifacts leak into chrome, or if any state cannot be reached.
