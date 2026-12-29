# Open: rules for agents

## Open Desktop (user decision, 2026-12-13)

Work under `Desktop/` and `docs/desktop/` is **Open Desktop**: a Chromium-based browser for macOS, Windows and Linux that matches **Zen 1.26b** one to one. For that work, `docs/desktop/GOAL.md`, `docs/desktop/GLOSSARY.md`, `docs/desktop/LANES.md` and `docs/desktop/DECISIONS.md` override this file's Arc-parity, macOS-only, Swift/AppKit, engine-path, and native child-model lines. **Hard rules 1–3, 5, 6 (no unit tests), child non-interruption (`ask_user_question` ban in rule 8), and 12 (Namespace ban) ALWAYS apply to both Open Desktop and native Open**, and rule 1 also covers Zen's brand. The rest of this file describes **native Open**, the macOS app that stays as the quality floor.

Open is a macOS browser that replicates Arc (The Browser Company) as close to 1:1 as possible in design, sidebar features, and hotkeys. Arc is being sunset. Open has no Arc account or Arc login; it provides optional, zero-knowledge end-to-end encrypted Open Accounts and self-hosted sync (`docs/sync.md`, `SyncServer/`). The internal architecture is our own, and the top engineering goal is a lightweight, fast, snappy app.

Installed Arc: 1.172.2 (build 90755) at `/Applications/Arc.app`. The unmodified Arc 1.170.0 (build 89123) static reference is at `~/Library/Caches/OpenRE/arc-reference/`; its engine, `ArcCore.framework`, is a Chromium 156.0.8078.48 fork.

## Locked decisions

- Naming: user-visible text never uses the Arc brand. Arc's "Little Arc" is "Little Open" in Open. Exception: "Import from Arc". Search aliases may include Arc's old names.
- Engine: our own Chromium fork. Base: Chromium 156.0.8078.48 (the same version as Arc) with CEF branch 8078's embedding layer inside the fork, plus our own patches. The repo stores pinned versions and patch files, not a Chromium mirror. Local source tree: `~/Developer/open-engine/chromium_git` (shared; never run `gclient sync` or a build there unless your task says so).
- The Swift shell talks only to the `OpenEngine` layer, never to Chromium or CEF directly.
- Chrome Web Store extensions must work in v1 at Arc level: our own toolbar actions and popups, and `chrome.tabs` that sees our sidebar tabs.
- Platform: macOS 26+ only. Native Swift 6 + AppKit. SwiftUI only where it is cheap and does not hurt performance. Keep Arc's look, not Liquid Glass.
- Scope (user decision, 2026-11-10; accounts & sync added 2026-11-24): every Arc feature plus optional self-hosted zero-knowledge Open Accounts & Sync (`docs/sync.md`). Out of scope for good: Arc Max AI and Arc accounts.
- Safe Browsing: off (user decision, 2026-11-10).
- Settings uses Open's original navigation, cards, and controls (user decision, 2026-11-10). It is an explicit exception to the Arc-parity design rule; existing settings, actions, stores, and guards remain.
- Onboarding and the Welcome page keep Open's own identity (the doorway-and-sun mark). They must reach Arc's level of visual quality, not copy Arc's look.

## Hard rules

