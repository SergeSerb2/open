# M5 source checkout

Launch receipt for 2026-12-14 at 00:23:57 Vancouver time. The exact versions and release queries are in [Desktop/VERSIONS](../../../Desktop/VERSIONS).

## VERIFIED at launch

- On `ssh m5`, `uname -m` returned `arm64` and `sw_vers` reported macOS 27.2.1 (26B131). Before checkout, `df -k "$HOME"` reported 139,016,496 KiB available (132.6 GiB). The launcher checked the 80 GiB minimum again before creating the directory.
- The new root is `/Users/serge/Developer/open-desktop`. The launcher used Python `start_new_session=True` with stdin closed and both output streams sent to `sync.log`. At 00:24:48, `ps -p 93387 -o pid,ppid,ni,etime,command` showed `93387 1 10 00:51 /bin/bash sync.sh`.
- Within that root, `git -C depot_tools rev-parse HEAD` returned `6cd960f098bf518beda9848c4fc0b75ca5124f82`. Automatic updates are off. `gclient help sync` listed `--no-history`, `--nohooks` and `--revision`.
- The depth-one clone requested tag `160.0.8195.19`. The shallow boundary matched `5a8465c2f0d8a642643ed08b19b7070c354b5cad`. At 00:24:48 Git had received 89,735 of 527,851 objects. This count covers only the main repository.

## NOT VERIFIED at launch

The checkout, dependency sync and hooks are still in progress or pending. The launch estimate is 1–3 hours, with low confidence until dependency downloads start. The installed queue script was absent. This job has no build step.

The job checks the source commit before and after `gclient sync --no-history --nohooks --revision src@5a8465c2f0d8a642643ed08b19b7070c354b5cad`. The local `.gclient` sets `target_os = ["mac"]`. The last step is `gclient runhooks`. Check the last log line for `exit=0` before using the tree. The launch script creates new directories and files and is for initial setup only.

```sh
ssh m5 'cd ~/Developer/open-desktop && tail -c 2000 sync.log | tr "\r" "\n" | tail -12'
```

## Checkout result and first build (lead, 00:40–00:45)

- **VERIFIED:** `sync.log` ends with `exit=0 Mon Dec 14 07:30:04 UTC 2026` (00:30 Vancouver time). `git -C src rev-parse HEAD` = `5a8465c2f0d8a642643ed08b19b7070c354b5cad`; `chrome/VERSION` = 160.0.8195.19. `src` is 34 GB, and 94 GiB is free.
- **Build queue reinstalled.** `~/Library/Caches/OpenRE/scripts/` was missing on the M5. The lead installed `tools/machine/heavy.sh` and `queue.sh` from `main` and set `heavy-slots` to 3. `queue.sh` answers.
- **Toolchain:** Xcode 27.2 (27B52), macOS SDK 27.2.
- **Stock build:** `out/Stock` with `is_debug=false is_component_build=false symbol_level=0 blink_symbol_level=0 v8_symbol_level=0 target_cpu="arm64" use_remoteexec=false use_siso=true chrome_pgo_phase=0`. The script is `build-stock.sh` and runs `nice -n 10 siso ninja -offline -C out/Stock -local_jobs 12 chrome`. A watchdog pauses compilers when free memory falls under 6 GB and resumes them at 10 GB. It is launched detached as `OPEN_HEAVY_EXCLUSIVE=1 heavy.sh ./build-stock.sh`, with its log in `build-stock.log`. Siso needs `-offline`, or it stops with `need to run siso login`. 82,768 steps.
