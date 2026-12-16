"""Check the INF converter's kernel import catalog against the loader sources.

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import re
import sys
import unittest

SRC = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SRC / "installer"))

from mkdrvnames import w95_hal_refusals

KERNEL = "ntoskrnl.exe"
HAL = "hal.dll"
IRQL = ("KeLowerIrql", "KeRaiseIrql")
EVENT_AND_LOCK = ("ExInterlockedAddUlong", "ExTryToAcquireResourceExclusiveLite",
                  "ZwCreateEvent", "ZwOpenEvent", "ZwSetEvent")
VIRTUAL_MEMORY = ("ZwAllocateVirtualMemory", "ZwFreeVirtualMemory")
SCHEDULER = ("KeAcquireSpinLockRaiseToSynch", "KeRaiseIrqlToSynchLevel")


def read(path):
    return (SRC / path).read_text(encoding="ascii")


def source(path):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", read(path), flags=re.S)


def table(text, name):
    return re.search(rf"\b{name}\[\]\s*=\s*\{{(.*?)\n\}};", text, re.S)[1]


def bindings(text, name):
    return dict(re.findall(r'\{\s*"([^"]+)",\s*\(PVOID\)(\w+)\s*\}', table(text, name)))


class KernelCatalogTests(unittest.TestCase):
    def setUp(self):
        header = read("qa/infconv/drvnames.h")
        self.profiles = re.search(r"/\* Columns: ([^\n.]+)\.", header)[1].split()
        modules = re.findall(r'\{ "([^"]+)", 0x[0-9a-f]+ \}', table(header, "InfNameModules"))
        self.rows = {(modules[int(module)], name): codes for module, name, codes in
                     re.findall(r'\{ (\d+), "([^"]+)", "([A-Z-]+)" \}', table(header, "InfNameRows"))}

    def assert_cells(self, module, name, **cells):
        for profile, expected in cells.items():
            with self.subTest(module=module, name=name, profile=profile):
                self.assertEqual(self.rows[module, name][self.profiles.index(profile)], expected)

    def test_windows_95_tables_and_catalog(self):
        sync = bindings(source("kernel/vxd_sync.c"), "WkSyncExports")
        sections = bindings(source("kernel/vxd_section.c"), "WkSectionExports")
        sched = bindings(source("kernel/vxd_sched.c"), "WkSchedExports")

        self.assertEqual(sync["KeLowerIrql"], "keLowerIrql")
        self.assertEqual(sync["KeRaiseIrql"], "keRaiseIrql")
        for name in EVENT_AND_LOCK:
            self.assertIn(name, sync)
            self.assert_cells(KERNEL, name, w95="W", w95osr2="W")
        for name in VIRTUAL_MEMORY:
            self.assertIn(name, sections)
            self.assertNotIn(name, sync)
            self.assertNotIn(name, sched)
            self.assertNotIn((HAL, name), self.rows)
            self.assert_cells(KERNEL, name, w95="W", w95osr2="W", nt4="N", w98se="N", me="N")
        self.assert_cells(KERNEL, "ZwCreateEvent", nt4="N", w98se="N", me="N")
        for name in SCHEDULER:
            self.assertIn(name, sched)
            self.assert_cells(HAL, name, w95="W", w95osr2="W")
        self.assert_cells(HAL, "KeLowerIrql", nt4="N", w95="W", w95osr2="W")
        self.assert_cells(HAL, "KeRaiseIrql", nt4="N", w95="W", w95osr2="W", w98se="-", me="-")

    def test_windows_95_loader_order(self):
        # The host suites do not link the production loader with both tables.
        # Check the real dispatcher and the shared table lookup it calls.
        loader = source("kernel/vxd_loader.c")
        lookup = loader.split("PVOID WkLoaderLookup(", 1)[1].split("\n}", 1)[0]
        self.assertIn('if (!same(module, "ntoskrnl.exe") && !same(module, "hal.dll"))', lookup)
        self.assertIn('BOOLEAN halModule = (BOOLEAN)same(module, "hal.dll");', lookup)
        section = re.search(
            r"if \(WkPlat31IsWindows95\(\) && !halModule\) \{\s*"
            r"static const WK_EXPORT \*const sectionExports\[\] = \{ WkSectionExports, NULL \};\s*"
            r"a = WkLoaderLookupTables\(sectionExports, FALSE, name\);\s*if \(a\) return a;",
            lookup)
        self.assertIsNotNone(section)
        stage = table(loader, "stage2Exports")
        for name in ("WkSyncExports", "WkSchedExports"):
            self.assertRegex(stage, rf"\b{name}\b")
        shared = lookup.index("a = WkLoaderLookupWdm(stage2Exports, Wk600Exports, halModule,")
        refusal = lookup.index("if (win95RefusedImport(name)) return NULL;")
        self.assertLess(section.start(), refusal)
        self.assertLess(refusal, shared)
        refused = table(loader, "refused")
        earlier = lookup[:lookup.index("WkLoaderLookupWdm(")]
        literal_names = set(re.findall(r'\bsame\s*\(\s*name\s*,\s*"([^"]+)"\s*\)', earlier))
        for name in IRQL + EVENT_AND_LOCK + SCHEDULER + VIRTUAL_MEMORY:
            self.assertNotIn(f'"{name}"', refused)
            self.assertNotIn(name, literal_names)

        dispatch = source("kernel/vxd_lookup.c").split("PVOID WkLoaderLookupWdm(", 1)[1]
        dispatch = dispatch.split("\n}", 1)[0]
        self.assertRegex(dispatch, r"\n    address = WkLoaderLookupTables\(base, optedIn, name\);")

    def test_windows_95_hal_refusals(self):
        refused = w95_hal_refusals(read("kernel/vxd_loader.c"))
        self.assertTrue({
            "IoGetDeviceToVerify", "IoSetThreadHardErrorMode", "ExUuidCreate",
            "KeGetRecommendedSharedDataAlignment", "RtlGetVersion", "RtlVerifyVersionInfo",
            "MmBadPointer", "IoUnregisterPlugPlayNotificationEx", "ObDereferenceObjectDeferDelete",
            "ExfInterlockedCompareExchange64", "KeSaveFloatingPointState",
        }.issubset(refused))
        self.assertNotIn("HalAllocateCrashDumpRegisters", refused)
        for name in refused:
            if (HAL, name) in self.rows:
                for profile in ("w95", "w95osr2"):
                    with self.subTest(name=name, profile=profile):
                        self.assertNotEqual(self.rows[HAL, name][self.profiles.index(profile)], "W")


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
