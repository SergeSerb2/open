#!/usr/bin/env bash
# Run on the Ubuntu amd64 build host after building the integrated chrome target.
set -euo pipefail
umask 022
repo=$(realpath "$(dirname "$0")/../../../..")
linux="$repo/Desktop/tools/installers/linux"
branding="$linux/../branding"
export PYTHONDONTWRITEBYTECODE=1
source "$repo/Desktop/VERSIONS"
out=$(realpath "${1:?pass the Chromium out/Open directory}")
dest=$(realpath -m "${2:?pass a destination directory}")
src=$(realpath "$out/../..")
test "$(dpkg --print-architecture)" = amd64
test "$(git -C "$src" rev-parse HEAD)" = "$CHROMIUM_COMMIT"
test -x "$out/open-agent"
test -x "$out/chrome"
grep -q IDR_OPEN_DESKTOP_SIDEBAR_HTML "$out/resources.pak.info"
mkdir -p "$dest"
stage=$(mktemp -d "$dest/.deb.XXXXXXXX")
trap 'rm -rf "$stage"' EXIT
cd "$stage"
root=debian/open-desktop
app="$root/opt/open-desktop"
doc="$root/usr/share/doc/open-desktop"
mkdir -p "$root"/{DEBIAN,usr/bin,usr/share/applications,etc/apparmor.d} "$app/locales" "$app/extensions" "$doc"
install -m755 "$out"/{chrome,chrome_crashpad_handler,open-agent,libEGL.so,libGLESv2.so,libvulkan.so.1,libvk_swiftshader.so,libqt5_shim.so,libqt6_shim.so} "$app/"
install -m644 "$out"/{resources.pak,chrome_100_percent.pak,chrome_200_percent.pak,headless_command_resources.pak,icudtl.dat,v8_context_snapshot.bin,snapshot_blob.bin,vk_swiftshader_icd.json} "$app/"
install -m644 "$out"/locales/*.pak "$app/locales/"
cp -R "$out"/{resources,MEIPreload,hyphen-data} "$app/"
python3 -B "$branding/brand-paks.py" --out-dir "$out" --stage "$app"
sed -e "s/@PRODUCT_VERSION@/$OPEN_DESKTOP_VERSION/" -e "s/@CHROMIUM_VERSION@/$CHROMIUM_TAG/" \
  "$linux/open-desktop" > "$root/usr/bin/open-desktop"
chmod 755 "$root/usr/bin/open-desktop"
ln -s ../../opt/open-desktop/open-agent "$root/usr/bin/open-agent"
icons="$root/usr/share/icons/hicolor"
for size in 16 24 32 48 64 96 128 256 512; do
  install -Dm644 "$branding/linux/$size.png" "$icons/${size}x${size}/apps/open-desktop.png"
done
install -Dm644 "$branding/open-desktop.svg" "$icons/scalable/apps/open-desktop.svg"
install -m644 "$linux/open-desktop.desktop" "$root/usr/share/applications/"
install -Dm644 -t "$root/usr/share/metainfo" "$linux/io.github.sergeserb2.opendesktop.metainfo.xml"
sed 's/@@usr_bin_symlink_name/open-desktop/g;s|@@INSTALLDIR|/opt/open-desktop|g;s/@@PROGNAME/chrome/g' \
  "$src/chrome/installer/linux/common/apparmor.template" > "$root/etc/apparmor.d/open-desktop"
echo /etc/apparmor.d/open-desktop > "$root/DEBIAN/conffiles"
install -m755 "$linux/postinst" "$root/DEBIAN/"
install -m644 "$src/LICENSE" "$doc/copyright"
install -m644 "$repo/docs/desktop/agent-cli.md" "$doc/"
(cd "$src" && python3 tools/licenses/licenses.py credits --target-os=linux "$stage/$doc/credits.html")
test -s "$doc/credits.html"
if [[ -f "$(go env GOROOT)/LICENSE" ]]; then
  install -m644 "$(go env GOROOT)/LICENSE" "$doc/go-copyright"
else
  install -m644 "$GO_COPYRIGHT" "$doc/go-copyright"
fi
version="$OPEN_DESKTOP_VERSION+${CHROMIUM_TAG}-${DEB_REVISION:-3}"
printf 'Source: open-desktop\n\nPackage: open-desktop\nArchitecture: amd64\n' > debian/control
deps=$(dpkg-shlibdeps -O "$app"/{chrome,chrome_crashpad_handler,libEGL.so,libGLESv2.so,libvulkan.so.1,libvk_swiftshader.so})
[[ "$deps" == shlibs:Depends=lib* ]]
cat > "$root/DEBIAN/control" <<META
Package: open-desktop
Version: $version
Architecture: amd64
Section: web
Homepage: https://github.com/SergeSerb2/open
Priority: optional
Maintainer: Open Desktop Team <noreply@users.noreply.github.com>
Installed-Size: $(du -sk "$root"|cut -f1)
Depends: ${deps#shlibs:Depends=}, libgtk-3-0t64 | libgtk-4-1
Recommends: xdg-utils, fonts-liberation, libvulkan1
Description: Open Desktop web browser
 Chromium-based browser with vertical tabs, Spaces and an isolated agent CLI.
META
(cd "$root" && find opt usr etc -type f -print0 |sort -z |xargs -0 md5sum >DEBIAN/md5sums)
file=open-desktop_${version}_amd64.deb
dpkg-deb --root-owner-group -Zzstd -z8 --threads-max=3 --build "$root" "$file"
mv "$file" "$dest/"
(cd "$dest" && sha256sum "$file" |tee "$file.sha256")