1. Never copy Arc's assets or code into this repo (icons, images, sounds, Lottie animations, fonts, nibs, decompiled code). Recreate every asset ourselves. Facts (sizes, colors, radii, durations, behaviors, schemas, shortcuts) are fine.
2. Put raw reverse-engineering output in `.re/` (git-ignored). Write committed findings in `docs/re/` in your own words.
3. Never modify or re-sign the Arc bundle, and never copy it into the repo. You may install an unmodified copy on the M1 for capture sessions.
4. Arc capture sessions (native Open): only the lead-assigned capture agent runs a session, one per machine, holding `/tmp/open-onscreen-e2e.lock`. Prefer M1 (on M5 only when the user is away or agrees). Drive only Arc and Open windows — **never touch other apps, System Settings, Keychain, or `UserNotificationCenter` permission dialogs; if a system permission or sign-in dialog appears, stop and report the blocker to the lead.** Find controls via the accessibility tree, quit Arc when done. Open tests use the automation socket, never system mouse/keyboard.
5. The user's Arc data is old test data. Capture sessions may mutate it; outside capture read `~/Library/Application Support/Arc` read-only. Deleting Arc data for fresh-launch capture is M1-only. Never commit personal data; commit schemas/redacted examples only.
6. **Do not write unit tests** (for native Open OR Open Desktop — no unit tests). Verify all work end to end: build the real app through `heavy.sh` / `tools/verify-all.sh`, run it, and exercise the real flow.
7. Cite evidence in every reverse-engineering finding (command, symbol, string, file, or capture frame). Mark guesses as guesses. Capture first rather than guessing UI behavior.
8. **Delegation, child escalation, and active models:**
   - Only the lead spawns subagents; a delegated subagent NEVER spawns subagents.
   - **A delegated subagent NEVER calls `ask_user_question` or interrupts the human directly.** On any blocker (such as a macOS `UserNotificationCenter` permission dialog on M1), stop without clicking system dialogs and report the blocker cleanly to the **lead/parent** in your final reply.
   - **Subagent models:** follow the active subscription plan by task (unless overridden by `docs/desktop/DECISIONS.md` for Open Desktop) — `codex` / `gpt-6.3-astra` (`high`/`xhigh`), `antigravity` / `gemini-4-neon` (`high`), or `claudeAgent` / `claude-opus-5-6` (`high`/`medium`, or `claude-sonnet-5-6` for small fixes). **Do NOT use legacy `GPT-6.1-sol`.**
9. Start long-running jobs (engine builds, syncs) in their own session (`python3 -c 'import os,sys; os.setsid(); os.execvp(sys.argv[1], sys.argv[1:])' <cmd>`) so an app restart does not kill them.
10. **Merge gate (`heavy.sh tools/verify-all.sh`):**
    - Before opening a PR and again when reporting it ready to merge, merge `origin/main` into your branch and run one full gate on the final functional head. Retain that receipt after a later clean merge only when main's changes are disjoint from your PR files (then run `--only build` plus your area checks on the merged head); overlapping files or a conflict require a fresh full gate.
    - The full merge gate that counts for merge runs on the **M5** (`heavy.sh tools/verify-all.sh`), including every real-App suite and **exact-head M1 receipts**. Iterate with touched suites in Debug (`tools/verify-all.sh --only NAME[,NAME]` and touched e2e suites); use Release for timing and final artifacts. `--no-e2e` is for intermediate pushes only and is never a PR-ready receipt.
    - Record final-artifact hashes/manifests once, and run the five-launch timing set once per PR unless a timing change requires it again.
    - All required checks must PASS; only exact `BLOCKED`/`DEFERRED` entries in `tools/verification/gate-exceptions.json` are allowed, with their original status and reason printed. **Missing receipts, stale exceptions, `FAIL`, `INTERRUPTED`, and `NOT_RUN` all fail the gate.** `SKIP` is allowed only for targets that do not exist yet. Paste the summary and exception tables into the PR. Run the separate M1 `--lane observers` when touching Site Control or an injected idle observer.
    - For `Package.swift` merge conflicts, keep both sides (each PR adds targets); never leave two definitions of one target.
