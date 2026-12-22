"""Launch on the M5 from ~/Developer/open-desktop with a persistent log."""
from pathlib import Path
import os
import subprocess
import sys

scripts = Path.home() / "Library/Caches/OpenRE/scripts"
subprocess.run([scripts / "queue.sh"], check=True)
with open(sys.argv[1], "xb") as log:
    job = subprocess.Popen(
        [scripts / "heavy.sh", "taskpolicy", "-b", "nice", "-n", "10",
         sys.executable, "-u", Path(__file__).with_name("guard.py"), *sys.argv[2:]],
        env=dict(os.environ, OPEN_HEAVY_EXCLUSIVE="1"),
        stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
        start_new_session=True)
print(job.pid)
