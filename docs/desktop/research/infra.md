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

**INTERRUPTED — second host restart.** The fifth log ended at action `12626/37163` after 5409.419 s and the wrapper recorded no exit status. The Windows System log recorded User32 event 1074 at 14:33:40 (`Other (Unplanned)`, `0x0`, `restart`) and Kernel-General event 12 at 14:34:35. The same log confirmed a Windows restart before the first WSL interruption. The WSL kernel journal listed no out-of-memory kill for the fifth run. The staged source manifest passed again. I resumed at 14:36:51 with PID and SID `25447`, the same output directory and seven Ninja jobs.

**FAILED — corrupt build outputs after the restarts.** The sixth run exited 1 in 20.34 s. Ninja reported `premature end of file; recovering`. The `mksnapshot` link stopped with `mold: fatal: obj/v8/v8_base_without_compiler/builtins-trace.o: unknown file type`. That object was 0 bytes. I found 124 empty object files and archives by checking their headers. I moved them and other Ninja outputs written near either restart to `chromium/open-linux-reboot-outputs/` (314 files total, listed in `manifest.txt`). I restarted the same build at 14:42:01 with PID and SID `98060` so Ninja would regenerate those outputs.

**VERIFIED — `mksnapshot` link recovered.** `build-open-linux-7.log` recorded `LINK ./mksnapshot` at action `6437/24805` after 2971.054 s. `file out/Open/mksnapshot` reported an x86-64 ELF executable, and Ninja completed `generate_v8_context_snapshot`.

**VERIFIED — P2 WebUI build.** At `13131/24805`, `//open/webui:build_ts` completed using the P2 `compile.py` wrapper, which runs the `tsrs --noEmit` check and then emits JavaScript. Ninja emitted `gen/open/webui/tsc/sidebar.js` and `gen/open/webui/minified/sidebar.js` and completed `lint_css` and `lint_ts`.

```bash
/usr/bin/time -v nice -n 10 third_party/ninja/ninja -C out/Open -j 7 chrome
```

**VERIFIED — Linux x64 `chrome` build.** The seventh run completed `[24805/24805 6831.771s] LINK ./chrome` and exited 0 at 16:43:51 Vancouver time on 2026-12-14. `/usr/bin/time -v` recorded 2 h 1 min 49 s for this run. The first start at 12:13:04 and the finish span 4 h 30 min 47 s, including restarts and recovery. Ninja compiled `tab_data.o`, `sidebar_ui.o`, `surfaces.o`, `server.o` and `commands.o`. The final `Desktop/` input manifest still matched the copy from `8d4586a4`. No Linux source change was needed for this build.

**Final disk use.** `du -sh` measured 123 GiB for `src` including Git history, 8.7 GiB for `out/Open`, and 706 MiB for `out/Open/chrome` (739,441,264 bytes). `df -h` reported 452 GiB used and 505 GiB available. `file out/Open/chrome` identified an x86-64 ELF executable. SHA-256 of `out/Open/chrome` is `2fcf0bd5f553a0a2b9e93f8994e411d8e57f776a795ea780d88e30c51d2b7dce`.

**VERIFIED — launch and sidebar.** From the Chromium `src` directory on serge-pc WSL:

| Check | Command and result |
| --- | --- |
| Version | `out/Open/chrome --version` printed `Chromium 160.0.8195.19`. |
| Headless | `out/Open/chrome --headless=new --user-data-dir="$profile" --no-first-run --no-default-browser-check --disable-background-networking --disable-search-engine-choice-screen --dump-dom about:blank` returned `<html><head></head><body></body></html>` and exited 0 in 0.548 s. The profile was temporary. |
| Sidebar over CDP | `bash ../verify-open-linux.sh` ran the P2 startup probe with the Linux binary, `--headless=new` and `--remote-debugging-port=0`. CDP `Target.getTargets` returned `page Tabs chrome://open-sidebar/`. The probe attached to that target and required a selected `Alpha` tab row with positive width and height. The browser exited 0 after `Browser.close`. The full CDP run took 0.539 s. |
| Automation socket and real window | `xvfb-run -a -s '-screen 0 1600x1000x24'` ran `verify-open-linux-socket.py` with the repository's `OpenBackend` and an isolated X11 display. Protocol v1 `hello` reported `Linux`, `x64`, the pinned engine version and SHA. The backend received `app.ready`. `window.list` returned one normal window, `ui.layout` reported a visible 230 × 900 sidebar, and `sidebar.tree` returned the active, loaded local fixture tab. The probe quit via `app.quit` and exited 0 in 1.013 s. |

