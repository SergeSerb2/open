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

The doorway and sun in [the icon](branding/open-desktop.svg) and the layers
in [the landscape](branding/dawn.svg) follow the browser's welcome screen.
The Mac tile uses an inset to align with the Dock. The Windows tile has
tighter corners to keep it legible in small taskbar slots. Linux uses the
scalable source plus exact-size PNGs.

The installer builds consume checked-in artwork. To change it, edit the
vectors and run the compiler on Linux with Cairo and Liberation Sans installed.

```sh
uv run --no-project --with cairosvg --with pillow Desktop/tools/installers/branding/render.py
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
