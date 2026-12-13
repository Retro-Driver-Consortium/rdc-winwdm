"""Stage the kit of the release in releases/rdc-winwdm-<version>/ and optionally write the zip of the same files.

The kit is the program files only: the parent SETUP.EXE, the folder of each
edition's installer, KITCHK.EXE, RDC INF Converter (INFCONV.EXE and
INFCONVC.EXE, design record 0111), the host, the audio and USB files, the
own KMDF pairs, native service images and the NT 3.x console helper, the libraries, the
readme, LICENSE and licenses/, and SHA256SUMS. The source is the repository at
the tag, not part of the zip. The version is KIT_VERSION of kit_version.nsh.
"""
import argparse
import hashlib
from pathlib import Path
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


source = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(source / "installer"))
from package_own_kmdf import ARCHITECTURES, add_package_arguments, checked_manifest, package_settings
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

outputs = [Path(n) for n in ("winwdm.lib", "winwdm-vmm.lib", "KITCHK.EXE", "INFCONV.EXE", "INFCONVC.EXE")]
wizards = ("SETUP.EXE", "INFO.EXE", "UNINST.EXE")
targets = ("W100", "W105", "W110", "W120")
outputs += [Path("NT3") / n for n in wizards]
outputs += [Path("NT3") / (stem + ".SYS") for stem in targets]
# The NT 3.x wizard's optional NDIS component copies these from its own folder
# (design record 0031, section 3.5); desktop.nsi carries its own inside it.
outputs += [Path("NT3") / n for n in ("WKNDIS.SYS", "WKNDIS3.SYS", "WKNDIS31.SYS", "OEMSETUP.INF")]
# Route A's additional NDIS 6.20 files (design records 0117 and 0116).
outputs += [Path("NT3") / n for n in ("WKNDIS6.SYS", "RDCCNG.SYS")]
# The wizard's WPA component copies these from its own folder too (record
# 0036, section 3.13); build_gui.py stages them beside NT3's SETUP.EXE.
outputs += [Path("NT3") / n for n in ("RDCWPA3.EXE", "WKWPASVC.EXE")]
# Desktop Setup embeds RDCN95.SYS and the rest of the optional NDIS payload,
# including the WKN6R.SYS
# template it places on Windows 98 Second Edition and Me (record 0119).
outputs.append(Path("DESKTOP/SETUP.EXE"))
# DESKTOP Setup on XP and Server 2003 runs its embedded WPA child
# (design record 0111, section 15). The child is also available as a
# loose file. It embeds all three WKN6.SYS images and their identities
# (design record 0117). The amd64 own KMDF is a DESKTOP component.
outputs.append(Path("DESKTOP/WPA/SETUP.EXE"))
outputs.append(Path("AUDIO/PORTCLS.SYS"))
outputs.append(Path("AUDIO/KS.SYS"))
outputs.append(Path("WIN95") / "WDMWAV16.DRV")
outputs.append(Path("USB/USBD.SYS"))
outputs.append(Path("FEAUDIO/QEMUAUD.INF"))
outputs += [Path("HOST") / n for n in ("WDMHOST.SYS", "HOSTCTL.EXE", "WDMWAVE.DLL", "WAVETEST.EXE", "STREAM.SYS")]
# The parent SETUP.EXE at the top of the kit starts the folder's Setup for the
# system it runs on (design record 0081).
outputs.append(Path("SETUP.EXE"))
# The diagnostic collector is also a loose tool at the kit root. NT3 Setup
# copies its sibling into the installed kit folder (design record 0145).
outputs += [Path("HOSTCTL.EXE"), Path("NT3/HOSTCTL.EXE")]
# The own-pair install takes its source from the console helper's folder.
kmdf_helper = Path("KMDF/WKWDFX.EXE")
outputs.append(kmdf_helper)
# DISK.TXT is the text beside the edition folders; the kit's readme.txt.
outputs.append(Path("readme.txt"))
outputs.append(Path("LICENSE"))
licenses = sorted((project / "licenses").glob("*.txt"))
outputs += [Path("licenses") / p.name for p in licenses]


def built_file(relative):
    if relative.name == "readme.txt":
        return source / "installer" / "DISK.TXT"
    if relative.name == "LICENSE":
        return project / "LICENSE"
    if relative.parts[0] == "licenses":
        return project / "licenses" / relative.name
    if relative.parts[0] == "HOST" or relative == kmdf_helper:
        return source / "build" / relative.name
    return source / "build" / relative


