"""Check the WPA protocol payloads before building Setup.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from pathlib import Path
import struct

SRC = Path(__file__).resolve().parents[1]
PAIRS = {
    "x86": ("wknwpap.inf", "WKNWPAP.SYS", "WKNWPAP.SYS", 0x014C),
    "amd64": ("wknwpa64.inf", "WKNWPAPX64/WKNWPAP.SYS", "WKNWPA64.SYS", 0x8664),
}


def read_inf(path):
    sections = {}
    section = None
    for line in path.read_text(encoding="ascii").splitlines():
        line = line.partition(";")[0].strip().lower()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            section = line[1:-1]
            if section in sections:
                raise ValueError(f"{path}: repeated [{section}]")
            sections[section] = []
        elif section is None:
            raise ValueError(f"{path}: data before first section")
        else:
            sections[section].append("".join(line.split()))
    return sections


def check_pair(arch, inf, image):
    """Check the INF's model, copy, service and removal and the image's machine."""
    _, _, source, machine = PAIRS[arch]
    source = source.lower()
    model = "rdc" if arch == "x86" else "rdc.ntamd64"
    manufacturer = "%rdc%=rdc" if arch == "x86" else "%rdc%=rdc,ntamd64"
    copy = ("wknwpap.sys" if arch == "x86" else "wknwpap.sys," + source)
    copy += ",,,0x2" if arch == "x86" else ",,0x2"
    sections = read_inf(inf)
    models = {section for section in sections if section == "rdc" or section.startswith("rdc.")}
    if models != {model}:
        raise ValueError(f"{inf}: expected [{model}] as its only Models section")
    exact = {
        "manufacturer": [manufacturer],
        model: ["%wknwpap.desc%=wknwpap.ndi,wknwpap"],
        "sourcedisksfiles": [source + "=1"],
        "wknwpap.copyfiles": [copy],
        "wknwpap.removefiles": ["wknwpap.sys"],
        "wknwpap.ndi.services": ["addservice=wknwpap,2,wknwpap.service"],
        "wknwpap.ndi.remove": ["delfiles=wknwpap.removefiles"],
        "wknwpap.ndi.remove.services": ["delservice=wknwpap"],
    }
    required = {
        "version": ['signature="$windowsnt$"', "class=nettrans",
                    "classguid={4d36e975-e325-11ce-bfc1-08002be10318}"],
        "wknwpap.ndi": ["addreg=wknwpap.ndi.reg", "copyfiles=wknwpap.copyfiles", "characteristics=0x1"],
        "wknwpap.ndi.reg": ['hkr,ndi,service,0,"wknwpap"', 'hkr,ndi,coservices,0x00010000,"wknwpap"',
                            r'hkr,ndi\interfaces,lowerrange,0,"ndis5"',
                            r'hkr,ndi\interfaces,upperrange,0,"noupper"'],
        "destinationdirs": ["wknwpap.copyfiles=12", "wknwpap.removefiles=12"],
        "wknwpap.service": ["servicetype=1", "starttype=3", r"servicebinary=%12%\wknwpap.sys"],
    }
    for section, lines in exact.items():
        if sections.get(section) != lines:
            raise ValueError(f"{inf}: unexpected [{section}] for {arch}")
    for section, lines in required.items():
        if not set(lines).issubset(sections.get(section, [])):
            raise ValueError(f"{inf}: missing [{section}] entries")
    with image.open("rb") as file:
        dos = file.read(64)
        if len(dos) != 64 or dos[:2] != b"MZ":
            raise ValueError(f"{image}: missing DOS header")
        offset = struct.unpack_from("<I", dos, 60)[0]
        if offset < len(dos):
            raise ValueError(f"{image}: invalid PE header offset")
        file.seek(offset)
        pe = file.read(24)
    if len(pe) != 24 or pe[:4] != b"PE\0\0":
        raise ValueError(f"{image}: missing PE header")
    actual = struct.unpack_from("<H", pe, 4)[0]
    if actual != machine:
        raise ValueError(f"{image}: PE machine {actual:#06x}, expected {machine:#06x}")


def check_vxd(image):
    if b"WKNWPA_TRACE\0" in image.read_bytes():
        raise ValueError(f"{image}: rebuild with WKNWPA_TRACE off before packaging")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--build", type=Path, default=SRC / "build")
    args = parser.parse_args()
    try:
        check_vxd(args.build / "WKNWPA.VXD")
    except (OSError, ValueError) as error:
        parser.exit(1, f"check_wpa: {error}\n")
    for arch, (inf, image, _, _) in PAIRS.items():
        try:
            check_pair(arch, SRC / "ndis" / inf, args.build / image)
        except (OSError, ValueError) as error:
            parser.exit(1, f"check_wpa: {error}\n")
        print(f"check_wpa: {arch} protocol payload passed")


if __name__ == "__main__":
    main()
