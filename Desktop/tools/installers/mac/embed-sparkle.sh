#!/bin/bash
# Put the pinned Sparkle into a Frameworks folder and sign it inside out.
# Sign everything around it afterwards. See docs/desktop/updates-mac.md.
#
# usage: embed-sparkle.sh SPARKLE.tar.xz FRAMEWORKS_DIR IDENTITY|- [codesign options]
set -euo pipefail
desktop=$(cd "$(dirname "$0")/../../.." && pwd)
source "$desktop/VERSIONS"
archive=$1 frameworks=$2 identity=$3
shift 3
echo "$SPARKLE_SHA256  $archive" | shasum -a 256 -c -
temporary=$(mktemp -d)
trap 'rm -rf "$temporary"' EXIT
tar -xf "$archive" -C "$temporary"
framework="$frameworks/Sparkle.framework"
[[ ! -e $framework ]] || { echo "$framework already exists" >&2; exit 1; }
mkdir -p "$frameworks"
# ditto keeps the symbolic links. A copy that follows them breaks the seal.
ditto --norsrc --noextattr --noqtn "$temporary/Sparkle.framework" "$framework"
for part in Headers PrivateHeaders Modules; do
  rm -rf "$framework/$part" "$framework/Versions/B/$part"
done

runtime=(--options runtime)
[[ $identity != - ]] || runtime=()
# The order of Sparkle's documentation. Never --deep. No part keeps an entitlement:
# Autoupdate ships with an application ID, which belongs to Sparkle and not to us.
for part in Autoupdate XPCServices/Downloader.xpc XPCServices/Installer.xpc Updater.app; do
  codesign --force --sign "$identity" ${runtime[@]+"${runtime[@]}"} \
    "$@" "$framework/Versions/B/$part"
done
codesign --force --sign "$identity" ${runtime[@]+"${runtime[@]}"} "$@" "$framework"
codesign --verify --deep --strict "$framework"
