#!/usr/bin/env python3
"""Exercise the packaged desktop's actual startup policy with a loopback server.

Uses the existing POSIX debug-control socket, never -for-testing. A positive
online control is required, so an unavailable transport cannot pass the test.
"""
from __future__ import annotations

import http.server
import os
import re
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path


# Read command numbers from the existing, authoritative control protocol enum,
# rather than maintaining a second set of numeric command IDs.
CONTROL = (Path(__file__).resolve().parent.parent / "tests/control.ts").read_text(encoding="utf-8")


def command_id(name: str) -> int:
    match = re.search(r"^\s*" + re.escape(name) + r"\s*=\s*(\d+),", CONTROL, re.M)
    if not match:
        raise ValueError(f"unknown control command {name}")
    return int(match.group(1))


def exact(sock: socket.socket, size: int) -> bytes:
    data = b""
    while len(data) < size:
        piece = sock.recv(size - len(data))
        if not piece:
            raise RuntimeError("control socket closed")
        data += piece
    return data


def request(sock: socket.socket, name: str, *args: str) -> tuple[int, str]:
    payload = struct.pack("<HH", command_id(name), 1)
    for arg in args:
        encoded = arg.encode("utf-8")
        payload += struct.pack("<HI", 3, len(encoded)) + encoded + b"\x00"
    payload += struct.pack("<H", 0)
    sock.sendall(struct.pack("<I", len(payload)) + payload)
    length, = struct.unpack("<I", exact(sock, 4))
    if not 10 <= length < 1_000_000:
        raise RuntimeError(f"invalid response size {length}")
    reply = exact(sock, length)
    ident, kind, status = struct.unpack_from("<HHi", reply)
    if ident != 1 or kind != 1:
        raise RuntimeError("invalid control result header")
    kind2, size = struct.unpack_from("<HI", reply, 8)
    if kind2 != 3 or len(reply) != 14 + size + 3 or reply[-3:] != b"\x00\x00\x00":
        raise RuntimeError("invalid control result string")
    return status, reply[14:14 + size].decode("utf-8")


def connect(path: Path, proc: subprocess.Popen) -> socket.socket:
    deadline = time.monotonic() + 20
    while time.monotonic() < deadline:
        if proc.poll() is not None:
            raise RuntimeError(f"reader exited during startup: {proc.returncode}")
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(15)
        try:
            sock.connect(str(path))
            return sock
        except OSError:
            sock.close()
            time.sleep(0.1)
    raise RuntimeError("reader did not expose its control socket")


def main() -> None:
    if len(sys.argv) != 3:
        raise SystemExit("usage: verify-posix-offline-mode.py <executable> <test-document>")
    exe, document = (Path(p).resolve() for p in sys.argv[1:])
    contents = document.read_bytes()
    hits: list[str] = []

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self) -> None:
            hits.append(self.path)
            self.send_response(200)
            self.send_header("Content-Type", "application/pdf")
            self.send_header("Content-Length", str(len(contents)))
            self.end_headers()
            self.wfile.write(contents)

        def log_message(self, *_args: object) -> None:
            pass

    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        url = f"http://127.0.0.1:{server.server_port}/sample.pdf"
        # Short pathname fits sockaddr_un on macOS and Linux.
        try:
            with tempfile.TemporaryDirectory(prefix="sf-off-", dir="/tmp") as root:
                root = Path(root)
                for offline in (True, False):
                    profile = root / str(int(offline)); profile.mkdir()
                    downloads = profile / "downloads"; downloads.mkdir()
                    setting = "true" if offline else "false"
                    prefs = profile / "SumatraPDF-settings.txt"
                    prefs.write_text(f"UiLanguage = en\nCheckForUpdates = false\nRestoreSession = false\nOfflineMode = {setting}\nEnableAI = true\nEnableOnlineTranslation = true\n", encoding="utf-8")
                    # No public update request, irrespective of test success.
                    env = os.environ.copy()
                    env.update(HOME=str(profile), XDG_CONFIG_HOME=str(profile / ".config"), XDG_CACHE_HOME=str(profile / ".cache"), XDG_DATA_HOME=str(profile / ".local" / "share"))
                    sockpath = profile / "ctl.sock"
                    with (profile / "log.txt").open("w+") as log:
                        proc = subprocess.Popen([str(exe), "-appdata", str(profile), "-dbg-control", str(sockpath), str(document)], cwd=profile, env=env, stdout=log, stderr=subprocess.STDOUT)
                        try:
                            with connect(sockpath, proc) as sock:
                                deadline = time.monotonic() + 20
                                while request(sock, "TestLayout", "get")[0] != 0:
                                    if time.monotonic() > deadline:
                                        raise RuntimeError("local document window not ready")
                                    time.sleep(0.1)
                                code, raw = request(sock, "TestGetPolicies")
                                bits = set(raw.splitlines())
                                want = {f"offline={int(offline)}", f"internet={int(not offline)}", f"httpAllowed={int(not offline)}", "disk=1", "prefs=1", "restricted=0"}
                                if code != 0 or not want <= bits:
                                    raise RuntimeError(f"wrong policy: {raw}")
                                code, raw = request(sock, "TestOpenFromUrl", url, str(downloads))
                                if offline:
                                    if code == 0 or hits or list(downloads.iterdir()):
                                        raise RuntimeError(f"offline URL open was not blocked: {raw}, {hits}")
                                    print("offline-posix: actual startup kept Internet disabled and the synthetic download untouched")
                                else:
                                    if code != 0:
                                        raise RuntimeError(f"positive URL open denied: {raw}")
                                    output = downloads / "sample.pdf"
                                    deadline = time.monotonic() + 20
                                    while not output.exists() or output.stat().st_size != len(contents):
                                        if time.monotonic() > deadline:
                                            raise RuntimeError("positive loopback download failed")
                                        time.sleep(0.1)
                                    if hits != ["/sample.pdf"] or output.read_bytes() != contents:
                                        raise RuntimeError(f"positive control did not retrieve the test document: {hits}")
                                    print("offline-posix: explicit online choice successfully downloaded the loopback test document")
                        except Exception:
                            log.flush(); log.seek(0); print(log.read(), file=sys.stderr)
                            raise
                        finally:
                            if proc.poll() is None:
                                proc.terminate()
                                try:
                                    proc.wait(timeout=5)
                                except subprocess.TimeoutExpired:
                                    proc.kill(); proc.wait(timeout=5)
        finally:
            server.shutdown(); thread.join(timeout=5)


if __name__ == "__main__":
    main()
