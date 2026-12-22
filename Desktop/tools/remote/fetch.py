"""Download verified parts over the coordinator's private SSH tunnel."""
import hashlib
from pathlib import Path
import re
import sys
import time
import urllib.request


def get(name):
    return urllib.request.urlopen(f"http://127.0.0.1:{int(sys.argv[1])}/{name}", timeout=120)


def fetch(filename, digest):
    dest = Path(filename)
    if dest.exists():
        with dest.open("rb") as f:
            if hashlib.file_digest(f, "sha256").hexdigest() == digest:
                print("reuse", filename)
                return
    tmp = dest.with_suffix(".download")
    for attempt in range(5):
        try:
            h = hashlib.sha256()
            with get(filename) as src, tmp.open("wb") as out:
                while block := src.read(1024 * 1024):
                    h.update(block)
                    out.write(block)
            if h.hexdigest() != digest:
                raise OSError(f"checksum mismatch {filename}")
            tmp.replace(dest)
            print("verified", filename)
            return
        except OSError:
            if attempt == 4:
                raise
            time.sleep(5)


for manifest, pattern in [("manifest", r"chromium\.tar\.zst"), ("mac.sha256", r"mac\.part\.\d{4}")]:
    with get(manifest) as response:
        lines = response.read().decode("ascii").splitlines()
    if not lines:
        raise ValueError("empty " + manifest)
    for line in lines:
        digest, name = line.split()
        if not re.fullmatch(pattern, name):
            raise ValueError(name)
        fetch(name, digest)
    Path(manifest).write_text("\n".join(lines) + "\n")
