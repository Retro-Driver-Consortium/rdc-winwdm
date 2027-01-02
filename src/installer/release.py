"""Stage the kit of the release in releases/rdc-winwdm-<version>/ and optionally write the zip of the same files.

The kit is the program files only: the parent SETUP.EXE, the folder of each
edition's installer, KITCHK.EXE, RDC INF Converter (INFCONV.EXE and
INFCONVC.EXE, design record 0111, with INFCONV.ID for Setup, 0219), the host, the audio and USB files, the
own KMDF pairs, native service images and the NT 3.x console helper, the libraries, the
readme, LICENSE and licenses/, and SHA256SUMS. The source is the repository at
the tag, not part of the zip. The version is KIT_VERSION of kit_version.nsh.
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import runpy
import shutil
import sys
import tempfile
import zipfile


def write_entry(archive, name, data):
    # Use the ZIP epoch and stable permissions across worktrees and hosts.
    entry = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
    entry.create_system = 3
    entry.external_attr = 0o100644 << 16
    entry.compress_type = zipfile.ZIP_DEFLATED
    archive.writestr(entry, data)


def released_pins(installer):
    """The identities of released kits' drivers that the NT 4.0 Setup carries (record 0177, section 6.3).
    They come from the released kits' payload tables, which check_upgrade.py holds to the kits, and not
    from the script's definitions, which are what is audited."""
    pins = set()
    for version in ("1.5", "1.6", "1.7", "1.8", "1.9", "1.10"):
        rows = json.loads((installer / ("upgrade-" + version + ".json")).read_text(encoding="ascii"))["files"]
        found = [row for row in rows
                 if row["folder"] == "nt3-4/nt4" and row["name"] in ("WDMHOST.SYS", "STREAM.SYS")]
        if len(found) != 2:
            raise ValueError("upgrade-" + version + ".json does not list the released drivers")
        pins.update(("%d:%s" % (row["size"], row["sha256"].upper())).encode("ascii") for row in found)
    return pins


def converter_id(version, images):
    """INFCONV.ID, by which Setup knows the converter beside it (design record 0219)."""
    rows = ["RDC INF Converter " + version]
    rows += ["%s %d:%s" % (leaf, len(images[leaf]), hashlib.sha256(images[leaf]).hexdigest().upper())
             for leaf in ("INFCONV.EXE", "INFCONVC.EXE")]
    return "".join(row + "\r\n" for row in rows).encode("ascii")


# In every version of the converter's programs: the head of their report.
CONVERTER_TEXT = b"RDC INF Converter conversion report"
# In this version's alone, before the version (qa/infconv/infconv_core.c).
CONVERTER_KIT = b"RDC INF Converter, kit "


def audit_converter_version(version, images):
    """INFCONV.ID says the version of the kit: the programs must be of it, not left from an earlier build."""
    for leaf, image in images.items():
        if CONVERTER_KIT + version.encode("ascii") + b"\0" not in image:
            raise ValueError(f"{leaf} is not the INF converter of version {version}")


def audit_converter(member, embedded, images):
    """No Setup holds the converter, this build's or another's, or its identity: a change of it alone
    leaves every SETUP.EXE as it was (design record 0219)."""
    for leaf, image in images.items():
        if CONVERTER_TEXT not in image:
            raise ValueError(f"{leaf} is not the INF converter")
    for data in embedded:
        if CONVERTER_TEXT in data:
            raise ValueError(f"{member} holds the INF converter")
        for leaf, image in images.items():
            if hashlib.sha256(image).hexdigest().upper().encode("ascii") in data.upper():
                raise ValueError(f"{member} holds the identity of {leaf}")


