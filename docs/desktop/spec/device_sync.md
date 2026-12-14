# Device sync

Source dirs: `src/zen/sync/`, `src/services/sync/modules/service-sys-mjs.patch`, `src/browser/components/preferences/config/account-sync-mjs.patch`, `src/browser/components/preferences/dialogs/syncChooseWhatToSync-*.patch`, `prefs/zen/sync.yaml`. Zen tests: 6 files (see [../zen-browser-tests.md#area-device_sync](../zen-browser-tests.md#area-device_sync)).

## Behaviors

B1. Registering the Spaces sync engine → registers `ZenSpacesSyncEngine` (`name = "Spaces"`, `version = 3`, `syncPriority = 8`, `allowSkippedRecord = true`) inside the Sync service, gated by `services.sync.engine.spaces`; engine `wipe()` is an intentional no-op so remote wipes never delete local Spaces or tabs. (`src/services/sync/modules/service-sys-mjs.patch:9-12`, `src/zen/sync/ZenSpacesSync.sys.mjs:70-72,123-152`)
B2. Projecting local sidebar state into 6 record kinds → `ZenSpacesSyncModel.projections()` maps session-store sidebar data and containers into typed records: `container`, `space`, `tab`, `folder` (including live-folder provider config via `ZenLiveFoldersManager.getSyncableFolderData`), `split` (only splits whose member tabs are all syncable and `>= 2`), and singleton `layout` (ordered Space UUIDs and per-container Essentials IDs). Empty tabs, Glance tabs, and live-folder child items are excluded. (`src/zen/sync/ZenSpacesSyncModel.sys.mjs:47-56,354-369,504-765`)
B3. Determining syncable tab identity & icons → pinned/Essential tabs freeze URL and title from `_zenPinnedInitialState` (falling back to the current history entry if missing or `about:blank`); normal tabs always follow their live history entry; `syncableIconUrl` unwraps `moz-remote-image:` URLs and retains only local protocols (`data:`, `chrome:`, `about:`, `resource:`), dropping remote URLs. (`src/zen/sync/ZenSpacesSyncModel.sys.mjs:71-98,371-404`)
B4. Tracking local changes via canonical SHA-256 snapshot diffing → `ZenSpacesSyncModel` stores `{ version: 1, uploaded: { [id]: sha256Base64 }, containers: { [userContextId]: guid }, synthesizedContainers }` in `<profile>/zen-spaces-sync.json`; on `zen-sidebar-data-collected` or container observer events (`contextual-identity-created/updated/deleted`), diffs current canonical-JSON digests against `uploaded` and bumps `ZenSpacesSyncTracker.score` by `SCORE_INCREMENT_XLARGE` only when changes exist; refuses to diff before `#sidebarReady()` (at least one Space loaded) so startup cannot generate spurious tombstones. (`src/zen/sync/ZenSpacesSync.sys.mjs:24-29,105-120`, `src/zen/sync/ZenSpacesSyncModel.sys.mjs:67-68,120-212,784-888`)
B5. Preventing apply-skew tombstones & upload loops → `_reconcile` always accepts incoming records and removes their IDs from `_modified`; `noteApplied` records incoming digests into `uploaded` and pins their IDs to the current `lastCollected` generation (`#appliedStamp`) so `computeChangedIDs` never interprets the pre-collection gap as local deletions or re-uploads stale state before `SessionSaver.runDelayed()` runs. (`src/zen/sync/ZenSpacesSync.sys.mjs:158-174`, `src/zen/sync/ZenSpacesSyncModel.sys.mjs:151-180,839-852,924-937`, `src/zen/sync/ZenSpacesSyncApplier.sys.mjs:180-195`, `src/zen/tests/device_sync/browser_apply_skew.js`)
B6. Mapping built-in and custom Containers across devices → built-in containers `1..4` (`Personal`, `Work`, `Banking`, `Shopping`) use deterministic GUIDs `builtin-1`..`builtin-4` and are synthesized on demand (`ensureBuiltinContainer`) if absent on a receiving profile (omitted from outgoing container records while unchanged from their synthesized default name); custom containers receive random UUIDs persisted in `data.containers`. (`src/zen/sync/ZenSpacesSyncModel.sys.mjs:58-65,220-350,648-673`, `src/zen/tests/device_sync/browser_builtin_containers.js`)
B7. Opting in or out of normal-tab syncing (`zen.spaces-sync.normal-tabs`, default `false`) → when `false`, normal tabs and splits containing normal tabs are added to `pending` (`#collectHeldIds`) rather than tombstoned when toggled off, and incoming records with `data.pinned === false` are ignored and left unacknowledged; when `true`, normal tabs project with `pinned: false`, sync across devices, and respect relative ordering alongside pinned items. (`src/zen/sync/ZenSpacesSyncModel.sys.mjs:25-30,364-369,625-646`, `src/zen/sync/ZenSpacesSyncApplier.sys.mjs:98-102`, `src/zen/tests/device_sync/browser_normal_tabs_apply.js`, `src/zen/tests/device_sync/browser_normal_tabs_order.js`, `src/zen/tests/device_sync/browser_normal_tabs_projection.js`)
B8. Applying an incoming batch in dependency order → applies containers & container tombstones first; if no synced window exists, returns non-container IDs as failed so Sync retries later; otherwise waits for `SessionStore.promiseAllWindowsRestored` and `gZenWorkspaces.promiseInitialized`, sets `gZenFolders._sessionRestoring = true` (visually silent materialization), and applies in order: route tombstones → delete tabs → delete splits → apply Spaces (repainting theme only when visual fields changed) → apply Folders (sorted shallowest parent first, adopting live folders) → apply Tabs (unloaded lazy tabs, retargeting unloaded session state when identity changes, promoting/demoting Essentials and pinned state) → apply Splits → delete Folders → delete Spaces → apply relative ordering for Space children, Folder children (anchored after empty-tab placeholder), Essentials, and Space list order. (`src/zen/sync/ZenSpacesSyncApplier.sys.mjs:71-197,221-961`, `src/zen/tests/device_sync/browser_folder_delete.js`)
B9. Protecting against destructive remote Space deletion → `#deleteSpaces` refuses to delete the last remaining Space (allowing local state to revive it remotely) and displays a Yes/No confirmation prompt (`zen-workspaces-remote-delete-title` / `body`) before calling `removeWorkspace`. (`src/zen/sync/ZenSpacesSyncApplier.sys.mjs:375-419`)
B10. Playing first-sync visual feedback → the first time an incoming batch applies to a profile (`zen.spaces-sync.first-sync-animation-shown === false`), sets the pref to `true` and triggers `win.gZenStartup.playWindowSweepAnimation()`. (`src/zen/sync/ZenSpacesSyncApplier.sys.mjs:40,205-211`)
B11. Leaving unknown future record kinds untouched → incoming records with an unrecognized `cleartext.kind` are skipped without failing or calling `noteApplied`, preserving forward compatibility. (`src/zen/sync/ZenSpacesSyncApplier.sys.mjs:123-125`)
B12. Syncing Zen preferences → 18 `services.sync.prefs.sync.*` flags in `prefs/zen/sync.yaml` opt Zen's UI, URL bar, Space, Glance, Ctrl+Tab, and normal-tabs sync prefs into preference syncing. (`prefs/zen/sync.yaml:15-74`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `services.sync.engine.spaces` | `true` (Twilight) / `false` (release) | Enables Spaces/Folders/Tabs/Containers/Splits sync engine (`prefs/zen/sync.yaml:5-7`). |
| `zen.spaces-sync.normal-tabs` | `false` | Includes unpinned normal tabs (and their splits) in Spaces sync (`prefs/zen/sync.yaml:12-13`). |
| `zen.spaces-sync.debug` | `false` | Enables verbose `ZenSpacesSync:` console debug logging (`prefs/zen/sync.yaml:9-10`, `src/zen/sync/ZenSpacesSyncModel.sys.mjs:18-43`). |
| `zen.spaces-sync.first-sync-animation-shown` | `false` | Tracks whether the one-time first-sync window sweep animation has played (`src/zen/sync/ZenSpacesSyncApplier.sys.mjs:40,206-210`). |
| `services.sync.prefs.sync.zen.*` (17 prefs) & `services.sync.prefs.sync.browser.urlbar.shortcuts.workspaces` | `true` | Opts Zen prefs (normal-tabs sync, tab behavior, ctrl-tab, urlbar behavior/quick-actions/workspaces, wrap-around, separate-essentials, glance, view indicators) into prefs sync (`prefs/zen/sync.yaml:15-74`). |

## Shortcuts

| Action | macOS | Windows/Linux | Source |
| --- | --- | --- | --- |
| *(None specific to device sync; triggered automatically or via Settings → General → Sync Now)* | — | — | `src/zen/sync/` |

## Visual values

- Sync engine toggles appear inside Settings (`#zen-settings-sync-dialog`) and `about:preferences#sync` (`zenSyncWorkspaces` toggle + nested `zenSyncNormalTabs` checkbox visible only when Spaces sync is enabled) (`src/zen/settings/sync-dialog.inc.xhtml:28-59`, `src/browser/components/preferences/config/account-sync-mjs.patch:26-65`).
- No dedicated stylesheet in `src/zen/sync/`.

## Motion

- First-sync sweep: `win.gZenStartup.playWindowSweepAnimation()` plays once when the first incoming sync batch lands on a profile (`src/zen/sync/ZenSpacesSyncApplier.sys.mjs:205-211`).
- Tab removal from remote tombstone uses `animate: true`; tab creation passes `skipAnimation: true` and runs under `gZenFolders._sessionRestoring = true` to stay visually silent (`src/zen/sync/ZenSpacesSyncApplier.sys.mjs:165,566,802`).

## Platform differences

- None platform-specific; sync model, digesting, container GUID mapping, and batch application behave identically on macOS, Windows, and Linux.

## Firefox dependencies

- **Mozilla Sync / Weave (`SyncEngine`, `Store`, `Tracker`, `CryptoWrapper`) & FxA (`UIState`)** (`src/zen/sync/ZenSpacesSync.sys.mjs:5-11`, `src/services/sync/modules/service-sys-mjs.patch`) → Open Desktop uses **Open Sync** (`docs/sync.md`, zero-knowledge end-to-end encrypted self-hosted/Open Accounts sync per `docs/desktop/GOAL.md:14`) implementing the same 6 record types (`container`, `space`, `tab`, `folder`, `split`, `layout`), SHA-256 snapshot diffing, skew-window protection, and dependency-ordered batch applier.
- **Firefox `ContextualIdentityService`** → Open Desktop Container registry with deterministic `builtin-1`..`builtin-4` mapping and UUID mapping for custom containers.
- **`SessionStore` / `SessionSaver` / `TabStateCache` & `ZenWindowSync`** → Open Desktop session manager + multi-window Tab Identity sync layer, creating unloaded Tab Identities without instantiating `WebContents` on sync apply.
- **`nsICryptoHash` (SHA-256) & `JSONFile`** → Chromium `crypto::SHA256HashString` + `base::ImportantFileWriter` JSON store.

## Parity scenarios

- DEVICE_SYNC-S1: Create a Space, a nested Folder, a pinned tab (with static label and `data:` icon), an Essential, and a Split View on profile A → project sync records → verify all 6 record kinds (`container`, `space`, `tab`, `folder`, `split`, `layout`) serialize with canonical SHA-256 digests and `moz-remote-image:` icons unwrap to `data:`.
- DEVICE_SYNC-S2: Apply an incoming batch containing a new Space referencing `builtin-2` (Work) on a profile lacking built-in containers → `builtin-2` container is synthesized, Space and its lazy unloaded pinned tabs/folders/splits materialize in exact relative order, and no outgoing tombstones appear before the next session collection (apply-skew guard).
- DEVICE_SYNC-S3: With `spaces-sync.normal-tabs=false`, apply an incoming batch with a normal tab (`pinned=false`) → normal tab is ignored and unacknowledged; toggle `spaces-sync.normal-tabs=true` and re-apply → normal tab materializes in order; toggle back to `false` → normal tab is held back (not tombstoned).
- DEVICE_SYNC-S4: Apply a remote folder tombstone → folder and its synced contents are removed cleanly across windows.
- DEVICE_SYNC-S5: Apply a remote Space tombstone when only 1 Space exists → Space is NOT deleted; with 2 Spaces, applying a Space tombstone triggers confirmation and removes the Space only when confirmed.
