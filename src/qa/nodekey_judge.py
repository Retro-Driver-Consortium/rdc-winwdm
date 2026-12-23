"""Judge the guest reading of the node keys (design record 0188, section 6.4).

    python3 nodekey_judge.py --log DEBUGCON --tree TREE --nodes NODES --seen SEEN --need TEXT [--need TEXT ...]
                             [--gone NUMBER ...]
    python3 nodekey_judge.py selftest

DEBUGCON is the host's log with WKBUS.SYS's lines, TREE the output of HOSTCTL
tree, NODES that of HOSTCTL nodekey /machine, SEEN that of WKLVREG seen, the
last three read one after the other with nothing plugged in between.

WKBUS.SYS writes a pair of numbers of each attachment's own through the two
handles IoOpenDeviceRegistryKey gives it and logs them with the PDO's object
name. HOSTCTL tree ties that name to a node number, HOSTCTL nodekey the number
to a key. For every live node that WKBUS.SYS was attached to, the last pair of
its PDO must be in the key the reply names, the odd number in the key and the
even one in its Device Parameters, and neither in any other key. --need names a
hardware ID (or its start) that must be among the nodes judged, --gone a number
from before an unplug that must now have no key.

Exit 0 when all of it holds, 1 when not.
"""
# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later

import argparse
import re
import sys

SEEN = re.compile(r'wkbus: (filt|func) seen (device|driver) pdo (\S+) object "([^"]*)" id "([^"]*)" '
                  r'open ([0-9a-fA-F]{8}) set ([0-9a-fA-F]{8}) WkBusSeen=(\d+)')
NODE = re.compile(r'^\s*(\d+) (\S+) .*? (\\Device\\[^ ]+|\\[^ ]*)(?: class:| guid:| caps:|\s*$)')
LIVE, NOKEY, GONE, ABSENT = "0", "1", "2", "3"
NONE = "4294967295"


def field(text):
    """A text of a K row as it was."""
    if text == "-":
        return ""
    return re.sub(r"%([0-9A-F]{4})", lambda m: chr(int(m.group(1), 16)), text)


def judge(log, tree, nodes, seen, need, gone=()):
    """The faults found, and the hardware IDs of the nodes judged."""
    faults, pairs, order, owners = [], {}, 0, {}
    for match in SEEN.finditer(log):
        role, which, pdo, name, hardware, opened, stored, number = match.groups()
        number = int(number)
        if int(opened, 16) or int(stored, 16):
            faults.append("%s: %s key open %s set %s" % (hardware, which, opened, stored))
            continue
        if not name:
            faults.append("%s: the PDO has no object name" % hardware)
            continue
        if number % 2 != (which == "driver"):
            faults.append("%s: number %d in the %s key" % (hardware, number, which))
        # A restarted function driver writes its pair again; no other PDO
        # and no later attachment may.
        owner = (role, pdo, name, hardware)
        if owners.setdefault(number, owner) != owner:
            faults.append("number %d written by two attachments" % number)
        pairs.setdefault(name.lower(), {})[which] = (number, hardware)
        order += 1
    if not order:
        faults.append("no WkBusSeen line in the log")

    names, live, listed = {}, set(), set()
    for line in tree.splitlines():
        match = re.match(r"\s*(\d+) \S", line)
        if match:
            listed.add(match.group(1))
        match = NODE.match(line)
        if match:
            names[match.group(1)] = match.group(3).lower()
            if not match.group(2).startswith(("surprise", "removed")):
                live.add(match.group(1))

    keys, ended = {}, False
    for line in seen.splitlines():
        cells = line.split("\t")
        if cells[0] == "S" and len(cells) == 4:
            keys[cells[1].lower()] = cells[2:4]
            if "?" in cells[2:4]:
                faults.append("Devices\\%s: a number could not be read" % cells[1])
        elif cells[0] == "S-END":
            ended = int(cells[1]) == len(keys)
    if not ended:
        faults.append("the reading of the registry is not whole")

    rows, walk, judged = {}, [], []
    for line in nodes.splitlines():
        cells = line.split("\t")
        if cells[0] != "K":
            continue
        if len(cells) != 12:
            faults.append("not a K row: %s" % line)
            continue
        rows[cells[1]] = cells
        walk.append(cells)
    # The walk whole: each row names the next one, in rising order, to none.
    for here, after in zip(walk, walk[1:] + [None]):
        if here[2] != (after[1] if after else NONE) or (after and int(after[1]) <= int(here[1])):
            faults.append("the walk of the nodes is not whole after node %s" % here[1])
    for number in sorted(listed - set(rows), key=int):
        faults.append("node %s: in the tree, no row in the walk" % number)
    if not walk or not listed:
        faults.append("the walk of the nodes is not whole: no row, or no tree")
    # Every node there that WKBUS.SYS wrote for answers with its key.
    for number in sorted(live, key=int):
        if names[number] in pairs and (number not in rows or rows[number][4] != LIVE):
            faults.append("node %s: in the tree with a pair in the log, no live reply" % number)
    for number, cells in sorted(rows.items(), key=lambda item: int(item[0])):
        result, path = cells[4], field(cells[8])
        if (result == LIVE) != bool(path):
            faults.append("node %s: result %s with key '%s'" % (number, result, path))
        if result != LIVE:
            continue
        if number not in names:
            faults.append("node %s: not in the tree with a PDO name" % number)
            continue
        pair = pairs.get(names[number])
        if not pair:
            continue                        # WKBUS.SYS is not in its stack
        if set(pair) != {"driver", "device"} or pair["driver"][0] != pair["device"][0] + 1:
            faults.append("node %s: no whole pair in the log" % number)
            continue
        judged.append(pair["driver"][1])
        want = [str(pair["driver"][0]), str(pair["device"][0])]
        have = keys.get(path.lower())
        if have != want:
            faults.append("node %s: Devices\\%s holds %s, its own pair is %s" % (number, path, have, want))
        for other, held in sorted(keys.items()):
            if other != path.lower() and set(held) & set(want):
                faults.append("node %s: its number is in Devices\\%s too" % (number, other))
            elif other == path.lower() and held[0] == held[1]:
                faults.append("node %s: one number in both of its keys" % number)
    for start in need:
        if not any(hardware.lower().startswith(start.lower()) for hardware in judged):
            faults.append("no node of %s was judged" % start)
    for number in gone:
        cells = rows.get(str(number))
        if cells and cells[4] not in (GONE, ABSENT):
            faults.append("node %s: still answers result %s" % (number, cells[4]))
    return faults, judged


