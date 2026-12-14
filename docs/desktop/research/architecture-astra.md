# Open Desktop architecture proposal · 14 December 2026

For [decisions 5–7](../DECISIONS.md#L11-L13). Source findings are **VERIFIED** at the linked tags. Designs and budgets below are proposals. Runtime parity is **NOT VERIFIED**.

| # | Recommendation | Main reason |
| --- | --- | --- |
| 5 | Start full Chromium at [159.0.8154.58](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/VERSION#L1-L4). Track desktop Stable. | All three platforms have a common release. Both candidates cover the core UI APIs. Stable has broader security coverage. |
| 6 | Let each window’s `TabStripModel` own its actual tabs. Give every tab a persistent Open ID. | A tab has one physical owner across the Profile. Every sidebar is a projection. Preserve Chromium navigation and extension semantics. |
| 7 | Prototype a hybrid. Use privileged WebUI for the sidebar and styleable overlays. Keep the frame, toolbar, page hosts and input routing in Views. | CSS covers the most customized area. Native shortcuts and trusted controls stay independent of the sidebar renderer. |

## 5 · Why this pin

I read both tags from `raw.githubusercontent.com/chromium/chromium/<tag>/<path>`. Links use one-based source lines. The table covers code paths.
Default enablement, build success and Chrome Web Store compatibility still need real runs.

| Area | [156.0.8078.149](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/VERSION#L1-L4) | [159.0.8154.58](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/VERSION#L1-L4) | Consequence |
| --- | --- | --- | --- |
| Vertical tabs | [Conditional vertical region](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/views/frame/browser_view.cc#L985-L996), [child insertion](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/views/frame/vertical_tab_strip_region_view.cc#L840-L858) | [Same gate](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/browser_view.cc#L994-L1005), [child insertion](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/vertical_tab_strip_region_view.cc#L862-L880) | Start at the region. Keep resize and caption behavior under Views. |
| Split View | [Two hosts](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/views/frame/multi_contents_view.cc#L79-L95), [creation](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/tabs/tab_strip_model.cc#L1972-L1985), [restore](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/tabs/tab_strip_model.cc#L2016-L2022) | [Two hosts](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/multi_contents_view.cc#L79-L95), [creation](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L2081-L2096), [restore](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L2124-L2136) | Both take a pair or one index plus the active tab. Neither solves three or four panes. |
| Side panel | [WebUI host](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/views/side_panel/side_panel_web_ui_view.cc#L49-L57), [key handler](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/views/side_panel/side_panel_web_ui_view.cc#L136-L141) | [WebView accelerators](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/side_panel/side_panel_web_ui_view.cc#L49-L58), [key handler](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/side_panel/side_panel_web_ui_view.cc#L137-L141) | Reserve the panel for its own entries. Extensions have a gesture-gated open path in [156](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/extensions/api/side_panel/side_panel_api.cc#L71-L89) and [159](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/extensions/api/side_panel/side_panel_api.cc#L71-L89). |
| Tab groups | [Contiguous groups, optional ephemeral argument](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/tabs/tab_strip_model.h#L679-L695) | [Contiguous groups, simpler signature](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.h#L677-L692) | Grouping may change pin state or break a partial split. Keep nested Folders independent. |
| Extension APIs | [Tab query](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/extensions/api/tabs/tabs_api.cc#L1958-L1983), [group query](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/extensions/api/tab_groups/tab_groups_api.cc#L118-L141), [split uses default visual data](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/tabs/tab_list_bridge.cc#L383-L398) | [Tab query](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/extensions/api/tabs/tabs_api.cc#L639-L673), [group query](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/extensions/api/tab_groups/tab_groups_api.cc#L118-L141), [split accepts visual data](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_list_bridge.cc#L394-L408) | Both expose browser tab lists to the query path. The split schema still describes exactly two adjacent tabs in [156](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/common/extensions/api/tabs.json#L429-L440) and [159](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/common/extensions/api/tabs.json#L429-L440). |
| Toolbar | [Conditional WebUI host](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/views/toolbar/toolbar_view.cc#L441-L450) | [Views buttons and conditional WebUI host](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/toolbar/toolbar_view.cc#L436-L449) | Both have a hybrid path. [159 gates individual WebUI controls](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/ui_features.cc#L524-L542). |

**Update policy breaks the tie.** The [8 December Stable announcement](https://chromereleases.googleblog.com/2026/12/stable-channel-update-for-desktop_01009249016.html) includes .58 on Linux and .58/.59 on Windows and Mac.
Google’s release records show .58 on [Linux](https://versionhistory.googleapis.com/v1/chrome/platforms/linux/channels/stable/versions/159.0.8154.58/releases), [Windows](https://versionhistory.googleapis.com/v1/chrome/platforms/win/channels/stable/versions/159.0.8154.58/releases) and [Mac](https://versionhistory.googleapis.com/v1/chrome/platforms/mac/channels/stable/versions/159.0.8154.58/releases), and .149 on Extended Stable for [Windows](https://versionhistory.googleapis.com/v1/chrome/platforms/win/channels/extended/versions/156.0.8078.149/releases) and [Mac](https://versionhistory.googleapis.com/v1/chrome/platforms/mac/channels/extended/versions/156.0.8078.149/releases).

Both [156](https://github.com/chromium/chromium/blob/156.0.8078.149/docs/process/release_cycle.md#L8-L37) and [159](https://github.com/chromium/chromium/blob/159.0.8154.58/docs/process/release_cycle.md#L8-L37) document two-week milestones, weekly refreshes and an eight-week Extended cycle.
Extended branches carry relevant fixes for embedders across platforms, but risky backports can be omitted. The distributed Extended channel covers Mac and Windows.

Use .58 as a reproducible starting point.
Check upstream daily, take security refreshes promptly, rehearse each milestone on all three OSes and keep a signed update and rollback path. A frozen pin accumulates risk.
Open must ship its own fixes.

**Port cost.** I counted 110/110 matching anchors for 156 and 107/110 for 159 in the [saved Unified checks](../feasibility-2026-12-13.md#L29-L39).
The three misses concern the old [UI build target](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/BUILD.gn#L1547-L1556) and two hooks on [the tab helper header](https://github.com/chromium/chromium/blob/156.0.8078.149/chrome/browser/ui/tab_helpers.h#L44-L66).
The 156 header already directs desktop callers to `TabFeatures`. Use the [159 tab initialization path](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_model.cc#L52-L70) for new tab integrations.
Anchor counts measure patch fit. They do not predict build time or correctness.

## Lessons from Unified

The [four reported failures](../feasibility-2026-12-13.md#L16-L27) came from the earlier Mac build. The source links below refer to the supplied Unified checkout.

- The [two-way bridge](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_tab_bridge.h:66) computes an order from a separate tree and [closes unlisted contents](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_tab_bridge.cc:880).
  [Selection](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_tab_bridge.cc:1385) requires a [node lookup](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/core/model/browser_model.cc:643) that [excludes Favorites and panes](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/core/model/browser_model.cc:563), although [tab lookup](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/core/model/browser_model.cc:669) handles both.
  Resolve every activation by tab ID.
- [Close](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_tab_bridge.cc:1437) calls [archive and detach](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/core/model/browser_model.cc:1586) before checking whether the node survived. Choose pin reset before a destructive command.
- [Shutdown](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/src/open_unified/browser/open_sleep_controller.cc:142) tries to save controller history. The recorded two-entry session returned with one. The cause remains **INCONCLUSIVE**. Require Back and Forward after restart.
- The [extension check](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/tests/e2e/verify_unified.py:966) accepts two empty arrays. Require a named installed extension, its working popup and observed tab identity.
- [Patch 0002](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/patches/chromium/0002-open-browser-view-hook.patch:108) returns early from client layout and [hides Windows captions](/home/serge/.t3/worktrees/open/t3-87b93364-1f1709168552b926/Unified/patches/chromium/0002-open-browser-view-hook.patch:160). Keep upstream layout in charge of page geometry and window controls.

## 6 · Live tab ownership

**Invariant.** In one Profile, each open `TabId` resolves to exactly one attached `tabs::TabModel` except during a move.
A move transfers the same tab through a single owning pointer until insertion. A saved record owns no page.
No sidebar, pane, WebUI renderer or sync service owns a second live tab.

[Browser](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/browser.h#L274-L275) owns the strip.
[Insertion](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L445-L476) wraps contents in a `TabModel` and [transfers it](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L5320-L5323) into the [strip’s collection](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.h#L1540-L1545).
[TabModel](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_model.h#L218-L228) owns the `WebContents`.
The [desktop TabInterface contract](https://github.com/chromium/chromium/blob/159.0.8154.58/components/tabs/public/tab_interface.h#L127-L149) allows contents replacement and guarantees a non-null pointer while attached.
Use a weak tab reference and fetch contents on demand.

### Proposed types

```text
TabId      = UUID                         // immutable, unique within Profile
TabKey     = (ProfileId, TabId)
Saved      = {entries: SerializedNavigationEntry[], current: int, storageKey?: StorageKey}
Binding    = Attached(WindowId, WeakPtr<tabs::TabInterface>, Live | Deferred(SavedRef))
           | Moving(TransferId)           // transaction holds sole native owner
           | SavedOnly(Saved)             // restore input or closed inventory
Tab        = {key: TabKey, container: ContainerId, pinHome?: Saved, binding: Binding}
Index      = Map<TabKey, Tab>             // one Profile per index, no owning pointer
Alias      = {target: TabId}              // Favorite, search hit or shortcut
Placement  = Essential(ContainerId) | Pinned(SpaceId, FolderId?) | Normal(SpaceId)
Row        = {tab: TabId, placement: Placement, order: Rank}
Folder     = {id: FolderId, space: SpaceId, parent?: FolderId, order: Rank}
Layout     = Leaf(TabId) | Cut(axis, fraction, Layout, Layout)
Split      = {id: SplitId, layout: Layout} // 2–4 distinct leaves, at most one split per tab
Preview    = {tab: TabId, generation: int, image: VolatileBitmap}
WindowView = {space: SpaceId, wanted: Map<SpaceId, TabId>, focusedPane?: TabId,
              previews: Map<TabId, Preview>}
```

`SavedRef` points at the deferred tab’s navigation state. It never owns a parallel history. Persist placements and layouts by ID.
Treat owners, indices and Chromium IDs as transient bindings.
Store the Open ID on `TabModel` at construction, consume the restored ID before first publication and mint one for each true creation, including extension-created tabs.
[Construction](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_model.cc#L52-L70) and [contents discard](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_model.cc#L442-L459) are distinct. Carry the ID explicitly across [transfers that recreate a model](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.h#L347-L366).
Reject duplicate bindings, stale generations and cross-Profile requests.

**Command flow.** A UI, shortcut or socket command resolves `(window, TabId)` on the [UI thread](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.h#L190-L198).
For a local page call [ActivateTab](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L1114-L1126) on the owning strip.
Consume [selection and structural changes](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model_observer.h#L519-L527), [pin and group changes](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model_observer.h#L553-L571) and [split changes](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model_observer.h#L590-L597) once.
Publish versioned deltas after the mutation completes. Extension and page actions enter through the same observations. Never replay a sidebar tree over the strip.

### What the projections mean

- **Essentials and pins.** Index Essentials across Spaces by [Container](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/spaces/ZenSpaceManager.mjs#L371-L389) under the [default setting](https://github.com/zen-browser/desktop/blob/1.26b/prefs/zen/workspaces.yaml#L42-L43).
  One pin has one initial entry and one placement. A Favorite alias also resolves to that ID.
  Reflect pins and Essentials in Chromium’s [pinned prefix](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.h#L179-L184) with [SetTabPinned](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L1525-L1534). Maintain a sidebar rank within each section.
  Reflect native moves within that section and keep out-of-Space tabs attached. On an extension pin, store the current entry as a Space pin.
  On unpin, clear its home and Folder link. Drop the binding and all aliases only after confirmed deletion.
  [Removal reasons distinguish deletion from transfer](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/sessions/session_service_browser_helper.cc#L131-L148).
- **Folders and groups.** Zen supports [subfolders](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/folders/ZenFolder.mjs#L148-L159). Render them from parent links.
  Keep native groups as independent contiguous sets, including groups created by extensions.
  Show membership on rows, map a group action to its member IDs and respect [group order and pin rules](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.h#L677-L698).
  Do not flatten a Folder into a group or infer a Folder from a group ID.
- **Pairs.** For compatible same-window tabs use [AddToNewSplit](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L2081-L2106). Its [pivot sets group and pin state](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L4932-L4945).
  Preserve separate tab IDs and map the native split to its two leaves. Activate the focused leaf.
  The [focus callback](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/multi_contents_view.cc#L444-L456) and [foreground list](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L1302-L1315) distinguish visible from active.
  Map native unsplit and extension grouping changes back from observations.
- **Three or four panes.** The reference [caps at four](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/split-view/ZenViewSplitter.mjs#L93), [deduplicates inputs](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/split-view/ZenViewSplitter.mjs#L1540-L1564) and [stores a layout tree](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/split-view/ZenViewSplitter.mjs#L1601-L1624).
  Stock [active indexing](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/multi_contents_view.cc#L333-L342) and [split restore](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/sessions/session_restore.cc#L1129-L1146) assume two. Remove the native pairing when expanding.
  Recreate it on return to two compatible leaves. Lay out three or four regular strip tabs in a Views host with one content container per leaf.
  Extend [split, fullscreen and DevTools handling](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/browser_view.cc#L5507-L5552) and [foreground visibility notifications](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L6541-L6563). Persist the tree.
  Expose no native split ID for these larger layouts. This is significant fork work.
- **New pages are distinct.** Zen [duplicates pinned inputs](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/split-view/ZenViewSplitter.mjs#L1491-L1515) for certain mixed splits. Give an intentional duplicate a fresh ID.
  Adding another view of the same ID never clones a page. For [Glance promotion](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/glance/ZenGlanceManager.mjs#L2068-L2081) move the existing preview tab into place and keep its ID.

### Extension contract

[TabListBridge](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/browser_window/internal/browser_window_features.cc#L518-L521) reads [count and activation](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_list_bridge.cc#L139-L155) and [tabs](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_list_bridge.cc#L238-L240) directly from the strip.
[`chrome.tabs.query`](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/extensions/api/tabs/tabs_api.cc#L639-L674) enumerates matching windows and their actual lists.
[Filters](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/extensions/api/tabs/tabs_api.cc#L747-L784) and [returned fields](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/extensions/extension_tab_util.cc#L365-L396) reflect Chromium activation, pin, group and split state.
The [extension tab ID](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/extensions/extension_tab_util.cc#L136-L146) is [session-scoped](https://github.com/chromium/chromium/blob/159.0.8154.58/components/sessions/content/session_tab_helper.h#L41-L47). Keep it separate from the Open ID.

Keep every open sidebar tab in exactly one strip, including sleeping tabs. Use a deferred, rendererless [restored WebContents](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/browser_tabrestore.cc#L71-L105) around saved navigation state.
A disk-only record cannot answer a tab query. Reserve `SavedOnly` for reconstruction or closed inventory. Measure memory per deferred tab at 100 and 1,000 rows.
[Unloaded and discarded differ](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/extensions/extension_tab_util.cc#L419-L429). Never synthesize extension tabs for aliases or mirrored rows.

An unfiltered permitted query sees one record per physical tab.
[`currentWindow`](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/extensions/api/tabs/tabs_api.cc#L709-L724) and [`index`](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/common/extensions/api/tabs.json#L51-L61) describe the owning strip, so a mirrored sidebar can include rows absent from that query.
Focused-window `active` must match the actual pane. [Extension activation](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/extensions/api/tabs/tabs_api.cc#L1613-L1625) selects the owning strip’s tab. Reveal its Space there.
For example, if A owns X and Y and B owns Z, each sidebar can list all three. After B takes X, a Profile-wide query still returns three. B’s window query returns X and Z.
Test the popup, events and permissions with a real extension.

### Reset, ordinary sleep and recovery

1. Intercept the close shortcut **before** removing a pin. Follow [the default reset-unload-switch policy](https://github.com/zen-browser/desktop/blob/1.26b/prefs/zen/workspaces.yaml#L58-L62).
   [Collect pinned split members and honor unload cancellation](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/tabs/ZenPinnedTabManager.mjs#L327-L389).
   On success switch away and replace their contents with deferred state containing [only the pinned entry, fresh scroll and session storage](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/tabs/ZenPinnedTabManager.mjs#L438-L493).
   Keep the ID, placement and pin. If no other tab is available, show the empty view and prevent immediate reload.
   Keep explicit removal separate, including [extension removal](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/extensions/api/tabs/tabs_api.cc#L2140-L2158).
2. Ordinary [discard copies controller state](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/resource_coordinator/tab_lifecycle_unit.cc#L297-L334). It cannot implement pin reset on its own.
   Adapt [contents replacement](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L479-L513) for reset, preserve the tab binding and refresh observers. Expect [onReplaced](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/extensions/api/tabs/tabs_event_router.cc#L613-L636) for a contents swap.
   Rebind session data under the new session ID. Validate cancellation before committing a multi-tab reset.
3. Use the session command stream as the sole recovery source. [Navigation commits](https://github.com/chromium/chromium/blob/159.0.8154.58/components/sessions/content/session_tab_helper.cc#L68-L83) record entries and the current index.
   Write `open.id`, Container, pin home and placement with [tab extra data](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/sessions/session_service.cc#L365-L385) on [insertion](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/sessions/session_service_browser_helper.cc#L108-L129), change and [replacement](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/sessions/session_service_browser_helper.cc#L155-L179).
   Also emit them in [full rebuilds](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/sessions/session_service.cc#L645-L694). Store versioned Folder, layout and window records with window data. Re-emit them on [window rebuild](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/sessions/session_service_base.cc#L783-L808).
   Keep private browsing memory-only.
4. On [replay](https://github.com/chromium/chromium/blob/159.0.8154.58/components/sessions/core/session_service_commands.cc#L1020-L1045), use [the navigation list, selected index and extra data](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/sessions/session_restore.cc#L1187-L1224).
   Restore the ID in [CreateRestoredTab](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/browser_tabrestore.cc#L80-L105) before [strip insertion](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/browser_tabrestore.cc#L180-L203). Chromium allocates fresh session IDs.
   Reject duplicate or missing IDs in an Open recovery batch. Report the failed generation and retain the last complete one.
   Bind all tabs before reconstructing layouts and window selections. Reuse [restored pairs](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/sessions/session_restore.cc#L1129-L1145) by matching both member IDs.
   Never match by URL or navigate over a restored controller.
5. **Known limits.** [Rebuild filters entries and limits history](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/sessions/session_service_base.cc#L623-L666) to [six](https://github.com/chromium/chromium/blob/159.0.8154.58/components/sessions/core/session_constants.cc#L26) positions back and up to five forward.
   Measure Zen’s depth and extend the saved range to match, retaining filtering. [Delayed saving](https://github.com/chromium/chromium/blob/159.0.8154.58/components/sessions/core/command_storage_manager.cc#L37-L39) can [defer writes](https://github.com/chromium/chromium/blob/159.0.8154.58/components/sessions/core/command_storage_manager.cc#L353-L370) for 2.5 s.
   Add a generation and completion marker to each recoverable batch, retain the previous complete one and acknowledge only after durable write.
   Measure abrupt loss before and after that boundary. Avoid a second URL-only store.

### Window sync without a duplicate page

The reference [serializes handoffs](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/sessionstore/ZenWindowSync.sys.mjs#L775-L785), [captures a viewport](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/sessionstore/ZenWindowSync.sys.mjs#L1027-L1069) and [exchanges visible tabs on focus](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/sessionstore/ZenWindowSync.sys.mjs#L1201-L1247), including splits.
The [inactive window shows a dim preview](https://docs.zen-browser.app/user-manual/window-sync).

1. A and B render the same Profile’s rows with independent Space and pane selections. If they select different tabs, both pages can stay live.
   If B selects tab X owned by A, serialize the request. Capture X if A displays it. Recheck both windows and the generation after capture.
   Keep the image memory-only, dimmed, inert and outside the accessibility tree.
2. On the UI thread move the same `TabModel` via [DetachTabAtForInsertion](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L516-L529) and [InsertDetachedTabAt](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L455-L476), preserving pin state.
   The [desktop bridge](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_list_bridge.cc#L518-L542) demonstrates the move. Pass pin and group information explicitly in Open.
   Transfer the outermost intact [group or split collection](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.h#L303-L327) when needed. Detaching just one [breaks a pair](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L5361-L5368).
   Move all leaves of the selected split as one operation. Commit Open’s view and recovery data only after the last insertion.
   On failure return ownership to the source and invalidate the preview.
3. Activate X in B, focus its page, publish the owner and let extensions observe [detach](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/extensions/api/tabs/tabs_event_router.cc#L529-L540) and [attach](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/extensions/api/tabs/tabs_event_router.cc#L436-L455).
   If A also had X selected, retain that selection behind the preview. Transfer back when A regains focus or when B leaves X.
   On [owner close](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/sessionstore/ZenWindowSync.sys.mjs#L1153-L1171), move surviving tabs to a remaining synced window before teardown. On final quit, checkpoint once.
   Serialize close, drag, split edits and handoff. Never move across Profiles or private boundaries.
4. **Critical fork change.** The [last detach](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L1107-L1111) normally causes [window close](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/browser.cc#L616-L629).
   Suppress that close only for a synced window retaining a preview. Disable page commands while empty and audit [active-tab assumptions](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L4739-L4745).
   Persist preview-only window geometry and selection with the owner, since [restored windows require tabs](https://github.com/chromium/chromium/blob/159.0.8154.58/components/sessions/core/session_service_commands.cc#L1460-L1470). Recreate the view after the owner.
   Never insert a dummy extension-visible page.
5. **Compatibility risk.** With other tabs left in A, [the strip selects a successor](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/tabs/tab_strip_model.cc#L5382-L5409). That physical active tab may differ from the dim preview.
   Block input and extension action grants until focus and ownership agree. An explicit extension activation supersedes a stale preview.
   Verify window IDs, active results and event order during rapid reversals. If a hidden successor gets a grant or a page command, this design fails.

**Unresolved isolation risk.** A Container ID alone provides no storage isolation.
[Restore uses the Profile’s default storage partition](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/sessions/session_restore.cc#L1176-L1184) for session storage.
Resolve the Container before creating contents and restore into the same isolated context. Prove two accounts, redirects, popups and restart with shared extensions.
Keep this separate from the UI timing verdict.

## 7 · Where the UI boundary belongs

The reference uses CSS for [hover controls](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/tabs/zen-tabs/vertical-tabs.css#L716-L730), [150 ms hiding](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/compact-mode/sidebar.inc.css#L74-L89) and [250 ms reveal](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/compact-mode/sidebar.inc.css#L159-L173) under the cited selectors.
[Mods assemble user stylesheets](https://github.com/zen-browser/desktop/blob/1.26b/src/zen/mods/ZenMods.mjs#L256-L289). Recreate the behavior with Open selectors. Confirm effective timings in captures.

These comparisons are **estimates**. All options can share code across macOS, Windows and Linux. WebUI shares CSS layout.
Views shares C++ layout but needs explicit control styling. In either case check fonts, scale, caption geometry, shortcuts, menus, input methods and accessibility per OS.

| Option | Fidelity and Open Mods | Input, switch and focus | Drag and accessibility | Update cost |
| --- | --- | --- | --- | --- |
| Views C++ throughout | Rebuild CSS layout and motion by hand. Supporting arbitrary selector rules needs a new styling layer. | Short direct command path. Keep native address editing and focus. | Reuse native drag targets and accessibility roles. Custom rows still need keyboard semantics. | High with extensive edits to upstream controls. Lowest renderer integration cost. |
| Privileged WebUI for sidebar, toolbar and overlays, native pages | Broadest CSS surface and shared theme. Protect site identity UI from user styles. | Pointer commands cross into C++. Address input, focus, anchors and crash recovery span two systems. | Translate drag data across the whole frame. Reconcile DOM focus and native accessibility trees. | Less C++ painting. Largest interface to maintain for window layout, permissions and extension popups. |
| **Hybrid** | CSS for Spaces, Essentials, pins, Folders, tab rows, Compact Mode contents and command results. Shared theme values style the Views toolbar. | One message per sidebar action. Native shortcuts skip the sidebar renderer. Native address input and page focus survive a sidebar crash. | Bridge a bounded panel, keep native split targets. Verify both directions of keyboard traversal. | Concentrate changes in region hosting, input and typed messages. Native toolbar parity and four-pane support remain expensive. |

### Proposed hybrid implementation

- **Geometry.** Put one bounded `views::WebView` in the vertical region per window. Replace stock rows and buttons there.
  Keep [resize accessibility](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/vertical_tab_strip_region_view.cc#L199-L209), [caption insets](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/layout/browser_view_tabbed_layout_impl.cc#L1340-L1367) and [page bounds](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/layout/browser_view_tabbed_layout_impl.cc#L1289-L1295) in Views.
  For Compact Mode move the host and its hit region together. Animate once. Clip to bounds. Use a separate transient host for a command overlay.
  Keep Glance and split pages in native content views.
- **Toolbar.** Retain the [Views location field](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/toolbar/toolbar_view.cc#L343-L356) and [extension action container](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/toolbar/toolbar_view.cc#L414-L423).
  Reposition these same controls for the single-toolbar layout. Match colors, radii and spacing through shared tokens.
  Open Mods can style documented DOM parts and approved tokens. Native controls lack a CSS subtree. Full toolbar CSS coverage would favor the WebUI option.
- **Boundary.** Use [TopChromeWebUIController](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h#L27-L42) and a narrow [Mojo page handler](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/webui/tab_search/tab_search_ui.cc#L177-L200).
  Tab Search demonstrates [activation by handle](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/webui/tab_search/tab_search_page_handler.cc#L362-L382) but raises the other window. Open transfers ownership instead.
  Bind to a specific window and trusted origin. Validate IDs and revisions in C++. Send deltas and keep hover local. Reconnect with a fresh snapshot after a crash.
- **Mods.** Publish versioned selectors such as `[data-open="tab"][aria-selected="true"]`. Parse and scope CSS. Reject external loads, script and rules escaping the host.
  Keep security prompts, site identity, extension popups and native hit testing outside user CSS.
  Test a Mod that changes row height and hover, plus a rejected network import.
- **Input.** Keep [reserved accelerators](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/browser_view.cc#L3354-L3373) in C++. Restore page focus after pointer activation and keep keyboard focus in a navigable tree for arrow selection.
  Use [WebView traversal](https://github.com/chromium/chromium/blob/159.0.8154.58/ui/views/controls/webview/webview.cc#L405-L423) and its [accessibility bridge](https://github.com/chromium/chromium/blob/159.0.8154.58/ui/views/controls/webview/webview.cc#L690-L710). Expose ordered names, selection and expanded state.
  Watch for [stale asynchronous focus](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/toolbar/webui_toolbar_web_view.cc#L682-L720) and [renderer recovery](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/toolbar/webui_toolbar_web_view.cc#L1488-L1495).
- **Drag.** Send a short-lived, window-bound native drag token for tab moves.
  Let Views own hit tests, scale conversion, cancellation and [link versus tab drops](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/multi_contents_view_drop_target_controller.cc#L245-L273). Validate source and URL for page links.
  Never let page text act as a tab token. The upstream toolbar tracks [drag provenance](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/toolbar/webui_toolbar_web_view.cc#L203-L233).
  The [stock link target excludes existing splits](https://github.com/chromium/chromium/blob/159.0.8154.58/chrome/browser/ui/views/frame/multi_contents_view_drop_target_controller.cc#L281-L299), so extending a pair needs explicit work.

## Two-day prototype to decide #7

**Assumption.** Start the clock once 159 launches on all three systems, incremental builds and the automation socket work, and scale-matched Zen captures are available.
The two days cover a small UI comparison. Full porting, builds from scratch and cross-platform parity are outside that estimate. No measurements have run yet.

**Day 1 · Build the comparison.** Use equivalent disposable Profiles and identical local pages in three incremental builds.
A uses the stock vertical Views path as the timing control. B replaces its rows with a privileged WebUI and adds a command overlay.
C uses B plus a WebUI toolbar slice with Back, address editing and a popup anchor. Reuse the same strip commands.
Limit B and C to one Essential, one Folder, a pinned row, a standard row, a native pair and Compact Mode. A controls only the shared flows.
Use a real extension with a popup that reports its tab and window.

Instrument browser receipt of pointer or key input, handler entry, strip activation, page focus and compositor presentation of both the selected row and correct page.
Use distinct page markers, a common monotonic clock and the later presentation as the switch endpoint. Socket replies and DOM mutations cannot establish presentation time.

**Day 2 · Compare the three variants.** Drive the real Release apps through the socket on Linux x64, Windows x64 and macOS arm64.
Match scale, window size, refresh rate and workload across variants. Compare Native Open on the same Mac. Randomize variant order.
Record hardware, build, sample counts, p50, p95, p99 and missed frames per OS. Keep cold loads separate.

| Proposed decision thresholds, per OS | Trial and pass condition |
| --- | --- |
| Input and switch | 100 real tabs, two warm local pages. After 20 warmups run 200 pointer switches and 200 shortcut switches per variant. p95 input to strip activation ≤8 ms, p95 to both presented frames ≤33 ms and p99 ≤50 ms. p95 overhead vs A ≤1 display frame. Mac p95 must also meet or beat Native Open for matching flows. |
| Motion and appearance | Scroll for 30 s and run 30 reveal/hide cycles at the recorded refresh rate. ≤1% missed frames, no stall >50 ms. Compare idle, hover, selected, Compact Mode, command bar and split captures at matching scale. Control bounds within 1 device-independent pixel, durations within one display frame of capture, zero clipped labels or click-throughs. Review color and shape side by side. |
| Focus and drag | 20 cycles each of page → address → sidebar → pane → page, composition and Escape, page link → sidebar, tab → split edge, cross-window move and cancelled drag. Zero wrong targets, lost keystrokes, stuck drags or duplicate commands. Inspect the platform accessibility tree for names, roles, order and one focused element at each step. |
| Reliability and Mods | Apply and remove the row Mod 10 times. Verify geometry and hits. Reject the unsafe import with zero requests. Terminate each WebUI renderer five times. Shortcuts still work, UI recovers in ≤2 s, zero lost tabs. An extension popup must report the correct active page on 20/20 switches. |
| Update burden | Allow 60 minutes to compare each touched integration point with 156. Count upstream files, changed lines and manual edits. Use actual conflict count and port time on the next Stable refresh to check this estimate. |

**Decide.** Prefer B if it clears the thresholds, including toolbar parity.
Choose C if it alone passes or if both pass and C requires fewer upstream edits without a slower p95. If both fail, use A to isolate the regression.
Consider Views alone only if it also passes the CSS and accessibility trials. Keep #7 **INCONCLUSIVE** if no option qualifies or any platform or required sample is missing.

**Separate ownership scenarios.** Record the red baseline in M2. Repeat after implementing ownership. These checks run outside the two-day comparison.

- Select each alias and pane. Close a pin inside a Folder, assert no archive entry, then reopen at home. Repeat with cancelled unload.
  Promote Glance, grow a pair to four, change Space, switch pane and shrink again.
- Open two tabs at the same URL. Alternate focus across two windows 50 times, including a last-tab transfer and owner close.
  Require one live document nonce per ID, intact form state, one physical query result per tab, no reloads or extra grants, and correct popup, attach and detach events.
  Then discard and verify replacement events and the unchanged Open ID.
- Follow A → B → C, go Back to B, quit and relaunch. Repeat after forced termination at a durable checkpoint and during handoff.
  Require the same ID and current B, Back to A and Forward through C. Repeat with 15 entries against Zen.
  Distinguish incomplete writes from incomplete history serialization.
- Install a real Chrome Web Store extension and exercise creation, activation, grouping, moving, popup and removal in both Container sessions.
  Zero installed actions or empty results fail. Repeat on all three systems.

## Evidence check

- `curl -fsS "https://raw.githubusercontent.com/chromium/chromium/$tag/chrome/VERSION"` returned `156/0/8078/149` and `159/0/8154/58` in field order.
- I read the numbered source with `urllib.request.urlopen` and compared the ten cited local Zen files with tag `1.26b` line by line. All ten matched.
- `grep -c '^[[:space:]]*ok ' .re/zen-1.26b/hooks-{156.0.8078.149,159.0.8154.58}.txt` returned `110` and `107`. These are prior hook checks.
  No builds or app runs were part of this research.
