# Open Desktop for Mac arm64

**Safety stop on December 21, 2026. The full build is unverified.**
Do not resume the full build until the process cap is proven for nested
workers. The first proof passed four byte comparisons, but did not exercise
GRIT. The full build stopped after 15,082 steps when the watchdog counted
17 Python processes. The exclusive slot and all 12 sandboxes were released.

Siso logged one unfinished action in the action pool at the stop,
`//ui/strings:ax_strings__strings_grit`. At the pin,
`tools/grit/grit/tool/build.py` can fork 16 children from one process.
`tools/grit/grit/node/misc.py` also has a separate process pool.
Both check `GRIT_DISABLE_MULTIPROCESSING=1`. The kit now exports that setting,
invalidates the old proof and includes this generator in the small target.
This adjustment has not been tested on the M5. The watchdog detects a breach
after processes start. It cannot enforce the limit by itself.

The stopped build recorded 12,454 remote C, C++, Objective-C and Objective-C++
actions with zero local fallbacks. Chromium's Mac rules also ran 257 assembly
actions and 125 target Rust library actions locally. The all-remote compiler
requirement remains open.

Run from the repository root on the Linux coordinator with Python 3.11+, `ssh m5` and
`boat` signed in. The M5 needs the existing unmanaged Mac `.gclient`,
the pinned `depot_tools` under `~/Developer/open-desktop`, Xcode with
SDK 27.2, Homebrew Python and zstd, and the installed OpenRE queue scripts.
Reserve `~/Developer/open-desktop/src` and its `out/Open` for this build.
The script owns the patched paths and the complete `src/open` overlay.

## Start

```sh
mkdir -p .re/mac
rev=$(git rev-parse HEAD)
log=.re/mac/build-$rev-$(date +%s).log
boat billing | python3 -c 'import sys,json;print(json.load(sys.stdin)["limits"]["creditUsedSeconds"])' > .re/mac/budget-start
setsid python3 -Bu Desktop/tools/remote/build-mac.py "$rev" \
  --budget-start "$(cat .re/mac/budget-start)" --cache .re/mac/wave \
  --bootstrap --stage proof >"$log" 2>&1 </dev/null &
echo "$! $log"
tail -f "$log"
```

Run `--bootstrap` once. This starts a fresh Linux sandbox with no inherited
environment. It checks out the pinned Chromium tag at depth one. On Linux,
`gclient sync -j2 --no-history --nohooks --noprehooks` selects only macOS and
arm64. The Mac host overrides select the right DEPS conditions. The CIPD
wrapper expands package names for the checkout only. The script checks
the architecture of GN, Ninja, Siso and Clang before export.

The sandbox compresses the shallow root Git pack and writes the remaining
tree and dependencies in 128 MiB parts. It also builds NativeLink v1.8.3
with a 4 MiB batch limit and collects source files for the scheduler cache.
The coordinator keeps this private snapshot in `.re/mac/wave`, checks its
hashes and deletes the sandbox. The M5 downloads verified parts over a
loopback SSH tunnel, extracts them into a staging directory, checks the
shallow boundary and commit, and runs Mac hooks with one job. It never
clones Chromium. Omit `--bootstrap` on subsequent runs. Keep the original
budget file for all retries. Use a new cache directory for a new pin.

Use `--stage prepare` to stop after GN generation. Without `--bootstrap`,
this stage uses no workers.
Use `--stage proof` to force a new object comparison and GRIT run. The default command
prepares, checks for a proof receipt, runs the proof if needed and requests
`chrome`. The expected last line on success is
`/Users/serge/Developer/open-desktop/src/out/Open/Chromium.app`.

The coordinator archives the requested commit's Desktop inputs and stages
the calling kit separately. The sync checks both pins in
[VERSIONS](../../Desktop/VERSIONS), requires a shallow checkout and limits
Mac Git to two pack threads, a 16 MiB window and delta cache, and a 64 MiB
mapped pack limit. Preparation reconstructs patch inputs from Git, runs
[apply-p2.sh](../../Desktop/tools/apply-p2.sh) with zero fuzz, and copies
changed files by checksum. It also installs the pinned Darwin arm64 tsrs
inside the build directory.

[args.gn](../../Desktop/tools/remote/args.gn) requests a non-official,
non-component arm64 release with proprietary codecs, no symbols, PGO or
ThinLTO, and one link at a time. Plan for about 34 GB for the checkout
([previous measurement](research/mac-host.md)) plus an estimated 25–35 GiB
for output and temporary files.

## Checks before a full build

- Each heavy M5 stage starts in its own session under exclusive `heavy.sh`,
  `taskpolicy -b` and `nice -n 10`. Start requires pressure below 2 and
  at least 45 GiB free. Load1 must be below 8 for the local compiler
  comparison and below 12 for sync and remote work. Pressure at least 2
  or load1 above 20 pauses the session. After ten minutes on hold the
  watchdog releases its exclusive ticket. It reacquires the ticket and
  rechecks conditions before resuming. It stops the stage below 25 GiB
  free. It checks kernel session IDs before signaling any process.
