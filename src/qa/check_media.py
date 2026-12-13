"""Check what the release ships as plain files to copy: every edition folder
(NT3, DESKTOP), the driver host's files and the x86 KMDF files against the
build, their loader headers and the 16-color icons. With the name of a release
archive, check that it holds the same bytes and the text beside the folders."""
import hashlib
from pathlib import Path
import struct
import sys
import zipfile

root = Path(__file__).resolve().parents[1]
build = root / "build"
files = {"NT3": ["SETUP.EXE", "INFO.EXE", "UNINST.EXE", "W100.SYS", "W105.SYS", "W110.SYS", "W120.SYS"],
         "DESKTOP": ["SETUP.EXE", "WPA/SETUP.EXE"]}  # WPA/: the XP family's Setup (record 0036)
host = {"WDMHOST.SYS": 1, "HOSTCTL.EXE": 3, "WDMWAVE.DLL": 2, "WAVETEST.EXE": 3, "STREAM.SYS": 1}


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def check_header(data, path, edition):
    header, = struct.unpack_from("<I", data, 0x3c)
    kind = data[header:header + 2]
    require(kind == b"PE" and data[header + 4:header + 6] == b"\x4c\x01", path + " x86 PE")
    opt = header + 24
    version = (4, 0) if edition == "DESKTOP" else (3, 10)
    require(struct.unpack_from("<HH", data, opt + 48) == version, path + " subsystem version")
    require(struct.unpack_from("<H", data, opt + 68)[0] ==
            (1 if path.endswith(".SYS") else 2), path + " subsystem")


# The own pair and its console installer must be in the same kit folder.
kmdf = {"KMDF/WDFLDR.SYS": ("WDFLDR.SYS", 1),
        "KMDF/WDF01000.SYS": ("kmdf/x86/WDF01000.SYS", 1),
        "KMDF/WKWDFX.EXE": ("WKWDFX.EXE", 3)}

count = 0
shipped = {}  # path in the kit -> the bytes built
for edition, edition_files in files.items():
    folder = build / edition
    require(folder.is_dir(), str(folder) + " is missing; run make package")
    for name in edition_files:
        path = edition + "/" + name
        data = (build / path).read_bytes()
        check_header(data, path, edition)
        shipped[path] = data
        count += 1

# The WDM driver host for native NT: native driver, console tools, WinMM driver DLL.
for name, subsystem in host.items():
    try:
        data = (build / name).read_bytes()
    except OSError:
        raise SystemExit(name + " is missing or unreadable") from None
    header, = struct.unpack_from("<I", data, 0x3c)
    require(data[header:header + 2] == b"PE" and data[header + 4:header + 6] == b"\x4c\x01", name + " x86 PE")
    opt = header + 24
    require(struct.unpack_from("<HH", data, opt + 48) == (3, 10), name + " subsystem version")
    require(struct.unpack_from("<H", data, opt + 68)[0] == subsystem, name + " subsystem")
    shipped["HOST/" + name] = data
    count += 1
# The root collector and NT3 Setup sibling must match the host tool.
shipped["HOSTCTL.EXE"] = shipped["HOST/HOSTCTL.EXE"]
try:
    collector = (build / "NT3/HOSTCTL.EXE").read_bytes()
except OSError:
    raise SystemExit("NT3/HOSTCTL.EXE is missing or unreadable") from None
require(collector == shipped["HOSTCTL.EXE"],
        "NT3/HOSTCTL.EXE differs from the built collector")
