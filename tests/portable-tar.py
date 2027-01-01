"""Test the reader's actual streaming extractor with synthetic archives and a release."""
import io
import pathlib
import subprocess
import sys
import tarfile
import tempfile


def fixture(path, case):
    binary = b"\x7fELF\x02\x01\x01" + bytes(9) + b"\x03\0\x3e\0" + bytes(4096)
    if case == "wrong-arch":
        binary = binary[:18] + b"\xb7" + binary[19:]
    with tarfile.open(path, "w" if case == "plain" else "w:xz") as tar:
        def add(name, body=b"", link=None):
            member = tarfile.TarInfo("steadfastpdf-1.2.3/" + name)
            member.size = len(body)
            member.mode = 0o755
            if link:
                member.type = tarfile.SYMTYPE
                member.linkname = link
            tar.addfile(member, io.BytesIO(body))
        add("usr/bin/steadfastpdf", binary)
        add("usr/bin/SteadfastPDF", link="../other" if case == "bad-link" else "steadfastpdf")
        if case != "no-marker":
            add("usr/share/steadfastpdf/package.txt", b"Kind: tar\nKey: tar-x86_64\n")
        if case == "duplicate":
            add("usr/bin/steadfastpdf", binary)
        if case == "traversal":
            add("../../other", b"bad")
        if case == "extra-link":
            add("usr/share/bad", link="/tmp")
    if case == "truncated":
        path.write_bytes(path.read_bytes()[:64])
    return binary


with tempfile.TemporaryDirectory() as tmp:
    root = pathlib.Path(tmp)
    archive, output = root / "input.tar.xz", root / "binary"
    for case in ("valid", "plain", "wrong-arch", "bad-link", "no-marker", "duplicate",
                 "traversal", "extra-link", "truncated", "wrong-version"):
        expected = fixture(archive, case)
        version = "1.2.4" if case == "wrong-version" else "1.2.3"
        status = subprocess.run([sys.argv[1], archive, version, output]).returncode
        if status != (0 if case == "valid" else 1):
            raise RuntimeError(f"{case}: unexpected status {status}")
        if status == 0 and output.read_bytes() != expected:
            raise RuntimeError("extracted executable differs")
        print(case, "passed")
    if len(sys.argv) == 4:
        package, version = sys.argv[2:]
        subprocess.run([sys.argv[1], package, version, output], check=True)
        with tarfile.open(package, "r:xz") as tar:
            expected = tar.extractfile(f"steadfastpdf-{version}/usr/bin/steadfastpdf").read()
        if output.read_bytes() != expected:
            raise RuntimeError("release executable differs")
        print("packaged Linux executable matches")
