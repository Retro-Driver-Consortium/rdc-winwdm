"""Check what the release ships as plain files to copy: every edition folder
(NT3, DESKTOP) and the driver host's files against the build, their loader
headers and the 16-color icons. With the name of a release archive, check that
the archive holds the same bytes at its root and the text beside the folders."""
from pathlib import Path
import struct
import sys
import zipfile

root = Path(__file__).resolve().parents[1]
build = root / "build"
files = {"NT3": ["SETUP.EXE", "INFO.EXE", "UNINST.EXE", "W100.SYS", "W105.SYS", "W110.SYS", "W120.SYS"],
         "DESKTOP": ["SETUP.EXE"]}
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
    data = (build / name).read_bytes()
    header, = struct.unpack_from("<I", data, 0x3c)
    require(data[header:header + 2] == b"PE" and data[header + 4:header + 6] == b"\x4c\x01", name + " x86 PE")
    opt = header + 24
    require(struct.unpack_from("<HH", data, opt + 48) == (3, 10), name + " subsystem version")
    require(struct.unpack_from("<H", data, opt + 68)[0] == subsystem, name + " subsystem")
    shipped["HOST/" + name] = data
    count += 1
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
for name in ("WDMWAV16.DRV", "WDMWAV16.INF"):
    path = "WIN95/" + name
    require((build / path).is_file(), path + " is missing")
    data = (build / path).read_bytes()
    if name.endswith(".DRV"):
        require(len(data) >= 64 and data[:2] == b"MZ", path + " DOS header")
        ne, = struct.unpack_from("<I", data, 0x3c)
        require(ne <= len(data) - 64 and data[ne:ne + 2] == b"NE", path + " NE header")
        require(data[ne + 13] & 0x80, path + " NE library flag")
        require(data[ne + 62:ne + 64] == bytes((0, 4)), path + " Windows version")
        count += 1
    shipped[path] = data
require(count == 15, "expected 15 executable files, found %d" % count)

for name in ("kit.ico", "remove.ico"):
    data = (root / "resources" / name).read_bytes()
    require(struct.unpack_from("<HHH", data) == (0, 1, 2), name + " icon count")
    for i, size in enumerate((32, 16)):
        require(struct.unpack_from("<BBBBHH", data, 6 + i * 16) ==
                (size, size, 16, 0, 1, 4), name + " palette or dimensions")

if len(sys.argv) > 1:
    shipped["readme.txt"] = (root / "installer/DISK.TXT").read_bytes()
    with zipfile.ZipFile(sys.argv[1]) as archive:
        names = set(archive.namelist())
        for name in sorted(names):
            require(not name.lower().startswith("win3/"),
                    name + " is a WIN3 file; release 1 omits WIN3")
        for path, data in sorted(shipped.items()):
            entry = path
            require(entry in names, entry + " is not in the archive")
            require(archive.read(entry) == data, entry + " differs from the build")
        for stray in sorted(n for n in names if n.lower().endswith((".ima", ".img"))):
            require(False, stray + " is a floppy image; none is shipped")
    print("PASS: the archive holds %d checked files for the parent SETUP.EXE, NT3, DESKTOP, the host, Windows 95 audio and the kit text. It omits WIN3." % len(shipped))
print("PASS: all fifteen executable files and the Windows 95 multimedia INF are built; loader headers and 16-color icons match.")
