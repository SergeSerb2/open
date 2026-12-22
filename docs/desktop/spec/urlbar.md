# Address bar

Source dirs: `src/zen/urlbar/`, `src/zen/common/styles/zen-omnibox.css`, `src/browser/components/urlbar/`, `src/browser/themes/shared/urlbar-css.patch`, `src/browser/themes/shared/urlbar/view-proton-css.patch`, `prefs/zen/zen-urlbar.yaml`, `prefs/firefox/urlbar.yaml`. Zen tests: 6 files (see [../zen-browser-tests.md#area-urlbar](../zen-browser-tests.md#area-urlbar); related command/workspace provider tests: 2 files at [../zen-browser-tests.md#area-ub-actions](../zen-browser-tests.md#area-ub-actions)).

## Where Open differs (decision 22)

This file describes the reference browser. Open has one centered command bar for
Cmd/Ctrl+T and Cmd/Ctrl+L; a click on the address pill keeps the anchored edit.
Open does not implement B6 (`float`), B17, B21, B22 and B25, or the prefs
`zen.urlbar.behavior`, `zen.urlbar.show-pinned`, `zen.urlbar.show-sponsored`,
`zen.urlbar.hide-one-offs`, `browser.urlbar.shortcuts.workspaces` and
`zen.theme.acrylic-urlbar`. The search mode glow is gone too. The bar's own rules
are in `Desktop/webui/overlays/README.md`.

## Behaviors

B1. Opening a new tab without a URL, without clipboard search, and with `where === "tab"` while `zen.urlbar.replace-newtab` is enabled and welcome onboarding is inactive → opens the floating address bar with `zen-newtab="true"`, marks `#tabs-newtab-button` with `in-urlbar="true"`, clears `_visuallySelected` on the current tab, and restores the last unsubmitted query if within the clear timer. (`src/zen/urlbar/ZenUrlbarController.mjs:191-269`)
B2. Triggering new tab (`Cmd/Ctrl+T`) while the address bar is already open in `zen-newtab` mode → toggles it closed instead of opening a second session. (`src/zen/urlbar/ZenUrlbarController.mjs:224-233`)
B3. Closing a `zen-newtab` address bar session without switching tabs → saves the untrimmed input into `#lastSearch` and schedules clearing it after `zen.urlbar.wait-to-clear` (default 45,000 ms); switching tabs clears `#lastSearch` immediately. (`src/zen/urlbar/ZenUrlbarController.mjs:342-353`, `prefs/zen/zen-urlbar.yaml:17-18`)
B4. Rapidly reopening a new `zen-newtab` session before the deferred close callback of an earlier session runs → each `handleNewTab` increments a monotonic `closeSeq` token; only the current owner (`isOwner(closeSeq)`) removes `zen-newtab`, restores the previous tab's `_visuallySelected`, reverts the input, and closes the popup, and `ZenURLBarClosed` carries `detail.closeSeq` for matching. (`src/zen/urlbar/ZenUrlbarController.mjs:201-202`, `src/zen/urlbar/ZenUrlbarController.mjs:280-285`, `src/zen/urlbar/ZenUrlbarController.mjs:322-403`)
B5. Submitting a navigation while `zen-newtab` is active or while the selected tab is the empty placeholder tab (`zen-empty-tab`) → forces `where = "tab"` (reusing empty tabs when `zen-newtab` is set). (`src/browser/components/urlbar/content/UrlbarChildController-mjs.patch:26-44`)
B6. Opening the address bar popover → enters floating mode (`zen-floating-urlbar="true"`) whenever `zen.urlbar.behavior` is `"float"`, whenever `zen.urlbar.behavior` is `"floating-on-type"` and the bar was not focused via mousedown (e.g., `Cmd/Ctrl+L` or `Cmd/Ctrl+T`), or unconditionally in DOM fullscreen (`inDOMFullscreen`) and Little Open (`zen-little-window`). (`src/browser/components/urlbar/content/UrlbarInputBase-mjs.patch:217-250`)
B7. Clicking the address bar in default `"floating-on-type"` mode → focuses and expands inline without `zen-floating-urlbar`; pressing `Cmd/Ctrl+L` focuses and selects the entire URL (`0..length`) in floating mode. (`src/browser/components/urlbar/content/UrlbarInputBase-mjs.patch:244-249`, `src/browser/components/urlbar/content/UrlbarInputBase-mjs.patch:582-585`, `src/zen/tests/urlbar/browser_floating_urlbar.js:10-58`)
B8. Opening the floating address bar or resizing the window → positions it horizontally centered (`left: 50%; translate: -50% 0%`), sets `--zen-urlbar-width` to `min(window.innerWidth / 1.5, 750)px`, and vertically centers `--zen-urlbar-top` as `window.innerHeight / 2 - max(333, bounds.height) / 2`. (`src/zen/common/modules/ZenUIManager.mjs:13-14`, `src/zen/common/modules/ZenUIManager.mjs:380-392`, `src/zen/common/styles/zen-omnibox.css:475-484`)
B9. Clicking or focusing a trimmed URL in the address bar → untrims it to the full URL; dragging with the mouse in double-toolbar mode keeps the user's partial text selection intact. (`src/browser/components/urlbar/content/UrlbarInputBase-mjs.patch:582-585`, `src/zen/tests/urlbar/browser_issue_7385.js:10-32`)
B10. Displaying an idle (non-expanded) URL in single-toolbar mode (when `zen.urlbar.show-domain-only-in-sidebar` is true) or in Little Open → strips trailing slash, `https://` scheme, path (keeping only the host), and leading `www.`; when expanded (`breakout-extend`), returns the full URL without Zen domain-only trimming. (`src/zen/urlbar/ZenUrlbarController.mjs:492-508`)
B11. Formatting a long subdomain in single-toolbar domain-only mode → sets `inputField.scrollLeft` to keep the end of the domain visible, compensating for toolbar button width difference. (`src/browser/components/urlbar/UrlbarValueFormatter-sys-mjs.patch:8-20`)
B12. Blurring the address bar in single-toolbar mode (or when empty or in search mode) → reverts the typed text back to the current tab's URL and moves focus back to the selected browser; in double-toolbar mode, non-empty typed text is retained on blur. (`src/browser/components/urlbar/content/UrlbarInputBase-mjs.patch:270-289`, `src/zen/tests/urlbar/browser_single_toolbar_blur_revert.js:26-82`)
B13. Switching focus away from the browser window while the address bar input is focused → keeps the address bar popup open because `browser.urlbar.closeOnWindowBlur` defaults to `false`. (`prefs/firefox/urlbar.yaml:58-59`, `src/browser/components/urlbar/content/UrlbarInputBase-mjs.patch:543-548`, `src/browser/components/urlbar/content/UrlbarView-mjs.patch:46-53`)
B14. Opening the address bar when the selected tab is valid → defers clearing `pageproxystate` to `"invalid"` and records `had-proxystate`; closing restores `pageproxystate="valid"` if `had-proxystate` was true. (`src/zen/urlbar/ZenUrlbarController.mjs:409-424`)
B15. Navigating to a URL on a different host from a pinned tab when `zen.tabs.open-pinned-in-new-tab` is enabled → overrides `where === "current"` to `"tab"` so the pinned tab stays on its domain. (`src/zen/urlbar/ZenUrlbarController.mjs:510-541`, `src/browser/components/urlbar/content/UrlbarInputBase-mjs.patch:494-498`)
B16. Pressing `Tab` inside an empty expanded address bar (with no Ctrl/Alt/Shift modifiers) → toggles Zen Commands search mode (`RESULT_SOURCE.ZEN_ACTIONS`, `isPreview: true`) and starts a query without autofill. (`src/browser/components/urlbar/content/UrlbarChildController-mjs.patch:17-19`, `src/zen/urlbar/ZenUrlbarController.mjs:458-481`)
B17. Typing the backtick Space restrict token (`` ` ``) followed by space and a query → enters Space search mode (`RESULT_SOURCE.WORKSPACES`, entry `"typed"`), strips the token, and lists matching non-active Spaces from `ZenUrlbarProviderGlobalActions`. (`src/browser/components/urlbar/content/UrlbarShared-mjs.patch:9-59`, `src/zen/urlbar/ZenUBActionsProvider.sys.mjs:161-204`, `src/zen/tests/ub-actions/browser_workspace_restrict_search.js:71-143`)
B18. Typing a non-URL query longer than 2 characters (when `zen.urlbar.suggestions.quick-actions` is true) or searching in `ZEN_ACTIONS` mode → fuzzy-matches built-in commands (36 commands in `ZenUBGlobalActions.sys.mjs`), other Spaces, and active non-system extensions with browser actions; exact matches score `1_000_000`, prefix matches `100_000 + queryLen`, and VS Code-style fuzzy matches require `> 92` (unprefixed, max 5 results) or `> 30` (prefixed, unlimited up to 99 results). (`src/zen/urlbar/ZenUBActionsProvider.sys.mjs:19-29`, `src/zen/urlbar/ZenUBActionsProvider.sys.mjs:161-350`, `src/zen/urlbar/ZenUBGlobalActions.sys.mjs:36-350`, `src/browser/components/urlbar/content/UrlbarInputBase-mjs.patch:634-638`)
B19. Executing or ignoring command suggestions in the address bar → `ZenUrlbarResultsLearner` persists integer scores in `[-5, +5]` inside pref `zen.urlbar.suggestions-learner` (incrementing the executed command and decrementing seen-but-unused commands); positive-score commands become heuristic results, negative-score commands are pushed down by `abs(score)`, and prefixed queries of length `< 2` do not update scores. (`src/zen/urlbar/ZenUBResultsLearner.sys.mjs:12-117`, `src/zen/urlbar/ZenUBActionsProvider.sys.mjs:398-435`, `src/zen/urlbar/ZenUBActionsProvider.sys.mjs:545-558`)
B20. Typing a query in a non-private window with open-tab suggestions enabled → `ZenUrlbarProviderSidebar` searches saved sidebar folders (excluding split-view groups) and active-Space + Essentials tabs (matching `zenStaticLabel` or title, skipping current URL); picking a folder calls `gZenFolders.revealFolder` to expand it and its ancestor folders. (`src/zen/urlbar/ZenUBSidebarProvider.sys.mjs:37-164`, `src/zen/urlbar/ZenUBSidebarProvider.sys.mjs:227-238`, `src/zen/tests/urlbar/browser_sidebar_provider.js:173-221`)
B21. Showing Top Sites in the address bar → filters pinned and sponsored entries independently of `about:newtab` using `zen.urlbar.show-pinned` and `zen.urlbar.show-sponsored`. (`src/browser/components/urlbar/UrlbarProviderTopSites-sys-mjs.patch:10-24`, `src/zen/tests/urlbar/browser_top_sites_shortcuts.js:14-60`)
B22. Showing one-off search engine buttons at the bottom of the address bar → hidden by default via `zen.urlbar.hide-one-offs` (`true`); when disabled, the Spaces local shortcut button appears if `browser.urlbar.shortcuts.workspaces` is `true`. (`src/browser/components/search/SearchOneOffs-sys-mjs.patch:10`, `src/zen/tests/ub-actions/browser_workspace_restrict_search.js:38-68`)
B23. Calling `showNotification({ title, description, buttons })` on the URL bar controller → appends a bottom notification strip (`#zen-urlbar-notification`) inside `#urlbar` with `zen-urlbar-notification="true"`; clicking any button runs its callback, animates the strip out, and refocuses the address bar. (`src/zen/urlbar/ZenUrlbarController.mjs:104-166`)
B24. Holding Shift/Alt/Accel to override a switch-to-tab/action result → suppressed by default unless `zen.urlbar.enable-overrides` is `true`. (`src/browser/components/urlbar/content/UrlbarInputBase-mjs.patch:471-472`, `prefs/zen/zen-urlbar.yaml:34-35`)
B25. Expanding the address bar when `zen.theme.acrylic-urlbar` is active → positions `#zen-urlbar-underlay` (an opaque fixed box at `z-index: -1`) to match `#urlbar`'s bounds via `MutationObserver` and `ResizeObserver` so backdrop blur stays legible over translucent windows. (`src/zen/urlbar/ZenUrlbarController.mjs:60-86`, `src/zen/common/styles/zen-omnibox.css:814-832`)
B26. Navigating results with `Ctrl+N` / `Ctrl+P` → enabled on all platforms (Zen removes the macOS-only guard in `UrlbarChildController`). (`src/browser/components/urlbar/content/UrlbarChildController-mjs.patch:6-13`)
B27. Suppressing tab-to-search results and row wrapping → `UrlbarProviderTabToSearch` always returns false in the muxer, and `#enableOrDisableRowWrap` forces `wrap = false` so rows stay single-line at any width. (`src/browser/components/urlbar/UrlbarMuxerStandard-sys-mjs.patch:17-19`, `src/browser/components/urlbar/content/UrlbarView-mjs.patch:37-40`)
B28. Clicking a tab, menupopup, or `#tabs-newtab-button` while the address bar is open → does not prematurely dismiss the view on mousedown. (`src/browser/components/urlbar/content/UrlbarInputBase-mjs.patch:626-629`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `zen.urlbar.replace-newtab` | `true` | Opens floating address bar instead of a new-tab page (`prefs/zen/zen-urlbar.yaml:5-6`). |
| `zen.urlbar.behavior` | `"floating-on-type"` | Controls expansion mode: `"default"`, `"floating-on-type"`, or `"float"` (`prefs/zen/zen-urlbar.yaml:14-15`). |
| `zen.urlbar.wait-to-clear` | `45000` | Milliseconds to remember an unsubmitted `zen-newtab` query (`prefs/zen/zen-urlbar.yaml:17-18`). |
| `zen.urlbar.show-domain-only-in-sidebar` | `true` | Trims idle single-toolbar URL to bare host without `www.` (`prefs/zen/zen-urlbar.yaml:20-21`). |
| `zen.urlbar.hide-one-offs` | `true` | Hides bottom one-off search buttons in the address bar (`prefs/zen/zen-urlbar.yaml:23-24`). |
| `zen.urlbar.show-protections-icon` | `false` | Shows or hides `#tracking-protection-icon-container` (`prefs/zen/zen-urlbar.yaml:8-9`, `src/zen/common/styles/zen-omnibox.css:507-511`). |
| `zen.urlbar.show-contextual-id` | `false` | Shows or hides container indicator icons inside the address bar (`prefs/zen/zen-urlbar.yaml:11-12`, `src/zen/common/styles/zen-omnibox.css:738-742`). |
| `zen.urlbar.show-sponsored` | `false` | Includes sponsored Top Sites in address bar zero-prefix results (`prefs/zen/zen-urlbar.yaml:27-28`). |
| `zen.urlbar.show-pinned` | `true` (release) / `false` (Twilight) | Includes pinned Top Sites in address bar results (`prefs/zen/zen-urlbar.yaml:30-32`). |
| `zen.urlbar.enable-overrides` | `false` | Allows modifier keys to override switch-to-tab/action results (`prefs/zen/zen-urlbar.yaml:34-35`). |
| `zen.urlbar.single-toolbar-show-copy-url` | `true` | Displays the Copy URL button in single-toolbar address bar (`prefs/zen/zen-urlbar.yaml:37-38`). |
| `zen.urlbar.single-toolbar-show-zoom-button` | `false` | Displays zoom badge in single-toolbar address bar (`prefs/zen/zen-urlbar.yaml:40-41`). |
| `zen.urlbar.show-pip-button` | `false` | Shows Picture-in-Picture icon inside the address bar (`prefs/zen/zen-urlbar.yaml:43-44`). |
| `zen.urlbar.open-on-startup` | `true` | Opens floating address bar on startup when starting on an empty tab (`prefs/zen/zen-urlbar.yaml:46-47`, `src/zen/spaces/ZenSpaceManager.mjs:1115`). |
| `zen.urlbar.suggestions.quick-actions` | `true` | Enables inline command/Space/extension action results while typing (`prefs/zen/zen-urlbar.yaml:51-52`). |
| `zen.urlbar.suggestions-learner` | `"{}"` | JSON map of command IDs to priority scores in `[-5, 5]` (`src/zen/urlbar/ZenUBResultsLearner.sys.mjs:11-29`). |
| `browser.urlbar.shortcuts.workspaces` | `true` | Enables Space restrict shortcut button and token (`prefs/zen/zen-urlbar.yaml:54-55`). |
| `browser.urlbar.closeOnWindowBlur` | `false` | Keeps address bar open when window loses focus (`prefs/firefox/urlbar.yaml:58-59`). |
| `browser.urlbar.trimHttps` | `true` | Trims `https://` in displayed URLs (`prefs/firefox/urlbar.yaml:19-20`). |
| `browser.urlbar.untrimOnUserInteraction.featureGate` | `true` | Restores full URL on focus/copy interaction (`prefs/firefox/urlbar.yaml:22-23`). |
| `browser.urlbar.quickactions.enabled` | `true` | Enables quick actions plumbing (`prefs/firefox/urlbar.yaml:13-14`). |
| `browser.urlbar.clipboard.featureGate` | `true` | Enables clipboard URL suggestion (`prefs/firefox/urlbar.yaml:16-17`). |
| `browser.urlbar.groupLabels.enabled` | `false` | Hides result group headers (`prefs/firefox/urlbar.yaml:47-48`). |
| `browser.urlbar.keepPanelOpenDuringImeComposition` | `true` | Keeps dropdown open during IME composition (`prefs/firefox/urlbar.yaml:50-51`). |
| `browser.urlbar.quicksuggest.enabled` | `false` (locked) | Disables Mozilla Quick Suggest (`prefs/firefox/urlbar.yaml:35-37`). |
| `browser.urlbar.trending.featureGate` | `false` | Disables trending search suggestions (`prefs/firefox/urlbar.yaml:7-8`). |
| `browser.urlbar.weather.featureGate` | `false` | Disables weather suggestions (`prefs/firefox/urlbar.yaml:10-11`). |
| `browser.search.suggest.enabled` | `false` | Disables remote search suggestions by default (`prefs/firefox/urlbar.yaml:29-30`). |
| `browser.urlbar.trustPanel.featureGate` | `false` | Disables Firefox trust panel in favor of Zen Site Data panel (`prefs/firefox/urlbar.yaml:61-62`). |

## Shortcuts

| Action | macOS | Windows/Linux | Source |
| --- | --- | --- | --- |
| Focus address bar (opens floating in `floating-on-type`) | `Cmd+L` / `Cmd+K` / `F6` | `Ctrl+L` / `Alt+D` / `F6` | `src/zen/kbs/ZenKeyboardShortcuts.sys.mjs` (Firefox `Browser:OpenLocation`) |
| Open new tab (floating address bar when `replace-newtab` is true; toggles closed if open) | `Cmd+T` | `Ctrl+T` | `src/zen/urlbar/ZenUrlbarController.mjs:191-233` |
| Toggle Commands search mode (inside empty expanded address bar) | `Tab` | `Tab` | `src/browser/components/urlbar/content/UrlbarChildController-mjs.patch:17-19` |
| Enter Space search mode (inside address bar) | `` ` `` then `Space` | `` ` `` then `Space` | `src/browser/components/urlbar/content/UrlbarShared-mjs.patch:17` |
| Next / previous result (popup open) | `Ctrl+N` / `Ctrl+P`, `Down` / `Up` | `Ctrl+N` / `Ctrl+P`, `Down` / `Up` | `src/browser/components/urlbar/content/UrlbarChildController-mjs.patch:6-13` |
| Copy current URL | `Cmd+Shift+C` | `Ctrl+Shift+C` | `src/browser/base/content/zen-keysets.inc.xhtml:51` |
| Copy current URL as Markdown | `Cmd+Shift+Alt+C` | `Ctrl+Shift+Alt+C` | `src/browser/base/content/zen-keysets.inc.xhtml:52` |

## Visual values

- Container height: `--urlbar-container-height: 48px` default (`src/zen/common/styles/zen-omnibox.css:24`), `52px` expanded in single-toolbar non-floating (`zen-omnibox.css:50`), `62px` when floating (`zen-omnibox.css:471`).
- Floating width & position: `min-width: var(--zen-urlbar-floating-min-width)` (`min(90%, 62rem)`), dynamic width `min(window.innerWidth / 1.5, 750)px`, `left: 50%`, `translate: -50% 0%`, `z-index: 1000` (`src/zen/common/styles/zen-tokens.css:455`, `src/zen/common/styles/zen-omnibox.css:468-484`, `src/zen/common/modules/ZenUIManager.mjs:14,391`).
- Single-toolbar expanded width (non-floating): `--zen-urlbar-single-toolbar-open-width: min(90%, 40rem)` (`src/zen/common/styles/zen-tokens.css:454`, `src/zen/common/styles/zen-omnibox.css:460`).
- Expanded z-order: `z-index: 2` (inline expanded), `z-index: 1000` (floating), `#urlbar-container` `z-index: 1`, `#zen-urlbar-underlay` `z-index: -1` (`src/zen/common/styles/zen-omnibox.css:246,388,469,817`).
- Floating typography: `font-size: 1.15em` on Windows/Linux, `1.5em` on macOS (`src/zen/common/styles/zen-omnibox.css:477-481`). Input box weight: `var(--zen-font-weight-medium)` (overridden to `normal` on Linux when expanded/floating) (`src/zen/common/styles/zen-omnibox.css:129,250-253`).
- Results list: `--urlbarview-results-padding: 12px`, `--urlbarview-row-min-height: 45px`, `--zen-urlbar-results-max-height: 244px`, row padding `10px` block / `8px` inline, `2px solid transparent` block border, title/URL font size `var(--zen-font-size-14)`, URL text color `light-dark(#4a4a4a, #aaaaaa)` (`src/zen/common/styles/zen-omnibox.css:23,33,514-521,641-646,687`, `src/zen/common/styles/zen-tokens.css:456,460`).
- Expanded background & acrylic: base `light-dark(rgb(255, 255, 255), rgb(26 26 26))`; with `zen.theme.acrylic-urlbar` and no reduced transparency: `light-dark(rgba(255, 255, 255, .94), rgba(26, 26, 26, .85))` + `backdrop-filter: blur(40px)`; outline `0.5px solid light-dark(var(--color-black-alpha-20), #4a4a4a)` with offset `0px` (light) / `-1px` (dark); shadow `0 30px 140px -15px light-dark(rgba(0, 0, 0, 0.8), rgba(0, 0, 0, 0.6))` (`src/zen/common/styles/zen-omnibox.css:264-283`, `src/zen/common/styles/zen-tokens.css:447,451`, `src/zen/common/styles/schemes/dark.inc.css:6`, `src/zen/common/styles/schemes/light.inc.css:6`).
- Corner radii: expanded `#urlbar` and `#zen-urlbar-underlay` `var(--zen-border-radius-15)`; non-floating double-toolbar expanded `calc(var(--zen-border-radius-10) * var(--zen-squircle-value))`; icons `8px` (single toolbar) / `6px` (double toolbar); pills/badges `var(--zen-border-radius-4)` (`src/zen/common/styles/zen-omnibox.css:30-31,287,352,551,700,822`).
- Selected row styling: background `color-mix(in srgb, var(--zen-accent-button-background), transparent 40%)`, white text, favicon/shortcut pill background `var(--color-white-alpha-90)` (`src/zen/common/styles/zen-omnibox.css:654-683`, `src/zen/common/styles/zen-tokens.css:444`).
- Search-mode pill (`#urlbar-search-mode-indicator`): full circle radius (`var(--border-radius-circle)`), white text, background `color-mix(in srgb, var(--zen-primary-color) 50%, var(--zen-urlbar-label-tint-color) 50%)` (`src/zen/common/styles/zen-omnibox.css:630-638`, `src/zen/common/styles/zen-tokens.css:443`).
- Notification strip (`#zen-urlbar-notification`): height `56px` (`--zen-urlbar-notification-height`), `padding-inline: var(--zen-space-16)`, `gap: var(--zen-space-12)`, `font-size: var(--zen-font-size-13)`, button radius `var(--zen-border-radius-8)` (`src/zen/common/styles/zen-tokens.css:457`, `src/zen/common/styles/zen-omnibox.css:750-790`).
- Hidden Firefox chrome inside URL bar: `#reader-mode-button`, `.urlbar-go-button`, `#star-button-box`, `#pageActionButton:not([open])`, `#urlbar-revert-button-container`, `#urlbar-search-mode-indicator-close`, `.search-panel-one-offs-header` (`src/zen/common/styles/zen-omnibox.css:449-451,714-717,731-736`, `src/browser/themes/shared/urlbar-css.patch:80-83`).
- Single-toolbar idle hover reveal: `.identity-box-button`, `.urlbar-page-action`, and `.unified-extensions-item` stay `opacity: 0; visibility: collapse` until `#navigator-toolbox[zen-has-implicit-hover="true"]`, popup open, or empty tab (`src/zen/common/styles/zen-omnibox.css:149-172`).

## Motion

- Search mode switch pulse: `scale` `[1, 0.98, 1]` over `0.25s` via `gZenUIManager.motion.animate` on `Zen:UrlbarSearchModeChanged` (skipped if `gReduceMotion` is true). (`src/zen/urlbar/ZenUrlbarController.mjs:428-441`)
- Search mode glow ring: `zen-urlbar-searchmode` CSS `@keyframes` animating `box-shadow` blur from `20px` tinted primary color to `250px` transparent over `1s ease-out forwards` on `#urlbar[breakout-extend][animate-searchmode="true"]::before`, cleared after `1000ms`. (`src/zen/urlbar/ZenUrlbarController.mjs:7,442-450`, `src/zen/common/styles/zen-omnibox.css:290-299`, `src/zen/common/styles/zen-animations.css:72-92`)
- Notification strip enter/exit: `translate` (`0 100%` ↔ `0 0`) over `0.3s cubic-bezier(0.2, 0.8, 0.2, 1)` and `opacity` (`0` ↔ `1`) over `0.3s ease-out`. (`src/zen/common/styles/zen-omnibox.css:759-768`)
- Single-toolbar action buttons reveal/hide: `opacity 0.15s` and `visibility 0s linear 0.15s` (on hide). (`src/zen/common/styles/zen-omnibox.css:159-171`)
- Notification popup box collapse in single-toolbar mode: `transition: all 0.2s` when no popup is showing. (`src/zen/common/styles/zen-omnibox.css:323-327`)
- Selected result scroll: `element.scrollIntoView({ behavior: "smooth", block: "nearest" })`. (`src/browser/components/urlbar/content/UrlbarView-mjs.patch:30`)

## Platform differences

- **macOS**: Floating URL bar uses `font-size: 1.5em` instead of `1.15em` (`src/zen/common/styles/zen-omnibox.css:477-481`). Double-toolbar expanded top offset is `-2px` instead of `-5px` (`src/browser/components/urlbar/content/UrlbarInputBase-mjs.patch:344-346`).
- **Linux**: Expanded/floating URL bar input box uses `font-weight: normal` instead of `var(--zen-font-weight-medium)` (`src/zen/common/styles/zen-omnibox.css:251-253`).
- **Windows / Linux**: Floating URL bar uses `1.15em` font size; double-toolbar expanded top offset is `-5px`; `Ctrl+N`/`Ctrl+P` result navigation works identically to macOS (`src/browser/components/urlbar/content/UrlbarChildController-mjs.patch:6-13`).

## Firefox dependencies

- **Gecko `UrlbarInput` / `UrlbarView` / HTML Popover top-layer API** (`src/browser/components/urlbar/content/UrlbarInputBase-mjs.patch`) → Open Desktop implements the floating and inline omnibox overlay directly in its shared UI layer (Chromium OmniboxController / AutocompleteController backing a centered modal/popover overlay for floating mode and an inline bar for docked mode).
- **`ProvidersManager` & `UrlbarProvider` (`ZenUrlbarProviderGlobalActions`, `ZenUrlbarProviderSidebar`)** (`src/zen/urlbar/ZenUBProvider.sys.mjs`) → Custom Chromium `AutocompleteProvider` subclasses (or UI-layer provider pipeline) querying Open Desktop commands, Spaces, Folders, active tabs, and installed Chrome extensions (`extensions::ExtensionRegistry` + action API) — *guess* on whether providers live in C++ `AutocompleteController` or UI JS layer.
- **`UrlbarProviderTopSites` & `AboutNewTab`** (`src/browser/components/urlbar/UrlbarProviderTopSites-sys-mjs.patch`) → Chromium `history::TopSites` / `MostVisitedSites` filtered by Open Desktop pinned/sponsored prefs.
- **`BrowserUIUtils.trimURL` & `UrlbarValueFormatter`** (`src/zen/urlbar/ZenUrlbarController.mjs:492-508`) → Chromium `url_formatter::FormatUrl` plus Open Desktop's bare-domain formatter for single-toolbar and Little Open views.
- **Gecko `backdrop-filter` + `#zen-urlbar-underlay`** (`src/zen/urlbar/ZenUrlbarController.mjs:60-86`) → Chromium compositor backdrop filter (or Views `Layer::SetBackgroundBlur`) with an opaque backing layer when window transparency is active.

## Parity scenarios

- URLBAR-S1: In default single-toolbar mode, trigger `new_tab` (no URL) → automation state reports address bar open with `floating=true`, `newtab_mode=true`, active tab visually deselected; trigger `new_tab` again → address bar closes and previous tab regains visual selection. Capture point: floating address bar centered over page.
- URLBAR-S2: With `urlbar.behavior="floating-on-type"`, click the inline address bar → state reports `open=true`, `floating=false`; close it, then trigger `focus_location` (`Cmd/Ctrl+L`) → state reports `open=true`, `floating=true`, selection spans full URL.
- URLBAR-S3: In single-toolbar mode, navigate to `https://www.example.com/path/page` and blur address bar → displayed text equals `example.com`; focus address bar → displayed text untrims to `https://www.example.com/path/page`; type `"draft query"` and blur → displayed text reverts to `example.com`. Switch to double-toolbar mode, type `"draft query"`, blur → displayed text remains `"draft query"`.
- URLBAR-S4: Open floating address bar with empty query, send `Tab` → state reports `search_mode="commands"`; type `"close tab"` (with a closed tab in history so `"Reopen Closed Tab"` is also available) → first command result is `"Close Tab"`; press `Enter` → active tab closes.
- URLBAR-S5: Create a second Space named `"Work"`, open address bar, type `` ` Work `` → state reports `search_mode="spaces"`, query stripped to `"Work"`, all results are Space actions with `"Work"` first; press `Enter` → active Space switches to `"Work"`.
- URLBAR-S6: Create a collapsed nested Folder `"Parent" / "Child"` in the active Space, open address bar, type `"Child"` → folder result appears with path `"<Space> / Parent / Child"`; select it → both `"Parent"` and `"Child"` folders expand (`collapsed=false`).
- URLBAR-S7: Open `zen-newtab` address bar, type `"remember me"`, dismiss via `Escape` (not tab switch), reopen `zen-newtab` within 45 s → input pre-populates `"remember me"`; switch tabs and reopen → input is empty.
- URLBAR-S8: Pin a tab on `https://example.com`, set `open-pinned-in-new-tab=true`, navigate via address bar to `https://iana.org` → opens in a new tab while pinned tab stays on `example.com`.
