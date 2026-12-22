# Open Desktop: goal

User decision, 2026-12-13: build Open Desktop.

## Current phase: Mac quality climb (user decision, 2026-12-21)

This section overrides the rest of this file where they differ.

- **Focus:** Open Desktop on macOS, on the shared code base. Write fixes in shared code so Windows and Linux get them too. Do not use serge-pc (Windows or its WSL) in this phase. Until it is available again, report shared changes as NOT VERIFIED on Windows and Linux.
- **Reference:** Zen 1.27.1b, scored 9.5. The user uses Zen daily and moves to Open only because of the Chromium base.
- **Look:** Zen's layout, sizes, menus and shortcuts, with Open's own finish: colors, materials, icons, spacing details and motion. Fresher and smoother than Zen.
- **Arc wins over Zen in four areas:** the command bar; Peek and the Little window; the Library and auto-archive; the Space swipe and its motion. Facts come from `docs/re/`.
- **Highest weight (daily use):** Spaces, Essentials, pins and folders; Compact Mode; Split View and Glance; extensions, autofill, passkeys and staying signed in.
- **Finish line (raised by the user, 18:35):** better than Zen where it counts. In blind side-by-side tests both judges prefer Open for speed, motion, polish and the daily-use features. Every category scores 9.0 or more. A crash, data loss or visible flicker blocks a pass. See `quality/RUBRIC.md`.
- **Ready for 2027:** Open updates itself and follows Chromium security releases; agents are full users of the browser; it looks and moves like a current Mac app.
- **Agents:** outside agents such as Claude Code and Codex control Open through its own local server. There is no built-in chat. A person allows each agent once. By default the agent works in its own visible Space and can use the person's signed-in sites. It asks before it buys, sends or deletes. It never sees saved passwords, private windows or the Keychain.
- **Protected media:** Netflix and Spotify matter daily. Support Widevine as an opt-in download from Google, with a clear prompt.
- **Evidence:** real windows on a real display. Scripted scenario passes are regression checks. They do not raise a score: 59 of 59 passed on a build the user called extremely broken.
- **Delivery:** one build at the finish line. No interim builds for the user.

## The goal

Open Desktop is a browser for macOS, Windows and Linux. Its engine is our own Chromium fork. Its user-visible behavior matches Zen 1.26b one to one: layout, visuals, animations, shortcuts, menus, settings and features. One implementation of the interface serves all three operating systems, as Zen does. Chrome Web Store extensions work.

The native Mac app (`App/`, `Packages/`, `Engine/`) stays untouched. It is the quality floor. Open Desktop replaces it only when it is better on the Mac.

## What "one to one" means

- The reference is Zen 1.26b (Firefox 162), source tag `1.26b`, revision `a9b6d24f89`. Where Zen's behavior and native Open's behavior differ, Zen wins.
- Firefox-only capabilities get a Chromium equivalent with the same user-visible result: Firefox add-ons become Chrome extensions, Zen Mods become Open Mods (user CSS against our own stable selectors), Mozilla Sync becomes Open Sync (`docs/sync.md`).
- User-visible text never says "Zen". We do not use Zen's name, logo or brand art. Import from Zen is the one exception.

## Done, per milestone

Each milestone is done only when its predicate passes on the real built app, on every listed OS, through the automation socket. A check that cannot fail does not count.

| Milestone | Predicate |
| --- | --- |
| M0 Foundation | Docs, glossary and lane rules are committed. The Chromium pin, tab ownership and sidebar technology are decided in `DECISIONS.md` with evidence. |
| M1 Walking skeleton | A stock-plus-patches build launches on macOS arm64, Linux x64 and Windows x64. The automation socket answers. One window shows a vertical sidebar with real tabs. |
| M2 Red baseline | The parity scenarios in `docs/desktop/scenarios/` run against the skeleton and fail for the right reason. They include the four Unified defects and the four risk flows in `feasibility-2026-12-13.md`. |
| M3 Core parity | Sidebar, Spaces (Workspaces), Essentials, pinned tabs, folders, Split View, Glance, Compact Mode, command bar, shortcuts and session restore pass their scenarios on all three OSes. Window captures match the Zen references at matching scale after design review. |
| M4 Full parity | Every area in `zen-browser-tests.md` has a passing scenario or a written, user-approved exception. Extensions install from the Chrome Web Store and pass the extension scenarios. |
| M5 Ship | Signed installers and an update path exist for all three OSes. Mac responsiveness meets or beats native Open. |

## Order of work

Riskiest unknown first. No feature lane opens before M2 is green-for-the-right-reason (red where it should be red).