The build log and exit file are `build-open-linux-7.log` and `build-open-linux-7.exit` in `/home/serge/open-desktop/chromium/` on serge-pc. Launch receipts are under `verify-open-linux.m9NlWB/` in that directory, including `cdp/last-targets.json`, `cdp/exit.json` and `socket/receipt.json`.

**NOT VERIFIED.** A physical display run, overlay input pass-through and Linux keyboard or click automation were outside this build check. This receipt covers the `8d4586a4` M1 sources. Later changes on `desktop/m0-foundation` have no Linux verdict here.

## Windows x64 on serge-pc

**VERIFIED · 2026-12-14 19:44 Vancouver · Open 16cd48f6.** Native Windows over SSH. E: had 456.06 GiB free. The existing `E:\serge\open\env.cmd` selects depot_tools `6cd960f098bf518beda9848c4fc0b75ca5124f82` (514 MiB at bootstrap), the local toolchain and Git LF checkout. The unmanaged `chromium\.gclient` selects only `target_os = ["win"]`.

| Check | Result |
| --- | --- |
| `vswhere.exe -products * -requires Microsoft.VisualStudio.Workload.NativeDesktop Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.ATLMFC` | Visual Studio Community 2026 18.13.12511.8, MSVC 14.52.37025 with `atlmfc\lib\x64\mfc140.lib` |
| `Get-Item` under `C:\Program Files (x86)\Windows Kits\10` | Found `Include\10.0.28000.0\um\Windows.h` and `Lib\10.0.28000.0\um\x64\kernel32.lib`. Both `bin\10.0.28000.0\x64\rc.exe` and `Debuggers\x64\dbghelp.dll` reported 10.0.28000.2270. |
| `git ls-remote --tags https://chromium.googlesource.com/chromium/src.git refs/tags/160.0.8195.19` | Returned the requested commit below at 19:50:52. |

**Initial source fetch failed.** On 2026-12-14 from 19:44:25 to 19:52:42 UTC−07:00 (8 min 17 s), hidden PID 35108 ran the following from `E:\serge\open\chromium`. Git exited 128 and gclient exited 1. No job remains.

```powershell
Set-Location E:\serge\open\chromium
$p = Start-Process cmd.exe -WindowStyle Hidden -PassThru -ArgumentList '/d /c call E:\serge\open\env.cmd && call gclient sync --no-history --nohooks --revision src@5a8465c2f0d8a642643ed08b19b7070c354b5cad > E:\serge\open\sync-16cd48f6.log 2>&1'
$p.WaitForExit()
$p.ExitCode
```

`E:\serge\open\sync-16cd48f6.log` (4,379 bytes) records four failures in `E:\serge\open\chromium\src` at elapsed 02:01, 04:04, 06:08 and 08:11. Each depth-one fetch reported `curl 56 schannel: server closed abruptly (missing close_notify)` and `fatal: expected 'packfile'`. gclient moved its first empty checkout to `chromium\_bad_scm\srcq8hmko6u`. No source pack arrived. **INCONCLUSIVE** on cause. No Bitdefender block or quarantine path appeared in the log. No security settings changed.

**VERIFIED · local staging check only.** On the Linux VM, `patch -p1 -F0 -t -N` applied 0001–0027 followed by 0060–0062 to the 81 affected upstream files at the pin, including the Windows changes. The staging script includes all three later patches. 0060 adds the page surface, window drag and frame activity sources to GN. 0062 supplies the header used by frame activity. All five standalone WebUI projects passed `tsrs --noEmit -p` and `tsrs -p` in a temporary copy.

**PAUSED by user · 2026-12-14 23:47:42 Vancouver · f03943aa.** The merge of 3882fc57 was clean. Resolved patch context overlaps with 0028, 0040 and 0050 in the earlier Windows patches. No renumbering.

