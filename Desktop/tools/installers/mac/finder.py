"""Write Finder metadata on the mounted filesystem, then check the final image."""
from pathlib import Path
import subprocess
import sys

from ds_store import DSStore
from mac_alias import Alias

mode, mount, art = sys.argv[1:]
root, art = Path(mount), Path(art)
background = root / ".background" / "dawn.tiff"
store = root / ".DS_Store"
window = dict(WindowBounds="{{160, 120}, {720, 460}}", ShowToolbar=False,
              ShowStatusBar=False, ShowSidebar=False, ShowPathbar=False,
              ShowTabView=False, ContainerShowSidebar=False, SidebarWidth=0)
view = dict(viewOptionsVersion=1, arrangeBy="none", iconSize=128.0, textSize=14.0,
            labelOnBottom=True, showItemInfo=False, showIconPreview=True,
            scrollPositionX=0.0, scrollPositionY=0.0, backgroundType=2,
            gridOffsetX=0.0, gridOffsetY=0.0, gridSpacing=100.0)
positions = {"Open Desktop.app": (195, 185), "Applications": (525, 185)}

if mode == "write":
    # The alias includes the volume creation date and the background's HFS+ ID.
    alias = Alias.for_file(str(background))
    alias.volume.posix_path = "/Volumes/Open Desktop"
    with DSStore.open(str(store), "w+") as db:
        db["."]["vSrn"] = ("long", 1)
        db["."]["icvl"] = ("type", b"icnv")
        db["."]["bwsp"] = window
        db["."]["icvp"] = dict(view, backgroundImageAlias=alias.to_bytes())
        for name, point in positions.items():
            db[name]["Iloc"] = point
elif mode == "verify":
    visible = {p.name for p in root.iterdir() if not p.name.startswith(".")}
    if visible != set(positions) or (root / "Applications").readlink() != Path("/Applications"):
        sys.exit(f"Incorrect installer items: {visible}")
    if subprocess.check_output(["GetFileInfo", "-aC", mount]).strip() != b"1":
        sys.exit("Volume custom icon flag missing")
    for file in (root / ".VolumeIcon.icns", background):
        if file.read_bytes() != (art / file.name.lstrip(".")).read_bytes():
            sys.exit(f"Artwork mismatch: {file}")
    with DSStore.open(str(store), "r") as db:
        if db["."]["icvl"] != (b"type", b"icnv") or db["."]["bwsp"] != window:
            sys.exit("Finder window mismatch")
        options = db["."]["icvp"]
        alias = Alias.from_bytes(options.pop("backgroundImageAlias"))
        if (options != view or alias.target.cnid != background.stat().st_ino
                or alias.target.posix_path != "/.background/dawn.tiff"
                or alias.volume.name != "Open Desktop"
                or alias.volume.creation_date != Alias.for_file(str(background)).volume.creation_date):
            sys.exit(f"Finder background or view mismatch: {alias}, {options}")
        for name, point in positions.items():
            if db[name]["Iloc"] != point:
                sys.exit(f"Incorrect position for {name}")
    print(f"Finder: {window['WindowBounds']}, {positions}, background alias and volume icon verified")
else:
    sys.exit("Expected write or verify")
