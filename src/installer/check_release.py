"""check_release.py - release.py's staging and check_media.py's reading of it,
run over a fake build: the files of the shipped editions and the driver host
as a stub with the loader header check_media.py reads, in a copy of the
tree's script folders, so that no real build is needed.

What it checks for STREAM.SYS (design record 0033, section 3.9): release.py
stages it as nt3-4/host/STREAM.SYS from build/STREAM.SYS and refuses to stage
anything when it is not built; check_media.py counts it among the host's files,
refuses a build without it, and finds it in the release archive; the Explorer
installer's script names it for the NT host folder, for Windows 95's kit
folder, and for the failed install and the uninstall of both.

What it checks for RDC INF Converter (design record 0111): release.py
stages INFCONV.EXE and INFCONVC.EXE beside the level Setups and in tools/, each the built
file, in the stage, in SHA256SUMS and in the archive, refuses to stage
anything when either is not built, and leaves INFREAD.EXE, a QA program,
out of both the stage and the archive; the Makefile's package target
depends on both programs, its imports-package target holds both to their
import lists and depends on the package, and cloud-build.sh's build names
both targets. Altered copies of release.py that drop either program, stage
another file under its name or add INFREAD.EXE, and altered copies of the
make rules and of cloud-build.sh that break any link of that chain, are each
shown to fail with the problem they make, not with any failure: a release.py
that does not run is not taken as the problem an alteration names.

The own x86 KMDF pair and its console installer (record 0101) are checked
against the build in the stage and archive, including both SHA256SUMS copies.
Each missing build image blocks staging and fails the build-only media
check. The archive check refuses any missing image or checksum entry.
Altered copies drop each pair image independently from staging, the package
prerequisites and the import audit prerequisites. The production release
also holds the staged and archived owner and their checksums to the build.

Run the upgrade check on a release build without the selftest argument.

    python3 -I -B installer/check_release.py [--no-amd64]
    python3 -I -B installer/check_release.py selftest

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import hashlib
import json
import runpy
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from kmdf98 import setup_pins as kmdf98_setup_pins
from mkdetect import SECTION_ALIGNMENT, image as detector_image
from route0150 import SETUP_LEVELS
from check_upgrade import RELEASES, load_baseline, main as check_upgrade
from package_own_kmdf import checked_manifest, package

SRC = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
failures = []
# The RDC INF Converter's programs, beside the level Setups and in tools/, and the QA program
# built beside them that is not in the kit.
CONVERTER = ("INFCONV.EXE", "INFCONVC.EXE")
QA_ONLY = ("INFREAD.EXE", "INFREAD9.EXE")
KMDF = {"nt3-4/kmdf/WDFLDR.SYS": "WDFLDR.SYS", "nt3-4/kmdf/WDF01000.SYS": "kmdf/x86/WDF01000.SYS"}
KMDF_SERVICES = {"nt3-4/kmdf/WKWDFH.SYS": "WKWDFH.SYS", "nt3-4/kmdf/WKWDFB.SYS": "WKWDFB.SYS"}
KMDF_HELPER = "WKWDFX.EXE"
KMDF_MEDIA = {**KMDF, "nt3-4/kmdf/" + KMDF_HELPER: KMDF_HELPER}
KMDF_PREREQUISITES = tuple("build/" + name for name in (*KMDF_MEDIA.values(), *KMDF_SERVICES.values()))

WKS600 = {f"build/{folder}/WKS600{variant}.SYS"
          for folder in ("W600S", "W600SX64") for variant in ("L", "U")}


def check(ok, what):
    if not ok:
        failures.append(what)
        print("FAIL: " + what)


def stub(edition, name, subsystem=None):
    """A file with the headers check_media.py reads for NAME of EDITION."""
    data = bytearray(1024)
    if edition in ("WIN3", "WIN95"):
        data[0x3c:0x40] = struct.pack("<I", 0x80)
        kind = b"LE" if name.endswith(".386") else b"NE"
        data[0x80:0x82] = kind
        if kind == b"NE":
            data[0x80 + 62:0x80 + 64] = bytes((0, 4 if edition == "WIN95" else 3))
        if edition == "WIN95":
            data[:2] = b"MZ"
            data[0x80 + 13] = 0x80
        return bytes(data)
    data[0x3c:0x40] = struct.pack("<I", 0x80)
    data[0x80:0x84] = b"PE\0\0"
    data[0x84:0x86] = b"\x4c\x01"
    opt = 0x80 + 24
    major, minor = (4, 0) if edition == "NSIS" else (3, 10)
    data[opt + 48:opt + 52] = struct.pack("<HH", major, minor)
    if subsystem is None:
        subsystem = 1 if name.upper().endswith(".SYS") else 2
    data[opt + 68:opt + 70] = struct.pack("<H", subsystem)
    return bytes(data)


KMDF_WIZARD_MARK = b"WKKMDFSHA1"


def kmdf_wizard_table(build, payload):
    """What build_gui.py compiles into the NT 3.x SETUP.EXE and UNINST.EXE:
    the mark and the SHA-256 of WKWDFX.EXE and OWN.MET, and in UNINST.EXE
    (PAYLOAD) the two files as resources."""
    files = [Path(build, name).read_bytes() for name in (KMDF_HELPER, "kmdf/x86/OWN.MET")]
    table = KMDF_WIZARD_MARK + b"".join(hashlib.sha256(data).digest() for data in files)
    return table + (b"".join(files) if payload else b"")


def build_tree(root, leave_out=None, with_win3=False):
    """A copy of the scripts and a fake build under ROOT/src; returns ROOT/src."""
    src = os.path.join(root, "src")
    os.makedirs(os.path.join(src, "installer"))
    os.makedirs(os.path.join(src, "qa"))
    os.makedirs(os.path.join(src, "resources"))
    for script in ("release.py", "check_nsis.py", "desktop.nsi", "package_own_kmdf.py",
                   "kmdf98.py", "pe_layout.py", "route0150.py", "setup_wks600.nsh", "levels-payload.json",
                   "upgrade-1.5.json", "upgrade-1.6.json", "upgrade-1.7.json", "upgrade-1.8.json", "upgrade-1.9.json",
                   "upgrade-1.10.json"):
        shutil.copy(os.path.join(SRC, "installer", script), os.path.join(src, "installer"))
    shutil.copy(os.path.join(SRC, "installer", "DISK.TXT"), os.path.join(src, "installer"))
    shutil.copy(os.path.join(SRC, "installer", "kit_version.nsh"), os.path.join(src, "installer"))
    shutil.copy(os.path.join(SRC, "qa", "check_media.py"), os.path.join(src, "qa"))
    for icon in ("kit.ico", "remove.ico", "setup.ico"):
        shutil.copy(os.path.join(SRC, "resources", icon), os.path.join(src, "resources"))
    for name in ("README.md", "LICENSE", ".gitignore", ".gitattributes"):
        Path(root, name).write_bytes(b"x")
    os.makedirs(os.path.join(root, "licenses"))
    Path(root, "licenses", "test.txt").write_bytes(b"synthetic notice")
    Path(src, "Makefile").write_bytes(b"x")
    for folder in ("gui", "host", "include", "kernel", "mk", "mmdrv", "rt"):
        os.makedirs(os.path.join(src, folder))
    build = os.path.join(src, "build")

    def put(relative, data):
        path = os.path.join(build, relative)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        Path(path).write_bytes(data)

    for name in ("winwdm.lib", "winwdm-vmm.lib", "KITCHK.EXE", "FEAUDIO/QEMUAUD.INF"):
        put(name, b"fake")
    version = Path(SRC, "installer", "kit_version.nsh").read_text(encoding="ascii").split('KIT_VERSION "')[1].split('"')[0]
    converter_text = b"RDC INF Converter conversion report RDC INF Converter, kit " + version.encode("ascii") + b"\0"
    # Each with bytes of its own, so that one staged under another's name shows.
    for name in CONVERTER + QA_ONLY:
        put(name, b"fake " + name.encode("ascii") + (converter_text if name in CONVERTER else b""))
    put(KMDF_HELPER, b"MZ" + stub("NT3", KMDF_HELPER, subsystem=3)[2:])
    for path, relative in KMDF.items():
        image = bytearray(b"MZ" + stub("NT3", path)[2:])
        pe = 0x80
        struct.pack_into("<HHH", image, pe + 20, 96, 2, 0x10B)
        struct.pack_into("<I", image, pe + 24 + 16, 0x1000)
        struct.pack_into("<I", image, pe + 24 + 56, 0x2000)
        data = bytes(image) + path.encode("ascii")
        put(relative, data)
        if relative == "WDFLDR.SYS":
            put("WKWDFH.SYS", data + struct.pack("<8sIII", b"WKWFOWN1", 0x14C, 1, 2))
            put("WKWDFB.SYS", data + b"boot publisher")
    put("kmdf/x86/OWN.MET", package(Path(build), "x86", 1)["OWN.MET"])
    editions = [("NT3", "WINWDM.SYS")]
    if with_win3:
        editions.append(("WIN3", "WINWDM.386"))
    for edition, driver in editions:
        names = ["SETUP.EXE", "INFO.EXE", "UNINST.EXE", driver]
        names += [stem + os.path.splitext(driver)[1] for stem in ("W100", "W105", "W110", "W120", "W130")]
        for name in names:
            data = stub(edition, name) + name.encode("ascii")
            if edition == "NT3" and name in ("SETUP.EXE", "UNINST.EXE"):
                data += kmdf_wizard_table(build, name == "UNINST.EXE")
            put(edition + "/" + name, data)
    cng = stub("NT3", "RDCCNG.SYS", 1)
    cng_id = ("%d:%s" % (len(cng), hashlib.sha256(cng).hexdigest().upper())).encode("ascii")
    put("RDCCNG.SYS", cng)
    put("RDCCNG.ID", cng_id)
    put("SETUP.EXE", stub("NT3", "SETUP.EXE"))
    for relative in ("AUDIO/PORTCLS.SYS", "AUDIO/KS.SYS", "USB/USBD.SYS"):
        put(relative, b"fake")
    for name, subsystem in (("WDMHOST.SYS", 1), ("HOSTCTL.EXE", 3), ("WDMWAVE.DLL", 2), ("WAVETEST.EXE", 3), ("STREAM.SYS", 1)):
        put(name, stub("NT3", name, subsystem) + name.encode("ascii"))
    put("NT3/HOSTCTL.EXE", Path(build, "HOSTCTL.EXE").read_bytes())
    for leaf in CONVERTER:
        put("NT3/" + leaf, Path(build, leaf).read_bytes())
    put("WIN95/WDMWAV16.DRV", stub("WIN95", "WDMWAV16.DRV"))
    # The 98 SE and Me cold payload (design record 0146) and its VxD row.
    kmdf98 = runpy.run_path(os.path.join(SRC, "installer", "kmdf98.py"))
    pair = {}
    for leaf, _, _ in kmdf98["IMAGES"]:
        data = bytearray(detector_image("ntoskrnl.exe", leaf, file_alignment=SECTION_ALIGNMENT))
        struct.pack_into("<I", data, 0x40 + 24 + 16, SECTION_ALIGNMENT)
        data = bytes(data)
        pair[leaf] = (data, *kmdf98["peldr_fields"](data, leaf))
    loader, library = (pair[leaf][0] for leaf, _, _ in kmdf98["IMAGES"])
    ident = kmdf98["build_id"](loader, library)
    vxd = (b"LE" + ident.encode("ascii") + b"\0" + b"".join(kmdf98["vxd_row"](pair))
           )
    route = runpy.run_path(os.path.join(SRC, "installer", "route0150.py"))
    put(route["CLAIM"], b"route\n")
    for name, payload in zip(route["IMAGES"], (b"fake W120 provider", vxd)):
        put(name, payload)
        put(name + ".ROUTE", route["identity"]("route", payload).encode("ascii"))
    put("KMDF98/WDFLDR.SYS", loader)
    put("KMDF98/WDF01000.SYS", library)
    put("KMDF98/KMDF98.NSH", kmdf98["nsh_text"](ident, pair, vxd).encode("ascii"))
    # The Windows 95 payload's values (design record 0123, section 5).
    put("KMDF95/KMDF95.NSH", kmdf98["payload95"](Path(build))[1]["KMDF95.NSH"])
    # Supply a distinct synthetic input for each assignment that the fixture
    # does not already model. The amd64 pair and services are added by callers.
    for name, row in fixture_payload_table(build).items():
        if not row["levels"]:
            continue
        relative = name.removeprefix("../build/") if name.startswith("../build/") else name
        path = Path(build, relative.replace("*", "-test"))
        if not path.exists() and relative not in AMD64_FIXTURE_INPUTS:
            put(relative.replace("*", "-test"), b"fake " + name.encode("ascii"))
    for folder in SETUP_LEVELS:
        fixture_setup(build, folder)
    if leave_out:
        path = Path(build, leave_out)
        if not path.is_file():
            raise AssertionError(f"fixture did not create {leave_out}")
        path.unlink()
    return src


def nsis_image(blocks):
    header = stub("NSIS", "SETUP.EXE") + b"\xef\xbe\xad\xdeNullsoftInst" + bytes(8)
    return header + b"".join(struct.pack("<I", len(block)) + block for block in blocks)


AMD64_FIXTURE_INPUTS = {
    "wdfldr-wdk/amd64/WDFLDR.SYS", "kmdf/amd64/WDF01000.SYS",
    "kmdf/amd64/WKWDFH.SYS", "kmdf/amd64/WKWDFB.SYS",
    "kmdf/amd64/OWN.MET", "kmdf/amd64/OWN.SHA",
    "W600SX64/WKS600L.SYS", "W600SX64/WKS600U.SYS",
}


def fixture_payload_table(build):
    path = Path(build, "../installer/levels-payload.json")
    return json.loads(path.read_text(encoding="ascii"))


def released_identities(build):
    found = []
    for version in ("1.5", "1.6", "1.7", "1.8", "1.9", "1.10"):
        table = Path(build, "../installer/upgrade-%s.json" % version)
        for row in json.loads(table.read_text(encoding="ascii"))["files"]:
            if row["folder"] == "nt3-4/nt4" and row["name"] in ("WDMHOST.SYS", "STREAM.SYS"):
                pin = ("%d:%s" % (row["size"], row["sha256"].upper())).encode("ascii")
                if pin not in found:
                    found.append(pin)
    return found


def fixture_setup(build, folder):
    build = Path(build)
    # Refresh the fixture's build-time pins when a test replaces its KMDF package.
    for relative in ("WKWDFXG.EXE", "kmdf/x86/OWN.MET", "kmdf/amd64/OWN.MET"):
        path = build / relative
        if path.is_file():
            data = path.read_bytes()
            digest = hashlib.sha256(data).hexdigest().upper()
            path.with_suffix(".SHA").write_bytes(digest.encode("ascii"))
    header = [b"header"]
    if SETUP_LEVELS[folder] == "NT4":
        header.extend(released_identities(build))
    payloads = []
    for name, row in fixture_payload_table(build).items():
        levels = row["levels"]
        if SETUP_LEVELS[folder] not in levels:
            continue
        path = build / name.removeprefix("../build/") if name.startswith("../build/") else build / name
        path = path.with_name(path.name.replace("*", "-test"))
        if not path.is_file():
            continue
        if name in ("../build/KMDF98/KMDF98.NSH", "../build/KMDF95/KMDF95.NSH"):
            header.extend(sorted(kmdf98_setup_pins(path.read_text(encoding="ascii"))))
        if path.suffix.upper() in (".ICO", ".BMP", ".NSH"):
            continue
        data = path.read_bytes()
        if path.suffix.upper() in (".ID", ".SHA"):
            pin = data.strip()
            header.append(b"P:" + pin if path.name == "RDCCNG.ID" else pin)
        elif data not in payloads:
            payloads.append(data)
    target = build / "setup" / folder / "SETUP.EXE"
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(nsis_image([b"\0".join(header) + b"\0", *payloads]))


def run(script, *args):
    result = subprocess.run([sys.executable, "-I", "-B", script] + list(args),
                            capture_output=True, text=True,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    return result.returncode, result.stdout + result.stderr


def release_problems(root, src, kit, label):
    """Check the converter, QA exclusions and own KMDF files over a fake build."""
    problems = []
    archive = os.path.join(root, "out", label + ".zip")
    # build_tree has no amd64 KMDF pair; selftest() checks the amd64 default and staging.
    code, out = run(os.path.join(src, "installer", "release.py"), archive, "--no-amd64")
    if code != 0:
        return [NOT_RUN + out.strip()]
    stage = os.path.join(root, "releases", kit)
    sums = open(os.path.join(stage, "SHA256SUMS"), "rb").read().decode("ascii").splitlines()
    with zipfile.ZipFile(archive) as z:
        members = {name: z.read(name) for name in z.namelist()}
    payload = {**{"tools/" + name: name for name in CONVERTER}, **KMDF_MEDIA,
               **KMDF_SERVICES, "nt3-4/kmdf/OWN.MET": "kmdf/x86/OWN.MET"}
    for name, relative in payload.items():
        built = open(os.path.join(src, "build", relative), "rb").read()
        staged = os.path.join(stage, name)
        location = name
        if not os.path.isfile(staged) or open(staged, "rb").read() != built:
            problems.append("the stage does not hold the built " + location)
        if members.get(name) != built:
            problems.append("the archive does not hold the built " + location)
        entry = "%s  %s" % (hashlib.sha256(built).hexdigest(), name)
        if entry not in sums:
            problems.append("SHA256SUMS does not list the built " + name)
        if entry.encode("ascii") not in members.get("SHA256SUMS", b"").splitlines():
            problems.append("the archive's SHA256SUMS does not list the built " + name)
    for name in QA_ONLY:
        for folder, _, files in os.walk(stage):
            if any(f.upper() == name for f in files):
                problems.append("the stage holds %s in %s" % (name, Path(folder).relative_to(stage).as_posix()))
        if any(m.split("/")[-1].upper() == name for m in members):
            problems.append("the archive holds " + name)
        if any(line.upper().endswith(name) for line in sums):
            problems.append("SHA256SUMS lists " + name)
    return problems


# The problem release_problems reports when release.py does not run at all.
NOT_RUN = "release.py does not stage the build: "

# Altered copies of release.py that the checks above must each refuse, each
# with the problem it must be refused for.
RELEASE_ALTERATIONS = (
    ("drops INFCONV.EXE", 'tools = ("HOSTCTL.EXE", "INFCONV.EXE", "INFCONVC.EXE")', 'tools = ("HOSTCTL.EXE", "INFCONVC.EXE")',
     "the stage does not hold the built tools/INFCONV.EXE"),
    ("drops INFCONVC.EXE", 'tools = ("HOSTCTL.EXE", "INFCONV.EXE", "INFCONVC.EXE")', 'tools = ("HOSTCTL.EXE", "INFCONV.EXE")',
     "the stage does not hold the built tools/INFCONVC.EXE"),
    ("adds INFREAD.EXE", '("tools", "tools/KITCHK.EXE", "KITCHK.EXE"),',
     '("tools", "tools/KITCHK.EXE", "KITCHK.EXE"), ("tools", "tools/INFREAD.EXE", "INFREAD.EXE"),',
     "the stage holds INFREAD.EXE in tools"),
    ("adds INFREAD9.EXE", '("tools", "tools/KITCHK.EXE", "KITCHK.EXE"),',
     '("tools", "tools/KITCHK.EXE", "KITCHK.EXE"), ("tools", "tools/INFREAD9.EXE", "INFREAD9.EXE"),',
     "the stage holds INFREAD9.EXE in tools"),
    ("stages INFCONV.EXE as INFCONVC.EXE", 'else name)\n              for level',
     'else ("INFCONV.EXE" if level == "tools" and name == "INFCONVC.EXE" else name))\n              for level',
     NOT_RUN + "release.py: tools/INFCONVC.EXE does not match the built INFCONVC.EXE; run make package"),
    ("stages INFREAD.EXE in the host folder", '("nt3-4", "nt3-4/host/WAVETEST.EXE", "WAVETEST.EXE"),',
     '("nt3-4", "nt3-4/host/INFREAD.EXE", "INFREAD.EXE"),', "the stage holds INFREAD.EXE in nt3-4/host"),
    ("drops the loose KMDF helper", '    ("nt3-4", "nt3-4/kmdf/WKWDFX.EXE", "WKWDFX.EXE"),\n', "",
     "the stage does not hold the built nt3-4/kmdf/WKWDFX.EXE"),
    *[(f"drops {Path(member).name}", f'    ("nt3-4", "{member}", "{relative}"),\n', "",
       NOT_RUN + f"release.py: {member} does not match the built KMDF payload; run make package")
      for member, relative in {**KMDF, **KMDF_SERVICES}.items()],
)

def check_require_kmdf():
    """build_gui.py --require-kmdf refuses a build without the helper or
    OWN.MET before it compiles anything; the planted build lacks each."""
    for absent in (KMDF_HELPER, "kmdf/x86/OWN.MET"):
        with tempfile.TemporaryDirectory() as root:
            build = Path(root, "build")
            for name in (KMDF_HELPER, "kmdf/x86/OWN.MET"):
                if name != absent:
                    Path(build, name).parent.mkdir(parents=True, exist_ok=True)
                    Path(build, name).write_bytes(b"fake")
            build.mkdir(exist_ok=True)
            result = subprocess.run([sys.executable, "-I", "-B", os.path.join(SRC, "installer", "build_gui.py"),
                                     "--out", str(build), "--nt3-only", "--require-kmdf"],
                                    capture_output=True, text=True, env=dict(os.environ, WATCOM=root),
                                    creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
            missing = str(Path(build, absent).resolve())
            check(result.returncode != 0 and "--require-kmdf: not built: " + missing in result.stderr
                  and not Path(build, "NT3").exists(),
                  "build_gui.py --require-kmdf refuses a build without %s: %s" % (absent, result.stderr.strip()))


def check_kmdf_wizard_table():
    """check_media.py holds the NT 3.x SETUP.EXE and UNINST.EXE to the helper
    and OWN.MET the kit ships (design record 0101): each altered build is
    refused with its diagnostic."""
    setup = "nt3-4/SETUP.EXE does not carry the SHA-256 of nt3-4/kmdf/WKWDFX.EXE and OWN.MET"
    uninst = "nt3-4/UNINST.EXE does not carry the SHA-256 of nt3-4/kmdf/WKWDFX.EXE and OWN.MET"
    carried = "nt3-4/UNINST.EXE does not carry nt3-4/kmdf/WKWDFX.EXE and OWN.MET"

    def other_helper(build):
        path = build / KMDF_HELPER
        path.write_bytes(path.read_bytes() + b"other")

    def other_metadata(build):
        path = build / "kmdf/x86/OWN.MET"
        path.write_bytes(path.read_bytes() + b"other")

    def table_of(build, leaf, payload):
        path = build / "NT3" / leaf
        data = path.read_bytes()
        table = kmdf_wizard_table(build, payload)
        return path, data, table

    def setup_without(build):
        path, data, table = table_of(build, "SETUP.EXE", False)
        path.write_bytes(data.replace(table, bytes(len(table))))

    def uninst_other_table(build):
        path, data, table = table_of(build, "UNINST.EXE", False)
        path.write_bytes(data.replace(table, table[:-1] + bytes((table[-1] ^ 1,))))

    def uninst_without_payload(build):
        path, data, table = table_of(build, "UNINST.EXE", True)
        path.write_bytes(data.replace(table, kmdf_wizard_table(build, False)))

    for label, alter, expected in (("helper of other bytes", other_helper, setup),
                                   ("OWN.MET of other bytes", other_metadata, setup),
                                   ("SETUP.EXE without the table", setup_without, setup),
                                   ("UNINST.EXE with another table", uninst_other_table, uninst),
                                   ("UNINST.EXE without the files", uninst_without_payload, carried)):
        with tempfile.TemporaryDirectory() as root:
            src = build_tree(root)
            alter(Path(src, "build"))
            code, out = run(os.path.join(src, "qa", "check_media.py"), "--no-amd64")
            check(code == 1 and out.strip() == expected,
                  "check_media.py refuses a kit whose %s: %s" % (label, out.strip()))


def refused_for(problems, expected):
    """Require the expected staging or release diagnostic for the mutation."""
    return expected in problems and (expected.startswith(NOT_RUN) or
                                     not any(problem.startswith(NOT_RUN) for problem in problems))


def make_texts():
    """The text of src/Makefile and of each src/mk/*.mk, in reading order."""
    paths = [os.path.join(SRC, "Makefile")]
    paths += sorted(os.path.join(SRC, "mk", n) for n in os.listdir(os.path.join(SRC, "mk")) if n.endswith(".mk"))
    return [open(path, "rb").read().decode("ascii").replace("\r\n", "\n") for path in paths]


def make_rules(texts, include_order_only=False):
    """Each target of the make TEXTS with its prerequisites (every rule of
    the target together) and its recipe lines. A comment is no
    prerequisite, and a recipe line the shell takes as a comment is not
    run, so neither counts."""
    rules = {}
    for text in texts:
        text = text.replace("\\\n", " ")
        current = None
        for line in text.split("\n"):
            if line.startswith("\t"):
                command = line.strip().lstrip("@-+").strip()
                if current is not None and command and not command.startswith("#"):
                    for target in current:
                        rules[target][1].append(command)
                continue
            current = None
            line = line.split("#", 1)[0]
            head, sep, rest = line.partition(":")
            if not sep or rest.startswith("=") or line.lstrip().startswith("#") or "=" in head:
                continue
            current = head.split()
            pattern = re.match(r"\s*[^ \t:]*%[^ \t:]*:\s", rest)
            if pattern:
                rest = rest[pattern.end():]
            needs, _, order_only = rest.partition("|")
            prerequisites = needs.split()
            if include_order_only:
                prerequisites.extend(order_only.split())
            for target in current:
                rules.setdefault(target, ([], []))[0].extend(prerequisites)
    return rules


def shell_words(line):
    """The words of a shell command up to its comment: a word that begins
    with # starts one."""
    words = []
    for word in line.split():
        if word.startswith("#"):
            break
        words.append(word)
    return words


def audits(line):
    """The recipe LINE is the plain import-list audit: ../scripts/check-imports.py
    with the rule's prerequisites (optionally excluding .ID inputs) as its
    only argument, run by itself or by python3 with no option but -I and -B.
    Options such as --self-test, --report and --version skip the comparison."""
    words = shell_words(line)
    if words[:1] == ["python3"]:
        words = words[1:]
        while words[:1] in (["-I"], ["-B"]):
            words = words[1:]
    return words in (["../scripts/check-imports.py", "$^"],
                     ["../scripts/check-imports.py", "$(filter-out", "%.ID,$^)"])


def cloud_text():
    return open(os.path.join(SRC, "installer", "cloud-build.sh"), "rb").read().decode("ascii").replace("\r\n", "\n")


SETUPS = {f"{folder}/SETUP.EXE": f"setup/{level}/SETUP.EXE"
          for folder, level in (("95", "95"), ("98-me", "98-me"), ("nt3-4/nt4", "nt4"),
                                ("nt-x86", "nt-x86"), ("nt-x64", "nt-x64"))}
X86_SETUPS = {member: relative for member, relative in SETUPS.items()
              if not member.startswith("nt-x64/")}
def amd64_wiring_problems(texts, no_amd64):
    """Check the package's architecture-dependent prerequisites and audits."""
    condition = r"(?ms)^ifeq \(\$\(PACKAGE_NO_AMD64\),\)\n(.*?)^endif\n"
    active = [re.sub(condition, "" if no_amd64 else r"\1", source) for source in texts]
    make = "\n".join(active)
    rules = make_rules(active)
    problems = []

    def words(variable):
        return set(word for line in make.splitlines() if line.startswith(variable + " ")
                   for word in shell_words(line)[2:])

    if "PACKAGE_NO_AMD64 = $(filter --no-amd64,$(KMDF_PACKAGE_OPTIONS))" not in make.splitlines():
        problems.append("package does not select the architecture from KMDF_PACKAGE_OPTIONS")

    inputs, validator = rules.get("wks600-inputs", ([], []))
    stubs = words("WKS600_IMAGES") if "$(WKS600_IMAGES)" in inputs else set()
    expected = {name for name in WKS600 if not no_amd64 or "/W600SX64/" not in name}
    if "python3 -I -B installer/check_nsis.py --wks600-inputs $(PACKAGE_NO_AMD64)" not in validator:
        problems.append("wks600-inputs does not validate the selected PE architectures")
    audit_needs, audit_recipe = rules.get("imports-wks600", ([], []))
    if "wks600-inputs" not in audit_needs:
        problems.append("imports-wks600 does not require the WKS600 input check")
    audited = (words("WKS600_IMAGES")
               if "python3 -I -B ../scripts/check-imports.py $(WKS600_IMAGES)" in audit_recipe
               and "imports-wks600" in rules.get("imports-package", ([], []))[0] else set())
    for name in sorted(expected - stubs):
        problems.append("wks600-inputs does not require " + name)
    for name in sorted(expected - audited):
        problems.append("imports-package does not audit " + name)
    for name in sorted((stubs | (set(inputs) - {"$(WKS600_IMAGES)"}) | audited) - expected):
        problems.append("the WKS600 inputs or audit take in " + name)

    for name, present in (
            ("Setup folder", "nt-x64:NT5X64" in words("PACKAGE_SETUP_LEVELS")),
            ("own KMDF import audit", "imports-own-kmdf-amd64" in rules.get("imports-package", ([], []))[0])):
        if present == no_amd64:
            problems.append("package has the wrong amd64 " + name + " selection")
    package_recipe = rules.get("package", ([], []))[1]
    if not any('[ "$$define" = NT5X86 ] && [ -n "$(PACKAGE_NO_AMD64)" ]' in line
               and 'options=-DKIT_NO_AMD64;' in line
               and '-DKIT_FOLDER_LEVEL=$$define $$options ' in line for line in package_recipe):
        problems.append("package does not pass the x86-only refusal define")
    return problems


def wiring_problems(texts, cloud):
    """Check the package prerequisites and import audit for the converter
    and the KMDF pair, through the make rules and cloud-build.sh."""
    problems = []
    rules = make_rules(texts)
    package = rules.get("package", ([], []))[0]
    required = (*("build/" + name for name in CONVERTER), *KMDF_PREREQUISITES)
    for image in required:
        if image not in package:
            problems.append("the package target does not depend on " + image)
    for target in ("package", "nsis-check"):
        recipe = rules.get(target, ([], []))[1]
        manifest = "python3 -B installer/package_own_kmdf.py "
        options = "$(filter-out --allow-no-owner,$(KMDF_PACKAGE_OPTIONS))"
        if manifest + options not in recipe:
            problems.append(target + " does not filter the retired KMDF packaging option")
    audited = set()
    for prerequisite in rules.get("imports-package", ([], []))[0]:
        needs, recipe = rules.get(prerequisite, ([], []))
        if any(audits(line) for line in recipe):
            audited.update(needs)
    for image in required:
        if image not in audited:
            problems.append("imports-package does not hold %s to its import list" % image)
    if "wks600-inputs" not in rules.get("nsis-check", ([], []))[0]:
        problems.append("nsis-check does not require the WKS600 input check")
    if "imports-wks600" not in package:
        problems.append("package does not require the WKS600 import audit")
    imports_package = rules.get("imports-package", ([], []))[0]
    problems.extend(amd64_wiring_problems(texts, no_amd64=False))
    problems.extend(amd64_wiring_problems(texts, no_amd64=True))
    if "package" not in imports_package:
        problems.append("imports-package does not depend on the package")
    # The words of each make command the script runs, up to a comment.
    commands = [shell_words(line) for line in cloud.split("\n")]
    built = [words[1:] for words in commands if words[:1] == ["make"]]
    if not any("package" in targets and "imports-package" in targets for targets in built):
        problems.append("cloud-build.sh does not build package and imports-package together")
    package_recipe = rules.get("package", ([], []))[1]
    if not any('folder=$${level%:*}; define=$${level#*:}' in line
               and '-DKIT_FOLDER_LEVEL=$$define' in line for line in package_recipe):
        problems.append("package does not pass each folder and level to makensis")
    # The NT3 wizard's KMDF table is built from the OWN.MET the package writes.
    gui = [i for i, line in enumerate(package_recipe) if "installer/build_gui.py" in line]
    own = [i for i, line in enumerate(package_recipe) if "installer/package_own_kmdf.py" in line]
    if not gui or not own or min(gui) < min(own):
        problems.append("package does not build the NT3 wizard after package_own_kmdf.py")
    if any("--require-kmdf" not in package_recipe[i] for i in gui):
        problems.append("package does not build the NT3 wizard with --require-kmdf")
    if not any("installer/check_upgrade.py $(PACKAGE_NO_AMD64)" in line for line in package_recipe):
        problems.append("package does not run the upgrade payload check")
    for name in QA_ONLY:
        if "build/" + name in package or "build/" + name in audited:
            problems.append("the package or its import audit takes in " + name)
    return problems


# Altered copies of the make rules (where, old, new) and of cloud-build.sh
# that break one link of the chain, each with the problem it must be
# refused for.
WIRING_ALTERATIONS = (
    ("package building the wizard before OWN.MET", "make",
     "\tpython3 installer/stage_kmdf.py --verify\n",
     "\tpython3 installer/build_gui.py --nt3-only --require-kmdf $(PACKAGE_NO_AMD64)\n"
     "\tpython3 installer/stage_kmdf.py --verify\n",
     "package does not build the NT3 wizard after package_own_kmdf.py"),
    ("package building the wizard without --require-kmdf", "make",
     "build_gui.py --nt3-only --require-kmdf $(PACKAGE_NO_AMD64)", "build_gui.py --nt3-only $(PACKAGE_NO_AMD64)",
     "package does not build the NT3 wizard with --require-kmdf"),
    ("package without INFCONV.EXE", "make", "package: build/INFCONV.EXE build/INFCONVC.EXE\n",
     "package: build/INFCONVC.EXE\n", "the package target does not depend on build/INFCONV.EXE"),
    ("imports-package without the converter's audit", "make", "imports-package: imports-infconv\n", "",
     "imports-package does not hold build/INFCONVC.EXE to its import list"),
    ("imports-package not after the package", "make", "imports-package: package\n", "imports-package:\n",
     "imports-package does not depend on the package"),
    ("cloud-build.sh without imports-package", "cloud", " imports imports-package\n", " imports\n",
     "cloud-build.sh does not build package and imports-package together"),
    ("package with INFREAD.EXE", "make", "package: build/INFCONV.EXE build/INFCONVC.EXE\n",
     "package: build/INFCONV.EXE build/INFCONVC.EXE build/INFREAD.EXE\n",
     "the package or its import audit takes in INFREAD.EXE"),
    ("package with INFREAD9.EXE", "make", "package: build/INFCONV.EXE build/INFCONVC.EXE\n",
     "package: build/INFCONV.EXE build/INFCONVC.EXE build/INFREAD9.EXE\n",
     "the package or its import audit takes in INFREAD9.EXE"),
    ("cloud-build.sh with imports-package only in a comment", "cloud", " imports imports-package\n",
     " imports # imports-package\n",
     "cloud-build.sh does not build package and imports-package together"),
    ("the converter's audit recipe commented out", "make",
     "imports-infconv: build/INFCONV.EXE build/INFCONVC.EXE\n\tpython3",
     "imports-infconv: build/INFCONV.EXE build/INFCONVC.EXE\n\t# python3",
     "imports-package does not hold build/INFCONV.EXE to its import list"),
    ("the converter's audit only in an inline comment", "make",
     "imports-infconv: build/INFCONV.EXE build/INFCONVC.EXE\n\tpython3",
     "imports-infconv: build/INFCONV.EXE build/INFCONVC.EXE\n\ttrue # python3",
     "imports-package does not hold build/INFCONV.EXE to its import list"),
    ("the converter's audit without $^", "make",
     "imports-infconv: build/INFCONV.EXE build/INFCONVC.EXE\n\tpython3 -I -B ../scripts/check-imports.py $^",
     "imports-infconv: build/INFCONV.EXE build/INFCONVC.EXE\n\tpython3 -I -B ../scripts/check-imports.py --help $^x",
     "imports-package does not hold build/INFCONV.EXE to its import list"),
    ("the converter's audit in self-test mode", "make",
     "imports-infconv: build/INFCONV.EXE build/INFCONVC.EXE\n\tpython3 -I -B ../scripts/check-imports.py $^",
     "imports-infconv: build/INFCONV.EXE build/INFCONVC.EXE\n\tpython3 -I -B ../scripts/check-imports.py --self-test $^",
     "imports-package does not hold build/INFCONV.EXE to its import list"),
    ("the converter's audit in report mode", "make",
     "imports-infconv: build/INFCONV.EXE build/INFCONVC.EXE\n\tpython3 -I -B ../scripts/check-imports.py $^",
     "imports-infconv: build/INFCONV.EXE build/INFCONVC.EXE\n\tpython3 -I -B ../scripts/check-imports.py --report $^",
     "imports-package does not hold build/INFCONV.EXE to its import list"),
    ("the converter's audit behind python3 --version", "make",
     "imports-infconv: build/INFCONV.EXE build/INFCONVC.EXE\n\tpython3 -I -B ../scripts/check-imports.py $^",
     "imports-infconv: build/INFCONV.EXE build/INFCONVC.EXE\n\tpython3 --version -I -B ../scripts/check-imports.py $^",
     "imports-package does not hold build/INFCONV.EXE to its import list"),
    ("imports-package's package dependency in a comment", "make", "imports-package: package\n",
     "imports-package: # package\n", "imports-package does not depend on the package"),
    ("x86-only package takes amd64 stubs", "make",
     "ifeq ($(PACKAGE_NO_AMD64),)\nWKS600_IMAGES += build/W600SX64/WKS600L.SYS build/W600SX64/WKS600U.SYS\nendif",
     "WKS600_IMAGES += build/W600SX64/WKS600L.SYS build/W600SX64/WKS600U.SYS",
     "the WKS600 inputs or audit take in build/W600SX64/WKS600L.SYS"),
    ("x86-only Setup compiled without the refusal define", "make", "options=-DKIT_NO_AMD64;",
     "options=;", "package does not pass the x86-only refusal define"),

)
# Match the literal prerequisite rules in mk/bld.mk before removing an image.
for rule, diagnostic in (
    ("package: build/WDFLDR.SYS build/kmdf/x86/WDF01000.SYS build/WKWDFH.SYS build/WKWDFB.SYS\n",
     "the package target does not depend on %s"),
    ("imports-own-kmdf: build/WDFLDR.SYS build/kmdf/x86/WDF01000.SYS build/WKWDFH.SYS build/WKWDFB.SYS build/WKWDFX.EXE\n",
     "imports-package does not hold %s to its import list"),
):
    target = rule.partition(":")[0]
    for lost in (image for image in KMDF_PREREQUISITES if image in rule.split()):
        WIRING_ALTERATIONS += (
            ("%s without %s" % (target, lost), "make", rule, rule.replace(" " + lost, ""), diagnostic % lost),
        )


WIRING_ALTERATIONS += (
    ("package without the loose KMDF helper", "make", "stage-kmdf build/WKWDFX.EXE build/WKWDFXG.EXE",
     "stage-kmdf build/WKWDFXG.EXE", "the package target does not depend on build/WKWDFX.EXE"),
)


def wks600_allowlist_problem(text, usb):
    modules = set()
    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        # Same row format as check-imports.py: one MODULE!SYMBOL, then notes.
        row = line.split()[0]
        module, bang, symbol = row.partition("!")
        if not bang or not module or not symbol or "!" in symbol or row.endswith(","):
            return "expected one MODULE!SYMBOL per allowlist row"
        modules.add(module.lower())
    if "ntoskrnl.exe" not in modules or ("usbd.sys" in modules) != usb:
        return "expected kernel imports and USBD imports only for the U variant"
    return None


def check_make_wiring():
    texts, cloud = make_texts(), cloud_text()
    for problem in wiring_problems(texts, cloud):
        check(False, problem)
    for path in sorted(WKS600):
        without = wiring_problems([t.replace(path, "") for t in texts], cloud)
        check("wks600-inputs does not require " + path in without, "missing WKS600 build input " + path)
        check("imports-package does not audit " + path in without, "missing WKS600 import audit " + path)
        allowlist = ("x64-" if "/W600SX64/" in path else "") + os.path.basename(path).lower() + ".allow"
        filename = os.path.join(SRC, "..", "scripts", "imports", allowlist)
        check(os.path.isfile(filename), "the WKS600 audit requires " + allowlist)
        if os.path.isfile(filename):
            with open(filename, encoding="ascii") as file:
                problem = wks600_allowlist_problem(file.read(), path.endswith("U.SYS"))
            check(problem is None, allowlist + ": " + str(problem))
    kernel = "ntoskrnl.exe!DbgPrint\n"
    usb = "usbd.sys!USBD_CalculateUsbBandwidth\n"
    for contents, needs_usb, valid in (
            ("", False, False), (usb, True, False), (kernel, False, True),
            (kernel, True, False), (kernel + usb, False, False), (kernel + usb, True, True),
            ("  # ignored!note\n  " + kernel, False, True),
            (kernel.rstrip() + ", " + usb, False, False)):
        check((wks600_allowlist_problem(contents, needs_usb) is None) == valid,
              "the WKS600 audit checks the L/U allowlist split")
    for what, where, old, new, expected in WIRING_ALTERATIONS:
        sources = [cloud] if where == "cloud" else texts
        location = "cloud-build.sh" if where == "cloud" else "the make rules"
        if sum(source.count(old) for source in sources) != 1:
            check(False, "%s must contain exactly one match for alteration %s" % (location, what))
            continue
        replaced = [source.replace(old, new, 1) for source in sources]
        altered = wiring_problems(texts, replaced[0]) if where == "cloud" else wiring_problems(replaced, cloud)
        check(expected in altered, "the wiring checks refuse %s: %s" % (what, altered))


def check_gui_versions():
    src = Path(SRC)
    check((src / "include" / "rdckver.h").is_file(), "the shared kit caption header exists")

    gui = (src / "installer" / "build_gui.py").read_text(encoding="ascii")
    check('version_file=root/"installer"/"kit_version.nsh"' in gui
          and "        defines.append('-dWK_KIT_VERSION='+version[1])" in gui.splitlines()
          and '*defines,' in gui, "build_gui passes the kit version to every role and platform")

    w32 = (src / "installer" / "build_w32.py").read_text(encoding="ascii")
    check("'installer', 'kit_version.nsh'" in w32
          and "kit_version = self.kit_version()" in w32
          and "version_flag = '-dWK_KIT_VERSION=' + kit_version" in w32
          and "RT_WARN + ([version_flag] if stem == 'infconv_core' else [])" in w32
          and "flags + ([version_flag] if name in ('INFCONV', 'SETUP') else [])" in w32,
          "build_w32 passes the kit version to INFCONV, its core and the starter")
    infconv = (src / "mk" / "infconv.mk").read_text(encoding="ascii")
    check("INFCONV_VERSION_FLAG = -dWK_KIT_VERSION=$(KIT_VERSION)" in infconv
          and infconv.count("$(W32CC) $(RT_WARN) $(INFCONV_VERSION_FLAG)") == 2,
          "make passes the kit version to INFCONV and its core")

    lines = (src / "installer" / "desktop.nsi").read_text(encoding="ascii").splitlines()
    check('!include "kit_version.nsh"' in lines and
          'Caption "${KIT_DISPLAY_NAME} Setup ${KIT_VERSION}"' in lines,
          "desktop.nsi uses the kit version in its Setup caption")


def selftest():
    for released in RELEASES:
        for problem in load_baseline(released)[2]:
            check(False, "public upgrade table: " + problem)
    check_gui_versions()
    version = open(os.path.join(SRC, "installer", "kit_version.nsh")).read().split('KIT_VERSION "')[1].split('"')[0]
    kit = "rdc-winwdm-" + version

    for copy in ("HOSTCTL.EXE", "NT3/HOSTCTL.EXE"):
        with tempfile.TemporaryDirectory() as root:
            src = build_tree(root)
            os.unlink(os.path.join(src, "build", copy))
            code, out = run(os.path.join(src, "qa", "check_media.py"), "--no-amd64")
            check(code != 0 and copy + " is missing or unreadable" in out and "Traceback" not in out,
                  "check_media.py diagnoses a missing collector copy: " + out.strip())
    # The RDC INF Converter's programs and INFREAD.EXE, over release.py as it is.
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        for problem in release_problems(root, src, kit, "converter-kmdf"):
            check(False, problem)
    check_kmdf_wizard_table()
    check_require_kmdf()
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        build = Path(src, "build")
        kit_manifest = build / "kmdf/x86/OWN.MET"
        loader = (build / "WDFLDR.SYS").read_bytes()
        owner = build / "WKWDFH.SYS"
        owner.write_bytes(loader + struct.pack("<8sIII", b"WKWFOWN1", 0x14C, 1, 2))
        for seq, low, high in ((3, None, None), (1, 2, 2), (1, 1, 3)):
            try:
                package(build, "x86", seq, low, high)
            except ValueError as exc:
                check("range disagrees" in str(exc), "owner range is rejected for its declared bounds")
            else:
                check(False, "out-of-range or mismatched owner range is accepted")
        # The x86 build folder keeps an 8.3 name: x86-1 to x86-9999 only.
        try:
            package(build, "x86", 10000, 1, 10000)
        except ValueError as exc:
            check("8.3" in str(exc), "an x86 build sequence above 9999 is refused for its 8.3 folder name")
        else:
            check(False, "an x86 build sequence above 9999 is accepted")
        data = package(build, "x86", 2, 1, 2)["OWN.MET"]
        kit_manifest.write_bytes(data)
        check(checked_manifest(build, "x86", 2, 1, 2)["OWN.MET"] == data,
              "valid owner metadata is accepted")
        check(checked_manifest(build, "amd64", 1, 1, 2) is None,
              "absent amd64 package has no manifest")
        for sequence, low, high in ((1, 1, 2), (2, 1, 3)):
            try:
                checked_manifest(build, "x86", sequence, low, high)
            except ValueError:
                pass
            else:
                check(False, "checked_manifest accepted a different expected sequence or owner range")
        amd64 = bytearray(loader)
        struct.pack_into("<H", amd64, 0x80 + 4, 0x8664)
        struct.pack_into("<H", amd64, 0x80 + 24, 0x20B)
        amd_loader = build / "wdfldr-wdk/amd64/WDFLDR.SYS"
        amd_library = build / "kmdf/amd64/WDF01000.SYS"
        for path, tail in ((amd_loader, b"loader"), (amd_library, b"library")):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(amd64 + tail)
        amd_owner = amd_library.with_name("WKWDFH.SYS")
        amd_boot = amd_library.with_name("WKWDFB.SYS")
        amd_owner.write_bytes(amd64 + struct.pack("<8sIII", b"WKWFOWN1", 0x8664, 6, 8))
        try:
            package(build, "amd64", 7)
        except FileNotFoundError as exc:
            check("WKWDFB.SYS" in str(exc), "partial amd64 payload is refused")
        else:
            check(False, "package accepted amd64 without a publisher")
        amd_boot.write_bytes(amd64 + b"amd64 publisher")
        stubs = build / "W600SX64"
        stubs.mkdir()
        for name in ("WKS600L.SYS", "WKS600U.SYS"):
            (stubs / name).write_bytes(amd64 + b"WKS600: load refused module=" + name.encode("ascii"))
        custom_owner = amd_owner.read_bytes()
        amd_owner.write_bytes(amd64 + struct.pack("<8sIII", b"WKWFOWN1", 0x8664, 1, 2))
        code, log = run(os.path.join(src, "installer", "package_own_kmdf.py"), "--build", str(build))
        check(code == 0, "default manifest generation: " + log.strip())
        default_manifest = amd_library.with_name("OWN.MET").read_bytes() if code == 0 else b""
        check(default_manifest[:24] == struct.pack("<8s4I", b"WKOWN002", 0x8664, 1, 1, 2),
              "default amd64 package uses build 1 and owner bounds 1 through 2")
        amd_owner.write_bytes(custom_owner)
        kit_manifest.write_bytes(data)
        for path in (amd_loader, amd_library, amd_owner, amd_boot):
            saved = path.read_bytes()
            path.write_bytes(loader)
            try:
                package(build, "amd64", 7, 6, 8)
            except ValueError:
                pass
            else:
                check(False, f"accepted x86 driver for amd64 {path.name}")
            path.write_bytes(saved)
        dll = bytearray(amd_loader.read_bytes())
        struct.pack_into("<H", dll, 0x80 + 22, 0x2002)
        original_loader = amd_loader.read_bytes()
        amd_loader.write_bytes(dll)
        try:
            package(build, "amd64", 7, 6, 8)
        except ValueError:
            pass
        else:
            check(False, "accepted an amd64 loader with IMAGE_FILE_DLL")
        amd_loader.write_bytes(original_loader)
        amd_metadata = package(build, "amd64", 7, 6, 8)["OWN.MET"]
        amd_library.with_name("OWN.MET").write_bytes(amd_metadata)
        archive = Path(root, "owner.zip")
        options = ("--x86-sequence", "2", "--amd64-sequence", "7",
                   "--amd64-owner-min", "6", "--amd64-owner-max", "8")
        for folder in ("nt4", "nt-x86", "nt-x64"):
            fixture_setup(build, folder)
        code, log = run(os.path.join(src, "installer", "release.py"), str(archive), *options)
        check(code == 0, "release stages the x86 services and both pairs: " + log.strip())
        if code == 0:
            with zipfile.ZipFile(archive) as z:
                check(z.read("nt3-4/kmdf/WKWDFH.SYS") == owner.read_bytes(), "archive holds the exact owner")
                check(z.read("nt3-4/kmdf/OWN.MET") == data, "archive holds the package manifest")
                check([name for name in z.namelist() if Path(name).name == KMDF_HELPER] ==
                      ["nt3-4/kmdf/" + KMDF_HELPER], "the archive carries the console helper only in nt3-4/kmdf/")
                check(z.read("nt-x64/kmdf/WDFLDR.SYS") == amd_loader.read_bytes(),
                      "archive holds the amd64 loader")
                check(z.read("nt-x64/kmdf/WDF01000.SYS") == amd_library.read_bytes(),
                      "archive holds the amd64 library")
                sums = z.read("SHA256SUMS").decode("ascii").splitlines()
                stage = Path(root, "releases", kit)
                staged_sums = (stage / "SHA256SUMS").read_text(encoding="ascii").splitlines()
                for slot, path in enumerate((amd_loader, amd_library, amd_owner, amd_boot, *sorted(stubs.iterdir()))):
                    member = f"nt-x64/kmdf/{path.name}"
                    data64 = path.read_bytes()
                    digest = hashlib.sha256(data64)
                    entry = f"{digest.hexdigest()}  {member}"
                    check(z.read(member) == data64 and entry in sums,
                          f"archive and checksum list hold the built {member}")
                    check((stage / member).read_bytes() == data64 and entry in staged_sums,
                          f"stage and checksum list hold the built {member}")
                    offset = 24 + slot * 36
                    check(amd_metadata[offset:offset + 36] == struct.pack("<I32s", len(data64), digest.digest()),
                          f"amd64 manifest binds {path.name}")
                check(z.read("nt-x64/kmdf/OWN.MET") == amd_metadata,
                      "archive holds the amd64 manifest")
        boot = build / "WKWDFB.SYS"
        original = boot.read_bytes()
        check(data[132:168] == struct.pack("<I32s", len(original), hashlib.sha256(original).digest()),
              "manifest binds the publisher size and hash")
        boot.write_bytes(amd64)
        try:
            package(build, "x86", 2)
        except ValueError as exc:
            check("architecture" in str(exc), "publisher must be an x86 native driver")
        else:
            check(False, "package accepted an amd64 boot publisher for x86")
        boot.write_bytes(original)
        for image in (owner, boot, amd_owner, amd_boot, *sorted(stubs.iterdir())):
            original = image.read_bytes()
            image.write_bytes(original + b"stale")
            code, log = run(os.path.join(src, "installer", "release.py"), str(archive), *options)
            check(code == 1 and "manifest disagrees" in log,
                  "release refuses stale metadata for " + image.name)
            image.write_bytes(original)
        for folder in (kit_manifest.parent, amd_library.parent):
            (folder / "OWNER.FLG").write_bytes(b"1")
        tool = os.path.join(src, "installer", "package_own_kmdf.py")
        code, log = run(tool, "--build", str(build), *options)
        check(code == 0, "manifest generation: " + log.strip())
        check(not any((folder / "OWNER.FLG").exists()
                      for folder in (kit_manifest.parent, amd_library.parent)),
              "manifest generation removes obsolete owner flags")
    for name in KMDF_SERVICES.values():
        with tempfile.TemporaryDirectory() as root:
            src = build_tree(root, leave_out=name)
            build = Path(src, "build")
            tool = os.path.join(src, "installer", "package_own_kmdf.py")
            code, log = run(tool, "--build", str(build))
            check(code == 1 and name in log and "required x86 KMDF service image is missing" in log,
                  "manifest requires " + name + ": " + log.strip())
            code, log = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
            check(code == 1 and "not built:" in log and name in log,
                  "release requires " + name + ": " + log.strip())
            check(not Path(root, "releases").exists(), "missing service leaves releases untouched")
    for name in ("KMDF98/WDFLDR.SYS", "KMDF98/WDF01000.SYS", "HOSTCTL.EXE"):
        with tempfile.TemporaryDirectory() as root:
            src = build_tree(root)
            build = Path(src, "build")
            desktop = build / "setup/98-me/SETUP.EXE"
            payload = (build / name).read_bytes()
            block = struct.pack("<I", len(payload)) + payload
            original = desktop.read_bytes()
            check(original.count(block) == 1, "the current 98/Me Setup has one " + name + " block")
            desktop.write_bytes(original.replace(block, b"", 1))
            code, log = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
            check(code == 1 and f"98-me/SETUP.EXE lacks a current ../build/{name} payload" in log,
                  "release refuses an installer missing " + name + ": " + log.strip())
            check(not Path(root, "releases").exists(), "missing installer block leaves releases untouched")

    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        build = Path(src, "build")
        desktop = build / "setup/98-me/SETUP.EXE"
        payload = (build / "W100.386").read_bytes()
        desktop.write_bytes(desktop.read_bytes() + struct.pack("<I", len(payload)) + payload)
        code, log = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
        check(code == 1 and "98-me/SETUP.EXE embeds an unassigned ../build/W100.386" in log,
              "release refuses a 98/Me installer with a Windows 95 block: " + log.strip())

    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        build = Path(src, "build")
        desktop = build / "setup/98-me/SETUP.EXE"
        payload = (build / "HOSTCTL.EXE").read_bytes()
        block = struct.pack("<I", len(payload)) + payload
        desktop.write_bytes(desktop.read_bytes() + block)
        code, log = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
        check(code == 1 and "98-me/SETUP.EXE duplicates a current ../build/HOSTCTL.EXE payload" in log,
              "release refuses a duplicate assigned installer block: " + log.strip())

    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        build = Path(src, "build")
        desktop = build / "setup/nt-x86/SETUP.EXE"
        original = desktop.read_bytes()
        offset = original.index(b"NullsoftInst") + len(b"NullsoftInst") + 8
        size, = struct.unpack_from("<I", original, offset)
        end = offset + 4 + size
        extra = b"123:" + b"A" * 64 + b"\0"
        desktop.write_bytes(original[:offset] + struct.pack("<I", size + len(extra))
                            + original[offset + 4:end] + extra + original[end:])
        code, log = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
        check(code == 1 and "nt-x86/SETUP.EXE embeds an unexpected identity pin" in log,
              "release refuses a stale or extra installer pin: " + log.strip())

    # The NT 4.0 Setup carries the identities of released drivers: all of them, and there only.
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        build = Path(src, "build")
        first = released_identities(build)[0]
        for folder, old, new, label in (("nt4", first, b"9" + first, "an NT 4.0 Setup without a released identity"),
                                        ("nt4", None, b"7:" + b"A" * 64, "an identity that no released kit has"),
                                        ("nt-x86", None, first, "a released identity in another level's Setup")):
            target = build / "setup" / folder / "SETUP.EXE"
            original = target.read_bytes()
            offset = original.index(b"NullsoftInst") + len(b"NullsoftInst") + 8
            size, = struct.unpack_from("<I", original, offset)
            header = original[offset + 4:offset + 4 + size]
            header = header.replace(old + b"\0", new + b"\0") if old else header + new + b"\0"
            target.write_bytes(original[:offset] + struct.pack("<I", len(header)) + header
                               + original[offset + 4 + size:])
            code, log = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
            member = ("nt3-4/nt4" if folder == "nt4" else folder) + "/SETUP.EXE"
            check(code == 1 and member + " embeds an unexpected identity pin" in log,
                  "release refuses " + label + ": " + log.strip())
            target.write_bytes(original)

    # A stale or missing 98 cold payload stops the release (record 0146).
    for name in ("KMDF98/WDFLDR.SYS", "KMDF98/KMDF98.NSH"):
        with tempfile.TemporaryDirectory() as root:
            src = build_tree(root, leave_out=name)
            code, log = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
            check(code == 1 and "own KMDF for 98 SE and Me" in log,
                  "release requires " + name + ": " + log.strip())
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        Path(src, "build", "KMDF98", "WDFLDR.SYS").write_bytes(b"other loader")
        code, log = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
        check(code == 1 and "own KMDF for 98 SE and Me" in log, "release refuses a stale 98 loader: " + log.strip())
    # A missing or stale Windows 95 payload stops the release (record 0123).
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root, leave_out="KMDF95/KMDF95.NSH")
        code, log = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
        check(code == 1 and "KMDF95.NSH" in log, "release requires KMDF95.NSH: " + log.strip())
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        nsh = Path(src, "build", "KMDF95", "KMDF95.NSH")
        nsh.write_text(nsh.read_text(encoding="ascii").replace("KMDF95_LIB_SIZE ", "KMDF95_LIB_SIZE 1"),
                       encoding="ascii")
        code, log = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
        check(code == 1 and "own KMDF for Windows 95" in log, "release refuses a stale 95 payload: " + log.strip())
    route = runpy.run_path(os.path.join(SRC, "installer", "route0150.py"))
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        build = Path(src, "build")
        release = os.path.join(src, "installer", "release.py")
        lock = build / route["BUILDING"]
        lock.touch()
        code, log = run(release, "--no-amd64")
        check(code == 1 and ".thread-provider-building" in log and "delete it if no build is running" in log,
              "release refuses a locked build: " + log.strip())
        lock.unlink()
        mode = "route ref-translate=1"
        (build / route["CLAIM"]).write_text(mode + "\n", encoding="ascii")
        for name in route["IMAGES"]:
            image = build / name
            route["receipt"](image).write_text(route["identity"](mode, image.read_bytes()), encoding="ascii")
        code, log = run(release, "--no-amd64")
        check(code == 1 and "mode 'route' required" in log,
              "release refuses a reference-translation build with matching receipts: " + log.strip())
        check(not Path(root, "releases").exists(), "a diagnostic route mode leaves the release stage untouched")
    for name in route["IMAGES"]:
        with tempfile.TemporaryDirectory() as root:
            src = build_tree(root, leave_out=name)
            build = Path(src, "build")
            release = os.path.join(src, "installer", "release.py")
            code, log = run(release, "--no-amd64")
            check(code == 1 and name in log.replace("\\", "/") and "matching route 0150" in log,
                  "release requires a verified " + name + ": " + log.strip())
            payload = b"new route fixture"
            image = build / name
            image.parent.mkdir(parents=True, exist_ok=True)
            image.write_bytes(payload)
            route["receipt"](image).write_text(route["identity"]("route", payload), encoding="ascii")
            code, log = run(release, "--no-amd64")
            check(code == 1 and "lacks the current " + name + " payload" in log,
                  "release refuses a stale Desktop payload: " + log.strip())
            check(not Path(root, "releases").exists(), "a route mismatch leaves the release stage untouched")
    # ... and over each altered copy, which must be refused.
    release_text = open(os.path.join(SRC, "installer", "release.py"), "rb").read().decode("ascii").replace("\r\n", "\n")
    for what, old, new, expected in RELEASE_ALTERATIONS:
        if release_text.count(old) != 1:
            check(False, "release.py must contain exactly one match for alteration " + what)
            continue
        with tempfile.TemporaryDirectory() as root:
            src = build_tree(root)
            with open(os.path.join(src, "installer", "release.py"), "wb") as f:
                f.write(release_text.replace(old, new, 1).encode("ascii"))
            problems = release_problems(root, src, kit, "altered")
            check(refused_for(problems, expected),
                  "the checks refuse a release.py that %s for that: %s" % (what, problems))
    # A release.py that does not run is refused, and is not taken for any
    # alteration's problem.
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        with open(os.path.join(src, "installer", "release.py"), "wb") as f:
            f.write((release_text + "\nraise SystemExit(3)\n").encode("ascii"))
        problems = release_problems(root, src, kit, "broken")
        check(problems and problems[0].startswith(NOT_RUN), "a release.py that does not run is refused")
        for what, _, _, expected in RELEASE_ALTERATIONS:
            check(not refused_for(problems, expected),
                  "a release.py that does not run is not taken for one that " + what)
    for name in (*CONVERTER, *X86_SETUPS.values()):
        with tempfile.TemporaryDirectory() as root:
            src = build_tree(root, leave_out=name)
            code, out = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
            check(code != 0 and name in out.replace("\\", "/"), "release.py refuses a build without " + name + ": " + out.strip())
            check(not os.path.exists(os.path.join(root, "releases")), "a build without %s leaves releases/ as it was" % name)
    # A converter that an earlier version's build left is refused.
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        for path in (os.path.join(src, "build", *folder, "INFCONVC.EXE") for folder in ((), ("NT3",))):
            data = Path(path).read_bytes()
            Path(path).write_bytes(re.sub(rb"(Converter, kit )[0-9.]+", rb"\g<1>1.9", data))
            check(data != Path(path).read_bytes(), "the converter's version is altered")
        code, out = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
        check(code != 0 and "INFCONVC.EXE is not the INF converter of version" in out,
              "release.py refuses the converter of another version: " + out.strip())
    for relative in KMDF_MEDIA.values():
        with tempfile.TemporaryDirectory() as root:
            src = build_tree(root, leave_out=relative)
            archive = os.path.join(root, "release.zip")
            missing = os.path.join(src, "build", *relative.split("/"))
            if relative == "WDFLDR.SYS":
                check(all(Path(src, "build", name).is_file() for name in KMDF_SERVICES.values()),
                      "the missing loader fixture still has both service images")
            code, out = run(os.path.join(src, "installer", "release.py"), archive, "--no-amd64")
            check(code == 1 and "release.py: not built: " in out and missing in out,
                  "release.py refuses a build without %s: %s" % (relative, out.strip()))
            code, out = run(os.path.join(src, "qa", "check_media.py"), "--no-amd64")
            check(code == 1 and out.strip() == missing + " is missing",
                  "check_media.py refuses a build without %s: %s" % (relative, out.strip()))
            check(not os.path.exists(os.path.join(root, "releases")) and not os.path.exists(archive),
                  "a build without %s produces neither a stage nor an archive" % relative)
    check_make_wiring()
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        project = root
        archive = os.path.join(root, "out", "release.zip")
        for script, options in (
            ("package_own_kmdf.py", ("--build", str(Path(src, "build")))),
            ("release.py", (archive,)),
        ):
            code, out = run(os.path.join(src, "installer", script), *options)
            check(code == 1 and "amd64 KMDF payload is missing" in out and "--no-amd64" in out,
                  script + " requires amd64 by default: " + out.strip())
        check(not Path(root, "releases").exists() and not Path(archive).exists(),
              "missing amd64 leaves the stage and archive untouched")
        code, out = run(os.path.join(src, "installer", "package_own_kmdf.py"),
                        "--build", str(Path(src, "build")), "--no-amd64")
        check(code == 0, "package_own_kmdf.py permits an explicit x86-only build: " + out.strip())
        code, out = run(os.path.join(src, "installer", "release.py"), archive, "--no-amd64")
        check(code == 0, "release.py stages an explicit x86-only build: " + out.strip())
        staged = os.path.join(project, "releases", kit, "nt3-4", "host", "STREAM.SYS")
        check(os.path.isfile(staged), "releases/%s/nt3-4/host/STREAM.SYS is staged" % kit)
        if os.path.isfile(staged):
            built = open(os.path.join(src, "build", "STREAM.SYS"), "rb").read()
            check(open(staged, "rb").read() == built, "the staged STREAM.SYS is the built file")
        with zipfile.ZipFile(archive) as z:
            check("nt3-4/host/STREAM.SYS" in z.namelist(), "the archive holds nt3-4/host/STREAM.SYS")
            collector = Path(src, "build", "HOSTCTL.EXE").read_bytes()
            for path in ("tools/HOSTCTL.EXE", "nt3-4/HOSTCTL.EXE", "nt3-4/host/HOSTCTL.EXE"):
                check(path in z.namelist() and z.read(path) == collector,
                      "the archive holds the built collector at " + path)
                staged = Path(project, "releases", kit, path)
                check(staged.is_file() and staged.read_bytes() == collector,
                      "the release stage holds the built collector at " + path)
            check(not any(name.upper().split("/")[-1] in ("WKS600L.SYS", "WKS600U.SYS")
                          for name in z.namelist()), "the WKS600 stubs have no loose archive entries")
            for diagnostic in ("WIN3/WINWDM.386", "nt3-4/WINWDM.SYS", "nt3-4/W130.SYS"):
                check(diagnostic not in z.namelist(), "the archive excludes " + diagnostic)
        code, out = run(os.path.join(src, "qa", "check_media.py"), archive, "--no-amd64")
        check(code == 0, "check_media.py passes over the archive: " + out.strip())
        check(f"{len(X86_SETUPS) + 2} Setup binaries checked" in out, "check_media.py counts the Setup binaries: " + out.strip())
        with zipfile.ZipFile(archive) as z:
            for container, relative in X86_SETUPS.items():
                built = Path(src, "build", relative).read_bytes()
                staged = Path(project, "releases", kit, container)
                check(staged.is_file() and staged.read_bytes() == built,
                      "release stage contains the built " + container)
                check(container in z.namelist() and z.read(container) == built,
                      "release archive contains the built " + container)
        with zipfile.ZipFile(archive) as z:
            for path in ("95/WDMWAV16.DRV", "98-me/fe/QEMUAUD.INF", "nt3-4/audio/PORTCLS.SYS",
                         "nt3-4/audio/KS.SYS", "nt3-4/usb/USBD.SYS"):
                check(path in z.namelist(), "the archive holds " + path)
            check("95/WDMWAV16.INF" not in z.namelist(), "the archive omits the retired MEDIA INF")

        code, out = run(os.path.join(src, "qa", "check_media.py"))
        check(code == 0 and f"{len(SETUPS) + 2} Setup binaries checked" in out,
              "check_media.py checks both architectures: " + out.strip())

        # An older archive may still contain a WIN3 payload.
        legacy = os.path.join(root, "out", "legacy.zip")
        shutil.copyfile(archive, legacy)
        with zipfile.ZipFile(legacy, "a") as z:
            z.writestr("WIN3/SETUP.EXE", b"old")
        code, out = run(os.path.join(src, "qa", "check_media.py"), legacy, "--no-amd64")
        check(code != 0 and "omits WIN3" in out, "check_media.py refuses a WIN3 archive: " + out.strip())

        # The archive without the file is refused.
        broken = os.path.join(root, "out", "broken.zip")
        with zipfile.ZipFile(archive) as z, zipfile.ZipFile(broken, "w") as w:
            for item in z.infolist():
                if item.filename != "nt3-4/host/STREAM.SYS":
                    w.writestr(item, z.read(item.filename))
        code, out = run(os.path.join(src, "qa", "check_media.py"), broken, "--no-amd64")
        check(code != 0 and "nt3-4/host/STREAM.SYS" in out, "check_media.py refuses an archive without STREAM.SYS: " + out.strip())

        for extra in (False, True):
            with zipfile.ZipFile(archive) as z, zipfile.ZipFile(broken, "w") as w:
                for item in z.infolist():
                    if extra or item.filename != "sdk/winwdm.lib":
                        w.writestr(item, z.read(item))
                if extra:
                    w.writestr("unlisted.txt", b"unlisted")
            code, out = run(os.path.join(src, "qa", "check_media.py"), broken, "--no-amd64")
            expected = ("SHA256SUMS does not list unlisted.txt" if extra else
                        "sdk/winwdm.lib is listed in SHA256SUMS but absent from the archive")
            check(code == 1 and expected in out, "check_media.py requires exact manifest coverage: " + out.strip())

        # The archive without one of the converter or KMDF files is refused.
        for lost in (*("tools/" + name for name in CONVERTER), *KMDF_MEDIA):
            nolost = os.path.join(root, "out", "no-" + lost.replace("/", "-") + ".zip")
            with zipfile.ZipFile(archive) as z, zipfile.ZipFile(nolost, "w") as w:
                for item in z.infolist():
                    if item.filename != lost:
                        w.writestr(item, z.read(item.filename))
            code, out = run(os.path.join(src, "qa", "check_media.py"), nolost, "--no-amd64")
            check(code != 0 and lost + " is not in the archive" in out, "check_media.py refuses an archive without " + lost + ": " + out.strip())

        for lost in KMDF_MEDIA:
            nosum = os.path.join(root, "out", "no-sum-" + os.path.basename(lost) + ".zip")
            with zipfile.ZipFile(archive) as z, zipfile.ZipFile(nosum, "w") as w:
                for item in z.infolist():
                    data = z.read(item)
                    if item.filename == "SHA256SUMS":
                        data = b"".join(line for line in data.splitlines(keepends=True)
                                        if not line.rstrip().endswith(b"  " + lost.encode("ascii")))
                    w.writestr(item, data)
            code, out = run(os.path.join(src, "qa", "check_media.py"), nosum, "--no-amd64")
            check(code != 0 and "SHA256SUMS does not list the built " + lost in out,
                  "check_media.py refuses an archive without the checksum for " + lost)

        # The archive with another file's bytes under the name is refused.
        other = os.path.join(root, "out", "other.zip")
        with zipfile.ZipFile(archive) as z, zipfile.ZipFile(other, "w") as w:
            for item in z.infolist():
                data = z.read(item.filename)
                if item.filename == "nt3-4/host/STREAM.SYS":
                    data = data + b"x"
                w.writestr(item, data)
        code, out = run(os.path.join(src, "qa", "check_media.py"), other, "--no-amd64")
        check(code != 0 and "differs" in out, "check_media.py refuses a changed STREAM.SYS: " + out.strip())

    # A full development build and stale staging must yield the same release.
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root, with_win3=True)
        old = os.path.join(root, "releases", kit, "WIN3")
        os.makedirs(old)
        open(os.path.join(root, "releases", kit, "SHA256SUMS"), "wb").write(b"old")
        for name in ("SETUP.EXE", "WINWDM.386", "W130.386"):
            with open(os.path.join(old, name), "wb") as f:
                f.write(b"old")
        archive = os.path.join(root, "out", "release.zip")
        code, out = run(os.path.join(src, "installer", "release.py"), archive, "--no-amd64")
        check(code == 0, "release.py stages with WIN3 development outputs: " + out.strip())
        check(not os.path.exists(old), "a stale WIN3 folder is removed from the stage")
        check(os.path.isfile(os.path.join(src, "build", "WIN3", "SETUP.EXE")), "WIN3 development output survives")
        with zipfile.ZipFile(archive) as z:
            check(not any(name.startswith("WIN3/") for name in z.namelist()),
                  "the release archive excludes WIN3 development outputs")

    # Not built: nothing is staged, and the check names the file.
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root, leave_out="STREAM.SYS")
        code, out = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
        check(code != 0 and "STREAM.SYS" in out, "release.py refuses a build without STREAM.SYS: " + out.strip())
        check(not os.path.exists(os.path.join(root, "releases")), "a refused staging leaves releases/ as it was")
        code, out = run(os.path.join(src, "qa", "check_media.py"), "--no-amd64")
        check(code != 0, "check_media.py refuses a build without STREAM.SYS")

    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        with open(os.path.join(src, "build", "WIN95", "WDMWAV16.INF"), "wb") as f:
            f.write(b"retired")
        code, out = run(os.path.join(src, "qa", "check_media.py"), "--no-amd64")
        check(code != 0 and "retired installer INF" in out, "the media check rejects a stale build INF")

    for relative in ("RDCCNG.SYS", "RDCCNG.ID", "setup/95/SETUP.EXE"):
        with tempfile.TemporaryDirectory() as root:
            src = build_tree(root, leave_out=relative)
            code, out = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
            missing_path = os.path.join(src, "build", *relative.split("/"))
            check(code != 0 and "release.py: not built:" in out and missing_path in out and "Traceback" not in out,
                  "release.py diagnoses missing " + relative)
            check(not Path(root, "releases").exists(), "refused CNG staging leaves releases alone")
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        desktop = Path(src, "build", "setup/95/SETUP.EXE")
        cng = Path(src, "build", "RDCCNG.SYS").read_bytes()
        desktop.write_bytes(desktop.read_bytes().replace(cng, b"x" * len(cng)))
        code, out = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
        check(code != 0 and "lacks the current RDCCNG.SYS" in out, "release refuses a stale embedded stand-in")

    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        desktop = Path(src, "build", "setup/95/SETUP.EXE")
        cng = Path(src, "build", "RDCCNG.SYS").read_bytes()
        desktop.write_bytes(desktop.read_bytes() + struct.pack("<I", len(cng)) + cng)
        code, out = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
        check(code != 0 and "more than one RDCCNG.SYS payload" in out,
              "release refuses two embedded copies of the stand-in")

    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        desktop = Path(src, "installer", "desktop.nsi")
        script = desktop.read_bytes().replace(b"Call Wdm600CngApply", b"; companion call missing", 1)
        desktop.write_bytes(script)
        code, out = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
        check(code != 0 and "WDM 6.00 CNG placement or removal is missing Call Wdm600CngApply" in out,
              "release refuses a desktop.nsi source missing a companion call")

    name = "WDMWAV16.DRV"
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root, leave_out="WIN95/" + name)
        code, out = run(os.path.join(src, "installer", "release.py"), "--no-amd64")
        check(code != 0 and name in out, "release.py requires " + name)
        code, out = run(os.path.join(src, "qa", "check_media.py"), "--no-amd64")
        check(code != 0 and name in out, "check_media.py requires " + name)

    # The Explorer installer's script.
    text = open(os.path.join(SRC, "installer", "desktop.nsi"), "rb").read().decode("ascii").replace("\r\n", "\n")
    lines = text.split("\n")
    install = text[text.index('Section "-WINWDM base"'):text.index('Section "Uninstall"')]
    uninstall = text[text.index('Section "Uninstall"'):]
    nt = install[install.index("${ElseIf} ${IsNT}"):install.index("host_service_kept:")]
    w9x = install[install.index("!insertmacro TargetDriver . 386"):]
    check('SetOutPath "$INSTDIR\\HOST"' in nt and nt.index('File "../build/STREAM.SYS"') > nt.index('SetOutPath "$INSTDIR\\HOST"')
          and nt.index('File "../build/STREAM.SYS"') < nt.index('SetOutPath "$INSTDIR"\n    IfErrors failed'),
          "the NT branch puts STREAM.SYS in the HOST folder")
    stream_steps = [w9x.find(step) for step in (
        'File "../build/WIN95/PORTCLS.SYS"',
        'File "../build/STREAM.SYS"',
        r'FlushSetupPath "$INSTDIR\STREAM.SYS"',
        'WriteRegStr HKLM "${VXD}" "StaticVxD"',
    )]
    check(0 <= stream_steps[0] < stream_steps[1] < stream_steps[2] < stream_steps[3],
          "the Windows 95 branch places STREAM.SYS beside PORTCLS.SYS and flushes it before the registration")
    check('Delete "$INSTDIR\\STREAM.SYS"' in install, "the failed install takes back the kit folder's STREAM.SYS")
    failed = install[install.index("  failed:\n"):install.index("  finished:\n")]
    host_prefix = 'Delete "$INSTDIR\\HOST\\'
    host_deletes = {line.strip() for line in failed.splitlines() if line.strip().startswith(host_prefix)}
    host_files = {"WDMHOST.SYS", "HOSTCTL.EXE", "WDMWAVE.DLL", "WAVETEST.EXE", "STREAM.SYS"}
    check(host_deletes == {host_prefix + name + '"' for name in host_files},
          "the failed install takes back exactly the HOST folder's kit files")
    check('Delete /REBOOTOK "$INSTDIR\\STREAM.SYS"' in uninstall, "the uninstaller deletes the kit folder's STREAM.SYS")
    check('Delete /REBOOTOK "$INSTDIR\\HOST\\STREAM.SYS"' in uninstall, "the uninstaller deletes the HOST folder's STREAM.SYS")
    check(len(lines) > 100, "the script was read")

    if failures:
        print("FAIL: %d of the checks failed" % len(failures))
        return 1
    print("PASS: synthetic release staging, ZIP and media checks, Setup block and pin checks, "
          "and source checks for package and import-audit wiring.")
    return 0


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        sys.exit(selftest())
    if sys.argv[1:] in ([], ["--no-amd64"]):
        sys.exit(check_upgrade(sys.argv[1:]))
    raise SystemExit(__doc__)
