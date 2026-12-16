#!/bin/bash
# Package an existing Open Desktop Chromium.app build as "Open Desktop.app"
# in a DMG. Runs on macOS. The source app and the Chromium out dir are only
# read. See docs/desktop/installer-mac.md.
#
# usage: package.sh --app PATH/Chromium.app --out-dir CHROMIUM_OUT
#                   --agent PATH/open-agent --dest NEW_DIR
#                   [--webui STAGE_DIR/resources] [--identity NAME|-]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
desktop=$(cd "$here/../../.." && pwd)
source "$desktop/VERSIONS"

BUNDLE_ID=io.github.sergeserb2.opendesktop
PRODUCT="Open Desktop"
identity=- webui= app= out= agent= dest=
while (($#)); do
  case $1 in
    --app) app=$2 ;;
    --out-dir) out=$2 ;;
    --agent) agent=$2 ;;
    --dest) dest=$2 ;;
    --webui) webui=$2 ;;
    --identity) identity=$2 ;;
    *) echo "unknown argument $1" >&2; exit 2 ;;
  esac
  shift 2
done
[[ -n $app && -n $out && -n $agent && -n $dest ]] || { sed -n 2,9p "$0" >&2; exit 2; }
[[ ! -e $dest ]] || { echo "$dest already exists" >&2; exit 1; }
app=$(cd "$app" && pwd) out=$(cd "$out" && pwd)
src=$(cd "$out/../.." && pwd)
python=${PYTHON:-/opt/homebrew/bin/python3}
pb=/usr/libexec/PlistBuddy

framework="Contents/Frameworks/Chromium Framework.framework"
version=$("$pb" -c 'Print :CFBundleShortVersionString' "$app/Contents/Info.plist")
[[ $version == "$CHROMIUM_TAG" ]] || { echo "app is Chromium $version, VERSIONS pins $CHROMIUM_TAG" >&2; exit 1; }
[[ $(lipo -archs "$agent") == arm64 ]] || { echo "$agent is not an arm64 Mach-O" >&2; exit 1; }

mkdir -p "$dest/stage"
dest=$(cd "$dest" && pwd)
target="$dest/stage/$PRODUCT.app"
log() { printf '%s %s\n' "$(date +%H:%M:%S)" "$*"; }

log "clone $app"
cp -cR "$app" "$target"   # APFS clone: no extra space until a file changes
xattr -cr "$target"
fw="$target/$framework/Versions/$version"

if [[ -n $webui ]]; then
  log "repack WebUI resources from $webui"
  "$python" "$here/repack-pak.py" --out-dir "$out" --resources "$webui" \
    --pak "$fw/Resources/resources.pak"
fi

log "add open-agent"
cp "$agent" "$target/Contents/MacOS/open-agent"
chmod 755 "$target/Contents/MacOS/open-agent"

log "set identity $BUNDLE_ID, profile dir ~/Library/Application Support/$PRODUCT"
plist="$target/Contents/Info.plist"
"$pb" -c "Set :CFBundleIdentifier $BUNDLE_ID" \
      -c "Set :CFBundleName $PRODUCT" \
      -c "Set :CFBundleDisplayName $PRODUCT" \
      -c "Add :CrProductDirName string $PRODUCT" \
      -c "Add :OpenDesktopVersion string $OPEN_DESKTOP_VERSION" "$plist"
# Nested bundle IDs derive from the outer one, as a build with this ID would.
for nested in "$fw/Resources/Info.plist" "$fw/Helpers/"*.app/Contents/Info.plist; do
  id=$("$pb" -c 'Print :CFBundleIdentifier' "$nested")
  [[ $id == org.chromium.Chromium.* ]] || { echo "unexpected nested ID $id" >&2; exit 1; }
  "$pb" -c "Set :CFBundleIdentifier $BUNDLE_ID${id#org.chromium.Chromium}" "$nested"
