/* WKRRA.SYS, WKRRB.SYS and WKRRC.SYS: what IoReportResourceUsage and
 * IoReportResourceForDetection answer (design record 0064). One source, three
 * images that stay loaded, started in the order A, B, C; each makes its calls
 * in DriverEntry, so that B and C meet the claims A and B left:
 *
 *   WK_RR_ROLE 1   WKRRA.SYS   claims, replaces, releases, system resources
 *   WK_RR_ROLE 2   WKRRB.SYS   meets A's claims; fails a replace; detects
 *   WK_RR_ROLE 3   WKRRC.SYS   meets what B left behind
 *   WK_RR_ROLE 4   WKRRD.SYS   a survey that claims nothing: detection of each interrupt,
 *                  DMA channel and range the others use, so that a machine's own
 *                  use of them shows (run first)
 *
 * Every call writes one line, "RR <role><id> <status> <conflict>", to
 * DbgPrint and to the file C:\RRES.TXT (when a file can be written), so that
 * the same image is read on Windows XP (the contract) and on WINWDM.386.
 * The image is an ordinary x86 driver and runs on both. It has no
 * DriverUnload, so that its devices and its claims stay while the next one
 * loads.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

#ifndef WK_RR_ROLE
#define WK_RR_ROLE 1
#endif

/* The interrupt the claims use: one a guest's own devices leave free (WKRRD.SYS shows which). */
#ifndef WK_RR_IRQ
#define WK_RR_IRQ 9
#endif
#define PORT_BASE 0x0700UL
#define MEM_BASE  0xB0000000UL

typedef struct {
    CM_RESOURCE_LIST Cm;
    CM_PARTIAL_RESOURCE_DESCRIPTOR More[3];
} LIST;

static HANDLE logFile;
static PDEVICE_OBJECT device, device2;
static PDRIVER_OBJECT self;

static VOID note(const char *role, const char *id, NTSTATUS status, int conflict)
{
    char line[96];
    IO_STATUS_BLOCK iosb;
    ULONG n = 0;
    int i;
    static const char hex[] = "0123456789ABCDEF";
    line[n++] = 'R'; line[n++] = 'R'; line[n++] = ' ';
    while (*role) line[n++] = *role++;
    while (*id) line[n++] = *id++;
    line[n++] = ' ';
    for (i = 28; i >= 0; i -= 4) line[n++] = hex[((ULONG)status >> i) & 15];
    line[n++] = ' ';
    line[n++] = conflict < 0 ? '-' : (char)('0' + conflict);
    line[n++] = '\r'; line[n++] = '\n'; line[n] = 0;
    DbgPrint("%s", line);
    if (logFile) ZwWriteFile(logFile, NULL, NULL, NULL, &iosb, line, n, NULL, NULL);
}

static VOID openLog(VOID)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK iosb;
    RtlInitUnicodeString(&name, L"\\??\\C:\\RRES.TXT");
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(ZwCreateFile(&logFile, FILE_APPEND_DATA | SYNCHRONIZE, &attributes, &iosb, NULL,
        FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OPEN_IF, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0)))
        logFile = NULL;
}

/* One resource: kind 'p' port, 'm' memory, 'i' interrupt, 'd' DMA. */
static VOID put(CM_PARTIAL_RESOURCE_DESCRIPTOR *d, char kind, ULONG start, ULONG length, UCHAR share)
{
    RtlZeroMemory(d, sizeof(*d));
    d->ShareDisposition = share;
    switch (kind) {
    case 'p':
        d->Type = CmResourceTypePort; d->Flags = CM_RESOURCE_PORT_IO;
        d->u.Port.Start.QuadPart = start; d->u.Port.Length = length;
        break;
    case 'm':
        d->Type = CmResourceTypeMemory; d->Flags = CM_RESOURCE_MEMORY_READ_WRITE;
        d->u.Memory.Start.QuadPart = start; d->u.Memory.Length = length;
        break;
    case 'i':
        d->Type = CmResourceTypeInterrupt; d->Flags = CM_RESOURCE_INTERRUPT_LEVEL_SENSITIVE;
        d->u.Interrupt.Level = start; d->u.Interrupt.Vector = start; d->u.Interrupt.Affinity = 1;
        break;
    case 'd':
        d->Type = CmResourceTypeDma;
        d->u.Dma.Channel = start; d->u.Dma.Port = 0;
        break;
    }
}

