# Architecture proposal: decisions 5–7 (Opus)

Author: Claude Opus 5.5 design sub-agent, 2026-12-14. Independent of `architecture-astra.md` (not read).
Scope: `DECISIONS.md` rows 5 (Chromium pin), 6 (tab ownership), 7 (chrome UI technology).
Sources were read at exact tags. Chromium links use `https://github.com/chromium/chromium/blob/<tag>/<path>#L<n>`. Zen links use tag `1.26b`, and the local checkout HEAD is `a9b6d24f89`. Unified paths point to the `t3/windows-version-feasibility` worktree. **[guess]** marks a claim that I did not prove from source or data.

## Summary

| # | Decision | Recommendation | Confidence |
| --- | --- | --- | --- |
| 5 | Chromium pin | Pin the **160 branch** (`160.0.8195.x`, starting at `160.0.8195.20`, the newest tag read on 2026-12-14). Fall back to `159.0.8154.58` if 160 is not Stable on Linux by M1. Reject 156. Rebase policy below. | Medium-high |
| 6 | Tab ownership | **Chromium's `TabStripModel` is the only owner.** Every sidebar tab, loaded or not, is a `tabs::TabModel`. Open state is a small record on each `TabModel`, saved in `SessionService` tab extra data. There is no second tab list. | High |
| 7 | Chrome UI | **Hybrid:** one privileged WebUI "shell" draws the sidebar, toolbar and theme. Pages stay native in `MultiContentsView`. A second transparent WebUI layer draws overlays above pages. The 2-day prototype decides it; the fallback is Webium-style all-WebUI, not Views. | Medium (prototype-gated) |

## Decision 5: Chromium pin

### Feature facts (what each tag has)

The candidates do **not** differ in the features we need. Vertical tabs, split tabs, tab collections and the tab-strip mojo API exist at all three tags.