done
# Localized name and permission texts name the product.
"$python" - "$target/Contents/Resources" "$PRODUCT" <<'PY'
import json, plistlib, subprocess, sys
from pathlib import Path
resources, product = Path(sys.argv[1]), sys.argv[2]
count = 0
for strings in sorted(resources.glob("*.lproj/InfoPlist.strings")):
    data = json.loads(subprocess.check_output(["plutil", "-convert", "json", "-o", "-", str(strings)]))
    for key in data:
        if key in ("CFBundleDisplayName", "CFBundleName") or key.endswith("UsageDescription"):
            data[key] = data[key].replace("Chromium", product)
    strings.write_bytes(plistlib.dumps(data, fmt=plistlib.FMT_BINARY))
    count += 1
if count < 50:
    raise SystemExit(f"only {count} InfoPlist.strings files")
print(f"updated {count} InfoPlist.strings files")
PY

# Sign inside out with Chromium's own parts list (chrome/installer/mac/signing/parts.py)
# and entitlements (chrome/app/*.plist). Only Developer ID signatures use network timestamps.
timestamp=--timestamp
full=restrict,library,kill,runtime helper=restrict,kill,runtime
if [[ $identity == - ]]; then
  # Ad-hoc signatures carry no Team ID. The hardened runtime always applies
  # library validation, which then refuses the app's own framework ("different
  # Team IDs"), and dyld refuses @executable_path loads in a restricted process
  # without library validation. Ad-hoc builds keep entitlements and kill only.
  timestamp=--timestamp=none
  full=kill helper=kill
fi
ent=$src/chrome/app
sign() { # path options [entitlements] [identifier]
  local args=(--force --sign "$identity" "$timestamp" --options "$2")
  [[ -z ${3:-} ]] || args+=(--entitlements "$3")
  [[ -z ${4:-} ]] || args+=(--identifier "$4")
  codesign "${args[@]}" "$1"
}
log "sign with identity '$identity'"
for lib in "$fw/Libraries/"*.dylib; do
  codesign --force --sign "$identity" "$timestamp" "$lib"
done
sign "$fw/Helpers/chrome_crashpad_handler" "$full"
sign "$fw/Helpers/app_mode_loader" "$full"
sign "$fw/Helpers/web_app_shortcut_copier" "$full" "" "$BUNDLE_ID.web_app_shortcut_copier"
sign "$fw/Helpers/Chromium Helper.app" "$full"
sign "$fw/Helpers/Chromium Helper (Renderer).app" "$helper" "$ent/helper-renderer-entitlements.plist"
sign "$fw/Helpers/Chromium Helper (GPU).app" "$helper" "$ent/helper-gpu-entitlements.plist"
sign "$fw/Helpers/Chromium Helper (Alerts).app" "$full"
codesign --force --sign "$identity" "$timestamp" "$target/$framework"
sign "$target/Contents/MacOS/open-agent" "$full" "" "$BUNDLE_ID.open-agent"
sign "$target" "$full" "$ent/app-entitlements.plist"

verify_app() { # app
  local a=$1 f="$1/$framework/Versions/$version" item
  codesign --verify --deep --strict "$a"
  # Every Mach-O file in the bundle must carry a valid signature.
  local machos=0
  while IFS= read -r -d '' item; do
    if file -b "$item" | grep -q Mach-O; then
      codesign --verify --strict "$item"
      machos=$((machos + 1))
    fi
  done < <(find "$a" -type f -print0)
  ((machos >= 12)) || { echo "only $machos Mach-O files in $a" >&2; exit 1; }
  echo "signatures: bundle --deep --strict and $machos Mach-O files valid"
  "$python" - "$a" "$f" "$ent" "$identity" <<'PY'
import plistlib, subprocess, sys
from pathlib import Path
app, fw, ent, identity = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]), sys.argv[4]
expect = {
    app: ent / "app-entitlements.plist",
    fw / "Helpers/Chromium Helper (Renderer).app": ent / "helper-renderer-entitlements.plist",
    fw / "Helpers/Chromium Helper (GPU).app": ent / "helper-gpu-entitlements.plist",
    fw / "Helpers/Chromium Helper.app": None,
    fw / "Helpers/Chromium Helper (Alerts).app": None,
    app / "Contents/MacOS/open-agent": None,
}
for path, source in expect.items():
    raw = subprocess.run(["codesign", "-d", "--entitlements", "-", "--xml", str(path)],
                         capture_output=True, check=True).stdout
    actual = plistlib.loads(raw) if raw.strip() else {}
    wanted = plistlib.loads(source.read_bytes()) if source else {}
    if actual != wanted:
        raise SystemExit(f"entitlements differ for {path.name}: {actual} != {wanted}")
    info = subprocess.run(["codesign", "-dvv", str(path)], capture_output=True, text=True).stderr
    flags = info.split("flags=")[1].split("\n")[0]
    if ("runtime" in flags) == (identity == "-"):
        raise SystemExit(f"unexpected hardened runtime state on {path.name}: {flags}")
    if identity != "-" and f"Authority={identity}" not in info:
        raise SystemExit(f"{path.name} is not signed by {identity}")
