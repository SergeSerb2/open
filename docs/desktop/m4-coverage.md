# Open Desktop M4 coverage audit at a906d7bc75

**18 covered · 75 partial · 139 absent** across 232 indexed reference files in 31 areas. These counts describe the assertions in source. **Runtime is NOT VERIFIED** on macOS, Windows and Linux. No builds, launches, remote work or test runs were performed.

[Open the file-by-file audit](m4-coverage.tsv). The rows follow the order in [the reference index](./zen-browser-tests.md). Each row gives the expected behavior, the strongest matching assertions, and any material gap.

## What this means for M4

- **30 of 31 areas** have at least one matching assertion. Ten have at least one covered file. Only Popover and Window dragging have all their indexed files covered. Each has one file.
- **Address bar** has six absent files. P0-22 checks a floating New Tab session and P0-23 searches Spaces. Neither tests Open Location versus a click, selection after URL trimming, blur in two layouts, sidebar results, Top Sites filtering or overlapping sessions. The two separate URL bar actions references have partial matches.
- **Performance** has 22 absent files. P1-32 checks that vsync stops after hiding animated content. P1-31 checks unloading other Spaces and belongs under Spaces by behavior. Many remaining performance probes are engine-specific. A Chromium measurement or an explicit decision is needed before treating those concerns as resolved.
- **Boosts** has 19 absent files, including 16 paint comparisons. P1-07 measures live styles such as text indentation, font and case. P1-08 exercises Zap and Focus. Neither compares rendered colors, gradient endpoints, contrast, SVG output or inversion.
- The [M4 predicate](./GOAL.md) requires a passing scenario or user-approved exception for each area, plus Chrome Web Store extension coverage. The file counts do not establish a pass or imply 232 separate release gates. No exceptions are assumed.

The separate extension requirement has meaningful assertions. P0-05 checks the store prompt, exact installed ID, enabled state, source, rendered popup and active tab (p0.py lines 527–579). P0-08 checks container isolation and extension access across restart (857–930). P0-11 compares extension and sidebar IDs and order (1140–1242). Review flows add moves, popup navigation and opt-in store cancellation (review_flows.py lines 317–386 and 390–410). Store installation and extension behavior remain unverified at runtime.

## Five highest-priority remaining flows

Ranked by risk of exposing private content, losing user state or blocking everyday navigation. The numbers below refer to the TSV data rows, starting at 1 after the header.

1. **Lock a Space and return safely** (199). Enable locking with a page selected. Lock on screen lock or idle. Verify that the page is concealed and clicks and keyboard cycling cannot select it. Cancel or fail authentication, then retry. Check that unlock restores the original tab and that cycling past a locked Space does not prompt. No matching scenario exists.
2. **Keep synced tabs and Folders intact through edits and deletions** (43–48). Extend P1-25 and P1-26. Apply normal tabs while opted out and in, retarget an unloaded tab, reorder around a local tab, then move a member out before deleting its Folder. Inspect the sidebar and the next outgoing changes before and after collection catches up. The moved tab must survive, the deleted one must stay gone and switching sync off must not send deletions.
3. **Deliver an external link to the right window, Space and container** (92, 170–178, 203). With two windows on different Spaces, open a matching external link, an unmatched link and one whose target was removed. Repeat during startup. Check the actual window, first page’s container, focus and selection after closing and returning. P1-05 asserts a routing decision for an external URL. P1-06 exercises page navigation inside one window.
4. **Close, reset and recover pinned tabs** (134–145, 215). Run the same changed pin through each close preference. Check stored and displayed URLs, loaded state, selection and sidebar membership. Undo a true close for both a pin and an Essential. Use a modified reset click and verify the duplicate retains the navigated page. Close a background tab and verify the selected pin stays active. P0-01 and P0-07 cover the default reset, unload and switch path. The close preference in P0-01 is a negative control.
5. **Find a tab or Folder and stage a split without losing address field focus** (2–7, 209, 221–222). Start with a partial selection. Compare Open Location and click, then check blur in both layouts. Search a renamed tab and a nested Folder with matching items in another Space. Verify ranking, reveal and exclusions. Check the exact Close Tab command and the Space search shortcut. Stage an empty split while the bar is already open. Cancel and repeat with a chosen tab. Check that a late close leaves the current session intact and no empty pane remains. P0-22 and P0-23 cover only parts of the search path.

## Counts by area