- VERIFIED. The WSL share returned error 67. Streamed regular files from Ubuntu `/home/serge/open-desktop/chromium/src` read-only through tar to E: in 42 min 11 s. `robocopy seed-16cd chromium\src /MIR /MT:8 /XD out` took 11 min 43 s. The mirror log reported 1,163,572 files, 110.401 GiB, zero failures and zero mismatches. Removed the temporary duplicate. Restored the Windows copy to the pin and moved untracked extras aside.
- VERIFIED. From `E:\serge\open\chromium`, `gclient sync --no-history --nohooks` exited 0 in 5 min 9 s. Set Git's OpenSSL backend in the job environment only. Moved the Linux cache at `src\third_party\depot_tools\.cipd_bin` aside. Windows `cipd_bin_setup.bat` and `gclient runhooks` then passed in 53 s. No confirmed Bitdefender or certificate block.
- VERIFIED. Git Bash ran `Desktop/tools/apply-p2.sh /e/serge/open/chromium/src` in 7 s, 35 patches without fuzz. Moved the Linux `third_party/cpython3/host/bin/python3` aside so GN selected python3.exe. With the Linux x64 args above, GN generated 37,903 targets in 77.932 s.
- INTERRUPTED. First build stopped after 1 h 8 min 38 s at 8034/59354. The out exclusion omitted fast-glob/out. Restored nested out directories from the DEPS SHA-256 verified node_modules archive. The second build ran 22:28:28–23:47:42 and reached 4451/51321 before the requested stop. Logs are `build-win-1.log` and `build-win-2.log` under `E:\serge\open`.

**Windows x64 build verified on 2026-12-15, Vancouver time.** The build used Chromium 160.0.8195.19 and the local MSVC and SDK above. From `E:\serge\open`, run the commands below in a hidden process and redirect each log to a separate file.

- The resumed build ran from 00:21:15 to 19:48:14 and stopped at 46539/46877. Chromium rejected inline definitions on the Windows pipe watcher. After moving them out of line, the remaining 339 actions passed in 6 min 8 s. The first successful link finished at 19:54:57. See `build-win-3.log` and `build-win-4.log`.
- Merged foundation `069d1670`. In `automation/commands.cc` the shared layout and Aura capture replaced the local platform guards. Patch 0028 now removes the matching Windows guards from 0024. The incremental build took 9 min 34 s including GN regeneration (`build-win-5.log`).
- The first launch hit Chromium's Windows Ctrl+Alt accelerator check. Open handles Save Page in Aura. Removing the duplicate Windows registration took a 26 s rebuild. The live session reader now uses a duplicate of the exclusive Windows file handle and restores the writer position. That rebuild took 27 s. See `build-win-6.log` and `build-win-7.log`.
- For `e33b575e`, Git Bash applied all 37 patches with `-F0` to a fresh extract of the affected upstream files. All 245 staged files matched the build tree. The x64 output contains `chrome.exe` (4,018,176 bytes), `chrome.dll` (482,577,920 bytes) and `chrome_renderer.dll` (362,417,664 bytes). C: had 486,754,222,080 bytes free after the build, below 500,000,000,000.
- Windows Python 3.11.9 uses two named pipe connections for commands and events. The headless 2x window needs an outer size of 1456 × 908 DIP for a 1440 × 900 client area. The SSH session logs DirectComposition access errors. These did not prevent headless window capture.

```bat
call env.cmd
set "PATH=E:\serge\open\toolchains\tsrs-7.1.0-beta.tsrs5\node_modules\@tsrs\win32-x64;%PATH%"
cd /d E:\serge\open\chromium\src
third_party\ninja\ninja.exe -C out/Open -j 8 chrome
cd /d E:\serge\open
python -X utf8 Desktop\tests\e2e\runner.py --backend open --open-binary E:\serge\open\chromium\src\out\Open\chrome.exe --scenario all --open-headless --with-negative --out-dir .re\p0-win-5
python -X utf8 Desktop\tests\e2e\review_flows.py --open-binary E:\serge\open\chromium\src\out\Open\chrome.exe --out-dir .re\review-win-1
python -X utf8 Desktop\tests\e2e\review_flows.py --open-binary E:\serge\open\chromium\src\out\Open\chrome.exe --out-dir .re\review-win-2 store_cancel
```

**Windows headless results on `e33b575e`.** Use UTF-8 for redirected Python output. The default Windows encoding failed on the P0-14 negative control's folder emoji.

| Run on 2026-12-15 | Result | Evidence under `E:\serge\open` |
| --- | --- | --- |
| 20:16:36–20:20:04 | P0-01 through P0-26 passed. All 26 negative controls failed at the expected step. No Open checks skipped. | `.re\p0-win-5\results.json` and `results.md` |
| 20:20:11–20:21:10 | All 18 default review flows passed. | `review-win-1.log` |
| 20:21:12–20:21:16 | The networked `store_cancel` flow passed. | `review-win-2.log` |

The merged Aura pre-target handler covers Windows. Headless input, Escape, shortcut overrides and popup flows passed. Physical input, native GPU presentation and desktop integration remain unverified. Fixture connections sometimes reset as browsers closed (WinError 10054). No Bitdefender block or quarantine was reported. At 20:21:22 C: had 485,621,223,424 bytes free.
