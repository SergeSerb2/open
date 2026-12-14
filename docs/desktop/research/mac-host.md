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