def sample():
    """The evidence of a controller, a stick and a serial adapter that hold:
    the stick was plugged in again, on the same key, as node 5."""
    ehci, stick, serial = "PCI\\VEN_8086&DEV_24CD", "USB\\VID_46F4&PID_0001", "USB\\VID_0403&PID_6001"
    parts = ((ehci, "\\Device\\WdmPci0", "80a0", 1000), (stick, "\\Device\\RDCU1", "80b0", 1002),
             (serial, "\\Device\\RDCU2", "80c0", 1004), (stick, "\\Device\\RDCU3", "80d0", 1006))
    log = ""
    for hardware, name, pdo, number in parts:
        for which, n in (("device", number), ("driver", number + 1)):
            log += 'x: wkbus: filt seen %s pdo %s object "%s" id "%s" open 00000000 set 00000000 WkBusSeen=%d\n' % (
                which, pdo, name, hardware, n)
    tree = ("0 started rdcuehci upper:wkfilt %s [0] \\Device\\WdmPci0 class:USB guid:x caps:00000000\r\n"
            "  1 started rdcuehci USB\\ROOT_HUB [0] \\Device\\RDCU0 class:USB guid:x caps:00000000\r\n"
            "    4 started rdcuser upper:wkfilt %s [7] \\Device\\RDCU2 class:Ports guid:x caps:00000000\r\n"
            "    5 started rdcumsc upper:wkfilt %s [A 1] \\Device\\RDCU3 caps:00000000\r\n") % (ehci, serial, stick)
    rows = (("0", "1", NONE, "Pci.0.5.0", ehci, "0"), ("1", "4", "0", "USB#ROOT_HUB#0", "USB\\ROOT_HUB", "0"),
            ("4", "5", "1", "USB#VID_0403&PID_6001#7", serial, "7"), ("5", NONE, "1", "USB#VID_46F4&PID_0001#A%00201", stick, "A%00201"))
    nodes = "".join("K\t%s\t%s\t%s\t0\t2\t1\t1\t%s\t%s\t%s\tsvc\n" % row for row in rows)
    seen = ("S\tPci.0.5.0\t1001\t1000\nS\tUSB#ROOT_HUB#0\t-\t-\nS\tUSB#VID_0403&PID_6001#7\t1005\t1004\n"
            "S\tUSB#VID_46F4&PID_0001#A 1\t1007\t1006\nS-END\t4\n")
    return dict(log=log, tree=tree, nodes=nodes, seen=seen, need=[ehci, stick, serial], gone=[2])


