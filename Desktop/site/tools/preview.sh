#!/bin/sh
# Collects the finished site and the lock in an empty folder, ready for `railway up`.
# Nothing else from the repository goes to the server.
set -eu
out=$1
site=$(cd "$(dirname "$0")/.." && pwd)
mkdir "$out"
(cd "$site" && npm run build >/dev/null)
grep -q 'X-Robots-Tag "noindex' "$site/headers.caddy"
cp -R "$site/dist" "$site/headers.caddy" "$site/server/Caddyfile" "$out/"
cp "$site"/server/preview/* "$out/"
