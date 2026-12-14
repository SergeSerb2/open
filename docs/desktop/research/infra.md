# Open Desktop build host · 2026-12-14

## Chromium on serge-pc WSL x64

**VERIFIED — running at 00:05 Vancouver time.** The full-history sync started at 00:03 with PID and session ID **523865**. Both output streams go to `/home/serge/open-desktop/chromium/sync.log`. After disconnecting and reconnecting, `ps -p 523865 -o pid,sid,tty,comm` showed `523865 523865 ? python3`. The log showed `git ... clone --no-checkout --progress` without a depth limit. The remote object count rose from 289,102 to 781,946 in 66 seconds. WSL reported 16 CPUs, 23 GiB RAM and 648 GiB free on the Linux volume (`nproc; free -h; df -h ~`).

**INCONCLUSIVE — ETA.** Allow roughly 2–6 hours from launch for source, dependencies and checkout. This assumes 100–150 GiB of transfers at 10–20 MiB/s plus indexing and disk work. These are planning assumptions. The initial count gives no transfer rate. Completion, hooks and builds are **NOT VERIFIED**.

Connect with `ssh serge-pc`, then run `wsl -e bash -lc "cd ~/open-desktop/chromium && exec bash"`. Inspect the existing job in WSL with

```bash
ps -s 523865 -o pid,sid,etime,comm
tail -c 4096 sync.log | tr '\r' '\n' | tail
```

The initial setup used the following commands. Do not start a second sync while this one runs.

```bash
mkdir -p ~/open-desktop/chromium
cd ~/open-desktop
git clone https://chromium.googlesource.com/chromium/tools/depot_tools.git
export PATH="$PWD/depot_tools:$PATH"
cd chromium
cat >.gclient <<'CONFIG'
solutions = [{
  "name": "src",
  "url": "https://chromium.googlesource.com/chromium/src.git",
  "managed": False,
  "custom_deps": {},
  "custom_vars": {},
}]
target_os = ["linux", "win"]
CONFIG
setsid gclient sync --nohooks </dev/null >sync.log 2>&1 &
echo $!
```

The initial clone follows upstream HEAD. No pin was selected. After sync completes and the lead chooses an exact tag in 156.0.8078.x or 159.0.8154.x, use the unmanaged solution to keep that checkout in place.

```bash
export PATH="$HOME/open-desktop/depot_tools:$PATH"
cd ~/open-desktop/chromium
git -C src fetch origin tag "${TAG:?set the approved exact tag}"
git -C src checkout --detach "refs/tags/$TAG"
setsid gclient sync --nohooks </dev/null >"sync-$TAG.log" 2>&1 &
echo $!
```

## Windows x64 prerequisites

**VERIFIED — installed under `/mnt/c/Program Files (x86)`.** The Installer's `vswhere.exe -products '*' -version '[17.0,18.0)' -property installationVersion` returned `17.14.37516.0`. WSL file checks found the following paths relative to that directory.

| Component | Path and evidence |
| --- | --- |
| Visual Studio 2022 Build Tools | `Microsoft Visual Studio/2022/BuildTools` |
| MSVC 14.44.35207 | `Microsoft Visual Studio/2022/BuildTools/VC/Tools/MSVC/14.44.35207` contains `bin/Hostx64/x64/cl.exe` and `lib/x64/libcmt.lib` |
| Windows 11 SDKs 10.0.22621.0 and 10.0.26100.0 | `Windows Kits/10` contains `Include/<version>/um/Windows.h`, `Lib/<version>/um/x64/kernel32.lib` and `bin/<version>/x64/rc.exe` for both |

**NOT VERIFIED — Windows cross-build.** The standard `Windows Kits/10/Debuggers/x64` directory was absent. Check the chosen tag's SDK and debugger requirements. Prepare a packaged MSVC/SDK sysroot for Linux and configure Chromium's toolchain lookup before running hooks. The mounted Windows files alone do not establish that WSL can cross-build. No Windows changes were made.

## Boat compile farm

**VERIFIED — dry run only.** From the Linux VM, the following commands produced nine `boat new` plans and six `boat forward` plans. The script writes local state even in dry-run mode, so both calls shared a disposable directory. No sandbox was created.

```bash
(
  set -e
  farm=/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/scripts/boat-farm.sh
  export XDG_STATE_HOME="$(mktemp -d)"
  trap 'rm -rf "$XDG_STATE_HOME"' EXIT
  bash "$farm" up --dry-run 2>&1 | grep -c '^\[dry-run\] boat new'
  bash "$farm" tunnel --dry-run 2>&1 | grep -c '^\[dry-run\] boat forward'
)
```

