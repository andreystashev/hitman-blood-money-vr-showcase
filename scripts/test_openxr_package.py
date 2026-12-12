"""Run the Windows package manifest fixture; no runtime/game/compiler required."""
from pathlib import Path
import subprocess


if __name__ == "__main__":
    script = Path(__file__).with_name("test-openxr-package.ps1")
    raise SystemExit(subprocess.call([
        "powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(script)
    ]))