/* A list of one to four resources of one bus. */
static ULONG build(LIST *list, int count, const char *kinds, const ULONG *start, const ULONG *length, const UCHAR *share)
{
    int i;
    RtlZeroMemory(list, sizeof(*list));
    list->Cm.Count = 1;
    list->Cm.List[0].InterfaceType = Isa;
    list->Cm.List[0].BusNumber = 0;
    list->Cm.List[0].PartialResourceList.Version = 1;
    list->Cm.List[0].PartialResourceList.Revision = 1;
    list->Cm.List[0].PartialResourceList.Count = count;
    for (i = 0; i < count; ++i)
        put(&list->Cm.List[0].PartialResourceList.PartialDescriptors[i], kinds[i], start[i], length[i], share[i]);
    return sizeof(CM_RESOURCE_LIST) + (count > 1 ? (count - 1) * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR) : 0);
}

#define ROLE_NAME (WK_RR_ROLE == 1 ? "A" : WK_RR_ROLE == 2 ? "B" : WK_RR_ROLE == 3 ? "C" : "D")

/* IoReportResourceUsage for the driver (use 0) or its device (use 1), or a release (count 0). */
static NTSTATUS usage(const char *id, int forDevice, int count, const char *kinds, const ULONG *start,
    const ULONG *length, const UCHAR *share, BOOLEAN override)
{
    LIST list;
    ULONG size = 0;
    BOOLEAN conflict = 0xCC;
    NTSTATUS status;
    if (count) size = build(&list, count, kinds, start, length, share);
    status = IoReportResourceUsage(NULL, self, forDevice || !count ? NULL : &list.Cm, forDevice || !count ? 0 : size,
        device, forDevice && count ? &list.Cm : NULL, forDevice && count ? size : 0, override, &conflict);
    note(ROLE_NAME, id, status, conflict == 0xCC ? -1 : (int)conflict);
    return status;
}

static NTSTATUS detect(const char *id, int count, const char *kinds, const ULONG *start, const ULONG *length,
    const UCHAR *share)
{
    LIST list;
    ULONG size = 0;
    BOOLEAN conflict = 0xCC;
    NTSTATUS status;
    if (count) size = build(&list, count, kinds, start, length, share);
    status = IoReportResourceForDetection(self, count ? &list.Cm : NULL, count ? size : 0, NULL, NULL, 0, &conflict);
    note(ROLE_NAME, id, status, conflict == 0xCC ? -1 : (int)conflict);
    return status;
}

#define X CmResourceShareDeviceExclusive
#define D CmResourceShareDriverExclusive
#define S CmResourceShareShared

