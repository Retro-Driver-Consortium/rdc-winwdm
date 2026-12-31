"""Check what the release ships as plain files to copy: every edition folder
(nt3-4 and the level Setups), the driver host's files and the x86 KMDF files against the
build, their loader headers and the 16-color icons. With the name of a release
archive, check that it holds the same bytes and the text beside the folders."""
import argparse
import hashlib
from pathlib import Path
import re
import struct
import zipfile

root = Path(__file__).resolve().parents[1]
build = root / "build"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("archive", nargs="?")
parser.add_argument("--no-amd64", action="store_true", help="check an x86-only kit")
args = parser.parse_args()

setups = {
    "95/SETUP.EXE": "setup/95/SETUP.EXE",
    "98-me/SETUP.EXE": "setup/98-me/SETUP.EXE",
    "nt3-4/nt4/SETUP.EXE": "setup/nt4/SETUP.EXE",
    "nt-x86/SETUP.EXE": "setup/nt-x86/SETUP.EXE",
}
if not args.no_amd64:
    setups["nt-x64/SETUP.EXE"] = "setup/nt-x64/SETUP.EXE"
wizard = ("SETUP.EXE", "INFO.EXE", "UNINST.EXE", "W100.SYS", "W105.SYS", "W110.SYS", "W120.SYS")
host = {"WDMHOST.SYS": 1, "HOSTCTL.EXE": 3, "WDMWAVE.DLL": 2, "WAVETEST.EXE": 3, "STREAM.SYS": 1}


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def check_header(data, path, version, subsystem):
    header, = struct.unpack_from("<I", data, 0x3c)
    kind = data[header:header + 2]
    require(kind == b"PE" and data[header + 4:header + 6] == b"\x4c\x01", path + " x86 PE")
    opt = header + 24
    require(struct.unpack_from("<HH", data, opt + 48) == version, path + " subsystem version")
    require(struct.unpack_from("<H", data, opt + 68)[0] == subsystem, path + " subsystem")


# The own pair and its console installer must be in the same kit folder.
kmdf = {"nt3-4/kmdf/WDFLDR.SYS": ("WDFLDR.SYS", 1),
        "nt3-4/kmdf/WDF01000.SYS": ("kmdf/x86/WDF01000.SYS", 1),
        "nt3-4/kmdf/WKWDFX.EXE": ("WKWDFX.EXE", 3)}

shipped = {}  # path in the kit -> the bytes built
for member, relative in setups.items():
    data = (build / relative).read_bytes()
    check_header(data, relative, (4, 0), 2)
    shipped[member] = data
for leaf in wizard:
    relative = "NT3/" + leaf
    data = (build / relative).read_bytes()
    check_header(data, relative, (3, 10), 1 if leaf.endswith(".SYS") else 2)
    shipped["nt3-4/" + leaf] = data

# The host's native driver, console tools and WinMM DLL.
for name, subsystem in host.items():
    try:
        data = (build / name).read_bytes()
    except OSError:
        raise SystemExit(name + " is missing or unreadable") from None
    check_header(data, name, (3, 10), subsystem)
    shipped["nt3-4/host/" + name] = data

folders = ("95", "98-me", "nt3-4", "nt-x86", "tools")
if not args.no_amd64:
    folders += ("nt-x64",)
for leaf in ("HOSTCTL.EXE", "INFCONV.EXE", "INFCONVC.EXE"):
    try:
        base = (build / leaf).read_bytes()
        relative = "NT3/" + leaf
        local = (build / relative).read_bytes()
    except OSError as error:
        path = Path(error.filename).relative_to(build).as_posix()
        raise SystemExit(path + " is missing or unreadable") from None
    require(local == base, relative + " differs from the built " + leaf)
    for folder in folders:
        shipped[f"{folder}/{leaf}"] = base

# What Setup checks the converter beside it by (design record 0219).
version = re.search(r'^!define KIT_VERSION "([0-9.]+)"', (root / "installer/kit_version.nsh").read_text(encoding="ascii"), re.M)[1]
identity = "RDC INF Converter %s\r\n" % version
for leaf in ("INFCONV.EXE", "INFCONVC.EXE"):
    data = shipped["95/" + leaf]
    identity += "%s %d:%s\r\n" % (leaf, len(data), hashlib.sha256(data).hexdigest().upper())
