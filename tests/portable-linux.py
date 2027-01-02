"""Exercise the actual Linux swap code from a disposable test_util copy."""
import fcntl
import hashlib
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import tarfile
import tempfile
import time


def digest(path):
    with path.open("rb") as stream:
        return hashlib.sha256(stream.read()).digest()


def reader_started(group, exe):
    for proc in Path("/proc").iterdir():
        if proc.name.isdecimal():
            try:
                if os.getpgid(int(proc.name)) == group and exe.samefile(proc / "exe"):
                    return True
            except (FileNotFoundError, PermissionError, ProcessLookupError):
                continue
    return False


def check(tool, package, version, root):
    root.chmod(0o700)
    bin_dir = root / "usr/bin"
    share = root / "usr/share/steadfastpdf"
    for folder in (bin_dir, share):
        folder.mkdir(parents=True)
    exe = bin_dir / "steadfastpdf"
    shutil.copyfile(tool, exe)
    exe.chmod(0o755)
    original = digest(exe)
    marker = share / "package.txt"
    marker.write_bytes(b"Kind: tar\nKey: tar-x86_64\n")
    note = bin_dir / "keep.txt"
    note.write_bytes(b"untouched")
    env = dict(os.environ, HOME=str(root), XDG_CONFIG_HOME=str(root / "config"),
               XDG_CACHE_HOME=str(root / "cache"), XDG_DATA_HOME=str(root / "data"))
    prefs = bin_dir / "SumatraPDF-settings.txt"
    prefs.write_text("OfflineMode = true\nCheckForUpdates = false\nSaveSessionInterval = 17\n", encoding="utf-8")
    with tarfile.open(package, "r:xz") as tar:
        reader = tar.extractfile(f"steadfastpdf-{version}/usr/bin/steadfastpdf")
        expected = hashlib.sha256(reader.read()).digest()
    if original == expected:
        raise RuntimeError("identical fixture and reader")

    for mode in ("shared", "cancel", "locked", "rollback", "apply"):
        bin_dir.chmod(0o775 if mode == "shared" else 0o755)
        before = exe.stat()
        with exe.open("rb") as lock:
            if mode == "locked":
                fcntl.flock(lock, fcntl.LOCK_EX)
            args = [exe, "-test-linux-tar", mode, package, "v" + version]
            proc = subprocess.Popen(args, cwd=root, env=env, start_new_session=True)
            try:
                if proc.wait(timeout=45) != 0:
                    raise RuntimeError(f"{mode}: fixture failed")
                if mode == "apply":
                    time.sleep(8)
                    if digest(exe) != expected or not reader_started(proc.pid, exe):
                        raise RuntimeError("packaged reader was not running after swap")
                elif exe.stat().st_ino != before.st_ino or digest(exe) != original:
                    raise RuntimeError(f"{mode}: original changed")
                if mode == "rollback" and exe.stat().st_ctime_ns == before.st_ctime_ns:
                    raise RuntimeError("rollback did not perform the exchange")
            finally:
                # The fixture and its relaunched reader have a private process group.
                try:
                    os.killpg(proc.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                proc.wait()
        if not re.search(r"(?m)^SaveSessionInterval\s*=\s*17\s*$", prefs.read_text(encoding="utf-8-sig")):
            raise RuntimeError(f"{mode}: portable settings lost")
        if list(bin_dir.glob(".steadfastpdf-new-*")) or note.read_bytes() != b"untouched":
            raise RuntimeError(f"{mode}: stale staging file or changed neighbour")
        print(f"Linux portable update {mode} passed", flush=True)


with tempfile.TemporaryDirectory(prefix="portable reader ") as tmp:
    check(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), sys.argv[3], Path(tmp))
