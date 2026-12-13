"""Build a native PE-loader companion for a routed 98 SE/Me miniport.

Usage: python -B src/installer/wkn51probe.py [--ndis6 | --me] DRIVER.SYS OUTPUT_DIRECTORY

The companion carries the original driver as inert file bytes. VXDLDR
binds the IAT cells that the companion exports for the routed stub.
With --me the NDIS 5 companion retains the Me-only native NDIS providers.

With --ndis6 the companion is for WKN6R.SYS (design record 0119, section 4.3):
the NDIS 6 layer's names, the route's local kernel forms and the cng.sys
names served by record 0116's binder table are left out. An ndis.sys import
is kept only on the layer's native-forward list, and any other ndis.sys
import refuses the image.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import re
import runpy
import struct
import sys

from mkdetect import image, FILE_ALIGNMENT, SECTION_ALIGNMENT

ROOT = Path(__file__).resolve().parents[2]
MAX_CARRIED_SIZE = 16 * 1024 * 1024
# WKN51R uses these cells even when the carried miniport imports none.
# The NTKERN catalogs for both 98 SE and Me export all three.
NDIS5_SHARED_PROVIDERS = {
    ("ntoskrnl.exe", "MmAllocateContiguousMemory"),
    ("ntoskrnl.exe", "MmFreeContiguousMemory"),
    ("ntoskrnl.exe", "MmGetPhysicalAddress"),
}


def check_carried_size(size):
    if size > MAX_CARRIED_SIZE:
        raise ValueError("carried driver image exceeds 16 MiB")


def required_imports(data, source=None, *, me=False):
    parser = runpy.run_path(str(ROOT / "scripts/check-imports.py"))
    pe = parser["Image"](data)
    if source is None:
        source = (ROOT / "src/ndis/wkn51.c").read_text(encoding="ascii")
    # Keep required native imports and, for Me, its optional native cells.
    # Names tagged se are native on 98 SE and served by the stub on Me
    # (the FDDI filter library, record 0044, section 3.3.4).
    overrides = re.findall(r'(?:/\*\s*(native|me|se)\s*\*/\s*)?\bE\("([^"]+)"', source)
    local = {name for provider, name in overrides
             if provider != "native" and not (provider == "me" and me) and not (provider == "se" and not me)}
    # The kernel names the stub answers itself (Wk51Kernel): never bound
    # through the companion, whose load would fail where the system lacks one.
    kernel = set(re.findall(r'\b[KR]\("([^"]+)"', source))
    hal = set(re.findall(r'\bH\("([^"]+)"', source))
    if next(iter(pe.descriptors(13, 32)), None) is not None:
        raise ValueError("routed miniports cannot use delay imports")
    rows = set()
    for descriptor in pe.descriptors(1, 20):
        lookup, _, _, module_rva, iat = struct.unpack_from("<5I", data, descriptor)
        module = pe.string(module_rva).lower()
        names = set()
        pe.thunks(lookup or iat, names)
        if module == "ndis.sys" and any(name.startswith("#") for name in names):
            raise ValueError("routed miniports must import NDIS functions by name")
        rows.update((module, name) for name in names)

    # Match Wk51MdlClassify's positive NT allocation/free signature.
    # Conditional NDIS wrappers use the route's own resolved providers.
    # Keep the original mapping providers, including SpecifyCache from
    # an already installed WDM supplement.
    if ({("ndis.sys", "NdisAllocateBuffer"), ("ntoskrnl.exe", "IoFreeMdl")} <= rows
            and ("ndis.sys", "NdisFreeBuffer") not in rows):
        local.update(re.findall(r'\bM\("([^"]+)"', source))
    return {(module, name) for module, name in rows
            if not (module == "ndis.sys" and name in local
                    or module == "ntoskrnl.exe" and name in kernel
                    or module == "hal.dll" and name in hal)}


def ndis6_names(sys_source=None, loader_source=None):
    """The layer's exports, its native-forward list and the local forms."""
    if sys_source is None:
        sys_source = (ROOT / "src/ndis/wkn6sys.c").read_text(encoding="ascii")
    if loader_source is None:
        loader_source = (ROOT / "src/ndis/wkn6load9x.c").read_text(encoding="ascii")
    table = sys_source[sys_source.index("const WKPB_ENTRY WkN6Exports[]"):]
    table = table[:table.index("};")]
    layer = set(re.findall(r"\b(?:INIT_)?CORE\((\w+)\)", table)) | set(re.findall(r'\{ "(\w+)",', table))
    forward = sys_source[sys_source.index("sysNativeNames[] = {"):]
    forward = forward[:forward.index("};")]
    # A companion binds against NDIS.VXD, so it cannot import NT-only helpers.
    forward = re.sub(r"#ifndef WKN6_ROUTE_9X\b.*?#endif", "", forward, flags=re.S)
    forward = set(re.findall(r'"(\w+)"', forward))
    local = loader_source[loader_source.index("WkN6RLocal[] = {"):]
    local = set(re.findall(r'\{ "(\w+)",', local[:local.index("};")]))
    if not layer or not forward or not local:
        raise ValueError("NDIS 6 name tables not found")
    return layer, forward - layer, local


