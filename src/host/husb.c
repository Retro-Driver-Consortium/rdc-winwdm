/* Bridge from the driver host to WINUSB's NT client interface (first stage).
 *
 * WINUSB (WINUSBNT.SYS, a separate package) drives the USB host controllers
 * of NT 3.1 - 4.0 and exposes every device it enumerates through
 * \Device\WinUsbDev with a table of functions (winusbcli.h, interface
 * version 3: Register, GetInfo, GetDescriptor, Control, Transfer, Submit,
 * Cancel, Abort). This stage registers the host as a WINUSB client, keeps
 * the list of present devices, reads each device descriptor through the
 * bridge and reports which hosted drivers' INF hardware IDs
 * (USB\VID_xxxx&PID_yyyy, USB\CLASS_xx) match.
 *
 * Second stage: for a match the host makes a USB physical device object
 * (hpnp.c, WhPnpStartUsb) and starts the hosted driver's stack on it; the
 * driver's URBs (IOCTL_INTERNAL_USB_SUBMIT_URB) become bridge calls here:
 * descriptors, configuration and interface selection (with pipe handles),
 * standard / class / vendor control requests, feature and status requests on
 * endpoint 0 through Control (at PASSIVE_LEVEL, from a worker when the URB
 * comes at a higher level), bulk and interrupt transfers through Submit
 * (asynchronous, cancellable), abort and reset of pipes, and isochronous
 * transfers through SubmitIso when WINUSB has it (client interface 4).
 *
 * The WINUSB client layouts are in husb_bridge.h. */
#ifdef WK_HUSB_TEST
#include "../qa/usb_bridge_host/bridge.h"
#else
#include "host.h"
#include "htree.h"
#endif
#include "husb_bridge.h"

/* What HOSTCTL usb receives for each device (WH_IOCTL_USB). */
typedef struct {
    ULONG Id;
    USHORT Vid, Pid, BcdDevice, BcdUsb;
    UCHAR Class, SubClass, Protocol, Speed;
    UCHAR NumInterfaces, MaxPacket0, Configurations, DescriptorStatus;   /* 0: descriptor read through the bridge */
    ULONG DeviceStatus;                                                    /* GET_STATUS(device), or ~0 */
    char Product[48];
    char Match[64];                                                        /* hosted service whose INF lists the device */
} WH_USB_DEVICE;

#define WH_USB_MAX 16
const WINUSB_DEV_IF *WhUsbInterface;
BOOLEAN WhUsbIso;                         /* WINUSB has SubmitIso (version 4) */
static PFILE_OBJECT usbFile;
static BOOLEAN usbRegistered, functionsRegistered, usbClosing, functionsClosing, bridgeInitialized;
/* Function shutdown leaves the legacy registration and its traffic live. */
static struct {
    ULONG Calls, Transfers;
    KEVENT CallsIdle, TransfersIdle;
} usbUsers[2];
static KEVENT usbWorkIdle;
/* This guard spans passive-level I/O and provider calls. NT 3.1 rejects
 * a level-zero KMUTEX even against the thread's initial level of zero.
 * A synchronization event serializes callers without changing IRQL. */
static KEVENT usbRegistrationLock;
static WH_USB_DEVICE usbDevices[WH_USB_MAX];
/* Kept out of WH_USB_DEVICE, whose layout is part of HOSTCTL's interface. */
static ULONG usbGeneration[WH_USB_MAX], nextGeneration;
static ULONG usbCount;
static KSPIN_LOCK usbLock;

typedef struct WH_USB_MATCH {
    struct WH_USB_MATCH *Next;
    WCHAR Id[44];
} WH_USB_MATCH;

typedef struct {
    UC_FUNCTION_INFO Info[2];
    UCHAR Arrived;
    BOOLEAN Started;
} WH_USB_ATTACHMENT;

static WH_USB_MATCH *videoMatches;
static WH_USB_ATTACHMENT usbAttachments[WH_USB_MAX];

static void appendId(PWCHAR *next, PCWSTR id)
{
    while (*id) *(*next)++ = *id++;
    *(*next)++ = 0;
    **next = 0;
}

/* The same ranked IDs are used for the callback's match and for PnP. */
void WhUsbBuildIds(const UC_DEVINFO *dev, const UC_FUNCTION_ID *iad,
                   PWCHAR hardware, PWCHAR compatible)
{
    WCHAR id[44], base[24];
    UCHAR cls = iad ? iad->Class : dev->Class;
    UCHAR sub = iad ? iad->SubClass : dev->SubClass;
    UCHAR proto = iad ? iad->Protocol : dev->Protocol;
    WhWcsCopy(base, L"USB\\VID_", 24);
    WhWcsAppendHex(base, dev->Vid, 4, 24);
    WhWcsAppend(base, L"&PID_", 24);
    WhWcsAppendHex(base, dev->Pid, 4, 24);
    WhWcsCopy(id, base, 44);
    WhWcsAppend(id, L"&REV_", 44);
    WhWcsAppendHex(id, dev->BcdDevice, 4, 44);
    if (iad) {
        WhWcsAppend(id, L"&MI_", 44);
        WhWcsAppendHex(id, iad->FirstInterface, 2, 44);
    }
    appendId(&hardware, id);
    WhWcsCopy(id, base, 44);
    if (iad) {
        WhWcsAppend(id, L"&MI_", 44);
        WhWcsAppendHex(id, iad->FirstInterface, 2, 44);
    }
    appendId(&hardware, id);
    WhWcsCopy(base, L"USB\\Class_", 24);
    WhWcsAppendHex(base, cls, 2, 24);
    WhWcsCopy(id, base, 44);
    WhWcsAppend(id, L"&SubClass_", 44);
    WhWcsAppendHex(id, sub, 2, 44);
    {
        WCHAR triplet[44];
        WhWcsCopy(triplet, id, 44);
        WhWcsAppend(triplet, L"&Prot_", 44);
        WhWcsAppendHex(triplet, proto, 2, 44);
        appendId(&compatible, triplet);
    }
    appendId(&compatible, id);
    appendId(&compatible, base);
}

static BOOLEAN idEqual(PCWSTR a, PCWSTR b)
{
    for (;;) {
        WCHAR x = *a++, y = *b++;
        if (x >= 'a' && x <= 'z') x -= 'a' - 'A';
        if (y >= 'a' && y <= 'z') y -= 'a' - 'A';
        if (x != y) return FALSE;
        if (!x) return TRUE;
    }
}