static VOID roleA(VOID)
{
    ULONG s[4], l[4];
    UCHAR h[4];
    s[0] = PORT_BASE; l[0] = 8; h[0] = X;
    usage("01", 0, 1, "p", s, l, h, FALSE);             /* a claim */
    s[0] = PORT_BASE + 0x10;
    usage("02", 0, 1, "p", s, l, h, FALSE);             /* a new list replaces the first */
    s[0] = PORT_BASE + 0x10;
    usage("03", 1, 1, "p", s, l, h, FALSE);             /* the device's list, the same range, the same owner */
    usage("04", 0, 0, "", s, l, h, FALSE);              /* release */
    /* The system's own resources, each alone, never overridden. */
    s[0] = 0x60; l[0] = 1; usage("10", 0, 1, "p", s, l, h, FALSE);   /* keyboard port */
    s[0] = 0x20; l[0] = 2; usage("11", 0, 1, "p", s, l, h, FALSE);   /* interrupt controller */
    s[0] = 1; l[0] = 1; h[0] = X; usage("12", 0, 1, "i", s, l, h, FALSE);  /* keyboard interrupt */
    s[0] = 2; usage("13", 0, 1, "d", s, l, h, FALSE);                 /* floppy channel */
    s[0] = 0xA0000UL; l[0] = 0x1000; usage("14", 0, 1, "m", s, l, h, FALSE); /* video memory */
    s[0] = 0x60; l[0] = 1; usage("15", 0, 1, "p", s, l, h, TRUE);    /* the keyboard port, overridden */
    usage("16", 0, 0, "", s, l, h, FALSE);
    /* What B and C meet. */
    s[0] = PORT_BASE + 0x10; l[0] = 8; h[0] = X;
    s[1] = PORT_BASE + 0x100; l[1] = 8; h[1] = S;
    s[2] = PORT_BASE + 0x200; l[2] = 8; h[2] = D;
    s[3] = WK_RR_IRQ; l[3] = 1; h[3] = X;
    {
        LIST list;
        BOOLEAN conflict = 0;
        NTSTATUS status;
        ULONG size;
        size = build(&list, 4, "pppi", s, l, h);
        status = IoReportResourceUsage(NULL, self, &list.Cm, size, device, NULL, 0, FALSE, &conflict);
        note("A", "20", status, conflict);
    }
    s[0] = MEM_BASE; l[0] = 0x1000; h[0] = X;
    s[1] = 5; l[1] = 1;
    usage("21", 1, 2, "md", s, l, h, FALSE);            /* the device's memory and DMA: kept beside the driver's */
}

static VOID roleB(VOID)
{
    ULONG s[4], l[4];
    UCHAR h[4];
    s[0] = PORT_BASE; l[0] = 8; h[0] = X;
    usage("01", 0, 1, "p", s, l, h, FALSE);             /* A replaced it, so it is free */
    usage("02", 0, 0, "", s, l, h, FALSE);
    s[0] = PORT_BASE + 0x10;
    usage("03", 0, 1, "p", s, l, h, FALSE);             /* A holds it */
    usage("04", 0, 1, "p", s, l, h, TRUE);              /* overridden */
    usage("05", 0, 0, "", s, l, h, FALSE);
    s[0] = PORT_BASE + 0x14; l[0] = 2;
    usage("06", 0, 1, "p", s, l, h, FALSE);             /* inside A's range */
    s[0] = PORT_BASE + 0x18; l[0] = 8;
    usage("07", 0, 1, "p", s, l, h, FALSE);             /* the first port after it: no overlap */
    usage("08", 0, 0, "", s, l, h, FALSE);
    s[0] = PORT_BASE + 0x100; l[0] = 8; h[0] = S;
    usage("10", 0, 1, "p", s, l, h, FALSE);             /* shared with A's shared claim */
    usage("11", 0, 0, "", s, l, h, FALSE);
    h[0] = X;
    usage("12", 0, 1, "p", s, l, h, FALSE);             /* exclusive against a shared claim */
    s[0] = PORT_BASE + 0x200; l[0] = 8; h[0] = D;
    usage("13", 0, 1, "p", s, l, h, FALSE);             /* driver exclusive: another driver */
    s[0] = PORT_BASE + 0x200; h[0] = S;
    usage("14", 0, 1, "p", s, l, h, FALSE);             /* shared against a driver exclusive claim */
    s[0] = WK_RR_IRQ; l[0] = 1; h[0] = X;
    usage("15", 0, 1, "i", s, l, h, FALSE);             /* A's interrupt */
    s[0] = WK_RR_IRQ; h[0] = S;
    usage("16", 0, 1, "i", s, l, h, FALSE);             /* the same, shared */
    usage("17", 0, 0, "", s, l, h, FALSE);
    s[0] = MEM_BASE; l[0] = 0x1000; h[0] = X;
    usage("18", 0, 1, "m", s, l, h, FALSE);             /* A's device memory */
    s[0] = 5; l[0] = 1; h[0] = X;
    usage("19", 0, 1, "d", s, l, h, FALSE);             /* A's device DMA channel */
    /* A report that fails keeps what the driver held before it, or not. */
    s[0] = PORT_BASE + 0x300; l[0] = 8; h[0] = X;
    usage("20", 0, 1, "p", s, l, h, FALSE);             /* B's own claim */
    s[0] = PORT_BASE + 0x10;
    usage("21", 0, 1, "p", s, l, h, FALSE);             /* fails against A: is 0x300 still held? */
    /* Detection. */
    s[0] = PORT_BASE + 0x10;
    detect("30", 1, "p", s, l, h);                      /* A's claim */
    s[0] = PORT_BASE + 0x400;
    detect("31", 1, "p", s, l, h);                      /* free */
    s[0] = PORT_BASE + 0x10;
    detect("32", 1, "p", s, l, h);                      /* A's claim again, after a free detection */
    /* A usage report for what was just detected, from the same driver, beside the driver's list. */
    s[0] = PORT_BASE + 0x400;
    usage("33", 1, 1, "p", s, l, h, FALSE);             /* for the device: the driver's list keeps 0x300 */
    detect("34", 0, "", s, l, h);                       /* release the detection */
    s[0] = PORT_BASE + 0x500;
    detect("35", 1, "p", s, l, h);                      /* left held for C */
}

