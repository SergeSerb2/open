"""M5 watchdog. Each heavy.sh ticket owns a fresh child session."""
import os
from pathlib import Path
import tempfile
import shutil
import signal
import subprocess
import sys
import time

from shared import free_percent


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


SCRIPTS = Path.home() / "Library/Caches/OpenRE/scripts"


def lease():
    # Keep the exclusive ticket until the supervisor closes its pipe. The
    # session can outlive a ticket only while stopped by the supervisor.
    if os.environ.get("OPEN_HEAVY_KIND") != "exclusive":
        sys.exit("exclusive heavy.sh required")
    print("acquired")
    if sys.stdin.readline().strip() == "start":
        job = subprocess.Popen([sys.executable, "-u", __file__, "work", *sys.argv[2:]],
                               start_new_session=True, stdin=subprocess.DEVNULL,
                               stdout=sys.stderr)
        print(job.pid)
    sys.stdin.read()


def acquire():
    start = time.monotonic()
    ticket = subprocess.Popen(
        [SCRIPTS / "heavy.sh", "taskpolicy", "-b", "nice", "-n", "10",
         sys.executable, "-u", __file__, "lease", *sys.argv[1:]],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
        start_new_session=True)
    if ticket.stdout.readline().strip() != "acquired":
        raise RuntimeError("failed to acquire heavy.sh")
    print("exclusive after", round(time.monotonic()-start, 1), "seconds")
    return ticket


def release(ticket):
    ticket.stdin.close()
    if ticket.wait():
        raise RuntimeError("heavy.sh failed")
    print("exclusive released")


def run(result):
    start = time.monotonic()
    ticket = sid = paused = None
    peak = max_actions = max_python = max_procs = 0
    status = None
    free = 0
    # The proof replays four compiler commands on the host.
    shared = Path(__file__).with_name("shared-m5").exists()
    limit = 16 if shared else 12
    if (any(arg.endswith("/compare.sh") for arg in sys.argv[1:])
            and not Path(__file__).with_name("local.sha256").exists()):
        limit = 8
    cap = 2 if shared else 6
    try:
        while not result.exists():
            pressure, load, free = sample()
            peak = max(peak, load)
            if free < (45 if sid is None else 25):
                raise RuntimeError(f"disk limit: {free:.1f} GiB free")
            if ticket and ticket.poll() is not None:
                raise RuntimeError("lost exclusive ticket")
            if not ticket or sid is None or paused is not None:
                memory = free_percent() if shared else None
                ready = pressure < 2 and load < limit
                if shared:
                    ready = ready and pressure == 1 and memory >= 45
            if not ticket:
                if not ready:
                    time.sleep(5)
                    continue
                ticket = acquire()
                continue  # recheck after any queue wait
            if sid is None:
                print("preflight", pressure, load, free, "memory_percent", memory, "cap", cap)
                if not ready:
                    release(ticket)
                    ticket = None
                    continue
                ticket.stdin.write("start\n")
                ticket.stdin.flush()
                sid = int(ticket.stdout.readline())
                print("session", sid)
            if pressure >= 2 or load > 20:
                if paused is None:
                    print("pause", pressure, load, free)
                    paused = time.monotonic()
                send(sid, signal.SIGSTOP)
            if paused is not None:
                if pressure < 2 and load < limit and ready:
                    print("resume", pressure, load, free)
                    send(sid, signal.SIGCONT)
                    paused = None
                elif time.monotonic() - paused >= 600:
                    release(ticket)
                    ticket = None
                    continue
            procs = processes(sid)
            if sid not in procs and not result.exists():
                raise RuntimeError("lost build session")
            siso = {p for p, (_, exe) in procs.items() if exe == "siso"}
            actions = [exe for parent, exe in procs.values()
                       if parent in siso and exe != "siso"]
            python = sum(exe.lower().startswith("python") for p, (_, exe) in procs.items()
                         if p != sid)
            if len(actions) > max_actions or python > max_python:
                print("sample", round(time.monotonic()-start, 1), "actions", actions,
                      "python", python, "load", load, "free", free)
            max_actions = max(max_actions, len(actions))
            max_python = max(max_python, python)
            max_procs = max(max_procs, len(procs))
            if max_actions > cap:
                raise RuntimeError("local cap exceeded")
            time.sleep(0.5)
        status = int(result.read_text())
        return status
    finally:
        if sid:
            send(sid, signal.SIGKILL)
        if ticket:
            release(ticket)
        print(f"wall={time.monotonic()-start:.1f}s peak_load={peak:.2f} "
              f"free={free:.1f}GiB processes={max_procs} actions={max_actions} "
              f"python={max_python} child_exit={status}")


if __name__ == "__main__":
    if sys.argv[1] == "lease":
        lease()
        sys.exit(0)
    if sys.argv[1] == "work":
        result = Path(sys.argv[2])
        tmp = result.with_suffix(".tmp")
        tmp.write_text(str(subprocess.call(sys.argv[3:])))
        tmp.replace(result)
        sys.exit(0)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    try:
        with tempfile.TemporaryDirectory(dir="climb") as tmp:
            result = Path(tmp).resolve() / "result"
            sys.argv.insert(1, str(result))
            status = run(result)
    except BaseException:
        print("guard=failed")
        raise
    print(f"guard={status}")
    sys.exit(status)