static void freeMatches(WH_USB_MATCH *list)
{
    while (list) {
        WH_USB_MATCH *next = list->Next;
        WhFree(list);
        list = next;
    }
}

/* Resolve the registry's function/filter choice before a WINUSB callback.
 * The callback sees a single immutable snapshot, even during host reload. */
static void refreshMatches(void)
{
    WH_USB_MATCH *list = NULL, *previous;
    WH_DRIVER *driver;
    KIRQL old;
    for (driver = WhDrivers; driver; driver = driver->Next) {
        PCWSTR id;
        if (!driver->CanAdd) continue;
        for (id = driver->HardwareIds; id && *id; id += WhWcsLen(id) + 1) {
            WH_USB_MATCH *entry;
            ULONG n = WhWcsLen(id);
            if (n < 12 || n >= 44 ||
                !((id[0] == 'U' || id[0] == 'u') && (id[1] == 'S' || id[1] == 's') &&
                  (id[2] == 'B' || id[2] == 'b') && id[3] == '\\') ||
                !WhDriverIsFunction(driver, id)) continue;
            entry = WhAlloc(NonPagedPool, sizeof(*entry));
            if (!entry) {
                freeMatches(list);
                WhLog("host: WINUSB function match view allocation failed\n");
                return;
            }
            WhCopy(entry->Id, id, (n + 1) * sizeof(WCHAR));
            entry->Next = list;
            list = entry;
        }
    }
    KeAcquireSpinLock(&usbLock, &old);
    previous = videoMatches;
    videoMatches = list;
    KeReleaseSpinLock(&usbLock, old);
    freeMatches(previous);
}

/* The release of registration: a deferred start phase parked on it (the
 * retry's zero-time try found it busy) runs again. */
static void registrationRelease(void)
{
    KeSetEvent(&usbRegistrationLock, IO_NO_INCREMENT, FALSE);
    WhDeferredRelease(WH_WAIT_REGISTRATION);
}

NTSTATUS WhUsbRefreshMatchesFor(PLARGE_INTEGER timeout)
{
    if (WhWaitForSingleObject(&usbRegistrationLock, Executive, KernelMode, FALSE, timeout) != STATUS_SUCCESS)
        return STATUS_TIMEOUT;
    if (functionsRegistered) refreshMatches();
    registrationRelease();
    return STATUS_SUCCESS;
}

void WhUsbRefreshMatches(void)
{
    WhUsbRefreshMatchesFor(NULL);
}

BOOLEAN WhUsbAcquire(WH_USBDEV *u, BOOLEAN function)
{
    KIRQL old;
    BOOLEAN open;
    KeAcquireSpinLock(&usbLock, &old);
    open = WhUsbInterface && !usbClosing && (!u || !u->Gone) && (!function || !functionsClosing);
    if (open && !usbUsers[function].Calls++) KeResetEvent(&usbUsers[function].CallsIdle);
    KeReleaseSpinLock(&usbLock, old);
    return open;
}

void WhUsbRelease(BOOLEAN function)
{
    KIRQL old;
    KeAcquireSpinLock(&usbLock, &old);
    if (!--usbUsers[function].Calls) KeSetEvent(&usbUsers[function].CallsIdle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&usbLock, old);
}

/* The caller already holds a call reference. Unregister can drain these
 * transfers once Submit and Cancel can no longer enter the provider. */
void WhUsbTransferStart(BOOLEAN function)
{
    KIRQL old;
    KeAcquireSpinLock(&usbLock, &old);
    if (!usbUsers[function].Transfers++) KeResetEvent(&usbUsers[function].TransfersIdle);
    KeReleaseSpinLock(&usbLock, old);
}

void WhUsbTransferDone(BOOLEAN function)
{
    KIRQL old;
    KeAcquireSpinLock(&usbLock, &old);
    if (!--usbUsers[function].Transfers) KeSetEvent(&usbUsers[function].TransfersIdle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&usbLock, old);
}

void WhUsbInitFunction(WH_USBDEV *u, const UC_FUNCTION_INFO *function)
{
    u->Function = function->Token;
    u->InterfaceCount = function->Iad.InterfaceCount;
    KeInitializeEvent(&u->SubmissionsIdle, NotificationEvent, TRUE);
}

static void hex4(char *out, ULONG v)
{
    static const char digits[] = "0123456789ABCDEF";
    int i;
    for (i = 3; i >= 0; --i) { out[i] = digits[v & 15]; v >>= 4; }
}

/* Hosted drivers whose HardwareIds contain USB\VID_vvvv&PID_pppp or USB\CLASS_cc. */
static void matchDriver(WH_USB_DEVICE *d)
{
    char vidpid[] = "USB\\VID_0000&PID_0000", cls[] = "USB\\CLASS_00";
    WH_DRIVER *driver;
    hex4(vidpid + 8, d->Vid);
    hex4(vidpid + 17, d->Pid);
    cls[10] = "0123456789ABCDEF"[d->Class >> 4];
    cls[11] = "0123456789ABCDEF"[d->Class & 15];
    for (driver = WhDrivers; driver; driver = driver->Next) {
        PWCHAR p = driver->HardwareIds;
        if (!p) continue;
        for (; *p; p += WhWcsLen(p) + 1) {
            ULONG i;
            BOOLEAN a = TRUE, b = TRUE;
            for (i = 0; vidpid[i] && p[i]; ++i) if (p[i] != (WCHAR)vidpid[i]) { a = FALSE; break; }
            if (vidpid[i]) a = FALSE;
            for (i = 0; cls[i] && p[i]; ++i) if (p[i] != (WCHAR)cls[i]) { b = FALSE; break; }
            if (cls[i]) b = FALSE;
            if (a || b) {
                for (i = 0; driver->Service[i] && i < sizeof(d->Match) - 1; ++i) d->Match[i] = (char)driver->Service[i];
                d->Match[i] = 0;
                return;
            }
        }
    }
}

/* ------------------------------------------------------ USB device objects */

/* The host's state of a WINUSB device that a hosted driver runs on. */
#define WH_USB_HOSTED_MAX (3 * WH_USB_MAX)
static WH_USBDEV *usbHosted[WH_USB_HOSTED_MAX];

static BOOLEAN sameAttachment(const UC_FUNCTION_TOKEN *a, const UC_FUNCTION_TOKEN *b)
{
    return a->Registration == b->Registration && a->Attachment == b->Attachment;
}

