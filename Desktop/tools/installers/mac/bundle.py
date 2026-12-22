"""Set the staged bundle identity. Keep Chromium's internal executable paths."""
import json
from pathlib import Path
import plistlib
import subprocess
import sys

mode = sys.argv[1]
app, framework, artwork, catalog = map(Path, sys.argv[2:6])
product, identifier, version, build, feed, update_key = sys.argv[6:]
ICON = "OpenDesktop"  # the name of the icon in the catalog
updates = {
    "SUFeedURL": feed,
    "SUPublicEDKey": update_key,
    "SUEnableAutomaticChecks": True,
    "SUScheduledCheckInterval": 4 * 60 * 60,
    "SUEnableSystemProfiling": False,
    "SURequireSignedFeed": True,
    "SUVerifyUpdateBeforeExtraction": True,
} if feed else {}
privacy = {
    "NSAudioCaptureUsageDescription": "Share system audio with a site when you share your screen.",
    "NSBluetoothAlwaysUsageDescription": "Connect a site to a Bluetooth device you choose.",
    "NSBluetoothPeripheralUsageDescription": "Connect a site to a Bluetooth device you choose.",
    "NSCameraUsageDescription": "Use your camera on sites you allow for video calls and photos.",
    "NSLocalNetworkUsageDescription": "Find devices on your network so you can cast a tab or video.",
    "NSLocationUsageDescription": "Share your location with sites you allow for maps and local results.",
    "NSMicrophoneUsageDescription": "Use your microphone on sites you allow for calls and recordings.",
    "NSWebBrowserPublicKeyCredentialUsageDescription": "Use passkeys to sign in to websites in Open Desktop.",
}


# The plists that carry our identity. Sparkle in our framework has its own.
OWN = [app / "Contents", framework / "Resources",
       *(helper / "Contents" for helper in (framework / "Helpers").glob("*.app"))]


def write(path, data):
    path.write_bytes(plistlib.dumps(data, fmt=plistlib.FMT_BINARY))


def brand(contents):
    plist = contents / "Info.plist"
    info = plistlib.loads(plist.read_bytes())
    original = info["CFBundleIdentifier"]
    if original.split(".")[:3] != ["org", "chromium", "Chromium"]:
        sys.exit(f"Unexpected bundle ID {original}")
    info["CFBundleIdentifier"] = identifier + original.removeprefix("org.chromium.Chromium")
    for key in ("CFBundleName", "CFBundleDisplayName"):
        if key in info:
            info[key] = info[key].replace("Chromium", product)
    if contents == app / "Contents":
        info.update(CrProductDirName=product, OpenDesktopVersion=version, CFBundleVersion=build,
                    **privacy, **updates)
        # Keep browser and document handling. The compiled direct-launch scheme
        # belongs to Chromium and must not route its links to this app.
        info["CFBundleURLTypes"] = [entry for entry in info["CFBundleURLTypes"]
                                    if "chromium" not in entry["CFBundleURLSchemes"]]
        for key in ("UTExportedTypeDeclarations", "UTImportedTypeDeclarations"):
            for item in info.get(key, []):
                item["UTTypeDescription"] = item["UTTypeDescription"].replace("Chromium", product)
                item.get("UTTypeIcons", {}).pop("UTTypeIconBadgeName", None)
    resources = contents / "Resources"
    if "CFBundleIconFile" in info:
        # macOS 26 takes the layered icon from the catalog, with its dark, clear
        # and tinted looks. CFBundleIconFile is for everything that reads an ICNS.
        info["CFBundleIconName"] = ICON
        # Replace the file, never write through a link to the source app.
        (resources / "Assets.car").unlink()
        (resources / "Assets.car").write_bytes(catalog.read_bytes())
        (resources / info["CFBundleIconFile"]).write_bytes(artwork.read_bytes())
    write(plist, info)
    for strings in resources.glob("*.lproj/InfoPlist.strings"):
        data = json.loads(subprocess.check_output(["plutil", "-convert", "json", "-o", "-", strings]))
        for key in list(data):
            if key == "CFBundleGetInfoString":
                # Keep the original attribution and translated copyright.
                data[key] = data[key].replace("Chromium", product, 1)
            elif key.endswith("UsageDescription") or key in ("CFBundleDisplayName", "CFBundleName"):
                data[key] = data[key].replace("Chromium", product)
            elif key.startswith("Chromium "):
                data[key.replace("Chromium", product)] = data.pop(key).replace("Chromium", product)
        if strings.parent.name in ("en.lproj", "en_GB.lproj"):
            data.update(privacy)
        write(strings, data)


def verify():
    info = plistlib.loads((app / "Contents/Info.plist").read_bytes())
    if info["CFBundleIdentifier"] != identifier or info["CrProductDirName"] != product:
        sys.exit("Wrong bundle or profile identity")
    if info["CFBundleVersion"] != build or {k: v for k, v in info.items() if k.startswith("SU")} != updates:
        sys.exit("Wrong build number or update settings")
    sparkle = framework / "Frameworks/Sparkle.framework"
    if sparkle.exists() != bool(updates) or (updates and (sparkle / "Versions/Current").readlink() != Path("B")):
        sys.exit("Sparkle does not match the update settings")
    icons = 0
    for contents in OWN:
        file = contents / "Info.plist"
        data = plistlib.loads(file.read_bytes())
        if not data.get("CFBundleDisplayName", product).startswith(product):
            sys.exit(f"Wrong display name: {file}")
        if "CFBundleIcons" in data or data.get("CFBundleIconName", ICON) != ICON:
            sys.exit(f"Icon override: {file}")
        if ("CFBundleIconName" in data) != ("CFBundleIconFile" in data):
            sys.exit(f"Icon name and file must come together: {file}")
        if "CFBundleIconFile" in data:
            resources = contents / "Resources"
            if ((resources / data["CFBundleIconFile"]).read_bytes() != artwork.read_bytes()
                    or (resources / "Assets.car").read_bytes() != catalog.read_bytes()):
                sys.exit(f"Icon mismatch: {file}")
            icons += 1
    if icons != 2 or len(list(app.rglob("Assets.car"))) != 2:
        sys.exit("Expected the icon in the app and in Alerts, and no other asset catalog")
    localized = list(app.rglob("InfoPlist.strings"))
    if len(localized) < 50:
        sys.exit("Missing localizations")
    for file in localized:
        for key, value in plistlib.loads(file.read_bytes()).items():
            if (key.endswith("UsageDescription") or key == "CFBundleDisplayName") and "Chromium" in value:
                sys.exit(f"Unbranded {key} in {file}")
    print(f"identity: profile, bundle names, {icons} icons, {len(localized)} localizations verified")


if mode == "write":
    for contents in OWN:
        brand(contents)
elif mode == "verify":
    verify()
else:
    sys.exit("Expected write or verify")
