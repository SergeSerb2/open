#!/usr/bin/env bash
# Exercise dpkg without modifying the host's installations or package database.
set -euo pipefail
repo=$(realpath "$(dirname "$0")/../../../..")
deb=$(realpath "${1:?pass the deb file}")
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
export HOME="$root/home/tester" XDG_CONFIG_HOME="$root/home/tester/.config" PYTHONDONTWRITEBYTECODE=1
export XDG_DATA_HOME="$HOME/.local/share" XDG_CACHE_HOME="$HOME/.cache" XDG_RUNTIME_DIR="$HOME/run"
export XDG_DATA_DIRS="$root/usr/share:/usr/local/share:/usr/share"
unset WAYLAND_DISPLAY DISPLAY DBUS_SESSION_BUS_ADDRESS
mkdir -p "$XDG_CONFIG_HOME" "$XDG_RUNTIME_DIR" "$root/var/lib/dpkg"/{info,updates,triggers}
chmod 700 "$XDG_RUNTIME_DIR"
cat > "$root/browser-defaults" <<'DEFAULTS'
[Default Applications]
x-scheme-handler/http=existing-browser.desktop
x-scheme-handler/https=existing-browser.desktop
text/html=existing-browser.desktop
application/xhtml+xml=existing-browser.desktop
DEFAULTS
cp "$root/browser-defaults" "$XDG_CONFIG_HOME/mimeapps.list"
check_defaults() {
  cmp "$root/browser-defaults" "$XDG_CONFIG_HOME/mimeapps.list"
  test ! -e "$XDG_DATA_HOME/applications/mimeapps.list"
  test ! -e "$root/etc/xdg/mimeapps.list"
  test ! -e "$root/usr/share/applications/mimeapps.list"
}
cp /var/lib/dpkg/status "$root/var/lib/dpkg/status"
cp /var/lib/dpkg/info/*.list "$root/var/lib/dpkg/info/"
dpkg_test() {
  unshare -Ur dpkg --log="$root/dpkg.log" --root="$root" --force-script-chrootless --no-triggers "$@"
}
dpkg_test --install "$deb"
check_defaults
desktop=usr/share/applications/open-desktop.desktop
metadata=usr/share/metainfo/io.github.sergeserb2.opendesktop.metainfo.xml
desktop-file-validate "$root/$desktop"
test -s "$root/$metadata"
appstreamcli validate-tree --strict --no-net "$root"
icons=usr/share/icons/hicolor
branding="$repo/Desktop/tools/installers/branding"
assets=("$desktop" "$metadata" "$icons/scalable/apps/open-desktop.svg")
for size in 16 24 32 48 64 96 128 256 512; do
  png="$icons/${size}x${size}/apps/open-desktop.png"
  cmp "$branding/linux/$size.png" "$root/$png"
  assets+=("$png")
done
cmp "$branding/open-desktop.svg" "$root/$icons/scalable/apps/open-desktop.svg"
(cd "$root" && md5sum --quiet -c var/lib/dpkg/info/open-desktop.md5sums)
export PATH="$root/usr/bin:$PATH"
test "$(command -v open-desktop)" = "$root/usr/bin/open-desktop"
test "$(command -v open-agent)" = "$root/usr/bin/open-agent"
source "$repo/Desktop/VERSIONS"
test "$(open-desktop --version)" = "Open Desktop $OPEN_DESKTOP_VERSION (Chromium $CHROMIUM_TAG)"
test ! -e "$XDG_CONFIG_HOME/open-desktop"
export PYTHONPATH="$repo/Desktop/tests/e2e"
xvfb-run -a dbus-run-session -- python3 "$repo/Desktop/tools/installers/linux/verify-desktop.py" "$root"
test -f "$XDG_CONFIG_HOME/open-desktop/Local State"
test ! -e "$XDG_CONFIG_HOME/chromium/Local State"
dbus-run-session -- python3 "$repo/Desktop/tests/e2e/installed_brand.py" --open-binary "$root/opt/open-desktop/chrome"
open-agent --help > "$root/agent-help"
grep -q -- "--isolated" "$root/agent-help"
python3 "$repo/Desktop/tests/e2e/agent_cli.py" "$root/usr/bin/open-agent"
check_defaults
dpkg_test --purge open-desktop
check_defaults
for f in usr/bin/open-agent usr/bin/open-desktop opt/open-desktop etc/apparmor.d/open-desktop "${assets[@]}"; do
  test ! -e "$root/$f" && test ! -L "$root/$f" || exit 1
done
test -f "$XDG_CONFIG_HOME/open-desktop/Local State"
echo 'PASS install, launch, CLI, unchanged defaults, purge and profile retention'
