"""Run Chromium's WebUI config and manifest steps with tsrs for this target."""
from pathlib import Path
import shutil
import subprocess
import sys

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tools/typescript'))
import ts_library


def compile_typescript(args):
    project = args[args.index('--project') + 1]
    cmd = ['tsrs', '-p', project]
    if '--listFilesOnly' in args:
        files = subprocess.check_output(cmd + ['--listFilesOnly'], text=True)
        # Chromium exempts its bundled compiler's standard library. Apply the
        # same rule to tsrs while retaining all project dependency checks.
        compiler_dir = Path(shutil.which('tsrs')).resolve().parent
        libraries = set(compiler_dir.glob('lib.*.d.ts'))
        return '\n'.join(f for f in files.splitlines() if Path(f) not in libraries)
    subprocess.run(['tsrs', '--noEmit', '-p', project], check=True)
    subprocess.run(cmd, check=True)


ts_library.typescript.RunTypeScript = compile_typescript
ts_library.main(sys.argv[1:])