/* usbLock is held. The two function records have the same attachment key. */
static WH_USB_ATTACHMENT *findAttachment(const UC_FUNCTION_TOKEN *token)
{
    ULONG i;
    for (i = 0; i < WH_USB_MAX; ++i) {
        WH_USB_ATTACHMENT *a = &usbAttachments[i];
        ULONG side = (a->Arrived & 1) ? 0 : 1;
        if (a->Arrived && sameAttachment(&a->Info[side].Token, token)) return a;
    }
    return NULL;
}

static void markAttachmentGone(const UC_FUNCTION_TOKEN *token)
{
    ULONG i;
    WH_USB_ATTACHMENT *a = findAttachment(token);
    if (a) a->Arrived = 0;
    for (i = 0; i < WH_USB_HOSTED_MAX; ++i)
        if (usbHosted[i] && sameAttachment(&usbHosted[i]->Function, token))
            usbHosted[i]->Gone = TRUE;
}

static WH_DRIVER *driverOf(const char *service)
{
    WH_DRIVER *driver;
    for (driver = WhDrivers; driver; driver = driver->Next) {
        ULONG i;
        for (i = 0; service[i] && driver->Service[i] == (WCHAR)service[i]; ++i) ;
        if (!service[i] && !driver->Service[i]) return driver;
    }
    return NULL;
}

/* usbLock is held. Id alone is insufficient if an arrival replaced the
 * device while the worker was outside the lock reading descriptors. */
static ULONG findArrival(ULONG id, ULONG generation)
{
    ULONG i;
    for (i = 0; i < usbCount; ++i)
        if (usbDevices[i].Id == id && usbGeneration[i] == generation) break;
    return i;
}

BOOLEAN WhUsbPublish(WH_PDO *pdo, ULONG generation)
{
    WH_USBDEV *usb = pdo->Usb;
    ULONG slot;
    BOOLEAN present;
    KIRQL old;
    KeAcquireSpinLock(&usbLock, &old);
    for (slot = 0; slot < WH_USB_HOSTED_MAX && usbHosted[slot]; ++slot) ;
    if (usb->Function.Registration) {
        WH_USB_ATTACHMENT *a = findAttachment(&usb->Function);
        present = !functionsClosing && a && a->Arrived == 3 &&
                  usb->Function.FirstInterface == a->Info[usb->Function.FirstInterface != 0].Token.FirstInterface;
    } else present = !usbClosing && findArrival(usb->Id, generation) < usbCount;
    present = present && slot < WH_USB_HOSTED_MAX;
    if (present) usbHosted[slot] = usb;
    else usb->Gone = TRUE;
    KeReleaseSpinLock(&usbLock, old);
    return present;
}

static VOID NTAPI retireUsbPdo(PVOID context)
{
    WH_USBDEV *usb = context;
    WH_PDO *pdo = usb->Pdo;
    UNICODE_STRING link;
    /* Select can have an outstanding endpoint-zero request. Its descriptor
     * copy belongs to the PDO until that request has returned. */
    KeWaitForSingleObject(&usb->Control, Executive, KernelMode, FALSE, NULL);
    WhFree(usb->Config);
    usb->Config = NULL;
    KeSetEvent(&usb->Control, IO_NO_INCREMENT, FALSE);
    RtlInitUnicodeString(&link, pdo->Link);
    IoDeleteSymbolicLink(&link);
    WhIoDeleteDevice(pdo->Self);
}

void WhUsbRetire(WH_PDO *pdo)
{
    WH_USBDEV *usb = pdo->Usb;
    KIRQL old;
    ULONG slot;
    KeAcquireSpinLock(&usbLock, &old);
    usb->Gone = TRUE;
    for (slot = 0; slot < WH_USB_HOSTED_MAX; ++slot)
        if (usbHosted[slot] == usb) usbHosted[slot] = NULL;
    KeReleaseSpinLock(&usbLock, old);
    pdo->Node = NULL;
    ExInitializeWorkItem(&usb->RetireWork, retireUsbPdo, usb);
    ExQueueWorkItem(&usb->RetireWork, DelayedWorkQueue);
}

/* The descriptor and status reads of new devices run in a system worker thread: WINUSB's
 * callbacks must not block (winusbcli.h), and a control transfer from inside one could wait
 * for the worker that called it. */
static WORK_QUEUE_ITEM usbWork;
static BOOLEAN usbWorkQueued;

/* Called under usbLock. The first producer queues the worker, which clears
 * this flag only once arrival and removal have both drained. */
static BOOLEAN claimUsbWork(void)
{
    if (usbWorkQueued) return FALSE;
    usbWorkQueued = TRUE;
    KeResetEvent(&usbWorkIdle);
    return TRUE;
}

