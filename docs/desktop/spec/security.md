# Security

Source dirs: `src/security/mac/hardenedruntime/production/firefox-browser-xml.patch`, `src/toolkit/components/utils/ClientEnvironment-sys-mjs.patch`, `src/toolkit/mozapps/extensions/Blocklist-sys-mjs.patch`, `src/browser/base/content/browser-siteIdentity-js.patch`, `src/external-patches/firefox/override_cert_checks_temp.patch`, `src/external-patches/librewolf/firefox-in-ua.patch`, `prefs/privatefox/privacy.yaml`, `prefs/privatefox/disablemozilla.yaml`, `prefs/firefox/extensions.yaml`, `prefs/firefox/ai.yaml`. Zen tests: 1 file (see [../zen-browser-tests.md#area-security](../zen-browser-tests.md#area-security)).

## Behaviors

B1. Reporting engine version to Remote Settings & certificate revocation gates → `ClientEnvironmentBase.version` returns `Services.appinfo.platformVersion` (the Gecko/Firefox version, e.g. `162.x`) instead of Zen's marketing version (`1.26b`), ensuring JEXL filter expressions such as CRLite's `env.version|versionCompare('133.!') >= 0` pass and legacy pre-142 records stay excluded. (`src/toolkit/components/utils/ClientEnvironment-sys-mjs.patch:8-11`, `src/zen/tests/security/browser_remote_settings_env_version.js:13-42`)
B2. Evaluating add-on Blocklist target-application version ranges → `TargetAppFilter` in `Blocklist.sys.mjs` compares against `AppConstants.ZEN_FIREFOX_VERSION` rather than `gApp.version`, so upstream malicious-extension blocklist entries match Zen correctly. (`src/toolkit/mozapps/extensions/Blocklist-sys-mjs.patch:8-20`)
B3. Enforcing extension signature verification → `xpinstall.signatures.required` defaults to `true`. (`prefs/firefox/extensions.yaml:5-6`)
B4. Locking telemetry, studies, Normandy, crash auto-submission, and promotional surfaces off → all Mozilla telemetry, health-report, coverage, Shield/Normandy study, and Activity Stream telemetry prefs are locked to `false` (or empty/`data:,` endpoints); crash reporting auto-submit is `false`; VPN promo URLs/banners and "More from Mozilla" are locked disabled; built-in ML/AI chat/link-preview features are disabled. (`prefs/privatefox/privacy.yaml:5-100`, `prefs/privatefox/disablemozilla.yaml:5-53`, `prefs/firefox/ai.yaml:6-28`)
B5. Enabling privacy-preserving defaults → Global Privacy Control (`privacy.globalprivacycontrol.enabled = true`), Private Browsing memory-only media cache (`browser.privatebrowsing.forceMediaMemoryCache = true`), deleting helper-app temp files on exit (`browser.helperApps.deleteTempFileOnExit = true`), and Multi-Account Containers (`privacy.userContext.enabled = true`, `privacy.userContext.ui.enabled = true`) are enabled by default. (`prefs/privatefox/privacy.yaml:105-122`)
B6. Restricting privileged chrome windows via Content Security Policy → standalone Zen windows declare strict `<?csp ... ?>` headers (`default-src chrome: resource:; object-src 'none';` in About; adding `img-src chrome: resource: moz-icon: blob: https: data:` in Settings). (`src/zen/about/zen-about.inc.xhtml:6`, `src/zen/settings/zen-settings-window.inc.xhtml:6`)
B7. Presenting site identity panel headers and clearing site data → `gIdentityHandler` hides `#identity-popup-mainView-panel-header` on internal `chrome`, `extension`, and `file` connections, displays `brandShortName` for internal chrome UI pages, and prompts site-data removal directly without waiting on the old identity popup hide promise. (`src/browser/base/content/browser-siteIdentity-js.patch:9-35`)
B8. Spoofing standard engine token in User-Agent → `MOZ_APP_UA_NAME` defaults to `"Firefox"` so websites do not reject or fingerprint Zen's brand token in the UA string. (`src/external-patches/librewolf/firefox-in-ua.patch:9-15`)
B9. Signing macOS hardened runtime entitlements for platform passkeys (WebAuthn) → production macOS entitlements set `com.apple.application-identifier` to the app's team/bundle ID and grant `com.apple.developer.web-browser.public-key-credential = true`. (`src/security/mac/hardenedruntime/production/firefox-browser-xml.patch:7-13`)
B10. Temporary Windows maintenance-service certificate-check bypass during signing-cert rotation → `ZEN_SKIP_ALLOWED_CERTIFICATE_CHECK` temporarily bypasses registry allowed-certificate matching in `registrycertificates.cpp` (flagged as temporary in Zen 1.26b and must NOT be replicated in Open Desktop's updater). (`src/external-patches/firefox/override_cert_checks_temp.patch:9-31`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `datareporting.policy.dataSubmissionEnabled` | `false` (locked) | Disables telemetry/data submission (`prefs/privatefox/privacy.yaml:6-8`). |
| `datareporting.healthreport.uploadEnabled` | `false` (locked) | Disables health report uploads (`prefs/privatefox/privacy.yaml:10-12`). |
| `toolkit.telemetry.unified` / `.enabled` / `.archive.enabled` / `*Ping.enabled` | `false` (locked) | Disables all telemetry pings and sets `toolkit.telemetry.server = "data:,"` (`prefs/privatefox/privacy.yaml:14-48`). |
| `app.shield.optoutstudies.enabled` / `app.normandy.enabled` | `false` (locked / default) | Disables remote studies and Normandy recipes (`prefs/privatefox/privacy.yaml:83-92`). |
| `browser.tabs.crashReporting.sendReport` / `browser.crashReports.unsubmittedCheck.autoSubmit2` | `false` | Disables automatic crash report uploads (`prefs/privatefox/privacy.yaml:95-99`). |
| `privacy.globalprivacycontrol.enabled` | `true` | Sends `Sec-GPC: 1` header by default (`prefs/privatefox/privacy.yaml:114-115`). |
| `browser.privatebrowsing.forceMediaMemoryCache` | `true` | Keeps Private Browsing media cache in RAM (`prefs/privatefox/privacy.yaml:105-106`). |
| `browser.helperApps.deleteTempFileOnExit` | `true` | Deletes temporary downloaded helper files on browser exit (`prefs/privatefox/privacy.yaml:108-109`). |
| `privacy.userContext.enabled` / `.ui.enabled` | `true` | Enables Container storage isolation and UI (`prefs/privatefox/privacy.yaml:118-122`). |
| `xpinstall.signatures.required` | `true` | Requires signed extensions (`prefs/firefox/extensions.yaml:5-6`). |
| `browser.ml.enable` / `browser.ml.chat.*` / `browser.ml.linkPreview.enabled` / `browser.preferences.aiControls` | `false` | Disables built-in ML/AI integrations (`prefs/firefox/ai.yaml:6-28`). |

*(Note: Space Lock prefs `zen.spaces.lock.*` and Site Control panel live under `spaces.md` and `site_control.md`.)*

## Shortcuts

| Action | macOS | Windows/Linux | Source |
| --- | --- | --- | --- |
| *(None specific to security; Site Control and Space Lock shortcuts are covered in their respective specs)* | — | — | `src/security/` |

## Visual values

- Identity popup header (`#identity-popup-mainView-panel-header`) is hidden (`hidden="true"`) on `chrome`, `extension`, and `file` connections (`src/browser/base/content/browser-siteIdentity-js.patch:30-34`).
- No dedicated stylesheet in `src/security/`.

## Motion

- None.

## Platform differences

- **macOS**: Hardened Runtime production entitlements specify Open Desktop's own `com.apple.application-identifier` and `com.apple.developer.web-browser.public-key-credential` (`true`) for native macOS Passkeys / WebAuthn (`src/security/mac/hardenedruntime/production/firefox-browser-xml.patch:7-13`).
- **Windows**: Zen 1.26b carried a temporary Authenticode registry-certificate bypass (`override_cert_checks_temp.patch`) during a cert rotation; Open Desktop should verify Authenticode signatures cleanly on its own updater.
- **Linux**: Standard Chromium sandbox (user namespaces / seccomp-BPF) and NSS/BoringSSL certificate verification apply; no platform-specific entitlements.

## Firefox dependencies

- **Mozilla Remote Settings & CRLite `ClientEnvironmentBase.version` (`platformVersion`)** (`src/toolkit/components/utils/ClientEnvironment-sys-mjs.patch`) → Chromium CRLSets (`chrome_root_store` + `PKIMetadataComponentInstallerPolicy`) and Component Updater, ensuring Open Desktop reports its pinned Chromium major version to certificate-revocation / component checks rather than an Open marketing version (so CRLSets and Chrome Root Store updates apply normally).
- **Firefox `Blocklist.sys.mjs` & `xpinstall.signatures.required`** → Chromium Chrome Web Store CRX3 signature verification and extension blocklist (`ExtensionPrefs` / Safe Browsing or CRX verification — *note*: per `AGENTS.md`, Safe Browsing is off in native Open; *guess* whether Open Desktop keeps Safe Browsing off or uses local CRLSets + CWS signature verification only, to be confirmed in `DECISIONS.md`).
- **Gecko `privacy.globalprivacycontrol.enabled`** → Chromium network-layer patch adding `Sec-GPC: 1` request header and `navigator.globalPrivacyControl === true` when enabled (*guess*: small Blink + `content/browser` / `chrome/browser` header patch).
- **Gecko `privacy.userContext.*` Containers** → Chromium `content::StoragePartitionConfig` per Container ID (`userContextId`) isolating cookies, localStorage, IndexedDB, CacheStorage, and service workers inside one profile.
- **Gecko `MOZ_APP_UA_NAME = "Firefox"`** → Chromium `User-Agent` / `Sec-CH-UA` keeping standard `Chrome/<chromium-major>` token without exposing brand-specific rejections.
- **Mozilla telemetry/Normandy disablement** → Stripping/disabling Chromium UMA/UKM/Finch/RLZ reporting in Open Desktop's fork patches.

## Parity scenarios

- SECURITY-S1: Query engine version reported to certificate-revocation / component metadata subsystems via automation socket → reports pinned Chromium version (not `0.x`/`1.x` marketing string) and certificate revocation data (CRLSet / Chrome Root Store) is active and non-empty.
- SECURITY-S2: Navigate to a local test HTTP endpoint echoing request headers and `navigator.globalPrivacyControl` → request includes `Sec-GPC: 1` and `navigator.globalPrivacyControl === true` by default; toggle GPC pref off → header omitted and property `false`.
- SECURITY-S3: Inspect telemetry, crash auto-submit, and AI/ML prefs in a fresh profile → all telemetry/metrics upload and AI chat flags are disabled by default.
- SECURITY-S4: Open two tabs in different Containers (`Container A` and `Container B`) to the same local origin and set `document.cookie` in `Container A` → `Container B` sees empty cookies and isolated `localStorage`.
- SECURITY-S5: Open an internal chrome page (`open://` / `chrome://`) and inspect site identity state → connection reports internal chrome UI, hides standard web-connection header, and displays Open's short brand name (never "Zen").
