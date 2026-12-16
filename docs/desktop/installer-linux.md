# Open Desktop for Linux

The amd64 Debian package installs the browser in `/opt/open-desktop`, adds a
desktop entry and exposes `open-desktop` and `open-agent` in `/usr/bin`.
The launcher keeps profile data under `$XDG_CONFIG_HOME/open-desktop`
(default `~/.config/open-desktop`). Removing the package preserves that data.
The agent runs in a separate disposable profile. See [agent CLI](agent-cli.md).

## Install a local build

Check the package hash against the build record before installation. A checksum
verifies the bytes. A trusted channel is still required to identify the publisher.
Run these commands from the directory with one build and its checksum.

```sh
sha256sum -c open-desktop_*_amd64.deb.sha256
sudo apt install ./open-desktop_*_amd64.deb
open-agent --help
```

Launch Open Desktop from the application menu. Use `sudo apt purge open-desktop`
to remove the package. It uses Chromium's user namespace sandbox. On systems
with AppArmor enabled the package loads the Chromium profile for the installed
executable. Never disable sandboxing to work around a launch failure.

## Build and verify

Use the pinned Chromium tree with the Desktop patches and sources applied.
Build the chrome target with Go 1.22+ and tsrs on PATH. The packaging script
uses the output from that build, including the CLI and compiled WebUI.
Use an amd64 Ubuntu build host with dpkg-dev, zstd and the runtime libraries.
For a distribution Go toolchain without a LICENSE in GOROOT, set GO_COPYRIGHT
to its installed copyright file. Increment DEB_REVISION for another package
of the same Open and Chromium versions.

```sh
Desktop/tools/installers/linux/build-deb.sh /path/to/chromium/src/out/Open .re/dist
Desktop/tools/installers/linux/verify-deb.sh .re/dist/open-desktop_*_amd64.deb
```

Verification installs the package with dpkg into a temporary root in a user
namespace, using a copy of the host's dependency records. It checks the files,
starts the installed launcher headlessly, connects through Open's automation
socket, exercises the installed CLI, purges the package and checks that the
profile remains. It skips host triggers and AppArmor activation. Use a clean
test machine for system policy, desktop menu and GPU checks.