static VOID NTAPI readDevices(PVOID context)
{
    (void)context;
    for (;;) {
        ULONG i, generation;
        WH_USB_DEVICE d;
        WH_USBDEV *gone = NULL;
        UCHAR descriptor[18];
        ULONG actual = 0;
        USHORT status = 0;
        KIRQL old;
        KeAcquireSpinLock(&usbLock, &old);
        for (i = 0; i < WH_USB_HOSTED_MAX; ++i)
            if (usbHosted[i] && usbHosted[i]->Gone) {
                gone = usbHosted[i];
                ObReferenceObjectByPointer(gone->Pdo->Self, 0, NULL, KernelMode);
                usbHosted[i] = NULL;
                break;
            }
        if (gone) {
            KeReleaseSpinLock(&usbLock, old);
            __try {
                WhPnpLock();
                __try {
                    if (gone->Pdo->Node) WhNodeDepart(gone->Pdo->Node);
                } __finally {
                    WhPnpUnlock();
                }
            } __finally {
                ObDereferenceObject(gone->Pdo->Self);
            }
            continue;
        }
        for (i = 0; i < WH_USB_MAX; ++i)
            if (usbAttachments[i].Arrived == 3 && !usbAttachments[i].Started) break;
        if (i < WH_USB_MAX) {
            UC_FUNCTION_INFO pair[2];
            WhCopy(pair, usbAttachments[i].Info, sizeof(pair));
            usbAttachments[i].Started = TRUE;
            KeReleaseSpinLock(&usbLock, old);
            if (!NT_SUCCESS(WhPnpStartUsbFunction(&pair[0])) ||
                !NT_SUCCESS(WhPnpStartUsbFunction(&pair[1]))) {
                KeAcquireSpinLock(&usbLock, &old);
                markAttachmentGone(&pair[0].Token);
                KeReleaseSpinLock(&usbLock, old);
                WhLog("host: WINUSB function PDO publication failed for attachment %u\n",
                      pair[0].Token.Attachment);
            }
            continue;
        }
        for (i = 0; i < usbCount && usbDevices[i].DescriptorStatus != 0xfd; ++i) ;
        if (i == usbCount) {
            usbWorkQueued = FALSE;
            KeSetEvent(&usbWorkIdle, IO_NO_INCREMENT, FALSE);
            KeReleaseSpinLock(&usbLock, old);
            break;
        }
        d = usbDevices[i];
        generation = usbGeneration[i];
        KeReleaseSpinLock(&usbLock, old);
        if (!WhUsbAcquire(NULL, FALSE)) continue;
        WhZero(descriptor, sizeof(descriptor));
        d.DescriptorStatus = (UCHAR)-WhUsbInterface->GetDescriptor(d.Id, 1, 0, descriptor, sizeof(descriptor), &actual);
        if (!d.DescriptorStatus && actual >= 18) {
            d.BcdUsb = (USHORT)(descriptor[2] | descriptor[3] << 8);
            d.MaxPacket0 = descriptor[7];
            d.Configurations = descriptor[17];
            if ((USHORT)(descriptor[8] | descriptor[9] << 8) != d.Vid) d.DescriptorStatus = 0xfe;
        } else if (!d.DescriptorStatus) d.DescriptorStatus = 0xff;
        d.DeviceStatus = WhUsbInterface->Control(d.Id, 0x80, 0, 0, 0, &status, 2, 1000, &actual) == 0 ? status : ~(ULONG)0;
        WhUsbRelease(FALSE);
        matchDriver(&d);
        WhLog("host: USB device %u %04x:%04x class %02x (%s), descriptor %u, bcdUSB %x%s%s\n", d.Id, d.Vid, d.Pid,
              d.Class, d.Product, d.DescriptorStatus, d.BcdUsb, d.Match[0] ? ", matches " : "", d.Match);
        KeAcquireSpinLock(&usbLock, &old);
        i = findArrival(d.Id, generation);
        if (i < usbCount) usbDevices[i] = d;
        KeReleaseSpinLock(&usbLock, old);
        if (d.Match[0]) {
            WH_DRIVER *driver = driverOf(d.Match);
            if (driver && driver->CanAdd)
                WhPnpStartUsb(driver, d.Id, d.Vid, d.Pid, d.BcdDevice, d.Class,
                              d.SubClass, d.Protocol, d.Speed, generation);
        }
    }
}

/* Called by WINUSB's worker thread at PASSIVE_LEVEL: record the device, read it later. */
static void UC_CALL arrival(void *context, const UC_DEVINFO *info)
{
    WH_USB_DEVICE d;
    BOOLEAN queue = FALSE;
    ULONG i;
    KIRQL old;
    (void)context;
    WhZero(&d, sizeof(d));
    d.Id = info->Id;
    d.Vid = info->Vid; d.Pid = info->Pid; d.BcdDevice = info->BcdDevice;
    d.Class = info->Class; d.SubClass = info->SubClass; d.Protocol = info->Protocol; d.Speed = info->Speed;
    d.NumInterfaces = info->NumInterfaces;
    d.DescriptorStatus = 0xfd;                  /* not read yet */
    d.DeviceStatus = ~(ULONG)0;
    for (i = 0; i < sizeof(d.Product) - 1 && info->Product[i]; ++i) d.Product[i] = info->Product[i];
    KeAcquireSpinLock(&usbLock, &old);
    if (!usbClosing && usbCount < WH_USB_MAX) {
        usbDevices[usbCount] = d;
        usbGeneration[usbCount++] = ++nextGeneration;
        queue = claimUsbWork();
    }
    KeReleaseSpinLock(&usbLock, old);
    if (queue) ExQueueWorkItem(&usbWork, DelayedWorkQueue);
}

static void UC_CALL removal(void *context, ULONG id)
{
    ULONG i;
    BOOLEAN queue;
    KIRQL old;
    (void)context;
    KeAcquireSpinLock(&usbLock, &old);
    for (i = 0; i < usbCount; ++i)
        if (usbDevices[i].Id == id) {
            --usbCount;
            usbDevices[i] = usbDevices[usbCount];
            usbGeneration[i] = usbGeneration[usbCount];
            break;
        }
    for (i = 0; i < WH_USB_HOSTED_MAX; ++i)
        if (usbHosted[i] && !usbHosted[i]->Function.Registration && usbHosted[i]->Id == id) usbHosted[i]->Gone = TRUE;   /* URBs fail from now on */
    queue = claimUsbWork();
    KeReleaseSpinLock(&usbLock, old);
    if (queue) ExQueueWorkItem(&usbWork, DelayedWorkQueue);
    WhLog("host: USB device %u removed\n", id);
}

static const UC_CLIENT client = { NULL, arrival, removal };

static BOOLEAN brioFunction(const UC_DEVINFO *dev, const UC_FUNCTION_ID *iad, ULONG side)
{
    return dev->Vid == 0x046d && dev->Pid == 0x094c && dev->Speed == UC_SPEED_HIGH &&
           iad->FirstInterface == side * 2 && iad->InterfaceCount == UC_FUNCTION_INTERFACES &&
           iad->Class == (side ? 1 : 0x0e) && iad->SubClass == (side ? 2 : 3) && !iad->Protocol;
}

static int UC_CALL functionInterest(void *context, const UC_DEVINFO *dev, const UC_FUNCTION_ID *video)
{
    WCHAR hardware[70], compatible[80];
    KIRQL old;
    WH_USB_MATCH *entry;
    int take = 0;
    ULONG i;
    (void)context;
    if (!brioFunction(dev, video, 0)) return 0;
    WhUsbBuildIds(dev, video, hardware, compatible);
    KeAcquireSpinLock(&usbLock, &old);
    for (i = 0; i < WH_USB_MAX && usbAttachments[i].Arrived; ++i) ;
    if (!functionsClosing && i < WH_USB_MAX) {
        for (entry = videoMatches; entry && !take; entry = entry->Next) {
            PCWSTR id;
            for (id = hardware; *id && !take; id += WhWcsLen(id) + 1) take = idEqual(id, entry->Id);
            for (id = compatible; *id && !take; id += WhWcsLen(id) + 1) take = idEqual(id, entry->Id);
        }
    }
    KeReleaseSpinLock(&usbLock, old);
    return take;
}

