"""Read-only check of this project's unsigned NSIS 3.13 /SOLID LZMA packages.

Run after packaging, before signing. Uses Python 3 standard library only.
No installer is launched and no payload is extracted to disk.
"""
import argparse
import lzma
from pathlib import Path
import struct
import zlib

ROOT = Path(__file__).resolve().parent.parent
SIGNATURE = b"\xef\xbe\xad\xdeNullsoftInst"


def unpack(exe, server):
    raw = exe.read_bytes()
    start = raw.index(SIGNATURE) - 4
    length, = struct.unpack_from("<I", raw, start + 24)
    if start + length != len(raw) or zlib.crc32(raw[512:-4]) != int.from_bytes(raw[-4:], "little"):
        raise ValueError(f"{exe.name}: bad NSIS length or CRC32")
    privilege = b'requireAdministrator' if server else b'asInvoker'
    if privilege not in raw[:start]:
        raise ValueError(f"{exe.name}: missing {privilege!r} manifest")
    # NSIS omits the 8-byte uncompressed size field in the LZMA header.
    data = raw[start + 28:-4]
    data = lzma.decompress(data[:5] + b'\xff' * 8 + data[5:], format=lzma.FORMAT_ALONE)
    blocks = []
    pos = 0
    while pos < len(data):
        size, = struct.unpack_from("<I", data, pos)
        pos += 4
        blocks.append(data[pos:pos + size])
        pos += size
    if pos != len(data) or blocks[-1][4:20] != SIGNATURE:
        raise ValueError(f"{exe.name}: truncated package or missing uninstaller")
    # Skip installer instructions, welcome BMP, System and nsDialogs plug-ins,
    # followed at the end by nsExec (server only), icon patch and uninstaller.
    return blocks[0], blocks[4:-3 if server else -2]


def verify(build, output, role):
    server = role == "Server"
    stem = "ClassWindow-" + role
    exe = output / (stem + "-Setup.exe")
    header, blocks = unpack(exe, server)
    desktop = build / "desktop"
    expected = [(build if server else desktop) / (stem + ".exe")]
    if server:
        expected += [ROOT / "server/vendor" / f for f in ("LICENSE.MIT", "LICENSE.md")]
        expected += [ROOT / "third_party" / f for f in (
            "OpenSSL-LICENSE", "SQLite-LICENSE", "libjuice-LICENSE", "libjuice-1.7.6.tar.gz")]
    else:
        expected += [desktop / "WebView2Loader.dll"]
        expected += [desktop / "licenses" / f for f in (
            "WebView2-LICENSE.txt", "WebView2-NOTICE.txt", "json-LICENSE.txt")]
    web = ROOT / "web"
    expected += [web / "assets" / f for f in ("common.css", "common.js", "icons.js")]
    if role == "Classroom":
        pages = ["classroom.html", "room/classroom.js", "room/settings.css"]
    else:
        pages = ["teacher.html", "assets/teacher.js", "assets/teacher.css", "assets/classroom.png"]
    expected += [web / f for f in pages]
    if len(expected) != len(blocks):
        raise ValueError(f"{exe.name}: expected {len(expected)} files, found {len(blocks)}")
    for f, block in zip(expected, blocks):
        if f.read_bytes() != block:
            raise ValueError(f"{exe.name}: content differs from {f}")
    for label in ("班级电子窗口", stem + ".exe", pages[0]):
        if label.encode("utf-16le") not in header:
            raise ValueError(f"{exe.name}: missing {label!r}")
    print(f"{exe.name}: CRC32, manifest, Chinese UI, uninstaller and {len(blocks)} files OK")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    for role in ("Server", "Teacher", "Classroom"):
        verify(args.build, args.output, role)
