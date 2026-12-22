"""Check the arm64 bundle, socket, version page and H.264/AAC playback on the M5."""
import mmap
from pathlib import Path
import plistlib
import subprocess
import sys
import time

run = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(run / "Desktop/tests/e2e"))
from backend_open import OpenBackend

app = Path("src/out/Open/Chromium.app").resolve()
contents = app / "Contents"
bundle_id = "io.github.sergeserb2.opendesktop"
version, commit = sys.argv[1:]
framework = contents / "Frameworks/Chromium Framework.framework/Versions" / version
helpers = framework / "Helpers"
expected = {
    contents / "Info.plist": "",
    framework / "Resources/Info.plist": ".framework",
    framework / "Resources/app_mode-Info.plist": ".app.@APP_MODE_SHORTCUT_ID@",
    helpers / "Chromium Helper.app/Contents/Info.plist": ".helper",
    helpers / "Chromium Helper (CDM).app/Contents/Info.plist": ".helper.cdm",
    helpers / "Chromium Helper (GPU).app/Contents/Info.plist": ".helper",
    helpers / "Chromium Helper (Renderer).app/Contents/Info.plist": ".helper.renderer",
    helpers / "Chromium Helper (Alerts).app/Contents/Info.plist": ".framework.AlertNotificationService",
}
for path, suffix in expected.items():
    actual = plistlib.loads(path.read_bytes())["CFBundleIdentifier"]
    if actual != bundle_id + suffix:
        sys.exit(f"bad ID in {path}: {actual}")
    print(path.relative_to(app), actual)
with (framework / "Chromium Framework").open("rb") as binary:
    with mmap.mmap(binary.fileno(), 0, access=mmap.ACCESS_READ) as data:
        group = f"78A5P57U23.{bundle_id}.webauthn"
        if data.find(group.encode()) < 0:
            sys.exit("missing WebAuthn keychain group in framework")
        print("WebAuthn", group)
if any(app.rglob("libwidevinecdm.dylib")):
    sys.exit("unexpected Widevine module")

displays = subprocess.check_output(
    ["/usr/sbin/system_profiler", "SPDisplaysDataType"], text=True)
for line in displays.splitlines():
    if line.strip().startswith(("Resolution:", "UI Looks like:", "Main Display:", "Refresh Rate:")):
        print(line.strip())

browser = OpenBackend(contents / "MacOS/Chromium", fixture_origin="file://",
                      extra_args=["--disable-component-update", "--disable-background-networking",
                                  "--mute-audio", "--autoplay-policy=no-user-gesture-required"],
                      log_dir=run)


def open_page(url):
    tab = browser.call("tab.open", window=window, url=url)["tab"]
    browser.wait_for_load(tab, expected_url=url)
    return lambda js: browser.call("page.eval", target={"tab": tab}, js=js)


try:
    hello = browser.launch()
    print("hello", hello["product"], hello["arch"], hello["engine"])
    if (hello["product"] != "Open Desktop" or hello["arch"] != "arm64"
            or hello["engine"] != {"version": version, "commit": commit}):
        sys.exit("wrong socket identity")
    window = browser.call("window.list")[0]["id"]
    page = open_page("chrome://version/")
    text = page("document.body.innerText")
    if version not in text:
        sys.exit("version page mismatch")
    print("chrome://version/", version)
    fixture = run / "playback.html"
    fixture.write_text('<video autoplay playsinline src="codec.mp4"></video>')
    page = open_page(fixture.as_uri())
    support = page("""[
      'video/mp4; codecs="avc1.42E01E"', 'audio/mp4; codecs="mp4a.40.2"',
      'video/mp4; codecs="avc1.42E01E, mp4a.40.2"'
    ].map(type => [type, document.querySelector('video').canPlayType(type),
                         MediaSource.isTypeSupported(type)])""")
    print("codec support", support)
    if len(support) != 3 or not all(play and mse for _, play, mse in support):
        sys.exit("unsupported media type")
    deadline = time.monotonic() + 20
    while True:
        media = page("""(() => {
          const v = document.querySelector('video');
          return {error:v.error?.message || '', ended:v.ended, time:v.currentTime,
                  audio:v.webkitAudioDecodedByteCount, frames:v.getVideoPlaybackQuality().totalVideoFrames};
        })()""")
        if media["ended"] or media["error"] or time.monotonic() > deadline:
            break
        time.sleep(0.2)
    print("playback", media)
    if (media["error"] or not media["ended"] or media["time"] < 1.9
            or media["frames"] < 2 or not media.get("audio")):
        sys.exit("missing playback evidence")
    browser.quit()
finally:
    browser.close()