static void UC_CALL functionArrival(void *context, const UC_FUNCTION_INFO *info)
{
    ULONG i, side = info->Iad.FirstInterface != 0;
    WH_USB_ATTACHMENT *a;
    BOOLEAN queue = FALSE;
    KIRQL old;
    (void)context;
    if (!info->Token.Registration || !info->Token.Attachment ||
        info->Token.Attachment != info->Device.Id ||
        info->Token.FirstInterface != info->Iad.FirstInterface ||
        !brioFunction(&info->Device, &info->Iad, side)) return;
    KeAcquireSpinLock(&usbLock, &old);
    a = findAttachment(&info->Token);
    if (!a) {
        for (i = 0; i < WH_USB_MAX; ++i)
            if (!usbAttachments[i].Arrived) { a = &usbAttachments[i]; break; }
        if (a) a->Started = FALSE;
    }
    if (a && !functionsClosing && !(a->Arrived & (1 << side))) {
        a->Info[side] = *info;
        a->Arrived |= (UCHAR)(1 << side);
        if (a->Arrived == 3) queue = claimUsbWork();
    }
    KeReleaseSpinLock(&usbLock, old);
    if (queue) ExQueueWorkItem(&usbWork, DelayedWorkQueue);
    if (!a) WhLog("host: no WINUSB attachment slot for %u\n", info->Token.Attachment);
}

static void UC_CALL functionRemoval(void *context, const UC_FUNCTION_TOKEN *token)
{
    BOOLEAN queue;
    KIRQL old;
    (void)context;
    KeAcquireSpinLock(&usbLock, &old);
    markAttachmentGone(token);
    queue = claimUsbWork();
    KeReleaseSpinLock(&usbLock, old);
    if (queue) ExQueueWorkItem(&usbWork, DelayedWorkQueue);
}

static const UC_FUNCTION_CLIENT functionClient = {
    sizeof(UC_FUNCTION_CLIENT), NULL, functionInterest, functionArrival, functionRemoval
};

#define UC_HAS(table, version, slot) \
    ((table)->Version >= (version) && \
     (table)->Size >= FIELD_OFFSET(WINUSB_DEV_IF, slot) + sizeof((table)->slot) && (table)->slot)

static BOOLEAN registerBridge(const WINUSB_DEV_IF *table)
{
    int result;
    if (!table || !UC_HAS(table, 3, Register) || !UC_HAS(table, 3, Unregister) ||
        !UC_HAS(table, 3, GetInfo) || !UC_HAS(table, 3, GetDescriptor) || !UC_HAS(table, 3, Control) ||
        !UC_HAS(table, 3, Transfer) || !UC_HAS(table, 3, Claim) || !UC_HAS(table, 3, Submit) ||
        !UC_HAS(table, 3, Cancel) || !UC_HAS(table, 3, Abort)) return FALSE;
    WhUsbInterface = table;
    WhUsbIso = UC_HAS(table, 4, SubmitIso) != 0;
    result = table->Register(&client);
    WhLog("host: WINUSB client interface version %u, register -> %d\n", table->Version, result);
    if (result) {
        WhUsbInterface = NULL;
        WhUsbIso = FALSE;
        return FALSE;
    }
    usbRegistered = TRUE;
    if (!functionsClosing && WhUsbIso && UC_HAS(table, 5, RegisterFunctions) && UC_HAS(table, 5, GetFunctionDescriptor) &&
        UC_HAS(table, 5, SelectFunctionInterfaces) && UC_HAS(table, 5, FunctionControl) &&
        UC_HAS(table, 5, SubmitFunction) && UC_HAS(table, 5, QueryFunctionFrame) &&
        UC_HAS(table, 5, QueryFunctionBus) && UC_HAS(table, 5, FunctionOperation)) {
        refreshMatches();
        result = table->RegisterFunctions(UC_FUNCTION_REGISTER, &functionClient);
        WhLog("host: WINUSB function registration -> %d\n", result);
        functionsRegistered = result == 0;
        if (result) {
            /* On failure the provider has retained no function callbacks. */
            freeMatches(videoMatches);
            videoMatches = NULL;
        }
    }
    return TRUE;
}

/* The spin lock covers stack membership and admission. The event serializes
 * passive-level removals across IoDetachDevice and the drain wait. */
static KSPIN_LOCK hcLock;
static KEVENT hcIdle, hcRemoval;
/* The signed x86 IRP CurrentLocation must fit depth + 1. Leave an
 * extra stack slot for the bridge in addition to the controller itself. */
#define WH_HC_STACK_MAX 125
static PDEVICE_OBJECT hcDevice, hcTop;
#define WH_HC_FILTER_MAX (WH_HC_STACK_MAX - 1)
static PDEVICE_OBJECT hcFilters[WH_HC_FILTER_MAX];
/* Detach runs without hcLock. While it is changing the native links,
 * membership tests use the last published stack, without walking it. */
static PDEVICE_OBJECT hcMembers[WH_HC_STACK_MAX];
static ULONG hcMemberCount;
static ULONG hcRequests;
static BOOLEAN hcClosing, hcRemoving;

static void hcInit(void)
{
    KeInitializeSpinLock(&hcLock);
    KeInitializeEvent(&hcIdle, NotificationEvent, TRUE);
    KeInitializeEvent(&hcRemoval, SynchronizationEvent, TRUE);
}

