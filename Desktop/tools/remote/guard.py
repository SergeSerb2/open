"""M5 watchdog. Each heavy.sh ticket owns a fresh child session."""
import os
import shutil
import signal
import subprocess
import sys
import time


def sample():
    pressure = int(subprocess.check_output(
        ["sysctl", "-n", "kern.memorystatus_vm_pressure_level"]))
    return pressure, os.getloadavg()[0], shutil.disk_usage(".").free / 2**30


def owned(sid, pid):
    try:
        return os.getsid(pid) == sid
    except (ProcessLookupError, PermissionError):
        return False


def processes(sid):
    # The Siso helper and each local command can have separate process groups.
    rows = subprocess.check_output(["ps", "-axo", "pid=,ppid=,comm="], text=True)
    result = {}
    for row in rows.splitlines():
        pid, parent, exe = row.split(None, 2)
        if owned(sid, int(pid)):
            result[int(pid)] = (int(parent), os.path.basename(exe))
    return result


def send(sid, sig):
    for pid in processes(sid):
        if owned(sid, pid):
            try:
                os.kill(pid, sig)
            except ProcessLookupError:
                pass


def run():
    if os.environ.get("OPEN_HEAVY_KIND") != "exclusive":
        sys.exit("exclusive heavy.sh required")
    pressure, load, free = sample()
    print("preflight", pressure, load, free)
    if pressure >= 2 or load >= 8 or free < 45:
        sys.exit("unsafe start")
    start = time.monotonic()
    job = subprocess.Popen(sys.argv[1:], start_new_session=True)
    paused = False
    peak = load
    max_actions = max_python = max_procs = 0
    try:
        while job.poll() is None:
            pressure, load, free = sample()
            peak = max(peak, load)
            if free < 25:
                raise RuntimeError("disk below 25 GiB")
            if pressure >= 2 or load > 20:
                if not paused:
                    print("pause", pressure, load, free)
                paused = True
                send(job.pid, signal.SIGSTOP)
            elif paused and load < 8:
                print("resume", pressure, load, free)
                send(job.pid, signal.SIGCONT)
                paused = False
            procs = processes(job.pid)
            # Count top-level commands of Siso and its spawn helper, including
            # shell actions. Also count nested Python processes independently.
            siso = {p for p, (_, exe) in procs.items() if exe == "siso"}
            actions = [exe for parent, exe in procs.values()
                       if parent in siso and exe != "siso"]
            python = sum(exe.lower().startswith("python") for _, exe in procs.values())
            if len(actions) > max_actions or python > max_python:
                print("sample", round(time.monotonic()-start, 1), "actions", actions,
                      "python", python, "load", load, "free", free)
            max_actions = max(max_actions, len(actions))
            max_python = max(max_python, python)
            max_procs = max(max_procs, len(procs))
            if max_actions > 6 or (siso and python > 6):
                raise RuntimeError("local cap exceeded")
            try:
                job.wait(timeout=0.5)
            except subprocess.TimeoutExpired:
                pass
        return job.returncode
    finally:
        send(job.pid, signal.SIGKILL)
        job.wait()
        print(f"wall={time.monotonic()-start:.1f}s peak_load={peak:.2f} "
              f"free={free:.1f}GiB processes={max_procs} actions={max_actions} "
              f"python={max_python} child_exit={job.returncode}")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    try:
        status = run()
    except BaseException:
        print("guard=failed")
        raise
    print(f"guard={status}")
    sys.exit(status)
