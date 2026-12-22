# Open Desktop glossary

Use these terms exactly, in code, docs, briefs and reports.

## Products and sources

| Term | Meaning |
| --- | --- |
| Open Desktop | The new cross-platform Chromium browser. Code lives in `Desktop/`. |
| Native Open | The existing macOS app (AppKit + CEF). The quality floor. Do not change it for Open Desktop work. |
| Unified | The earlier cross-platform attempt on branch `t3/windows-version-feasibility`, directory `Unified/`. Salvage parts only after review; never merge it whole. |
| Zen reference | Zen 1.26b, tag `1.26b`, revision `a9b6d24f89`. The product specification. |
| Zen source | `https://github.com/zen-browser/desktop/tree/1.26b`. MPL-2.0. See the reuse rule in `LANES.md`. |
| Pin | The exact Chromium tag Open Desktop builds against. Recorded in `Desktop/VERSIONS`. |

## Zen concepts (Zen name → Open Desktop name)

| Zen name | Open Desktop name | Notes |
| --- | --- | --- |
| Workspace | Space | Zen's UI also says "Space". One sidebar page with its own pinned tabs and theme. |
| Essentials | Essentials | Icon grid at the top of the sidebar, shared across Spaces (per container). |
| Pinned tab | Pinned tab | Lives in a Space. Closing resets it to its pinned URL and unloads it; it stays in the sidebar. |
| Normal tab | Tab | Below the separator. |
| Folder | Folder | Groups pinned tabs. |
| Live Folder | Live Folder | Folder fed by a source (RSS, GitHub). |
| Split View | Split View | 2+ tabs shown side by side in one window. |
| Glance | Peek | Preview overlay for a link; can be promoted to a tab or split. Code names keep `glance`. |
| Compact Mode | Compact Mode | Sidebar and toolbar hide until hover. |
| Little Zen (Zen Window) | Little Open | Small popup window for links opened from other apps. |
| Zen Mods | Open Mods | User CSS. Ours target Open Desktop's own selectors. |
| Container | Container | Isolated cookie/storage jar inside one profile. |
| Profile | Profile | Separate Chromium profile. |
| Window sync | Window sync | Several windows show the same tab set; one live page per tab. |

## Engineering terms

| Term | Meaning |
| --- | --- |
| Tab identity | A stable Open tab ID. Points to a live `WebContents` when loaded, to saved state when unloaded. Favorites, Essentials and split panes are views of a tab ID, never separate tabs. |
| Automation socket | The NDJSON control channel (`--automation-socket=PATH`) that e2e scenarios use to drive the real app. No mouse or keyboard injection. |
| Parity scenario | One e2e script that performs a Zen behavior on Open Desktop through the automation socket and asserts the result. Stored in `docs/desktop/scenarios/` (spec) and `Desktop/tests/e2e/` (code). |
| Zen capture | A screenshot or measurement taken from the Zen reference in a disposable profile, driven over Marionette. Stored under `.re/zen-capture/` (git-ignored). |
| Lane | One child task with its own scope, branch and worktree. |
| Red baseline | Scenarios that fail on the current build for the expected reason. Proves each check can fail. |
| Verdict | VERIFIED, NOT VERIFIED or INCONCLUSIVE. INCONCLUSIVE is not a pass. |