def audit_level_payloads(nsis, table, build, setups, released):
    blocks = {}
    for row, _, data in nsis["payload_blocks"](table, build):
        blocks.setdefault(row, set()).add(data)
    for folder, embedded in setups.items():
        member = f"{folder}/SETUP.EXE"
        level = SETUP_LEVELS[Path(folder).name]
        header, *payloads = embedded
        present = Counter(payloads)
        expected = set()
        # Exactly these and the pins of this build: one that is missing is refused too.
        expected_pins = set(released) if level == "NT4" else set()
        # ANSI NSIS strings can prefix an identity (for example P: for RDCCNG).
        pins = set(re.findall(rb"(?<![0-9A-Fa-f])(?:[0-9]+:)?[0-9A-Fa-f]{64}(?=\x00)", header))
        for name, row in table.items():
            if level not in row["levels"]:
                continue
            path = build / name
            suffix = path.suffix.upper()
            if name in ("../build/KMDF98/KMDF98.NSH", "../build/KMDF95/KMDF95.NSH"):
                cold_pins = kmdf98["setup_pins"](path.read_text(encoding="ascii"))
                if not cold_pins <= pins:
                    raise ValueError(f"{member} lacks the current {name} identities")
                expected_pins.update(cold_pins)
                continue
            if suffix in (".ICO", ".BMP", ".NSH"):
                # MUI resources and preprocessor input have no standalone block.
                continue
            if suffix in (".ID", ".SHA"):
                # These identities are expanded into the ANSI string table.
                pin = path.read_bytes().strip()
                if pin not in pins:
                    raise ValueError(f"{member} lacks the current {name} identity")
                expected_pins.add(pin)
                continue
            if name not in blocks:
                raise ValueError(f"{member}: not built: {name}")
            for data in blocks[name]:
                if present[data] == 0:
                    raise ValueError(f"{member} lacks a current {name} payload")
                if present[data] > 1:
                    raise ValueError(f"{member} duplicates a current {name} payload")
            expected.update(blocks[name])
        if pins != expected_pins:
            raise ValueError(f"{member} embeds an unexpected identity pin")
        unexpected = present.keys() - expected
        for name, data in blocks.items():
            if data & unexpected:
                raise ValueError(f"{member} embeds an unassigned {name} payload")


source = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(source / "installer"))
from package_own_kmdf import AMD64_STUBS, ARCHITECTURES, add_package_arguments, checked_manifest, package_settings
from route0150 import SETUP_LEVELS, embeds, package_images, payload_levels
from route0150 import reject_unassigned_payloads
from route0150 import check_payloads as check_route0150_payloads
project = source.parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("destination", type=Path, nargs="?", help="optional ZIP output (rdc-winwdm-<version>.zip)")
parser.add_argument("--out", type=Path, help="folder to stage the kit in (default releases/rdc-winwdm-<version>)")
add_package_arguments(parser)
args = parser.parse_args()
version = re.search(r'^!define KIT_VERSION "([0-9.]+)"\s*$',
                    (source / "installer" / "kit_version.nsh").read_text(encoding="ascii"), re.M)[1]
name = "rdc-winwdm-" + version
stage = args.out if args.out is not None else project / "releases" / name
build = source / "build"
# Level, path in the kit, and the input file relative to build/ unless absolute.
layout = [
    ("", "SETUP.EXE", "SETUP.EXE"),
    ("", "readme.txt", source / "installer/DISK.TXT"),
    ("", "LICENSE", project / "LICENSE"),
    *[("", "licenses/" + p.name, p) for p in sorted((project / "licenses").glob("*.txt"))],
    ("95", "95/SETUP.EXE", "setup/95/SETUP.EXE"),
    ("95", "95/WDMWAV16.DRV", "WIN95/WDMWAV16.DRV"),
    ("98-me", "98-me/SETUP.EXE", "setup/98-me/SETUP.EXE"),
    ("98-me", "98-me/fe/QEMUAUD.INF", "FEAUDIO/QEMUAUD.INF"),
    *[("nt3-4", "nt3-4/" + name, "NT3/" + name) for name in (
        "SETUP.EXE", "INFO.EXE", "UNINST.EXE", "W100.SYS", "W105.SYS", "W110.SYS", "W120.SYS",
    )],
    ("nt3-4", "nt3-4/RDCCNG.ID", "RDCCNG.ID"),
    ("nt3-4", "nt3-4/RDCCNG.SYS", "RDCCNG.SYS"),
    ("nt3-4", "nt3-4/nt4/SETUP.EXE", "setup/nt4/SETUP.EXE"),
    ("nt3-4", "nt3-4/host/WDMHOST.SYS", "WDMHOST.SYS"),
    ("nt3-4", "nt3-4/host/HOSTCTL.EXE", "HOSTCTL.EXE"),
    ("nt3-4", "nt3-4/host/WDMWAVE.DLL", "WDMWAVE.DLL"),
    ("nt3-4", "nt3-4/host/STREAM.SYS", "STREAM.SYS"),
    ("nt3-4", "nt3-4/host/WAVETEST.EXE", "WAVETEST.EXE"),
    ("nt3-4", "nt3-4/audio/PORTCLS.SYS", "AUDIO/PORTCLS.SYS"),
    ("nt3-4", "nt3-4/audio/KS.SYS", "AUDIO/KS.SYS"),
    ("nt3-4", "nt3-4/usb/USBD.SYS", "USB/USBD.SYS"),
    ("nt3-4", "nt3-4/kmdf/WDFLDR.SYS", "WDFLDR.SYS"),
    ("nt3-4", "nt3-4/kmdf/WDF01000.SYS", "kmdf/x86/WDF01000.SYS"),
    ("nt3-4", "nt3-4/kmdf/WKWDFH.SYS", "WKWDFH.SYS"),
    ("nt3-4", "nt3-4/kmdf/WKWDFB.SYS", "WKWDFB.SYS"),
    ("nt3-4", "nt3-4/kmdf/OWN.MET", "kmdf/x86/OWN.MET"),
    ("nt3-4", "nt3-4/kmdf/WKWDFX.EXE", "WKWDFX.EXE"),
    ("nt-x86", "nt-x86/SETUP.EXE", "setup/nt-x86/SETUP.EXE"),
    ("nt-x64", "nt-x64/SETUP.EXE", "setup/nt-x64/SETUP.EXE"),
    *[("nt-x64", "nt-x64/kmdf/" + Path(path).name, path) for path in (
        *ARCHITECTURES["amd64"][1:], "kmdf/amd64/OWN.MET", *sorted(AMD64_STUBS),
    )],
    ("tools", "tools/KITCHK.EXE", "KITCHK.EXE"),
    ("sdk", "sdk/winwdm.lib", "winwdm.lib"),
    ("sdk", "sdk/winwdm-vmm.lib", "winwdm-vmm.lib"),
]