| Area | 156.0.8078.149 | 159.0.8154.58 | 160.0.8195.20 |
| --- | --- | --- | --- |
| Vertical tab strip (Views) | Present. User pref `kVerticalTabsEnabled`. Expand-on-hover still behind a flag ([features.cc#L37](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/tabs/features.cc#L37)) | Present. Built when `VerticalTabStripStateController::From(browser_)` is non-null ([browser_view.cc#L995](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/browser_view.cc#L995)), which follows the pref ([vertical_tab_strip_state_controller_impl.cc#L61](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/vertical_tab_strip_state_controller_impl.cc#L61)). Hover flags are removed. | Same as 159 |
| Split view | `SplitTabCollection` and `MultiContentsView` with **two panes only** ([multi_contents_view.h#L49](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/views/frame/multi_contents_view.h#L49)). Horizontal split behind `kSplitViewHorizontal` ([features.cc#L19](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/tabs/features.cc#L19)) | Two panes ([multi_contents_view.h#L49](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/multi_contents_view.h#L49)). Restore checks for exactly 2 tabs ([tab_strip_model.cc#L2129](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L2129)). Horizontal flag removed. | Two panes ([multi_contents_view.h#L50](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/browser/ui/views/frame/multi_contents_view.h#L50)). Restore checks for 2 ([tab_strip_model.cc#L2367](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/browser/ui/tabs/tab_strip_model.cc#L2367)) |
| Tab collection tree | Same `Type` enum ([tab_collection.h#L152](https://github.com/chromium/chromium/blob/156.0.8078.149/components/tabs/public/tab_collection.h#L152)): {TABSTRIP, PINNED, UNPINNED, GROUP, SPLIT} | Same ([tab_collection.h#L153](https://github.com/chromium/chromium/blob/159.0.8154.58/components/tabs/public/tab_collection.h#L153)). PINNED accepts only SPLIT ([pinned_tab_collection.cc#L10-L11](https://github.com/chromium/chromium/blob/159.0.8154.58/components/tabs/impl/pinned_tab_collection.cc#L10-L11)). GROUP accepts only SPLIT ([tab_group_tab_collection.cc#L20-L22](https://github.com/chromium/chromium/blob/159.0.8154.58/components/tabs/impl/tab_group_tab_collection.cc#L20-L22)) | Same ([tab_collection.h#L153](https://github.com/chromium/chromium/blob/160.0.8195.20/components/tabs/public/tab_collection.h#L153)) |
| **Handle-based `TabStripModel` API** | Index-based | Index-based | **New:** `CloseTab(TabHandle)`, `ActivateTab(TabHandle)`, `AddToNewSplit(handles)`, `DetachTabsAndCollectionsForInsertion(handles)` ([tab_strip_model.h#L338](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/browser/ui/tabs/tab_strip_model.h#L338), [#L384-L396](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/browser/ui/tabs/tab_strip_model.h#L384-L396), [#L692-L696](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/browser/ui/tabs/tab_strip_model.h#L692-L696)) |
| Tab-strip mojo API for WebUI | `TabStripService`. Same mojom at all three tags (0-line diff, [tab_strip_api.mojom#L41-L124](https://github.com/chromium/chromium/blob/156.0.8078.149/components/browser_apis/tab_strip/tab_strip_api.mojom#L41-L124)). Created for every browser window, with no feature gate ([browser_window_features.cc#L557-L561](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/browser_window/internal/browser_window_features.cc#L557-L561)) | Same. It exposes the collection tree (Tab, PinnedTabs, UnpinnedTabs, TabGroup, SplitTab) through `GetTabs`, `ActivateTab`, `MoveNode` and `CloseNodes` ([tab_strip_api.md#L84-L148](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_api/tab_strip_api.md#L84-L148)) | Same ([browser_window_features.cc#L557-L561](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/browser/ui/browser_window/internal/browser_window_features.cc#L557-L561)) |
| Side panel | Views `side_panel/` with `extensions/` (33 entries). `chrome.sidePanel` has `open` and `getLayout` ([side_panel.idl#L172-L178](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/common/extensions/api/side_panel.idl#L172-L178)) | Same. IDL diff is 0 lines | Same. IDL diff is 0 lines |
| Extension APIs | `Tab.splitViewId`, `tabs.create({splitWithTabId})`, `tabGroups` ([tabs.json#L55](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/common/extensions/api/tabs.json#L55)) | Same. Only one description string changed (2-line diff) | `tabs.json` is identical to 159 |
| Split + extra data in sessions | `SetSplitTab`, `SetSplitTabData`, `CreateAddTabExtraDataCommand` ([session_service_commands.h#L57-L62](https://github.com/chromium/chromium/blob/156.0.8078.149/components/sessions/core/session_service_commands.h#L57-L62), [#L111](https://github.com/chromium/chromium/blob/156.0.8078.149/components/sessions/core/session_service_commands.h#L111)) | Same | Same ([#L111](https://github.com/chromium/chromium/blob/160.0.8195.20/components/sessions/core/session_service_commands.h#L111)) |
| Webium (all-WebUI browser) | Present, off ([chrome_features.cc#L1941](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/common/chrome_features.cc#L1941)) | Off ([chrome_features.cc#L1955](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/common/chrome_features.cc#L1955)) | Off ([chrome_features.cc#L2020](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/common/chrome_features.cc#L2020)) |

Churn per hop, in changed lines from `diff`: `tab_strip_model.h` has 240 (156→159) and 228 (159→160). `browser_view.cc` has 432 and 759. `tab_strip_collection.h` has 0 and 27. One milestone of rebase work is real, but it is not extreme.

### Security-support facts (chromiumdash `fetch_releases`, read 2026-12-14; raw, some rows look inconsistent)

- Linux Stable: `156.0.8078.79` (2026-10-29) was the last 156 build. Then came 157 and 158, then `159.0.8154.58` (2026-12-08). Linux Extended returns **no rows**.
- Mac/Win Extended: `156.0.8078.149` (2026-12-08), and also a row `160.0.8195.20` (2026-12-09).
- Beta on all three OSes: `160.0.8195.19` (2026-12-09). The milestone schedule gives 160 Stable on 2027-01-05 and 159 a refresh on 2026-12-15.
- Inconsistent rows: Mac/Win Stable lists `160.0.8195.19` and `158.0.8127.110` dated after 159. I do not interpret them. **[guess]** They are early-stable or respin entries.

### Recommendation

1. **Reject 156.0.8078.149.** A fork builds from branch tags, so Google's Linux binaries are not the point. The point is that 156 is the *oldest* live branch. Its only remaining channel is Extended, which lasts a fixed window, and the dashboard already lists a newer milestone on Extended. 156 also gives us nothing extra: the feature rows above match. Unified's 110/110 hook pass is the only argument for 156, and it does not count. Decision 2 drops the Unified shell, and hook 0002 is the layout override that failed ([0002 patch](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/patches/chromium/0002-open-browser-view-hook.patch)).
2. **Pin the 160 branch, starting at `160.0.8195.20`.** The features match 159. 160 adds the `TabHandle` API that Decision 6 uses, so we avoid index-based code that a rebase would have to rewrite. 160 is Beta today and Stable on 2027-01-05, which is before M1 can finish **[guess: M1 takes more than 3 weeks]**. We pay the 159→160 rebase once, now, and not after M1.
3. **Fallback: `159.0.8154.58`.** It is the only tag that is Stable on all three OSes today. Use it if the 160 branch is not Stable on Linux when M1 needs a ship-quality build.
4. **Rebase policy (part of the one-way decision):** follow one milestone branch at a time. A bot takes every new point tag on that branch within 7 days. Move to the next milestone when the current branch stops getting tags on any of our three OSes. **[guess]** Extended-only branches may miss Linux-only security merges, so the bot also checks the weekly Chrome release CVE list against our branch.

## Decision 6: Tab ownership

### What failed in Unified (likely causes; two rows are untraced)

| Defect | Likely cause in Unified | Evidence |
| --- | --- | --- |
| Pinned tab closed with Cmd-W goes to Archive | **[guess, untraced]** There are two close paths. `CloseNode` keeps pinned tabs, but `OnChromiumClosedTab` handles Chromium-initiated closes through `BrowserModel::CloseTab` and its archive sink. The defect fits Cmd-W taking the second path | [open_tab_bridge.cc:1437](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_tab_bridge.cc:1437), [:2109-2116](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_tab_bridge.cc:2109) |
| Back history lost after relaunch | **[guess, untraced]** The strip held only loaded tabs. Unloaded tabs had no `WebContents`, and history went through a private codec saved at `Shutdown()`. The feasibility doc says the cause still needs tracing | [open_tab_bridge.h:74-80](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_tab_bridge.h:74), [open_sleep_controller.cc:142-153](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_sleep_controller.cc:142) |
| Favorite and split panes cannot be selected | Selection resolved a sidebar *node*. Node lists exclude Favorites and panes | [open_tab_bridge.cc:1385-1404](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_tab_bridge.cc:1385), [browser_model.cc:577](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/core/model/browser_model.cc:577) |
| Extension check passed with zero items | A test defect, not an architecture defect | `feasibility-2026-12-13.md` |

The shared cause: **two tab models synchronized in both directions** ([open_tab_bridge.h:66](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_tab_bridge.h:66)).

### Zen precedent: Zen also has one owner

Zen keeps every Space's tabs in Firefox's single `tabbrowser` per window. A Space is a tab attribute, `zen-workspace-id` ([ZenSpaceManager.mjs#L263](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/spaces/ZenSpaceManager.mjs#L263)). A folder is a subclass of Firefox's tab group ([ZenFolder.mjs#L11](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/folders/ZenFolder.mjs#L11)). Window sync keeps one tab element per window under the same element ID ([ZenWindowSync.sys.mjs#L503-L508](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/sessionstore/ZenWindowSync.sys.mjs#L503-L508)). On select, it moves the live browser with `swapBrowsersAndCloseOther` ([#L946](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/sessionstore/ZenWindowSync.sys.mjs#L946)). Zen syncs all tabs by default: `sync-only-pinned-tabs` is `false` in [window-sync.yaml#L17-L18](https://github.com/zen-browser/desktop/blob/1.26b/prefs/zen/window-sync.yaml#L17-L18), which overrides the JS default `true`.

### The model

- **Owner:** each window's `TabStripModel` and its `TabStripCollection` tree. Tab order and membership are the tree. Open has no list of tabs.
- **A tab always has a `WebContents`.** `TabModel` is constructed only from one ([tab_model.h#L43](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/browser/ui/tabs/tab_model.h#L43)). An unloaded tab is a `TabModel` whose `WebContents` has restored navigation entries and no renderer. Session restore already creates such tabs. Unload and Cmd-W on a pinned tab use the same path Chromium's own desktop discard uses at 160. That path creates a new `WebContents`, copies the history into it (`CopyStateFrom`), and calls `TabStripModel::DiscardWebContents` ([tab_lifecycle_unit.cc#L307-L320](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/browser/resource_coordinator/tab_lifecycle_unit.cc#L307-L320), [tab_strip_model.h#L349](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/browser/ui/tabs/tab_strip_model.h#L349)). For a pinned reset, the new contents gets `pinned_entry` and not the copied history. The `TabModel` and its Open ID stay the same. The in-place discard (`kWebContentsDiscard`) is on only for Android ([content_features.cc#L387-L393](https://github.com/chromium/chromium/blob/160.0.8195.20/content/public/common/content_features.cc#L387-L393)).
- **Back history = `NavigationController`, saved by Chromium's `SessionService`** while the user browses, not at shutdown. Open state goes in tab `extra_data` ([session_types.h#L121](https://github.com/chromium/chromium/blob/160.0.8195.20/components/sessions/core/session_types.h#L121)). Restore already hands `extra_data` to per-tab restorers, as glic does ([browser_tabrestore.cc#L86-L88](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/browser/ui/browser_tabrestore.cc#L86-L88)). We add one `OpenTabData::RestoreFromExtraData` there, in one small patch.
- **chrome.tabs sees every sidebar tab,** because every sidebar tab is a strip tab. The extension tab ID is the `SessionTabHelper` ID of the `WebContents` ([extension_tab_util.cc#L346-L347](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/browser/extensions/extension_tab_util.cc#L346-L347)). It moves with the contents across windows.
- **Selection takes an Open tab ID,** never a sidebar node. Steps: `OpenTabIndex` → `TabHandle` → `TabStripModel::ActivateTab(handle)`. Essentials tiles and split panes are tabs, so no node layer can reject them.

### Mapping

| Open / Zen concept | Chromium structure at the 160 pin | Patch needed |
| --- | --- | --- |
| Tab identity | `OpenTabData.id` (UUID) on the `TabModel`. Live lookup by `TabHandle` | Small: per-tab data and extra-data save/restore |
| Space | `space` on each top-level node. Each Space is one contiguous run in PINNED and one in UNPINNED. Other Spaces' tabs stay in the strip; the sidebar shows only the active Space's runs | None in `components/tabs`. One Open writer enforces the runs |
| Essentials | The first run in PINNED, `kind = kEssential`. Scoped to a container | None |
| Pinned tab | PINNED plus `pinned_entry`. Cmd-W calls `DiscardWebContents` with a fresh contents restored to `pinned_entry`, then selects per Zen's pref | None |
| Folder (nests to 5 levels: [ZenFolders.mjs#L39-L42](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/folders/ZenFolders.mjs#L39-L42)) | A tab group (`TabGroupTabCollection`), so `chrome.tabGroups` sees folders as Firefox sees Zen's. A Chromium group closes with its last tab. Zen keeps an empty folder alive with a hidden pinned `about:blank` "empty tab" ([ZenFolders.mjs#L762-L774](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/folders/ZenFolders.mjs#L762-L774)). We need the same tab, and it would be visible to `chrome.tabs` | **Yes:** allow GROUP under PINNED and under GROUP. Today both accept only SPLIT (see the Decision 5 table). Saved-tab-group sync also assumes flat groups, so keep it off. **Main rebase risk.** No-patch fallback: a `folder` path field on the tab plus contiguous runs, as for Spaces. It loses `chrome.tabGroups` parity and Chromium's group save/restore |
| Split View (up to 4 tabs: [ZenViewSplitter.mjs#L93](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/split-view/ZenViewSplitter.mjs#L93)) | `SplitTabCollection`, which already persists to the session | **Yes:** raise the two-pane limit in `MultiContentsView` and `RestoreSplit`, and add grid layouts |
| Window sync | Each synced window holds a **mirror** `TabModel` with the same Open ID. Exactly one holds the live `WebContents`. On select in window W2, move the live `TabModel` from W1 into the mirror's slot in W2, and move that mirror into W1. Use `DetachTabsAndCollectionsForInsertion` and `InsertDetachedTabAt` ([tab_strip_model.h#L384-L387](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/browser/ui/tabs/tab_strip_model.h#L384-L387)). The mirror gets a history copy and a snapshot. The live page keeps its `TabHandle` and its extension tab ID. The two chrome.tabs IDs **swap windows**, so extensions see `onDetached` and `onAttached` for both | None in core. Mirrors show up in `chrome.tabs` once per window **[guess: matches Firefox seeing one tab per window under Zen]** |
| Archive / recently closed | `TabRestoreService` | None |
| Container | `container` on the tab. It selects a `StoragePartitionConfig` when the `WebContents` is created | **Unknown.** **[guess]** Extensions in non-default partitions need a spike. The ownership model does not change |

### Core data shape

```cpp
namespace open {
using OpenTabId   = base::Uuid;   // stable across restart, windows, sync
using SpaceId     = base::Uuid;
using ContainerId = std::string;  // "" = default storage

enum class TabKind : uint8_t { kNormal, kPinned, kEssential };

// The ONLY Open-owned per-tab state. Lives on tabs::TabModel (TabFeatures),
// serialized to SessionService extra_data["open.tab"]. No tab list exists elsewhere.
struct OpenTabData {
  OpenTabId id;
  SpaceId space;                                   // ignored for kEssential
  TabKind kind = TabKind::kNormal;
  ContainerId container;
  std::optional<sessions::SerializedNavigationEntry> pinned_entry;  // reset target
  std::optional<std::u16string> custom_title;
  bool live = true;                                // window sync: one live per id
  base::Time last_live;                            // restore keeps newest history
};

// Folder = tab group. Open extras keyed by TabGroupId, saved with the group.
struct OpenFolderData {
  tab_groups::TabGroupId group;
  std::string icon;
  std::optional<LiveFolderSource> live_source;     // Live Folders
};

// Profile store: Space records only. Membership is OpenTabData::space.
struct Space { SpaceId id; std::string name; SpaceIcon icon; SpaceTheme theme;
               ContainerId container; int order; };

// Per window, window extra_data["open.window"].
struct OpenWindowData {
  SpaceId active_space;
  base::flat_map<SpaceId, OpenTabId> last_active;  // tab to show on Space switch
  bool synced = true;
};

// Derived index. Rebuilt from TabStripModel observers. Never persisted, never authoritative.
class OpenTabIndex : public KeyedService {
 public:
  struct Entry { tabs::TabHandle live; std::vector<tabs::TabHandle> mirrors; };
  const Entry* Find(const OpenTabId&) const;
};
}  // namespace open
// Views of a tab id, never tabs: sidebar row, Essentials tile, split pane, Glance promote target.
```

### Risks

- **Nested folders in PINNED** touch `TabStripModel`'s group logic, for example the "pins all tabs if any were pinned" path ([tab_strip_model.h#L677-L682](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.h#L677-L682)). **[guess]** This is a 1–2 kLOC patch with a high conflict rate. A spike must measure it before M3.
- **All Spaces in one strip:** `chrome.tabs.query` returns other Spaces' tabs. Firefox marks them `hidden`, and Chromium has no hidden flag. Accept this, or add a non-standard field. Chromium's own index logic does not know Space runs either. Each of these needs an Open hook that keeps the run rule: next/previous-tab commands and Ctrl-1…9, the tab selected after a close, the insert position for new and opener-linked tabs, `chrome.tabs.move` and `chrome.tabs.create({index})`, drag between windows, and session-restore order.
- **`DiscardWebContents` is marked for refactor** ("do not use", [tab_model.h#L82-L86](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/browser/ui/tabs/tab_model.h#L82-L86)). If Chromium turns on in-place discard for desktop, unload becomes `WebContents::Discard`. The pinned reset then becomes close + insert at the same index with the same `OpenTabData`. The `TabHandle` changes, but the Open ID does not, because the index is derived. **[guess]** The replace path changes the extension tab ID (`onReplaced`). The prototype records which extension events fire.
- **Mirror history drift:** a mirror copies history when it gives up the live contents. Restore keeps the newest copy per ID (`last_live`). **[guess]** This needs the forced-recovery scenario from the feasibility doc.
- **Memory of unloaded `WebContents`** with hundreds of pinned tabs × windows. **[guess]** Tens of KB each. The prototype measures it.

## Decision 7: Chrome UI technology

### Options

| Criterion | A. Views C++ | B. All-WebUI, pages as inner guests (Webium; Vivaldi **[guess: `<webview>` guests]**) | C. Hybrid: WebUI shell + native pages + WebUI overlay |
| --- | --- | --- | --- |
| Zen fidelity (Zen's UI is CSS) | Every gradient, blur, animation and radius must be rebuilt in Views painting | Highest. Real CSS, and chrome can draw over pages in DOM order | High for chrome. Drawing over pages needs a second layer |
| Open Mods (user CSS on stable selectors) | **Not possible.** There is no DOM | Yes | Yes (shell and overlay DOM) |
| Input and tab-switch latency | Best. In-process | Page input goes through the outer frame's hit test. The page attaches into an iframe as an inner `WebContents` ([guest_contents_host_impl.cc#L52-L65](https://github.com/chromium/chromium/blob/160.0.8195.20/components/guest_contents/browser/guest_contents_host_impl.cc#L52-L65), [webview.ts#L36-L80](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/resources/webui_browser/webview.ts#L36-L80)) | Page input is native. A sidebar click adds one renderer→browser mojo hop |
| Focus, DnD chrome↔page | Native | Inside one DOM. Guest focus edges need checks | Two `WebContents` side by side. Tab→split drop needs a custom drag type (WebUI → `MultiContentsView` drop target) |
| Accessibility | Native per OS | One Blink tree with child trees | Blink tree for chrome, native for pages |
| Same on 3 OSes | Yes | Yes | Yes |
| Cost per Chromium update | Medium. `BrowserView` layout changes each milestone (759 lines changed in 159→160) | **High.** It replaces `BrowserView` entirely ([browser_window_factory.cc#L35-L38](https://github.com/chromium/chromium/blob/160.0.8195.20/chrome/browser/ui/views/frame/browser_window_factory.cc#L35-L38)). It is experimental and off by default, has stubs (`webui_stub_location_bar`), and loses `MultiContentsView` and the Views side panel | Low-medium. A few hooks in `BrowserView`. The WebUI code is ours |

**Recommendation: C**, if the prototype passes. Layers, bottom to top:
1. The shell WebUI fills the client area. It draws the frame, theme, sidebar and toolbar, and renders tabs from `TabStripService` plus Open data.
2. Native `MultiContentsView` sits at a rectangle that the browser computes from shell-declared insets. It has rounded corners (Chromium already has `custom_corners*`).
3. The overlay WebUI is a transparent layer. It draws the Compact Mode floating sidebar, command bar, Glance chrome, popovers and drop indicators. It reports its solid regions, and input outside them passes to the page.

Extension side panels (`chrome.sidePanel`) stay in Chromium's Views side panel, a native region next to the pages. This is the option where they need no new work.

**Fallback:** if layer 3 fails on latency or pass-through, choose B. Do not choose A, because A cannot meet the Open Mods goal in `GOAL.md`.

### 2-day prototype plan

**Hour 0, day 1:** start two pin builds, detached. The first runs on serge-pc for Linux x64 (`setsid`). The second runs on the M5 for macOS arm64 as `OPEN_HEAVY_EXCLUSIVE=1 heavy.sh`, if the lead grants the exclusive slot. Day 2 needs these out dirs unless the M1 lane already has them. **[guess]** A full M5 build may not finish by day 2. If it does not, C's frame-timing rows wait for it, and the decision waits with them. Windows is deferred to M1. **[guess]** Linux stands in for Aura's input and compositing paths in the F rows.

**Day 1: no build.** Use Chrome for Testing `160.0.8195.19`, which is published for linux64, linux-arm64, mac-arm64 and win64 (CfT `known-good-versions`, read 2026-12-14). Fall back to `159.0.8154.59`. Webium is compiled in, because the factory calls it unconditionally. **[guess: enabling the flag from the command line is enough]**
- Run **A-baseline:** the stock Views vertical tabs (pref on).
- Run **B:** `--enable-features=Webium`, then Webium plus `SurfaceEmbed`.
- Drive tab activation through CDP and the automation path, never OS input. CDP cannot click Views chrome, so rows 1a and 1b split the span.
- Record a Chromium trace for each run.

**Day 2: hybrid spike (C).** Apply a patch of about 400 lines **[guess]** to both out dirs: a shell `views::WebView`, `MultiContentsView`, and an overlay `WebView`, with a 500-row sidebar on `TabStripService`. Run the F rows on Linux and the T rows on the Mac build.

Where each row is valid:
- **T (timing)** needs a real display: the M5 panel (240 Hz, record the mode) or the M1 2x panel (60/120 Hz) if the lead assigns it.
- **F (functional)** may run under Xvfb on this VM (linux-arm64 CfT) or on serge-pc.
- serge-pc WSL frame timing is not valid for T rows.

| # | Kind | Measurement | Pass for C |
| --- | --- | --- | --- |
| 1a | T | Activation call → first presented frame of the new page (p50/p95, 200 switches), for A, B and C | C p95 ≤ A p95 + 1 frame |
| 1b | T | C only: sidebar `pointerdown` in the shell renderer → `ActivateTab` in the browser (mojo hop) | p95 ≤ 4 ms absolute |
| 2 | T | Frame skew between sidebar highlight and page swap | ≤ 1 frame in ≥ 95 % of switches |
| 3 | T | Sidebar hover feedback with the page main thread in a busy loop | ≤ 2 ms worse than with an idle page (proves the processes are isolated) |
| 4 | T | Sidebar scroll, 500 rows | ≥ 99 % of frames on time at the panel rate |
| 5 | T+F | Compact Mode sidebar slides over a live page | F: 0 page resizes during the animation. T: ≥ 99 % of frames on time |
| 6 | F | Overlay pass-through: 20 clicks outside solid regions, 20 inside | 100 % reach the page and 100 % reach the overlay |
| 7 | T | Cold start to first sidebar paint (median of 5) | ≤ A + 80 ms **[guess threshold]** |
| 8 | F | Shell + overlay renderer PSS, 1 window and 3 windows | ≤ 60 MB and ≤ 100 MB **[guess thresholds]** |
| 9 | F | DnD with CDP `Input.dispatchDragEvent`: page link → sidebar, sidebar tab → content (split) | Both pass |
| 10 | F | Focus: F6, Ctrl-L and Esc cycle; a browser shortcut works while focus is in the sidebar | All pass |
| 11 | F | Accessibility-tree dump (`--force-renderer-accessibility`, CDP `Accessibility.getFullAXTree` plus the browser tree): sidebar rows have role, name and selected state; the page is a separate document | Pass. Screen-reader runs move to M1, because `LANES.md` forbids using the M5 screen |
| 12 | F | Mods: inject a user CSS file into the running shell | Restyle within 1 frame, no restart |
| 13 | F | Ownership data: PSS per unloaded `TabModel` with 500 tabs, and the extension events seen on pinned reset and on a sync swap | Recorded. It feeds the Decision 6 risks |

**Decision rule:** C wins if rows 1–6 pass, with T rows on a real panel and F rows on Linux. If row 1, 2 or 6 fails and B passes rows 1–4, choose B and accept its update cost. If both fail, escalate to the lead before any lane opens. If only the F rows exist after day 2, record C as INCONCLUSIVE, not as passed.

## Cross-decision risks

- Decisions 5 and 7 are linked. B depends on Google keeping Webium alive. C depends on `MultiContentsView` and `TabStripService` staying stable. Both exist at 156, 159 and 160, and the `TabStripService` mojom did not change across them (0-line diff). That is evidence of past stability, not a promise.
- The split (4 panes) and folder (nested, pinned) patches belong in M2 scenarios, because they are the largest custom deltas in `components/tabs` and `MultiContentsView`.
- Nothing here is verified by a build or a run. All claims are source or dashboard reads at the cited tags. **[guess]** markers show where I extrapolated.
