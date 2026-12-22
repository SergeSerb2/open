#!/bin/bash
# Package an existing Open Desktop Chromium.app build as "Open Desktop.app"
# in a DMG. Runs on macOS. The source app and the Chromium out dir are only
# read. See docs/desktop/installer-mac.md.
#
# usage: package.sh --app PATH/Chromium.app --out-dir CHROMIUM_OUT
#                   --agent PATH/open-agent --dest NEW_DIR
#                   [--webui STAGE_DIR/resources] [--identity NAME|-]
#                   [--profile FILE.provisionprofile]
#                   [--host-signature FILE.sig]
#                   [--sparkle Sparkle-VERSION.tar.xz] [--update-key PUBLIC_KEY]
#
# With --sparkle and an update key (the argument, or OPEN_DESKTOP_UPDATE_KEY in
# VERSIONS) the app can update itself. See docs/desktop/updates-mac.md.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
desktop=$(cd "$here/../../.." && pwd)
source "$desktop/VERSIONS"
branding="$here/../branding"
export PYTHONDONTWRITEBYTECODE=1

BUNDLE_ID=io.github.sergeserb2.opendesktop
TEAM_ID=78A5P57U23
PRODUCT="Open Desktop"
identity=- profile= webui= app= out= agent= dest= sparkle= update_key=$OPEN_DESKTOP_UPDATE_KEY host_signature=
while (($#)); do
  case $1 in
    --app) app=$2 ;;
    --out-dir) out=$2 ;;
    --agent) agent=$2 ;;
    --dest) dest=$2 ;;
    --webui) webui=$2 ;;
    --identity) identity=$2 ;;
    --profile) profile=$2 ;;
    --sparkle) sparkle=$2 ;;
    --update-key) update_key=$2 ;;
    --host-signature) host_signature=$2 ;;
    *) echo "unknown argument $1" >&2; exit 2 ;;
  esac
  shift 2
done
[[ -n $app && -n $out && -n $agent && -n $dest ]] || { sed -n 2,15p "$0" >&2; exit 2; }
[[ -z $profile || $identity != - ]] || { echo "--profile needs --identity: an ad-hoc signature has no team" >&2; exit 2; }
[[ ! -e $dest ]] || { echo "$dest already exists" >&2; exit 1; }
app=$(cd "$app" && pwd) out=$(cd "$out" && pwd)
src=$(cd "$out/../.." && pwd)
python=${PYTHON:-/opt/homebrew/bin/python3}
pb=/usr/libexec/PlistBuddy

framework="Contents/Frameworks/Chromium Framework.framework"
version=$("$pb" -c 'Print :CFBundleShortVersionString' "$app/Contents/Info.plist")
[[ $version == "$CHROMIUM_TAG" ]] || { echo "app is Chromium $version, VERSIONS pins $CHROMIUM_TAG" >&2; exit 1; }
[[ $(lipo -archs "$agent") == arm64 ]] || { echo "$agent is not an arm64 Mach-O" >&2; exit 1; }

# The browser gives this file to the Widevine module only if it was built with
# enable_cdm_host_verification. One without the other never verifies.
host_verification=
[[ -f $out/args.gn ]] || { echo "$out has no args.gn" >&2; exit 1; }
if grep -Eq '^[[:space:]]*enable_cdm_host_verification[[:space:]]*=[[:space:]]*true' "$out/args.gn"; then
  host_verification=1
fi
if [[ -n $host_verification && ! -s $host_signature ]]; then
  echo "$out has enable_cdm_host_verification: pass a signature with --host-signature" >&2; exit 1
fi
if [[ -z $host_verification && -n $host_signature ]]; then
  echo "--host-signature needs a build with enable_cdm_host_verification = true" >&2; exit 1
fi

"$python" -c 'import ds_store, mac_alias'
mkdir -p "$dest/stage"
dest=$(cd "$dest" && pwd)
target="$dest/stage/$PRODUCT.app"
log() { printf '%s %s\n' "$(date +%H:%M:%S)" "$*"; }

log "build native artwork"
art="$dest/art"
mkdir -p "$art/AppIcon.iconset"
swift "$here/artwork.swift" "$branding/mac/dawn.png" "$art/dawn.tiff"
for points in 16 32 128 256 512; do
  cp "$branding/mac/$points.png" "$art/AppIcon.iconset/icon_${points}x$points.png"
  cp "$branding/mac/$((points * 2)).png" "$art/AppIcon.iconset/icon_${points}x$points@2x.png"
done
iconutil -c icns "$art/AppIcon.iconset" -o "$art/VolumeIcon.icns"
mkdir "$art/catalog"
xcrun actool "$branding/mac/OpenDesktop.icon" --compile "$art/catalog" --app-icon OpenDesktop \
  --platform macosx --target-device mac --errors --warnings \
  --minimum-deployment-target "$("$pb" -c 'Print :LSMinimumSystemVersion' "$app/Contents/Info.plist")" \
  --output-partial-info-plist "$art/catalog.plist"
