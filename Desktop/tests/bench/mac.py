"""macOS probes. Read window metadata only. Never capture a screen or window."""
import ctypes as c
import os
import plistlib
import re
import subprocess
import time

lib = c.CDLL(None, use_errno=True)
objc = c.CDLL("/usr/lib/libobjc.A.dylib")
foundation = c.CDLL("/System/Library/Frameworks/Foundation.framework/Foundation")
cg = c.CDLL("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics")
cf = c.CDLL("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")
ptr = c.c_void_p
u64 = c.c_uint64


def bind(dll, name, result, *args):
    f = getattr(dll, name)
    f.restype, f.argtypes = result, args
    return f


get_class = bind(objc, "objc_getClass", ptr, c.c_char_p)
selector = bind(objc, "sel_registerName", ptr, c.c_char_p)
send = bind(objc, "objc_msgSend", c.c_long, ptr, ptr)
info = send(get_class(b"NSProcessInfo"), selector(b"processInfo"))
copy_windows = bind(cg, "CGWindowListCopyWindowInfo", ptr, c.c_uint, c.c_uint)
main_display = bind(cg, "CGMainDisplayID", c.c_uint32)
copy_mode = bind(cg, "CGDisplayCopyDisplayMode", ptr, c.c_uint32)
mode_width = bind(cg, "CGDisplayModeGetWidth", c.c_size_t, ptr)
mode_height = bind(cg, "CGDisplayModeGetHeight", c.c_size_t, ptr)
mode_pixel_width = bind(cg, "CGDisplayModeGetPixelWidth", c.c_size_t, ptr)
mode_refresh = bind(cg, "CGDisplayModeGetRefreshRate", c.c_double, ptr)
release_mode = bind(cg, "CGDisplayModeRelease", None, ptr)
serialize = bind(cf, "CFPropertyListCreateData", ptr, ptr, ptr, c.c_long, c.c_ulong, ptr)
data_bytes = bind(cf, "CFDataGetBytePtr", ptr, ptr)
length = bind(cf, "CFDataGetLength", c.c_long, ptr)
release = bind(cf, "CFRelease", None, ptr)


def display():
    mode = copy_mode(main_display())
    if not mode:
        raise RuntimeError("No main display mode")
    try:
        width = int(mode_width(mode))
        height = int(mode_height(mode))
        scale = round(mode_pixel_width(mode) / width, 2) if width else 0
        refresh = round(mode_refresh(mode), 2)
        return [width, height, scale, refresh]
    finally:
        release_mode(mode)


def windows():
    items = copy_windows(1 | 16, 0)  # on screen, exclude desktop elements
    if not items:
        raise RuntimeError("No window server")
    try:
        data = serialize(None, items, 200, 0, None)
        if not data:
            raise RuntimeError("Cannot encode window metadata")
        try:
            rows = plistlib.loads(c.string_at(data_bytes(data), length(data)))
        finally:
            release(data)
    finally:
        release(items)
    return [(w["kCGWindowOwnerPID"], w["kCGWindowBounds"]) for w in rows
            if w["kCGWindowLayer"] == 0 and w["kCGWindowAlpha"] > 0]


def output(*args):
    return subprocess.check_output(args, text=True).strip()


def conditions():
    power = output("pmset", "-g", "batt").splitlines()[0].split("'")[1]
    therm = output("pmset", "-g", "therm")
    return dict(at=time.time(), power=power, thermal=send(info, selector(b"thermalState")),
                pmset=therm, load=os.getloadavg()[0],
                pressure=int(output("sysctl", "-n", "kern.memorystatus_vm_pressure_level")))


def issues(state, before=True):
    bad = []
    if before and state["load"] > 3.5:
        bad.append("load1 > 3.5")
    if state["pressure"] != 1:
        bad.append("memory pressure not normal")
    limits = re.findall(r"CPU_(?:Speed|Scheduler)_Limit\s*=\s*(\d+)", state["pmset"])
    if state["thermal"] not in (0, 1) or any(int(n) < 100 for n in limits):
        bad.append("thermal or CPU limit")
    return bad


def processes():
    # No command lines, file handles, URLs or profile paths from other apps.
    table = {}
    for line in output("ps", "-axo", "pid=,ppid=").splitlines():
        pid, parent = map(int, line.split())
        ids = (u64 * 5)()
        ok = lib.proc_pidinfo(pid, 20, 0, ids, c.sizeof(ids)) == c.sizeof(ids)
        table[pid] = (parent, lib.responsibility_get_pid_responsible_for_pid(pid), ids[0] if ok else None)
    return table


def usage(group):
    # xnu osfmk/mach/coalition.h, coalition_resource_usage prefix.
    stats = (u64 * 128)()
    if lib.coalition_info_resource_usage(u64(group), stats, c.sizeof(stats)):
        raise OSError(c.get_errno(), "coalition_info_resource_usage")
    scale = (c.c_uint * 2)()
    lib.mach_timebase_info(scale)
    return dict(started=stats[0], exited=stats[1], cpu_s=stats[3] * scale[0] / scale[1] / 1e9)


def footprint(pid):
    # xnu bsd/sys/resource.h, rusage_info_v0, UUID + eight uint64 fields.
    buf = (u64 * 12)()
    if lib.proc_pid_rusage(pid, 0, buf):
        raise OSError(c.get_errno(), f"proc_pid_rusage({pid})")
    return buf[9]


def census(root, existing):
    table = processes()
    group = table[root][2]
    if not group or group in existing:
        raise RuntimeError("Resource coalition shared with pre-existing processes")
    members = {pid for pid, (_, _, g) in table.items() if g == group}
    for pid, (parent, responsible, _) in table.items():
        if pid not in members and (parent in members or responsible in members):
            raise RuntimeError(f"Unaccounted process {pid} outside resource coalition")
    stats = usage(group)
    if stats["started"] - stats["exited"] != len(members):
        raise RuntimeError("Incomplete or changing resource coalition")
    sizes = {pid: footprint(pid) for pid in sorted(members)}
    end = usage(group)
    if end["started"] != stats["started"] or end["exited"] != stats["exited"]:
        raise RuntimeError("Resource coalition changed during snapshot")
    return dict(group=group, bytes_by_pid=sizes, stats=stats)


def cpu_users():
    # ucomm is the kernel's short process name, never argv or a process title.
    rows = []
    for line in output("ps", "-Aco", "%cpu=,ucomm=").splitlines():
        share, name = line.split(None, 1)
        rows.append(dict(name=name.strip(), cpu=float(share)))
    return sorted(rows, key=lambda row: row["cpu"], reverse=True)


def scanners(users):
    return [row for row in users if
            row["name"].lower().startswith(("syspolicyd", "corespotlightd", "xprotect"))]


def scanning(users):
    return sum(row["cpu"] for row in scanners(users)) >= 1
