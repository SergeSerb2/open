#!/bin/bash
set -euo pipefail
kit=$(cd "$(dirname "$0")" && pwd)
source "$kit/../Desktop/VERSIONS"
exec /usr/bin/lockf -k /tmp/open-onscreen-e2e.lock /opt/homebrew/bin/python3 -u "$kit/verify-app.py" "$CHROMIUM_TAG" "$CHROMIUM_COMMIT"
