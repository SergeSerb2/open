# Open Desktop for Mac arm64

The test build enables DCHECKs in a non-official release. Siso sends C, C++,
Objective-C and Objective-C++ actions to Linux. Chromium's Mac rules run
assembly, Rust, local tools and links on the Mac. The M5 watchdog limits
local actions to six. It records the number of Python processes separately.
A single resource generator can have many children, so the kit exports
`GRIT_DISABLE_MULTIPROCESSING=1` and exercises the accessibility strings
generator in the proof.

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
  --bootstrap --stage owned >"$log" 2>&1 </dev/null &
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
Use `--stage owned` to compile the Mac objects for sources under `open/`
and every patched translation unit with a Mac compile edge. The script
reads the default toolchain's Ninja manifests, includes generated Open
objects and the agent and WebUI actions, and skips the transitive link
dependencies of source set aliases. Siso runs with `-k 0` so independent
actions can complete after an error. Inspect `owned/source-map` and
`owned.log` in the run directory for coverage and diagnostics.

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
changed files by checksum. It records patch paths in `climb/patch-paths`.
When switching commits it restores paths dropped from the patch series
and removes files that only the previous series created. It also installs the pinned Darwin arm64 tsrs
inside the build directory. The local agent action uses a private copy of
Go 1.27.5 with one build job.

[args.gn](../../Desktop/tools/remote/args.gn) requests a non-official,
non-component arm64 release with proprietary codecs, no symbols, PGO or
ThinLTO, and one link at a time. Plan for about 34 GB for the checkout
([previous measurement](research/mac-host.md)) plus an estimated 25–35 GiB
for output and temporary files.

### Sharing the M5

Use `--shared-m5` when the machine is also running a memory-intensive job.
Each stage waits for load1 below 16, pressure level 1 and at least 45%
free memory from `memory_pressure -Q`. The disk and pause limits still apply.
A local compiler comparison still needs load1 below 8.

After GN runs, the kit removes pool assignments in the private Ninja
manifests. Siso then uses one local execution slot plus one dependency
scanner. Remote parallelism stays unchanged. A mid-build regeneration
stops the build so GN cannot restore the independent pools. Rerun the
entry script to regenerate the graph and resume. Each shared-library
link checks for 40% free memory and pressure level 1 just before it runs.
Check the `chrome_framework_shared_library` line in `out/Open/open-link.log`.

For repeat checks on the same pin and flags, `--local-reference FILE`
accepts a SHA-256 manifest of the four **local** objects from a successful
comparison. Keep the original order and relative paths. For example,
`awk 'length($1)==64 && $2 ~ /^obj\/third_party\/angle\// {print $1"  "$2}' comparison.log > local.sha256`
extracts the local lines from one comparison. A fresh remote proof can
check those hashes without running the host compiler again. Omit the
option for a new local comparison.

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
- Use `--workers 1` for small incremental builds. This also works when
  the worker cannot reach a separate scheduler over SSH. The scheduler
  and a four-slot worker share one large Linux sandbox. Each has its own
  cache. The worker connects over loopback. The proof and timed rebuilds
  use this setup automatically.
- The full wave defaults to ten workers with eight slots each and a
  separate scheduler. All machines are large and each costs twice the
  default rate. The build wave has a four-hour lifetime.
  Before each wave, the coordinator checks the
  cost for its full lifetime against the remaining task and account limits.
  The kit uses `--no-env --no-monitoring --no-snapshots`.
  Check `boat billing` before and after each wave. Keep the cumulative
  charge under 200 included hours. Never enable extra starts or top up.

## Type-check individual Mac files

Run this on the M5 after GN and the generated headers are ready. Set
`run` to the directory printed by the build. Use a fresh log name for each
invocation. The launcher checks the queue and starts the guarded job in a
separate session.

```bash
cd ~/Developer/open-desktop
run='climb/<build-directory>'
py=/opt/homebrew/bin/python3
"$py" "$run/kit/start.py" "$run/check-$(date +%s).log" \
  "$py" -Bu "$run/kit/check-mac.py" --jobs 2 \
  obj/chrome/browser/core/little_downloads.o obj/open/ui/sidebar_ui.o
```

