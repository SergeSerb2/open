# Open Desktop lane rules

These rules apply to every child agent on Open Desktop. For Open Desktop work they replace the Arc-parity, macOS-only and child-model lines in `CLAUDE.md`. All other `CLAUDE.md` hard rules still apply.

## Read first

`docs/desktop/GOAL.md`, `docs/desktop/GLOSSARY.md`, `docs/desktop/ARCHITECTURE.md`, `docs/desktop/DECISIONS.md`, then your brief.

## Scope

- Touch only the paths your brief names. Never touch `App/`, `Packages/`, `Engine/`, `SyncServer/` or the native Mac app unless the brief says so.
- No defensive fallbacks, no silent "best effort" paths, no feature flags the brief did not ask for. Fail loudly.
- If the brief is wrong or blocked, stop and report. Do not widen the scope.

## Verification

- No unit tests. Verify on the real built app or the real command.
- Report each claim as VERIFIED (with the command and output), NOT VERIFIED, or INCONCLUSIVE.
- A check that passes with zero items checked is a failure of the check.
- TypeScript: `tsrs --noEmit -p <tsconfig>`, then the project build.

## Zen source reuse

Zen is MPL-2.0, and reuse is allowed (`DECISIONS.md` row 8). You may copy or adapt Zen's CSS, JS and other source files. Each copied or adapted file keeps its MPL-2.0 license header, stays under MPL-2.0, and names its Zen source path and Zen commit at the top. Never copy Zen's name, logos or brand assets; user-visible text never says "Zen" (except "Import from Zen"). Zen's source clone: `/home/serge/.cache/open-desktop/zen-src`.

## Machines and compute

| Resource | Use | Rules |
| --- | --- | --- |
| **OFF LIMITS in the current phase.** serge-pc WSL (`ssh serge-pc`, then `wsl -e bash -lc '...'`; 16 cores, 23 GB RAM) | Linux x64 builds and e2e, Windows x64 cross builds | Check free space on Windows C: as well as in Ubuntu. Start long jobs detached (`setsid`). Keep link jobs ≤ 4 (RAM). |
| boat.dev (`boat` CLI on the Linux VM) | Remote compile farm (`Engine/fork/remote/`, Unified `boat-farm.sh`) | Stay inside the $20 plan's included hours. Never turn on extra-starts or top up the wallet. Run `down` after each compile wave. `--no-env` on every build sandbox. |
| M5 (`ssh m5`; the user's laptop) | macOS arm64 builds and Mac e2e | Every compile through `~/Library/Caches/OpenRE/scripts/heavy.sh`; a full Chromium build only as `OPEN_HEAVY_EXCLUSIVE=1 heavy.sh`, nice 10. Test windows may open on screen (`DECISIONS.md` row 20). Never use the system mouse or keyboard. |
| Linux VM (this machine, arm64, 18 cores, 31 GB) | Docs, scripts, Zen captures under Xvfb, WebUI builds | No Chromium build here. |
| Google Colab | Not used | Ephemeral disk and few CPUs do not fit Chromium builds. |

Ubuntu stores its virtual disk on C:. Keep one Linux Chromium checkout and build output. Do not make full Chromium copies per lane. Prepare changes in the lane's own Git worktree. Coordinate with the lead to serialize staging, compilation, tests and restoration under `/home/serge/open-desktop/build.lock`. Save receipts outside the build tree. Remove disposable build files when the run ends.

Never put secrets or tokens in briefs, commits or logs.

## Git

- Work on your own branch from `desktop/m0-foundation` (or the branch your brief names). Commit with a clear message. Push your branch. Do not open a PR unless your brief says so.
- Never force-push a shared branch. Never use bare `git stash`.

## Report format

End with: what changed (paths), verdicts with evidence, what is still open, branch and head SHA.
