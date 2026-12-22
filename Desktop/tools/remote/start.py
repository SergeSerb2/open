"""Launch on the M5 from ~/Developer/open-desktop with a persistent log."""
from pathlib import Path
import os
import subprocess
import sys
import time

scripts = Path.home() / "Library/Caches/OpenRE/scripts"
# A holder can disappear while queue.sh reads its process details.
# Retry only the inspection, before opening a log or starting any job.
for attempt in range(3):
    if subprocess.run([scripts / "queue.sh"]).returncode == 0:
        break
    time.sleep(1)
else:
    sys.exit("could not read the heavy.sh queue")
with open(sys.argv[1], "xb") as log:
    job = subprocess.Popen(
        [sys.executable, "-u", Path(__file__).with_name("guard.py"), *sys.argv[2:]],
        env=dict(os.environ, OPEN_HEAVY_EXCLUSIVE="1"),
        stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
        start_new_session=True)
print(job.pid)
