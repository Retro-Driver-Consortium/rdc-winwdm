"""Compare every shipped executable with its build, check the loader headers, and
check that each edition's floppy image holds its files and only its files."""
from pathlib import Path
import struct
import subprocess

root = Path(__file__).resolve().parents[1]
build = root / "build"
FLOPPY = 1440 * 1024
# Each edition's files on its own image. The six kernel images of an edition
# are WINWDM and the five W1xx targets, of the suffix its system loads.
EDITIONS = ("WIN3", "NT3", "DESKTOP")
TARGETS = ("W100", "W105", "W110", "W120", "W130")
files = {"WIN3": ["SETUP.EXE", "INFO.EXE", "UNINST.EXE", "WINWDM.386"],
         "NT3": ["SETUP.EXE", "INFO.EXE", "UNINST.EXE", "WINWDM.SYS"],
         "DESKTOP": ["SETUP.EXE"]}
for stem in TARGETS:
    files["WIN3"].append(stem + ".386")
    files["NT3"].append(stem + ".SYS")
host = {"WDMHOST.SYS": 1, "HOSTCTL.EXE": 3, "WDMWAVE.DLL": 2, "WAVETEST.EXE": 3}


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def read_guest(image, path):
    return subprocess.check_output(["mtype", "-i", str(image), "::" + path])


def listing(image, folder):
    """The names in a folder of the image (as mdir -b prints them, folders with a trailing slash)."""
    out = subprocess.check_output(["mdir", "-b", "-i", str(image), "::" + folder]).decode("ascii")
    return sorted(line.strip().replace("\\", "/").rstrip("/").split("/")[-1]
                  for line in out.splitlines() if line.strip())


def free_bytes(image):
    last = subprocess.check_output(["mdir", "-i", str(image), "::"]).decode("ascii").splitlines()
    for line in reversed(last):
        if line.strip().endswith("bytes free"):
            return int("".join(c for c in line if c.isdigit()))
    raise SystemExit(str(image) + ": no free space line")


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
for edition in EDITIONS:
    image = build / (edition + ".IMA")
    require(image.is_file(), str(image) + " is missing; run make media")
    require(image.stat().st_size == FLOPPY, edition + ".IMA: unexpected floppy capacity")
    free = free_bytes(image)
    require(free >= 0, edition + ".IMA: no free space line")
    require(read_guest(image, "README.TXT").splitlines() ==
            (root / "installer/DISK.TXT").read_bytes().splitlines(), edition + " readme mismatch")
    # The image holds this edition's folder, the NT3 image the driver host's, and
    # no other edition's files.
    folders = {edition: sorted(files[edition])}
    if edition == "NT3":
        folders["HOST"] = sorted(host)
    top = listing(image, "")
    require(top == sorted(["README.TXT"] + list(folders)), edition + ".IMA: unexpected top level " + repr(top))
    for folder, names in folders.items():
        require(listing(image, folder) == names, edition + ".IMA: unexpected files in " + folder)
    for name in files[edition]:
        path = edition + "/" + name
        data = read_guest(image, path)
        require(data == (build / path).read_bytes(), path + " differs on media")
        check_header(data, path, edition)
        count += 1
    if edition == "NT3":
        # The WDM driver host for native NT: native driver, console tools, WinMM driver DLL.
        for name, subsystem in host.items():
            data = read_guest(image, "HOST/" + name)
            require(data == (build / name).read_bytes(), "HOST/" + name + " differs on media")
            header, = struct.unpack_from("<I", data, 0x3c)
            require(data[header:header + 2] == b"PE" and data[header + 4:header + 6] == b"\x4c\x01", name + " x86 PE")
            opt = header + 24
            require(struct.unpack_from("<HH", data, opt + 48) == (3, 10), name + " subsystem version")
            require(struct.unpack_from("<H", data, opt + 68)[0] == subsystem, name + " subsystem")
            count += 1
    print("%s.IMA: %d bytes, %d bytes free" % (edition, FLOPPY, free))

require(count == 23, "expected 23 executable files on the floppies, found %d" % count)
for name in ("kit.ico", "remove.ico"):
    data = (root / "resources" / name).read_bytes()
    require(struct.unpack_from("<HHH", data) == (0, 1, 2), name + " icon count")
    for i, size in enumerate((32, 16)):
        require(struct.unpack_from("<BBBBHH", data, 6 + i * 16) ==
                (size, size, 16, 0, 1, 4), name + " palette or dimensions")
print("PASS: all twenty-three executable files match the three distribution floppies, loader headers and 16-color icons.")