static VOID roleC(VOID)
{
    ULONG s[4], l[4];
    UCHAR h[4];
    s[0] = PORT_BASE + 0x300; l[0] = 8; h[0] = X;
    usage("01", 0, 1, "p", s, l, h, FALSE);             /* what B held before its failed replace */
    s[0] = PORT_BASE + 0x400;
    usage("02", 0, 1, "p", s, l, h, FALSE);             /* what B detected and then reported for its device */
    s[0] = PORT_BASE + 0x500;
    usage("03", 0, 1, "p", s, l, h, FALSE);             /* what B left claimed for detection */
    s[0] = PORT_BASE + 0x500;
    detect("04", 1, "p", s, l, h);
    s[0] = PORT_BASE + 0x10;
    usage("05", 0, 1, "p", s, l, h, FALSE);             /* A's, once more */
}

static VOID roleD(VOID)
{
    ULONG s[1], l[1];
    UCHAR h[1];
    char id[4];
    int i;
    h[0] = X; l[0] = 1;
    for (i = 0; i < 16; ++i) {
        s[0] = i; id[0] = '0'; id[1] = (char)('0' + i / 10); id[2] = (char)('0' + i % 10); id[3] = 0;
        id[0] = 'I'; detect(id, 1, "i", s, l, h);
        detect(id, 0, "", s, l, h);
    }
    for (i = 0; i < 8; ++i) {
        s[0] = i; id[0] = 'M'; id[1] = '0'; id[2] = (char)('0' + i); id[3] = 0;
        detect(id, 1, "d", s, l, h);
        detect(id, 0, "", s, l, h);
    }
    for (i = 0; i < 6; ++i) {
        s[0] = PORT_BASE + 0x100UL * i; l[0] = 0x20; id[0] = 'P'; id[1] = '0'; id[2] = (char)('0' + i); id[3] = 0;
        detect(id, 1, "p", s, l, h);
        detect(id, 0, "", s, l, h);
    }
    s[0] = MEM_BASE; l[0] = 0x1000; detect("MEM", 1, "m", s, l, h);
    detect("MEM", 0, "", s, l, h);
}

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT d, PIRP irp)
{
    (void)d;
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    NTSTATUS status;
    int i;
    (void)registry;
    self = driver;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatch;
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device2);
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    openLog();
#if WK_RR_ROLE == 1
    roleA();
#elif WK_RR_ROLE == 2
    roleB();
#elif WK_RR_ROLE == 3
    roleC();
#else
    roleD();
#endif
    if (logFile) { ZwClose(logFile); logFile = NULL; }
    return STATUS_SUCCESS;
}
