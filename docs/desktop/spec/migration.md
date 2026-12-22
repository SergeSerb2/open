# Migration

Source dirs: `src/zen/migration/`, `src/browser/components/migration/`, `prefs/zen/migration.yaml`. Zen tests: 3 files (see [../zen-browser-tests.md#area-migration](../zen-browser-tests.md#area-migration)).

## Behaviors

B1. Registering browser migrators → replaces Firefox's `ArcProfileMigrator` with Zen's `ArcProfileMigrator`, registers `DiaProfileMigrator` (`key = "dia"`, enabled by `browser.migrate.dia.enabled = true`), adds a `ZEN_SPACES` (`0x0400`) migration resource type, and maps default-browser display names `"Arc"` → `"arc"` and `"Dia"` → `"dia"`. (`src/browser/components/migration/MigrationUtils-sys-mjs.patch:16-50`, `src/zen/migration/ZenProfileMigrators.sys.mjs:96-179`, `prefs/zen/migration.yaml:5-6`)
B2. Listing profiles for multi-profile Chromium browsers (`ArcProfileMigrator` and `DiaProfileMigrator` wrapped with `withAllProfiles`) → when 2 or more source profiles exist, prepends a synthetic `"All profiles"` entry (`id = "zen-all-profiles"`) whose `getResources` aggregates resources across all profiles by type and sums `lastImportedSpaceCount` for `ZEN_SPACES`. (`src/zen/migration/ZenProfileMigrators.sys.mjs:23-86`)
B3. Parsing Arc's `StorableSidebar.json` (`parseArcSidebar`) → reads Swift alternating `[key, value]` arrays from `sidebar.containers`, processes only `global` entries (skipping `littleBrowser` Little Arc sidebars), converts `topAppsContainerIDs` into `favorites` (flattened across folders, tagged with profile directory), and converts each `spaces` entry's `"pinned"` container into a Space plan containing title (`title`, `"Personal"` for `thebrowser.company.defaultPersonalSpaceID`, or `"Space N"`), emoji icon (`emoji_v2` or Unicode code point `emoji`), theme, and nested tabs/folders (flattening `splitView` wrappers and keeping only `http:`, `https:`, `file:`, `ftp:` URLs, up to `kMaxTreeDepth = 32`); marks tabs whose `item.title` differs from `savedTitle` as `renamed: true`. (`src/zen/migration/ZenMigrationUtils.sys.mjs:37-137,297-394`)
B4. Converting Arc Space themes (`arcSpaceTheme` + `spaceThemeFromArc`) → extracts up to `3` deduplicated non-transparent RGB colors from `blendedSingleColor`, `blendedGradient`, or fallback tree traversal, maps `intensityFactor` onto Zen's opacity range (`[0.3, 0.8]` on macOS, `[0.25, 0.8]` on Windows/Linux; default `0.5`), quantizes `noiseFactor` to `1/16` steps capped at `15/16` (default `0`), and maps overlay grain (`grain`, `sand`, `denim`, `tweed`, defaulting to `grain`). (`src/zen/migration/ZenMigrationUtils.sys.mjs:43-52,144-255`)
B5. Filtering Arc sidebar by profile and creating Containers → `filterArcPlan` keeps only favorites and Spaces matching the chosen profile directory; non-`"Default"` Arc profiles get a dedicated Container via `containerIdForArcProfile` (reusing an existing Container with the same label, or creating one with `"fingerprint"` icon cycling through `blue`, `turquoise`, `green`, `yellow`, `orange`, `red`, `pink`, `purple`). (`src/zen/migration/ZenMigrationUtils.sys.mjs:54-64,403-439`)
B6. Applying an Arc sidebar plan (`applyArcSidebar`) → adds favorites as lazy (unloaded) Essentials tabs via `addToEssentials` (overflowing any excess into pinned tabs of the first imported Space, or active Space if none); reuses the active untouched Space (no pinned tabs/groups) for the first non-container Space instead of leaving an empty Space behind; creates collapsed Folders (flattening folders deeper than `zen.folders.max-subfolders`, default `5`); pins unloaded tabs (`createLazyBrowser: true`, `skipRoute: true`) with `_zenPinnedInitialState` and `zenStaticLabel` (when renamed); re-reads `StorableSidebar.json` at migration time to pick up changes made while the wizard was open; updates `lastImportedSpaceCount` for the wizard completion summary. (`src/zen/migration/ZenMigrationUtils.sys.mjs:451-495,602-727`, `src/zen/migration/ZenProfileMigrators.sys.mjs:131-154`, `src/browser/components/migration/MigrationWizardParent-sys-mjs.patch:25-32`)
B7. Importing bookmarks from any browser (`MigrationUtils.insertManyBookmarksWrapper` → `ZenMigrationUtils.onBookmarksImported`) → when `zen.migration.bookmarks-as-pinned-folders` is true, keeps loose bookmarks in Places only, converts top-level bookmark folders (dropping empty folders and non-importable schemes such as `javascript:`) into collapsed pinned Folders of unloaded pinned tabs in the active Space, bounded by `zen.migration.bookmarks-as-pinned-folders.max-tabs` (default `250`). (`src/browser/components/migration/MigrationUtils-sys-mjs.patch:56`, `src/zen/migration/ZenMigrationUtils.sys.mjs:503-591`, `src/zen/tests/migration/browser_bookmark_folders.js:36-152`)
B8. Opening the Migration Wizard with preselected `migratorKey` and optional `profileId` → passes both through `MigrationDialog` → `MigrationWizard:RequestState` → `MigrationWizardChild` to select the matching `panel-item[key]` and `profile.id` (falling back to the first item when unknown), with resource checkboxes expanded by default because `browser.migrate.content-modal.import-all.enabled` is `false`; the dropdown `<panel>` uses `nonnative="true"`. (`src/browser/components/migration/content/migration-dialog-window-js.patch:9-13`, `src/browser/components/migration/MigrationWizardChild-sys-mjs.patch:6-52`, `src/browser/components/migration/content/migration-wizard-mjs.patch:54-77`, `prefs/zen/migration.yaml:8-9`, `src/zen/tests/migration/browser_wizard_key.js:42-118`)
B9. Importing from Dia (`DiaProfileMigrator`) → uses Chromium profile migration from `Dia/User Data` with keychain service `"Dia Safe Storage"` / account `"Dia"`; pinned tabs are not imported because Dia stores them encrypted. (`src/zen/migration/ZenProfileMigrators.sys.mjs:158-179`)

### Open: import of a Zen profile

Zen has no such import; this part is Open's own. Code: `zen_profile.cc` (reader), `zen_import.cc` (job), `panels.cc` (steps). Entries: the first-run import step, and Settings > General > Import from another browser.

1. The person chooses the profile. The reader copies `zen-sessions.jsonlz4` (or its newest good backup, or `sessionstore.jsonlz4`), `containers.json`, `prefs.js`, `places.sqlite` and `favicons.sqlite` to a private temporary folder, reads the copies and deletes them.
2. The page shows the counts. The person chooses the sidebar, bookmarks and history.
3. The job adds the items. IDs are made from the source IDs, so a second import finds the same items and skips them. Containers match by name. Bookmark folders match by name, and a page is added once to each folder. A page that History already has does not change.
4. The page shows what was added, what was skipped and why, and what to do for passwords, cookies and extensions.

Limits: 100 Spaces, 1,000 folders, 5,000 tabs, 50,000 bookmarks, 200,000 pages, 90 days of history. Only `http`, `https` and `file` tabs are imported.

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `browser.migrate.dia.enabled` | `true` | Enables Dia browser migrator (`prefs/zen/migration.yaml:5-6`). |
| `browser.migrate.content-modal.import-all.enabled` | `false` | Shows expanded per-resource checkboxes instead of collapsed Import All (`prefs/zen/migration.yaml:8-9`). |
| `zen.migration.bookmarks-as-pinned-folders` | `true` | Mirrors imported bookmark folders as collapsed pinned Folders in the active Space (`prefs/zen/migration.yaml:11-12`). |
| `zen.migration.bookmarks-as-pinned-folders.max-tabs` | `250` | Maximum number of pinned tabs created per bookmark-folder import (`0` = unlimited) (`prefs/zen/migration.yaml:14-15`, `src/zen/migration/ZenMigrationUtils.sys.mjs:589`). |
| `zen.folders.max-subfolders` | `5` | Maximum folder nesting depth; deeper imported folders are flattened into their parent (`src/zen/migration/ZenMigrationUtils.sys.mjs:33-34,667`). |

## Shortcuts

| Action | macOS | Windows/Linux | Source |
| --- | --- | --- | --- |
| *(None specific to migration; accessed via File menu, Welcome onboarding, or Settings)* | — | — | `src/zen/migration/` |

## Visual values

- Dia brand icon: `chrome://browser/content/zen-images/migration/dia.png` (`src/zen/migration/ZenProfileMigrators.sys.mjs:173`).
- Migration wizard UI reuses Firefox's `migration-wizard` component with an added `ZEN_SPACES` checkbox (`#zen-spaces`) and progress row (`[data-resource-type="ZEN_SPACES"]`), and `nonnative="true"` on the browser-profile selector `<panel>` (`src/browser/components/migration/content/migration-wizard-mjs.patch:9-24,55`).
- Imported Space theme opacity range: `[0.3, 0.8]` on macOS, `[0.25, 0.8]` on Windows/Linux; texture granularity `1/16` up to `15/16` (`src/zen/migration/ZenMigrationUtils.sys.mjs:43-44,244-253`).

## Motion

- No dedicated animations in `src/zen/migration/`; tab creation explicitly passes `skipAnimation: true` so bulk imports do not animate individual tabs (`src/zen/migration/ZenMigrationUtils.sys.mjs:704`).

## Platform differences

- **macOS**:
  - Arc and Dia migrators are registered (`platforms: ["macosx", "win"]`) (`src/browser/components/migration/MigrationUtils-sys-mjs.patch:20,29`).
  - Dia user data path: `~/Library/Application Support/Dia/User Data`; Keychain uses `"Dia Safe Storage"` / `"Dia"` (`src/browser/components/migration/ChromeMigrationUtils-sys-mjs.patch:26`, `src/zen/migration/ZenProfileMigrators.sys.mjs:177-178`).
  - Minimum Space theme opacity from Arc intensity is `0.3` (`ZenMigrationUtils.sys.mjs:43`).
- **Windows**:
  - Arc and Dia migrators are registered (`platforms: ["macosx", "win"]`).
  - Dia user data path: `%LOCALAPPDATA%\Packages\TheBrowserCompany.Dia_*\LocalCache\Local\Dia\User Data` (`src/browser/components/migration/ChromeMigrationUtils-sys-mjs.patch:8-18`).
  - Minimum Space theme opacity is `0.25` (`ZenMigrationUtils.sys.mjs:43`).
- **Linux**:
  - Neither Arc nor Dia migrator is registered (`platforms: ["macosx", "win"]`). Bookmark-folder-to-pinned-folders migration and standard Chromium/Firefox migrators still apply.
  - Minimum Space theme opacity is `0.25` (`ZenMigrationUtils.sys.mjs:43`).

## Firefox dependencies

- **`MigrationUtils` / `ChromeProfileMigrator` / `MigrationWizard` web component** (`src/browser/components/migration/`) → Chromium `importer::ImporterList` / `ExternalProcessImporterHost` + Open Desktop Import Wizard UI (supporting Chrome, Safari, Firefox, Edge, Brave, Vivaldi, Opera, Arc, Dia, and Zen 1.26b as an additional source per `docs/desktop/GOAL.md:15`).
- **`PlacesUtils.bookmarks.insertTree` hook** (`MigrationUtils-sys-mjs.patch:56`) → Chromium `bookmarks::BookmarkModel` post-import hook invoking Open Desktop's bookmark-folder-to-pinned-folder converter.
- **`ContextualIdentityService` & lazy `gBrowser.addTrustedTab({ createLazyBrowser: true })`** (`ZenMigrationUtils.sys.mjs:421-439,699-718`) → Open Desktop Container registry and unloaded Tab Identity creation (storing pinned URL, title, and static label without instantiating a `WebContents`).

## Parity scenarios

- MIGRATION-S1: Supply a fixture Arc `StorableSidebar.json` containing 2 profiles (Default + custom Work), 2 Spaces (with emoji, gradient theme, renamed pinned tab, nested folder, splitView, and `javascript:` URL), favorites, and a `littleBrowser` entry → run Arc import for `"All profiles"` → Essentials receive favorites, Work Space gets a new Container, untouched active Space is reused for first Default Space, renamed tab keeps static label, folders start collapsed, all imported tabs are unloaded (`loaded=false`), `littleBrowser` and `javascript:` entries are skipped, and Space count matches `2`.
- MIGRATION-S2: Import a bookmark tree containing loose bookmarks, an empty folder, and a nested folder (`Reading` → `Deeper`) with `bookmarks-as-pinned-folders=true` → loose bookmarks remain in bookmarks only, `Reading` and `Deeper` appear as collapsed pinned Folders in active Space with unloaded pinned tabs; repeat with `max-tabs=1` → only 1 pinned tab is created.
- MIGRATION-S3: Set `bookmarks-as-pinned-folders=false` and import the same bookmark tree → zero pinned Folders are created in the sidebar while bookmarks still import.
- MIGRATION-S4: Open the Import Wizard with `migratorKey` and `profileId` → wizard opens on selection page with that browser/profile selected and individual resource checkboxes already expanded; passing an unknown `migratorKey` falls back to the first available browser.