static NTSTATUS hcStart(void)
{
    UNICODE_STRING name;
    PDEVICE_OBJECT device;
    WH_PDO *pdo;
    NTSTATUS status;
    KIRQL old;

    RtlInitUnicodeString(&name, L"\\Device\\WdmUsbHcd0");
    status = IoCreateDevice(WhHostDriver, sizeof(*pdo), &name, FILE_DEVICE_CONTROLLER, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    WhAdoptDevice(WhBusDriver, device);
    pdo = device->DeviceExtension;
    pdo->Tag = WH_TAG_PDO;
    pdo->Self = device;
    KeAcquireSpinLock(&hcLock, &old);
    hcDevice = device;
    hcMembers[0] = device;
    hcMemberCount = 1;
    hcClosing = FALSE;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    KeReleaseSpinLock(&hcLock, old);
    return STATUS_SUCCESS;
}

/* hcLock is held. */
static ULONG hcIndex(PDEVICE_OBJECT device)
{
    ULONG i;
    for (i = 0; i < hcMemberCount; ++i)
        if (hcMembers[i] == device) break;
    return i;
}

/* hcLock is held. The caller releases the displaced reference unlocked. */
static PDEVICE_OBJECT hcSetTop(PDEVICE_OBJECT top)
{
    PDEVICE_OBJECT previous = hcTop;
    if (top == previous) return NULL;
    if (top) ObReferenceObjectByPointer(top, 0, NULL, KernelMode);
    hcTop = top;
    return previous;
}

VOID NTAPI WhUsbRegisterHcFilter(PDEVICE_OBJECT device, PDEVICE_OBJECT filter)
{
    KIRQL old;
    PDEVICE_OBJECT top, previous = NULL;
    ULONG i, freeSlot = WH_HC_FILTER_MAX;
    BOOLEAN accepted = FALSE;

    KeAcquireSpinLock(&hcLock, &old);
    if (device && device == hcDevice && !hcClosing && !hcRemoving &&
        filter != device && hcIndex(filter) < hcMemberCount) {
        top = hcMembers[hcMemberCount - 1];
        if (top->StackSize > 0 && top->StackSize <= WH_HC_STACK_MAX) {
            for (i = 0; i < WH_HC_FILTER_MAX; ++i) {
                if (hcFilters[i] == filter) { freeSlot = i; break; }
                if (!hcFilters[i] && freeSlot == WH_HC_FILTER_MAX) freeSlot = i;
            }
            if (freeSlot < WH_HC_FILTER_MAX) {
                hcFilters[freeSlot] = filter;
                previous = hcSetTop(top);
                accepted = TRUE;
            }
        }
    }
    KeReleaseSpinLock(&hcLock, old);
    if (previous) ObDereferenceObject(previous);
    if (!accepted) WhLog("host: USBD_RegisterHcFilter refused controller %p filter %p\n", device, filter);
}

NTSTATUS WhUsbHcReference(PDEVICE_OBJECT *top)
{
    KIRQL old;
    NTSTATUS status = STATUS_SUCCESS;

    KeAcquireSpinLock(&hcLock, &old);
    *top = NULL;
    if (hcTop && !hcClosing) {
        if (hcRemoving) status = STATUS_DEVICE_BUSY;
        else {
            *top = hcTop;
            ObReferenceObjectByPointer(hcTop, 0, NULL, KernelMode);
            if (!hcRequests++) KeResetEvent(&hcIdle);
        }
    }
    KeReleaseSpinLock(&hcLock, old);
    return status;
}

void WhUsbHcRelease(PDEVICE_OBJECT top)
{
    KIRQL old;
    ObDereferenceObject(top);
    KeAcquireSpinLock(&hcLock, &old);
    if (!--hcRequests) KeSetEvent(&hcIdle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&hcLock, old);
}

PDEVICE_OBJECT NTAPI WhUsbHcAttach(PDEVICE_OBJECT source, PDEVICE_OBJECT target)
{
    PDEVICE_OBJECT below, previous = NULL;
    KIRQL old;

    KeAcquireSpinLock(&hcLock, &old);
    if (hcIndex(target) < hcMemberCount) {
        PDEVICE_OBJECT top = hcMembers[hcMemberCount - 1];
        if (hcClosing || hcRemoving || hcMemberCount == WH_HC_STACK_MAX ||
            top->StackSize >= WH_HC_STACK_MAX || hcIndex(source) < hcMemberCount) below = NULL;
        else {
            below = WhIoAttachDeviceToDeviceStack(source, target);
            if (below) {
                hcMembers[hcMemberCount++] = source;
                if (hcTop) previous = hcSetTop(source);
            }
        }
        KeReleaseSpinLock(&hcLock, old);
    } else {
        KeReleaseSpinLock(&hcLock, old);
        if (target->DriverObject == WhBusDriver && target->DeviceType == FILE_DEVICE_CONTROLLER) return NULL;
        below = WhIoAttachDeviceToDeviceStack(source, target);
    }
    if (previous) ObDereferenceObject(previous);
    return below;
}

/* Returns with the removal event owned if this is a controller operation.
 * Keep the registration's reference until both the drain and link change
 * have finished. Hosted drivers detach before deleting an attached object. */
static BOOLEAN hcBeginDetach(PDEVICE_OBJECT device)
{
    KIRQL old;
    BOOLEAN member;
    ULONG i, index;

    KeAcquireSpinLock(&hcLock, &old);
    member = hcIndex(device) < hcMemberCount;
    KeReleaseSpinLock(&hcLock, old);
    if (!member) return FALSE;

    WhWaitForSingleObject(&hcRemoval, Executive, KernelMode, FALSE, NULL);
    KeAcquireSpinLock(&hcLock, &old);
    index = hcIndex(device);
    member = index < hcMemberCount;
    if (member) {
        hcRemoving = TRUE;
        for (i = 0; i < WH_HC_FILTER_MAX; ++i)
            if (hcFilters[i] && hcIndex(hcFilters[i]) > index)
                hcFilters[i] = NULL;
    }
    KeReleaseSpinLock(&hcLock, old);
    if (member) WhWaitForSingleObject(&hcIdle, Executive, KernelMode, FALSE, NULL);
    else KeSetEvent(&hcRemoval, IO_NO_INCREMENT, FALSE);
    return member;
}

static void hcEndDetach(PDEVICE_OBJECT detachedFrom)
{
    PDEVICE_OBJECT previous, top = NULL;
    KIRQL old;
    ULONG i;

    KeAcquireSpinLock(&hcLock, &old);
    hcMemberCount = hcIndex(detachedFrom) + 1;
    for (i = 0; i < WH_HC_FILTER_MAX; ++i) {
        if (!hcFilters[i]) continue;
        top = hcMembers[hcMemberCount - 1];
        break;
    }
    previous = hcSetTop(top);
    hcRemoving = FALSE;
    KeReleaseSpinLock(&hcLock, old);
    if (previous) ObDereferenceObject(previous);
    KeSetEvent(&hcRemoval, IO_NO_INCREMENT, FALSE);
}

VOID NTAPI WhUsbHcDetach(PDEVICE_OBJECT target)
{
    BOOLEAN member = hcBeginDetach(target);
    WhIoDetachDevice(target);
    if (member) hcEndDetach(target);
}

VOID NTAPI WhUsbHcDelete(PDEVICE_OBJECT device)
{
    BOOLEAN attached;
    KIRQL old;

    /* Only the bridge may delete its controller. IoDetachDevice drains
     * the chain before the filter can delete its object. */
    if (device->DriverObject == WhBusDriver && device->DeviceType == FILE_DEVICE_CONTROLLER) return;
    KeAcquireSpinLock(&hcLock, &old);
    attached = hcIndex(device) < hcMemberCount;
    KeReleaseSpinLock(&hcLock, old);
    if (attached) {
        WhLog("host: detach the HC filter before deleting %p\n", device);
        return;
    }
    WhIoDeleteDevice(device);
}

static void hcClose(void)
{
    KIRQL old;
    KeAcquireSpinLock(&hcLock, &old);
    hcClosing = TRUE;
    KeReleaseSpinLock(&hcLock, old);
}

static void hcStop(void)
{
    PDEVICE_OBJECT device, previous;
    KIRQL old;

    WhWaitForSingleObject(&hcRemoval, Executive, KernelMode, FALSE, NULL);
    WhWaitForSingleObject(&hcIdle, Executive, KernelMode, FALSE, NULL);
    KeAcquireSpinLock(&hcLock, &old);
    device = hcDevice;
    if (device) ObReferenceObjectByPointer(device, 0, NULL, KernelMode);
    WhZero(hcFilters, sizeof(hcFilters));
    previous = hcSetTop(NULL);
    KeReleaseSpinLock(&hcLock, old);
    if (previous) ObDereferenceObject(previous);
    if (device) {
        WhIoDeleteDevice(device);
        KeAcquireSpinLock(&hcLock, &old);
        hcDevice = NULL;
        hcMemberCount = 0;
        KeReleaseSpinLock(&hcLock, old);
        ObDereferenceObject(device);
    }
    KeSetEvent(&hcRemoval, IO_NO_INCREMENT, FALSE);
}

void WhUsbBridgeInit(void)
{
    ULONG i;
    hcInit();
    KeInitializeSpinLock(&usbLock);
    KeInitializeEvent(&usbRegistrationLock, SynchronizationEvent, TRUE);
    for (i = 0; i < 2; ++i) {
        KeInitializeEvent(&usbUsers[i].CallsIdle, NotificationEvent, TRUE);
        KeInitializeEvent(&usbUsers[i].TransfersIdle, NotificationEvent, TRUE);
    }
    KeInitializeEvent(&usbWorkIdle, NotificationEvent, TRUE);
    ExInitializeWorkItem(&usbWork, readDevices, NULL);
    usbClosing = functionsClosing = FALSE;
    bridgeInitialized = TRUE;
}

/* The match view is prepared after the host has loaded its INF bindings. */
static NTSTATUS usbBridgeStart(void)
{
    UNICODE_STRING name;
    PDEVICE_OBJECT device;
    WINUSB_DEV_EXT *x;
    NTSTATUS status;
    WhWaitForSingleObject(&usbRegistrationLock, Executive, KernelMode, FALSE, NULL);
    if (usbRegistered) {
        registrationRelease();
        return STATUS_SUCCESS;
    }
    if (functionsClosing) {     /* the shutdown was here first: a late start (hhold.h) */
        registrationRelease();
        return STATUS_DEVICE_NOT_READY;
    }
    RtlInitUnicodeString(&name, L"\\Device\\WinUsbDev");
    status = IoGetDeviceObjectPointer(&name, FILE_READ_DATA, &usbFile, &device);
    if (!NT_SUCCESS(status)) WhLog("host: WINUSB not present (%x)\n", status);
    else {
        x = device->DeviceExtension;
        status = x && x->Magic == WINUSB_DEV_EXT_MAGIC ? hcStart() : STATUS_NOT_SUPPORTED;
        if (NT_SUCCESS(status) && !registerBridge(x->If)) {
            hcClose();
            hcStop();
            status = STATUS_NOT_SUPPORTED;
        }
        if (!NT_SUCCESS(status)) {
            WhLog("host: WINUSB bridge start failed (%x)\n", status);
            ObDereferenceObject(usbFile);
            usbFile = NULL;
        }
    }
    registrationRelease();
    return status;
}

NTSTATUS WhUsbBridgeStart(void)
{
    NTSTATUS status;
    BOOLEAN marked = WhHostOutsideBegin();
    __try {
        status = usbBridgeStart();
    } __finally {
        WhHostOutsideEnd(marked);
    }
    return status;
}

/* Early shutdown can retire Brio functions after their hosted stacks have
 * stopped. Legacy USB storage may still carry the system's final writes. */
void WhUsbBridgeStop(BOOLEAN functionsOnly)
{
    WH_USB_MATCH *list;
    ULONG i;
    KIRQL old;
    BOOLEAN queue = FALSE;
    if (!bridgeInitialized) return;
    WhWaitForSingleObject(&usbRegistrationLock, Executive, KernelMode, FALSE, NULL);
    KeAcquireSpinLock(&usbLock, &old);
    functionsClosing = TRUE;
    if (!functionsOnly) {
        usbClosing = TRUE;
        usbCount = 0;
    }
    for (i = 0; i < WH_USB_MAX; ++i) usbAttachments[i].Arrived = 0;
    for (i = 0; i < WH_USB_HOSTED_MAX; ++i)
        if (usbHosted[i] && (!functionsOnly || usbHosted[i]->Function.Registration)) {
            usbHosted[i]->Gone = TRUE;
            if (claimUsbWork()) queue = TRUE;
        }
    list = videoMatches;
    videoMatches = NULL;
    KeReleaseSpinLock(&usbLock, old);
    if (!functionsOnly) hcClose();
    freeMatches(list);
    if (queue) ExQueueWorkItem(&usbWork, DelayedWorkQueue);
    /* Gates are closed. Drain provider calls (including readDevices and
     * queued URBs) before unregistering the corresponding client. PnP
     * bookkeeping may still run, but cannot enter a closed registration.
     * Unregister itself drains pending transfers and can queue removals. */
    WhWaitForSingleObject(&usbUsers[TRUE].CallsIdle, Executive, KernelMode, FALSE, NULL);
    if (!functionsOnly)
        WhWaitForSingleObject(&usbUsers[FALSE].CallsIdle, Executive, KernelMode, FALSE, NULL);
    if (functionsRegistered) {
        WhUsbInterface->RegisterFunctions(UC_FUNCTION_UNREGISTER, &functionClient);
        functionsRegistered = FALSE;
    }
    WhWaitForSingleObject(&usbUsers[TRUE].TransfersIdle, Executive, KernelMode, FALSE, NULL);
    if (functionsOnly) {
        registrationRelease();
        return;
    }
    if (usbRegistered) {
        WhUsbInterface->Unregister(&client);
        usbRegistered = FALSE;
    }
    WhWaitForSingleObject(&usbWorkIdle, Executive, KernelMode, FALSE, NULL);
    WhWaitForSingleObject(&usbUsers[FALSE].TransfersIdle, Executive, KernelMode, FALSE, NULL);
    hcStop();
    WhUsbInterface = NULL;
    WhUsbIso = FALSE;
    if (usbFile) ObDereferenceObject(usbFile);
    usbFile = NULL;
    registrationRelease();
}

#ifndef WK_HUSB_TEST
/* WINUSB's keys are read, never written: opened for reading only, an absent
 * key told from one that could not be opened. */
static int winUsbOpen(HANDLE root, PCWSTR path, PHANDLE key)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    NTSTATUS status;
    *key = NULL;
    RtlInitUnicodeString(&name, path);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, root, NULL);
    status = ZwOpenKey(key, KEY_READ, &attributes);
    if (NT_SUCCESS(status)) return WH_REG_VALUE;
    *key = NULL;
    return status == STATUS_OBJECT_NAME_NOT_FOUND ? WH_REG_ABSENT : WH_REG_UNKNOWN;
}