**18 plan hours per wall-clock hour** at the requested 2× large rate. One large scheduler plus eight large workers provide 64 compile slots. The default 21,600-second lifetime costs up to 108 plan hours if all nine run for six hours. With N large workers the rate is 2 × (N + 1). All nine plans include `--no-env --no-monitoring --no-snapshots`. Check included hours before launch, keep extra starts off, never top up and run `down` after each wave.

**NOT VERIFIED — live execution.** The following work remains before a full compile.

1. Finish the pinned sync, install the Linux build dependencies, configure the target sysroots and run `gclient runhooks`. Verify the compiler revision against [setup-node.sh](../../../Engine/fork/remote/setup-node.sh), which pins Linux clang `llvmorg-24-init-7747-g62397f8b-53`. The farm removes the Mac input mounts. Supply the target headers and libraries as action inputs.
2. Adapt the Siso invocation in the sibling `Unified/scripts/unified-build` for `~/open-desktop/chromium/src`. Its existing checks require Unified hooks and `open_unified/sources.gni`. The [engine launcher](../../../Engine/fork/remote/engine-remote-build) requires macOS. Generate separate Linux and Windows x64 output directories with `use_siso = true` and `use_remoteexec = true`. Keep links local with at most four concurrent links.
3. Run the farm controller and tunnel with the same state directory. If the tunnel runs on the Linux VM, forward its loopback port into WSL over SSH. Siso in WSL needs `127.0.0.1:50051`, instance `default_instance`, `-reapi_insecure` over the private tunnel and `-strict_remote`. The proxy uses ports 50101–50106. Verify worker registration over IPv6 SSH and a real remote compile per target.
4. Before a full wave, seed the scheduler's content-addressable store with source, generated inputs, toolchain, target sysroot and applicable profiles. Follow the [remote build notes](../../../Engine/fork/remote/README.md) and restart NativeLink to index the seed. The farm script does not automate seeding. Its stock NativeLink 1.8.3 download also differs from the documented 4 MiB batch build.

## Linux x64 build (serge-pc)

**VERIFIED — pinned source and dependency sync.** On 2026-12-14 at 12:06:45–12:07:55 Vancouver time, the checkout and sync completed in 70 s with exit 0. The Chromium checkout took 27.240 s and `gclient sync` took 43.417 s. Chromium `HEAD` was `5a8465c2f0d8a642643ed08b19b7070c354b5cad`, `chrome/VERSION` reported `160.0.8195.19`, and depot_tools `HEAD` was `6cd960f098bf518beda9848c4fc0b75ca5124f82`. The pin was already present in the full-history clone. [Desktop/VERSIONS](../../../Desktop/VERSIONS)

From the repository root on the Linux VM:

```bash
tar -cf - Desktop | ssh -o BatchMode=yes serge-pc 'wsl -e tar -xf - -C /home/serge/open-desktop'
```

On serge-pc WSL, `.gclient-open-linux` selected Linux dependencies for this build. The sync ran as PID and session ID `1509010` via `subprocess.Popen` with `start_new_session=True`, stdin closed, and both output streams in `/home/serge/open-desktop/chromium/sync-open-linux.log`.

```bash
base=/home/serge/open-desktop
cd "$base/chromium"
sed 's/^target_os = .*/target_os = ["linux"]/' .gclient > .gclient-open-linux
source "$base/Desktop/VERSIONS"
export PATH="$base/depot_tools:$PATH"
export DEPOT_TOOLS_UPDATE=0 GCLIENT_FILE=.gclient-open-linux GIT_TERMINAL_PROMPT=0
time git -C "$base/depot_tools" checkout --detach "$DEPOT_TOOLS_COMMIT"
time git -C src checkout --detach "$CHROMIUM_COMMIT"
git -C src rev-parse HEAD
awk -F= '{v=v sep $2; sep="."} END{print v}' src/chrome/VERSION
time gclient sync -D --force --no-history --nohooks
```

The native Linux x64 tsrs compiler for the P2 WebUI was staged outside the checkout. `./tsrs --version` reported `7.1.0-beta.tsrs5`.

```bash
mkdir -p "$base/toolchains/tsrs-7.1.0-beta.tsrs5"
cd "$base/toolchains/tsrs-7.1.0-beta.tsrs5"
curl -fLsS 'https://registry.npmjs.org/@tsrs/linux-x64-gnu/-/linux-x64-gnu-7.1.0-beta.tsrs5.tgz' | tar -xz --strip-components=1
./tsrs --version
```

**VERIFIED — host packages.** The lead installed the packages as WSL root with `install-build-deps.sh --no-prompt --no-arm --no-chromeos-fonts --no-nacl`. The quick check below exited 0 and listed no missing packages.

