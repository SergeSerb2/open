# Open Desktop macOS DMG

This page tells how to package an existing Open Desktop macOS arm64 build
as `Open Desktop.app` in a DMG. The scripts are in
`Desktop/tools/installers/mac/`. They run on the Mac. They only read the
source app and the Chromium out directory.

## What the package contains

| Part | Source |
| --- | --- |
| Browser | An existing `out/<dir>/Chromium.app` (copied without extended attributes) |
| WebUI | The build's WebUI, optionally updated with a compatible staged change |
| `Contents/MacOS/open-agent` | The Go CLI from `Desktop/src/open/agent/build.py mac arm64 Chromium` |
| Identity | Bundle ID `io.github.sergeserb2.opendesktop`, name `Open Desktop` |
| Profile | `~/Library/Application Support/Open Desktop` (`CrProductDirName`) |

The identity keeps Open Desktop apart from native Open
(`io.github.sergeserb2.open`, `~/Library/Application Support/Open`) and from
Chromium (`org.chromium.Chromium`, `~/Library/Application Support/Chromium`).
Nested bundle IDs take the new prefix the same way a build with this ID would
make them (`.framework`, `.helper`, `.helper.renderer`,
`.framework.AlertNotificationService`). The app and helpers have Open Desktop display
names. English permission descriptions explain each request. Other languages
keep their translations with the new product name. HTTP, HTTPS and file
handlers remain. The package drops the stock `chromium:` direct-launch claim.

## Finder and Dock

The supplied Mac PNGs already have the system's continuous corners. Any other
outline gets an extra gray tile in the Dock. `iconutil` compiles the ten 1× and
2× entries into one ICNS. The browser, Alerts helper and volume use the same
bytes. `actool` compiles the layered `branding/mac/OpenDesktop.icon` into
`Assets.car`, which gives macOS 26 the dark, clear and tinted looks. Both app
bundles get this catalog in place of Chromium's, with `CFBundleIconName` set to
`OpenDesktop`. The ICNS stays for everything that reads `CFBundleIconFile`. Chromium's download tile draws `NSImageNameApplicationIcon` in
`chrome/browser/ui/cocoa/dock_icon.mm`.

The installer uses a two-resolution TIFF made from `branding/mac/dawn.png`,
with a drag instruction and arrow. `finder.py` writes the 720 × 460 icon view
to the mounted HFS+ volume with `ds-store`. It uses `mac-alias` to point Finder
at the background file on that volume. The Applications shortcut links to
`/Applications`. The script mounts with `-nobrowse -noautoopen` and checks
the layout, background alias and custom volume icon after UDZO conversion.
It never drives Finder.

## Steps

Use Xcode tools and Python 3.14+ on the Mac. Keep the entire sibling
`branding/` directory. Install the two Finder metadata libraries in a private
environment. These dependencies run only during packaging.

```sh
/opt/homebrew/bin/python3 -m venv venv
export PYTHON="$PWD/venv/bin/python"
"$PYTHON" -m pip install -r Desktop/tools/installers/mac/requirements.txt
heavy="$HOME/Library/Caches/OpenRE/scripts/heavy.sh"
```

1. Skip steps 1 and 2 for a matching build or existing staged WebUI.
   To apply one later WebUI change, export both trees from Git.

   ```sh
   mkdir before after
   git archive <commit>^ Desktop/webui | tar xf - -C before
   git archive <commit> Desktop/webui | tar xf - -C after
   ```

2. Stage the WebUI resources on the Mac.

   ```sh
   "$heavy" "$PYTHON" Desktop/tools/installers/mac/stage-webui.py \
     --out-dir <src>/out/Open --before before --after after \
     --tsrs <tsrs binary> --dest webui
   ```

   The script copies `<out>/gen/open/webui/preprocessed` and merges the change
   into it with `git merge-file`. A conflict, an added file or a removed file
   stops the script. Then it runs tsrs with the build's own
   `tsconfig_build_ts.json`, so the real generated Mojo bindings check the
   code. It minifies with the build's own `minify_js.py`. Every unchanged
   module must come out byte-identical to the build's `tsc` and `minified`
   output. This proves that the toolchain matches the build.

