"""Stage the installers in WINWDM/bin, an untracked folder, and optionally package the entire project."""
import argparse
import hashlib
from pathlib import Path
import shutil
import tempfile
import zipfile


def write_entry(archive, name, data):
    # Use the ZIP epoch and stable permissions across worktrees and hosts.
    entry = zipfile.ZipInfo("WINWDM/" + name, date_time=(1980, 1, 1, 0, 0, 0))
    entry.create_system = 3
    entry.external_attr = (0o100755 if data.startswith(b"#!") else 0o100644) << 16
    entry.compress_type = zipfile.ZIP_DEFLATED
    archive.writestr(entry, data)


source = Path(__file__).resolve().parents[1]
project = source.parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("destination", type=Path, nargs="?", help="optional ZIP output")
args = parser.parse_args()
outputs = [Path(name) for name in ("winwdm.lib", "winwdm-vmm.lib", "KITCHK.EXE")]
for platform, driver in (("WIN3", "WINWDM.386"), ("NT3", "WINWDM.SYS")):
    outputs += [Path(platform) / name for name in ("SETUP.EXE", "INFO.EXE", "UNINST.EXE", driver)]
    outputs += [Path(platform) / (stem + Path(driver).suffix) for stem in ("W100","W105","W110","W120","W130")]
# The NT 3.x wizard's optional NDIS component copies these from its own folder
# (design record 0031, section 3.5); desktop.nsi carries its own inside it.
outputs += [Path("NT3") / name for name in ("WKNDIS.SYS", "WKNDIS3.SYS", "WKNDIS31.SYS", "OEMSETUP.INF")]
# The wizard's WPA component copies these from its own folder too (record
# 0036, section 3.13); build_gui.py stages them beside NT3's SETUP.EXE.
outputs += [Path("NT3") / name for name in ("WKWPA.EXE", "WKWPASVC.EXE")]
outputs.append(Path("DESKTOP/SETUP.EXE"))
outputs.append(Path("AUDIO/PORTCLS.SYS"))
outputs.append(Path("AUDIO/KS.SYS"))
outputs += [Path("WIN95") / name for name in ("WDMWAV16.DRV", "WDMWAV16.INF")]
outputs.append(Path("USB/USBD.SYS"))
outputs.append(Path("FEAUDIO/QEMUAUD.INF"))
outputs += [Path("HOST") / name for name in ("WDMHOST.SYS", "HOSTCTL.EXE", "WDMWAVE.DLL", "WAVETEST.EXE", "STREAM.SYS")]

# DISK.TXT is the text beside the edition folders: copy a folder to the machine, run its SETUP.EXE.
outputs.append(Path("README.TXT"))

def built_file(relative):
    if relative.name == "README.TXT":
        return source / "installer" / "DISK.TXT"
    if relative.parts[0] == "HOST":
        return source / "build" / relative.name
    return source / "build" / relative


# bin/ is a staging folder, not tracked (.gitignore; docs/roadmap.md, task 0.11).
# Check every input first, so that a partial build leaves bin/ as it was.
missing = [str(built_file(relative)) for relative in outputs if not built_file(relative).is_file()]
if missing:
    raise SystemExit("release.py: not built: " + ", ".join(missing))

for relative in outputs:
    target = project / "bin" / relative
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as temp:
        temp_path = Path(temp.name)
    try:
        shutil.copyfile(built_file(relative), temp_path)
        temp_path.replace(target)
    finally:
        temp_path.unlink(missing_ok=True)

if args.destination is not None:
    files = [project / name for name in ("README.md", "LICENSE", ".gitignore", ".gitattributes")]
    files += [project / "bin" / relative for relative in outputs]
    files += sorted((project / "licenses").glob("*.txt"))
    files.append(source / "Makefile")
    for folder in ("gui", "host", "include", "installer", "kernel", "mk", "mmdrv", "ndis", "qa", "resources", "rt"):
        files += [f for f in (source / folder).rglob("*") if f.is_file() and "__pycache__" not in f.parts and not f.name.lower().endswith((".img", ".ima"))]
    args.destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=args.destination.parent, delete=False) as temp:
        temp_path = Path(temp.name)
    try:
        with zipfile.ZipFile(temp_path, "w", compression=zipfile.ZIP_DEFLATED) as archive:
            checksums = []
            for path in sorted(files):
                name = path.relative_to(project).as_posix()
                data = path.read_bytes()
                write_entry(archive, name, data)
                checksums.append(hashlib.sha256(data).hexdigest() + "  " + name)
            write_entry(archive, "SHA256SUMS", ("\n".join(checksums) + "\n").encode("utf-8"))
        temp_path.replace(args.destination)
    finally:
        temp_path.unlink(missing_ok=True)
