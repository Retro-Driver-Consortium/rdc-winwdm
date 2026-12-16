"""Boot an installed x86 guest with a persistent QEMU overlay and a test floppy that carries the kit into it."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess


def info(path, env):
    result = subprocess.check_output(["qemu-img", "info", "--output=json", str(path)], env=env)
    return json.loads(result)


FLOPPY_CLUSTER_SIZE = 512
# A 1440 KiB FAT12 floppy has 2847 data sectors after the FATs and root directory.
FLOPPY_DATA_CLUSTERS = 2847
SHORT_NAME_CHARS = r"[A-Z0-9!#$%&'()@^_`{}~-]"
SHORT_NAME = re.compile(rf"{SHORT_NAME_CHARS}{{1,8}}(?:\.{SHORT_NAME_CHARS}{{1,3}})?")


def floppy_clusters(folder):
    """Count FAT12 data clusters for a directory copied below the floppy root."""
    entries = 2  # . and ..
    clusters = 0
    for path in folder.iterdir():
        entries += 1
        if not SHORT_NAME.fullmatch(path.name):
            # Reserve long-name entries wherever a plain uppercase 8.3 entry
            # may not be enough. Each long-name entry holds 13 UTF-16 units.
            units = len(path.name.encode("utf-16-le", errors="surrogatepass")) // 2
            entries += (units + 12) // 13
        if path.is_dir():
            clusters += floppy_clusters(path)
        else:
            size = path.stat().st_size
            clusters += (size + FLOPPY_CLUSTER_SIZE - 1) // FLOPPY_CLUSTER_SIZE
    entries_per_cluster = FLOPPY_CLUSTER_SIZE // 32
    return clusters + (entries + entries_per_cluster - 1) // entries_per_cluster


def make_test_media(build, edition, image, parser):
    """A 1.44 MB FAT floppy holding the build's edition folder, made with mtools."""
    folder = build / edition
    if not folder.is_dir():
        parser.error("%s is not built: run make package in src, or name a floppy image with --media" % folder)
    if edition == "NT3":
        clusters = floppy_clusters(folder)
        if clusters > FLOPPY_DATA_CLUSTERS:
            parser.error("%s exceeds the 1.44 MB floppy capacity (%d clusters); use --media" % (folder, clusters))
    if image.exists():
        image.unlink()
    subprocess.check_call(["mformat", "-C", "-i", str(image), "-f", "1440", "-v", "WDMKIT", "::"])
    subprocess.check_call(["mcopy", "-s", "-i", str(image), str(folder), "::"])
    return image


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    memory = {"win3": 16, "win95": 64, "win98": 64, "win98fe": 96, "nt31": 32,
              "nt35": 32, "nt351": 32, "nt4": 64}
    parser.add_argument("system", choices=memory)
    parser.add_argument("installed_disk", type=Path)
    parser.add_argument("overlay", type=Path, help="create once, reuse after reboot")
    project = Path(__file__).resolve().parents[2]
    parser.add_argument("--media", type=Path, help="a floppy image of your own to attach instead of the test floppy")
    editions = {"win3": "WIN3", "win95": "setup/95", "win98": "setup/98-me", "win98fe": "setup/98-me",
                "nt31": "NT3", "nt35": "NT3", "nt351": "NT3", "nt4": "setup/nt4"}
    parser.add_argument("--edition", choices=tuple(dict.fromkeys(editions.values())),
                        help="the edition folder of src/build to put on the test floppy; default: the system's own")
    parser.add_argument("--boot-floppy", type=Path, help="optional raw DOS boot floppy in A:")
    parser.add_argument("--chs", nargs=3, metavar=("CYLS", "HEADS", "SECS"), type=int,
                        help="match the installed IDE drive's BIOS geometry")
    parser.add_argument("--headless", action="store_true", help="run the QEMU monitor in this terminal")
    parser.add_argument("--pci-test", action="store_true", help="attach QEMU's optional port-I/O test device")
    parser.add_argument("--usb", action="store_true", help="enable the PIIX3 UHCI controller for USB hotplug tests")
    parser.add_argument("--usb-audio", metavar="WAV", type=Path,
                        help="attach QEMU USB Audio on port 1 and record this boot to a new WAV file")
    args = parser.parse_args()
    env = os.environ.copy()
    firmware = []
    cloud = Path(env.get("WDM_TOOLS", "/workspace/.wdm-tools")) / "root/usr"
    binary = cloud / "bin/qemu-system-i386"
    installed = shutil.which("qemu-system-i386")
    if binary.is_file() and (not installed or Path(installed).resolve() == binary.resolve()):
        env["PATH"] = str(cloud / "bin") + os.pathsep + env.get("PATH", "")
        libs = str(cloud / "lib/x86_64-linux-gnu")
        env["LD_LIBRARY_PATH"] = os.pathsep.join(filter(None, (libs, env.get("LD_LIBRARY_PATH"))))
        bios = cloud / "share/seabios"
        firmware = ["-L", str(cloud / "share/qemu"), "-L", str(bios), "-bios", str(bios / "bios.bin")]
    base = args.installed_disk.resolve(strict=True)
    if args.media is not None:
        media = args.media.resolve(strict=True)
    else:
        # The kit is shipped as plain files (question 133); this floppy only carries them into the guest.
        edition = args.edition or editions[args.system]
        overlay_path = args.overlay.resolve()
        image = overlay_path.with_name(overlay_path.name + ".kit.img")
        # The test floppy is deleted and made again: never a disk the guest or the launch names.
        taken = [args.installed_disk.resolve(), overlay_path]
        if args.boot_floppy is not None:
            taken.append(args.boot_floppy.resolve())
        if image in taken:
            parser.error("%s is also named as a disk; choose another overlay name or give the floppy with --media" % image)
        media = make_test_media(project / "src" / "build", edition, image, parser)
    overlay = args.overlay.resolve()
    capture = args.usb_audio.resolve() if args.usb_audio is not None else None
    if capture is not None and (capture.exists() or capture == overlay):
        parser.error("choose a new WAV output path distinct from the disk overlay")
    if overlay.exists():
        existing = info(overlay, env)
        backing = existing.get("full-backing-filename")
        if existing["format"] != "qcow2" or not backing or Path(backing).resolve() != base:
            parser.error("the overlay must belong to this installed disk")
    else:
        subprocess.run(["qemu-img", "create", "-q", "-f", "qcow2", "-F",
                        info(base, env)["format"], "-b", str(base), str(overlay)], env=env, check=True)

    def drive(path, fields):
        return ["-drive", "file=" + str(path).replace(",", ",,") + "," + fields]

    ide = "ide-hd,drive=osdisk"
    if args.chs:
        ide += ",cyls=%d,heads=%d,secs=%d" % tuple(args.chs)
    machine = "pc,accel=tcg,acpi=off" + (",usb=on" if args.usb or capture is not None else "")
    cpu = "pentium2" if args.system == "win98fe" else "pentium"
    cmd = ["qemu-system-i386", "-machine", machine, "-cpu", cpu,
           "-m", str(memory[args.system]), "-smp", "1", "-vga", "std", "-nic", "none"]
    cmd += firmware
    if args.pci_test:
        cmd += ["-device", "pci-testdev"]
    if capture is not None:
        cmd += ["-audiodev", "wav,id=usbsound,path=" + str(capture).replace(",", ",,"),
                "-device", "usb-audio,id=speaker,port=1,audiodev=usbsound"]
    if args.headless:
        cmd += ["-display", "none", "-monitor", "stdio", "-serial", "none", "-parallel", "none"]
    cmd += drive(overlay, "format=qcow2,if=none,id=osdisk") + ["-device", ide]
    if args.boot_floppy:
        cmd += drive(args.boot_floppy.resolve(strict=True), "format=raw,if=floppy,index=0,readonly=on")
    cmd += drive(media, "format=raw,if=floppy,index=%d,readonly=on" % bool(args.boot_floppy))
    cmd += ["-boot", "order=" + ("a" if args.boot_floppy else "c")]
    subprocess.run(cmd, env=env, check=True)


if __name__ == "__main__":
    main()
