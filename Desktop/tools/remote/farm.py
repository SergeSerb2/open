"""Own one ephemeral NativeLink wave on the Linux coordinator."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack, contextmanager
import hashlib
import json
import os
import signal
from pathlib import Path
import re
import secrets
import shlex
import socket
import subprocess
import sys
import tempfile
import time

KIT = Path(__file__).resolve().parent


def boat(*args):
    return subprocess.check_output(["boat", "--no-update", *args], text=True).strip()


def new(label, name, ttl, files):
    args = ["new", "--json", "--no-env", "--no-monitoring", "--no-snapshots",
            "--type", "large", "--ttl", str(ttl), "--name", name, "--label", label]
    for dst, src in files.items():
        args.extend(["--file", f"{dst}={src}"])
    events = [json.loads(line) for line in boat(*args).splitlines()]
    ready = next(event for event in events if event["event"] == "ready")
    return ready["id"]


def cleanup(label):
    machines = json.loads(boat("list", "--label", label))["sandboxes"]
    for machine in machines:
        try:
            print("usage", boat("usage", machine["id"]), flush=True)
        except subprocess.CalledProcessError:
            print("check billing for", machine["id"])
    if machines:
        print(boat("delete", "--yes", "--label", label))
    for _ in range(30):
        state = json.loads(boat("list", "--label", label))
        if not state["sandboxes"]:
            print("boat list --label", label, state)
            remaining = json.loads(boat("list"))["sandboxes"]
            print("boat list count", len(remaining), flush=True)
            return
        time.sleep(2)
    raise RuntimeError(f"check boat list --label {label}")


def check_budget(reserved, baseline):
    limits = json.loads(boat("billing"))["limits"]
    used = limits["creditUsedSeconds"] - baseline
    print("charged seconds", used, "max next charge", reserved, flush=True)
    if used < 0 or used + reserved > 200 * 3600:
        raise RuntimeError("wave would exceed the 200-hour budget")
    if limits["keepGoing"]["enabled"] or limits["creditBalanceSeconds"] < reserved:
        raise RuntimeError("check included hours and extra-starts")


def download_parts(sandbox, pack):
    boat("scp", f"{sandbox}:/opt/e3/export/mac.sha256", pack / "mac.sha256")

    def download(line):
        expected, name = line.split()
        if not re.fullmatch(r"mac\.part\.\d{4}", name):
            raise ValueError(name)
        path = pack / name

        def valid():
            with path.open("rb") as f:
                return hashlib.file_digest(f, "sha256").hexdigest() == expected

        if path.exists() and valid():
            return
        for _ in range(3):
            try:
                boat("scp", f"{sandbox}:/opt/e3/export/{name}", path)
                if valid():
                    print("received", name, flush=True)
                    return
            except subprocess.CalledProcessError:
                time.sleep(2)
        raise RuntimeError("transfer failed " + name)

    with ThreadPoolExecutor(max_workers=6) as pool:
        list(pool.map(download, (pack / "mac.sha256").read_text().splitlines()))


def bootstrap(cache, versions, baseline):
    ttl = 4 * 3600
    check_budget(2 * ttl, baseline)
    label = "open-mac=" + secrets.token_hex(8)
    print("bootstrap", label, flush=True)
    pack = cache / "cache"
    pack.mkdir(parents=True, exist_ok=True)
    try:
        sandbox = new(label, "open-mac-prep", ttl, {
            "e3/VERSIONS": versions,
            "e3/bootstrap.sh": KIT / "bootstrap.sh",
            "e3/boat-deps.sh": KIT / "boat-deps.sh",
            "e3/export.sh": KIT / "export.sh",
            "e3/seed-inputs.sh": KIT / "seed-inputs.sh",
        })
        subprocess.run(["boat", "--no-update", "ssh", sandbox, "bash ~/e3/bootstrap.sh"],
                       check=True)
        download_parts(sandbox, pack)
        for dest, files in ((pack, ["chromium.tar.zst", "manifest"]),
                            (cache, ["sources.zst", "nativelink-batch4m", "scheduler.sha256"])):
            for f in files:
                boat("scp", f"{sandbox}:/opt/e3/export/{f}", dest / f)
            subprocess.run(["sha256sum", "-c", files[-1]], cwd=dest, check=True)
    finally:
        cleanup(label)


@contextmanager
def wave(workers, ttl, cache, baseline):
    machines = 1 if workers == 1 else workers + 1
    check_budget(2 * machines * ttl, baseline)
    label = "open-mac=" + secrets.token_hex(8)
    print("wave", label, flush=True)
    tunnels = []
    with tempfile.TemporaryDirectory() as tmp:
        key = Path(tmp) / "worker"
        authorize = ""
        worker_files = {
            "e3/nativelink-worker.json5": KIT / "nativelink-worker.json5",
            "e3/worker-up.sh": KIT / "worker-up.sh",
        }
        if workers > 1:
            subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", key], check=True)
            pub = key.with_suffix(".pub").read_text().strip()
            restrict = ('restrict,port-forwarding,command="/bin/false",'
                        'permitopen="127.0.0.1:50051",permitopen="127.0.0.1:50061"')
            authorize = f"echo {shlex.quote(restrict + ' ' + pub)} >> ~/.ssh/authorized_keys"
        setup = "sudo mkdir -p /opt/e3 && sudo chown user:user /opt/e3 && cp ~/e3/* /opt/e3/"
        try:
            scheduler = new(label, "open-mac-scheduler", ttl, {
                "e3/nativelink-scheduler.json5": KIT / "nativelink-scheduler.json5",
                "e3/seed.py": KIT / "seed.py",
                **(worker_files if workers == 1 else {}),
                "e3/setup-node.sh": KIT / "setup-node.sh",
            })
            if cache:
                print("seeding", scheduler, flush=True)
                files = ["nativelink-batch4m", "scheduler.sha256"]
                if workers > 1:
                    files.append("sources.zst")
                with ThreadPoolExecutor(max_workers=3) as executor:
                    list(executor.map(lambda f: boat("scp", cache / f, f"{scheduler}:e3/{f}"), files))
                seed = """cd /opt/e3