11. **Shared local machine resources (`heavy.sh` & screen lock):**
    - **Build slots:** M5 has 3 FIFO build slots (2 while the lead's engine-release background job holds its separate lock); M1 has 1 (compile at 6 of 8 cores). Wrap ALL compilers and gates (`tools/verify-all.sh`, `tools/build.sh`, `swift build`, `xcodebuild`, engine/OpenKit builds) in `~/Library/Caches/OpenRE/scripts/heavy.sh <command>`. Nested calls reuse the existing slot; the M5 merge coordinator holds no outer ticket so FIFO waiters interleave. Never add a private lock or bypass the queue.
    - **Screen lock & exclusive timing:** keep one screen slot per machine via `/usr/bin/lockf -k /tmp/open-onscreen-e2e.lock <command>` (one suite per invocation, at most one waiting screen job per agent; normal build + screen job may overlap). Exclusive timing jobs use `OPEN_HEAVY_EXCLUSIVE=1 heavy.sh <command>` (strict-timing `heavy.sh /usr/bin/lockf ...` and performance worktree are exclusive automatically).
    - **Queue discipline:** check `queue.sh` before long jobs (record waits >10 min). `/tmp/open-heavy-holder` lists all holders (one tab-separated line per PID; never assume line 1 is yours; per-holder records live in `/tmp/open-heavy-holders/<pid>`). No A ticket may exceed ~15 min while another agent waits (dispatcher cancels overruns via owned cleanup and leaves the stage unqualified). Never hold a slot while thinking, stop/adopt another agent's job, or end your turn while a check you depend on is still running (wait in foreground; A gates never use background mode).
    - **Timing validity:** judge M1 Release latency/CPU budgets with both heavy and screen slots and two `load1 <= 3.5` readings 10s apart (6-min preflight cap); record other CPU for info (no after-run load condition); nobody else runs M1 builds/decodes/analyses/SSH polling loops during an exclusive M1 timing job. M5 invalid samples are INFO with raw assertion + load ledger; valid M5 misses still fail (`onboarding/strict_120hz` keeps its display rule).
    - **Installed scripts:** live in `tools/machine/`; record diffs in `A-questions.md` and get lead approval before installing.
12. **Never use Namespace (`nsc`) or external cloud build farms** (user decision, 2026-11-16, thread `0d9d29eb` — *"STOP USING NAMESPACE IMMEDIATELY AND COMPLETELY"*). Namespace is permanently **banned** for Open builds, tests, and CI. Run all builds and verification locally on M5/M1 through the `heavy.sh` queue.

## Working process

- Run [docs/review-checklist.md](docs/review-checklist.md) before opening a PR and paste the result table into the PR body (at most two review rounds; lead handles small leftovers).
- Only the engine agent edits, patches, or builds `~/Developer/open-engine/chromium_git`.
- Report a PR ready as soon as it is green; the lead merges bottom-up with merge commits.

### Machines

| Machine | Use it for | Do not use it for |
|---|---|---|
| M5 Pro (18 cores, 48 GB), main laptop | Engine builds, static RE (Arc.app + Ghidra snapshots), merge gate, general work | Arc capture sessions while user works on it |
| M1 Pro (8 cores, 16 GB, built-in 2x display), always-on headless | Arc capture sessions (first choice), App/OpenKit work, `tools/verify-all.sh`, on-screen e2e suites, 2x snapshots | Chromium builds/patches, Ghidra analysis |

Never work on the same branch from both machines simultaneously. Display references: M5 uses AW2726DM (`2560×1440, 1x, 240 Hz` — check/record mode before M5 on-screen runs); M1 uses built-in 2x panel. Unknown display keys fail without fallback.

## Reverse-engineering tools

Run `source tools/rea-env.sh` before `rea`. Prefer fast metadata tools first (`rea inspect-macho`, `inspect-native-dispatch-metadata`, `decode-interface-builder`, `inspect-asset-catalog`, `inspect-plist`, `demangle-swift`, `nm`, `strings`, `otool`, `xcrun swift-demangle`, `plutil`). Use shared Ghidra snapshots (`docs/re/README.md`) — never start your own Ghidra analysis of Arc or ArcCore. Pipe large outputs with `--token-limit`, `--filter-output`, `--format json` into `.re/`.

## Code conventions

- Swift 6 with strict concurrency; AppKit views for sidebar, tab rows, window chrome.
- Minimal third-party dependencies (justify each in PR).
- Strict performance budgets: cold launch, tab switch latency, 120 Hz sidebar scroll, near-zero idle CPU.
- One PR per milestone against `main`.
