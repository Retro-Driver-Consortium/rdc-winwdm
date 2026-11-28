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

#ifndef WK_HUSB_TEST
typedef struct {
    ULONG Kind, Number;
    void *Self;
    ULONG Magic;
    const WINUSB_DEV_IF *If;
} WINUSB_DEV_EXT;
#define WINUSB_DEV_EXT_MAGIC 0x56444E55UL
#endif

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
#ifndef WK_HUSB_TEST
static PFILE_OBJECT usbFile;
static BOOLEAN usbRegistered;
#endif
static WH_USB_DEVICE usbDevices[WH_USB_MAX];
/* Kept out of WH_USB_DEVICE, whose layout is part of HOSTCTL's interface. */
static ULONG usbGeneration[WH_USB_MAX], nextGeneration;
static ULONG usbCount;
static KSPIN_LOCK usbLock;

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
static WH_USBDEV *usbHosted[WH_USB_MAX];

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
    for (slot = 0; slot < WH_USB_MAX && usbHosted[slot]; ++slot) ;
    present = slot < WH_USB_MAX && findArrival(usb->Id, generation) < usbCount;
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
    KeReleaseMutex(&usb->Control, FALSE);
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
    for (slot = 0; slot < WH_USB_MAX; ++slot)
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
        for (i = 0; i < WH_USB_MAX; ++i)
            if (usbHosted[i] && usbHosted[i]->Gone) {
                gone = usbHosted[i];
                ObReferenceObjectByPointer(gone->Pdo->Self, 0, NULL, KernelMode);
                usbHosted[i] = NULL;
                break;
            }
        if (gone) {
            KeReleaseSpinLock(&usbLock, old);
            WhPnpLock();
            if (gone->Pdo->Node) WhNodeDepart(gone->Pdo->Node);
            WhPnpUnlock();
            ObDereferenceObject(gone->Pdo->Self);
            continue;
        }
        for (i = 0; i < usbCount && usbDevices[i].DescriptorStatus != 0xfd; ++i) ;
        if (i == usbCount) {
            usbWorkQueued = FALSE;
            KeReleaseSpinLock(&usbLock, old);
            break;
        }
        d = usbDevices[i];
        generation = usbGeneration[i];
        KeReleaseSpinLock(&usbLock, old);
        WhZero(descriptor, sizeof(descriptor));
        d.DescriptorStatus = (UCHAR)-WhUsbInterface->GetDescriptor(d.Id, 1, 0, descriptor, sizeof(descriptor), &actual);
        if (!d.DescriptorStatus && actual >= 18) {
            d.BcdUsb = (USHORT)(descriptor[2] | descriptor[3] << 8);
            d.MaxPacket0 = descriptor[7];
            d.Configurations = descriptor[17];
            if ((USHORT)(descriptor[8] | descriptor[9] << 8) != d.Vid) d.DescriptorStatus = 0xfe;
        } else if (!d.DescriptorStatus) d.DescriptorStatus = 0xff;
        d.DeviceStatus = WhUsbInterface->Control(d.Id, 0x80, 0, 0, 0, &status, 2, 1000, &actual) == 0 ? status : ~(ULONG)0;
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
    BOOLEAN queue;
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
    if (usbCount < WH_USB_MAX) {
        usbDevices[usbCount] = d;
        usbGeneration[usbCount++] = ++nextGeneration;
    }
    queue = claimUsbWork();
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
    for (i = 0; i < WH_USB_MAX; ++i)
        if (usbHosted[i] && usbHosted[i]->Id == id) usbHosted[i]->Gone = TRUE;   /* URBs fail from now on */
    queue = claimUsbWork();
    KeReleaseSpinLock(&usbLock, old);
    if (queue) ExQueueWorkItem(&usbWork, DelayedWorkQueue);
    WhLog("host: USB device %u removed\n", id);
}

static const UC_CLIENT client = { NULL, arrival, removal };

#ifdef WK_HUSB_TEST
void WhUsbTestStart(const WINUSB_DEV_IF *bridge)
{
    KeInitializeSpinLock(&usbLock);
    ExInitializeWorkItem(&usbWork, readDevices, NULL);
    WhUsbInterface = bridge;
    bridge->Register(&client);
}
#else
/* Connects to WINUSB when its device exists; returns quietly otherwise. */
NTSTATUS WhUsbBridgeStart(void)
{
    UNICODE_STRING name;
    PDEVICE_OBJECT device;
    WINUSB_DEV_EXT *x;
    NTSTATUS status;
    int r;
    KeInitializeSpinLock(&usbLock);
    ExInitializeWorkItem(&usbWork, readDevices, NULL);
    RtlInitUnicodeString(&name, L"\\Device\\WinUsbDev");
    status = IoGetDeviceObjectPointer(&name, FILE_READ_DATA, &usbFile, &device);
    if (!NT_SUCCESS(status)) { WhLog("host: WINUSB not present (%x)\n", status); return status; }
    x = device->DeviceExtension;
    if (!x || x->Magic != WINUSB_DEV_EXT_MAGIC || !x->If || x->If->Version < 3 ||
        x->If->Size < FIELD_OFFSET(WINUSB_DEV_IF, SubmitIso)) {
        WhLog("host: \\Device\\WinUsbDev has no client interface\n");
        ObDereferenceObject(usbFile); usbFile = NULL;
        return STATUS_NOT_SUPPORTED;
    }
    WhUsbInterface = x->If;
    WhUsbIso = WhUsbInterface->Version >= 4 && WhUsbInterface->Size >= sizeof(WINUSB_DEV_IF) && WhUsbInterface->SubmitIso != NULL;
    r = WhUsbInterface->Register(&client);
    WhLog("host: WINUSB client interface version %u, register -> %d\n", WhUsbInterface->Version, r);
    usbRegistered = r == 0;
    return r == 0 ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}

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
    status = IoGetDeviceObjectPointer(&name, FILE_READ_DATA, &file, &device);
    if (NT_SUCCESS(status)) {
        ObDereferenceObject(file);
        deviceKind = WH_REG_VALUE;
    } else deviceKind = status == STATUS_OBJECT_NAME_NOT_FOUND ? WH_REG_ABSENT : WH_REG_UNKNOWN;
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
