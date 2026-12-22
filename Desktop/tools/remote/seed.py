"""Fill a new scheduler's NativeLink v1.8.3 filesystem store before startup."""
import hashlib
from pathlib import Path
import tarfile
import sys

# The d2 filenames use the digest, length and SHA-256 function number.
store = Path("/opt/e3/data/cas/d2")
store.mkdir(parents=True, exist_ok=True)
count = 0
with tarfile.open(fileobj=sys.stdin.buffer, mode="r|") as archive:
    for member in archive:
        if not member.isfile():
            continue
        data = archive.extractfile(member).read()
        key = f"{hashlib.sha256(data).hexdigest()}-{len(data)}-0"
        path = store / key
        if not path.exists():
            path.write_bytes(data)
            count += 1
if not count:
    sys.exit("empty seed")
print("seeded", count, "new blobs")