print(f"entitlements: {len(expect)} parts match Chromium's sources; hardened runtime "
      f"{'off (ad-hoc)' if identity == '-' else 'on'}")
PY
}
log "verify staged app"
verify_app "$target"

dmg="$dest/Open-Desktop-$OPEN_DESKTOP_VERSION-chromium-$version-macos-arm64.dmg"
log "create $dmg"
mkdir "$dest/dmgroot"
cp -cR "$target" "$dest/dmgroot/$PRODUCT.app"
ln -s /Applications "$dest/dmgroot/Applications"
hdiutil create -quiet -volname "$PRODUCT" -srcfolder "$dest/dmgroot" -fs HFS+ \
  -format UDZO -imagekey zlib-level=9 "$dmg"
rm -rf "$dest/dmgroot"
if [[ $identity != - ]]; then
  codesign --force --sign "$identity" "$timestamp" "$dmg"
  codesign --verify --strict "$dmg"
fi
hdiutil verify -quiet "$dmg"

log "mount read-only and install into $dest/installed"
mnt="$dest/mnt"
mkdir "$mnt"
hdiutil attach -quiet -readonly -nobrowse -noautoopen -mountpoint "$mnt" "$dmg"
trap 'hdiutil detach -quiet "$mnt" 2>/dev/null || true' EXIT
[[ $(readlink "$mnt/Applications") == /Applications ]]
verify_app "$mnt/$PRODUCT.app"
mkdir "$dest/installed"
ditto "$mnt/$PRODUCT.app" "$dest/installed/$PRODUCT.app"
hdiutil detach -quiet "$mnt"
trap - EXIT
rmdir "$mnt"
verify_app "$dest/installed/$PRODUCT.app"
# Compare without following symlinks: paths, link targets, modes and contents.
"$python" - "$target" "$dest/installed/$PRODUCT.app" <<'PY'
import hashlib, os, stat, sys
def manifest(root):
    entries = {}
    for base, dirs, files in os.walk(root):
        for name in dirs + files:
            path = os.path.join(base, name)
            st = os.lstat(path)
            if stat.S_ISLNK(st.st_mode):
                value = ("link", os.readlink(path))
            elif stat.S_ISDIR(st.st_mode):
                value = ("dir", stat.S_IMODE(st.st_mode))
            else:
                with open(path, "rb") as f:
                    value = ("file", stat.S_IMODE(st.st_mode), hashlib.file_digest(f, "sha256").hexdigest())
            entries[os.path.relpath(path, root)] = value
    return entries
staged, installed = manifest(sys.argv[1]), manifest(sys.argv[2])
if staged != installed:
    diff = sorted(k for k in staged.keys() | installed.keys() if staged.get(k) != installed.get(k))
    raise SystemExit(f"installed copy differs from the staged app: {diff[:10]}")
files = sum(v[0] == "file" for v in staged.values())
print(f"installed copy matches the staged app: {len(staged)} entries, {files} files hashed")
PY
rm -rf "$dest/stage"

(cd "$dest" && shasum -a 256 "${dmg##*/}" | tee "${dmg##*/}.sha256")
log "done"