/* One REG_DWORD of a key, as WH_REG_READ: absent when the key or the value
 * is not there, unknown for another type or size or any other failure. */
static WH_REG_READ winUsbValue(HANDLE key, int keyKind, PCWSTR name)
{
    WH_REG_READ r;
    ULONG type = 0, value = 0, bytes = sizeof(value);
    NTSTATUS status;
    r.Kind = keyKind == WH_REG_VALUE ? WH_REG_UNKNOWN : keyKind;
    r.Value = 0;
    if (keyKind != WH_REG_VALUE) return r;
    status = WhQueryValue(key, name, &type, &value, &bytes);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) r.Kind = WH_REG_ABSENT;
    else if (NT_SUCCESS(status) && type == REG_DWORD && bytes == sizeof(value)) { r.Kind = WH_REG_VALUE; r.Value = value; }
    return r;
}

/* Whether WINUSB's NT driver is loaded, or installed to start, before the
 * bridge registers, and which controllers its own settings leave out (design
 * record 0026). Its service is winusbnt on NT 3.1 - 4.0 (WINUSB 1.4's
 * MANUAL-NT.md, "Configuration"); its settings are read as it reads them
 * (src/nt/src/ntos.c, ReadConfig and QueryDword). WINUSB reads them once, at
 * its own start, so the host honours them only when WINUSB has not started:
 * when its device \Device\WinUsbDev is not there by name. A WINUSB already
 * loaded, or one whose device could not be looked up for another reason,
 * may have read other values, and its settings count as not set, which
 * leaves every controller it can take to it. What cannot be read for certain
 * counts the same way. */
