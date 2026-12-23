"""Build the architecture-specific KMDF manifests consumed by WKWDFX.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
from pathlib import Path
import struct


ARCHITECTURES = {
    "x86": (0x14C, "WDFLDR.SYS", "kmdf/x86/WDF01000.SYS", "WKWDFH.SYS", "WKWDFB.SYS"),
    "amd64": (0x8664, "wdfldr-wdk/amd64/WDFLDR.SYS", "kmdf/amd64/WDF01000.SYS", "kmdf/amd64/WKWDFH.SYS", "kmdf/amd64/WKWDFB.SYS"),
}
AMD64_STUBS = ("W600SX64/WKS600L.SYS", "W600SX64/WKS600U.SYS")
FILE_LIMIT = 8 * 1024 * 1024
IMAGE_LIMIT = 64 * 1024 * 1024
OWNER_MAGIC = b"WKWFOWN1"


def image_metadata(data, machine):
    """Read shared PE32/PE32+ optional-header fields (Microsoft PE Format)."""
    if not 64 <= len(data) <= FILE_LIMIT or data[:2] != b"MZ":
        raise ValueError("not a bounded PE image")
    pe, = struct.unpack_from("<I", data, 60)
    if pe > len(data) - 24 or data[pe:pe + 4] != b"PE\0\0":
        raise ValueError("bad PE signature")
    actual, = struct.unpack_from("<H", data, pe + 4)
    size, flags = struct.unpack_from("<HH", data, pe + 20)
    opt = pe + 24
    if actual != machine or flags & 0x2002 != 2 or not 70 <= size <= len(data) - opt:
        raise ValueError("not an executable PE for this architecture")
    magic, = struct.unpack_from("<H", data, opt)
    entry, = struct.unpack_from("<I", data, opt + 16)
    image_size, = struct.unpack_from("<I", data, opt + 56)
    subsystem, = struct.unpack_from("<H", data, opt + 68)
    if magic != (0x10B if machine == 0x14C else 0x20B) or subsystem != 1:
        raise ValueError("not a native driver for this architecture")
    if not 0 < entry < image_size <= IMAGE_LIMIT:
        raise ValueError("bad PE entry RVA or image size")
    return entry, image_size


def optional_bytes(path):
    try:
        return path.read_bytes()
    except FileNotFoundError:
        return None


X86_SEQUENCE_MAX = 9999


def package(build, arch, sequence, owner_min=None, owner_max=None):
    machine, loader, library, owner, boot = ARCHITECTURES[arch]
    stem, _, extension = Path(boot).name.partition(".")
    if not 0 < len(stem) <= 8 or len(extension) > 3:
        # ntldr reads only the short names of a FAT volume (record 0101).
        raise ValueError(f"{boot}: a boot-start image needs a short (8.3) file name")
    if not 0 < sequence <= 0xFFFFFFFF:
        raise ValueError("build sequence must be a positive DWORD")
    if arch == "x86" and sequence > X86_SEQUENCE_MAX:
        # The build folder x86-<sequence> keeps an 8.3 name for NT 3.1 on FAT
        # (record 0101); WKWDFX refuses such a manifest on x86 as well.
        raise ValueError(f"x86 build sequence {sequence} is above {X86_SEQUENCE_MAX}: "
                         "its build folder would have no 8.3 name")
    paths = [build / name for name in (loader, library, owner, boot)]
    images = [optional_bytes(path) for path in paths]
    if arch == "amd64" and all(data is None for data in images):
        return None
    for path, image in zip(paths, images):
        if image is None:
            kind = "service" if path in paths[2:] else "framework"
            raise FileNotFoundError(f"{path}: required {arch} KMDF {kind} image is missing")
        try:
            image_metadata(image, machine)
        except ValueError as exc:
            raise ValueError(f"{path}: {exc}") from exc
    data = images[2]
    at = data.find(OWNER_MAGIC)
    if at < 0 or at > len(data) - 20 or data.find(OWNER_MAGIC, at + 1) != -1:
        raise ValueError(f"{owner}: missing or ambiguous owner range")
    owner_machine, low, high = struct.unpack_from("<III", data, at + 8)
    if (owner_machine != machine or not 0 < low <= sequence <= high
            or (owner_min is not None and owner_min != low)
            or (owner_max is not None and owner_max != high)):
        raise ValueError(f"{owner}: range disagrees with the package build metadata")
    members = dict(zip(("WDFLDR.SYS", "WDF01000.SYS", "WKWDFH.SYS", "WKWDFB.SYS"), images))
    if arch == "amd64":
        members.update(package_stubs(build))
    header = struct.pack("<8s4I", b"WKOWN002", machine, sequence, low, high)
    members["OWN.MET"] = header + b"".join(
        struct.pack("<I32s", len(image), hashlib.sha256(image).digest())
        for image in members.values()
    )
    return members


def package_stubs(build):
    members = {}
    for stub in AMD64_STUBS:
        path = build / stub
        image = path.read_bytes()
        try:
            image_metadata(image, ARCHITECTURES["amd64"][0])
            if b"WKS600: load refused module=" not in image:
                raise ValueError("missing adopted-stub marker")
        except ValueError as exc:
            raise ValueError(f"{path}: {exc}") from exc
        members[path.name] = image
    return members


def checked_manifest(build, arch, sequence, owner_min, owner_max):
    path = build / f"kmdf/{arch}/OWN.MET"
    members = package(build, arch, sequence, owner_min, owner_max)
    saved = optional_bytes(path)
    if members is None:
        if saved is not None:
            raise ValueError(f"{path}: stale manifest with no pair")
    elif saved != members["OWN.MET"]:
        raise ValueError(f"{path}: manifest disagrees with the package inputs")
    return members


def add_package_arguments(parser):
    parser.add_argument("--no-amd64", action="store_true", help="permit a build with no amd64 KMDF payload")
    parser.add_argument("--x86-sequence", type=int, default=1)
    parser.add_argument("--amd64-sequence", type=int, default=1)
    parser.add_argument("--owner-min", type=int, default=1, help="expected minimum x86 owner sequence")
    parser.add_argument("--owner-max", type=int, default=2, help="expected maximum x86 owner sequence")
    parser.add_argument("--amd64-owner-min", type=int, default=1)
    parser.add_argument("--amd64-owner-max", type=int, default=2)


def package_settings(args):
    return (
        ("x86", args.x86_sequence, args.owner_min, args.owner_max),
        ("amd64", args.amd64_sequence, args.amd64_owner_min, args.amd64_owner_max),
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=Path("build"))
    add_package_arguments(parser)
    args = parser.parse_args()
    try:
        packages = {
            arch: package(args.build, arch, sequence, low, high)
            for arch, sequence, low, high in package_settings(args)
        }
        if packages["amd64"] is None and not args.no_amd64:
            raise ValueError("amd64 KMDF payload is missing; use --no-amd64 for an x86-only build")
        for arch, members in packages.items():
            folder = args.build / f"kmdf/{arch}"
            path = folder / "OWN.MET"
            digest = folder / "OWN.SHA"
            (folder / "OWNER.FLG").unlink(missing_ok=True)
            if members is None:
                for stale in (path, digest):
                    stale.unlink(missing_ok=True)
            else:
                data = members["OWN.MET"]
                path.write_bytes(data)
                digest.write_text(hashlib.sha256(data).hexdigest().upper(), encoding="ascii")
    except (OSError, ValueError) as exc:
        parser.exit(1, f"package_own_kmdf: {exc}\n")


if __name__ == "__main__":
    main()