grep ' nativelink-batch4m$' scheduler.sha256 | sha256sum -c -
install -m755 nativelink-batch4m nativelink"""
                if workers > 1:
                    seed += """
sha256sum -c scheduler.sha256
zstd -dc sources.zst | python3 seed.py"""
            else:
                seed = "bash /opt/e3/setup-node.sh scheduler"
            if workers == 1:
                ready = "bash /opt/e3/worker-up.sh local - open-mac-w0 4"
            else:
                ready = """ip -6 -o addr show scope global | awk '{print $4}' | cut -d/ -f1 | head -1
cut -d' ' -f1,2 /etc/ssh/ssh_host_ed25519_key.pub"""
            identity = boat("ssh", scheduler, f"""set -eo pipefail
{setup}
{seed}
mkdir -p /opt/e3/data /opt/e3/log ~/.ssh
{authorize}
setsid nohup /opt/e3/nativelink /opt/e3/nativelink-scheduler.json5 > /opt/e3/log/scheduler.log 2>&1 </dev/null &
pid=$!
for i in $(seq 1 120); do
  if (echo > /dev/tcp/127.0.0.1/50051) 2>/dev/null; then break; fi
  kill -0 "$pid" 2>/dev/null || break
  sleep 1
done
(echo > /dev/tcp/127.0.0.1/50051) || {{ tail -c 1200 /opt/e3/log/scheduler.log >&2; exit 1; }}
{ready}""")
            if workers == 1:
                print("open-mac-w0", identity.splitlines()[-1], flush=True)
            else:
                ip, hostkey = identity.splitlines()[-2:]
                if ":" not in ip or not hostkey.startswith("ssh-ed25519 "):
                    raise ValueError("scheduler SSH identity missing")

                def worker(n):
                    name = f"open-mac-w{n}"
                    node = new(label, name, ttl, {
                        ".ssh/e3_worker": key,
                        "e3/setup-node.sh": KIT / "setup-node.sh",
                        **worker_files,
                    })
                    print(name, boat("ssh", node, f"""set -e
chmod 600 ~/.ssh/e3_worker
{setup}
bash /opt/e3/worker-up.sh {shlex.join([ip, hostkey, name, "8"])}"""), flush=True)

                with ThreadPoolExecutor(max_workers=4) as executor:
                    list(executor.map(worker, range(workers)))
            # Reserve distinct free loopback ports until each listener starts.
            with ExitStack() as stack:
                sockets = [stack.enter_context(socket.socket()) for _ in range(7)]
                for listener in sockets:
                    listener.bind(("127.0.0.1", 0))
                proxy, *ports = [str(s.getsockname()[1]) for s in sockets]
                for listener, port in zip(sockets[1:], ports):
                    listener.close()
                    tunnels.append(subprocess.Popen(["boat", "--no-update", "forward", scheduler,
                                                     "--local", port, "--remote", "50051"],
                                                    start_new_session=True))
                sockets[0].close()
                tunnels.append(subprocess.Popen([sys.executable, KIT / "rr-proxy.py", proxy, *ports]))
            tunnels.append(subprocess.Popen(["ssh", "-S", "none", "-NT", "-o", "ExitOnForwardFailure=yes",
                                             "-R", f"127.0.0.1:51051:127.0.0.1:{proxy}", "m5"]))
            time.sleep(4)
            if any(p.poll() is not None for p in tunnels):
                raise RuntimeError("tunnel startup failed")
            print("scheduler reachable", scheduler, flush=True)
            yield scheduler
        finally:
            for p in tunnels:
                if p.poll() is not None:
                    continue
                if os.getpgid(p.pid) == p.pid:
                    os.killpg(p.pid, signal.SIGTERM)
                else:
                    p.terminate()
            cleanup(label)