3. Package from the original Chromium output and choose a new destination
   outside that tree. Omit `--webui` to use the build's unchanged WebUI.

   ```sh
   "$heavy" bash \
     Desktop/tools/installers/mac/package.sh \
     --app <src>/out/Open/Chromium.app --out-dir <src>/out/Open \
     --agent open-agent --webui webui/resources --dest out
   ```

   Add `--sparkle Sparkle-2.10.1.tar.xz` for an app that updates itself. It
   needs an update key, from `OPEN_DESKTOP_UPDATE_KEY` or `--update-key`, and a
   real `--identity`. Without them the updater stays off, and the script
   says so. See [updates-mac.md](updates-mac.md).

   `repack-pak.py` finds each resource by `resource_path` in the build's
   `resources.grd` and by ID in `open_desktop_resources.h`. It replaces an
   entry only when the entry holds exactly the build's input for that path.
   It keeps zstd compression. It stops if the V8 WebUI code cache has the ID.

   After repacking, `branding/brand-paks.py` uses the build's GRIT resource
   maps to brand the staged strings and logos before signing.

4. Run the real flows against the copy from the read-only DMG. Use a short
   temporary home for the automation socket and early Crashpad files.

   ```sh
   set -e
   bin="$PWD/out/installed/Open Desktop.app/Contents/MacOS"
   tests=Desktop/tests/e2e
   temp=$(mktemp -d /tmp/open-dmg.XXXXXX)
   trap 'rm -rf "$temp"' EXIT
   run() {
     "$heavy" env HOME="$temp" CFFIXED_USER_HOME="$temp" TMPDIR="$temp" \
       "$PYTHON" "$@"
   }
   OPEN_HEAVY_EXCLUSIVE=1 run "$tests/agent_cli.py" "$bin/open-agent"
   run "$tests/installed_brand.py" --open-binary "$bin/Chromium"
   run "$tests/runner.py" --backend open --open-headless --open-binary "$bin/Chromium" \
     --suite p1 --scenario P1-15 --with-negative --out-dir out/p1-15
   ```

## Signing

The script signs from the inside out. It uses Chromium's parts list
(`chrome/installer/mac/signing/parts.py`) and Chromium's helper entitlements
(`chrome/app/helper-renderer-entitlements.plist`,
`helper-gpu-entitlements.plist`) from the build's tree. The app has its own
entitlements, see below. `open-agent` gets the
identifier `io.github.sergeserb2.opendesktop.open-agent` and no entitlements.
Ad-hoc signing runs offline. Developer ID signing requests a secure timestamp from Apple for each signature. The script does not submit the DMG for notarization.

| Mode | Options | DMG |
| --- | --- | --- |
| `--identity "<Developer ID …>"` | Chromium's: `restrict,library,kill,runtime`; renderer and GPU `restrict,kill,runtime`; CDM `kill,runtime` | Signed |
| `--identity -` (default, ad-hoc) | `kill` only; entitlements stay | Not signed |

Ad-hoc signatures have no Team ID. The hardened runtime always applies
library validation, and that refuses the app's own framework ("different
Team IDs"). A restricted process without library validation cannot load
`@executable_path` libraries. So an ad-hoc build runs without the hardened
runtime. Notarization needs a Developer ID signature with a secure timestamp.

### The helper for protected media

"Chromium Helper (CDM)" loads Google's Widevine module. It is signed with
`kill,runtime`, `cdm-helper-entitlements.plist` and
`cdm-library-constraint.plist`: it may load code of Open's team and Google's
`libwidevinecdm`, and nothing else besides macOS. The ad-hoc package keeps the
entitlement but not the constraint. The checks stop the build when another part
turns library validation off or when the constraint is missing.
`--host-signature FILE.sig` adds a Widevine host signature. See
[protected-media.md](spec/protected-media.md).

### App entitlements and passkeys

