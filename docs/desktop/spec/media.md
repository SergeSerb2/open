# Media

Source dirs: `src/zen/media/`. Zen tests: 6 files (see ../zen-browser-tests.md#area-media).

## Behaviors

B1. Sidebar media control bar lifecycle → initializes `#zen-media-controls-toolbar` at the bottom of the expanded sidebar when `zen.mediacontrols.enabled` is `true` (hidden when `:root:not([zen-sidebar-expanded="true"])`). Listens for `TabAttrModified` (`soundplaying`), `TabSelect`, `TabClose`, and `TabBrowserDiscarded`. (`src/zen/media/ZenMediaController.sys.mjs:482-518`, `src/zen/media/zen-media-controls.css:391-395`)
B2. Delayed reveal for audio playback (short-sound filter) → when a tab starts playing audio (`soundplaying`), creates a hidden `ZenMediaCard` immediately (at most one card per `browser.browserId`) and checks again after `1000ms`; shows the card only if `controller.isPlaying` is still `true` and its tab is not the selected tab (destroying it if playback already stopped). (`src/zen/media/ZenMediaController.sys.mjs:520-540`, `src/zen/media/ZenMediaController.sys.mjs:577-590`, `src/zen/media/ZenMediaController.sys.mjs:675-697`)
B3. Tab-switch visibility rules → a playback card hides immediately (`zen-hiding="true"` → `hidden = true`) when its own tab becomes the selected tab or enters Picture-in-Picture / fullscreen (`isBeingUsedInPIPModeOrFullscreen`); when switching away from a playing tab, reappears after a `500ms` debounce. WebRTC sharing cards remain visible even when their tab is active (`shouldBeVisible` always `true`). (`src/zen/media/ZenMediaController.sys.mjs:84-94`, `src/zen/media/ZenMediaController.sys.mjs:156-214`, `src/zen/tests/media/browser_media_shows_on_tab_switch.js:1-46`)
B4. Stacked multi-session cards → newest active session sits at the front of the stack (`#orderedCards` reverses insertion order, `zIndex = 100 - index`). Up to `MAX_STACKED_CARDS = 3` cards render in the stack (cards at `index >= 3` get `stack-overflow` and `display: none`); up to `MAX_PEEK_LEVELS = 2` background cards peek behind the front card (`--zen-media-card-peek-level`). Hovering `#zen-media-controls-toolbar` fans the stack out (`transform: none; opacity: 1`) floating upward over the sidebar without changing toolbar layout height. (`src/zen/media/ZenMediaController.sys.mjs:17-18`, `src/zen/media/ZenMediaController.sys.mjs:548-556`, `src/zen/media/ZenMediaController.sys.mjs:706-745`, `src/zen/media/zen-media-controls.css:78-110`, `src/zen/media/zen-media-controls.css:273-289`, `src/zen/tests/media/browser_media_stack.js:1-47`)
B5. Playback controls & Media Session metadata → displays title, artist, tab favicon (fallback `blank.svg`), and hover-revealed seek progress bar with `currentTime` / `duration` (`M:SS` or `H:MM:SS`, ticking every `1000ms` scaled by `playbackRate`; progress row hidden via `media-position-hidden="true"` when `duration >= 900_000` seconds, e.g. livestreams). Buttons execute `play()`/`pause("user")`, `prevTrack()`, `nextTrack()`, `tab.toggleMuteAudio()`, Picture-in-Picture toggle (`PictureInPicture:KeyToggle`, shown only when `totalPipCount === 1` or `totalPipDisabled > 0` with `respect-disablePictureInPicture`), and close (pauses playback and removes only that card). Buttons for `playpause`, `previoustrack`, and `nexttrack` are disabled unless present in `controller.supportedKeys`. (`src/zen/media/ZenMediaController.sys.mjs:28`, `src/zen/media/ZenMediaController.sys.mjs:104-150`, `src/zen/media/ZenMediaController.sys.mjs:216-384`, `src/zen/media/ZenMediaController.sys.mjs:407-418`)
B6. Seeking via progress slider → dragging (`input`) pauses playback and live-updates `currentTimeEl`; releasing (`change`) calls `controller.seekTo(newPosition)` (if `"seekto"` is in `supportedKeys`) and resumes `controller.play()`. (`src/zen/media/ZenMediaController.sys.mjs:130-131`, `src/zen/media/ZenMediaController.sys.mjs:365-377`)
B7. Focusing the source tab → clicking the card body (outside buttons and progress bar) or clicking `.zen-media-focus-button` calls `controller.focus()` for media cards or `gZenWorkspaces.switchTabIfNeeded(tab)` for sharing cards. (`src/zen/media/ZenMediaController.sys.mjs:97-102`, `src/zen/media/ZenMediaController.sys.mjs:326-335`)
B8. WebRTC camera/microphone sharing cards → when `updateMediaSharing` reports `showCameraIndicator` or `showMicrophoneIndicator` for a browser with `hasActivePeerConnections()`, creates a card keyed `sharing-${browserId}` with `media-sharing=""`, `media-position-hidden="true"`, tab title as label, mic-mute (`webrtc:MuteMicrophone`/`UnmuteMicrophone`, `mic-muted` attr) and camera-mute (`webrtc:MuteCamera`/`UnmuteCamera`, `camera-muted` attr) buttons, hiding playback and audio-mute controls. Multiple tabs sharing WebRTC each get their own card; stopping sharing or closing the card unmutes mic/camera and destroys the card. (`src/zen/media/ZenMediaController.sys.mjs:67-75`, `src/zen/media/ZenMediaController.sys.mjs:385-418`, `src/zen/media/ZenMediaController.sys.mjs:592-631`, `src/zen/media/zen-media-controls.css:202-208`, `src/zen/tests/media/browser_media_sharing_two_tabs.js:1-45`)
B9. Tab close or unload cleanup (`TabClose`, `TabBrowserDiscarded`) → destroys all cards (media and sharing) belonging to that `browserId`. (`src/zen/media/ZenMediaController.sys.mjs:633-644`)
B10. Narrow sidebar responsive behavior → when `.zen-media-controls-hbox` container width is `<= 165px`, hides `.zen-media-focus-button` on non-sharing cards (`@container media-controls (max-width: 165px)`). (`src/zen/media/zen-media-controls.css:370`, `src/zen/media/zen-media-controls.css:381-385`)

## Prefs

| Pref | Default | Effect |
| --- | --- | --- |
| `zen.mediacontrols.enabled` | `true` | Enables the sidebar media & WebRTC control stack (`prefs/zen/zen.yaml:35-36`, `src/zen/media/ZenMediaController.sys.mjs:485`). |
| `media.eme.enabled` | `true` | Enables Encrypted Media Extensions (DRM/Widevine playback) (`prefs/zen/media.yaml:5-6`). |
| `media.videocontrols.picture-in-picture.respect-disablePictureInPicture` | `true` (Firefox default) | Determines whether `disablePictureInPicture` video counts affect showing the card's PiP button (`src/zen/media/ZenMediaController.sys.mjs:10-15`, `src/zen/media/ZenMediaController.sys.mjs:319-321`). |

## Shortcuts

| Action | macOS | Windows/Linux | Source |
| --- | --- | --- | --- |
| None specific to sidebar media cards (OS media keys are handled by platform media session integration) | — | — | `src/zen/media/ZenMediaController.sys.mjs` |

## Visual values

- Toolbar stack variables (`#zen-media-controls-toolbar`): `--zen-media-progress-height: 4px`, `--zen-media-stack-peek: 8px`, `--zen-media-stack-gap: 6px`, `z-index: 2`, collapsed height `calc(var(--zen-media-collapsed-height, 2.5rem) + 8px * var(--zen-media-stack-behind, 0))` (`src/zen/media/zen-media-controls.css:7-13`, `src/zen/media/zen-media-controls.css:273-289`).
- Card surface (`.zen-media-card`): `padding: 4px 6px`, `border-radius: var(--border-radius-medium)` (`calc(var(--border-radius-medium) - 2px)` on macOS), `outline: var(--zen-sidebar-notification-outline)` (`1px solid light-dark(transparent, rgba(255, 255, 255, 0.1))`), `outline-offset: -1.5px`, `box-shadow: var(--zen-sidebar-notification-shadow)` (`0 0 6px light-dark(rgba(0,0,0,0.1), rgba(0,0,0,0.3))`), `background-color: var(--zen-sidebar-notification-bg)` (`src/zen/media/zen-media-controls.css:135-149`, `src/zen/common/styles/zen-tokens.css:509`, `src/zen/common/styles/zen-tokens.css:523`).
- Stacked peek geometry: each level behind the front card shifts up by `8px` (`--zen-media-stack-peek`), scales by `1 - 0.04 * peekLevel` (`0.96`, `0.92`), and fades opacity to `1 - 0.3 * peekLevel` (`0.7`, `0.4`) (`src/zen/media/zen-media-controls.css:150-158`).
- Buttons and icons: `.toolbarbutton-1` `border-radius: 5px`, icon `26px × 26px` with `5px` padding; `.zen-media-playback-buttons` `max-width: 10em`; `.zen-media-controls-hbox` `gap: calc(0.7 * var(--space-large))` (`src/zen/media/zen-media-controls.css:20-38`, `src/zen/media/zen-media-controls.css:365-378`).
- Seek bar (`.zen-media-progress-bar`): height `4px`, `margin: 0 8px`, `border-radius: 2px`, background `var(--color-white-alpha-20)`, filled progress and `8px × 8px` circular thumb `color-mix(in srgb, var(--zen-primary-color) 70%, light-dark(black, white) 30%)`; timestamps `font-size: x-small`, `opacity: 0.7`, `font-weight: 500`, `font-variant-numeric: tabular-nums` (`src/zen/media/zen-media-controls.css:40-76`, `src/zen/media/zen-media-controls.css:125-132`, `src/zen/common/styles/zen-tokens.css:338`).
- Floating music notes sprite (`.zen-media-notes`): `position: absolute; top: -70%; width: 100%; aspect-ratio: 1`, 90-frame horizontal strip (`width: 9000%`), shown only on front playing unmuted card (hidden on hover and when `prefers-reduced-motion: reduce`) (`src/zen/media/zen-media-controls.css:97-100`, `src/zen/media/zen-media-controls.css:231-249`, `src/zen/media/zen-media-controls.css:397-428`).

## Motion

- Stack fan-out / re-slot: `transform 0.35s cubic-bezier(0.25, 1, 0.5, 1)`, `opacity 0.3s`, `filter 0.3s`, `padding 0.3s ease-out`; toolbar height `0.3s cubic-bezier(0.25, 1, 0.5, 1)`; hover-revealed info/progress `.show-on-hover` transitions `max-height`, `opacity`, `transform` (`1rem → 0`), and `padding` over `0.3s cubic-bezier(0.25, 1, 0.5, 1)` (`src/zen/media/zen-media-controls.css:12`, `src/zen/media/zen-media-controls.css:112-123`, `src/zen/media/zen-media-controls.css:159-163`, `src/zen/media/zen-media-controls.css:288`).
- Card entrance (`@starting-style`): `opacity: 0 → 1`, `transform: translateY(0.5rem) → resting`, `filter: blur(4px) → blur(0)` (`src/zen/media/zen-media-controls.css:165-169`).
- Card hide / remove (`[zen-hiding]`, `[zen-removing]`): `translate: 0 0.5rem`, `opacity: 0`, `filter: blur(2px)` over `0.3s cubic-bezier(0.25, 1, 0.5, 1)` (`src/zen/media/zen-media-controls.css:176-186`).
- Toolbar show/hide: `gZenUIManager.motion.animate` `opacity: [1, 0], y: [0, 10]` over `0.1s` on hide, reverse `opacity: [0, 1], y: [10, 0]` on show (`src/zen/media/ZenMediaController.sys.mjs:760-770`, `src/zen/media/ZenMediaController.sys.mjs:820-829`).
- Marquee overflow title/artist on hover: `zen-back-and-forth-text 10s infinite ease-in-out` (`src/zen/media/zen-media-controls.css:88-90`, `src/zen/common/styles/zen-animations.css:51`).
- Floating music notes sprite: `zen-note-sprite 3s steps(90, jump-none) infinite`, fading in/out over `0.8s ease`, paused when window inactive or card muted/paused/stacked (`src/zen/media/zen-media-controls.css:231-249`, `src/zen/media/zen-media-controls.css:425-437`).
- Seek thumb reveal: `transform: scale(0) → scale(1)` over `0.15s ease-out` on slider hover (`src/zen/media/zen-media-controls.css:69-75`).

## Platform differences

- macOS card corner radius: `calc(var(--border-radius-medium) - 2px)` vs `var(--border-radius-medium)` on Windows/Linux (`src/zen/media/zen-media-controls.css:141-144`).
- No other platform-specific JS behavior in `src/zen/media/`.

## Firefox dependencies

- `browsingContext.mediaController` (Gecko `nsIMediaController` events: `playbackstatechange`, `metadatachange`, `positionstatechange`, `supportedkeyschange`, `deactivated`, `pictureinpicturemodechange`) (`src/zen/media/ZenMediaController.sys.mjs:46-66`, `src/zen/media/ZenMediaController.sys.mjs:537`) → Chromium equivalent: `media_session::mojom::AudioFocusManager` + `media_session::mojom::MediaController` / `content::MediaSession` observers keyed by `WebContents` / Tab identity (guess).
- `PictureInPicture.getEligiblePipVideoCount` and `PictureInPictureLauncher` actor (`src/zen/media/ZenMediaController.sys.mjs:317-323`, `src/zen/media/ZenMediaController.sys.mjs:379-383`) → Chromium equivalent: `PictureInPictureWindowManager` / `MediaSessionImpl::EnterPictureInPicture()` (guess).
- `WebRTC` actor messages (`webrtc:MuteMicrophone`, `webrtc:MuteCamera`) and `hasActivePeerConnections()` (`src/zen/media/ZenMediaController.sys.mjs:385-405`, `src/zen/media/ZenMediaController.sys.mjs:594`) → Chromium equivalent: `MediaStreamCaptureIndicator` observer + `WebContents::SetAudioMuted` / MediaStream track mute toggle via `MediaCaptureDevicesDispatcher` (guess).

## Parity scenarios

- MEDIA-S1: Start audio/video playback in tab A with Media Session metadata (`title`, `artist`, `nexttrack` handler), switch to tab B → after debounce (`>= 500ms` / `1000ms`), assert media bar visible, front card bound to tab A showing title/artist, and `nexttrack` enabled. Switch back to tab A → assert card hides. Optional capture: resting media card with music notes and hovered expanded card with seek bar.
- MEDIA-S2: Play media in tab A, then play media in tab B, then switch to tab C → assert 2 visible cards stacked with tab B in front (`index 0`) and tab A behind (`index 1`, `stacked-behind`); close front card → assert tab B pauses, card removes, and tab A remains as the single visible card.
- MEDIA-S3: Start 4 simultaneous background media tabs → assert at most 3 cards are visible in the stack (`stack-overflow` hides the 4th).
- MEDIA-S4: Click mute button on a media card → assert tab `audioMuted` toggles and card toggles `muted` attribute.
- MEDIA-S5: Start active WebRTC camera/mic capture in 2 tabs → assert 2 `media-sharing` cards appear (visible even when one tab is active) with mic/camera mute toggles and no playback/seek row; end capture in tab 1 → assert only tab 2's sharing card remains.
- MEDIA-S6: Close a tab while its media or sharing card is displayed → assert its card is removed immediately and toolbar hides if no cards remain.
