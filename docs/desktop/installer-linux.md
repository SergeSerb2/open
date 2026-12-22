# Open Desktop for Linux

The amd64 Debian package installs the browser in `/opt/open-desktop`, adds a
desktop entry and exposes `open-desktop` and `open-agent` in `/usr/bin`.
The launcher keeps profile data under `$XDG_CONFIG_HOME/open-desktop`
(default `~/.config/open-desktop`). Removing the package preserves that data.
Agents can use the running browser after you allow them. See [agent CLI](agent-cli.md).

The application menu offers **New Window** and **New Private Window**.
Open Desktop registers as an available browser for HTTP, HTTPS, HTML and
XHTML. Installation leaves your default browser and file associations alone.
To switch browsers, use your desktop's default applications settings.

## Install a local build

Check the package hash against the build record before installation. A checksum
verifies the bytes. A trusted channel is still required to identify the publisher.
Run these commands from the directory with one build and its checksum.

```sh
sha256sum -c open-desktop_*_amd64.deb.sha256
sudo apt install ./open-desktop_*_amd64.deb
open-desktop --version
open-agent --help
```

Launch Open Desktop from the application menu. Use `sudo apt purge open-desktop`
to remove the package. It uses Chromium's user namespace sandbox. On systems
with AppArmor enabled the package loads the Chromium profile for the installed
executable. Never disable sandboxing to work around a launch failure.

## Build and verify

Use the pinned Chromium tree with the Desktop patches and sources applied.
Build the chrome target with Go 1.22+ and tsrs on PATH. The packaging script
uses the integrated CLI and compiled WebUI. Keep the original output and
its `.pak.info` files together. The shared branding script uses the matching
Chromium GRIT tools to update only staged copies of the resource packs.
Use an amd64 Ubuntu build host with dpkg-dev, zstd and the runtime libraries.
For a distribution Go toolchain without a LICENSE in GOROOT, set GO_COPYRIGHT
to its installed copyright file. This build uses Debian revision 3. Set
`DEB_REVISION` to a higher number for subsequent builds of the same versions.

Verification also needs `appstream`, `desktop-file-utils`, `xvfb`, `xauth`,
`x11-utils`, `dbus-daemon`, `python3-gi`, `gir1.2-glib-2.0` (with GioUnix)
and `gir1.2-gdkpixbuf-2.0`. Run as a regular user with user namespaces
available.

```sh
Desktop/tools/installers/linux/build-deb.sh /path/to/chromium/src/out/Open .re/dist
Desktop/tools/installers/linux/verify-deb.sh .re/dist/open-desktop_*_amd64.deb
```

The verifier installs into a temporary dpkg root in a user namespace. It
copies the host's dependency records and uses a disposable home directory.
It checks the following items.

- The desktop entry, AppStream metadata, nine hicolor PNGs from 16 to 512 px
  and the scalable SVG match the installed product.
- The launcher answers through the automation socket headlessly and under
  Xvfb. The X11 window class matches `open-desktop.desktop` and the window
  icon matches the 128 px PNG. GIO launches both desktop actions. The
  private window must reject Space sharing.
- The version page shows the Open Desktop name and logo and retains
  Chromium credits. The installed CLI completes the local browser flows
  and rejects invalid inputs.
- Purge removes the package files and keeps the profile. Existing browser
  associations remain unchanged through installation, launch and purge.

The verifier skips host triggers and AppArmor activation. Use a clean test
machine to check system policy, software center presentation, desktop shell
grouping and GPU behavior.