`app-entitlements.plist` holds the seven keys that need no permission from
Apple. macOS does not start an app that claims a restricted entitlement
without a provisioning profile. `entitlements.py` adds the restricted ones
only when `package.sh` gets `--profile FILE.provisionprofile`.

| Package | Added entitlements | Touch ID passkeys | System passkeys |
| --- | --- | --- | --- |
| No `--profile` (also ad-hoc) | None | Off | Off |
| Profile without Apple's browser passkey grant | App ID, Keychain group `78A5P57U23.io.github.sergeserb2.opendesktop.webauthn` | On | Off |
| Profile with the grant | The same, and `com.apple.developer.web-browser.public-key-credential` | On | On |

Touch ID passkeys do not need Apple's grant. They do need a normal Developer
ID provisioning profile, because `keychain-access-groups` is restricted too.
The browser must also contain the identity from patch 0072, which sets the
group that it asks for.

With a profile, packaging stops when the profile is expired, is not for this
team, app ID, Keychain group or macOS, or is not a Developer ID profile. It
also stops when the profile does not contain the signing certificate, or when
the browser was compiled for another group. The profile becomes
`Contents/embedded.provisionprofile`.

VERIFIED on the M1: a small ad-hoc binary with `app-entitlements.plist` runs,
and the same binary with the Keychain group is killed at start (exit 137).
NOT VERIFIED: a package with a real profile, and a passkey in the app.

The Developer ID key in the M5 login Keychain is not usable over SSH:
`codesign` returns `errSecInternalComponent`, and `security` reports "User
interaction is not allowed". Run `package.sh` with `--identity` from a shell
in the user's GUI session to sign with it.

The checks run on the staged app, on the mounted DMG and on the installed
copy: `codesign --verify --deep --strict` on the bundle, `codesign --verify
--strict` on every Mach-O file, the exact entitlements of seven parts against
their source files, the provisioning profile, the hardened-runtime state for the mode, the
`/Applications` link in the DMG and a hash of every file in the installed copy
against the staged app.

## M5 package of 2026-12-19

This is a local arm64 package with the December 15 browser. The packaging
checkout starts at `cdd31fd3` and includes the shared branding changes
`2931fc80` and `d493e9b4`. It does not contain a fresh native build of that
checkout.

The M5 had 17 GiB free during preflight. Its earlier native build scripts
stop below 20 GiB (`ui-welcome-r1/mac.sh` and
`lib-settings-stage/recover_build.py`). On `src-sync`,
`third_party/ninja/ninja -n -d explain -C out/Open chrome` required regeneration
because `open/webui/panels/BUILD.gn` was missing. Replaying the current patches
on clean inputs in a separate directory found 116 differing or missing files.
The existing dependency log referenced 20 of the changed headers from 565
targets. The shared build was left in place.

| Item | Evidence |
| --- | --- |
| DMG | `~/Developer/open-desktop/dmg-cdd31fd3/out/Open-Desktop-0.1.0-chromium-160.0.8195.19-macos-arm64.dmg`, 241,444,461 bytes |
| SHA-256 | `ac54f526000ce48c532b71c988c68808764c436252666c8b4315b6866de600c3` |
| Browser | `~/Developer/open-desktop/src-sync/out/Open/Chromium.app`, framework built December 15 at 12:21, SHA-256 `8306e8de45f3010beea36f4d097f0f79d75532af5a666df665855289f01b25ad` before signing |
| WebUI | Six previously staged resources in `~/Developer/open-desktop/dmg-mac/webui/resources` from the `e1f7a5a8` change. All 42 Open WebUI entries matched the December 15 installed copy byte for byte. |
| CLI | Supplied mac arm64 binary, SHA-256 `157ccfe850a010a6200079d4eb543f431ce946a9835a0f638b3183780aba8f3f` before signing |
| Signing | Ad hoc, `flags=0x202(adhoc,kill)`. Unsigned DMG. No notarization. |

VERIFIED on the M5 by the commands above. See `dmg-cdd31fd3/out.log`
and the logs in `dmg-cdd31fd3/out/`.

