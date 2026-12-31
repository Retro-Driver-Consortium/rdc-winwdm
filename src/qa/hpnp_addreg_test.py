# The host's replay of the INF settings with their no-clobber markers (design
# record 0188, section 3.3), its choice of a port's name and the name of a USB
# device in the device's own key (record 0216):
# hpnp_addreg_test.c over the functions of hpnp.c,
# then the same with one fault planted at a time. Each altered copy must
# build and fail the check named for it.
# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
REFUSE_PATH = ("    if (8 + WhWcsLen(driver->Service) + 8 + WhWcsLen(id) + (part ? 1 + WhWcsLen(part) : 0) >= 260)\n"
               "        return STATUS_NAME_TOO_LONG;\n")
REFUSE_PART = ("        if (*path && *path != L'\\\\') {     /* never a shorter name's key */\n"
               "            if (current != root) ZwClose(current);\n"
               "            return STATUS_NAME_TOO_LONG;\n        }\n")
PROBE = "    NTSTATUS status = ZwQueryValueKey(key, name, KeyValueBasicInformation, buffer, sizeof(buffer), &got);\n"
ALTERATIONS = (
    # (what is wrong, the text there, the faulty text, the check that must fail)
    ("no marker key passed", "copyTree(source, target, 0, FALSE, keep, kept);", "copyTree(source, target, 0, FALSE, NULL, kept);",
     "marked present value kept"),
    ("any status of the target taken as missing", "!WhAddRegKeep(marker, addRegProbe(to, name, kept))",
     "!NT_SUCCESS(addRegProbe(to, name, kept))", "reading failure keeps value"),
    ("the marker subkey not passed down", "status = copyTree(a, b, depth + 1, level600, marked, kept);",
     "status = copyTree(a, b, depth + 1, level600, NULL, kept);", "marked subkey value kept"),
    ("a missing marked value skipped", "!WhAddRegKeep(marker, addRegProbe(to, name, kept))", "!to", "marked missing value seeded"),
    ("a marker key that cannot be opened taken as none",
     "    if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND) return NULL;\n",
     "    if (!NT_SUCCESS(status)) return NULL;\n", "marker access error copies only missing"),
    ("a marker that cannot be read taken as none", "if (WhAddRegMissing(marker) ||", "if (!NT_SUCCESS(marker) ||",
     "deleted marker handle keeps value"),
    ("a long path cut", REFUSE_PATH, "", "long path refused"),
    ("a long component cut", REFUSE_PART, "", "long component refused"),
    ("the kept values not counted", "    ++kept->Kept;\n", "", "the kept values are counted"),
    ("a failed reading not told", PROBE, PROBE + "    if (!NT_SUCCESS(status)) return status;\n", "reading failure keeps value"),
    ("a large value ends the copying", "            if (status != STATUS_BUFFER_OVERFLOW && status != STATUS_BUFFER_TOO_SMALL) break;\n            status = growCopyBuffer(&buffer, &bytes, got, 0,", "            if (!level600 || (status != STATUS_BUFFER_OVERFLOW && status != STATUS_BUFFER_TOO_SMALL)) break;\n            status = growCopyBuffer(&buffer, &bytes, got, 0,", "a large value is copied"),
    ("a cut value kept", "            if (!addRegCut(keep, to, &name, v)) continue;\n", "            if (1 || !addRegCut(keep, to, &name, v)) continue;\n", "a cut value is made whole"),
    ("any value of a cut one's length replaced", " && WhAddRegCutCopy(v->Type, data, old->Data, cut)", "", "a user's value beside a cut one is kept"),
    ("a cut value replaced where the marker's key cannot be opened", "if (!cut || keep == WH_KEEP_EVERY) return FALSE;", "if (!cut) return FALSE;\n    if (keep == WH_KEEP_EVERY) put(keep = &serialComm, name->Buffer, name->Length / sizeof(WCHAR), REG_DWORD, &cut, 4);", "a cut value stays where its marker cannot be read"),
    ("a cut value replaced where the marker cannot be read", "    if (!NT_SUCCESS(marker) && marker != STATUS_BUFFER_OVERFLOW && marker != STATUS_BUFFER_TOO_SMALL) return FALSE;\n", "    (void)marker;\n", "a cut value stays where its marker cannot be read"),
    ("another type taken for a cut value", "old->Type == v->Type && ", "", "a user's value beside a cut one is kept"),
    ("a value without memory ends the copying", "        if (skipped) continue; ", "        if (skipped) break; ", "what follows a value without memory is copied"),
    ("no port is named", "        if (hardware) namePort(target, n->Number);\n", "        if (0) namePort(target, n->Number);\n", "the first name after the board's ports"),
    ("the ports of this start not looked at", "        portsOfTable(NULL,", "        if (0) portsOfTable(NULL,", "every kind of name in use is passed over"),
    ("the numbers the other serial driver keeps not looked at", "            portsOfTable(host,", "            if (0) portsOfTable(host,", "every kind of name in use is passed over"),
    ("the host's own ports not looked at", "            portsOfDevices(host, taken, buffer);\n", "            if (0) portsOfDevices(host, taken, buffer);\n", "two adapters get two names"),
    ("the links not looked at", "            if (!portLinkFree(name)) continue;\n", "            if (0 && !portLinkFree(name)) continue;\n", "every kind of name in use is passed over"),
    ("a trial link left", "    IoDeleteSymbolicLink(&link);\n    return TRUE;", "    if (0) IoDeleteSymbolicLink(&link);\n    return TRUE;", "the first name after the board's ports"),
    ("a value too long taken for the end", "status == STATUS_BUFFER_TOO_SMALL) continue;    /*", "status == STATUS_BUFFER_TOO_SMALL) break;    /*", "a value that is no port's name counts for nothing"),
    ("the name's end not written", "text, (chars + 1) * sizeof(WCHAR));", "text, chars * sizeof(WCHAR));", "the serial number in the name"),
    ("the look for a key makes one", "WhOpenKey(&key, devices, name, FALSE)", "WhOpenKey(&key, devices, name, TRUE)", "the look makes no key"),
    ("a failed write not told", "    if (!NT_SUCCESS(status)) WhLog(\"host: node %u: SymbolicName", "    if (0) WhLog(\"host: node %u: SymbolicName", "a failed write is told"),
    ("the text left where no name is free", "    ZwDeleteValueKey(hardware, &value);\n", "    if (0) ZwDeleteValueKey(hardware, &value);\n", "no name when none is free"),
)