def selftest():
    good = sample()
    faults, judged = judge(**good)
    assert not faults and len(judged) == 3, faults

    def swapped(text, a, b):
        assert text.count(a) and text.count(b), (a, b)
        return text.replace(a, "\0").replace(b, a).replace("\0", b)

    def changed(name, old, new):
        assert good[name].count(old), old
        return {name: good[name].replace(old, new)}

    stick = "USB#VID_46F4&PID_0001#A%00201"
    cases = (
        ("two nodes' keys swapped in the reply", {"nodes": swapped(good["nodes"], "\tPci.0.5.0\t", "\t%s\t" % stick)}, "its own pair is"),
        ("one node's reply naming another's key", changed("nodes", "\tPci.0.5.0\t", "\t%s\t" % stick), "its own pair is"),
        ("the driver and the hardware key swapped", changed("seen", "1001\t1000", "1000\t1001"), "its own pair is"),
        ("the pair of the attachment before the replug", changed("seen", "1007\t1006", "1003\t1002"), "its own pair is"),
        ("a pair left in another key too", changed("seen", "USB#ROOT_HUB#0\t-\t-", "USB#ROOT_HUB#0\t1001\t-"), "in Devices\\usb#root_hub#0 too"),
        ("one pair for every node of a load", {"log": re.sub(r"WkBusSeen=\d*([02468])\b", "WkBusSeen=1000",
                                                              re.sub(r"WkBusSeen=\d*[13579]\b", "WkBusSeen=1001", good["log"])),
                                               "seen": re.sub(r"100[2468]\b", "1000", re.sub(r"100[357]\b", "1001", good["seen"]))},
         "written by two attachments"),
        ("an old number that answers with a key", {"gone": [4]}, "still answers"),
        ("a gone node with a key", changed("nodes", "K\t5\t%s\t1\t0" % NONE, "K\t5\t%s\t1\t2" % NONE), "result 2 with key"),
        ("a node that was not judged", changed("log", "RDCU2", "RDCU9"), "no node of USB\\VID_0403"),
        ("a key that could not be opened", changed("log", "open 00000000", "open c0000010"), "open c0000010"),
        ("an attached node missing from the reply", {"tree": good["tree"] + '6 started rdcuehci upper:wkfilt PCI\\VEN_1 [0] \\Device\\WdmPci6\r\n',
                                                     "log": good["log"] + good["log"].splitlines()[0].replace("WdmPci0", "WdmPci6").replace("=1000", "=1008") + "\n"},
         "node 6: in the tree with a pair"),
        ("an attached node without a key yet", changed("nodes", "K\t4\t5\t1\t0\t2\t1\t1\tUSB#VID_0403&PID_6001#7", "K\t4\t5\t1\t1\t2\t1\t1\t-"), "no live reply"),
        ("a walk cut short", {"nodes": "".join(good["nodes"].splitlines(True)[:-1])}, "not whole after node 4"),
        ("a removed node still in the tree and left out of the walk",
         {"tree": "2 removed - USB\\VID_1 [0] \\Device\\RDCU1 caps:00000000\r\n" + good["tree"]}, "node 2: in the tree, no row"),
        ("a number that could not be read", changed("seen", "USB#ROOT_HUB#0\t-\t-", "USB#ROOT_HUB#0\t?\t-"), "could not be read"),
        ("a registry reading cut short", changed("seen", "S-END\t4\n", ""), "not whole"),
    )
    for what, change, expected in cases:
        faults, _ = judge(**dict(good, **change))
        assert any(expected in fault for fault in faults), (what, faults)
    print("nodekey_judge: the sample holds, %d of %d faulty readings refused" % (len(cases), len(cases)))
    return 0


def main(argv):
    if argv == ["selftest"] or not argv:
        return selftest()
    parser = argparse.ArgumentParser()
    for name in ("log", "tree", "nodes", "seen"):
        parser.add_argument("--" + name, required=True)
    parser.add_argument("--need", action="append", required=True)
    parser.add_argument("--gone", action="append", type=int, default=[])
    args = parser.parse_args(argv)

    def read(path):
        with open(path, "rb") as f:
            return f.read().decode("latin-1").replace("\r\n", "\n")
    faults, judged = judge(read(args.log), read(args.tree), read(args.nodes), read(args.seen), args.need, args.gone)
    for fault in faults:
        print("FAIL: " + fault)
    print("%s: %d node(s) judged: %s" % ("FAIL" if faults else "PASS", len(judged), ", ".join(judged)))
    return bool(faults)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