void WhWinUsbRead(struct WH_WINUSB *w)
{
    UNICODE_STRING name;
    PDEVICE_OBJECT device;
    PFILE_OBJECT file;
    HANDLE service, parameters = NULL;
    int deviceKind, serviceKind, parametersKind = WH_REG_ABSENT, fromService;
    NTSTATUS status;
    RtlInitUnicodeString(&name, L"\\Device\\WinUsbDev");
    {
        BOOLEAN marked = WhHostOutsideBegin();
        __try {
            status = IoGetDeviceObjectPointer(&name, FILE_READ_DATA, &file, &device);
            if (NT_SUCCESS(status)) ObDereferenceObject(file);
        } __finally {
            WhHostOutsideEnd(marked);
        }
    }
    deviceKind = NT_SUCCESS(status) ? WH_REG_VALUE :
        status == STATUS_OBJECT_NAME_NOT_FOUND ? WH_REG_ABSENT : WH_REG_UNKNOWN;
    serviceKind = winUsbOpen(NULL, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\winusbnt", &service);
    if (serviceKind == WH_REG_VALUE) parametersKind = winUsbOpen(service, L"Parameters", &parameters);
    w->Present = WhWinUsbPresent(WhWinUsbLoaded(deviceKind), serviceKind, winUsbValue(service, serviceKind, L"Start"));
    w->DisableControllers = WhWinUsbSetting(winUsbValue(parameters, parametersKind, L"DisableControllers"),
                                            winUsbValue(service, serviceKind, L"DisableControllers"), &fromService);
    w->DisableTbt = WhWinUsbSetting(winUsbValue(parameters, parametersKind, L"DisableTbt"),
                                    winUsbValue(service, serviceKind, L"DisableTbt"), &fromService);
    if (WhWinUsbLoaded(deviceKind) && (w->DisableControllers != WH_WINUSB_NOT_SET || w->DisableTbt != WH_WINUSB_NOT_SET)) {
        WhLog("host: WINUSB may have started before the host (its device lookup gave %x): its settings are taken as not set\n",
              status);
        w->DisableControllers = w->DisableTbt = WH_WINUSB_NOT_SET;
    }
    if (parameters) ZwClose(parameters);
    if (service) ZwClose(service);
    if (w->Present)
        WhLog("host: WINUSB is %s; its DisableControllers %x, DisableTbt %x (ffffffff: not set)\n",
              deviceKind == WH_REG_VALUE ? "loaded" :
              deviceKind == WH_REG_UNKNOWN ? "of uncertain state (its device lookup failed)" :
              "installed to start, or its key not readable",
              w->DisableControllers, w->DisableTbt);
}

#endif

/* WH_IOCTL_USB: the device list. */
ULONG WhUsbList(PVOID buffer, ULONG capacity)
{
    ULONG n, bytes;
    KIRQL old;
    KeAcquireSpinLock(&usbLock, &old);
    n = capacity / sizeof(WH_USB_DEVICE);
    if (n > usbCount) n = usbCount;
    bytes = n * sizeof(WH_USB_DEVICE);
    WhCopy(buffer, usbDevices, bytes);
    KeReleaseSpinLock(&usbLock, old);
    return bytes;
}