for folder in folders:
    if folder != "tools":
        shipped[folder + "/INFCONV.ID"] = identity.encode("ascii")

# The starter carries the lowest subsystem version (design record 0081).
data = (build / "SETUP.EXE").read_bytes()
check_header(data, "SETUP.EXE", (3, 10), 2)
shipped["SETUP.EXE"] = data
retired = "win95/wdmwav16.inf"
require(not any(p.name.lower() == "wdmwav16.inf" for p in (build / "WIN95").glob("*")),
        retired + " is a retired installer INF")
path = "95/WDMWAV16.DRV"
image = build / "WIN95/WDMWAV16.DRV"
require(image.is_file(), str(image) + " is missing")
data = image.read_bytes()
require(len(data) >= 64 and data[:2] == b"MZ", path + " DOS header")
ne, = struct.unpack_from("<I", data, 0x3c)
require(ne <= len(data) - 64 and data[ne:ne + 2] == b"NE", path + " NE header")
require(data[ne + 13] & 0x80, path + " NE library flag")
require(data[ne + 62:ne + 64] == bytes((0, 4)), path + " Windows version")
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

# The NT 3.x wizard's KMDF table (design record 0101): SETUP.EXE checks the
# helper and OWN.MET of nt3-4/kmdf against the SHA-256 compiled in after the
# mark, and UNINST.EXE carries both files and the same table.
KMDF_MARK = b"WKKMDFSHA1"
image = build / "kmdf/x86/OWN.MET"
require(image.is_file(), str(image) + " is missing")
shipped["nt3-4/kmdf/OWN.MET"] = image.read_bytes()
helper, metadata = shipped["nt3-4/kmdf/WKWDFX.EXE"], shipped["nt3-4/kmdf/OWN.MET"]
table = KMDF_MARK + hashlib.sha256(helper).digest() + hashlib.sha256(metadata).digest()
for leaf in ("SETUP.EXE", "UNINST.EXE"):
    require(table in shipped["nt3-4/" + leaf],
            "nt3-4/%s does not carry the SHA-256 of nt3-4/kmdf/WKWDFX.EXE and OWN.MET" % leaf)
require(helper in shipped["nt3-4/UNINST.EXE"] and metadata in shipped["nt3-4/UNINST.EXE"],
        "nt3-4/UNINST.EXE does not carry nt3-4/kmdf/WKWDFX.EXE and OWN.MET")

for name in ("kit.ico", "remove.ico", "setup.ico"):
    data = (root / "resources" / name).read_bytes()
    require(struct.unpack_from("<HHH", data) == (0, 1, 2), name + " icon count")
    for i, size in enumerate((32, 16)):
        require(struct.unpack_from("<BBBBHH", data, 6 + i * 16) ==
                (size, size, 16, 0, 1, 4), name + " palette or dimensions")

if args.archive:
    shipped["readme.txt"] = (root / "installer/DISK.TXT").read_bytes()
    with zipfile.ZipFile(args.archive) as archive:
        entries = archive.namelist()
        names = set(entries)
        require(len(names) == len(entries), "archive contains duplicate member names")
        require(not any(n.lower() in (retired, "95/wdmwav16.inf") for n in names), retired + " is a retired installer INF")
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
        listed = set()
        for line in sums:
            digest, separator, member = line.partition(b"  ")
            require(separator and len(digest) == 64
                    and all(byte in b"0123456789abcdef" for byte in digest) and member,
                    "invalid SHA256SUMS row")
            try:
                member = member.decode("utf-8")
            except UnicodeDecodeError:
                raise SystemExit("invalid SHA256SUMS member name") from None
            require(member not in listed and member != "SHA256SUMS",
                    "unexpected SHA256SUMS entry for " + member)
            require(member in names, member + " is listed in SHA256SUMS but absent from the archive")
            require(hashlib.sha256(archive.read(member)).hexdigest().encode("ascii") == digest,
                    "SHA256SUMS differs from the archive for " + member)
            listed.add(member)
        for member in sorted(names - listed - {"SHA256SUMS"}):
            require(False, "SHA256SUMS does not list " + member)
        for stray in sorted(n for n in names if n.lower().endswith((".ima", ".img"))):
            require(False, stray + " is a floppy image; none is shipped")
    print("PASS: the archive holds %d checked files and omits WIN3." % len(shipped))
print("PASS: %d Setup binaries checked; loader headers and 16-color icons match." % (len(setups) + 2))
