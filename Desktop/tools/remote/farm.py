"""Own one ephemeral NativeLink wave on the Linux coordinator."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
import json
from pathlib import Path
import secrets
import shlex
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
    result = json.loads(boat(*args))
    return result.get("sandbox", result)["id"]


def cleanup(label):
    if json.loads(boat("list", "--label", label))["sandboxes"]:
        print(boat("delete", "--yes", "--label", label))
    for _ in range(30):
        state = json.loads(boat("list", "--label", label))
        if not state["sandboxes"]:
            print("boat list --label", label, state)
            return
        time.sleep(2)
    raise RuntimeError(f"check boat list --label {label}")


@contextmanager
def wave(workers, ttl):
    label = "open-mac=" + secrets.token_hex(8)
    print("wave", label, flush=True)
    tunnels = []
    with tempfile.TemporaryDirectory() as tmp:
        key = Path(tmp) / "worker"
        subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", key], check=True)
        pub = key.with_suffix(".pub").read_text().strip()
        restrict = ('restrict,port-forwarding,command="/bin/false",'
                    'permitopen="127.0.0.1:50051",permitopen="127.0.0.1:50061"')
        setup = "sudo mkdir -p /opt/e3 && sudo chown user:user /opt/e3 && cp ~/e3/* /opt/e3/"
        try:
            scheduler = new(label, "open-mac-scheduler", ttl, {
                "e3/nativelink-scheduler.json5": KIT / "nativelink-scheduler.json5",
                "e3/setup-node.sh": KIT / "setup-node.sh",
            })
            identity = boat("ssh", scheduler, f"""set -e
{setup}
bash /opt/e3/setup-node.sh scheduler >&2
mkdir -p /opt/e3/data /opt/e3/log ~/.ssh
echo {shlex.quote(restrict + ' ' + pub)} >> ~/.ssh/authorized_keys
setsid nohup /opt/e3/nativelink /opt/e3/nativelink-scheduler.json5 > /opt/e3/log/scheduler.log 2>&1 </dev/null &
sleep 2
(echo > /dev/tcp/127.0.0.1/50051)
ip -6 -o addr show scope global | awk '{{print $4}}' | cut -d/ -f1 | head -1
cut -d' ' -f1,2 /etc/ssh/ssh_host_ed25519_key.pub""")
            ip, hostkey = identity.splitlines()[-2:]
            if ":" not in ip or not hostkey.startswith("ssh-ed25519 "):
                raise ValueError("scheduler SSH identity missing")

            def worker(n):
                name = f"open-mac-w{n}"
                node = new(label, name, ttl, {
                    ".ssh/e3_worker": key,
                    "e3/setup-node.sh": KIT / "setup-node.sh",
                    "e3/nativelink-worker.json5": KIT / "nativelink-worker.json5",
                    "e3/worker-up.sh": KIT / "worker-up.sh",
                })
                print(name, boat("ssh", node, f"""set -e
chmod 600 ~/.ssh/e3_worker
{setup}
bash /opt/e3/worker-up.sh {shlex.join([ip, hostkey, name, "8"])}"""), flush=True)

            with ThreadPoolExecutor(max_workers=4) as executor:
                list(executor.map(worker, range(workers)))
            ports = [str(p) for p in range(50101, 50107)]
            for port in ports:
                tunnels.append(subprocess.Popen(["boat", "--no-update", "forward", scheduler,
                                                 "--local", port, "--remote", "50051"]))
            tunnels.append(subprocess.Popen([sys.executable, KIT / "rr-proxy.py", "50051", *ports]))
            tunnels.append(subprocess.Popen(["ssh", "-NT", "-o", "ExitOnForwardFailure=yes",
                                             "-R", "127.0.0.1:50051:127.0.0.1:50051", "m5"]))
            time.sleep(4)
            if any(p.poll() is not None for p in tunnels):
                raise RuntimeError("tunnel startup failed")
            yield scheduler
        finally:
            for p in tunnels:
                p.terminate()
            cleanup(label)
