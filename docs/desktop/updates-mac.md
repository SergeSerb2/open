# macOS updates: how they work and how to release one

The design is in [spec/updates.md](spec/updates.md). This page tells how it is
built, what to do once, and what to do for each release.

## Parts

| Part | File |
| --- | --- |
| Updater without Chromium code | `Desktop/src/open/updater_sparkle.mm` |
| Browser side: start, restart, state for the windows | `Desktop/src/open/updates_mac.mm` |
| `VersionUpdater` for About | `Desktop/src/open/version_updater_mac.mm`, patch 0125 |
| Signing of Sparkle | `Desktop/tools/installers/mac/embed-sparkle.sh` |
| Feed | `Desktop/tools/installers/mac/appcast.py` |
| Tests of the core with small signed apps | `Desktop/tests/updater/run.py` |
| Tests of the whole browser | `Desktop/tests/e2e/update_flows.py` |
| Check against new Chromium versions | `Desktop/tools/chromium-watch.py` |

Sparkle is loaded when the updater starts. A build without Sparkle, without an
update key or with an ad-hoc signature has no updater, and About shows no
update state. `--test-type` turns the updater off, so that test runs do not
replace the browser. `--disable-background-networking` stops the automatic
start; About still checks.

## How a restart works

1. The restart uses Chromium's own way: `chrome::AttemptRestart()`. A page with
   a leave prompt can stop it.
2. When nothing can stop the exit any more, `updates_mac.mm` checks the waiting
   update again. If one byte changed, it drops the update.
3. One owner starts the app. If Sparkle confirms within 10 seconds, Sparkle
   does it, and Chromium's own relaunch is switched off. If not, Chromium does
   it. The updater then locks the app and stops Sparkle's installer, so that a
   late installer cannot swap the app or start it a second time.
4. Chromium's `kWasRestarted` stays set, so the next start restores the session.

A normal quit installs the waiting update too, but does not start the app.

## Why we check the signature ourselves

Sparkle 2 checks the outer signature of the new app and, by design, not the
code nested in it. Its installer keeps the unpacked app in `~/Library/Caches`
until the app exits, which can take days. Cleaners delete files there.

Helium issue imputnet/helium-macos#339 reports an invalid seal on Sparkle's
nested `Updater.app` after an update. We can make the same error: change one
file in the waiting copy, and plain Sparkle installs it
(`run.py tamper_without_our_check`). So a change after signing is the likely
cause. It is a guess, not a proof: we do not have the reporter's Mac.

Our updater checks the waiting app as deep as `codesign --verify --deep
--strict`, against the requirement of the running app: when the update gets
ready, again at the exit, and once more in the new version.

## The lock

Sparkle's installer is a separate process. It swaps the app as soon as the app
has gone, also after a crash, and Sparkle has no way to hold it back. So a check
at the exit is not enough. The updater locks the installed app instead: it sets
the access rule `everyone deny delete` on the app's folder. macOS then refuses
to move, swap or delete the app, whoever tries.

| Moment | Lock |
| --- | --- |
| Before Sparkle starts its installer | On |
| Our check passed, the update is ready | Off |
| Our check failed, or the app crashed before its end | Stays on |
| The next check reads the feed: no installer runs any more | Off, and the old unpacked app is deleted |

The rule lives on the disk. It holds after a crash, a force quit and a shutdown.
See it with `ls -lde "/Applications/Open Desktop.app"`.

## Do this once

1. On the release Mac, unpack the pinned Sparkle archive and run
   `bin/generate_keys --account open-desktop`. It stores the private key in the
   Keychain and prints the public key.
2. Put the public key into `OPEN_DESKTOP_UPDATE_KEY` in `Desktop/VERSIONS`.
3. Back up the private key with `bin/generate_keys --account open-desktop -x FILE`
   and keep the file offline. Without the key, users must install the next
   version by hand.

The first version with an updater must be installed by hand.

## Each release

1. Raise `OPEN_DESKTOP_VERSION`. The build number needs no work: it is the
   number of minutes since 2026-01-01 UTC, so it rises with every package.
2. Package with `package.sh … --identity "Developer ID Application: …"
   --sparkle Sparkle-2.10.1.tar.xz`, see [installer-mac.md](installer-mac.md).
   Notarize and staple the DMG.
3. Run `update_flows.py --with-negative` on the package.
4. Write the feed after stapling, because stapling changes the DMG:

   ```sh
   Desktop/tools/installers/mac/appcast.py --archive "Open Desktop.dmg" \
     --url <download URL> --notes-url <release notes URL> \
     --previous <live appcast.xml> --out appcast.xml \
     --sparkle-bin <Sparkle>/bin --account open-desktop [--security]
   ```

   It reads the version from the app in the DMG, refuses a build that is not
   higher than the last one, signs, and checks both signatures with the public
   key of the app. `--security` turns the sidebar row to the accent colour
   after 7 days.
5. Upload the DMG first and check that its URL works. Then publish the feed as
   `desktop/appcast.xml` in the public release repo. The feed of native Open
   (`appcast.xml` at the root) stays as it is.

## Watch Chromium

```sh
python3 Desktop/tools/chromium-watch.py
```

It checks the newest version of our milestone and the newest stable version,
with zero fuzz. Run it once a day.

| Exit | Meaning |
| --- | --- |
| 0 | All patches apply |
| 1 | It names each patch, file and hunk that needs work |
| 2 | Inconclusive, for example a download failed. This says nothing about the patches |

`--keep DIR` keeps the patched files and the rejects. The tool only reports. It
does not prepare a branch with the new pin, and nothing runs it daily yet.
A clean result means that the patches apply, not that the browser compiles.

## Known limits

- After a crash during our check or after a refused update, Finder does not delete
  the app, or asks for a password, until the next check. `chmod -N` on the app also
  removes the lock.
- A waiting update passed our check already. If something damages it later and
  the app then crashes, the installer swaps it. The new version finds the damage
  at its first start and says so.
- If the swap itself fails after Sparkle took over the restart, the old app
  stays, but nobody starts it.
- Only the macOS user who owns the app can update it. Others are asked to move
  it, which makes their own copy.
- While an update waits, Open Desktop does not look for a newer one. The
  person gets the newer one after the next start.
- If the app and the home folder are on different disks, the swap can take
  longer, and Sparkle may show its small progress window for a moment.
- After a restart for an update, arguments from the command line are gone.
