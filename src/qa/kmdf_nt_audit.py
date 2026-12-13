# KMDF import audit: the ntoskrnl.exe and hal.dll names a framework's files import,
# against the export tables of the NT systems the driver host runs on and the
# names the host's own tables supply (design record 0086, section 5.1).
#
#   kmdf_nt_audit.py audit --exports DIR --host-src DIR FILE.sys...
#       DIR holds one folder per system (nt31, nt35, nt351, nt40), each with
#       x/NTOSKRNL.EXE and x/HAL.DLL as the installation media give them (Microsoft
#       files, supplied by the tester, never tracked). Writes CSV to stdout:
#       file,module,name,nt31,nt35,nt351,nt40,host
#   kmdf_nt_audit.py selftest
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import csv
import re
import struct
import sys
from pathlib import Path

SYSTEMS = ("nt31", "nt35", "nt351", "nt40")


class Pe:
    def __init__(self, data):
        self.d = data
        pe = struct.unpack_from("<I", data, 0x3C)[0]
        if data[:2] != b"MZ" or data[pe:pe + 4] != b"PE\0\0":
            raise ValueError("not a PE file")
        machine = struct.unpack_from("<H", data, pe + 4)[0]
        if machine != 0x14C or struct.unpack_from("<H", data, pe + 24)[0] != 0x10B:
            raise ValueError("not an x86 PE32 image (machine %#x)" % machine)
        nsec = struct.unpack_from("<H", data, pe + 6)[0]
        osz = struct.unpack_from("<H", data, pe + 20)[0]
        self.opt = pe + 24
        self.secs = []
        for i in range(nsec):
            a = self.opt + osz + i * 40
            vs, va, rs, rp = struct.unpack_from("<IIII", data, a + 8)
            self.secs.append((va, max(vs, rs), rp))

    def off(self, rva):
        for va, size, raw in self.secs:
            if va <= rva < va + size:
                return raw + rva - va
        raise ValueError("unmapped RVA %#x" % rva)

    def cstr(self, rva):
        o = self.off(rva)
        return self.d[o:self.d.index(b"\0", o)].decode("latin1")

    def exports(self):
        rva, _ = struct.unpack_from("<II", self.d, self.opt + 96)
        if not rva:
            return set()
        e = self.off(rva)
        count = struct.unpack_from("<I", self.d, e + 24)[0]
        names = self.off(struct.unpack_from("<I", self.d, e + 32)[0])
        return {self.cstr(struct.unpack_from("<I", self.d, names + 4 * i)[0]) for i in range(count)}

    def imports(self):
        rva = struct.unpack_from("<I", self.d, self.opt + 104)[0]
        out = []
        if not rva:
            return out
        o = self.off(rva)
        while True:
            lookup, _, _, name, first = struct.unpack_from("<IIIII", self.d, o)
            if not name:
                break
            dll = self.cstr(name).lower()
            t = self.off(lookup or first)
            while True:
                v = struct.unpack_from("<I", self.d, t)[0]
                if not v:
                    break
                out.append((dll, "#%d" % (v & 0xFFFF) if v & 0x80000000 else self.cstr(v + 2)))
                t += 4
            o += 20
        return out


def host_names(src):
    """Names written as table rows ( E("Name", ... or { "Name", ... ) in the host's sources."""
    names = set()
    for path in Path(src).glob("*.c"):
        text = path.read_text(errors="replace")
        names.update(re.findall(r'(?:\bE\(|\{\s*)"([A-Za-z_][A-Za-z0-9_]*)"\s*,', text))
    return names


def classify(imports, catalogs, host):
    """Rows (module, name, [state per system], host): state 'system' or 'absent'."""
    rows = []
    seen = set()
    for dll, name in imports:
        module = re.sub(r"\.(exe|dll|sys)$", "", dll)
        if module not in ("ntoskrnl", "hal") or (module, name) in seen:
            continue
        seen.add((module, name))
        states = ["system" if name in catalogs[s][module] else "absent" for s in SYSTEMS]
        rows.append((module, name, states, name in host))
    return rows


def audit(argv):
    exports = host = None
    files = []
    it = iter(argv)
    for a in it:
        if a == "--exports":
            exports = Path(next(it))
        elif a == "--host-src":
            host = Path(next(it))
        else:
            files.append(Path(a))
    if not exports or not host or not files:
        print(__doc__)
        return 2
    catalogs = {s: {"ntoskrnl": Pe((exports / s / "x" / "NTOSKRNL.EXE").read_bytes()).exports(),
                    "hal": Pe((exports / s / "x" / "HAL.DLL").read_bytes()).exports()} for s in SYSTEMS}
    names = host_names(host)
    w = csv.writer(sys.stdout, lineterminator="\n")
    w.writerow(["file", "module", "name"] + list(SYSTEMS) + ["host"])
    for f in files:
        for module, name, states, h in classify(Pe(f.read_bytes()).imports(), catalogs, names):
            w.writerow([f.name, module, name] + states + ["yes" if h else "no"])
    return 0


def selftest():
    cat = {s: {"ntoskrnl": {"A"} if s != "nt31" else set(), "hal": set()} for s in SYSTEMS}
    rows = classify([("ntoskrnl.exe", "A"), ("ntoskrnl.exe", "A"), ("hal.dll", "B"), ("usbd.sys", "C")], cat, {"B"})
    assert rows == [("ntoskrnl", "A", ["absent", "system", "system", "system"], False),
                    ("hal", "B", ["absent"] * 4, True)], rows
    import tempfile
    with tempfile.TemporaryDirectory() as t:
        Path(t, "x.c").write_text('E("One", f), { "Two", g }, printf("Three", x); {"Four" , 1}')
        assert host_names(t) == {"One", "Two", "Four"}, host_names(t)
    zeros = bytes(100)
    for bad in (b"", b"MZ" + zeros, b"MZ" + bytes(58) + bytes([0x40, 0, 0, 0]) + b"PE" + bytes([0, 0, 0x64, 0x86]) + bytes(40)):
        try:
            Pe(bad)
        except (ValueError, struct.error):
            pass
        else:
            raise AssertionError("a malformed or non-x86 image was accepted")
    print("kmdf_nt_audit selftest passed")
    return 0


if __name__ == "__main__":
    if len(sys.argv) >= 2 and sys.argv[1] == "selftest":
        sys.exit(selftest())
    if len(sys.argv) >= 2 and sys.argv[1] == "audit":
        sys.exit(audit(sys.argv[2:]))
    print(__doc__)
    sys.exit(2)
