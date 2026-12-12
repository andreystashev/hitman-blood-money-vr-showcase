"""Run Windows packaging script fixtures; no game EXE argument is consumed."""
from pathlib import Path
import subprocess
import sys

scripts = Path(__file__).resolve().parent
for name in ("test-vr-profile.ps1", "test-installer-workflow.ps1", "test-launch-dispatch.ps1"):
    result = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass",
                             "-File", str(scripts / name)],
                            creationflags=subprocess.CREATE_NO_WINDOW, timeout=60,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, encoding="utf-8", errors="replace")
    print(result.stdout, end="", flush=True)
    if result.returncode:
        sys.exit(result.returncode)