tools = ("HOSTCTL.EXE", "INFCONV.EXE", "INFCONVC.EXE")
tool_folders = ("95", "98-me", "nt3-4", "nt-x86", "nt-x64", "tools")
layout.extend((level, f"{level}/{name}", f"NT3/{name}" if level == "nt3-4" else name)
              for level in tool_folders for name in tools)
if args.no_amd64:
    layout = [row for row in layout if row[0] != "nt-x64"]
    tool_folders = tuple(level for level in tool_folders if level != "nt-x64")

# Check every input first, so that a partial build leaves the stage as it was.
required = [build / path for level, _, path in layout if level != "nt-x64"]
missing = sorted({str(path) for path in required if not path.is_file()})
if missing:
    sys.exit("release.py: not built: " + ", ".join(missing))

nsis = runpy.run_path(str(source / "installer" / "check_nsis.py"))
kmdf98 = runpy.run_path(str(source / "installer" / "kmdf98.py"))
try:
    kmdf_payloads = {}
    for arch, sequence, low, high in package_settings(args):
        payload = checked_manifest(build, arch, sequence, low, high)
        if payload is None:
            if arch == "x86":
                raise ValueError("x86 KMDF payload is missing")
            if not args.no_amd64:
                raise ValueError("amd64 KMDF payload is missing; use --no-amd64 for an x86-only build")
            continue
        if arch == "x86" or not args.no_amd64:
            folder = "nt3-4/kmdf" if arch == "x86" else "nt-x64/kmdf"
            kmdf_payloads.update({f"{folder}/{leaf}": data for leaf, data in payload.items()})
    missing = sorted({str(build / path) for _, _, path in layout if not (build / path).is_file()})
    if missing:
        raise ValueError("not built: " + ", ".join(missing))

    if len({member.lower() for _, member, _ in layout}) != len(layout):
        raise ValueError("duplicate release manifest path")
    members = {member: (build / path).read_bytes() for _, member, path in layout}
    for member, data in kmdf_payloads.items():
        if members.get(member) != data:
            raise ValueError(member + " does not match the built KMDF payload")
    extra_kmdf = {"nt3-4/kmdf/WKWDFX.EXE",
                  *("nt-x64/kmdf/" + Path(path).name for path in AMD64_STUBS)}
    for member in members:
        if (str(PurePosixPath(member).parent) in ("nt3-4/kmdf", "nt-x64/kmdf")
                and member not in kmdf_payloads and member not in extra_kmdf):
            raise ValueError(member + " is not in the built KMDF payload")
    for name in tools:
        image = (build / name).read_bytes()
        folders = (*tool_folders, "nt3-4/host") if name == "HOSTCTL.EXE" else tool_folders
        for folder in folders:
            member = f"{folder}/{name}"
            if member not in members:
                raise ValueError("release manifest lacks " + member)
            if members[member] != image:
                raise ValueError(member + " does not match the built " + name)
    converter = {leaf: (build / leaf).read_bytes() for leaf in ("INFCONV.EXE", "INFCONVC.EXE")}
    audit_converter_version(version, converter)
    for folder in tool_folders:
        if folder != "tools":
            members[folder + "/INFCONV.ID"] = converter_id(version, converter)
    stream = "nt3-4/host/STREAM.SYS"
    if ([member for member in members if Path(member).name == "STREAM.SYS"] != [stream]
            or members[stream] != (build / "STREAM.SYS").read_bytes()):
        raise ValueError(stream + " must be the single loose copy of the built STREAM.SYS")

    faults = nsis["wdm600_cng_source"](
        (source / "installer/desktop.nsi").read_text(encoding="ascii"),
        (source / "installer/setup_wks600.nsh").read_text(encoding="ascii"))
    if faults:
        raise ValueError(faults[0])

    setups = ("95", "98-me", "nt3-4/nt4", "nt-x86")
    if not args.no_amd64:
        setups += ("nt-x64",)
    table = payload_levels()
    images = package_images(build)
    parent_payloads = {}
    for folder in setups:
        member = f"{folder}/SETUP.EXE"
        if member not in members:
            raise ValueError("release manifest lacks " + member)
        embedded = nsis["blocks"](member, members[member])
        try:
            if not embedded:
                raise ValueError("Setup has no header block")
            audit_converter(member, embedded, converter)
            level = SETUP_LEVELS[Path(folder).name]
            if embeds(table, level, "RDCCNG.ID"):
                nsis["wdm600_cng_payload"](build, embedded)
            elif embeds(table, level, "RDCCNG.SYS"):
                # The 98 family lays the image beside the supplement and pins
                # no identity of its own.
                if (embedded[1:].count((build / "RDCCNG.SYS").read_bytes()) != 1
                        or (build / "RDCCNG.ID").read_bytes().strip() + b"\0" in embedded[0]):
                    raise ValueError("Setup lacks the current RDCCNG.SYS payload")
            elif ((build / "RDCCNG.SYS").read_bytes() in embedded[1:]
                  or (build / "RDCCNG.ID").read_bytes().strip() + b"\0" in embedded[0]):
                raise ValueError("Setup embeds or pins another level's RDCCNG.SYS")
            if any(embeds(table, level, image) for image in images):
                check_route0150_payloads(images, embedded, level, table)
            reject_unassigned_payloads(images, embedded, level, table)
        except (OSError, ValueError, KeyError, TypeError) as error:
            raise ValueError(f"{member}: {error}") from error
        parent_payloads[folder] = embedded