```bash
cd /home/serge/open-desktop/chromium/src
./build/install-build-deps.sh --quick-check --no-arm --no-chromeos-fonts --no-nacl
```

**Disk usage.** After the sync, `du -sh src src/.git ../depot_tools ../toolchains/tsrs-7.1.0-beta.tsrs5` from the Chromium parent directory reported 113 GiB for `src` including Git history, 1.1 GiB for depot_tools and 35 MiB for tsrs. `df -h .` reported 425 GiB used and 532 GiB available on the WSL volume.

**VERIFIED — hooks, P2 patches and GN generation.** `gclient runhooks` exited 0 in 19.849 s. After the hooks, I re-copied the current `Desktop/` worktree with the tar command above. `apply-p2.sh` applied all seven P2 patches in 0.053 s and staged the Open C++ and WebUI files. `gn gen out/Open` exited 0 in 6.938 s and reported `Done. Made 38080 targets from 5202 files in 6489ms`.

```bash
base=/home/serge/open-desktop
cd "$base/chromium"
export PATH="$base/depot_tools:$base/toolchains/tsrs-7.1.0-beta.tsrs5:$PATH"
export DEPOT_TOOLS_UPDATE=0 GCLIENT_FILE=.gclient-open-linux GIT_TERMINAL_PROMPT=0
time gclient runhooks
time "$base/Desktop/tools/apply-p2.sh" "$PWD/src"
cd src
mkdir -p out/Open
cat > out/Open/args.gn <<'ARGS'
is_debug = false
is_component_build = false
symbol_level = 0
blink_symbol_level = 0
v8_symbol_level = 0
target_cpu = "x64"
use_remoteexec = false
use_siso = false
chrome_pgo_phase = 0
is_official_build = false
ARGS
time gn gen out/Open
```

**VERIFIED — local compile started.** The bundled Ninja 1.12.1 ran offline with seven jobs on WSL, which reported 8 logical CPUs, 23 GiB RAM and 531 GiB available before the build. The GN link pool has depth 3. I stopped the first detached run (PID and SID `1574872`) after 5 min 19 s to pick up the updated automation patch and sources in the shared worktree. I reversed the original P2 patches, copied the updated `Desktop/`, re-ran `apply-p2.sh` (0.030 s), and re-ran `gn gen out/Open` (7.344 s). The second detached run (PID and SID `1635224`) resumed in the same `out/Open` directory. Both sessions started with Python `subprocess.Popen(..., start_new_session=True)` and stdin closed. The wrapper records wall time, peak RSS and exit status in `/home/serge/open-desktop/chromium/build-open-linux-{1,2}.{log,exit}`. The staged source manifest is `build-open-linux-2-inputs.sha256` in that directory.

I stopped the second run after 29 min 5 s to take the automation lane's fix for the pinned `ui::mojom::WindowOpenDisposition` API. I repeated the patch refresh and GN generation. All eight current P2 patches applied in 0.038 s, and GN took 6.837 s. The compile resumed with PID and SID `1822000` and the same object directory. The staged source manifest and build log are `build-open-linux-3-inputs.sha256` and `build-open-linux-3.log`.

At the lead's request, I stopped the third run after 5 min 33 s to stage commit `8d4586a4`. I reversed the previous patches and moved the previous `open/` tree aside. I also moved the untracked `third_party/emoji-segmenter/upstream` checkout to `chromium/emoji-segmenter-upstream`. The pin's DEPS places this dependency in `third_party/emoji-segmenter/src`. `git status --porcelain` was empty before I applied all eight patches from the new copy in 0.027 s. GN took 5.529 s. The generated Linux graph compiles `open/automation/commands.cc` and `server.cc`. The existing `is_mac` guards exclude `input_mac.mm` and `surfaces_mac.mm`. The fourth detached run (PID and SID `1862815`) reused `out/Open`. Its source manifest is `build-open-linux-4-inputs.sha256`.

**INTERRUPTED — WSL restarted.** The fourth log ended at action `94/37257` after 146.962 s and the wrapper recorded no exit status. `journalctl -b -1` showed system power-off at 12:57:38 Vancouver time. `uptime -s` showed the next boot at 12:58:17. The previous boot's kernel journal listed no out-of-memory kill. The source manifest passed `sha256sum -c` after the restart. I resumed at 12:58:58 with PID and SID `4559`, the same `out/Open`, and seven Ninja jobs. WSL reported 16 logical CPUs after the restart.

```bash
/usr/bin/time -v nice -n 10 third_party/ninja/ninja -C out/Open -j 7 chrome
```

**NOT VERIFIED — build and launch.** Check the final `chrome` target, `chrome --version`, a headless exit, the sidebar CDP target, the automation socket and the real-window sidebar.