def ndis6_hal_local(loader_source=None):
    """The route's local forms of hal.dll names (WkN6RLocalHal)."""
    if loader_source is None:
        loader_source = (ROOT / "src/ndis/wkn6load9x.c").read_text(encoding="ascii")
    local = loader_source[loader_source.index("WkN6RLocalHal[] = {"):]
    local = set(re.findall(r'\{ "(\w+)",', local[:local.index("};")]))
    if not local:
        raise ValueError("NDIS 6 hal.dll local forms not found")
    return local


def cng_names():
    source = (ROOT / "src/kernel/wkcngtab.c").read_text(encoding="ascii")
    table = source.split("WkCngExports[] = {", 1)[1].split("};", 1)[0]
    return set(re.findall(r'\{ "(\w+)",', table))


def required_imports_ndis6(data, names=None):
    layer, forward, local = names or ndis6_names()
    cng = cng_names()
    hal = ndis6_hal_local()
    parser = runpy.run_path(str(ROOT / "scripts/check-imports.py"))
    pe = parser["Image"](data)
    if next(iter(pe.descriptors(13, 32)), None) is not None:
        raise ValueError("routed miniports cannot use delay imports")
    result, ndis = set(), set()
    for descriptor in pe.descriptors(1, 20):
        lookup, _, _, module_rva, iat = struct.unpack_from("<5I", data, descriptor)
        module = pe.string(module_rva).lower()
        found = set()
        pe.thunks(lookup or iat, found)
        if module == "ndis.sys":
            if any(name.startswith("#") for name in found):
                raise ValueError("routed miniports must import NDIS functions by name")
            ndis |= found
            other = sorted(found - layer - forward)
            if other:
                raise ValueError("ndis.sys imports outside the NDIS 6 layer: " + ", ".join(other))
            result.update((module, name) for name in found & forward)
        elif module == "ntoskrnl.exe":
            result.update((module, name) for name in found - local)
        elif module == "cng.sys":
            result.update((module, name) for name in found - cng)
        elif module == "hal.dll":
            result.update((module, name) for name in found - hal)
        else:
            result.update((module, name) for name in found)
    if "NdisMRegisterMiniportDriver" not in ndis:
        raise ValueError("not an NDIS 6 miniport: no NdisMRegisterMiniportDriver import")
    if ndis & {"NdisDprAcquireReadWriteLock", "NdisDprReleaseReadWriteLock"}:
        result.update(("ndis.sys", name) for name in
                      ("NdisAcquireReadWriteLock", "NdisReleaseReadWriteLock"))
    return result


