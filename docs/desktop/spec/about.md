# About

Source dirs: `src/zen/about/`. Zen tests: 1 file (see ../zen-browser-tests.md#area-about).

Note: User-visible branding, URLs, and engine strings in Open Desktop replace Zen/Firefox text with Open Desktop's own identity (Twist balloon mark, DECISIONS 41, Open Desktop name, Chromium engine version, Open Desktop links) per `docs/desktop/GOAL.md` and `AGENTS.md`.

## Behaviors

B1. Single-instance About dialog window (`windowtype="Browser:About"`, `role="dialog"`) → opening About focuses/reuses any existing About dialog window rather than opening a second window. Pressing `Escape` (`zen-about-escape-key`) closes the dialog. (`src/zen/about/zen-about.inc.xhtml:10-16`, `src/zen/about/zen-about.inc.xhtml:67-69`, `src/zen/about/zen-about.js:39-41`, `src/zen/tests/about/browser_about_dialog.js:72-77`, `src/zen/tests/about/browser_about_dialog.js:183-189`)
B2. Version & engine display → displays app logo (`80×80`), app name heading, formatted display version + architecture (`64-bit`/`32-bit` for `x86`/`x86-64`, raw `arch` otherwise; rolling builds containing `"t"` include ISO build date `YYYY-MM-DD`), and underlying engine version line (Chromium version in Open Desktop). (`src/zen/about/zen-about.js:50-97`, `src/zen/about/zen-about.inc.xhtml:32-38`)
B3. Click-to-copy build info → clicking `#zen-about-version` (when text selection is collapsed) or pressing `Enter`/`Space` while focused copies a 4-line plain-text summary (`<App> <version> (<arch>)`, `<Engine> <version>`, `Build ID <id>`, `<OS> <version>`) to the clipboard and reveals `#zen-about-copied` for `1500ms` (`kCopiedHintMs`). (`src/zen/about/zen-about.js:24`, `src/zen/about/zen-about.js:98-132`)
B4. External & internal links → displays community link, release notes (removed if `app.releaseNotesURL.aboutDialog` is missing or `about:blank`), donate, report issue, license (`about:license`), rights (`about:rights`), and privacy policy. Clicking any `<a href>` with primary button intercepts navigation and opens the URL in a new tab of a browser window (`openTrustedLinkIn(url, "tab")`) instead of navigating the About dialog itself. (`src/zen/about/zen-about.js:134-178`, `src/zen/about/zen-about.inc.xhtml:48-64`, `src/zen/tests/about/browser_about_dialog.js:79-118`)
B5. Live update status row (`#zen-about-update`) → hidden when updater is unavailable (`!MOZ_UPDATER` or `STATUS.NO_UPDATER`). Otherwise checks on open and maps updater states onto `data-state` (`never-checked`, `checking`, `downloading`, `applying`, `ready`, `up-to-date`, `available`, `failed`, `blocked`, `restarting`):
- `CHECKING` holds for at least `1500ms` (`kCheckingMinDisplayMs`) before transitioning to `up-to-date` so the spinner does not flash imperceptibly.
- `DOWNLOADING` displays formatted transfer progress (`DownloadUtils.getTransferTotal`).
- `DOWNLOAD_AND_INSTALL`, `READY_FOR_RESTART`, and `MANUAL_UPDATE` mark `#zen-about-update-button` with `.primary` and auto-focus it so `Enter` triggers the action.
- `DOWNLOAD_FAILED` and `INTERNAL_ERROR` show a secondary manual-download button; `CHECKING_FAILED` shows a secondary try-again button.
- `restartToUpdate()` checks `quit-application-requested` ("restart") and reverts to `READY_FOR_RESTART` if vetoed, preserving safe-mode restarts. (`src/zen/about/zen-about.js:23`, `src/zen/about/zen-about.js:180-411`, `src/zen/tests/about/browser_about_dialog.js:120-181`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `app.releaseNotesURL.aboutDialog` | Build-configured URL | Formatted into `#zen-about-release-notes`; link is omitted if unset or `about:blank` (`src/zen/about/zen-about.js:134-143`, `src/zen/about/zen-about.js:154-160`). |
| `app.update.url.manual` | Build-configured URL | Target URL for manual download buttons on `MANUAL_UPDATE`, `DOWNLOAD_FAILED`, and `INTERNAL_ERROR` (`src/zen/about/zen-about.js:145-151`, `src/zen/about/zen-about.js:331`). |

## Shortcuts

| Action | macOS | Windows/Linux | Source |
| --- | --- | --- | --- |
| Close About dialog | `Escape` | `Escape` | `src/zen/about/zen-about.inc.xhtml:68`, `src/zen/about/zen-about.js:39-41` |
| Copy build info (when version focused) | `Enter` / `Space` | `Enter` / `Space` | `src/zen/about/zen-about.js:104-109` |

## Visual values

- Window dimensions: fixed width `280px` (`--zen-about-width`, `min-width`/`max-width: 280px`), `#zen-about-content` padding `18px 24px 10px`, `gap: 2px`, centered column layout (`src/zen/about/zen-about.css:8`, `src/zen/about/zen-about.css:24-38`).
- Colors: text `light-dark(#1c1c1e, #f2f2f4)`, muted `light-dark(rgba(28, 28, 30, 0.6), rgba(242, 242, 244, 0.6))`, button bg `light-dark(rgba(0,0,0,0.06), rgba(255,255,255,0.1))` (hover `0.1` / `0.16`), primary button `light-dark(#1c1c1e, #e8e8ea)` with text `light-dark(#ffffff, #1c1c1e)` (hover `opacity: 0.9`), success icon `light-dark(#2e9e44, #4ad466)`, warning icon `light-dark(#c47a00, #f0b429)`, link `-moz-nativehyperlinktext`, dialog bg `-moz-Dialog` (`src/zen/about/zen-about.css:9-21`, `src/zen/about/zen-about.css:135-197`, `src/zen/common/styles/zen-tokens.css:147`).
- Logo & typography: logo `80px × 80px` (`margin-bottom: 8px`), app name `1.25em` bold (`margin-bottom: 4px`), copied badge `0.9em` medium `AccentColor`, footer `gap: 18px; margin-top: 10px`, community `line-height: 1.4` (`src/zen/about/zen-about.css:40-55`, `src/zen/about/zen-about.css:77-86`, `src/zen/about/zen-about.css:236-251`).
- Update section: `min-height: 44px; margin-top: 8px; gap: 6px`, button `padding: 3px 10px; border-radius: 6px`, status icon `var(--size-item-small)` (`loading.svg`, `check.svg`, `sparkles.svg`, `reload.svg`, `warning.svg`); links separated by inline-block `"·"` (`src/zen/about/zen-about.css:88-234`).

## Motion

- Update button hover & press: `transition: background 0.1s, transform 0.1s`, `:active` scales to `0.97`; disabled under `prefers-reduced-motion: reduce` (`src/zen/about/zen-about.css:169-179`, `src/zen/about/zen-about.css:253-257`).

## Platform differences

- macOS: omits the explicit `data-l10n-id="zen-about-dialog-title"` window title (standard macOS About sheet style) and includes `macWindow.inc.xhtml` for the macOS menu bar (`src/zen/about/zen-about.inc.xhtml:12-21`).
- Windows/Linux: displays the localized window title and includes `utilityOverlay.js` (`src/zen/about/zen-about.inc.xhtml:12-21`).

## Firefox dependencies

- XUL `Browser:About` dialog window (`chrome://browser/content/aboutDialog.xhtml`) (`src/zen/about/zen-about.inc.xhtml:8-16`) → Chromium equivalent: a dedicated singleton `views::Widget` / WebUI modal or frameless native dialog window (`280px` wide) hosting Open Desktop's About UI (guess).
- `AppUpdater` + `nsIApplicationUpdateService` (`src/zen/about/zen-about.js:9`, `src/zen/about/zen-about.js:180-259`) → Chromium equivalent: Open Desktop's Sparkle (macOS) / Omaha or updater service (Windows/Linux) reporting the same state machine (`checking`, `downloading`, `ready`, `up-to-date`, `failed`, `blocked`) (guess).

## Parity scenarios

- ABOUT-S1: Open About dialog via automation socket → assert single dialog window (`width == 280px`), displays Open Desktop name/version/arch and Chromium engine version (no "Zen" or "Firefox" branding); invoke open About again → assert window count stays `1`. Optional capture: About dialog in light and dark mode.
- ABOUT-S2: Click version button in About dialog → assert clipboard contains 4-line build info and `#zen-about-copied` becomes visible then hides after `1500ms`.
- ABOUT-S3: Click a link in About dialog (e.g. license) → assert link opens in a browser tab while About dialog remains open on its own page.
- ABOUT-S4: Drive updater states (`CHECKING`, `DOWNLOADING`, `READY_FOR_RESTART`, `DOWNLOAD_FAILED`, `NO_UPDATES_FOUND`, `NO_UPDATER`) → assert `data-state`, button visibility/primary focus, minimum `1500ms` checking hold, and hidden state when no updater exists.
- ABOUT-S5: Press `Escape` while About dialog is focused → assert dialog closes cleanly.