except (OSError, ValueError, KeyError, TypeError) as error:
    sys.exit("release.py: %s; run make package" % error)

try:
    kmdf98["check_staged"](build)
except (OSError, ValueError, KeyError, TypeError) as error:
    sys.exit("release.py: own KMDF for 98 SE and Me: %s; run make package" % error)

try:
    kmdf98["check_staged95"](build)
except (OSError, ValueError, KeyError, TypeError) as error:
    sys.exit("release.py: own KMDF for Windows 95: %s; run make package" % error)

try:
    audit_level_payloads(nsis, table, build, parent_payloads,
                         released_pins(source / "installer"))
except (OSError, ValueError, KeyError, TypeError) as error:
    sys.exit("release.py: %s; run make package" % error)

checksums = "".join("%s  %s\n" % (hashlib.sha256(data).hexdigest(), member) for member, data in sorted(members.items()))
members["SHA256SUMS"] = checksums.encode("utf-8")

# The stage is exactly this release's tree: replace it whole.
if stage.exists():
    # Only ever remove a previous stage of a release: a folder with its SHA256SUMS.
    if not (stage / "SHA256SUMS").is_file():
        raise SystemExit("release.py: refusing to replace a folder that is not a release stage: " + str(stage))
    shutil.rmtree(stage)
for member, data in sorted(members.items()):
    target = stage / member
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(data)

if args.destination is not None:
    args.destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=args.destination.parent, delete=False) as temp:
        temp_path = Path(temp.name)
    try:
        with zipfile.ZipFile(temp_path, "w", compression=zipfile.ZIP_DEFLATED) as archive:
            for member, data in sorted(members.items()):
                write_entry(archive, member, data)
        temp_path.replace(args.destination)
    finally:
        temp_path.unlink(missing_ok=True)