- Packaging branded 57 locale packs and 21 logos. All three app copies passed
  deep strict verification, 13 Mach-O checks, six entitlement checks and 58
  localized metadata checks. The installed copy matched all 662 staged entries
  including 336 file hashes.
- `hdiutil verify` passed. The mounted image had the two visible items at
  (195, 185) and (525, 185). `NSWorkspace.icon(forFile:)` resolved the sunrise
  for the volume, Alerts helper and both app paths. The mounted and copied
  app icons rendered identically at 256 px. `iconutil -c iconset` read ten entries.
- `agent_cli.py` passed 74 commands. `installed_brand.py` found the Open Desktop
  product name, visible 171 px logo and Chromium credits. P1-15 passed in
  3.51 seconds. Its negative control failed at the declared `after_1` step.

NOT VERIFIED on screen. No Finder or Dock windows were driven, no app
was installed into `/Applications`, and no default browser change was made.

## Previous package of 2026-12-15

| Item | Value |
| --- | --- |
| Source app | M5 `~/Developer/open-desktop/src-sync/out/Open/Chromium.app`, Chromium 160.0.8195.19, framework built 2026-12-15 12:21 |
| WebUI change | `e1f7a5a8` (sunrise onboarding, live Space preview, motion): `panels.css`, `panels.js`, `sidebar.css`, `sidebar/render.js`, `overlays/menu/menu.css`, `overlays/urlbar/urlbar.css` |
| CLI | `074f9fb8` sources, Go 1.27.5, SHA-256 `84b83321…7b36a3` (a rebuild from the commit gave the same bytes) |
| DMG | `~/Developer/open-desktop/dmg-mac/out4/Open-Desktop-0.1.0-chromium-160.0.8195.19-macos-arm64.dmg`, UDZO, 241,419,367 bytes |
| DMG SHA-256 | `7c69b9a73c217e741280f1749c425b385d8fbe3346f8481b7e9472a56c704316` |
| Signature | Ad-hoc (`flags=0x202(adhoc,kill)`); `spctl` rejects it; not notarized |

Results on the M5, installed copy:

- `agent_cli.py`: PASS, 74 commands, cold open 412 ms.
- `runner.py --suite p1 --scenario P1-15 --with-negative`: PASS; the negative
  control fails at its declared step `after_1`.
- Window captures from P1-15 show the sunrise splash and the live Space
  preview.

## Known gaps

- **Browser code is older than the packaged WebUI and CLI.** The browser is
  the 12:21 build. It does not have browser-side changes made after it, for
  example the patch 0067 change in `8182a993`, the Windows session and automation
  changes in `17ef4d48`, `d31f06de` (pinned reset with `duplicate`), and the
  `--open-agent` switch in `welcome_import.cc`. Without that switch, the
  browser does not turn off local import discovery for CLI sessions. The CLI
  still passes `--no-first-run`. Whether import discovery runs in a CLI
  session of this build is not verified. A full rebuild needs a source tree
  at one commit and an out directory that is not shared.
- **Internal names remain.** The executable is `Chromium` as required by
  the CLI. Helpers and the framework retain their compiled paths. Compiled
  strings can still contain "Chromium".
- **Keychain.** Patch 0073 names the item "Open Desktop Safe Storage", account
  "Open Desktop". `package.sh` refuses an app without that name or with
  Chromium's name. The packages of 2026-12-19 and
  2026-12-15 still use "Chromium Safe Storage", so a profile that they
  encrypted cannot be read by a newer build: its saved passwords and cookies
  are lost. The CLI uses `--use-mock-keychain` and does not touch the
  Keychain.
- **Crash database outside the profile.** Chromium opens its Crashpad
  database in `~/Library/Application Support/Open Desktop/Crashpad` before
  it reads `--user-data-dir`. The verification commands redirect it to the temporary home.
- The DMG is not signed in ad-hoc mode and is not notarized. A downloaded
  copy is quarantined, and Gatekeeper blocks it.
