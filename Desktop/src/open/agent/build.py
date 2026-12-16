"""Build the self-contained CLI next to the target browser, including cross builds."""
import os
from pathlib import Path
import subprocess
import sys

target, cpu, browser, output = sys.argv[1:]
env = dict(os.environ, CGO_ENABLED="0", GOENV="off", GOWORK="off",
           GOTOOLCHAIN="local", GOPROXY="off",
           GOOS={"mac": "darwin", "win": "windows", "linux": "linux"}[target],
           GOARCH={"x64": "amd64", "arm64": "arm64"}[cpu])
subprocess.run(["go", "build", "-trimpath", "-buildvcs=false",
                "-ldflags", f"-s -w -X 'main.browserName={browser}'",
                "-o", str(Path(output).resolve()), "."],
               check=True, cwd=Path(__file__).parent, env=env)
