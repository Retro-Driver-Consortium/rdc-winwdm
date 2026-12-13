"""Test native import cells and the carried image limit. Run python -B src/qa/wkn51probe_test.py.

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

INSTALLER = Path(__file__).resolve().parents[1] / "installer"
sys.path.insert(0, str(INSTALLER))
from wkn51probe import companion, ndis6_hal_local, ndis6_names, required_imports, required_imports_ndis6, write
from mkdetect import image


class ImportCellTests(unittest.TestCase):
    def test_translation_keeps_the_original_kernel_provider(self):
        rows = {
            ("ndis.sys", "NdisAllocateBuffer"),
            ("ndis.sys", "NdisAllocatePacket"),
            ("ndis.sys", "NdisMIndicateReceivePacket"),
            ("ndis.sys", "NdisMTransferDataComplete"),
            ("ndis.sys", "NdisMRegisterMiniport"),
            ("ntoskrnl.exe", "IoFreeMdl"),
            ("ntoskrnl.exe", "MmMapLockedPagesSpecifyCache"),
        }
        driver = companion(rows, "ntform.sys")
        self.assertEqual(required_imports(driver), {row for row in rows if row[0] != "ndis.sys"})

    def test_native_and_mixed_images_keep_native_packet_and_buffer_cells(self):
        native = {
            ("ndis.sys", "NdisAllocateBuffer"),
            ("ndis.sys", "NdisFreeBuffer"),
            ("ndis.sys", "NdisAllocatePacket"),
            ("ndis.sys", "NdisFreePacketPool"),
            ("ndis.sys", "NdisQueryBuffer"),
        }
        for rows in (native, native | {("ntoskrnl.exe", "IoFreeMdl")}):
            with self.subTest(rows=rows):
                self.assertEqual(required_imports(companion(rows, "native.sys")), rows)


class RoutedImportsTests(unittest.TestCase):
    def test_provider_markers_allow_whitespace_variants(self):
        native = ("ndis.sys", "NdisReadConfiguration")
        me = ("ndis.sys", "NdisInitializeString")
        driver = companion({native, me}, "fixture.sys")
        source = '/*native*/ E("NdisReadConfiguration", f), /*\tme\t*/ E("NdisInitializeString", g)'
        self.assertEqual(required_imports(driver, source), {native})
        self.assertEqual(required_imports(driver, source, me=True), {native, me})

    def test_configuration_overrides_keep_the_native_provider_cells(self):
        rows = {("ndis.sys", "NdisReadConfiguration"),
                ("ndis.sys", "NdisCloseConfiguration")}
        driver = companion(rows, "fixture.sys")
        for me in (False, True):
            with self.subTest(me=me):
                self.assertEqual(required_imports(driver, me=me), rows)

    def test_companion_writer_rejects_conflicting_profiles(self):
        missing = Path("missing-fixture.sys")
        with self.assertRaisesRegex(ValueError, "mutually exclusive"):
            write(missing, missing.parent, ndis6=True, me=True)

    def test_companion_binds_ntkern_shared_providers_without_vendor_imports(self):
        with tempfile.TemporaryDirectory() as directory:
            driver = Path(directory) / "fixture.sys"
            driver.write_bytes(companion(set(), driver.name))
            for me in (False, True):
                with self.subTest(me=me):
                    probe = write(driver, driver.parent, me=me)
                    self.assertEqual(required_imports(probe.read_bytes()), {
                        ("ntoskrnl.exe", "MmAllocateContiguousMemory"),
                        ("ntoskrnl.exe", "MmFreeContiguousMemory"),
                        ("ntoskrnl.exe", "MmGetPhysicalAddress"),
                    })
                    probe.unlink()

    def test_send_info_and_string_only_keep_me_cells(self):
        kernel = {("ntoskrnl.exe", "MmMapLockedPagesSpecifyCache")}
        providers = {("ndis.sys", "NdisIMCopySendPerPacketInfo"),
                     ("ndis.sys", "NdisInitializeString")}
        driver = companion(kernel | providers, "fixture.sys")
        self.assertEqual(required_imports(driver), kernel)
        self.assertEqual(required_imports(driver, me=True), kernel | providers)

    def test_98se_names_and_kernel_forms_are_local_but_me_keeps_its_own(self):
        me_cells = {("ndis.sys", name) for name in (
            "NdisQueryBufferSafe", "NdisGetCurrentProcessorCounts",
            "NdisMQueryAdapterInstanceName")}
        kernel = {("ntoskrnl.exe", name) for name in (
            "ExFreePoolWithTag", "InterlockedPopEntrySList", "InterlockedPushEntrySList",
            "IoReuseIrp", "ZwQuerySystemInformation")}
        held = {("ntoskrnl.exe", "MmGetSystemRoutineAddress"),
                ("ntoskrnl.exe", "MmAllocateContiguousMemorySpecifyCache")}
        driver = companion(me_cells | kernel | held, "names.sys")
        self.assertEqual(required_imports(driver), held)
        self.assertEqual(required_imports(driver, me=True), held | me_cells)

    def test_binding_fallbacks_drop_only_on_second_edition(self):
        common = {("ndis.sys", name) for name in (
            "NdisClGetProtocolVcContextFromTapiCallId", "NdisMCmRequest",
            "NdisIMCancelInitializeDeviceInstance", "NdisQueryBindInstanceName")}
        native = {("ndis.sys", name) for name in (
            "NdisGetReceivedPacket", "NdisSetProtocolFilter", "NdisCompletePnPEvent")}
        driver = companion(common | native, "bindings.sys")
        self.assertEqual(required_imports(driver), native)
        self.assertEqual(required_imports(driver, me=True), common | native)
        nt_mdl = {("ndis.sys", "NdisAllocateBuffer"), ("ntoskrnl.exe", "IoFreeMdl")}
        driver = companion(common | native | nt_mdl, "bindings-nt.sys")
        native.add(("ntoskrnl.exe", "IoFreeMdl"))
        self.assertEqual(required_imports(driver), native)
        self.assertEqual(required_imports(driver, me=True), common | native)

    def test_routed_timer_imports_are_local_but_work_item_is_native(self):
        native = {("ndis.sys", "NdisScheduleWorkItem")}
        routed = {("ndis.sys", name) for name in (
            "NdisMInitializeTimer", "NdisSetTimer", "NdisMSetTimer",
            "NdisSetTimerEx", "NdisMSetPeriodicTimer", "NdisCancelTimer",
            "NdisMCancelTimer",
        )}
        driver = companion(native | routed, "fixture.sys")
        self.assertEqual(required_imports(driver), native)


class CarriedImageTests(unittest.TestCase):
    def test_exact_limit(self):
        size = 16 * 1024 * 1024
        driver = companion(set(), "fixture.sys").ljust(size, b"\xA5")
        probe = companion(set(), "fixture.sys.W51.SYS", driver)
        export_rva, = struct.unpack_from("<I", probe, 0x58 + 96)
        functions_rva, = struct.unpack_from("<I", probe, export_rva - 0x1000 + 0x200 + 28)
        end, start = struct.unpack_from("<II", probe, functions_rva - 0x1000 + 0x200)
        self.assertEqual(end - start, size)
        self.assertEqual(probe[start - 0x1000 + 0x200:end - 0x1000 + 0x200], driver)
        with self.assertRaisesRegex(ValueError, "carried driver image exceeds 16 MiB"):
            companion(set(), "fixture.sys.W51.SYS", driver + b"x")

    def test_oversized_cli(self):
        with tempfile.TemporaryDirectory() as directory:
            driver = Path(directory) / "fixture.sys"
            with driver.open("wb") as stream:
                stream.truncate(16 * 1024 * 1024 + 1)
            result = subprocess.run(
                [sys.executable, "-B", str(INSTALLER / "wkn51probe.py"), str(driver), directory],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual(result.stderr.strip(), "carried driver image exceeds 16 MiB")
            self.assertEqual(list(Path(directory).iterdir()), [driver])


class Ndis6ModeTests(unittest.TestCase):
    """Record 0119, section 4.3: the WKN6R.SYS companion."""

    def test_tables(self):
        layer, forward, local = ndis6_names()
        self.assertIn("NdisMRegisterMiniportDriver", layer)
        self.assertIn("NdisReadConfiguration", layer)       # a handle-taking bridge wrapper
        self.assertIn("NdisMSleep", forward)
        self.assertFalse(layer & forward)
        self.assertEqual(local, {"IoWMIOpenBlock", "IoWMIQueryAllData", "RtlRandomEx", "_aulldvrm", "_chkstk",
                                 "KeFlushQueuedDpcs", "KeRegisterBugCheckReasonCallback",
                                 "KeDeregisterBugCheckReasonCallback",
                                 "KeGetCurrentProcessorNumberEx", "IoVolumeDeviceToDosName",
                                 "ObDereferenceObjectDeferDelete", "memcmp"})
        # The NDIS 5.1 alignment pair no 98-family NDIS.VXD exports is the layer's.
        self.assertTrue({"NdisGetSharedDataAlignment", "NdisMGetDmaAlignment", "NdisGetRoutineAddress",
                         "NdisGetDataBuffer"} <= layer)
        self.assertIn("NdisSystemProcessorCount", forward)
        self.assertEqual(ndis6_hal_local(), {"KeRaiseIrql"})

    def test_forwarded_names_exported_by_the_98_family(self):
        # A forwarded name the companion imports must be exported by every
        # system the route serves; the three NDIS.VXD lacks are the layer's.
        layer, forward, _ = ndis6_names()
        self.assertTrue({"NdisInitializeString", "NdisFreeString", "NdisStallExecution"} <= layer)
        systems = Path(__file__).resolve().parents[2] / "scripts" / "imports" / "systems"
        for system in ("w98se", "me"):          # the first edition is section 4.11
            text = (systems / system / "ndis.exp").read_text(encoding="ascii")
            exported = {line.split()[0] for line in text.splitlines() if line.strip() and not line.startswith("#")}
            self.assertEqual(sorted(forward - exported), [], system)

    def test_layer_names_left_out(self):
        self.assertEqual(required_imports_ndis6(bytes(image("ndis.sys", "NdisMRegisterMiniportDriver"))), set())

    def test_adapter_instance_name_left_out(self):
        rows = {("ndis.sys", "NdisMRegisterMiniportDriver"),
                ("ndis.sys", "NdisMQueryAdapterInstanceName")}
        self.assertEqual(required_imports_ndis6(companion(rows, "fixture.sys")), set())

    def test_route_b_list_helpers_are_local(self):
        helpers = {
            "NdisAllocateNetBufferListContext",
            "NdisFreeNetBufferListContext",
            "NdisAllocateNetBufferMdlAndData",
            "NdisCopySendNetBufferListInfo",
            "NdisCopyReceiveNetBufferListInfo",
            "NdisAllocateCloneOidRequest",
            "NdisFreeCloneOidRequest",
            "NdisAllocateGenericObject",
            "NdisFreeGenericObject",
            "NdisGetPacketFromNetBufferList",
        }
        layer, forward, _ = ndis6_names()
        self.assertTrue(helpers <= layer)
        self.assertFalse(helpers & forward)
        imports = {("ndis.sys", n) for n in helpers | {"NdisMRegisterMiniportDriver"}}
        self.assertEqual(required_imports_ndis6(companion(imports, "fixture.sys")), set())

    def test_route_b_string_names_are_local(self):
        strings = {"NdisCompareAnsiString", "NdisCompareUnicodeString", "NdisUpcaseUnicodeString"}
        layer, forward, _ = ndis6_names()
        self.assertTrue(strings <= layer)
        self.assertFalse(strings & forward)
        imports = {("ndis.sys", name) for name in strings | {"NdisMRegisterMiniportDriver"}}
        self.assertEqual(required_imports_ndis6(companion(imports, "fixture.sys")), set())

    def test_route_c_string_names_are_in_the_native_catalogs(self):
        strings = {"NdisCompareAnsiString", "NdisCompareUnicodeString", "NdisUpcaseUnicodeString"}
        systems = Path(__file__).resolve().parents[2] / "scripts" / "imports" / "systems"
        for system in ("w2k-rtm", "w2k-sp1", "w2k-sp3", "w2k-sp4", "xp-x86",
                       "w2k3-x86", "w2k3-x64"):
            catalog = (systems / system / "ndis.exp").read_text(encoding="ascii")
            self.assertEqual(strings - set(catalog.splitlines()), set(), system)

    def test_forwarded_name_kept(self):
        names = ({"NdisMRegisterMiniportDriver"}, {"NdisMSleep"}, {"RtlRandomEx"})
        data = bytes(image("ndis.sys", "NdisMSleep"))
        with self.assertRaisesRegex(ValueError, "not an NDIS 6 miniport"):
            required_imports_ndis6(data, names)

    def test_route_b_cpu_usage_is_a_native_import(self):
        register = ("ndis.sys", "NdisMRegisterMiniportDriver")
        cpu_usage = ("ndis.sys", "NdisGetCurrentProcessorCpuUsage")
        driver = companion({register, cpu_usage}, "fixture.sys")
        self.assertEqual(required_imports_ndis6(driver), {cpu_usage})

        systems = Path(__file__).resolve().parents[2] / "scripts" / "imports" / "systems"
        # The other forwards on First Edition are covered by record 0128.
        for system in ("w98fe", "w98se", "me"):
            text = (systems / system / "ndis.exp").read_text(encoding="ascii")
            self.assertIn(cpu_usage[1], text.splitlines(), system)

    def test_only_served_cng_names_left_out(self):
        register = ("ndis.sys", "NdisMRegisterMiniportDriver")
        served = ("CNG.SYS", "BCryptOpenAlgorithmProvider")
        kept = {("cng.sys", "BCryptUnknown"), ("other.sys", served[1]),
                ("ntoskrnl.exe", "ExFreePool")}
        driver = companion(kept | {register, served}, "fixture.sys")
        self.assertEqual(required_imports_ndis6(driver), kept)

    def test_route_b_pool_wrappers_keep_their_native_imports(self):
        register = ("ndis.sys", "NdisMRegisterMiniportDriver")
        pool = {("ntoskrnl.exe", name) for name in
                ("ExAllocatePool", "ExAllocatePoolWithTag", "ExFreePool", "ExFreePoolWithTag")}
        driver = companion(pool | {register}, "fixture.sys")
        self.assertEqual(required_imports_ndis6(driver), pool)

    def test_route_b_hal_forms_left_out(self):
        # Record 0119, section 4.3: hal.dll's KeRaiseIrql is the route's own on
        # the 98 family; any other hal.dll name stays for the system's loader.
        register = ("ndis.sys", "NdisMRegisterMiniportDriver")
        kept = {("hal.dll", "KfRaiseIrql"), ("ntoskrnl.exe", "KeSetEvent")}
        driver = companion(kept | {register, ("HAL.DLL", "KeRaiseIrql"), ("ntoskrnl.exe", "memcmp")}, "fixture.sys")
        self.assertEqual(required_imports_ndis6(driver), kept)

    def test_outside_layer_refused(self):
        with self.assertRaisesRegex(ValueError, "outside the NDIS 6 layer: NdisMRegisterDevice"):
            required_imports_ndis6(bytes(image("ndis.sys", "NdisMRegisterDevice")))

    def test_local_forms_left_out(self):
        names = (set(), set(), {"RtlRandomEx"})
        with self.assertRaisesRegex(ValueError, "not an NDIS 6 miniport"):
            required_imports_ndis6(bytes(image("ntoskrnl.exe", "RtlRandomEx")), names)


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])  # make check passes "selftest"