Use object paths relative to `src/out/Open`. The checker reads the exact
commands with `ninja -t commands -s`, removes dependency and object output
arguments and runs Clang with `-fsyntax-only`. It requires the
`find-bad-constructs` and `raw-ptr-plugin` plugins and the raw pointer field
check. The container check runs inside Chromium's plugin. To check a
candidate without changing the checkout, pass `--overlay FILE` with a Clang
VFS overlay mapping absolute source paths to the candidate files. Read
the per-file results and require a final `guard=0` in the log.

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

## Check tab closure and state

Use `--flows` for the initial M5 checks. The first launch creates a normal
tab and three pins. It sets `pinned.close_behavior=close` in the temporary
profile because the default resets and unloads a pin. It closes the normal
tab and the middle pin, quits, then
checks the two remaining pins after a restart. The next two tickets run
`state_store_flows.py` and `archive_flows.py`. Each suite has a separate
screen lock and disposable profiles. Agent actions stay off. Inspect
`pins.log`, `state_store_flows.log` and `archive_flows.log`. A failed flow
sets the final exit status while allowing the other checks to run.

## Copy to the M1

After the focused compile is clean, use the same revision and budget
start with `--stage build --flows --m1 --incrementals`. Omit `--bootstrap`.
For example, run the following from the same repository root after
the focused wave stops and its sandbox list is empty.

```sh
rev=$(git rev-parse HEAD)
log=.re/mac/full-$rev-$(date +%s).log
setsid python3 -Bu Desktop/tools/remote/build-mac.py "$rev" \
  --budget-start "$(cat .re/mac/budget-start)" --cache .re/mac/wave \
  --workers 11 --flows --m1 --incrementals >"$log" 2>&1 </dev/null &
echo "$! $log"
```

The script checks the M5 app, archives the bundle and its verification
inputs under the M5 watchdog, and transfers them through the coordinator.
It checks the archive digest before extracting on `m1-dev`. The copy
lives under `~/Developer/open-desktop-builds/<run>/src/out/Open/Chromium.app`.
The M1 uses its screen lock and a fresh profile for the same launch checks.
No app is installed in `/Applications`.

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

## Reference run on 21 December 2026

The M5 built Open commit `357db94a641984c3deea528ee0d5c65177d0235e`
on integration `8e371680`. The shallow Chromium commit was
`5a8465c2f0d8a642643ed08b19b7070c354b5cad`. The patch check
`python3 Desktop/tools/chromium-watch.py --tag 160.0.8195.19` reported
84 clean patches. The focused build selected 211 objects and 27 generator
and resource targets. Of 145 patched sources, two Windows sources and the
disabled CDM host verification source had no Mac compile edge.

| Stage | Time | Result |
| --- | ---: | --- |
| M5 checkout import, hooks and initial GN | 618.5 s | Used the previously prepared Boat export |
| Final proof under the watchdog | 115.6 s | Four fresh remote compiles, one local GRIT action |
| Serial local replay | 5.7 s | All four objects matched byte for byte |
| Siso `chrome` after the focused build | 51 min 16.05 s | 36,374 steps, 34,174 remote, zero fallback |
| C++ touch | 232.71 s | Six steps, including a remote compile and local framework link |
| WebUI touch | 51.45 s | Eleven steps, including TypeScript, lint, GRIT and resource repack |

These are warm build times. Earlier attempts and focused compiles populated
the output directory. The full build used 11 workers, one scheduler and
one M5 link slot. Its watchdog recorded 3 simultaneous local actions, 11
processes in the session and a peak load1 of 15.48. The final M5 check
reported 326 GiB free. The output directory used 8.54 GiB. All waves
together used 53.87 billed hours including setup and retries. Every sandbox
was deleted. Blink generated up to
20 Python processes under one action during a focused build. The watchdog
paused and resumed that session.

Both machines returned the pinned engine in the socket handshake and on
the version page. Both decoded 48 frames and 17,723 audio bytes from the
two-second clip. The rebuilt M5 app passed the same checks again.
Closing a normal tab and a pin with the close preference
set kept both closed after a restart and preserved the other two pins.

The wider product checks failed. Sidebar state passed 29 of 43 flows and
Archive passed 29 of 40. In particular, `last_tab` and `split_windows`
raised SIGSEGV in `OpenTabData::Id` from `PaneMotion::Capture` during
tab detach. `clear_data` hit a WebUI JavaScript permission assertion.
Use disposable profiles for this revision.
