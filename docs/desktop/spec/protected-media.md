# Protected media

Open can play protected media with Google Widevine. The user allows it first.
Google's updater then downloads Google's unmodified module. This follows
DECISIONS.md rows 31 and 33. Zen has no equivalent surface, so this is Open's
own design.

Status: written against Chromium 160.0.8195.19. Not compiled and not run yet.

## Consent

| Moment | What happens |
| --- | --- |
| A site asks for Widevine | The site gets `NotSupportedError`, as in a browser without the module. Open shows one prompt at the site button. |
| Prompt | Names the site, says that Open does not include the module, that it comes from Google, and that it is about 20 MB. Buttons: Allow, Not now. |
| Allow | The site gets its permission. The module is registered with the updater and downloads with a progress bar. |
| Failure | The reason and Retry. |
| Ready | "Reload page" or Later. |
| Not now | No new question for this site until the browser restarts. Site Control can still allow it. |

- The prompt closes when the page navigates. It returns with its tab when the
  user switches tabs. In Compact Mode the sidebar stays out while it is open.
- A popup or a web app window without an address bar shows the prompt at the top
  of the page. A picture-in-picture window shows none, and the site gets
  `NotSupportedError`. The person can allow the site in a normal tab.
- The size is a constant (`kDownloadMegabytes`), because Open may not ask
  Google before consent. Google's service reported 20,423,379 bytes for version
  4.10.3112.0 on macOS arm64 on 2026-12-21.
- The module belongs to the whole browser (`open.protected_media.enabled` in
  the local state). The permission belongs to one site in one profile and one
  Container (`open.protected_media.sites`). A frame uses the choice of the site
  in the address bar.
- A private window asks again and ignores the normal choices. Its own choices
  stay in memory. If only a private window allowed the module, Open deletes the
  files when the last private window closes.
- Settings > Advanced > "Play protected media" turns the module on or off. Off
  stops the update checks and deletes the files. A page that plays already keeps
  its running module until it goes away.
- Site Control shows "Protected media" after a site asked or the user chose.
- Linux loads such modules only at startup. It is not supported yet.
- macOS 13 is not supported, see "The Mac helper".

## Where it is

| Part | Place |
| --- | --- |
| Service, prompt, permissions | `Desktop/src/open/protected_media.{h,cc}` |
| Gate in content/: capability answer and a second check when a module starts | Patch 0120 |
| Component without automatic registration, removal | Patch 0121; ID in the allow-list of patch 0063 |
| Own Mac helper app for modules, "Chromium Helper (CDM)" | Patch 0122 |
| Host verification paths, off by default | Patch 0123 |
| Tests | `Desktop/tests/e2e/protected_media_flows.py` |

The updater asks `https://update.googleapis.com/service/update2/json`. Open does
not change this address and puts no server in between.

## The Mac helper

Google signs the module as `libwidevinecdm` with team `EQHXZ8M8AV`. The hardened
runtime refuses other teams, so one helper needs
`com.apple.security.cs.disable-library-validation`. That key alone would accept
every library. A library load constraint narrows it to Open's team, or Google's
team with that one identifier. The network, renderer and GPU helpers do not get
the key.

Apple added library constraints in the macOS 14 SDK. Open's minimum is macOS 13,
where the entitlement would stand alone. So Open does not offer protected media
there. GUESS: macOS 13 ignores the constraint. Nobody tested it.

Measured on macOS 27.2.1 with small ad-hoc programs:

| Helper | Google's module | Another library | Renamed or re-signed module |
| --- | --- | --- | --- |
| Hardened runtime only | Refused | Refused | Refused |
| Plus the entitlement | Loads | Loads | Loads |
| Plus the constraint | Loads | Refused | Refused |

NOT VERIFIED: the same with Developer ID certificates. An ad-hoc package has no
hardened runtime, so playback there does not test the entitlement.

## Host signature (VMP)

On macOS and Windows a Widevine license server can see whether the browser is
verified (Verified Media Path). That needs a signature file from Google or a
certified partner. Open has none and asks for none. castLabs requires an audit
and a contract for custom Chromium builds. This is a user decision.

To use a signature later:

1. Set `enable_cdm_host_verification = true` in `args.gn`. It is off by default.
2. Get a signature of the finished `Chromium Framework` binary, before Apple
   code signing.
3. Run `package.sh … --host-signature FILE.sig`. The file goes to
   `Resources/Chromium Framework.sig` in the framework.

`package.sh` stops when only one of the argument and the file is present. Google
ships the module's own `.sig` file with the module.

## What will play on the Mac without a host signature

No service publishes this rule. The table uses the best public evidence. None
of it was tested with Open.

| Service | Expected | Verdict on "needs a signature on macOS" and evidence |
| --- | --- | --- |
| Public test streams | Plays | No signature needed: VERIFIED for native Open, which played one with module version 4.10.3112.0 ([engine-spike.md](../../engine-spike.md)). |
| Spotify | Uncertain, plan for failure | INCONCLUSIVE. Against: [cmux](https://github.com/manaflow-ai/cmux/pull/65902) recorded a license request without an answer in Chromium without a signature, and tracks stop after about 10 s. A castLabs user got [error 500 on an unsigned Mac build](https://github.com/castlabs/electron-releases/issues/245). For: [Cra](https://github.com/VictorKildahl/cra/issues/66) one user could play the tracks they tried, and the developer says that most play. A Helium member got [about a third of the songs](https://github.com/imputnet/helium/issues/116) with the module copied from Chrome, on an unnamed system. |
| Netflix | Probably refused or low quality | NOT VERIFIED. The same Helium test: Netflix did not work. [Cra's notes](https://github.com/VictorKildahl/cra/blob/f84c345df86a574d7c04d0fd713cb4f3dd692a73/docs/protected-media.md). Netflix lists [supported browsers](https://help.netflix.com/en/node/30081) but says nothing about VMP. |
| Disney+ | Probably refused (error 83) | NOT VERIFIED. A user report and the developer's explanation in [Cra issue 66](https://github.com/VictorKildahl/cra/issues/66). |

castLabs, which signs for Widevine, says that without VMP on macOS or Windows
"production streaming services will typically not work", and that this state is
expected on Linux ([wiki, VMP](https://github.com/castlabs/electron-releases/wiki/VMP)).

Choices for the user: a Widevine agreement with Google, castLabs' audited route,
or none. Another project plays these services in a WebKit page, where Apple's
FairPlay needs no such signature. Open has no plan for that.

## Tests

`protected_media_flows.py --open-binary PATH`:

| Flow | Proves |
| --- | --- |
| `consent_and_playback` | No request that names the module before Allow, no files, Not now, download, playback with a usable key and a running clock, a second site stays blocked, Site Control, restart, Off deletes the files and stops the requests. ClearKey works throughout. |
| `error_and_retry` | A failed request shows an error, and Retry finishes. |
| `private_windows` | A private window asks again and leaves nothing. |
| `small_windows` | A popup shows the prompt, also when it closes with the prompt open. Picture-in-picture refuses without a prompt. |
| `direct_request` | The request goes to Google and to no other host. |

By hand, with the user's own accounts: one title on Netflix and Disney+, and
three tracks on Spotify that play longer than 30 seconds. castLabs' public
[VMP Lab](https://castlabs.github.io/wv-vmp-lab/) shows the state that a license
server sees. `PLATFORM_UNVERIFIED` is the expected result for Open.
