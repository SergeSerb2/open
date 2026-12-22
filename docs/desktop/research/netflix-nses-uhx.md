# Netflix error NSES-UHX

Source report: [Helium issue 3184](https://github.com/imputnet/helium/issues/3184)
(2026-12-13, open, no comments). Helium 0.23.1.1 on Linux. A signed-in user gets
the error on every load of `/browse`. It works while DevTools is open. Chrome on
the same computer works. The report leaves the "clean profile" box empty and
lists seven extensions.

Result: INCONCLUSIVE. The cause needs a signed-in test. No defect of Open was
found, so nothing was changed.

## Not a signature problem

- castLabs says that the Linux module has no VMP
  ([EVS](https://github.com/castlabs/electron-releases/wiki/EVS)), and the report
  is from Linux.
- The error comes on a browsing page, before playback.
- A missing signature does not appear and disappear with DevTools.

## What DevTools changes, in the pinned source

| Change | When | Source |
| --- | --- | --- |
| HTTP cache bypassed, memory cache emptied | Only with "Disable cache" ticked. Default off. | `inspector_network_agent.cc` (`cache_disabled_`), DevTools `SDKSettings.ts` (`cache-disabled`, `defaultValue: false`) |
| Service worker bypassed | Only with "Bypass for network" ticked. Default off. | `inspector_network_agent.cc` (`bypass_service_worker_`), `NetworkManager.ts` |
| User agent and client hints | Only with a device or user agent override | `NetworkManager.ts` (`setUserAgentOverride`), `navigation_request.cc` |
| Network events, raw header reports, call stacks for requests | Always | `NetworkManager.ts` (`enable`, `setAttachDebugStack`), `render_frame_devtools_agent_host.cc` (`UpdateRawHeadersAccess`) |
| Page width and height | Only when docked | Window layout |
| Tab is not discarded | Always, but this concerns background tabs | `discard_eligibility_policy.cc` |

Not examined: tab freezing, prerendering and the back/forward cache. A page
that the user loads in a visible tab does not use the first and the last.

So with default settings, DevTools changes only timing, debug hooks and, when
docked, the page size. The report does not say which boxes were ticked.

## What Open shares with Helium

| Point | Helium | Open |
| --- | --- | --- |
| Client hint brand is "Chromium", without "Google Chrome" | Not checked | Yes. No patch changes it. It stays this way. |
| Global Privacy Control | Has a setting for it | On by default (0061) |
| No downloaded field trials | Yes | Yes (0063) |
| Bundled uBlock Origin | Yes | No |
| Noise in canvas, audio and CPU count | Yes | No |
| Changed HTTP cache or service workers | An encryption flag for the cache | No patch |

ungoogled-chromium: only the names in its patch list were compared. It also
stops field trials. It has switches for client hints and for noise, and it
removes some Google services. No name points at the HTTP cache or at service
workers. Nobody reported this error for it in the search of 2026-12-21.

## Hypotheses, most likely first

All are guesses until the test below.

1. **A stale answer from the HTTP cache or a service worker**, with "Disable
   cache" ticked in the reporter's DevTools. It is the only DevTools switch that
   changes what the page receives, and many developers leave it on. Open has no
   patch there.
2. **A race in the page's start.** DevTools slows scripts and requests. Content
   scripts (uBlock Origin or the seven extensions) or changed defaults can turn
   a race into a steady failure.
3. **The page size.** Docked DevTools makes the page smaller, and Netflix picks
   another layout.
4. **Brand or Global Privacy Control.** Both are the same with and without
   DevTools, so neither explains the report alone. They can only add to 1 or 2.

## The test for the first Mac build

The user signs in to their own account in a clean Open profile. Load
`https://www.netflix.com/browse` three times per row and note the error.

| Row | Setup |
| --- | --- |
| A | DevTools closed |
| B | DevTools in its own window, "Disable cache" off |
| C | DevTools in its own window, "Disable cache" on |
| D | DevTools docked, "Disable cache" off |
| E | DevTools closed, window as narrow as the page in D |
| F | DevTools closed, start with `--disable-http-cache` |

| Result | Meaning |
| --- | --- |
| A works | Open does not have the bug. Stop. |
| A and B fail, C and F work | HTTP cache |
| A, B and F fail, C works | Memory cache or service worker. Repeat B with "Bypass for network". |
| A fails, B works | Timing or debug hooks. Repeat A with Global Privacy Control off. |
| A and B fail, D and E work | Page size |
| All fail | Not this bug. Compare with stock Chromium on the same account. |

If A fails, run A once in stock Chromium 160 with the same account. If stock
Chromium fails too, the cause is not a patch of ours.
