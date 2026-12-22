"""Make and check the entitlements of the Open Desktop app.

macOS refuses to start an app that claims a restricted entitlement without a
provisioning profile that allows it. So the restricted ones go in only when
package.sh gets a profile:

* The app ID and the ".webauthn" Keychain group: Touch ID passkeys.
* The browser passkey entitlement, only when the profile has it: passkeys of
  the system. Apple grants it on request.

usage: entitlements.py write OUT TEAM_ID BUNDLE_ID [PROFILE]
       entitlements.py verify APP FRAMEWORK_BINARY TEAM_ID BUNDLE_ID [PROFILE]
"""

import datetime
import fnmatch
import plistlib
import subprocess
import sys
import tempfile
from pathlib import Path

APP_ID = "com.apple.application-identifier"
GROUPS = "keychain-access-groups"
PASSKEYS = "com.apple.developer.web-browser.public-key-credential"


def read_profile(path, team, bundle):
    """Decode a profile. Refuse one that cannot start this app on every Mac."""
    profile = plistlib.loads(subprocess.run(
        ["security", "cms", "-D", "-i", path], capture_output=True, check=True).stdout)
    allowed = profile["Entitlements"]
    now = datetime.datetime.now(datetime.UTC).replace(tzinfo=None)
    checks = {
        f"is not for team {team}": team in profile["TeamIdentifier"],
        "is not for macOS": "OSX" in profile["Platform"],
        f"expired on {profile['ExpirationDate']}": profile["ExpirationDate"] > now,
        "is not a Developer ID profile": profile.get("ProvisionsAllDevices", False),
        f"does not allow the app ID {bundle}":
            fnmatch.fnmatchcase(f"{team}.{bundle}", allowed.get(APP_ID, "")),
        "does not allow the Keychain group for passkeys":
            any(fnmatch.fnmatchcase(f"{team}.{bundle}.webauthn", g) for g in allowed.get(GROUPS, [])),
    }
    for problem, passed in checks.items():
        if not passed:
            raise SystemExit(f"{path} {problem}")
    return profile


def write(out, team, bundle, profile_path=None):
    entitlements = plistlib.loads(Path(__file__).with_name("app-entitlements.plist").read_bytes())
    if profile_path is None:
        print("entitlements: no provisioning profile, so Touch ID and system passkeys are OFF")
    else:
        allowed = read_profile(profile_path, team, bundle)["Entitlements"]
        entitlements[APP_ID] = f"{team}.{bundle}"
        entitlements[GROUPS] = [f"{team}.{bundle}.webauthn"]
        system = allowed.get(PASSKEYS) is True
        if system:
            entitlements[PASSKEYS] = True
        print(f"entitlements: Touch ID passkeys are ON, system passkeys are {'ON' if system else 'OFF'}")
    Path(out).write_bytes(plistlib.dumps(entitlements))


def verify(app, binary, team, bundle, profile_path=None):
    """The signature, the profile and the compiled Keychain group must agree."""
    embedded = Path(app) / "Contents/embedded.provisionprofile"
    if profile_path is None:
        if embedded.exists():
            raise SystemExit(f"unexpected {embedded}")
        return
    if embedded.read_bytes() != Path(profile_path).read_bytes():
        raise SystemExit(f"{embedded} is not {profile_path}")
    # Without the identity in patch 0072 the browser asks for another group.
    group = f"{team}.{bundle}.webauthn"
    if subprocess.run(["grep", "-aqF", group, binary], env={"LC_ALL": "C", "PATH": "/usr/bin:/bin"}).returncode:
        raise SystemExit(f"{binary} was not built for the Keychain group {group}")
    with tempfile.TemporaryDirectory() as temp:
        subprocess.run(["codesign", "-d", f"--extract-certificates={temp}/cert", app],
                       capture_output=True, check=True)
        leaf = Path(temp, "cert0").read_bytes()
    if leaf not in read_profile(profile_path, team, bundle)["DeveloperCertificates"]:
        raise SystemExit(f"{profile_path} does not contain the certificate that signed {app}")
    print("provisioning profile: embedded, valid, and matches the certificate and the compiled Keychain group")


if __name__ == "__main__":
    {"write": write, "verify": verify}[sys.argv[1]](*sys.argv[2:])