[[ -s $art/catalog/Assets.car ]] || { echo "actool made no Assets.car" >&2; exit 1; }

log "copy $app"
cp -RX "$app" "$target"   # Independent copy without source extended attributes
fw="$target/$framework/Versions/$version"

if [[ -n $webui ]]; then
  log "repack WebUI resources from $webui"
  "$python" "$here/repack-pak.py" --out-dir "$out" --resources "$webui" \
    --pak "$fw/Resources/resources.pak"
fi

"$python" -B "$branding/brand-paks.py" --out-dir "$out" --stage "$fw/Resources"

log "add open-agent"
cp "$agent" "$target/Contents/MacOS/open-agent"
chmod 755 "$target/Contents/MacOS/open-agent"

log "set identity $BUNDLE_ID, profile dir ~/Library/Application Support/$PRODUCT"
# Minutes since 2026-01-01 UTC. It rises with every package and has nothing to
# do with the Chromium version. appcast.py refuses a number that does not rise.
build=$((($(date +%s) - 1767225600) / 60))
feed=
if [[ -n $sparkle && -n $update_key ]]; then
  feed=$OPEN_DESKTOP_FEED_URL
  [[ $identity != - ]] || log "UPDATES STAY OFF: the updater needs a real --identity to compare with"
else
  log "UPDATES ARE OFF: this package needs --sparkle and an update key"
  update_key=
fi
bundle() {
  "$python" "$here/bundle.py" "$1" "$2" "$2/$framework/Versions/$version" \
    "$art/VolumeIcon.icns" "$art/catalog/Assets.car" "$PRODUCT" "$BUNDLE_ID" "$OPEN_DESKTOP_VERSION" \
    "$build" "$feed" "$update_key"
}
bundle write "$target"

if [[ -n $host_signature ]]; then
  log "add the host signature for Widevine"
  cp -X "$host_signature" "$fw/Resources/Chromium Framework.sig"
fi

# Sign inside out with Chromium's own parts list (chrome/installer/mac/signing/parts.py)
# and helper entitlements (chrome/app/*.plist). The app has its own. Only Developer ID signatures use network timestamps.
timestamp=--timestamp
full=restrict,library,kill,runtime helper=restrict,kill,runtime
# The CDM helper loads a module from another team. dyld refuses @executable_path
# loads in a restricted process without library validation, so no "restrict".
cdm=kill,runtime
cdm_constraint=(--library-constraint "$here/cdm-library-constraint.plist" --enforce-constraint-validity)
if [[ $identity == - ]]; then
  # Ad-hoc signatures carry no Team ID. The hardened runtime always applies
  # library validation, which then refuses the app's own framework ("different
  # Team IDs"), and dyld refuses @executable_path loads in a restricted process
  # without library validation. Ad-hoc builds keep entitlements and kill only.
  timestamp=--timestamp=none
  # The library constraint names team IDs too, so it needs a real identity.
  full=kill helper=kill cdm=kill cdm_constraint=()
fi
ent=$src/chrome/app
app_ent="$dest/app-entitlements.plist"
"$python" "$here/entitlements.py" write "$app_ent" "$TEAM_ID" "$BUNDLE_ID" ${profile:+"$profile"}
[[ -z $profile ]] || cp -X "$profile" "$target/Contents/embedded.provisionprofile"
sign() { # path options [entitlements] [identifier]
  local args=(--force --sign "$identity" "$timestamp" --options "$2")
  [[ -z ${3:-} ]] || args+=(--entitlements "$3")
  [[ -z ${4:-} ]] || args+=(--identifier "$4")
  codesign "${args[@]}" "$1"
}
log "sign with identity '$identity'"
[[ -z $feed ]] || "$here/embed-sparkle.sh" "$sparkle" "$fw/Frameworks" "$identity" "$timestamp"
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
codesign --force --sign "$identity" "$timestamp" --options "$cdm" \
  --entitlements "$here/cdm-helper-entitlements.plist" ${cdm_constraint[@]+"${cdm_constraint[@]}"} \
  "$fw/Helpers/Chromium Helper (CDM).app"
codesign --force --sign "$identity" "$timestamp" "$target/$framework"
sign "$target/Contents/MacOS/open-agent" "$full" "" "$BUNDLE_ID.open-agent"
sign "$target" "$full" "$app_ent"

