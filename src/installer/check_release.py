"""check_release.py - release.py's staging and check_media.py's reading of it,
run over a fake build: the files of the shipped editions and the driver host
as a stub with the loader header check_media.py reads, in a copy of the
tree's script folders, so that no real build is needed.

What it checks for STREAM.SYS (design record 0033, section 3.9): release.py
stages it as HOST/STREAM.SYS from build/STREAM.SYS and refuses to stage
anything when it is not built; check_media.py counts it among the host's files,
refuses a build without it, and finds it in the release archive; the Explorer
installer's script names it for the NT host folder, for Windows 95's kit
folder, and for the failed install and the uninstall of both.

    python3 -I -B installer/check_release.py selftest

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

SRC = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
failures = []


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
    major, minor = (4, 0) if edition == "DESKTOP" else (3, 10)
    data[opt + 48:opt + 52] = struct.pack("<HH", major, minor)
    if subsystem is None:
        subsystem = 1 if name.upper().endswith(".SYS") else 2
    data[opt + 68:opt + 70] = struct.pack("<H", subsystem)
    return bytes(data)


def build_tree(root, leave_out=None, with_win3=False):
    """A copy of the scripts and a fake build under ROOT/src; returns ROOT/src."""
    src = os.path.join(root, "src")
    os.makedirs(os.path.join(src, "installer"))
    os.makedirs(os.path.join(src, "qa"))
    os.makedirs(os.path.join(src, "resources"))
    shutil.copy(os.path.join(SRC, "installer", "release.py"), os.path.join(src, "installer"))
    shutil.copy(os.path.join(SRC, "installer", "DISK.TXT"), os.path.join(src, "installer"))
    shutil.copy(os.path.join(SRC, "installer", "kit_version.nsh"), os.path.join(src, "installer"))
    shutil.copy(os.path.join(SRC, "qa", "check_media.py"), os.path.join(src, "qa"))
    for icon in ("kit.ico", "remove.ico"):
        shutil.copy(os.path.join(SRC, "resources", icon), os.path.join(src, "resources"))
    for name in ("README.md", "LICENSE", ".gitignore", ".gitattributes"):
        open(os.path.join(root, name), "wb").write(b"x")
    os.makedirs(os.path.join(root, "licenses"))
    open(os.path.join(src, "Makefile"), "wb").write(b"x")
    for folder in ("gui", "host", "include", "kernel", "mk", "mmdrv", "rt"):
        os.makedirs(os.path.join(src, folder))
    build = os.path.join(src, "build")

    def put(relative, data):
        if relative == leave_out:
            return
        path = os.path.join(build, relative)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        open(path, "wb").write(data)

    for name in ("winwdm.lib", "winwdm-vmm.lib", "KITCHK.EXE", "FEAUDIO/QEMUAUD.INF"):
        put(name, b"fake")
    editions = [("NT3", "WINWDM.SYS")]
    if with_win3:
        editions.append(("WIN3", "WINWDM.386"))
    for edition, driver in editions:
        names = ["SETUP.EXE", "INFO.EXE", "UNINST.EXE", driver]
        names += [stem + os.path.splitext(driver)[1] for stem in ("W100", "W105", "W110", "W120", "W130")]
        for name in names:
            put(edition + "/" + name, stub(edition, name))
    for name in ("WKNDIS.SYS", "WKNDIS3.SYS", "WKNDIS31.SYS", "OEMSETUP.INF"):
        put("NT3/" + name, stub("NT3", name))
    for name in ("WKWPA.EXE", "WKWPASVC.EXE"):
        put("NT3/" + name, stub("NT3", name))
    put("DESKTOP/SETUP.EXE", stub("DESKTOP", "SETUP.EXE"))
    put("SETUP.EXE", stub("NT3", "SETUP.EXE"))
    for relative in ("AUDIO/PORTCLS.SYS", "AUDIO/KS.SYS", "USB/USBD.SYS"):
        put(relative, b"fake")
    for name, subsystem in (("WDMHOST.SYS", 1), ("HOSTCTL.EXE", 3), ("WDMWAVE.DLL", 2), ("WAVETEST.EXE", 3), ("STREAM.SYS", 1)):
        put(name, stub("NT3", name, subsystem))
    put("WIN95/WDMWAV16.DRV", stub("WIN95", "WDMWAV16.DRV"))
    put("WIN95/WDMWAV16.INF", b"fixture")
    return src


def run(script, *args):
    result = subprocess.run([sys.executable, "-I", "-B", script] + list(args), capture_output=True, text=True)
    return result.returncode, result.stdout + result.stderr


def selftest():
    version = open(os.path.join(SRC, "installer", "kit_version.nsh")).read().split('KIT_VERSION "')[1].split('"')[0]
    kit = "rdc-winwdm-" + version
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root)
        project = root
        archive = os.path.join(root, "out", "release.zip")
        code, out = run(os.path.join(src, "installer", "release.py"), archive)
        check(code == 0, "release.py stages a complete build: " + out.strip())
        staged = os.path.join(project, "releases", kit, "HOST", "STREAM.SYS")
        check(os.path.isfile(staged), "releases/%s/HOST/STREAM.SYS is staged" % kit)
        if os.path.isfile(staged):
            built = open(os.path.join(src, "build", "STREAM.SYS"), "rb").read()
            check(open(staged, "rb").read() == built, "the staged STREAM.SYS is the built file")
        with zipfile.ZipFile(archive) as z:
            check("HOST/STREAM.SYS" in z.namelist(), "the archive holds HOST/STREAM.SYS")
            for diagnostic in ("WIN3/WINWDM.386", "NT3/WINWDM.SYS", "NT3/W130.SYS"):
                check(diagnostic not in z.namelist(), "the archive excludes " + diagnostic)
        code, out = run(os.path.join(src, "qa", "check_media.py"), archive)
        check(code == 0, "check_media.py passes over the archive: " + out.strip())
        check("fifteen" in out, "check_media.py counts 15 executable files: " + out.strip())

        with zipfile.ZipFile(archive) as z:
            for name in ("WDMWAV16.DRV", "WDMWAV16.INF"):
                check("WIN95/" + name in z.namelist(), "the archive holds " + name)

        # An older archive may still contain a WIN3 payload.
        legacy = os.path.join(root, "out", "legacy.zip")
        shutil.copyfile(archive, legacy)
        with zipfile.ZipFile(legacy, "a") as z:
            z.writestr("WIN3/SETUP.EXE", b"old")
        code, out = run(os.path.join(src, "qa", "check_media.py"), legacy)
        check(code != 0 and "omits WIN3" in out, "check_media.py refuses a WIN3 archive: " + out.strip())

        # The archive without the file is refused.
        broken = os.path.join(root, "out", "broken.zip")
        with zipfile.ZipFile(archive) as z, zipfile.ZipFile(broken, "w") as w:
            for item in z.infolist():
                if item.filename != "HOST/STREAM.SYS":
                    w.writestr(item, z.read(item.filename))
        code, out = run(os.path.join(src, "qa", "check_media.py"), broken)
        check(code != 0 and "HOST/STREAM.SYS" in out, "check_media.py refuses an archive without STREAM.SYS: " + out.strip())

        # The archive with another file's bytes under the name is refused.
        other = os.path.join(root, "out", "other.zip")
        with zipfile.ZipFile(archive) as z, zipfile.ZipFile(other, "w") as w:
            for item in z.infolist():
                data = z.read(item.filename)
                if item.filename == "HOST/STREAM.SYS":
                    data = data + b"x"
                w.writestr(item, data)
        code, out = run(os.path.join(src, "qa", "check_media.py"), other)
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
        code, out = run(os.path.join(src, "installer", "release.py"), archive)
        check(code == 0, "release.py stages with WIN3 development outputs: " + out.strip())
        check(not os.path.exists(old), "a stale WIN3 folder is removed from the stage")
        check(os.path.isfile(os.path.join(src, "build", "WIN3", "SETUP.EXE")), "WIN3 development output survives")
        with zipfile.ZipFile(archive) as z:
            check(not any(name.startswith("WIN3/") for name in z.namelist()),
                  "the release archive excludes WIN3 development outputs")

    # Not built: nothing is staged, and the check names the file.
    with tempfile.TemporaryDirectory() as root:
        src = build_tree(root, leave_out="STREAM.SYS")
        code, out = run(os.path.join(src, "installer", "release.py"))
        check(code != 0 and "STREAM.SYS" in out, "release.py refuses a build without STREAM.SYS: " + out.strip())
        check(not os.path.exists(os.path.join(root, "releases")), "a refused staging leaves releases/ as it was")
        code, out = run(os.path.join(src, "qa", "check_media.py"))
        check(code != 0, "check_media.py refuses a build without STREAM.SYS")

    for name in ("WDMWAV16.DRV", "WDMWAV16.INF"):
        path = "WIN95/" + name
        with tempfile.TemporaryDirectory() as root:
            src = build_tree(root, leave_out=path)
            code, out = run(os.path.join(src, "installer", "release.py"))
            check(code != 0 and name in out, "release.py requires " + name)
            code, out = run(os.path.join(src, "qa", "check_media.py"))
            check(code != 0 and name in out, "check_media.py requires " + name)

    # The Explorer installer's script.
    text = open(os.path.join(SRC, "installer", "desktop.nsi"), "rb").read().decode("ascii").replace("\r\n", "\n")
    lines = text.split("\n")
    install = text[text.index('Section "-WINWDM base"'):text.index('Section "Uninstall"')]
    uninstall = text[text.index('Section "Uninstall"'):]
    nt = install[install.index("${ElseIf} ${IsNT}"):install.index("host_service_kept:")]
    w9x = install[install.index("!insertmacro TargetDriver . 386"):install.index("WriteUninstaller")]
    check('SetOutPath "$INSTDIR\\HOST"' in nt and nt.index('File "../build/STREAM.SYS"') > nt.index('SetOutPath "$INSTDIR\\HOST"')
          and nt.index('File "../build/STREAM.SYS"') < nt.index('SetOutPath "$INSTDIR"\n    IfErrors failed'),
          "the NT branch puts STREAM.SYS in the HOST folder")
    check('File "../build/STREAM.SYS"' in w9x and w9x.index('File "../build/STREAM.SYS"') > w9x.index("WIN95/PORTCLS.SYS")
          and w9x.index('File "../build/STREAM.SYS"') < w9x.index("StaticVxD"),
          "the Windows 95 branch puts STREAM.SYS in the kit folder beside PORTCLS.SYS, before the registration")
    check('Delete "$INSTDIR\\STREAM.SYS"' in install, "the failed install takes back the kit folder's STREAM.SYS")
    check('Delete "$INSTDIR\\HOST\\*.*"' in install, "the failed install takes back the HOST folder's files")
    check('Delete /REBOOTOK "$INSTDIR\\STREAM.SYS"' in uninstall, "the uninstaller deletes the kit folder's STREAM.SYS")
    check('Delete /REBOOTOK "$INSTDIR\\HOST\\STREAM.SYS"' in uninstall, "the uninstaller deletes the HOST folder's STREAM.SYS")
    check(text.count("STREAM.SYS") == 5, "the script names STREAM.SYS in five places, not %d" % text.count("STREAM.SYS"))
    check(len(lines) > 100, "the script was read")

    if failures:
        print("FAIL: %d of the checks failed" % len(failures))
        return 1
    print("PASS: release staging and media checks cover STREAM.SYS and the Windows 95 audio pair. Staging and ZIP omit WIN3 with or without WIN3 development outputs.")
    return 0


if __name__ == "__main__":
    if sys.argv[1:] != ["selftest"]:
        raise SystemExit(__doc__)
    sys.exit(selftest())
