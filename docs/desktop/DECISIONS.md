# Open Desktop decision log

Newest last. Each row: date, decision, evidence, who decided, reversible?

| # | Date | Decision | Evidence | By | Reversible |
| --- | --- | --- | --- | --- | --- |
| 1 | 2026-12-13 | Build Open Desktop: Zen 1.26b parity on our own Chromium fork, macOS + Windows + Linux, one shared UI. Native Open stays as the quality floor. | User message 2026-12-13 23:55; `feasibility-2026-12-13.md` | User | No |
| 2 | 2026-12-13 | Do not merge Unified. Salvage build scripts, hook checker, automation client and WebUI packaging after review. | Reproduced defects in `feasibility-2026-12-13.md` (pinned-tab close, lost Back history, Favorite/pane selection rejected, empty extension check) | Lead | Yes |
| 3 | 2026-12-13 | Children use only GPT-6.3 Astra (low–xhigh), Gemini 4 Neon (high–xhigh) and Claude Opus 5.5 (medium–high, Fable advisor). Reviews come from a different family than the author. | User message 2026-12-13 23:55 | User | Yes |
| 4 | 2026-12-13 | boat.dev is allowed again, inside the plan's included hours. Colab is not used for builds. | User message 2026-12-13 23:55; `boat billing` (491 included VM-hours left until 2027-01-04) | User / Lead | Yes |
| 5 | pending | Chromium pin | Architecture bakeoff, `research/` | Lead | No |
| 6 | pending | Tab ownership model | Architecture bakeoff | Lead | No |
| 7 | pending | Sidebar/chrome UI technology (Chromium Views vs privileged WebUI) | Architecture bakeoff, then a prototype | Lead | No |
| 8 | pending | Zen MPL-2.0 code reuse | User question | User | Partly |