- Chromium pins Siso `253ebfc3d644e5234cd410d225fc164a93f9d733`.
  Its [local executor](https://chromium.googlesource.com/build/+/253ebfc3d644e5234cd410d225fc164a93f9d733/siso/build/exec_local.go)
  gives named pools separate limits. The [builder](https://chromium.googlesource.com/build/+/253ebfc3d644e5234cd410d225fc164a93f9d733/siso/build/builder.go)
  caps each pool at `-local_jobs=1`. The script checks for exactly
  three declared pools (action, Apple bundle and link) and rejects local
  rewrapper rules. Each of those pools, the default pool, console and
  dependency scan have one slot. Fast local execution is off.
  The global step limit is 192 and the remote limit is 160.
  The watchdog samples Siso children
  and nested Python counts every half second. Inspect the peak counts in
  the log. Sampling alone can miss short processes.
- The proof requires four new remote object records in Siso metrics, two
  C++ and two Objective-C++ from ANGLE. The worker wave ends before a
  separate ticket replays the four Ninja commands serially on the M5 and
  checks each pair with `cmp`. The coordinator rejects a
  proof without a local action sample. Keep the proof log and object hashes.
- The scheduler and worker use large machines, each billed at twice the
  default rate. Proof uses one worker. The full wave defaults to ten workers
  with eight slots each and a four-hour lifetime. Use `--workers 1` for a
  small incremental build. Before each wave, the coordinator checks the
  cost for its full lifetime against the remaining task and account limits.
  The kit uses `--no-env --no-monitoring --no-snapshots`.
  Check `boat billing` before and after each wave. Keep the cumulative
  charge under 200 included hours. Never enable extra starts or top up.

## Resume

The coordinator prints the M5 directory under `~/Developer/open-desktop/climb`.
Read its `prepare.log`, `proof.log` or `build.log`. A pause is automatic.
Do not launch a second copy while the first is active. Check
`ssh m5 '~/Library/Caches/OpenRE/scripts/queue.sh'`. A final `guard=0`
means that stage exited successfully.

After a coordinator interruption, check the detached stage and the unique
`open-mac=...` label printed in the Linux log. When the wave ends, verify
cleanup with `boat list --label "$label"` and `boat list`. If the coordinator
was killed before cleanup, delete only that run's sandboxes with
`boat delete --yes --label "$label"` and repeat both checks.

When the stage has exited and the wave is gone, run the command again
with a new log name and the same budget start. Omit `--bootstrap` if its
checks finished. Keep `--cache` and `--budget-start` unchanged. Keep the completed checkout and `out/Open` for incremental builds.
The download reuses each part whose checksum still matches. A mismatch on a completed checkout
requires checking the pin before proceeding. Do not reset another tree.

## Incremental timing

Use `--incrementals` on a build to run the launch checks, then measure two
separate builds in a one-worker wave. The script checks that each archived
input matches its copy in Chromium. It touches `Desktop/src/open/sidebar_ui.cc`
and its overlay, rebuilds `chrome`, then repeats with
`Desktop/webui/sidebar/page.ts`. The working tree on Linux stays clean.
Inspect `cpp.log` and `webui.log` for the old and new timestamps, Siso step
counts, and elapsed seconds from `/usr/bin/time -p`. A touch can produce a
no-op if the build system checks file contents. Report that separately.

## Identity and media

Use `--verify` on the build command for the real app checks. The Linux
coordinator needs FFmpeg with libx264 and AAC. After the wave closes,
it generates a two-second local MP4. The M5 runs the app with a disposable
profile, a mock keychain, component updates disabled and muted output.
The check requires a matching socket `hello` and version page, positive
`canPlayType` and `MediaSource.isTypeSupported` for H.264
(`avc1.42E01E`), AAC (`mp4a.40.2`) and both together, plus playback to
the end with decoded audio bytes and video frames.

Patch 0072 changes only the two Mac identifiers in Chromium's BRANDING.
At the Chromium pin, `build/util/branding.gni` reads them with `version.py`.
The plist templates under `chrome/app` use the bundle ID with the suffixes
in `content/public/app/mac_helpers.gni`. The app-mode template uses
`chrome/app_shim/BUILD.gn`. At runtime `SetUpBundleOverrides` in
`chrome/app/chrome_main_mac.mm` takes the outer bundle identifier and
`GetBundleIdentifierForShim` appends the app ID and optional profile.
The version header supplies both identifiers to
`ChromeWebAuthenticationDelegate::TouchIdAuthenticatorConfigForProfile`
in `chrome/browser/webauthn/chrome_web_authentication_delegate.cc`.
Checking the resulting group string in the framework does not prove
keychain entitlement or access. The installer validates compiled bundle
IDs and still sets display names.

`enable_widevine=true` and `bundle_widevine_cdm=false` enable host support
only. Keep `checkout_src_internal` off. The Mac module dependency in
Chromium's DEPS requires that internal checkout. No DRM playback is tested.