shipped["NT3/HOSTCTL.EXE"] = collector
# The parent SETUP.EXE at the top of the kit runs on every system the kit does,
# so it carries the lowest subsystem version (design record 0081).
data = (build / "SETUP.EXE").read_bytes()
header, = struct.unpack_from("<I", data, 0x3c)
require(data[header:header + 2] == b"PE" and data[header + 4:header + 6] == b"\x4c\x01", "SETUP.EXE x86 PE")
opt = header + 24
require(struct.unpack_from("<HH", data, opt + 48) == (3, 10), "SETUP.EXE subsystem version")
require(struct.unpack_from("<H", data, opt + 68)[0] == 2, "SETUP.EXE subsystem")
shipped["SETUP.EXE"] = data
count += 1
retired = "win95/wdmwav16.inf"
require(not any(p.name.lower() == "wdmwav16.inf" for p in (build / "WIN95").glob("*")),
        retired + " is a retired installer INF")
path = "WIN95/WDMWAV16.DRV"
require((build / path).is_file(), path + " is missing")
data = (build / path).read_bytes()
require(len(data) >= 64 and data[:2] == b"MZ", path + " DOS header")
ne, = struct.unpack_from("<I", data, 0x3c)
require(ne <= len(data) - 64 and data[ne:ne + 2] == b"NE", path + " NE header")
require(data[ne + 13] & 0x80, path + " NE library flag")
require(data[ne + 62:ne + 64] == bytes((0, 4)), path + " Windows version")
count += 1
shipped[path] = data
for path, (relative, subsystem) in kmdf.items():
    image = build / relative
    require(image.is_file(), str(image) + " is missing")
    data = image.read_bytes()
    require(len(data) >= 64 and data[:2] == b"MZ", path + " DOS header")
    pe, = struct.unpack_from("<I", data, 0x3c)
    require(pe <= len(data) - 94 and data[pe:pe + 6] == b"PE\x00\x00\x4c\x01",
            path + " x86 PE")
    opt = pe + 24
    require(struct.unpack_from("<H", data, opt + 68)[0] == subsystem, path + " subsystem")
    if subsystem == 3:
        require(struct.unpack_from("<HH", data, opt + 48) == (3, 10), path + " subsystem version")
    shipped[path] = data
    count += 1
require(count == 19, "expected 19 executable files, found %d" % count)

for name in ("kit.ico", "remove.ico", "setup.ico"):
    data = (root / "resources" / name).read_bytes()
    require(struct.unpack_from("<HHH", data) == (0, 1, 2), name + " icon count")
    for i, size in enumerate((32, 16)):
        require(struct.unpack_from("<BBBBHH", data, 6 + i * 16) ==
                (size, size, 16, 0, 1, 4), name + " palette or dimensions")

if len(sys.argv) > 1:
    shipped["readme.txt"] = (root / "installer/DISK.TXT").read_bytes()
    with zipfile.ZipFile(sys.argv[1]) as archive:
        names = set(archive.namelist())
        require(not any(n.lower() == retired for n in names), retired + " is a retired installer INF")
        for name in sorted(names):
            require(not name.lower().startswith("win3/"),
                    name + " is a WIN3 file; release 1 omits WIN3")
        for path, data in sorted(shipped.items()):
            entry = path
            require(entry in names, entry + " is not in the archive")
            require(archive.read(entry) == data, entry + " differs from the build")
        require("SHA256SUMS" in names, "SHA256SUMS is not in the archive")
        sums = archive.read("SHA256SUMS").splitlines()
        for path in kmdf:
            entry = "%s  %s" % (hashlib.sha256(shipped[path]).hexdigest(), path)
            require(entry.encode("ascii") in sums, "SHA256SUMS does not list the built " + path)
        for name in ("INFCONV.EXE", "INFCONVC.EXE"):
            require(name in names, name + " is not in the archive")
        for stray in sorted(n for n in names if n.lower().endswith((".ima", ".img"))):
            require(False, stray + " is a floppy image; none is shipped")
    print("PASS: the archive holds %d checked files for the parent SETUP.EXE, NT3, DESKTOP, the host, KMDF, Windows 95 audio and the kit text. It omits WIN3." % len(shipped))
print("PASS: all nineteen executable files are built; loader headers and 16-color icons match.")