def between(source, start, end):
    at = source.index(start)
    return source[at:source.index(end, at)]


def extract(source):
    defines = re.findall(r"^#define WH_(?:ADDREG|COPY_BUFFER_MAX)\w* [^\n]*$", source, re.M)
    return ("\n".join(defines) + "\n" + between(source, "static NTSTATUS growCopyBuffer(", "/* Share the buffer across the walk") +
            between(source, "static unsigned short foldInterfaceValueChar(", "/* PCI routing and identifiers belong"))


def main():
    code = extract((SRC / "host/hpnp.c").read_text(encoding="ascii"))
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as folder:
        folder = Path(folder)
        exe = folder / "test"

        def run(text):
            (folder / "hpnp_addreg_under_test.h").write_text(text, encoding="ascii")
            subprocess.run(cc + ["-std=c11", "-fshort-wchar", "-Wall", "-Wextra", "-Werror", "-O2", "-I", str(folder),
                                 '-DHPURE="%s"' % (SRC / "host/hpure.h").as_posix(),
                                 '-DH600PURE="%s"' % (SRC / "host/h600pure.h").as_posix(),
                                 '-DHTREE="%s"' % (SRC / "host/htree.h").as_posix(), str(SRC / "host/htree.c"),
                                 str(SRC / "qa/hpnp_addreg_test.c"), "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)

        result = run(code)
        print(result.stdout, end="")
        if result.returncode:
            return 1
        missed = 0
        for what, old, new, expected in ALTERATIONS:
            assert code.count(old) == 1, (what, code.count(old))
            result = run(code.replace(old, new))
            if result.returncode != 1 or "FAIL %s (line" % expected not in result.stdout:
                missed += 1
                print("NOT CAUGHT: %s: exit %d, wanted '%s'\n%s" % (what, result.returncode, expected, result.stdout))
        print("hpnp_addreg_test: %d of %d altered copies caught" % (len(ALTERATIONS) - missed, len(ALTERATIONS)))
        return missed != 0


if __name__ == "__main__":
    sys.exit(main())
