"""Host checks for the boot aliases and opt-in PortCls override.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import os
import re
import struct
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

SRC = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SRC / "installer"))
from build_msvc import Build, wkw120_alias_pairs
from mkw120sys import (BOOT_EXCLUDED, NATIVE, SYSTEMS, binding_sets, exports,
                       image_exports, image_layout, read_common, read_native, xp98_rows)
import wkw120list
from wkw120list import W120_HELD, names


class Capture:
    def weak_alias_object(self, name, aliases):
        return name, aliases


class BootAliases(unittest.TestCase):
    def test_build_aliases_target_the_boot_set(self):
        name, pairs = Build.wkw120boot_aliases(Capture())
        self.assertEqual(name, "W120/wkw120commonaliases")
        self.assertEqual(len(pairs), len(dict(pairs)))
        boot = {pair[1] for pair in read_common(SRC / "kernel" / "wkw120.common")
                if pair not in BOOT_EXCLUDED}
        for decorated, target in pairs:
            with self.subTest(symbol=decorated):
                prefix = "__imp_" if decorated.startswith("__imp_") else ""
                self.assertEqual(target, prefix + "_" + decorated[len(prefix) + 1:].split("@")[0])
                self.assertIn(target[len(prefix) + 1:], boot)
        aliases = dict(pairs)
        self.assertEqual(aliases["_ZwCreateEvent@20"], "_ZwCreateEvent")
        self.assertEqual(aliases["__imp_@KfRaiseIrql@4"], "__imp__KfRaiseIrql")
        self.assertEqual(aliases["__imp__KeInitializeEvent@12"], "__imp__KeInitializeEvent")
        self.assertEqual(aliases["__imp__PsCreateSystemThread@28"], "__imp__PsCreateSystemThread")
        self.assertEqual(aliases["__imp__PsTerminateSystemThread@4"], "__imp__PsTerminateSystemThread")

    def test_malformed_symbol_names_itself(self):
        with self.assertRaisesRegex(SystemExit, r"_KeInitializeEvent@bad"):
            wkw120_alias_pairs(("_KeInitializeEvent@bad",))


class Question502Bindings(unittest.TestCase):
    def test_released_names_bind_in_both_modes(self):
        released = ("IoCreateNotificationEvent", "IoCreateSynchronizationEvent", "ZwDeleteValueKey")
        entries = {entry["name"]: entry for entry in names()}
        native = read_native(NATIVE)
        sets = binding_sets(native, exports(native))
        for name in released:
            with self.subTest(name=name):
                self.assertTrue(entries[name]["detect"])
                self.assertFalse(entries[name]["flags"] & W120_HELD)
                for system in SYSTEMS[:3]:
                    default, opted, _, _ = sets[system]
                    self.assertEqual(default[name], "kernel/wkw120.c")
                    self.assertEqual(opted[name], default[name])


class HeldImportBindings(unittest.TestCase):
    def test_duplicate_wrapper_is_rejected(self):
        wrappers = wkw120list.XP98_WRAPPERS
        with patch.object(wkw120list, "XP98_WRAPPERS", wrappers + wrappers):
            for generate in (names, xp98_rows):
                with self.subTest(generator=generate.__name__):
                    with self.assertRaisesRegex(SystemExit, "KeDelayExecutionThread twice"):
                        generate()

    def test_refused_wrapper_is_rejected(self):
        refused = wkw120list.REFUSED_98 | {"KeDelayExecutionThread"}
        with patch.object(wkw120list, "REFUSED_98", refused):
            for generate in (names, xp98_rows):
                with self.subTest(generator=generate.__name__):
                    with self.assertRaisesRegex(SystemExit, "refused wrapper KeDelayExecutionThread"):
                        generate()

    def test_98_corrections_are_exported_only_for_scoped_binding(self):
        entries = {entry["name"]: entry for entry in names()}
        rows = read_native(NATIVE) + xp98_rows()
        sets = binding_sets(rows, exports(rows))
        for symbol, module in (("KeAcquireSpinLockRaiseToSynch", "hal.dll"),
                               ("KeDelayExecutionThread", "ntoskrnl.exe")):
            for system, folder in zip(SYSTEMS[:3], ("w98fe", "w98se", "me")):
                with self.subTest(symbol=symbol, system=system):
                    catalog = SRC.parent / "scripts" / "imports" / "systems" / folder
                    native = (catalog / (module.split(".")[0] + ".exp")).read_text(encoding="ascii")
                    self.assertEqual(symbol in native.splitlines(),
                                     module == "ntoskrnl.exe" or system != "98 FE")
                    default, opted, scoped, _ = sets[system]
                    published = symbol == "KeAcquireSpinLockRaiseToSynch" and system == "98 FE"
                    # 98 FE has no HAL export for the synch lock: the form is
                    # published to every driver there (record 0109, section 3.2).
                    self.assertEqual(symbol in default, published)
                    self.assertEqual(symbol in opted, published)
                    self.assertEqual(symbol in scoped, not published)
                    self.assertIn(symbol, exports(rows))
                    self.assertEqual(bool(entries[symbol]["flags"] & wkw120list.W120_SCOPED),
                                     symbol != "KeAcquireSpinLockRaiseToSynch")
                    self.assertEqual(entries[symbol]["module"], module)
            self.assertNotIn(symbol, sets["2000"][1])
            self.assertNotIn(symbol, sets["2000"][2])

    def test_xp_spellings_bind_by_default_only_where_absent(self):
        expected = {
            "hal.dll": {
                "KeAcquireInStackQueuedSpinLock", "KeReleaseInStackQueuedSpinLock",
                "KeLowerIrql", "KeRaiseIrqlToSynchLevel",
            },
            "ntoskrnl.exe": {
                "ExInterlockedExtendZone", "ExInterlockedAddUlong", "ExInterlockedInsertHeadList",
                "ExInterlockedInsertTailList", "ExInterlockedRemoveHeadList", "IoCallDriver",
                "IoAttachDeviceToDeviceStackSafe", "IoMakeAssociatedIrp",
                "IoGetAttachedDevice", "KeAcquireInStackQueuedSpinLockAtDpcLevel",
                "KeReleaseInStackQueuedSpinLockFromDpcLevel", "KeQueryTickCount", "KeWaitForMutexObject",
            },
        }
        entries = {entry["name"]: entry for entry in names()}
        native = read_native(NATIVE) + xp98_rows()
        sets = binding_sets(native, exports(native))
        for module, symbols in expected.items():
            for symbol in symbols:
                with self.subTest(module=module, symbol=symbol):
                    entry = entries[symbol]
                    self.assertEqual(entry["module"], module)
                    self.assertEqual(entry["library"], "WKW120.SYS")
                    self.assertGreater(entry["detect"], entries["KeBugCheck"]["detect"])
                    for system, folder in zip(SYSTEMS[:3], ("w98fe", "w98se", "me")):
                        catalog = SRC.parent / "scripts" / "imports" / "systems" / folder
                        catalog /= module.split(".")[0] + ".exp"
                        present = symbol in catalog.read_text(encoding="ascii").splitlines()
                        default, opted, _, _ = sets[system]
                        provider = None if present else "kernel/wkw120.c"
                        self.assertEqual(default.get(symbol), provider)
                        self.assertEqual(opted.get(symbol), provider)
                    self.assertNotIn(symbol, sets["2000"][0])
                    self.assertNotIn(symbol, sets["2000"][1])


    def test_target_change_is_opt_in_on_the_98_family(self):
        symbol = "IoReportTargetDeviceChangeAsynchronous"
        rows = read_native(NATIVE) + xp98_rows()
        sets = binding_sets(rows, exports(rows))
        for system in SYSTEMS[:3]:
            with self.subTest(system=system):
                default, opted, scoped, _ = sets[system]
                self.assertNotIn(symbol, default)
                self.assertNotIn(symbol, scoped)
                self.assertEqual(opted.get(symbol), "kernel/wkw120.c")

    def test_held_names_never_enter_the_binding_sets(self):
        held = {
            "KeReadStateMutex",
            "ZwYieldExecution",
            "KeRegisterBugCheckReasonCallback", "KeDeregisterBugCheckReasonCallback",
        }
        entries = {entry["name"]: entry for entry in names()}
        rows = read_native(NATIVE) + xp98_rows()
        exported = exports(rows)
        for symbol in held:
            with self.subTest(symbol=symbol):
                self.assertEqual(entries[symbol]["module"], "ntoskrnl.exe")
                self.assertTrue(entries[symbol]["flags"] & W120_HELD)
                self.assertGreater(entries[symbol]["detect"], 0)
                self.assertNotIn(symbol, exported)
        for default, opted, scoped, _ in binding_sets(rows, exported).values():
            self.assertTrue(held.isdisjoint(scoped))
            self.assertFalse(held & default.keys())
            self.assertFalse(held & opted.keys())
        self.assertNotIn("StreamClassFilterReenumerateStreams", entries)
        self.assertNotIn("StreamClassFilterReenumerateStreams", exported)


class PortClsMedia(unittest.TestCase):
    def highlow_fixups(self, data, opt, offset):
        reloc_rva, reloc_size = struct.unpack_from("<II", data, opt + 96 + 5 * 8)
        self.assertNotEqual(reloc_rva, 0)
        self.assertGreaterEqual(reloc_size, 8)
        at = offset(reloc_rva, reloc_size)
        end = at + reloc_size
        fixups = set()
        while at < end:
            self.assertGreaterEqual(end - at, 8)
            page, size = struct.unpack_from("<II", data, at)
            self.assertGreaterEqual(size, 8)
            self.assertEqual(size % 2, 0)
            self.assertLessEqual(size, end - at)
            for (entry,) in struct.iter_unpack("<H", data[at + 8:at + size]):
                kind = entry >> 12
                self.assertIn(kind, (0, 3))  # IMAGE_REL_BASED_ABSOLUTE or HIGHLOW.
                if kind == 3:
                    fixups.add(page + (entry & 0xFFF))
            at += size
        return fixups

    def check_prefix(self, edition, rva, slot, prefix, following_target):
        root = os.environ.get("WKW120_PORTCLS_MEDIA")
        if not root:
            self.skipTest("WKW120_PORTCLS_MEDIA is unset")
        path = Path(root) / edition / "portcls.sys"
        if not path.is_file():
            self.skipTest(edition + " PortCls media is absent")
        source = (SRC / "kernel" / "wkw120.c").read_text(encoding="ascii")
        array = re.search(r"\b" + prefix + r"\[\] = \{([^}]+)\}", source)
        self.assertIsNotNone(array)
        expected = bytes(int(value, 16) for value in re.findall(r"0x[\da-fA-F]{2}", array[1]))
        self.assertGreaterEqual(len(expected), 32)
        data = path.read_bytes()
        opt, optional, offset, _ = image_layout(data)
        start = offset(rva, len(expected))
        self.assertEqual(data[start:start + len(expected)], expected)
        fixups = self.highlow_fixups(data, opt, offset)
        self.assertFalse(any(r < rva + len(expected) and r + 4 > rva for r in fixups))

        image_base = struct.unpack_from("<I", data, opt + 28)[0]
        method = struct.unpack_from("<I", data, offset(slot, 4))[0]
        self.assertEqual(method, image_base + rva)
        self.assertIn(slot, fixups)

        # All three originals have another relocated code pointer after
        # the public eight slots. Static layout does not show whether this
        # word is called through the same vptr.
        following = slot + (8 - 3) * 4
        self.assertIn(following, fixups)
        target = struct.unpack_from("<I", data, offset(following, 4))[0] - image_base
        self.assertEqual(target, following_target)
        sections = struct.unpack_from("<H", data, opt - 18)[0]
        for index in range(sections):
            header = opt + optional + 40 * index
            size, start_rva, raw_size = struct.unpack_from("<III", data, header + 8)
            if start_rva <= target < start_rva + max(size, raw_size):
                flags = struct.unpack_from("<I", data, header + 36)[0]
                self.assertTrue(flags & 0x20000000)  # IMAGE_SCN_MEM_EXECUTE
                break
        else:
            self.fail("following pointer is outside the image sections")
        self.assertIn("PcNewInterruptSync", image_exports(data))

        export_rva = struct.unpack_from("<I", data, opt + 96)[0]
        base, count = struct.unpack_from("<II", data, offset(export_rva, 40) + 16)
        self.assertLessEqual(base + count, 0x100)

    def test_98_fe_prefix(self):
        self.check_prefix("98fe", 0x1940, 0x6BB4, "W120InterruptSync98Prefix", 0xF440)

    def test_98_se_prefix(self):
        self.check_prefix("98se", 0x1DF0, 0xBC4C, "W120InterruptSync98Prefix", 0x15EB0)

    def test_me_prefix(self):
        self.check_prefix("me", 0x263E, 0xA7FC, "W120InterruptSyncMePrefix", 0x161DA)


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        sys.argv.pop()
    unittest.main()
