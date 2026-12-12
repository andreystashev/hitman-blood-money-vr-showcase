#!/usr/bin/env python3
import sys
from vr_build.cli import main


if __name__ == "__main__":
    if sys.version_info < (3, 11):
        print("Python 3.11 or newer is required.", file=sys.stderr)
        sys.exit(1)
    try:
        sys.exit(main())
    except (OSError, RuntimeError, ValueError) as error:
        print(f"VR command failed: {error}", file=sys.stderr)
        sys.exit(1)
