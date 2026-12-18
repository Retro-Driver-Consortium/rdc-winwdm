/* Stage 2 of the VMM backend: the pure parts of the Plug and Play manager
 * (design record 0004, section 3.9; vxd_pnp.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_pnp.h"

static ULONG resourceCount(const WK_CMCONFIG *config)
{
    ULONG n = 0, i;
    for (i = 0; i < config->wNumMemWindows && i < WK_MAX_MEM_REGISTERS; ++i) if (config->dMemLength[i]) ++n;
    for (i = 0; i < config->wNumIOPorts && i < WK_MAX_IO_PORTS; ++i) if (config->wIOPortLength[i]) ++n;
    n += config->wNumIRQs < WK_MAX_IRQS ? config->wNumIRQs : WK_MAX_IRQS;
    n += config->wNumDMAs < WK_MAX_DMA_CHANNELS ? config->wNumDMAs : WK_MAX_DMA_CHANNELS;
    return n;
}

static VOID zero(PVOID p, ULONG n) { PUCHAR b = p; while (n--) *b++ = 0; }

VOID WkPnpTranslateInterrupt(const WK_CMCONFIG *config, ULONG index, BOOLEAN translated,
    PCM_PARTIAL_RESOURCE_DESCRIPTOR result)
{
    ULONG irq = config->bIRQRegisters[index];
    result->Type = CmResourceTypeInterrupt;
    result->ShareDisposition = (config->bIRQAttrib[index] & WK_FIRQD_SHARE) ? CmResourceShareShared
        : CmResourceShareDeviceExclusive;
    result->Flags = (config->bIRQAttrib[index] & WK_FIRQD_LEVEL) ? CM_RESOURCE_INTERRUPT_LEVEL_SENSITIVE
        : CM_RESOURCE_INTERRUPT_LATCHED;
    result->u.Interrupt.Level = translated ? WK_IRQL_OF(irq) : irq;
    result->u.Interrupt.Vector = irq;
    result->u.Interrupt.Affinity = 1;
}

ULONG WkPnpBuildResources(const WK_CMCONFIG *config, ULONG bus, BOOLEAN translated,
    PCM_RESOURCE_LIST list, ULONG bytes)
{
    ULONG count = resourceCount(config), need, i;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR d;
    if (!count) return 0;
    need = (ULONG)(sizeof(CM_RESOURCE_LIST) + (count - 1) * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR));
    if (!list || bytes < need) return need;
    zero(list, need);
    list->Count = 1;
    list->List[0].InterfaceType = PCIBus;
    list->List[0].BusNumber = bus;
    list->List[0].PartialResourceList.Version = 1;
    list->List[0].PartialResourceList.Revision = 1;
    list->List[0].PartialResourceList.Count = count;
    d = list->List[0].PartialResourceList.PartialDescriptors;
    for (i = 0; i < config->wNumMemWindows && i < WK_MAX_MEM_REGISTERS; ++i) {
        if (!config->dMemLength[i]) continue;
        d->Type = CmResourceTypeMemory;
        d->ShareDisposition = CmResourceShareDeviceExclusive;
        d->Flags = CM_RESOURCE_MEMORY_READ_WRITE |
            ((config->wMemAttrib[i] & WK_FMD_PREF) ? CM_RESOURCE_MEMORY_PREFETCHABLE : 0);
        d->u.Memory.Start.LowPart = config->dMemBase[i];
        d->u.Memory.Start.HighPart = 0;
        d->u.Memory.Length = config->dMemLength[i];
        ++d;
    }
    for (i = 0; i < config->wNumIOPorts && i < WK_MAX_IO_PORTS; ++i) {
        if (!config->wIOPortLength[i]) continue;
        d->Type = CmResourceTypePort;
        d->ShareDisposition = CmResourceShareDeviceExclusive;
        d->Flags = CM_RESOURCE_PORT_IO;
        d->u.Port.Start.LowPart = config->wIOPortBase[i];
        d->u.Port.Start.HighPart = 0;
        d->u.Port.Length = config->wIOPortLength[i];
        ++d;
    }
    for (i = 0; i < config->wNumIRQs && i < WK_MAX_IRQS; ++i) {
        WkPnpTranslateInterrupt(config, i, translated, d);
        ++d;
    }
    for (i = 0; i < config->wNumDMAs && i < WK_MAX_DMA_CHANNELS; ++i) {
        d->Type = CmResourceTypeDma;
        d->ShareDisposition = CmResourceShareDeviceExclusive;
        d->Flags = 0;
        d->u.Dma.Channel = config->bDMALst[i];
        d->u.Dma.Port = 0;
        ++d;
    }
    return need;
}

ULONG WkPnpBuildRequirements(const WK_CMCONFIG *config, ULONG bus, ULONG slot,
    PIO_RESOURCE_REQUIREMENTS_LIST list, ULONG bytes)
{
    ULONG count = resourceCount(config), need, i;
    PIO_RESOURCE_DESCRIPTOR d;
    need = (ULONG)(sizeof(IO_RESOURCE_REQUIREMENTS_LIST) +
        (count ? count - 1 : 0) * sizeof(IO_RESOURCE_DESCRIPTOR));
    if (!list || bytes < need) return need;
    zero(list, need);
    list->ListSize = need;
    list->InterfaceType = PCIBus;
    list->BusNumber = bus;
    list->SlotNumber = slot;
    list->AlternativeLists = 1;
    list->List[0].Version = 1;
    list->List[0].Revision = 1;
    list->List[0].Count = count;
    d = list->List[0].Descriptors;
    /* The configuration CONFIGMG gave is the only one: each range is fixed. */
    for (i = 0; i < config->wNumMemWindows && i < WK_MAX_MEM_REGISTERS; ++i) {
        if (!config->dMemLength[i]) continue;
        d->Type = CmResourceTypeMemory;
        d->ShareDisposition = CmResourceShareDeviceExclusive;
        d->Flags = CM_RESOURCE_MEMORY_READ_WRITE;
        d->u.Memory.Length = config->dMemLength[i];
        d->u.Memory.Alignment = 1;
        d->u.Memory.MinimumAddress.LowPart = config->dMemBase[i];
        d->u.Memory.MaximumAddress.LowPart = config->dMemBase[i] + config->dMemLength[i] - 1;
        ++d;
    }
    for (i = 0; i < config->wNumIOPorts && i < WK_MAX_IO_PORTS; ++i) {
        if (!config->wIOPortLength[i]) continue;
        d->Type = CmResourceTypePort;
        d->ShareDisposition = CmResourceShareDeviceExclusive;
        d->Flags = CM_RESOURCE_PORT_IO;
        d->u.Port.Length = config->wIOPortLength[i];
        d->u.Port.Alignment = 1;
        d->u.Port.MinimumAddress.LowPart = config->wIOPortBase[i];
        d->u.Port.MaximumAddress.LowPart = (ULONG)config->wIOPortBase[i] + config->wIOPortLength[i] - 1;
        ++d;
    }
    for (i = 0; i < config->wNumIRQs && i < WK_MAX_IRQS; ++i) {
        d->Type = CmResourceTypeInterrupt;
        d->ShareDisposition = (config->bIRQAttrib[i] & WK_FIRQD_SHARE) ? CmResourceShareShared
            : CmResourceShareDeviceExclusive;
        d->Flags = (config->bIRQAttrib[i] & WK_FIRQD_LEVEL) ? CM_RESOURCE_INTERRUPT_LEVEL_SENSITIVE
            : CM_RESOURCE_INTERRUPT_LATCHED;
        d->u.Interrupt.MinimumVector = d->u.Interrupt.MaximumVector = config->bIRQRegisters[i];
        ++d;
    }
    for (i = 0; i < config->wNumDMAs && i < WK_MAX_DMA_CHANNELS; ++i) {
        d->Type = CmResourceTypeDma;
        d->ShareDisposition = CmResourceShareDeviceExclusive;
        d->u.Dma.MinimumChannel = d->u.Dma.MaximumChannel = config->bDMALst[i];
        ++d;
    }
    return need;
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int hexValue(int c)
{
    c = lower(c);
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* The hexadecimal value after "key" in the instance part, or -1. */
static LONG field(const char *instance, const char *key)
{
    const char *p;
    for (p = instance; *p; ++p) {
        const char *a = p, *k = key;
        while (*k && lower(*a) == lower(*k)) ++a, ++k;
        if (!*k && (p == instance || p[-1] == '&' || p[-1] == '\\')) {
            LONG value = 0;
            int digits = 0;
            while (hexValue(*a) >= 0 && digits < 8) { value = value * 16 + hexValue(*a++); ++digits; }
            return digits ? value : -1;
        }
    }
    return -1;
}

static const char *pciInstance(const char *id)
{
    const char *instance = NULL, *p;
    if (!id || lower(id[0]) != 'p' || lower(id[1]) != 'c' || lower(id[2]) != 'i' || id[3] != '\\') return NULL;
    for (p = id + 4; *p; ++p) {
        if (*p != '\\') continue;
        if (instance) return NULL;
        instance = p + 1;
    }
    return instance;
}

BOOLEAN WkPnpParsePciInstance(const char *id, PULONG bus, PULONG device, PULONG function)
{
    const char *instance = pciInstance(id);
    LONG b, d, f;
    if (!instance) return FALSE;
    b = field(instance, "BUS_");
    d = field(instance, "DEV_");
    f = field(instance, "FUNC_");
    if (b < 0 || b > 255 || d < 0 || d > 31 || f < 0 || f > 7) return FALSE;
    *bus = (ULONG)b;
    *device = (ULONG)d;
    *function = (ULONG)f;
    return TRUE;
}

BOOLEAN WkPnpParsePciPath(const char *id, PULONG path, ULONG capacity, PULONG count)
{
    const char *p = pciInstance(id);
    ULONG n = 0;
    *count = 0;
    if (!p) return FALSE;
    while (*p) {
        int high, low;
        if (n >= capacity || n >= WK_PNP_PCI_PATH_MAX) return FALSE;
        high = hexValue(*p++);
        low = hexValue(*p);
        if (high < 0 || low < 0) return FALSE;
        path[n++] = (ULONG)(high * 16 + low);
        ++p;
    }
    if (n < 2) return FALSE;
    *count = n;
    return TRUE;
}

static LONG pciIdWord(const char **id, const char *key)
{
    const char *p = *id;
    LONG word = 0;
    int i;
    while (*key) {
        if (lower(*p++) != lower(*key++)) return -1;
    }
    for (i = 0; i < 4; ++i) {
        int digit = hexValue(*p++);
        if (digit < 0) return -1;
        word = word * 16 + digit;
    }
    *id = p;
    return word;
}

BOOLEAN WkPnpParsePciHardwareId(const char *id, PULONG vendor, PULONG device)
{
    LONG v = pciIdWord(&id, "PCI\\VEN_"), d;
    if (v < 0) return FALSE;
    d = pciIdWord(&id, "&DEV_");
    if (d < 0 || (*id != '&' && *id != '\\')) return FALSE;
    *vendor = (ULONG)v;
    *device = (ULONG)d;
    return TRUE;
}

typedef struct {
    PWSTR Buffer;
    ULONG Chars, Used;
} WK_IDS;

static VOID add(WK_IDS *ids, char c)
{
    if (ids->Buffer && ids->Used < ids->Chars) ids->Buffer[ids->Used] = (WCHAR)c;
    ++ids->Used;
}

static VOID addText(WK_IDS *ids, const char *text) { while (*text) add(ids, *text++); }

static VOID addHex(WK_IDS *ids, ULONG value, int digits)
{
    while (digits--) add(ids, "0123456789ABCDEF"[(value >> (digits * 4)) & 15]);
}

ULONG WkPnpPciIds(const UCHAR *config, BOOLEAN hardware, PWSTR buffer, ULONG chars)
{
    WK_IDS ids;
    ULONG vendor = config[0] | (config[1] << 8), device = config[2] | (config[3] << 8);
    ULONG revision = config[8], programming = config[9], subclass = config[10], base = config[11];
    ULONG subsystem = (config[0x2c] | (config[0x2d] << 8)) | ((ULONG)(config[0x2e] | (config[0x2f] << 8)) << 16);
    BOOLEAN hasSubsystem = (config[0x0e] & 0x7f) == 0;
    int i;
    ids.Buffer = buffer;
    ids.Chars = chars;
    ids.Used = 0;
    for (i = 0; i < (hardware ? 4 : 7); ++i) {
        BOOLEAN vendorPart = hardware || i < 5, devicePart = hardware || i < 2;
        addText(&ids, "PCI\\");
        if (vendorPart) { addText(&ids, "VEN_"); addHex(&ids, vendor, 4); }
        if (devicePart) { addText(&ids, "&DEV_"); addHex(&ids, device, 4); }
        if (hardware) {
            if (i < 2 && hasSubsystem) {
                addText(&ids, "&SUBSYS_");
                addHex(&ids, subsystem >> 16, 4);
                addHex(&ids, subsystem & 0xffff, 4);
            }
            if (i == 0) { addText(&ids, "&REV_"); addHex(&ids, revision, 2); }
            if (i >= 2) {
                addText(&ids, "&CC_");
                addHex(&ids, base, 2);
                addHex(&ids, subclass, 2);
                if (i == 2) addHex(&ids, programming, 2);
            }
        } else {
            if (i == 0) { addText(&ids, "&REV_"); addHex(&ids, revision, 2); }
            if (i == 2 || i == 3 || i == 5 || i == 6) {
                addText(&ids, i >= 5 ? "CC_" : "&CC_");
                addHex(&ids, base, 2);
                addHex(&ids, subclass, 2);
                if (i == 2 || i == 5) addHex(&ids, programming, 2);
            }
        }
        add(&ids, 0);
    }
    add(&ids, 0);
    return ids.Used;
}

/* DEVICE\PREFIXINSTANCE, prefix a narrow text written as it is (NULL for
 * none), the two ids upper case with what CONFIGMG does not take as '_'. */
static BOOLEAN devnodeId(PCWSTR deviceId, const char *prefix, PCWSTR instanceId, PSTR out, ULONG bytes)
{
    ULONG n = 0;
    PCWSTR parts[2];
    int part;
    parts[0] = deviceId;
    parts[1] = instanceId;
    for (part = 0; part < 2; ++part) {
        PCWSTR p = parts[part];
        if (!p) return FALSE;
        if (part) {
            if (n + 1 >= bytes) return FALSE;
            out[n++] = '\\';
            for (; prefix && *prefix; ++prefix) {
                if (n + 1 >= bytes) return FALSE;
                out[n++] = *prefix;
            }
        }
        for (; *p; ++p) {
            WCHAR c = *p;
            if (n + 1 >= bytes) return FALSE;
            if (c >= 'a' && c <= 'z') c = (WCHAR)(c - 32);
            /* An instance id may not add a level, and CONFIGMG's ids are
             * printable ASCII without spaces or commas. */
            if (c <= ' ' || c > '~' || c == ',' || (part && c == '\\')) c = '_';
            out[n++] = (char)c;
        }
    }
    out[n] = 0;
    return n > 0;
}

BOOLEAN WkPnpDevnodeId(PCWSTR deviceId, PCWSTR instanceId, PSTR out, ULONG bytes)
{
    return devnodeId(deviceId, NULL, instanceId, out, bytes);
}

ULONG WkPnpIdHash(const char *text)
{
    ULONG h = 2166136261UL;
    for (; text && *text; ++text) {
        char c = *text;
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        h ^= (UCHAR)c;
        h *= 16777619UL;
    }
    return h & 0xffffffffUL;
}

BOOLEAN WkPnpChildDevnodeId(PCWSTR deviceId, PCWSTR instanceId, const char *parentId, PSTR out, ULONG bytes)
{
    char prefix[10];
    ULONG h;
    int i;
    if (!parentId) return devnodeId(deviceId, NULL, instanceId, out, bytes);
    h = WkPnpIdHash(parentId);
    for (i = 0; i < 8; ++i) prefix[i] = "0123456789ABCDEF"[(h >> ((7 - i) * 4)) & 15];
    prefix[8] = '&';
    prefix[9] = 0;
    return devnodeId(deviceId, prefix, instanceId, out, bytes);
}

BOOLEAN WkPnpMultiToComma(PCWSTR multi, PSTR out, ULONG bytes)
{
    ULONG n = 0;
    if (!bytes) return FALSE;
    while (multi && *multi) {
        if (n) {
            if (n + 1 >= bytes) return FALSE;
            out[n++] = ',';
        }
        for (; *multi; ++multi) {
            if (n + 1 >= bytes) return FALSE;
            out[n++] = *multi < 128 ? (char)*multi : '?';
        }
        ++multi;
    }
    out[n] = 0;
    return TRUE;
}

ULONG WkPnpMultiLength(PCWSTR multi)
{
    ULONG n = 0;
    if (!multi) return 0;
    while (multi[n] || multi[n + 1]) ++n;
    return n + 2;
}
