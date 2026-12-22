# Updates

Goal: a person never thinks about updates, and Chromium security fixes reach them fast. macOS first. Windows and Linux later use the same feed format and states.

## App updater (macOS)

- Sparkle 2, the same exact version that native Open pins, embedded in the framework and signed inside out. No other new dependency.
- One C++ class implements Chromium's `VersionUpdater`. The About window already maps those states to text and actions. No second state machine and no Sparkle window.
- The feed belongs to Open Desktop only: `desktop/appcast.xml` in the public release repository. Native Open's feed and its "Latest" release stay untouched.
- The feed and each archive carry an EdDSA signature. The private key stays in the release Mac's Keychain. The app also requires a new version to have the same signing team and bundle ID.
- Check at launch after the first window is usable, and then every 4 hours. Send no profile, hardware or usage data, and a generic user agent.
- Download in the background. Install when the person quits, or at once after "Restart to update". Never restart on our own and never take focus.
- Restart brings back every window, Space, Split View and scroll position. If a page has unsaved input, the normal leave prompt can cancel the restart.
- "Update ready" is one quiet row at the bottom of the sidebar. After 7 days with a waiting security update, it gets the accent color. No dialogs.
- Settings: automatic updates (on by default), check now, What's new ([pages.md](pages.md)).

## Failure rules

- A failed or interrupted update leaves the old app working. Verify the signature of the new bundle, nested code included, before the swap and after it.
- The app runs from a disk image, a read-only folder or a translocated path: explain it and offer to move the app.
- No downgrade. The build number rises with each release and does not depend on the Chromium version string.
- Offline is silent. A check that fails for 7 days shows one line in Settings.

## Following Chromium

- `Desktop/tools/chromium-watch.py` compares `VERSIONS` with Chromium's version history for the pinned milestone and for stable. It applies the patch series to the newest tag with zero fuzz and names each patch that no longer applies.
- It runs daily. A clean result prepares a branch with the new pin. A conflict names the patch and the changed file.
- Target: a stable security release is built, tested and ready to publish within 2 days, and within 1 day if Google reports an exploit in the wild. A new milestone is ready within 1 week of its stable date.
- Compile on boat.dev. Link, sign and test on a Mac. Publishing always needs the lead's check.

## Proof

End to end on a real signed app: old version to new version with 50 tabs and Split View; quit during download; damaged archive; wrong signature; wrong team; downgrade; read-only location. After each run, `codesign --verify --deep --strict` passes on the installed app and it opens from Finder and the Dock.
