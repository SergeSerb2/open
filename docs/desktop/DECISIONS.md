# Open Desktop decision log

Newest last. Each row: date, decision, evidence, who decided, reversible?

| # | Date | Decision | Evidence | By | Reversible |
| --- | --- | --- | --- | --- | --- |
| 1 | 2026-12-13 | Build Open Desktop: Zen 1.26b parity on our own Chromium fork, macOS + Windows + Linux, one shared UI. Native Open stays as the quality floor. | User message 2026-12-13 23:55; `feasibility-2026-12-13.md` | User | No |
| 2 | 2026-12-13 | Do not merge Unified. Salvage build scripts, hook checker, automation client and WebUI packaging after review. | Reproduced defects in `feasibility-2026-12-13.md` (pinned-tab close, lost Back history, Favorite/pane selection rejected, empty extension check) | Lead | Yes |
| 3 | 2026-12-13 | Children use only GPT-6.3 Astra (low–xhigh), Gemini 4 Neon (high–xhigh) and Claude Opus 5.5 (medium–high, Fable advisor). Reviews come from a different family than the author. | User message 2026-12-13 23:55 | User | Yes |
| 4 | 2026-12-13 | boat.dev is allowed again, inside the plan's included hours. Colab is not used for builds. | User message 2026-12-13 23:55; `boat billing` (491 included VM-hours left until 2027-01-04) | User / Lead | Yes |
| 5 | 2026-12-14 | Chromium 160 branch (newest 160.0.8195.x tag on all OSes); fallback 159.0.8154.58; 156 rejected | `ARCHITECTURE.md` §1; both proposals in `research/` | Lead | No |
| 6 | 2026-12-14 | `TabStripModel` is the only tab owner; `OpenTabData` on each `TabModel` in session extra data; folders are Open data, not tab groups | `ARCHITECTURE.md` §2; both proposals agree on the owner | Lead | No |
| 7 | 2026-12-14 | Sidebar = privileged WebUI; frame, page hosts, toolbar and address field = Views; overlays = transparent WebUI created on demand. Overlay pass-through and frame timing to be confirmed on a real display | `ARCHITECTURE.md` §3, `research/prototype-p1.md`, `research/prototype-p2.md` | Lead | Yes |
| 8 | 2026-12-14 | Zen's MPL-2.0 code may be reused. A copied or adapted file keeps its MPL-2.0 header and stays MPL-2.0 (file-level copyleft); note the Zen source path and commit at the top. Zen's name, logos and brand assets are not covered (rule 1 still applies) | User message 2026-12-14 13:26 | User | Yes |
| 9 | 2026-12-14 | Weekly quota floors: stop a provider at Claude 50 %, Antigravity Gemini 50 %, Codex 60 % remaining. Antigravity's separate Claude/GPT pool has no floor (use to 0 %). Read with OpenBarCLI `usage --format json` on the Mac | User messages 2026-12-14 00:23, 00:26 | User | Yes |
| 10 | 2026-12-14 | Antigravity Gemini children use `gemini-4-neon` only. Never Carbon, Argon, Hydrogen or the Orchestrator models. Antigravity Claude models (Opus, Sonnet) stay allowed | User message 2026-12-14 00:28 | User | Yes |
| 11 | 2026-12-14 | Automation input (`input.key`, `input.click`) is synthesized at the browser's own event entry point inside the browser process. Allowed: it never touches the OS pointer or keyboard. OS-level injection stays banned | `scenarios/PROTOCOL.md`; scenarios lane question 1 | Lead | Yes |
| 12 | 2026-12-14 | Claude Max weekly floor lowered to 40 % remaining (was 50 %). Others unchanged | User message 2026-12-14 01:21 | User | Yes |
| 13 | 2026-12-14 | All weekly quota floors removed (rows 9 and 12 void). Use every pool; on a real usage-limit error, move work to another pool. Row 10 (Neon only) stands | User message 2026-12-14 10:58 | User | Yes |
| 14 | 2026-12-15 | Tracking Protection starts Enabled. Block third-party cookies by default and let each container allow a site or reset its exception. Developer Mode shows the in-pane Developer Toolbar by default on local development hosts. Once shown, expose the per-origin switch on all HTTP(S) sites. | Zen 1.26b `ZenSiteDataPanel.sys.mjs` lines 596–624 and 805–852, `ZenBrowserToolbar.sys.mjs` lines 26–80 and 364–386, Chromium `CookieSettings::SetCookieSettingForUserBypass` and `ResetThirdPartyCookieSetting` | Lead | Yes |
