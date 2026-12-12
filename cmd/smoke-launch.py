#!/usr/bin/env python3
"""Launch a packaged SteadfastPDF executable in an isolated temporary home."""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: smoke-launch.py <executable> <document>", file=sys.stderr)
        return 2

    executable = Path(sys.argv[1]).resolve()
    document = Path(sys.argv[2]).resolve()
    if not executable.is_file():
        raise SystemExit(f"Executable not found: {executable}")
    if not os.access(executable, os.X_OK):
        raise SystemExit(f"File is not executable: {executable}")
    if not document.is_file():
        raise SystemExit(f"Test document not found: {document}")

    with tempfile.TemporaryDirectory(prefix="steadfastpdf-smoke-") as home:
        env = os.environ.copy()
        env.update(
            {
                "HOME": home,
                "XDG_CONFIG_HOME": str(Path(home) / ".config"),
                "XDG_CACHE_HOME": str(Path(home) / ".cache"),
                "XDG_DATA_HOME": str(Path(home) / ".local" / "share"),
            }
        )
        log_path = Path(home) / "application.log"
        with log_path.open("w+", encoding="utf-8") as log:
            process = subprocess.Popen(
                [str(executable), str(document)],
                cwd=home,
                env=env,
                stdin=subprocess.DEVNULL,
                stdout=log,
                stderr=subprocess.STDOUT,
            )
            try:
                deadline = time.monotonic() + 8
                while time.monotonic() < deadline:
                    result = process.poll()
                    if result is not None:
                        log.flush()
                        log.seek(0)
                        output = log.read()
                        print(output, end="")
                        raise SystemExit(
                            f"SteadfastPDF exited during startup with status {result}"
                        )
                    time.sleep(0.25)

                print(
                    f"SteadfastPDF stayed running for 8 seconds "
                    f"while opening {document.name} (pid {process.pid})."
                )
            finally:
                if process.poll() is None:
                    process.terminate()
                    try:
                        process.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        process.kill()
                        process.wait(timeout=5)

            log.flush()
            log.seek(0)
            output = log.read()
            if output:
                print(output, end="")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
