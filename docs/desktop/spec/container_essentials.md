# Container-specific Essentials

Source dirs: `src/zen/spaces/ZenSpaceManager.mjs`, `src/zen/spaces/ZenSpaceCreation.mjs`, `src/zen/tabs/ZenPinnedTabManager.mjs`, `src/zen/tabs/zen-tabs/vertical-tabs.css`, `prefs/zen/workspaces.yaml`. Zen tests: 4 files (see [../zen-browser-tests.md#area-container_essentials](../zen-browser-tests.md#area-container_essentials)).

## Behaviors

B1. Separate Essentials per Container (`zen.workspaces.separate-essentials`) → read on window init into `gZenWorkspaces.containerSpecificEssentials` (default `true` in `prefs/zen/workspaces.yaml:42-43`). When `true`, each container ID gets its own `.zen-essentials-container[container="<id>"]` inside `#zen-essentials`; when `false`, all Essentials share container `"0"`. (`src/zen/spaces/ZenSpaceManager.mjs:144-147`, `src/zen/spaces/ZenSpaceManager.mjs:378-401`)
B2. Container ID normalization in `getEssentialsSection(container)` → accepts a numeric ID, a numeric string (for legacy session data), or an element with a `usercontextid` attribute; non-numeric, empty, `null`, or `undefined` inputs normalize via `parseInt(container, 10) || 0` to `"0"`. Lazily creates `.zen-essentials-container` (`<hbox class="zen-essentials-container zen-workspace-tabs-section" flex="1" container="<id>">`) inside `#zen-essentials` and observes it with `_pinnedTabsResizeObserver`. (`src/zen/spaces/ZenSpaceManager.mjs:378-416`, `src/zen/tests/container_essentials/browser_issue_15917.js:6-54`)
B3. Visibility gating per Space and during Space creation → an Essentials section is marked `hidden="true"` when `activeWorkspace === creatingWorkspaceId` (so container-0 Essentials do not appear over the Space creation form) or when `containerSpecificEssentials` is true and the active Space's `containerTabId` does not match the section's `container` attribute; otherwise `hidden` is removed. (`src/zen/spaces/ZenSpaceManager.mjs:405-413`, `src/zen/tests/container_essentials/browser_container_specific_essentials.js:50-83`)
B4. Eligibility gate for adding a tab to Essentials (`canEssentialBeAdded`) → blocks Split View tabs, blocks adding when `gBrowser._numZenEssentials >= zen.tabs.essentials.max` (default `12`, unless already essential), and when `containerSpecificEssentials` is true blocks user-initiated adds whose `usercontextid` (`|| 0`) differs from the active Space's `containerTabId` (`|| 0`). Replicated adds (`{ replicating: true }` from Window Sync / Device Sync) bypass the active-Space gate and place the tab into its own container's Essentials section. (`src/zen/tabs/ZenPinnedTabManager.mjs:511-534`, `src/zen/tabs/ZenPinnedTabManager.mjs:1078-1092`)
B5. Auto-switch Space when activating or adding a Container Essential (`switchTabIfNeeded`) → adding a selected tab to Essentials calls `gZenWorkspaces.switchTabIfNeeded(tab)`. When `containerSpecificEssentials` is true and the active Space's `containerTabId` differs from the Essential's parent section `container` ID, Zen locates the first Space in `_workspaceCache` whose `containerTabId` matches that container ID, updates `lastSelectedWorkspaceTabs`, switches to that Space, and selects the tab. (`src/zen/tabs/ZenPinnedTabManager.mjs:556-558`, `src/zen/spaces/ZenSpaceManager.mjs:3733-3783`, `src/zen/tests/container_essentials/browser_container_auto_switch.js:6-44`)
B6. Tab visibility filtering (`shouldShowTab`) → when `containerSpecificEssentials` is `false`, all Essential tabs are visible in every Space. When `true`, a Space with a non-zero `containerTabId` shows only Essentials whose `usercontextid == containerId`; a Space without a default container (`0`) shows Essentials with no/`"0"` `usercontextid` or whose `usercontextid` does not match any Space's `containerTabId`. (`src/zen/spaces/ZenSpaceManager.mjs:2735-2754`)
B7. Drag-and-drop across Container Essentials → dropping an Essential tab onto an Essentials section whose active Space has a different `containerTabId` (when `containerSpecificEssentials` is true) first removes it from Essentials (keeping it pinned in the Space) before re-evaluating; dropping a non-Essential tab into the Essentials grid checks `canEssentialBeAdded` and calls `addToEssentials`. (`src/zen/tabs/ZenPinnedTabManager.mjs:873-892`, `src/zen/tabs/ZenPinnedTabManager.mjs:1140-1147`)
B8. Space creation and session restore without containers → when `privacy.userContext.ui.enabled` is `false`, the Space creation form hides the container picker and saves `containerTabId = 0` (`this.currentProfile ?? 0`), making container-0 Essentials visible in the new Space. Restoring a saved Space lacking `containerTabId` defaults it to `0` via `#spaceContainerId`. (`src/zen/spaces/ZenSpaceCreation.mjs:251-295`, `src/zen/spaces/ZenSpaceManager.mjs:423-427`, `src/zen/tests/container_essentials/browser_issue_15588.js:6-84`)
B9. Dynamic grid column layout (`data-hack-type`) and padding sync → resize observer updates only the Spaces whose `#spaceContainerId` matches the changed Essentials section (or all Spaces when `containerSpecificEssentials` is `false`). Counts non-placeholder Essential children and sets `data-hack-type` (`1` for 6 or 9 items, `2` for even counts `< 8`, `3` for 5 items, removed otherwise), then recalculates top padding on those Spaces' tab strips. (`src/zen/spaces/ZenSpaceManager.mjs:3196-3257`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `zen.workspaces.separate-essentials` | `true` (`prefs/zen/workspaces.yaml:42-43`) | Separates Essentials by each Space's container (`userContextId`). Exposed as a toggle in Tabs settings (`src/zen/settings/panes/tabs.inc.xhtml:48`). |
| `zen.tabs.essentials.max` | `12` (`prefs/zen/zen.yaml:14-15`) | Maximum number of Essential tabs allowed per container/window scope. |
| `privacy.userContext.ui.enabled` | Firefox pref | Controls whether container UI and the Space creation container picker are shown (`src/zen/spaces/ZenSpaceCreation.mjs:251-271`). |

## Shortcuts

None. Essentials membership is controlled via `cmd_contextZenAddToEssentials`, `cmd_contextZenRemoveFromEssentials` (`src/browser/base/content/zen-commands.inc.xhtml:47-48`), drag-and-drop, and URL bar actions (`src/zen/urlbar/ZenUBGlobalActions.sys.mjs:287-300`).

## Visual values

- `#zen-essentials`: `z-index: 2`, `margin-left: calc(-1 * var(--zen-toolbox-padding))`, `min-width: calc(100% + var(--zen-toolbox-padding) * 2)` (`src/zen/tabs/zen-tabs/vertical-tabs.css:1233-1241`).
- `.zen-essentials-container`: `display: grid !important`, `position: absolute`, `overflow: hidden`, `min-height: var(--zen-size-2)`, `gap: var(--zen-space-4)`, `padding: 0 var(--zen-toolbox-padding)`, `--min-essentials-width-wrap: calc(var(--tab-min-height) + 4px)` (`src/zen/tabs/zen-tabs/vertical-tabs.css:1243-1269`).
- Grid columns (expanded sidebar):
  - Default: `repeat(auto-fit, minmax(max(23.7%, var(--min-essentials-width-wrap)), 1fr))` (`src/zen/tabs/zen-tabs/vertical-tabs.css:1252`).
  - `data-hack-type="1"` (6 or 9 items): `repeat(auto-fit, minmax(max(30%, var(--min-essentials-width-wrap)), auto))` (`src/zen/tabs/zen-tabs/vertical-tabs.css:1253-1255`).
  - `data-hack-type="2"` (2, 4, or 6—even `< 8`, after 6 handled by type 1 → 2 or 4 items): paired `minmax(max(23%, var(--min-essentials-width-wrap)), 1fr)` columns (`src/zen/tabs/zen-tabs/vertical-tabs.css:1256-1258`, `src/zen/spaces/ZenSpaceManager.mjs:3239-3245`).
  - `data-hack-type="3"` (5 items): `repeat(auto-fit, minmax(max(25%, 48px), 1fr))` (`src/zen/tabs/zen-tabs/vertical-tabs.css:1259-1261`).
- Grid columns (collapsed sidebar): single column `grid-template-columns: 1fr`, `padding: 0 !important`, `max-width: var(--zen-sidebar-width)`, `width: 100% !important` (`src/zen/tabs/zen-tabs/vertical-tabs.css:778-785`).
- Single-toolbar non-empty vertical padding: `padding-top: var(--zen-space-6)`, `padding-bottom: var(--zen-space-2)` (`src/zen/tabs/zen-tabs/vertical-tabs.css:1270-1273`).
- Hidden container (`.zen-essentials-container[hidden="true"]`): keeps `min-width`/`max-width: var(--zen-sidebar-width)` for layout, `visibility: hidden`, `pointer-events: none`, `position: fixed` (`src/zen/tabs/zen-tabs/vertical-tabs.css:1275-1282`).

## Motion

- Container Essentials slide animation on Space switch (`shouldAnimateEssentials = containerSpecificEssentials || !!creatingWorkspaceId`): when switching between Spaces belonging to different containers, the outgoing Essentials container animates `transform: translateX(current% → ±100%)` and the incoming container animates `translateX(∓100% → 0%)` with spring `{ type: "spring", bounce: 0, duration: zen.workspaces.switch-animation-duration / 1000 }` (default `0.25s`). Spaces sharing the same container keep `translateX(0%)` without sliding. When entering Space creation, the outgoing Essentials stay parked off-screen instead of snapping back. (`src/zen/spaces/ZenSpaceManager.mjs:326-328`, `src/zen/spaces/ZenSpaceManager.mjs:2485-2648`)
- Grid resize transitions on `.zen-essentials-container`: `max-height 0.3s ease-out`, `grid-template-columns 0.3s ease-out` (`src/zen/tabs/zen-tabs/vertical-tabs.css:1247-1249`).

## Platform differences

None; container-specific Essentials logic and layout are identical across macOS, Windows, and Linux.

## Firefox dependencies

- `ContextualIdentityService` and per-tab `userContextId` (`usercontextid` attribute) (`src/zen/spaces/ZenSpaceManager.mjs:380`, `src/zen/spaces/ZenSpaceCreation.mjs:343`) → Chromium equivalent (guess): Open Desktop's Container registry mapped to Chromium `StoragePartitionConfig` (`partition_domain` + `partition_name` per container ID, default partition for `0`), stored on each Tab identity and Space record.
- `ResizeObserver` on `.zen-essentials-container` adjusting Space scrollbox top padding (`src/zen/spaces/ZenSpaceManager.mjs:398-400`, `src/zen/spaces/ZenSpaceManager.mjs:3189-3258`) → Chromium equivalent (guess): sidebar layout observer recalculating Space list top inset whenever the active container's Essentials grid height changes.

## Parity scenarios

- `CONTAINER_ESSENTIALS-S1`: With `zen.workspaces.separate-essentials=true`, create Space S1 (Container 0) and Space S2 (Container 1); add an Essential tab in S2 (Container 1) → tab appears in Container 1's Essentials section while on S2, and disappears when switching to S1.
- `CONTAINER_ESSENTIALS-S2`: While on S1 (Container 0), create a tab with Container 1 and add it to Essentials while selected (or activate a Container 1 Essential) → browser auto-switches to S2 (the first Space using Container 1) and selects the tab.
- `CONTAINER_ESSENTIALS-S3`: Add an Essential in Container 0, switch to S2 (Container 1), and open the Space creation UI → Container 0's Essentials section remains hidden over the creation form until creation cancels or finishes.
- `CONTAINER_ESSENTIALS-S4`: Disable container UI (`privacy.userContext.ui.enabled=false`), create a new Space via creation UI → new Space gets `containerTabId = 0` and displays Container 0 Essentials; restoring a Space with missing `containerTabId` also falls back to `0`.
- `CONTAINER_ESSENTIALS-S5`: Query Essentials section with `1`, `"1"`, an element carrying `usercontextid="1"`, and invalid/empty values (`null`, `""`, `"abc"`) → first three resolve to Container 1's section; invalid/empty values resolve to Container 0's section.