| Index area | Files | Covered | Partial | Absent |
| --- | ---: | ---: | ---: | ---: |
| About | 1 | 0 | 1 | 0 |
| Address bar | 6 | 0 | 0 | 6 |
| Boosts | 23 | 0 | 4 | 19 |
| Browser UI | 5 | 0 | 5 | 0 |
| Compact Mode | 3 | 0 | 1 | 2 |
| Container-specific Essentials | 4 | 0 | 2 | 2 |
| Device sync | 6 | 0 | 3 | 3 |
| Folders | 15 | 2 | 4 | 9 |
| Glance | 8 | 3 | 3 | 2 |
| Integrations | 4 | 0 | 2 | 2 |
| Keyboard shortcuts | 4 | 0 | 3 | 1 |
| Library | 10 | 0 | 2 | 8 |
| Little Zen | 9 | 1 | 6 | 2 |
| Live Folders | 3 | 0 | 1 | 2 |
| Media | 6 | 3 | 2 | 1 |
| Migration | 3 | 0 | 2 | 1 |
| Performance | 23 | 1 | 0 | 22 |
| Pinned tabs | 12 | 3 | 0 | 9 |
| Popover | 1 | 1 | 0 | 0 |
| Security | 1 | 0 | 1 | 0 |
| Settings | 8 | 0 | 2 | 6 |
| Share | 8 | 0 | 6 | 2 |
| Site control | 6 | 2 | 4 | 0 |
| Space routing | 9 | 0 | 7 | 2 |
| Spaces | 25 | 0 | 4 | 21 |
| Split View | 8 | 1 | 4 | 3 |
| Tabs | 9 | 0 | 1 | 8 |
| URL bar actions | 2 | 0 | 2 | 0 |
| Welcome | 1 | 0 | 1 | 0 |
| Window dragging | 1 | 1 | 0 | 0 |
| Window sync | 8 | 0 | 2 | 6 |
| **Total** | **232** | **18** | **75** | **139** |

## Evidence and limits

**Inventory VERIFIED.** Open Desktop branch `desktop/m0-foundation` at `a906d7bc75a756553a75edacb25826939e7a6375`. Zen 1.26b at `a9b6d24f890de22ec0ea6b547d278431a2c02ed1`. The local source root is `~/.cache/open-desktop/zen-src/src/zen/tests`. The area labels follow the index, including Little Zen for the reference to Little Open.

- `git rev-parse HEAD desktop/m0-foundation` returned the same Open commit twice. `git -C "$Z" rev-parse HEAD` returned the pinned Zen revision with `Z` set to the source root above.
- A local Python inventory compared the index links to `Path(Z).rglob("browser_*.js")` after excluding the `mochitests` subtree. All 232 unique relative paths and all 31 area counts matched. There were no extra or missing paths. Each row points to the reference file and the line numbers where its tasks begin.
- The review examined 26 [P0 scenarios](../../Desktop/tests/e2e/scenarios/p0.py), 33 [P1 scenarios](../../Desktop/tests/e2e/scenarios/p1.py) and 19 [review flows](../../Desktop/tests/e2e/review_flows.py). A local Python syntax-tree check matched the scenario column’s names and line ranges to their enclosing functions. In that column, `P0-01:274-282` means lines 274–282 in p0.py. Names starting with `check_` refer to review_flows.py. A dash means no matching assertion. Related scenarios that miss the target may appear in the gap text.

**Classification.** Each reference file counts once, even if it contains many tasks or shares a scenario with other files. Covered means the tests assert the material observable outcomes, including an equivalent Chromium outcome where the internal representation differs. Partial means a relevant outcome is asserted but a material branch, trigger or result is missing. Absent means no assertion targets the behavior. A feature can exist with absent test coverage. The classification is a source review judgment.

Open-path socket results, rendered UI, page effects, persisted state, polling conditions and comparisons against saved references count when they can fail for the behavior. Setup alone, a matching name, a command in a shortcut list or a negative control that expects failure does not prove the alternative outcome. [protocol.py](../../Desktop/tests/e2e/protocol.py) lines 202–225 compare saved values on Open and treat a missing reference as inconclusive. This audit did not establish command availability in a binary, reference availability, platform execution or runtime success. P1-30 also declares a Linux reference-binary limitation for Integrations in its registry entry.

**Reference caveats.** Source conditions take precedence over conflicting test names or messages. For example, Folder issue 9885 keeps the parent expanded, reset-only keeps the pin selected and unload-switch retains its changed marker. The Space bookmarks task returns at line 119 before testing toolbar filtering. Its row remains absent for the intended behavior and contributes one to the inventory. The Essential expansion case in Glance returns at line 88, so it did not count against the live cases. Platform and engine-specific probes remain in the inventory even when the equivalent measurement needs a separate decision.