verify_app() { # app
  local a=$1 f="$1/$framework/Versions/$version" item
  [[ $(lipo -archs "$a/Contents/MacOS/Chromium") == arm64 ]]
  bundle verify "$a"
  # The Keychain item must be Open's own. Another Chromium browser's item would
  # raise an access prompt, and the two browsers would share one key.
  if ! LC_ALL=C grep -aqF "$PRODUCT Safe Storage" "$f/Chromium Framework" ||
     LC_ALL=C grep -aqF "Chromium Safe Storage" "$f/Chromium Framework"; then
    echo "$a does not use the Keychain service '$PRODUCT Safe Storage'" >&2; exit 1
  fi
  codesign --verify --deep --strict "$a"
  # Every Mach-O file in the bundle must carry a valid signature.
  # Only the CDM helper may load libraries of other teams.
  local machos=0 cdm_exe="$f/Helpers/Chromium Helper (CDM).app/Contents/MacOS/Chromium Helper (CDM)"
  while IFS= read -r -d '' item; do
    if file -b "$item" | grep -q Mach-O; then
      codesign --verify --strict "$item"
      machos=$((machos + 1))
      if [[ $item != "$cdm_exe" ]] && codesign -d --entitlements - --xml "$item" 2>/dev/null |
           LC_ALL=C grep -a disable-library-validation >/dev/null; then
        echo "$item turns library validation off" >&2; exit 1
      fi
    fi
  done < <(find "$a" -type f -print0)
  ((machos >= 13)) || { echo "only $machos Mach-O files in $a" >&2; exit 1; }
  echo "signatures: bundle --deep --strict and $machos Mach-O files valid"
  "$python" "$here/entitlements.py" verify "$a" "$f/Chromium Framework" "$TEAM_ID" "$BUNDLE_ID" \
    ${profile:+"$profile"}
  "$python" - "$a" "$f" "$ent" "$identity" "$app_ent" "$here/cdm-helper-entitlements.plist" <<'PY'
import plistlib, subprocess, sys
from pathlib import Path
app, fw, ent, identity = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]), sys.argv[4]
expect = {
    app: Path(sys.argv[5]),
    fw / "Helpers/Chromium Helper (Renderer).app": ent / "helper-renderer-entitlements.plist",
    fw / "Helpers/Chromium Helper (GPU).app": ent / "helper-gpu-entitlements.plist",
    fw / "Helpers/Chromium Helper (CDM).app": Path(sys.argv[6]),
    fw / "Helpers/Chromium Helper.app": None,
    fw / "Helpers/Chromium Helper (Alerts).app": None,
    app / "Contents/MacOS/open-agent": None,
}
sparkle = fw / "Frameworks/Sparkle.framework/Versions/B"
if sparkle.exists():
    # embed-sparkle.sh drops the entitlements of the archive.
    expect |= {sparkle / part: None for part in ("Autoupdate", "Updater.app",
               "XPCServices/Downloader.xpc", "XPCServices/Installer.xpc")}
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
helper = fw / "Helpers/Chromium Helper (CDM).app"
info = subprocess.run(["codesign", "-dvvvv", str(helper)], capture_output=True, text=True).stderr
if ("Has Library Load Constraints" in info) == (identity == "-"):
    raise SystemExit(f"unexpected library constraint state on {helper.name}")
print(f"entitlements: {len(expect)} parts match their sources; hardened runtime "
      f"{'off (ad-hoc)' if identity == '-' else 'on'}")
PY
}
log "verify staged app"
verify_app "$target"

dmg="$dest/Open-Desktop-$OPEN_DESKTOP_VERSION-chromium-$version-macos-arm64.dmg"
log "create $dmg"
mnt="$dest/mnt"
mkdir "$mnt"
attach() {
  hdiutil attach -nobrowse -noautoopen -mountpoint "$mnt" "$@"
  trap 'hdiutil detach "$mnt"' EXIT
}
detach() {
  hdiutil detach "$mnt"
  trap - EXIT
}
# Write Finder metadata on the actual volume so its background alias survives conversion.
rw="$dest/writable.dmg"
size=$(du -sm "$target" | cut -f1)
hdiutil create -volname "$PRODUCT" -size "$((size + 128))m" -fs HFS+ "$rw"
attach "$rw"
ditto "$target" "$mnt/$PRODUCT.app"
ln -s /Applications "$mnt/Applications"
mkdir "$mnt/.background"
cp "$art/dawn.tiff" "$mnt/.background/"
cp "$art/VolumeIcon.icns" "$mnt/.VolumeIcon.icns"
SetFile -a C "$mnt"
"$python" "$here/finder.py" write "$mnt" "$art"
detach
hdiutil convert "$rw" -format UDZO -imagekey zlib-level=9 -o "$dmg"
rm "$rw"
if [[ $identity != - ]]; then
  codesign --force --sign "$identity" "$timestamp" "$dmg"
  codesign --verify --strict "$dmg"
fi
hdiutil verify "$dmg"

log "mount read-only and install into $dest/installed"
attach -readonly "$dmg"
"$python" "$here/finder.py" verify "$mnt" "$art"
verify_app "$mnt/$PRODUCT.app"
mkdir "$dest/installed"
ditto "$mnt/$PRODUCT.app" "$dest/installed/$PRODUCT.app"
detach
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