def companion(imports, filename, driver_bytes=b"", *, peldr=False):
    check_carried_size(len(driver_bytes))
    rows = sorted(imports)
    export_count = len(rows) + (2 if driver_bytes else 0)
    if export_count > 65535:
        raise ValueError("too many native imports")
    code = bytearray(len(rows) * 20 + 20)
    pe_rva = SECTION_ALIGNMENT

    def reserve(size):
        code.extend(bytes((-len(code)) % 4))
        offset = len(code)
        code.extend(bytes(size))
        return offset

    def string(value, hint=False):
        offset = len(code)
        if hint:
            code.extend(bytes((-offset) % 2))
            offset = len(code)
            code.extend(b"\0\0")
        code.extend(value.encode("ascii") + b"\0")
        return pe_rva + offset

    addresses = []
    for index, (module, name) in enumerate(rows):
        key = module + "!" + name
        if len(module) > 248 or len(key) > 255 or "!" in module:
            raise ValueError("native import name exceeds the resolver bounds")
        module_rva = string(module)
        value = 0x80000000 | int(name[1:]) if name.startswith("#") else string(name, hint=True)
        lookup = reserve(8)
        iat = reserve(8)
        struct.pack_into("<I", code, lookup, value)
        struct.pack_into("<I", code, iat, value)
        struct.pack_into("<5I", code, index * 20, pe_rva + lookup, 0, 0, module_rva, pe_rva + iat)
        addresses.append((key, pe_rva + iat))

    if driver_bytes:
        # Put the raw bytes before the export directory so their exported
        # addresses cannot be interpreted as forwarders.
        start = reserve(len(driver_bytes) + 1)
        code[start:start + len(driver_bytes)] = driver_bytes
        addresses.extend((("WkN51ImageStart", pe_rva + start),
                          ("WkN51ImageEnd", pe_rva + start + len(driver_bytes))))
    exports = reserve(40)
    functions = reserve(export_count * 4)
    names = reserve(export_count * 4)
    ordinals = reserve(export_count * 2)
    for index, (name, address) in enumerate(sorted(addresses)):
        name_rva = string(name)
        struct.pack_into("<I", code, functions + index * 4, address)
        struct.pack_into("<I", code, names + index * 4, name_rva)
        struct.pack_into("<H", code, ordinals + index * 2, index)
    struct.pack_into("<IIHH7I", code, exports, 0, 0, 0, 0, string(filename), 1,
                     export_count, export_count, pe_rva + functions, pe_rva + names, pe_rva + ordinals)

    # Use the PE headers of a loader detector. The data-only probe never runs.
    alignment = SECTION_ALIGNMENT if peldr else FILE_ALIGNMENT
    header = bytearray(image("ndis.sys", "NdisMRegisterDevice", file_alignment=alignment)[:alignment])
    opt = 0x40 + 24
    virtual = len(code)
    code.extend(bytes((-virtual) % alignment))
    struct.pack_into("<I", header, opt + 8, len(code))
    struct.pack_into("<I", header, opt + 0x38, pe_rva + virtual + (-virtual) % SECTION_ALIGNMENT)
    struct.pack_into("<II", header, opt + 0x60, pe_rva + exports, virtual - exports)
    struct.pack_into("<II", header, opt + 0x68, pe_rva, (len(rows) + 1) * 20)
    struct.pack_into("<III", header, opt + 0xE0 + 8, virtual, pe_rva, len(code))
    return header + code


def write(driver, directory, ndis6=False, *, me=False):
    if ndis6 and me:
        raise ValueError("--ndis6 and --me are mutually exclusive")
    name = driver.name + ".W51.SYS"
    if not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_. -]*\.SYS", driver.name, re.IGNORECASE):
        raise ValueError("use an ASCII .SYS filename")
    result = directory / name
    check_carried_size(driver.stat().st_size)
    driver_bytes = driver.read_bytes()
    if ndis6:
        imports = required_imports_ndis6(driver_bytes)
    else:
        imports = required_imports(driver_bytes, me=me) | NDIS5_SHARED_PROVIDERS
    data = companion(imports, name, driver_bytes)
    with result.open("xb") as output:
        output.write(data)
    return result


if __name__ == "__main__":
    arguments = sys.argv[1:]
    ndis6 = arguments[:1] == ["--ndis6"]
    me = arguments[:1] == ["--me"]
    if ndis6 or me:
        arguments = arguments[1:]
    if len(arguments) != 2 or arguments[0].startswith("--"):
        raise SystemExit(__doc__)
    try:
        print(write(*map(Path, arguments), ndis6=ndis6, me=me))
    except ValueError as error:
        raise SystemExit(str(error))
