"""Set the Windows shell and running browser icons on unsigned staged copies."""

import ctypes as C
from ctypes import wintypes as W
from pathlib import Path
from struct import iter_unpack, pack, unpack_from
import sys

import pefile


RT_ICON, RT_GROUP_ICON, RT_VERSION = 3, 14, 16
EN_US = 0x409
PRODUCT = "Open Desktop"
COMPANY = "Open Desktop contributors"
kernel = C.WinDLL("kernel32", use_last_error=True)
begin = kernel.BeginUpdateResourceW
begin.argtypes = (W.LPCWSTR, W.BOOL)
begin.restype = W.HANDLE
update = kernel.UpdateResourceW
update.argtypes = (W.HANDLE, W.LPVOID, W.LPVOID, W.WORD, W.LPVOID, W.DWORD)
update.restype = W.BOOL
end = kernel.EndUpdateResourceW
end.argtypes = (W.HANDLE, W.BOOL)
end.restype = W.BOOL


def version_info(pe, version):
    """Keep the engine file version and original filename in VS_VERSIONINFO."""
    def wide(value):
        return (value + "\0").encode("utf-16le")

    def aligned(data):
        return data + bytes(-len(data) % 4)

    def block(key, value=b"", children=(), text=True):
        size = len(value) // 2 if text else len(value)
        data = aligned(pack("<HHH", 0, size, text) + wide(key)) + value
        for child in children:
            data = aligned(data) + child
        return pack("<H", len(data)) + data[2:]

    info = pe.VS_FIXEDFILEINFO[0]
    major, minor, patch = map(int, version.split("."))
    info.ProductVersionMS = major << 16 | minor
    info.ProductVersionLS = patch << 16
    fields = {k.decode(): v.decode() for k, v in pe.FileInfo[0][0].StringTable[0].entries.items()}
    fields.update(ProductName=PRODUCT, ProductShortName=PRODUCT, ProductVersion=version,
                  FileDescription=PRODUCT, CompanyName=COMPANY, CompanyShortName=COMPANY,
                  LegalCopyright="Copyright The Chromium Authors and Open Desktop contributors")
    strings = block("040904b0", children=[block(k, wide(v)) for k, v in fields.items()])
    translation = block("Translation", pack("<HH", EN_US, 1200), text=False)
    return block("VS_VERSION_INFO", info.__pack__(),
                 [block("StringFileInfo", children=[strings]),
                  block("VarFileInfo", children=[translation])], text=False)


def resources(pe):
    pe.parse_data_directories([pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_RESOURCE"]])
    return {(str(t.name) if t.name else t.id, str(k.name) if k.name else k.id, lang.id):
            pe.get_data(lang.data.struct.OffsetToData, lang.data.struct.Size)
            for t in pe.DIRECTORY_ENTRY_RESOURCE.entries
            for k in t.directory.entries for lang in k.directory.entries}


def brand(path, group, icon, version):
    with pefile.PE(str(path), fast_load=True) as pe:
        if pe.OPTIONAL_HEADER.DATA_DIRECTORY[4].Size:
            raise ValueError(f"Refusing to modify signed file {path}")
        before = resources(pe)
        changes = {(RT_VERSION, 1, EN_US): version_info(pe, version)}

    # Chromium 160 has four main icon frames. Reuse their IDs and allocate
    # additional frames after the other shell icons and the DLL throbbers.
    key = (RT_GROUP_ICON, group, EN_US)
    ids = [entry[-1] for entry in iter_unpack("<BBBBHHIH", before[key][6:])]
    count = unpack_from("<HHH", icon)[2]
    if len(ids) != 4 or count != 8:
        raise ValueError(f"Unexpected icon layout in {path}")
    last = max(i for t, i, lang in before if t == RT_ICON)
    ids.extend(range(last + 1, last + 1 + count - len(ids)))
    directory = icon[:6]
    for index, rid in enumerate(ids):
        w, h, colors, reserved, _, depth, size, offset = unpack_from("<BBBBHHII", icon, 6 + 16 * index)
        frame = icon[offset:offset + size]
        if w != h or depth != 32 or len(frame) != size:
            raise ValueError("Invalid Open Desktop icon frame")
        changes[RT_ICON, rid, EN_US] = frame
        directory += pack("<BBBBHHIH", w, h, colors, reserved, 1, depth, size, rid)
    changes[key] = directory

    handle = begin(str(path), False)
    if not handle:
        raise C.WinError(C.get_last_error())
    try:
        for (kind, name, lang), data in changes.items():
            ident = C.c_wchar_p(name) if isinstance(name, str) else name
            if not update(handle, kind, ident, lang, data, len(data)):
                raise C.WinError(C.get_last_error())
    except BaseException:
        end(handle, True)
        raise
    if not end(handle, False):
        raise C.WinError(C.get_last_error())
    with pefile.PE(str(path), fast_load=True) as pe:
        if resources(pe) != before | changes:
            raise ValueError(f"Unexpected resource changes in {path}")
    print(f"{path.name}: verified {group}, {count} frames and version info")


if __name__ == "__main__":
    stage, version = sys.argv[1:]
    icon = (Path(__file__).parent.parent / "branding/windows/OpenDesktop.ico").read_bytes()
    # chrome/app/chrome_exe.rc names the shell group. chrome/browser/win/app_icon.cc
    # loads the numeric IDR_MAINFRAME (chrome/app/chrome_dll_resource.h) from the DLL.
    brand(Path(stage) / "chrome.exe", "IDR_MAINFRAME", icon, version)
    brand(Path(stage) / "chrome.dll", 101, icon, version)