# Check every input first, so that a partial build leaves the stage as it was.
build = source / "build"
audit_inputs = [Path("RDCCNG.SYS"), Path("RDCCNG.ID"), Path("RDCN95.SYS")]
required = [built_file(relative) for relative in outputs + audit_inputs]
required.extend(build / name for name in ARCHITECTURES["x86"][1:])
missing = [str(path) for path in required if not path.is_file()]
if missing:
    raise SystemExit("release.py: not built: " + ", ".join(missing))

selection = built_file(Path("DESKTOP/WPA/SELECTION"))
wkn6_targets = ("WKN6XP", "WKN62K", "WKN6X64")
expected_selection = ["-DWITH_" + target for target in wkn6_targets]
if not selection.is_file() or selection.read_text(encoding="ascii").split() != expected_selection:
    sys.exit("release.py: DESKTOP/WPA/SETUP.EXE was not built with all three WKN6 payloads; run make package")
for target in wkn6_targets:
    image = built_file(Path(target, "WKN6.SYS"))
    identity = image.with_suffix(".ID")
    if not image.is_file() or not identity.is_file():
        sys.exit("release.py: not built: %s and %s" % (image, identity))

nsis = runpy.run_path(str(source / "installer" / "check_nsis.py"))
child = "DESKTOP/WPA/SETUP.EXE"
desktop = "DESKTOP/SETUP.EXE"
loose_cng = "NT3/RDCCNG.SYS"
try:
    members = {relative.as_posix(): built_file(relative).read_bytes() for relative in outputs}
    for member in (desktop, loose_cng, child):
        if member not in members:
            raise ValueError("release manifest lacks " + member)
    nsis["route_a_cng_wiring"]((source / "installer" / "desktop.nsi").read_text(encoding="ascii"))
    desktop_payloads = nsis["blocks"](desktop, members[desktop])
    nsis["route_a_cng_payload"](build, desktop_payloads)
    check_route0150_payloads(build, desktop_payloads)
    nsis["ndis95_time_payload"](build, desktop_payloads)
    if members[loose_cng] != built_file(Path("RDCCNG.SYS")).read_bytes():
        raise ValueError("NT3/RDCCNG.SYS does not match the built RDCCNG.SYS")
    child_payloads = nsis["blocks"](child, members[child])
    nsis["wkn6_release_payloads"](build, child_payloads)
    for image, markers in (
        ("WKN6R.SYS", (b"WKN6T: ", b"WKN6R: native firmware path open ")),
        ("WKNDIS.SYS", (b"wkndis pci %p: ring of the last 256 lines before the hang",)),
    ):
        for payload in (*desktop_payloads[1:], *child_payloads[1:], members["NT3/WKNDIS.SYS"]):
            if any(marker in payload for marker in markers):
                raise ValueError("trace strings from " + image + " in a release payload")
except (OSError, ValueError) as error:
    sys.exit("release.py: %s; run make package" % error)

# The 98 SE and Me cold payload is inside DESKTOP/SETUP.EXE; the built
# WKW120.VXD must carry its row (design record 0146). make package ran the
# full check (kmdf98.py package and check, the detector regenerated).
kmdf98 = runpy.run_path(str(source / "installer" / "kmdf98.py"))
try:
    kmdf98["check_staged"](build)
except (OSError, ValueError) as error:
    sys.exit("release.py: own KMDF for 98 SE and Me: %s; run make package" % error)

try:
    for arch, sequence, low, high in package_settings(args):
        payload = checked_manifest(build, arch, sequence, low, high)
        if payload is None:
            if not args.no_amd64:
                raise ValueError("amd64 KMDF payload is missing; use --no-amd64 for an x86-only build")
            continue
        for stem in ("WDFLDR", "WDF01000"):
            name = stem + ".SYS"
            image = payload[name]
            expected = "%d:%s" % (len(image), hashlib.sha256(image).hexdigest().upper())
            if arch == "amd64":
                # DESKTOP provisions the private owner and the WPA child uses it.
                if image in child_payloads[1:] or expected.encode("ascii") + b"\0" in child_payloads[0]:
                    raise ValueError("DESKTOP/WPA/SETUP.EXE still embeds or pins amd64 " + name + "; run make package")
            else:
                identity = build / "WKN6XP" / (stem + ".ID")
                if not identity.is_file() or identity.read_bytes() != expected.encode("ascii"):
                    raise ValueError(f"{identity} does not match the kit's KMDF pair; run make package")
        folder = "KMDF" if arch == "x86" else f"KMDF/{arch}"
        members.update({f"{folder}/{name}": data for name, data in payload.items()})
except (OSError, ValueError) as exc:
    raise SystemExit(f"release.py: {exc}") from exc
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
