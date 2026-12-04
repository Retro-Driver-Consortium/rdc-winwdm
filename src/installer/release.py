"""Stage the kit of the release in releases/rdc-winwdm-<version>/ and optionally write the zip of the same files.

The kit is the program files only: the parent SETUP.EXE, the folder of each
edition's installer, the host, the audio and USB files, the libraries, the
readme, LICENSE and licenses/, and SHA256SUMS. The source is the repository at
the tag, not part of the zip. The version is KIT_VERSION of kit_version.nsh.
"""
import argparse
import hashlib
from pathlib import Path
import re
import shutil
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
project = source.parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("destination", type=Path, nargs="?", help="optional ZIP output (rdc-winwdm-<version>.zip)")
parser.add_argument("--out", type=Path, help="folder to stage the kit in (default releases/rdc-winwdm-<version>)")
args = parser.parse_args()
version = re.search(r'^!define KIT_VERSION "([0-9.]+)"\s*$',
                    (source / "installer" / "kit_version.nsh").read_text(encoding="ascii"), re.M)[1]
name = "rdc-winwdm-" + version
stage = args.out if args.out is not None else project / "releases" / name

outputs = [Path(n) for n in ("winwdm.lib", "winwdm-vmm.lib", "KITCHK.EXE")]
wizards = ("SETUP.EXE", "INFO.EXE", "UNINST.EXE")
targets = ("W100", "W105", "W110", "W120")
outputs += [Path("NT3") / n for n in wizards]
outputs += [Path("NT3") / (stem + ".SYS") for stem in targets]
# The NT 3.x wizard's optional NDIS component copies these from its own folder
# (design record 0031, section 3.5); desktop.nsi carries its own inside it.
outputs += [Path("NT3") / n for n in ("WKNDIS.SYS", "WKNDIS3.SYS", "WKNDIS31.SYS", "OEMSETUP.INF")]
# The wizard's WPA component copies these from its own folder too (record
# 0036, section 3.13); build_gui.py stages them beside NT3's SETUP.EXE.
outputs += [Path("NT3") / n for n in ("WKWPA.EXE", "WKWPASVC.EXE")]
outputs.append(Path("DESKTOP/SETUP.EXE"))
outputs.append(Path("AUDIO/PORTCLS.SYS"))
outputs.append(Path("AUDIO/KS.SYS"))
outputs += [Path("WIN95") / n for n in ("WDMWAV16.DRV", "WDMWAV16.INF")]
outputs.append(Path("USB/USBD.SYS"))
outputs.append(Path("FEAUDIO/QEMUAUD.INF"))
outputs += [Path("HOST") / n for n in ("WDMHOST.SYS", "HOSTCTL.EXE", "WDMWAVE.DLL", "WAVETEST.EXE", "STREAM.SYS")]
# The parent SETUP.EXE at the top of the kit starts the folder's Setup for the
# system it runs on (design record 0081).
outputs.append(Path("SETUP.EXE"))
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
    if relative.parts[0] == "HOST":
        return source / "build" / relative.name
    return source / "build" / relative


# Check every input first, so that a partial build leaves the stage as it was.
missing = [str(built_file(relative)) for relative in outputs if not built_file(relative).is_file()]
if missing:
    raise SystemExit("release.py: not built: " + ", ".join(missing))

members = {relative.as_posix(): built_file(relative).read_bytes() for relative in outputs}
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
