#!/bin/bash
set -euo pipefail
test "$OPEN_HEAVY_KIND" = exclusive
run=$(cd "$(dirname "$0")/.." && pwd)
if [[ $1 != locked ]]; then
  exec /usr/bin/lockf -k /tmp/open-onscreen-e2e.lock bash "$0" locked "$1"
fi
/usr/sbin/system_profiler SPDisplaysDataType | grep -E 'Resolution:|UI Looks like:|Main Display:|Refresh Rate:'
case "$2" in
  pins) exec /opt/homebrew/bin/python3 -Bu "$run/kit/check-pins.py" ;;
  state_store_flows|archive_flows)
    exec /opt/homebrew/bin/python3 -Bu "$run/Desktop/tests/e2e/$2.py" \
      --open-binary "$PWD/src/out/Open/Chromium.app/Contents/MacOS/Chromium" --out-dir "$run/$2"
    ;;
  *) exit 2 ;;
esac
