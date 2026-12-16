# Open Desktop macOS DMG

This page tells how to package an existing Open Desktop macOS arm64 build
as `Open Desktop.app` in a DMG. The scripts are in
`Desktop/tools/installers/mac/`. They run on the Mac. They only read the
source app and the Chromium out directory.

## What the package contains

| Part | Source |
| --- | --- |
| Browser | An existing `out/<dir>/Chromium.app` (APFS clone, then changed) |
| WebUI | The build's own WebUI sources plus one Desktop/webui change, merged three ways |
| `Contents/MacOS/open-agent` | The Go CLI from `Desktop/src/open/agent/build.py mac arm64 Chromium` |
| Identity | Bundle ID `io.github.sergeserb2.opendesktop`, name `Open Desktop` |
| Profile | `~/Library/Application Support/Open Desktop` (`CrProductDirName`) |

The identity keeps Open Desktop apart from native Open
(`io.github.sergeserb2.open`, `~/Library/Application Support/Open`) and from
Chromium (`org.chromium.Chromium`, `~/Library/Application Support/Chromium`).
Nested bundle IDs take the new prefix the same way a build with this ID would
make them (`.framework`, `.helper`, `.helper.renderer`,
`.framework.AlertNotificationService`). The permission texts in every
`InfoPlist.strings` say "Open Desktop".

## Steps

1. Export the WebUI change from a Git checkout. Use the commits that came
   after the build:

   ```sh
   git archive <commit>^ Desktop/webui | tar xf - -C before
   git archive <commit> Desktop/webui | tar xf - -C after
   ```

2. Stage the WebUI resources on the Mac:

   ```sh
   python3 Desktop/tools/installers/mac/stage-webui.py \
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

3. Package, sign, make the DMG and check the result:

   ```sh
   ~/Library/Caches/OpenRE/scripts/heavy.sh bash \
     Desktop/tools/installers/mac/package.sh \
     --app <src>/out/Open/Chromium.app --out-dir <src>/out/Open \
     --agent open-agent --webui webui/resources --dest <new dir> \
     [--identity "<Developer ID Application identity>"]
   ```

   `repack-pak.py` finds each resource by `resource_path` in the build's
   `resources.grd` and by ID in `open_desktop_resources.h`. It replaces an
   entry only when the entry holds exactly the build's input for that path.
   It keeps zstd compression. It stops if the V8 WebUI code cache has the ID.

4. Run the real CLI flow against the installed copy:

   ```sh
   python3 Desktop/tests/e2e/agent_cli.py \
     "<new dir>/installed/Open Desktop.app/Contents/MacOS/open-agent"
   ```

## Signing

The script signs from the inside out. It uses Chromium's parts list
(`chrome/installer/mac/signing/parts.py`) and Chromium's entitlements
(`chrome/app/app-entitlements.plist`, `helper-renderer-entitlements.plist`,
`helper-gpu-entitlements.plist`) from the build's tree. `open-agent` gets the
identifier `io.github.sergeserb2.opendesktop.open-agent` and no entitlements.
Ad-hoc signing runs offline. Developer ID signing requests a secure timestamp from Apple for each signature. The script does not submit the DMG for notarization.

| Mode | Options | DMG |
| --- | --- | --- |
| `--identity "<Developer ID …>"` | Chromium's: `restrict,library,kill,runtime`; renderer and GPU `restrict,kill,runtime` | Signed |
| `--identity -` (default, ad-hoc) | `kill` only; entitlements stay | Not signed |

Ad-hoc signatures have no Team ID. The hardened runtime always applies
library validation, and that refuses the app's own framework ("different
Team IDs"). A restricted process without library validation cannot load
`@executable_path` libraries. So an ad-hoc build runs without the hardened
runtime. Notarization needs a Developer ID signature with a secure timestamp.

The Developer ID key in the M5 login Keychain is not usable over SSH:
`codesign` returns `errSecInternalComponent`, and `security` reports "User
interaction is not allowed". Run `package.sh` with `--identity` from a shell
in the user's GUI session to sign with it.

The checks run on the staged app, on the mounted DMG and on the installed
copy: `codesign --verify --deep --strict` on the bundle, `codesign --verify
--strict` on every Mach-O file, the exact entitlements of six parts against
Chromium's files, the hardened-runtime state for the mode, the
`/Applications` link in the DMG and a hash of every file in the installed copy
against the staged app.

## Build of 2026-12-15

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
- **Chromium names stay inside the bundle.** The executable is `Chromium`,
  the helpers are `Chromium Helper …`, the icon is Chromium's, and strings
  compiled into the browser say "Chromium". The Keychain service name
  "Chromium Safe Storage" is compiled in. A normal launch probably asks for
  access to the stock Chromium item when that item exists (not verified: no
  GUI launch was made). The CLI uses
  `--use-mock-keychain` and does not touch the Keychain.
- **Crash database outside the profile.** Chromium opens its Crashpad
  database in `~/Library/Application Support/Open Desktop/Crashpad` before
  it reads `--user-data-dir`. CLI runs also create this folder.
- The DMG is not signed in ad-hoc mode and is not notarized. A downloaded
  copy is quarantined, and Gatekeeper blocks it.
