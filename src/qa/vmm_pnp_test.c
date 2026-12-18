/* Host test of the pure parts of the stage-2 Plug and Play manager
 * (src/kernel/vxd_pnpid.c; design record 0004, section 3.9): resource lists
 * and requirements from a devnode's configuration, PCI ids, Windows 95 PCI
 * device ids, devnode ids, and the comma form of id lists.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "vxd_pnp.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void narrow(const WCHAR *w, char *out, size_t n)
{
    size_t i;
    for (i = 0; i + 1 < n && (w[i] || w[i + 1]); ++i) out[i] = w[i] ? (char)w[i] : '|';
    out[i] = 0;
}

static void wide(const char *s, WCHAR *out)
{
    while ((*out++ = (WCHAR)(unsigned char)*s++)) ;
}

static void pciPaths(void)
{
    static const struct {
        const char *Id;
        ULONG Count;
        ULONG Path[5];
    } valid[] = {
        { "PCI\\VEN_8086&DEV_15BF\\0000004000", 5, { 0, 0, 0, 0x40, 0 } },
        { "PCI\\VEN_8086&DEV_15C1\\0010004000", 5, { 0, 0x10, 0, 0x40, 0 } },
        { "pci\\ven_8086&dev_15c0\\004000", 3, { 0, 0x40, 0 } },
        { "PCI\\VEN_8086&DEV_15C0\\00004000", 4, { 0, 0, 0x40, 0 } },
        { "PCI\\VEN_8086&DEV_15C0\\08004000", 4, { 8, 0, 0x40, 0 } },
        { "PCI\\VEN_8086&DEV_15C0\\10004000", 4, { 0x10, 0, 0x40, 0 } },
        { "pci\\ven_8086&dev_15c0\\aBcd", 2, { 0xab, 0xcd } }
    };
    static const char *invalid[] = {
        "PCI\\VEN_8086&DEV_15C0\\00400",
        "PCI\\VEN_8086&DEV_15C0\\00",
        "PCI\\VEN_8086&DEV_15C0\\00G0",
        "PCI\\VEN_8086&DEV_15C0\\BUS_00&DEV_08&FUNC_00",
        "PCI\\VEN_1&DEV_2",
        "PCI\\a\\b\\c",
        "ROOT\\X\\0000",
        "PCI\\VEN_8086&DEV_15C0\\0000000000000000000000000000000000"
    };
    ULONG path[WK_PNP_PCI_PATH_MAX + 1], count, i, vendor, device;

    for (i = 0; i < sizeof(valid) / sizeof(valid[0]); ++i)
        CHECK(WkPnpParsePciPath(valid[i].Id, path, valid[i].Count, &count) &&
            count == valid[i].Count && !memcmp(path, valid[i].Path, count * sizeof(path[0])));
    for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i)
        CHECK(!WkPnpParsePciPath(invalid[i], path, WK_PNP_PCI_PATH_MAX + 1, &count) && !count);
    CHECK(!WkPnpParsePciPath(valid[0].Id, path, 4, &count) && !count);
    CHECK(WkPnpParsePciPath("PCI\\VEN_8086&DEV_15C0\\000000000000000000000000000040ff",
        path, WK_PNP_PCI_PATH_MAX, &count) && count == WK_PNP_PCI_PATH_MAX &&
        path[count - 2] == 0x40 && path[count - 1] == 0xff);

    CHECK(WkPnpParsePciHardwareId("pci\\ven_8086&dev_15bf&rev_00\\004000", &vendor, &device) &&
        vendor == 0x8086 && device == 0x15bf);
    CHECK(!WkPnpParsePciHardwareId("PCI\\VEN_808&DEV_15BF\\004000", &vendor, &device));
    CHECK(!WkPnpParsePciHardwareId("PCI\\VEN_8086&DEV_15BFF\\004000", &vendor, &device));
}

int main(void)
{
    WK_CMCONFIG config;
    unsigned char buffer[1024];
    PCM_RESOURCE_LIST list = (PCM_RESOURCE_LIST)buffer;
    PIO_RESOURCE_REQUIREMENTS_LIST req = (PIO_RESOURCE_REQUIREMENTS_LIST)buffer;
    ULONG need, bus, dev, fn;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR d;

    pciPaths();

    /* An xHCI controller: one 64 KB memory window, a shared level IRQ 11. */
    memset(&config, 0, sizeof(config));
    config.wNumMemWindows = 1;
    config.dMemBase[0] = 0xfebf0000;
    config.dMemLength[0] = 0x10000;
    config.wNumIRQs = 1;
    config.bIRQRegisters[0] = 11;
    config.bIRQAttrib[0] = WK_FIRQD_SHARE | WK_FIRQD_LEVEL;
    need = WkPnpBuildResources(&config, 0, FALSE, NULL, 0);
    CHECK(need == sizeof(CM_RESOURCE_LIST) + sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR));
    CHECK(WkPnpBuildResources(&config, 0, FALSE, list, need - 1) == need);
    memset(buffer, 0xcc, sizeof(buffer));
    CHECK(WkPnpBuildResources(&config, 2, FALSE, list, sizeof(buffer)) == need);
    CHECK(list->Count == 1 && list->List[0].InterfaceType == PCIBus && list->List[0].BusNumber == 2);
    CHECK(list->List[0].PartialResourceList.Count == 2 && list->List[0].PartialResourceList.Version == 1);
    d = list->List[0].PartialResourceList.PartialDescriptors;
    CHECK(d[0].Type == CmResourceTypeMemory && d[0].u.Memory.Start.LowPart == 0xfebf0000 &&
          d[0].u.Memory.Start.HighPart == 0 && d[0].u.Memory.Length == 0x10000 &&
          d[0].ShareDisposition == CmResourceShareDeviceExclusive);
    CHECK(d[1].Type == CmResourceTypeInterrupt && d[1].u.Interrupt.Level == 11 && d[1].u.Interrupt.Vector == 11 &&
          d[1].ShareDisposition == CmResourceShareShared && d[1].Flags == CM_RESOURCE_INTERRUPT_LEVEL_SENSITIVE &&
          d[1].u.Interrupt.Affinity == 1);
    WkPnpBuildResources(&config, 0, TRUE, list, sizeof(buffer));
    d = list->List[0].PartialResourceList.PartialDescriptors;
    CHECK(d[1].u.Interrupt.Level == 16 && d[1].u.Interrupt.Vector == 11);
    CHECK(WK_IRQL_OF(11) == 16 && WK_IRQL_OF(5) > 2);

    /* Ports, a prefetchable window, an edge IRQ, a DMA channel; zero-length entries skipped. */
    memset(&config, 0, sizeof(config));
    config.wNumMemWindows = 2;
    config.dMemBase[0] = 0xe0000000; config.dMemLength[0] = 0; /* skipped */
    config.dMemBase[1] = 0xd0000000; config.dMemLength[1] = 0x1000; config.wMemAttrib[1] = WK_FMD_PREF;
    config.wNumIOPorts = 2;
    config.wIOPortBase[0] = 0xc000; config.wIOPortLength[0] = 0x20;
    config.wIOPortBase[1] = 0xc100; config.wIOPortLength[1] = 0;
    config.wNumIRQs = 1; config.bIRQRegisters[0] = 5; config.bIRQAttrib[0] = 0;
    config.wNumDMAs = 1; config.bDMALst[0] = 3;
    WkPnpBuildResources(&config, 0, TRUE, list, sizeof(buffer));
    d = list->List[0].PartialResourceList.PartialDescriptors;
    CHECK(list->List[0].PartialResourceList.Count == 4);
    CHECK(d[0].Type == CmResourceTypeMemory && d[0].Flags == CM_RESOURCE_MEMORY_PREFETCHABLE);
    CHECK(d[1].Type == CmResourceTypePort && d[1].u.Port.Start.LowPart == 0xc000 && d[1].u.Port.Length == 0x20 &&
          d[1].Flags == CM_RESOURCE_PORT_IO);
    CHECK(d[2].Type == CmResourceTypeInterrupt && d[2].Flags == CM_RESOURCE_INTERRUPT_LATCHED &&
          d[2].ShareDisposition == CmResourceShareDeviceExclusive && d[2].u.Interrupt.Level == 22);
    CHECK(d[3].Type == CmResourceTypeDma && d[3].u.Dma.Channel == 3);
    need = WkPnpBuildRequirements(&config, 1, 0x23, req, sizeof(buffer));
    CHECK(req->ListSize == need && req->AlternativeLists == 1 && req->SlotNumber == 0x23 && req->BusNumber == 1);
    CHECK(req->List[0].Count == 4);
    {
        volatile PIO_RESOURCE_DESCRIPTOR rd = req->List[0].Descriptors;
        CHECK(rd[1].u.Port.MinimumAddress.LowPart == 0xc000 && rd[1].u.Port.MaximumAddress.LowPart == 0xc01f);
        CHECK(rd[2].u.Interrupt.MinimumVector == 5 && rd[2].u.Interrupt.MaximumVector == 5);
    }

    /* No resources: NT's NULL list. */
    memset(&config, 0, sizeof(config));
    CHECK(WkPnpBuildResources(&config, 0, FALSE, list, sizeof(buffer)) == 0);
    CHECK(WkPnpBuildRequirements(&config, 0, 0, req, sizeof(buffer)) == sizeof(IO_RESOURCE_REQUIREMENTS_LIST));

    /* Windows 95 PCI device ids. */
    CHECK(WkPnpParsePciInstance("PCI\\VEN_8086&DEV_7020\\BUS_00&DEV_01&FUNC_02", &bus, &dev, &fn) &&
          bus == 0 && dev == 1 && fn == 2);
    CHECK(WkPnpParsePciInstance("pci\\ven_1b36&dev_000d\\bus_0a&dev_1f&func_07", &bus, &dev, &fn) &&
          bus == 10 && dev == 31 && fn == 7);
    CHECK(!WkPnpParsePciInstance("PCI\\VEN_8086&DEV_7020&SUBSYS_00000000\\DEV_01&FUNC_02", &bus, &dev, &fn));
    CHECK(!WkPnpParsePciInstance("ROOT\\PCI\\BUS_00&DEV_01&FUNC_02", &bus, &dev, &fn));
    CHECK(!WkPnpParsePciInstance("PCI\\VEN_8086&DEV_7020\\BUS_00&DEV_20&FUNC_00", &bus, &dev, &fn));
    CHECK(!WkPnpParsePciInstance("PCI\\VEN_8086&DEV_7020", &bus, &dev, &fn));

    /* PCI ids, as NT's PCI driver forms them: QEMU's qemu-xhci, 1B36:000D rev 01, 0C0330, subsystem 1AF4:1100. */
    {
        UCHAR cfg[64];
        WCHAR ids[512];
        char text[600];
        memset(cfg, 0, sizeof(cfg));
        cfg[0] = 0x36; cfg[1] = 0x1b; cfg[2] = 0x0d; cfg[3] = 0x00;
        cfg[8] = 0x01; cfg[9] = 0x30; cfg[10] = 0x03; cfg[11] = 0x0c;
        cfg[0x2c] = 0xf4; cfg[0x2d] = 0x1a; cfg[0x2e] = 0x00; cfg[0x2f] = 0x11;
        need = WkPnpPciIds(cfg, TRUE, NULL, 0);
        CHECK(WkPnpPciIds(cfg, TRUE, ids, 512) == need && WkPnpMultiLength(ids) == need);
        narrow(ids, text, sizeof(text));
        CHECK(!strcmp(text, "PCI\\VEN_1B36&DEV_000D&SUBSYS_11001AF4&REV_01|PCI\\VEN_1B36&DEV_000D&SUBSYS_11001AF4|"
                            "PCI\\VEN_1B36&DEV_000D&CC_0C0330|PCI\\VEN_1B36&DEV_000D&CC_0C03"));
        WkPnpPciIds(cfg, FALSE, ids, 512);
        narrow(ids, text, sizeof(text));
        CHECK(!strcmp(text, "PCI\\VEN_1B36&DEV_000D&REV_01|PCI\\VEN_1B36&DEV_000D|PCI\\VEN_1B36&CC_0C0330|"
                            "PCI\\VEN_1B36&CC_0C03|PCI\\VEN_1B36|PCI\\CC_0C0330|PCI\\CC_0C03"));
        cfg[0x0e] = 0x01;              /* a bridge: no subsystem ids */
        WkPnpPciIds(cfg, TRUE, ids, 512);
        narrow(ids, text, sizeof(text));
        CHECK(!strncmp(text, "PCI\\VEN_1B36&DEV_000D&REV_01|PCI\\VEN_1B36&DEV_000D|", 51));
        CHECK(WkPnpPciIds(cfg, TRUE, ids, 4) == WkPnpPciIds(cfg, TRUE, NULL, 0));   /* short buffer: size only */
    }

    /* Devnode ids and the comma form. */
    {
        WCHAR a[64], b[64], m[128];
        char out[64];
        wide("USB\\RDCUXHCI_ROOT_HUB", a);
        wide("4&1f2b&0", b);
        CHECK(WkPnpDevnodeId(a, b, out, sizeof(out)) && !strcmp(out, "USB\\RDCUXHCI_ROOT_HUB\\4&1F2B&0"));
        wide("usb\\vid_0627&pid_0001", a);
        wide("a b,c\\d", b);
        CHECK(WkPnpDevnodeId(a, b, out, sizeof(out)) && !strcmp(out, "USB\\VID_0627&PID_0001\\A_B_C_D"));
        CHECK(!WkPnpDevnodeId(a, b, out, 10));
        /* A child's: the three UHCI companions of an ICH9 each give a root
         * hub with instance id 0, unique among its siblings only; each is
         * qualified with its controller's devnode id, so CONFIGMG gets
         * three ids, not one id three times (Create_DevNode 10). */
        CHECK(WkPnpIdHash("A") == 0xc40bf6ccUL);
        CHECK(WkPnpIdHash("pci\\ven_8086") == WkPnpIdHash("PCI\\VEN_8086"));
        wide("USB\\RDCUUHCI_ROOT_HUB", a);
        wide("0", b);
        CHECK(WkPnpChildDevnodeId(a, b, "PCI\\VEN_8086&DEV_2934\\BUS_00&DEV_1D&FUNC_00", out, sizeof(out))
              && !strcmp(out, "USB\\RDCUUHCI_ROOT_HUB\\1EE63734&0"));
        CHECK(WkPnpChildDevnodeId(a, b, "PCI\\VEN_8086&DEV_2935\\BUS_00&DEV_1D&FUNC_01", out, sizeof(out))
              && !strcmp(out, "USB\\RDCUUHCI_ROOT_HUB\\06387270&0"));
        /* unique on the machine (a device's serial number): as it is */
        CHECK(WkPnpChildDevnodeId(a, b, NULL, out, sizeof(out)) && !strcmp(out, "USB\\RDCUUHCI_ROOT_HUB\\0"));
        /* the prefix counts toward the room: 21 + 1 + 9 + 1 characters, NUL included 33 */
        CHECK(!WkPnpChildDevnodeId(a, b, "X", out, 32));
        CHECK(WkPnpChildDevnodeId(a, b, "X", out, 33) && strlen(out) == 32);
        wide("a\\b", b);
        CHECK(WkPnpChildDevnodeId(a, b, "A", out, sizeof(out)) && !strcmp(out, "USB\\RDCUUHCI_ROOT_HUB\\C40BF6CC&A_B"));
        memcpy(m, (WCHAR[]){ 'U','S','B','\\','A',0,'U','S','B','\\','B',0,0 }, 13 * sizeof(WCHAR));
        CHECK(WkPnpMultiLength(m) == 13);
        CHECK(WkPnpMultiToComma(m, out, sizeof(out)) && !strcmp(out, "USB\\A,USB\\B"));
        CHECK(!WkPnpMultiToComma(m, out, 6));
        m[0] = 0; m[1] = 0;
        CHECK(WkPnpMultiToComma(m, out, sizeof(out)) && !strcmp(out, "") && WkPnpMultiLength(m) == 2);
    }

    if (failures) {
        printf("FAIL: %d of %d Plug and Play checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d Plug and Play checks: raw and translated resource lists and requirements from CONFIGMG "
           "configurations, Windows 95 PCI device ids, NT's PCI hardware and compatible ids, devnode ids, "
           "comma lists.\n", checks);
    return 0;
}
