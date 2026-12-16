#!/usr/bin/env bash
# Exercise dpkg without modifying the host's installations or package database.
set -euo pipefail
repo=$(realpath "$(dirname "$0")/../../../..")
deb=$(realpath "${1:?pass the deb file}")
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
export HOME="$root/home/tester" XDG_CONFIG_HOME="$root/home/tester/.config" PYTHONDONTWRITEBYTECODE=1
mkdir -p "$HOME" "$root/var/lib/dpkg"/{info,updates,triggers}
cp /var/lib/dpkg/status "$root/var/lib/dpkg/status"
cp /var/lib/dpkg/info/*.list "$root/var/lib/dpkg/info/"
dpkg_test() {
  unshare -Ur dpkg --log="$root/dpkg.log" --root="$root" --force-script-chrootless --no-triggers "$@"
}
dpkg_test --install "$deb"
(cd "$root" && md5sum --quiet -c var/lib/dpkg/info/open-desktop.md5sums)
export PATH="$root/usr/bin:$PATH"
test "$(command -v open-agent)" = "$root/usr/bin/open-agent"
open-desktop --version
PYTHONPATH="$repo/Desktop/tests/e2e" python3 - <<'PYTHON'
import os
import subprocess
from backend_open import OpenSocketClient

path = os.path.join(os.environ["HOME"], "verify.sock")
browser = subprocess.Popen(["open-desktop", "--headless", "--no-first-run",
                            "--disable-background-networking", "--password-store=basic",
                            "--automation-socket=" + path])
try:
    client = OpenSocketClient.wait_for(path, deadline_s=30)
    try:
        print("Installed browser", client.call("hello").get("protocol"))
        client.call("app.quit")
    finally:
        client.close()
    if browser.wait(timeout=15):
        raise SystemExit("Installed browser did not exit cleanly")
finally:
    if browser.poll() is None:
        browser.terminate()
        browser.wait(timeout=10)
PYTHON
test -f "$XDG_CONFIG_HOME/open-desktop/Local State"
test ! -e "$XDG_CONFIG_HOME/chromium/Local State"
open-agent --help > "$root/agent-help"
grep -q -- "--isolated" "$root/agent-help"
python3 "$repo/Desktop/tests/e2e/agent_cli.py" "$root/usr/bin/open-agent"
dpkg_test --purge open-desktop
for f in usr/bin/open-agent usr/bin/open-desktop opt/open-desktop etc/apparmor.d/open-desktop usr/share/applications/open-desktop.desktop; do
  test ! -e "$root/$f" && test ! -L "$root/$f" || exit 1
done
test -f "$XDG_CONFIG_HOME/open-desktop/Local State"
echo 'PASS install, launch, CLI, purge and profile retention'
