# The key of a hosted bus driver's child (design record 0216, section 2):
# hbus_childkey_test.c over the functions of hbus.c and htree.c, then the
# same with one fault planted at a time. Each altered copy must build and
# fail the check named for it.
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
NAMES = ("deviceThere", "keyHolder", "placeKey", "ownKey", "childKey")
BUS, TREE = "hbus_childkey_under_test.h", "htree_under_test.c"
ALTERATIONS = (
    # (what is wrong, the file, the text there, the faulty text, the check that must fail)
    ("no look for another holder", BUS, "&& n->Parent) ownKey(n, key, capacity);", "&& 0) ownKey(n, key, capacity);", "the second has a key of its own"),
    ("a node that waits holds its key", BUS, "n->Wait == WH_WAIT_SUBTREE || ", "", "a node that waits for its handles holds no key"),
    ("a node that is gone holds its key", BUS, "(n->State == WH_NODE_SURPRISE && n->Wait != WH_WAIT_BELOW)", "0", "a node that is gone holds no key"),
    ("an ejected node taken for gone", BUS, " && n->Wait != WH_WAIT_BELOW", "", "an ejected adapter in its socket keeps its key"),
    ("an unplugged node that was ejected taken as there", BUS, " ||\n            (!n->Reported && !n->HostPdo)", "",
     "an ejected adapter that is unplugged holds no key"),
    ("the hub not looked at", BUS, "for (; n; n = n->Parent)", "for (; n; n = NULL)", "an ejected adapter whose hub is unplugged holds no key"),
    ("the key of an earlier meeting not looked for", BUS, "    if (WhDeviceKeyExists(key) && !keyHolder(n, key)) return;\n", "",
     "each keeps its key in the other order"),
    ("an earlier key given though it is taken", BUS, "WhDeviceKeyExists(key) && !keyHolder(n, key)", "WhDeviceKeyExists(key)", "children with no place told"),
    ("no place on the parent", BUS, "if (n->Caps.Address != (ULONG)-1)", "if (0)", "a copy takes no other socket's key"),
    ("a key that is taken given again", BUS, "for (number = 2; number < 1000 && keyHolder(n, key); ++number)", "for (number = 2; 0; ++number)", "children with no place told"),
    ("the place cut off a long key", BUS, "chars > capacity - 32", "chars > capacity", "children with no place told"),
    ("the plain key not put back", BUS, "    WhWcsCopy(key, plain, capacity);\n    holder", "    holder", "keys of before stay"),
    ("the serial number cut off", TREE, "instance = key + i + 1;", "instance = key + i + 2;", "a port's key has its adapter's serial number"),
    ("a longer name before the serial number", TREE, '"\\\\??\\\\USB#Vid_"', '"\\\\??\\\\USB\\\\#Vid_"', "a port's key has its adapter's serial number"),
    ("no end of the serial number", TREE, 'tail[] = "#{', 'tail[] = "&{', "a port's key has its adapter's serial number"),
)


def main():
    source = (SRC / "host/hbus.c").read_text(encoding="ascii")
    files = {
        BUS: "\n\n".join(re.search(r"^[^\n]*\b" + name + r"\([^;{}]*?\)\n\{.*?^\}", source, re.M | re.S)[0] for name in NAMES) + "\n",
        TREE: (SRC / "host/htree.c").read_text(encoding="ascii"),
    }
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as folder:
        folder = Path(folder)
        exe = folder / "test"

        def run(altered):
            for name, text in altered.items():
                (folder / name).write_text(text, encoding="ascii")
            subprocess.run(cc + ["-std=c11", "-fshort-wchar", "-Wall", "-Wextra", "-Werror", "-O2", "-I", str(folder),
                                 "-I", str(SRC / "host"), '-DHTREE="%s"' % (SRC / "host/htree.h").as_posix(),
                                 str(SRC / "qa/hbus_childkey_test.c"), str(folder / TREE), "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)

        result = run(files)
        print(result.stdout, end="")
        if result.returncode:
            return 1
        missed = 0
        for what, name, old, new, expected in ALTERATIONS:
            assert files[name].count(old) == 1, (what, files[name].count(old))
            result = run(dict(files, **{name: files[name].replace(old, new)}))
            if result.returncode != 1 or "FAIL %s (line" % expected not in result.stdout:
                missed += 1
                print("NOT CAUGHT: %s: exit %d, wanted '%s'\n%s" % (what, result.returncode, expected, result.stdout))
        print("hbus_childkey_test: %d of %d altered copies caught" % (len(ALTERATIONS) - missed, len(ALTERATIONS)))
        return missed != 0


if __name__ == "__main__":
    sys.exit(main())
