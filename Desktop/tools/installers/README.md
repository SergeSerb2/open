# Open Desktop packaging

Build each package on its target OS from a pinned Open Desktop build. Keep the
browser, CLI, locale packs, resource maps and generated files from the same
build together. Work in a separate staging directory. Do not sign the runtime
until branding and payload assembly are complete.

| Platform | Build and installation instructions |
| --- | --- |
| Apple silicon | [macOS disk image](../../../docs/desktop/installer-mac.md) |
| Windows x64 | [Windows setup](../../../docs/desktop/installer-windows.md) |
| Debian and Ubuntu amd64 | [Linux package](../../../docs/desktop/installer-linux.md) |

## Artwork

The logo is Twist, a hot-air balloon that leans out of the morning clouds.
[brand/lift/mark](../../../brand/lift/mark/) renders it and writes every file in
`branding/`. The Mac tile uses an inset to align with the Dock. The Windows tile
has tighter corners to keep it legible in small taskbar slots. Below 64 px each
icon is a simpler drawing with fewer stripes. `mac/OpenDesktop.icon` holds the
layers for the dark, clear and tinted looks of macOS 26. The picture is a render,
so Linux gets exact-size PNGs and no scalable icon. `open-desktop.svg` is a flat
drawing for the places in Chromium that take only SVG.

The installer builds consume checked-in artwork. To change it, edit the
renderer and run it on Linux with a C++ compiler and Liberation Sans installed.

```sh
uv run --no-project --with pillow brand/lift/mark/make.py
```

Inspect small icons and the two wordmark sizes on light and dark backgrounds.
Commit the updated assets with the sources.

## Browser resources

[brand-paks.py](branding/brand-paks.py) uses Chromium's GRIT library and
the original build's pack indexes. IDs vary by target. The script uses
English strings to identify product references, keeps credits and license
notices, and changes only the product name in the localized text. It rewrites
the staged pack files and checks their contents after serialization.
It leaves internal executable names, engine version and user agent alone.

To check the resulting installation, pass the actual browser executable
inside the installed package. This starts a headless browser with a temporary
profile, opens its version page and checks the displayed product name, logo
and upstream credit through the automation socket.

```sh
python3 Desktop/tests/e2e/installed_brand.py --open-binary "$BROWSER"
python3 Desktop/tests/e2e/agent_cli.py "$OPEN_AGENT"
```

Verify each installer using the platform guide. Record its SHA-256 digest
after all signing steps. A matching digest only verifies the copy. Record
the signing and notarization status separately.
