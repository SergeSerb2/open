# Welcome

Source dirs: `src/zen/welcome/`, `src/zen/common/modules/ZenStartup.mjs`. Zen tests: 1 file (see ../zen-browser-tests.md#area-welcome).

Note: Per `AGENTS.md` and `docs/desktop/GOAL.md`, onboarding and the Welcome experience keep Open's own identity (Twist balloon mark, DECISIONS 41, Open branding, and Chrome Web Store ad blocker equivalent) while matching Zen 1.26b's onboarding flow, layout, and visual quality.

## Open Desktop: the setup inside the balloon

The look is Open's own (DECISIONS 40). The person stands in a hot-air balloon while it fills, answers the questions, lifts off, and the sail below the balloon becomes the browser window. The reference below still sets the questions, their order and their effects.

| Part | Where | What it does |
| --- | --- | --- |
| Steps, choices, effects | `Desktop/src/open/panels.cc` | `Activate`, `Advance`, `Back`. `Land` puts the Essentials and the folder in place below the setup, shows the sidebar there and replies with a picture of the window. The next `Advance` closes the setup. |
| Questions and controls | `Desktop/webui/welcome/welcome.ts`, `import.ts` | Real text and buttons over the scene |
| What stands behind them | `Desktop/webui/welcome/scene.ts` | The live balloon, or still pictures |
| The balloon | `Desktop/webui/lift/` | WebGL2, own code. It knows no question, so other pages can use it. |
| Colors | `Desktop/webui/lift/tokens.ts`, `Desktop/webui/sidebar/tokens.css` | The first has the colors of the cloth, the second those of controls and texts |

- **Type.** The questions use Dela Gothic One, the display face of the landing page, at 5.1 % of the window width. `face.ts` carries the font as text: the build reads resources as UTF-8, and the policy of the page allows no font in a style. All sizes follow the window.
- **Shade.** Less light falls on the lower left corner of the cloth, as far as the words of the question go (`SHADE` in `lift/interior.ts`, `reach` in `scene.ts`). There is no glow or outline. The limit is a cloth with cream stripes only, at the brightest moment, with the burner on: 3 to 1 for headings, 4.5 to 1 for the rest.
- **No other browser.** The import question then has no list. It says what was found, and the main button is "Start fresh". While the search runs, the button waits.
- **First picture.** The question is on the display before the graphics chip gets its first work, because that work can take a second on the first start.

- **Pace.** The film starts with the first picture. The questions, Skip and Escape are there from the start. The first answer makes the opening 2.4 times faster. Each question goes 0.55 m nearer to the crown. The flight takes 15 s.
- **Skip.** Escape or "Skip setup" ends the setup from every step, also in the flight. A question without an answer keeps its default: nothing is imported, the search engine stays, ads are blocked, no Essentials. An import that runs comes to its end first.
- **Keyboard.** Enter is the main button. Tab reaches every control, arrows move between the choices. The heading of a new question gets the focus, so a screen reader reads it with its hint. The canvas is hidden from reading aids.
- **Sound.** All of it is made by code. It starts with the first click or key, because a page may not play before that. The Sound button mutes it.
- **Still pictures** take the place of the scene with Reduce Motion, without WebGL2, on software graphics, when the balloon is not there after 4 s, when the first 1.5 s have fewer than 38 pictures, and when the graphics process ends. The import from Settings always uses them.
- **After the setup** the page goes away with its renderer, and every texture, buffer and program is deleted before that.

Test page: `node Desktop/tests/webui/setup_flows.mjs --build DIR`, serve DIR, open `panels.html?step=0`. Checks: the same file without `--build`, `brand/lift/tools/surfaces.mjs --only welcome` for the contrast, and `p1_15_welcome_onboarding_flow` in the real app.

## Behaviors

B1. First-run trigger & guards (`ZenStartup.#checkForWelcomePage`) → runs `ZenWelcome.mjs` on startup when `zen.welcome-screen.seen` is `false` (or `zen.welcome-screen.always-show` is `true`), then immediately flips `zen.welcome-screen.seen = true` and records `zen.updates.last-build-id` and `zen.updates.last-version`. Skipped (and marked seen) under `MOZ_HEADLESS`; skipped without resizing in kiosk mode (`BrowserHandler.kiosk`, gh-15976). (`src/zen/common/modules/ZenStartup.mjs:188-220`)
B2. Window sizing, centering, and chrome hiding → hides all `#browser` children except `#zen-browser-background` and `#zen-toast-container`, sets `zen-welcome-stage="true"` on `:root`, rolls up open popups, resizes the window to `min(1200, availWidth) × min(720, availHeight)` centered on screen on `MozAfterPaint`, and locks `min/max-width` and `min/max-height` until completion. (`src/zen/welcome/ZenWelcome.mjs:16-19`, `src/zen/welcome/ZenWelcome.mjs:60-67`, `src/zen/welcome/ZenWelcome.mjs:81-109`, `src/zen/welcome/ZenWelcome.mjs:988-1030`)
B3. Splash stage (`#zen-welcome-start`) → plays a looping muted background video (`#zen-welcome-video`) behind a two-line animated title (`zen-welcome-title-line1`, `zen-welcome-title-line2`, split per character into `.zen-welcome-char` spans) and primary start button (`#zen-welcome-start-button`). Clicking start fades out title/button and enters the paged onboarding container (`#zen-welcome-pages`). (`src/zen/welcome/ZenWelcome.mjs:83-106`, `src/zen/welcome/ZenWelcome.mjs:927-986`)
B4. 7-step paged wizard (`nsZenWelcomePages`) with Back/Next navigation → renders sidebar (back button, disabled/hidden on page 0; title + descriptions; action buttons) beside page content, automatically skipping pages whose `skip()` returns `true` and calling `commit(content)` on `next()` and `leave()` on page change:
1. `import` — lists "Start fresh" (checked by default) followed by detected importable browsers sorted most-recently-used first (with expandable radio list of profiles when a source has `> 1` profile); on `commit`, opens the migration wizard pre-selected to that browser/profile if one was chosen. (`src/zen/welcome/ZenWelcome.mjs:541-710`, `src/zen/tests/welcome/browser_welcome.js:53-189`)
2. `colors` — fades out and removes `#zen-welcome-video`, and embeds the Space Theme Picker panel (`gZenThemePicker.panel`) centered over `#zen-welcome-workspace-colors-anchor` with `noautohide="true"`, `consumeoutsideclicks="false"`, `nonnative=""`; restores attributes and hides popup on `leave()`. (`src/zen/welcome/ZenWelcome.mjs:216-227`, `src/zen/welcome/ZenWelcome.mjs:711-750`)
3. `search` — lists visible search engines excluding Wikipedia and eBay, loads 96px engine icons, pre-checks current default engine, and calls `SearchService.setDefault(..., CHANGE_REASON.USER)` immediately on radio selection. (`src/zen/welcome/ZenWelcome.mjs:470-528`, `src/zen/welcome/ZenWelcome.mjs:751-782`)
4. `block-ads` — pre-fetches uBlock Origin metadata at startup (`fetchAdBlocker()`); skips the page automatically if already installed or unavailable; defaults to "Yes" (`gChoices.blockAds = true`) and installs the extension on `commit` (moving its toolbar widget to the extensions overflow area via `unpinInstalledAddon`). In Open Desktop, this offers an equivalent Chrome Web Store ad blocker (guess). (`src/zen/welcome/ZenWelcome.mjs:33-58`, `src/zen/welcome/ZenWelcome.mjs:178-214`, `src/zen/welcome/ZenWelcome.mjs:783-822`, `src/zen/tests/welcome/browser_welcome.js:224-228`)
5. `essentials` — shows a mock sidebar containing a 3×3 grid of 9 starter apps (`obsidian.md`, `discord.com`, `trello.com`, `slack.com`, `github.com`, `app.tuta.com`, `notion.com`, `calendar.google.com`, `figma.com`) with toggleable `[selected]` tiles plus a "Skip" button that clears all selections. (`src/zen/welcome/ZenWelcome.mjs:21-31`, `src/zen/welcome/ZenWelcome.mjs:823-884`)
6. `default-browser` — offers "Set as default" / "Not now" (`gChoices.setDefaultBrowser = false` default); calls `shellSvc.setDefaultBrowser(false)` on `commit` if selected. (`src/zen/welcome/ZenWelcome.mjs:646-657`, `src/zen/welcome/ZenWelcome.mjs:885-916`)
7. `finish` — final "Start browsing" page (`zen-welcome-start-browsing`). (`src/zen/welcome/ZenWelcome.mjs:917-923`)
B5. Completion (`finish()` & `#applyChoices()`) → calls `gZenWorkspaces.reorganizeTabsAfterWelcome()`, records typed history visits and creates lazy Essential tabs with pre-loaded data-URI favicons for each selected starter app, creates an initial starter Folder (`gZenFolders.createFolder`) containing the starter tab (label uses Open branding in Open Desktop instead of `"zen basics"`), fades out `#zen-welcome`, unlocks window size constraints, restores `#browser` children at `opacity: 0 → 1`, dispatches `resize`, and relays out collapsed folders. (`src/zen/welcome/ZenWelcome.mjs:388-468`, `src/zen/tests/welcome/browser_welcome.js:276-340`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `zen.welcome-screen.seen` | `false` on official builds, `true` on dev builds (`!defined(MOZILLA_OFFICIAL)`), `sticky: true` | Gates whether onboarding launches on first startup; set `true` once shown (`prefs/zen/welcome.yaml:5-8`, `src/zen/common/modules/ZenStartup.mjs:189-204`). |
| `zen.welcome-screen.always-show` | `false` (runtime) | Forces the welcome wizard to run on every launch even when `seen` is `true` (`src/zen/common/modules/ZenStartup.mjs:190`, `src/zen/common/modules/ZenStartup.mjs:202`). |

## Shortcuts

| Action | macOS | Windows/Linux | Source |
| --- | --- | --- | --- |
| Standard radio/button keyboard navigation (`Tab`, `Space`, `Enter`, Arrow keys) | Standard | Standard | `src/zen/welcome/ZenWelcome.mjs:151-176` |

## Visual values

- Window sizing: centered at `min(1200, availWidth) × min(720, availHeight)` with CSS minimum `875px × 560px` (`--zen-welcome-window-min-width`, `--zen-welcome-window-min-height`) (`src/zen/welcome/ZenWelcome.mjs:1014-1015`, `src/zen/welcome/zen-welcome.css:46-49`, `src/zen/common/styles/zen-tokens.css:479-480`).
- Splash screen: white text, title `5.2rem` bold (`line-height: 1.05`, `letter-spacing: -0.03em`, `translateY(-5%)`), start button `min-width: 100px`, `padding: 1em`, `background: rgb(62, 115, 62)` (`--zen-welcome-start-button-background`) (`src/zen/welcome/zen-welcome.css:51-102`, `src/zen/common/styles/zen-tokens.css:466`, `src/zen/common/styles/zen-tokens.css:481`, `src/zen/common/styles/zen-tokens.css:495`).
- Pages card (`#zen-welcome-pages`): `86% × 82%` of window (`100% × 100%`, `border-radius: 0` at `max-width: 1000px`), `border-radius: 1.4rem`, `box-shadow: 0 3px 8px rgba(0, 0, 0, 0.05)`, content bg `light-dark(#f6f6f8f5, #2b2b30ed)`, sidebar `width: 38%`, bg `light-dark(#ffffff, #1c1c1e)`, `box-shadow: 4px 0 24px rgba(0, 0, 0, 0.05)`, text `light-dark(#101010, #ffffff)`, secondary `light-dark(rgba(0,0,0,0.6), rgba(255,255,255,0.6))`, grain overlay `155px × 155px` at `opacity: 0.3` (`src/zen/welcome/zen-welcome.css:18-34`, `src/zen/welcome/zen-welcome.css:104-221`, `src/zen/common/styles/zen-tokens.css:470-489`).
- Typography: back button `1.1rem` semibold, page heading `3rem` bold (`line-height: 1.1`, `letter-spacing: -0.02em`), description `1.25rem` (`line-height: 1.6`), option card `1.3rem`, import profile row `1.05rem` medium (`src/zen/welcome/zen-welcome.css:150-196`, `src/zen/welcome/zen-welcome.css:355`, `src/zen/welcome/zen-welcome.css:427`, `src/zen/common/styles/zen-tokens.css:496-500`).
- Option cards (`.zen-welcome-option`): `max-width: 30rem` (`24rem` compact on `search`/`import`), `border-radius: 20px` (`24px` on `import`), `border: 1px solid light-dark(rgba(0,0,0,0.14), rgba(255,255,255,0.16))`, `box-shadow: 0 2px 10px rgba(0,0,0,0.05)`, radio circle `22px × 22px`; icon backdrop `scale: 3; filter: blur(30px) saturate(1.8); opacity: 0.2` (`src/zen/welcome/zen-welcome.css:260-315`, `src/zen/welcome/zen-welcome.css:420-488`, `src/zen/common/styles/zen-tokens.css:482-485`).
- Essentials mock browser: `width: 92%; height: 100%`, `border-top-left-radius: 2.4rem`, bg `light-dark(#e2e2e2, #202020)`, shadow `0 8px 40px rgba(0,0,0,0.12)`, 3-column square grid (`border-radius: 2rem`, `border: 3px solid transparent`, icon `35%`), selected tile mixes app color at `22%` bg / `60%` border (`src/zen/welcome/zen-welcome.css:495-573`, `src/zen/common/styles/zen-tokens.css:467`, `src/zen/common/styles/zen-tokens.css:476`, `src/zen/common/styles/zen-tokens.css:490-492`).

## Motion

- Splash title characters: `opacity: [0, 1], y: [50, 0]`, spring `bounce: 0.3`, `visualDuration: 0.45s`, stagger `0.035s` with `startDelay: 0.8s` (`src/zen/welcome/ZenWelcome.mjs:948-957`).
- Splash start button entrance: `opacity: [0, 1], y: [20, 0], filter: blur(2px) → 0px`, spring `stiffness: 300, damping: 20, mass: 1.8`, `delay: 0.1s` (`src/zen/welcome/ZenWelcome.mjs:975-985`).
- Splash exit: `opacity: [1, 0], y: [0, -14]`, `duration: 0.3s easeIn`, stagger `0.012s`; pages container fades in `opacity: [0, 1]` over `0.45s easeOut` (`src/zen/welcome/ZenWelcome.mjs:274`, `src/zen/welcome/ZenWelcome.mjs:962-970`).
- Page text transition: exiting slides `x: [0, -80 * direction]`, `opacity: [1, 0]` over `0.12s easeIn`; entering children slide `x: [120 * direction, 0]`, `opacity: [0, 1]`, spring `bounce: 0.4`, `visualDuration: 0.3s`, stagger `0.03s`; page content fades `opacity: [0, 1]` over `0.25s easeOut` (`src/zen/welcome/ZenWelcome.mjs:229-231`, `src/zen/welcome/ZenWelcome.mjs:305-363`).
- Background video fade-out on entering `colors` page: `opacity: 0` over `0.6s easeOut` (`src/zen/welcome/ZenWelcome.mjs:216-226`).
- Card hover/select & accordion: option/essential tiles `transition: scale 0.25s cubic-bezier(0.34, 1.56, 0.64, 1)` (`scale: 1.03` / `1.04`); import profile accordion `grid-template-rows 0.3s cubic-bezier(0.34, 1.2, 0.64, 1)` (`src/zen/welcome/zen-welcome.css:332`, `src/zen/welcome/zen-welcome.css:435-439`, `src/zen/welcome/zen-welcome.css:546-551`).

## Platform differences

- macOS Theme Picker anchor height offset on `colors` page: subtracts `-90px` (adds `90px`) vs `20px` on Windows/Linux to compensate for macOS panel frame sizing (`src/zen/welcome/ZenWelcome.mjs:730-733`).
- macOS title font smoothing: `-moz-osx-font-smoothing: grayscale` on `#zen-welcome-title` so animated glyphs match static weight (`src/zen/welcome/zen-welcome.css:87-89`).
- Default browser registration (`shellSvc.setDefaultBrowser(false)`) delegates to OS-specific default-browser settings flows (`src/zen/welcome/ZenWelcome.mjs:646-657`).

## Firefox dependencies

- `MigrationUtils` browser/profile discovery and `MigrationWizard` (`src/zen/welcome/ZenWelcome.mjs:541-588`, `src/zen/welcome/ZenWelcome.mjs:703-708`) → Chromium equivalent: Open Desktop importer service (`chrome/browser/importer` + custom Arc/Zen importers) listing installed browsers and profiles (guess).
- `SearchService` default search engine enumeration and update (`src/zen/welcome/ZenWelcome.mjs:470-528`) → Chromium equivalent: `TemplateURLService` prepopulated engines (guess).
- `AddonRepository` / `AddonManager` for uBlock Origin lookup & install (`src/zen/welcome/ZenWelcome.mjs:43-58`, `src/zen/welcome/ZenWelcome.mjs:195-214`) → Chromium equivalent: Chrome Web Store extension installer or built-in ad-block toggle (`chrome/browser/extensions/webstore_installer.h`) (guess).
- `nsIShellService.setDefaultBrowser` (`src/zen/welcome/ZenWelcome.mjs:646-657`) → Chromium equivalent: `shell_integration::DefaultBrowserWorker` (guess).

## Parity scenarios

- WELCOME-S1: Launch fresh profile with `zen.welcome-screen.seen = false` → assert window centers at `<= 1200 × 720`, hides main browser chrome, shows splash title + start button (using Open branding, no "Zen" text), and marks `zen.welcome-screen.seen = true`. Optional capture: splash screen and import/essentials wizard pages.
- WELCOME-S2: Step through `import` (verify "Start fresh" default and multi-profile expansion), `Back`/`Next` navigation (`back` disabled on page 0, enabled on page 1+), `colors` (theme picker shown), `search` (select engine → assert default search engine updates), `essentials` (select 2 apps), `default-browser` ("Not now"), and `finish` → assert `#zen-welcome` closes, window size unlocks, main chrome restores, 2 Essentials are created with history entries, and the starter Folder is created.
- WELCOME-S3: Launch in kiosk mode with `zen.welcome-screen.seen = false` → assert welcome wizard does not launch or resize the window.
