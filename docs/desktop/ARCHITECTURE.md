# Open Desktop architecture

Lead's synthesis of two independent proposals: [Opus](research/architecture-opus.md) and [Astra](research/architecture-astra.md). Where this file and a proposal differ, this file wins. Decision numbers refer to `DECISIONS.md`.

## 1. Engine pin (decision 5)

- Pin the **Chromium 160 branch** (`160.0.8195.x`). Start at the newest 160 tag that exists on all three OSes when the build host syncs (160.0.8195.19 or later). 160 is Beta now and Stable on 2027-01-05.
- Reason: features match 159, and 160 adds the handle-based `TabStripModel` API (`ActivateTab(TabHandle)`, `CloseTab(TabHandle)`, `DetachTabsAndCollectionsForInsertion`) that §2 needs. We pay the 159→160 port once, now.
- Fallback: `159.0.8154.58` if the 160 branch fails to build or run on any OS during M1.
- Update policy: follow one milestone branch. Take every new point tag within 7 days. Move to the next milestone before the current one stops getting tags on any of our OSes. 156 is rejected.

## 2. Tab ownership (decision 6)

**One owner.** Each window's `TabStripModel` (its `TabStripCollection` tree) owns every tab. Open keeps no second tab list. Both proposals agree.

- Every sidebar tab is a `tabs::TabModel` in some strip, loaded or not. An unloaded tab is a `WebContents` with restored navigation entries and no renderer.
- Open's per-tab state is one record on the `TabModel`, saved in `SessionService` tab extra data (`"open.tab"`):

```cpp
namespace open {
using OpenTabId = base::Uuid;            // stable across restart, windows, sync
using SpaceId = base::Uuid;
using FolderId = base::Uuid;
using ContainerId = std::string;         // "" = default storage
enum class TabKind : uint8_t { kNormal, kPinned, kEssential };

struct OpenTabData {                      // the ONLY Open-owned per-tab state
  OpenTabId id;
  TabKind kind = TabKind::kNormal;
  SpaceId space;                          // ignored for kEssential
  std::optional<FolderId> folder;         // pinned tabs only
  ContainerId container;
  std::optional<sessions::SerializedNavigationEntry> pinned_entry;  // reset target
  std::optional<std::u16string> custom_title;
};
}  // namespace open
```

- One profile store owns Spaces, Folders, Essentials, pins and their order ([spec/state-store.md](spec/state-store.md)). Window extra data (`"open.window"`) holds the active Space and the last tab per Space. Tab extra data (`"open.tab"`) of a pin holds its ID, Space and container only; the store holds the rest.
- `OpenTabIndex` (id → `TabHandle`) is derived from strip observers. It is never saved and never authoritative.
- **Every command takes an `OpenTabId`.** Sidebar rows, Essentials tiles, split panes, Glance targets and search results are views of a tab ID. Activation is `OpenTabIndex → TabHandle → ActivateTab`.
- **Back history** is Chromium's `NavigationController`, saved continuously by `SessionService`. Raise the session history limit (stock keeps about 6 back entries) to match Zen. No private history codec.
- **Pinned close** (Cmd/Ctrl-W) follows Zen's `reset-unload-switch`: replace the contents with a fresh unloaded `WebContents` at `pinned_entry`, keep the `TabModel` and Open ID, then switch away. It never archives.
- **Spaces** are contiguous runs inside the pinned and unpinned sections. One Open writer keeps the runs. Hooks keep the run rule for next/previous tab, Ctrl-1…9, selection after close, insert position, `chrome.tabs.move/create`, drag and restore.
- **Folders are Open data, not Chromium tab groups.** (Astra's view. Opus proposed groups plus a nesting patch; that patch is the largest rebase risk and buys only `chrome.tabGroups` parity.) Native tab groups stay independent, for extensions.
- **Split View** uses `SplitTabCollection` for 2 panes. 3–4 panes need a fork patch to `MultiContentsView` and split restore. Planned for M3; scenario in M2.
- **Window sync** follows Zen: one live page per Open ID; other synced windows hold an unloaded mirror `TabModel` with the same ID and a dim preview; selecting moves the live `TabModel` with `DetachTabsAndCollectionsForInsertion` / `InsertDetachedTabAt`. Spike in M3 before commit (extension-event behavior is unverified).
- **Containers** need a spike: a container picks a `StoragePartitionConfig` at `WebContents` creation, including on restore. Extensions in non-default partitions are unverified.

## 3. Chrome UI (decision 7)

**Hybrid, with the WebUI share decided by a measured prototype.**

| Layer | Technology | Status |
| --- | --- | --- |
| Sidebar: Spaces, Essentials, pinned, folders, tabs, Space switcher | Privileged WebUI (TypeScript, CSS) on `TabStripService` + Open data | Decided |
| Overlays above pages: Compact Mode sidebar, command bar, Glance chrome, popovers, drop indicators | Transparent WebUI layer, created on demand and torn down when hidden; input outside its solid regions passes to the page | Technology decided; pass-through and frame timing still need a real-display run (P2 left them NOT VERIFIED) |
| Toolbar and address field | Chromium Views (`LocationBarView` / omnibox) | Decided 2026-12-14 from P1 + P2 |
| Window frame, caption buttons, page hosts (`MultiContentsView`), extension side panel, reserved accelerators | Chromium Views | Decided |

**Decision 7 result (2026-12-14).** Toolbar and address field stay in Views: P1's Views field passed focus, drop and accessibility checks 20/20 where Webium passed 0/20, and P2 showed a Views field works next to a WebUI sidebar (`research/prototype-p2.md`). The overlay stays WebUI but on demand: a permanent overlay cost one extra renderer per window (P2: six overlay processes, about 1 GiB summed RSS at 3 windows). The P2 sidebar row pitch (40 px) matches the spec; its 240 px width must become 230 px.

Rules for every variant: browser shortcuts stay in C++; one typed Mojo interface per WebUI, bound to one window, validated in C++; WebUI renderer crash must not lose tabs or shortcuts; Open Mods target versioned `data-open` selectors and never style site identity or permission UI.

### Prototype (both proposals merged)

- **P1 (no build, now):** Chrome for Testing 160 (linux-arm64 on the VM, Xvfb). Measure stock Views vertical tabs and `--enable-features=Webium` on the functional rows: overlay/page input, drag, focus cycle, accessibility tree, renderer memory.
- **P2 (first fork build):** the hybrid spike on the 160 build. Timing rows need a real display (M1 2x panel or the M5 panel with the user's consent).
- Pass thresholds: Astra's table (input to presented frame p95 ≤ 33 ms, overhead ≤ 1 frame vs stock, ≤ 1 % missed frames, zero lost keystrokes or wrong drop targets, WebUI crash recovery ≤ 2 s) plus Opus rows 3, 5, 6 and 12.

## 4. Repository layout

- `Desktop/VERSIONS`: pins (Chromium tag, depot_tools, Rust).
- `Desktop/patches/`: numbered Chromium patches, each small and named by purpose.
- `Desktop/src/open/`: our C++ (browser-side services, automation socket).
- `Desktop/webui/`: TypeScript + CSS for the WebUI layers.
- `Desktop/tests/e2e/`: parity scenarios driven through the automation socket.
- `Desktop/tools/`: capture, spec check, build scripts.
