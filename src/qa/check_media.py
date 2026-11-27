"""Check what the release ships as plain files to copy: every edition folder
(WIN3, NT3, DESKTOP) and the driver host's files against the build, their loader
headers and the 16-color icons. With the name of a release archive, check that
the archive holds the same bytes under bin/ and the text beside the folders."""
from pathlib import Path
import struct
import sys
import zipfile

root = Path(__file__).resolve().parents[1]
build = root / "build"
EDITIONS = ("WIN3", "NT3", "DESKTOP")
TARGETS = ("W100", "W105", "W110", "W120", "W130")
files = {"WIN3": ["SETUP.EXE", "INFO.EXE", "UNINST.EXE", "WINWDM.386"],
         "NT3": ["SETUP.EXE", "INFO.EXE", "UNINST.EXE", "WINWDM.SYS"],
         "DESKTOP": ["SETUP.EXE"]}
for stem in TARGETS:
    files["WIN3"].append(stem + ".386")
    files["NT3"].append(stem + ".SYS")
host = {"WDMHOST.SYS": 1, "HOSTCTL.EXE": 3, "WDMWAVE.DLL": 2, "WAVETEST.EXE": 3, "STREAM.SYS": 1}


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def check_header(data, path, edition):
    header, = struct.unpack_from("<I", data, 0x3c)
    kind = data[header:header + 2]
    if edition == "WIN3":
        require(kind == (b"LE" if path.endswith(".386") else b"NE"), path + " format")
        if kind == b"NE":
            require(data[header + 62:header + 64] == bytes((0, 3)), path + " Windows version")
    else:
        require(kind == b"PE" and data[header + 4:header + 6] == b"\x4c\x01", path + " x86 PE")
        opt = header + 24
        version = (4, 0) if edition == "DESKTOP" else (3, 10)
        require(struct.unpack_from("<HH", data, opt + 48) == version, path + " subsystem version")
        require(struct.unpack_from("<H", data, opt + 68)[0] ==
                (1 if path.endswith(".SYS") else 2), path + " subsystem")


count = 0
shipped = {}  # path under bin/ -> the bytes built
for edition in EDITIONS:
    folder = build / edition
    require(folder.is_dir(), str(folder) + " is missing; run make package")
    for name in files[edition]:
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
require(count == 25, "expected 25 executable files, found %d" % count)

for name in ("kit.ico", "remove.ico"):
    data = (root / "resources" / name).read_bytes()
    require(struct.unpack_from("<HHH", data) == (0, 1, 2), name + " icon count")
    for i, size in enumerate((32, 16)):
        require(struct.unpack_from("<BBBBHH", data, 6 + i * 16) ==
                (size, size, 16, 0, 1, 4), name + " palette or dimensions")

if len(sys.argv) > 1:
    shipped["README.TXT"] = (root / "installer/DISK.TXT").read_bytes()
    with zipfile.ZipFile(sys.argv[1]) as archive:
        names = set(archive.namelist())
        for path, data in sorted(shipped.items()):
            entry = "WINWDM/bin/" + path
            require(entry in names, entry + " is not in the archive")
            require(archive.read(entry) == data, entry + " differs from the build")
        for stray in sorted(n for n in names if n.lower().endswith((".ima", ".img"))):
            require(False, stray + " is a floppy image; none is shipped")
    print("PASS: the archive holds all %d files of the three editions and the host, and the text beside them." % len(shipped))
print("PASS: all twenty-five executable files and the Windows 95 multimedia INF are built; loader headers and 16-color icons match.")
