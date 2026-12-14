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
