/* A system-wide Plug and Play manager for pre-PnP NT: the host enumerates
 * the PCI bus, creates a physical device object per matching function,
 * calls the hosted driver's AddDevice routine and starts the stack with the
 * function's raw and translated resources. The PDOs implement the PCI bus
 * driver side of the WDM PnP and power IRPs. */
#include "host.h"

typedef NTSTATUS (NTAPI *WH_ADD_DEVICE)(PDRIVER_OBJECT, PDEVICE_OBJECT);
typedef NTSTATUS (NTAPI *WH_ASSIGN_SLOT)(PUNICODE_STRING, PUNICODE_STRING, PDRIVER_OBJECT, PDEVICE_OBJECT,
                                         INTERFACE_TYPE, ULONG, ULONG, PCM_RESOURCE_LIST *);
typedef ULONG (NTAPI *WH_BUS_DATA_OFFSET)(BUS_DATA_TYPE, ULONG, ULONG, PVOID, ULONG, ULONG);
extern const CCHAR * const processorCount __asm__("__imp__KeNumberProcessors");

static PDEVICE_OBJECT pdos[32];
static ULONG pdoCount, interfaceCount;
static BOOLEAN legacyConfig, configProbed;
static const GUID busInterfaceStandard = {0x496b8280, 0x6f25, 0x11d0, {0xbe, 0xaf, 0x08, 0x00, 0x2b, 0xe2, 0x09, 0x2f}};
static const GUID busTypePci = {0xc8ebdfb0, 0xb510, 0x11d0, {0x80, 0xe5, 0x00, 0xa0, 0xc9, 0x25, 0x42, 0xe3}};
static const GUID busTypeUsb = {0x9d7debbc, 0xc85d, 0x11d1, {0x9e, 0xb4, 0x00, 0x60, 0x08, 0xc3, 0xa1, 0x9a}};

/* ------------------------------------------------------- configuration */

static ULONG mech1(ULONG address, ULONG write, BOOLEAN store)
{
    ULONG saved, value = 0, flags;
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    __asm__ volatile ("inl %%dx,%%eax" : "=a"(saved) : "d"(0xcf8));
    __asm__ volatile ("outl %%eax,%%dx" : : "a"(address), "d"(0xcf8));
    if (store) __asm__ volatile ("outl %%eax,%%dx" : : "a"(write), "d"(0xcfc));
    else __asm__ volatile ("inl %%dx,%%eax" : "=a"(value) : "d"(0xcfc));
    __asm__ volatile ("outl %%eax,%%dx" : : "a"(saved), "d"(0xcf8));
    __asm__ volatile ("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
    return value;
}

static ULONG slotNumber(ULONG slot, ULONG function)
{
    PCI_SLOT_NUMBER s;
    s.u.AsULONG = 0;
    s.u.bits.DeviceNumber = slot;
    s.u.bits.FunctionNumber = function;
    return s.u.AsULONG;
}

static void probeConfig(void)
{
    ULONG id = 0;
    if (configProbed) return;
    configProbed = TRUE;
    /* NT 3.1's PC HAL has HalGetBusData but no PCI bus handler. */
    legacyConfig = HalGetBusData(PCIConfiguration, 0, 0, &id, sizeof(id)) == 0;
    if (legacyConfig) WhLog("host: HAL has no PCI handler, using configuration mechanism 1\n");
}

static ULONG configRead(ULONG bus, ULONG slot, ULONG function, PVOID buffer, ULONG offset, ULONG length)
{
    PUCHAR out = buffer;
    ULONG i;
    probeConfig();
    if (offset >= 256) return 0;
    if (offset + length > 256) length = 256 - offset;
    if (!legacyConfig) {
        WH_BUS_DATA_OFFSET read = (WH_BUS_DATA_OFFSET)WhSystemRoutine("HalGetBusDataByOffset");
        if (read) return read(PCIConfiguration, bus, slotNumber(slot, function), buffer, offset, length);
        {
            UCHAR all[256];
            ULONG got = HalGetBusData(PCIConfiguration, bus, slotNumber(slot, function), all, offset + length);
            if (got <= offset) return 0;
            WhCopy(buffer, all + offset, got - offset);
            return got - offset;
        }
    }
    for (i = 0; i < length; ++i) {
        ULONG reg = offset + i;
        ULONG v = mech1(0x80000000UL | (bus << 16) | (slot << 11) | (function << 8) | (reg & 0xfc), 0, FALSE);
        out[i] = (UCHAR)(v >> ((reg & 3) * 8));
    }
    return length;
}

static ULONG configWrite(ULONG bus, ULONG slot, ULONG function, PVOID buffer, ULONG offset, ULONG length)
{
    PUCHAR in = buffer;
    ULONG i;
    probeConfig();
    if (offset >= 256) return 0;
    if (offset + length > 256) length = 256 - offset;
    if (!legacyConfig) {
        WH_BUS_DATA_OFFSET write = (WH_BUS_DATA_OFFSET)WhSystemRoutine("HalSetBusDataByOffset");
        if (write) return write(PCIConfiguration, bus, slotNumber(slot, function), buffer, offset, length);
    }
    for (i = 0; i < length; ++i) {
        ULONG reg = offset + i, address = 0x80000000UL | (bus << 16) | (slot << 11) | (function << 8) | (reg & 0xfc);
        ULONG v = mech1(address, 0, FALSE), shift = (reg & 3) * 8;
        v = (v & ~(0xffUL << shift)) | ((ULONG)in[i] << shift);
        mech1(address, v, TRUE);
    }
    return length;
}

ULONG WhPciRead(WH_PDO *pdo, PVOID buffer, ULONG offset, ULONG length)
{
    return configRead(pdo->Bus, pdo->Slot, pdo->Function, buffer, offset, length);
}

ULONG WhPciWrite(WH_PDO *pdo, PVOID buffer, ULONG offset, ULONG length)
{
    ULONG n = configWrite(pdo->Bus, pdo->Slot, pdo->Function, buffer, offset, length);
    configRead(pdo->Bus, pdo->Slot, pdo->Function, pdo->Config, 0, 256);
    return n;
}

/* ------------------------------------------------------------- helpers */

WH_PDO *WhPdoFromDevice(PDEVICE_OBJECT device)
{
    WH_PDO *pdo;
    if (!device || device->DriverObject != WhBusDriver || !device->DeviceExtension) return NULL;
    pdo = device->DeviceExtension;
    return pdo->Tag == WH_TAG_PDO ? pdo : NULL;
}

/* The PDO at the bottom of the stack that contains device. */
PDEVICE_OBJECT WhBottomDevice(PDEVICE_OBJECT device)
{
    ULONG i;
    for (i = 0; i < pdoCount; ++i) {
        PDEVICE_OBJECT d;
        for (d = pdos[i]; d; d = d->AttachedDevice) if (d == device) return pdos[i];
    }
    return device;
}

static NTSTATUS NTAPI syncDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    KeSetEvent((PKEVENT)context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

NTSTATUS WhCallSync(PDEVICE_OBJECT device, PIRP irp)
{
    KEVENT event;
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    IoSetCompletionRoutine(irp, syncDone, &event, TRUE, TRUE, TRUE);
    if (IoCallDriver(device, irp) == STATUS_PENDING)
        KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
    return irp->IoStatus.Status;
}

static PDEVICE_OBJECT top(PDEVICE_OBJECT d) { while (d->AttachedDevice) d = d->AttachedDevice; return d; }

NTSTATUS WhSendPnp(PDEVICE_OBJECT device, UCHAR minor, PVOID arg1, PVOID arg2, ULONG_PTR *information)
{
    PDEVICE_OBJECT t = top(device);
    PIRP irp = IoAllocateIrp((CCHAR)(t->StackSize + 1), FALSE);
    PIO_STACK_LOCATION s;
    NTSTATUS status;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    irp->IoStatus.Information = 0;
    s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = IRP_MJ_PNP;
    s->MinorFunction = minor;
    s->Parameters.Others.Argument1 = arg1;
    s->Parameters.Others.Argument2 = arg2;
    status = WhCallSync(t, irp);
    if (information) *information = irp->IoStatus.Information;
    IoFreeIrp(irp);
    return status;
}

NTSTATUS WhSendPower(PDEVICE_OBJECT device, UCHAR minor, POWER_STATE_TYPE type, POWER_STATE state)
{
    PDEVICE_OBJECT t = top(device);
    PIRP irp = IoAllocateIrp((CCHAR)(t->StackSize + 1), FALSE);
    PIO_STACK_LOCATION s;
    NTSTATUS status;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = IRP_MJ_POWER;
    s->MinorFunction = minor;
    s->Parameters.Power.Type = type;
    s->Parameters.Power.State = state;
    s->Parameters.Power.ShutdownType = PowerActionNone;
    status = WhCallSync(t, irp);
    IoFreeIrp(irp);
    return status;
}

static PWCHAR dupMulti(PCWSTR multi)
{
    SIZE_T n = 0;
    PWCHAR copy;
    while (multi[n]) n += WhWcsLen(multi + n) + 1;
    copy = ExAllocatePool(PagedPool, (n + 1) * sizeof(WCHAR));
    if (copy) { WhCopy(copy, multi, n * sizeof(WCHAR)); copy[n] = 0; }
    return copy;
}

static ULONG multiBytes(PCWSTR multi)
{
    SIZE_T n = 0;
    while (multi[n]) n += WhWcsLen(multi + n) + 1;
    return (ULONG)((n + 1) * sizeof(WCHAR));
}

static PCM_RESOURCE_LIST copyList(PCM_RESOURCE_LIST list, ULONG bytes)
{
    PCM_RESOURCE_LIST c;
    if (!list) return NULL;
    c = ExAllocatePool(PagedPool, bytes);
    if (c) WhCopy(c, list, bytes);
    return c;
}

/* --------------------------------------------------------- PDO dispatch */

static VOID NTAPI interfaceReference(PVOID context) { (void)context; }
static VOID NTAPI interfaceDereference(PVOID context) { (void)context; }

static ULONG NTAPI busGetData(PVOID context, ULONG space, PVOID buffer, ULONG offset, ULONG length)
{
    return space == PCI_WHICHSPACE_CONFIG ? WhPciRead(context, buffer, offset, length) : 0;
}

static ULONG NTAPI busSetData(PVOID context, ULONG space, PVOID buffer, ULONG offset, ULONG length)
{
    return space == PCI_WHICHSPACE_CONFIG ? WhPciWrite(context, buffer, offset, length) : 0;
}

static BOOLEAN NTAPI busTranslate(PVOID context, PHYSICAL_ADDRESS address, ULONG length, PULONG space, PPHYSICAL_ADDRESS out)
{
    WH_PDO *pdo = context;
    (void)length;
    return HalTranslateBusAddress(pdo->Interface, pdo->Bus, address, space, out);
}

static PDMA_ADAPTER NTAPI busGetDma(PVOID context, PDEVICE_DESCRIPTION description, PULONG count)
{
    return WhGetDmaAdapter(((WH_PDO *)context)->Self, description, count);
}

static NTSTATUS pdoQueryId(WH_PDO *pdo, BUS_QUERY_ID_TYPE type, ULONG_PTR *out)
{
    PWCHAR text = NULL;
    switch (type) {
    case BusQueryDeviceID: {
        SIZE_T n = WhWcsLen(pdo->HardwareIds) + 1;
        text = ExAllocatePool(PagedPool, n * sizeof(WCHAR));
        if (text) WhWcsCopy(text, pdo->HardwareIds, n);
        break;
    }
    case BusQueryHardwareIDs: text = dupMulti(pdo->HardwareIds); break;
    case BusQueryCompatibleIDs: text = dupMulti(pdo->CompatibleIds); break;
    case BusQueryInstanceID: {
        SIZE_T n = WhWcsLen(pdo->InstanceId) + 1;
        text = ExAllocatePool(PagedPool, n * sizeof(WCHAR));
        if (text) WhWcsCopy(text, pdo->InstanceId, n);
        break;
    }
    default: return STATUS_NOT_SUPPORTED;
    }
    if (!text) return STATUS_INSUFFICIENT_RESOURCES;
    *out = (ULONG_PTR)text;
    return STATUS_SUCCESS;
}

static NTSTATUS pdoPnp(WH_PDO *pdo, PIRP irp, PIO_STACK_LOCATION s)
{
    NTSTATUS status = irp->IoStatus.Status;
    switch (s->MinorFunction) {
    case IRP_MN_START_DEVICE: {
        USHORT command;
        if (pdo->UsbId) { pdo->Started = TRUE; status = STATUS_SUCCESS; break; }
        WhPciRead(pdo, &command, 4, 2);
        command |= 7;                                  /* I/O, memory and bus master */
        WhPciWrite(pdo, &command, 4, 2);
        pdo->Started = TRUE;
        status = STATUS_SUCCESS;
        break;
    }
    case IRP_MN_QUERY_STOP_DEVICE: case IRP_MN_CANCEL_STOP_DEVICE: case IRP_MN_QUERY_REMOVE_DEVICE:
    case IRP_MN_CANCEL_REMOVE_DEVICE: case IRP_MN_SURPRISE_REMOVAL:
        status = STATUS_SUCCESS;
        break;
    case IRP_MN_STOP_DEVICE: case IRP_MN_REMOVE_DEVICE:
        pdo->Started = FALSE;
        status = STATUS_SUCCESS;
        break;
    case IRP_MN_QUERY_CAPABILITIES: {
        PDEVICE_CAPABILITIES c = s->Parameters.DeviceCapabilities.Capabilities;
        ULONG i;
        if (!c || c->Version < 1 || c->Size < sizeof(*c)) { status = STATUS_UNSUCCESSFUL; break; }
        c->DeviceD1 = c->DeviceD2 = FALSE;
        c->LockSupported = c->EjectSupported = c->Removable = c->DockDevice = FALSE;
        c->UniqueID = FALSE;
        c->SilentInstall = TRUE;
        c->RawDeviceOK = FALSE;
        c->SurpriseRemovalOK = FALSE;
        c->Address = (pdo->Slot << 16) | pdo->Function;
        c->UINumber = pdo->Slot;
        if (pdo->UsbId) {                              /* a USB device: removable, its WINUSB id */
            c->Removable = c->SurpriseRemovalOK = TRUE;
            c->Address = c->UINumber = pdo->UsbId;
        }
        for (i = 0; i < POWER_SYSTEM_MAXIMUM; ++i) c->DeviceState[i] = PowerDeviceD3;
        c->DeviceState[PowerSystemWorking] = PowerDeviceD0;
        c->SystemWake = PowerSystemUnspecified;
        c->DeviceWake = PowerDeviceUnspecified;
        status = STATUS_SUCCESS;
        break;
    }
    case IRP_MN_QUERY_ID:
        status = pdoQueryId(pdo, s->Parameters.QueryId.IdType, &irp->IoStatus.Information);
        if (status == STATUS_NOT_SUPPORTED) status = irp->IoStatus.Status;
        break;
    case IRP_MN_QUERY_DEVICE_TEXT: {
        static const WCHAR text[] = L"PCI device", usbText[] = L"USB device";
        PWCHAR copy = ExAllocatePool(PagedPool, sizeof(text));
        if (!copy) { status = STATUS_INSUFFICIENT_RESOURCES; break; }
        WhCopy(copy, pdo->UsbId ? usbText : text, sizeof(text));
        irp->IoStatus.Information = (ULONG_PTR)copy;
        status = STATUS_SUCCESS;
        break;
    }
    case IRP_MN_QUERY_INTERFACE:
        if (!pdo->UsbId && IsEqualGUID(s->Parameters.QueryInterface.InterfaceType, &busInterfaceStandard) &&
            s->Parameters.QueryInterface.Size >= sizeof(BUS_INTERFACE_STANDARD)) {
            PBUS_INTERFACE_STANDARD b = (PBUS_INTERFACE_STANDARD)s->Parameters.QueryInterface.Interface;
            b->Size = sizeof(*b);
            b->Version = 1;
            b->Context = pdo;
            b->InterfaceReference = interfaceReference;
            b->InterfaceDereference = interfaceDereference;
            b->TranslateBusAddress = busTranslate;
            b->GetDmaAdapter = busGetDma;
            b->SetBusData = busSetData;
            b->GetBusData = busGetData;
            status = STATUS_SUCCESS;
        }
        break;
    case IRP_MN_QUERY_RESOURCES:
        irp->IoStatus.Information = pdo->Raw ? (ULONG_PTR)copyList(pdo->Raw, pdo->ResourceBytes) : 0;
        status = STATUS_SUCCESS;
        break;
    case IRP_MN_QUERY_DEVICE_RELATIONS:
        if (s->Parameters.QueryDeviceRelations.Type == TargetDeviceRelation) {
            PDEVICE_RELATIONS r = ExAllocatePool(PagedPool, sizeof(*r));
            if (!r) { status = STATUS_INSUFFICIENT_RESOURCES; break; }
            r->Count = 1;
            r->Objects[0] = pdo->Self;
            ObReferenceObjectByPointer(pdo->Self, 0, NULL, KernelMode);
            irp->IoStatus.Information = (ULONG_PTR)r;
            status = STATUS_SUCCESS;
        }
        break;
    case IRP_MN_QUERY_BUS_INFORMATION: {
        PPNP_BUS_INFORMATION b = ExAllocatePool(PagedPool, sizeof(*b));
        if (!b) { status = STATUS_INSUFFICIENT_RESOURCES; break; }
        b->BusTypeGuid = pdo->UsbId ? busTypeUsb : busTypePci;
        b->LegacyBusType = pdo->UsbId ? PNPBus : PCIBus;
        b->BusNumber = pdo->Bus;
        irp->IoStatus.Information = (ULONG_PTR)b;
        status = STATUS_SUCCESS;
        break;
    }
    case IRP_MN_READ_CONFIG: case IRP_MN_WRITE_CONFIG: {
        ULONG n = 0;
        if (!pdo->UsbId && s->Parameters.ReadWriteConfig.WhichSpace == PCI_WHICHSPACE_CONFIG)
            n = s->MinorFunction == IRP_MN_READ_CONFIG ?
                WhPciRead(pdo, s->Parameters.ReadWriteConfig.Buffer, s->Parameters.ReadWriteConfig.Offset, s->Parameters.ReadWriteConfig.Length) :
                WhPciWrite(pdo, s->Parameters.ReadWriteConfig.Buffer, s->Parameters.ReadWriteConfig.Offset, s->Parameters.ReadWriteConfig.Length);
        irp->IoStatus.Information = n;
        status = n ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
        break;
    }
    case IRP_MN_QUERY_PNP_DEVICE_STATE:
        irp->IoStatus.Information = 0;
        status = STATUS_SUCCESS;
        break;
    default:
        break;
    }
    return status;
}

NTSTATUS NTAPI WhPdoDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    WH_PDO *pdo = device->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status;
    switch (s->MajorFunction) {
    case IRP_MJ_PNP:
        status = pdoPnp(pdo, irp, s);
        break;
    case IRP_MJ_POWER:
        if (s->MinorFunction == IRP_MN_SET_POWER || s->MinorFunction == IRP_MN_QUERY_POWER) {
            if (s->MinorFunction == IRP_MN_SET_POWER && s->Parameters.Power.Type == DevicePowerState)
                pdo->Power = s->Parameters.Power.State.DeviceState;
            status = STATUS_SUCCESS;
        } else status = irp->IoStatus.Status;
        break;
    case IRP_MJ_SYSTEM_CONTROL:
        status = irp->IoStatus.Status;
        break;
    case IRP_MJ_CREATE: case IRP_MJ_CLOSE: case IRP_MJ_CLEANUP:
        status = STATUS_SUCCESS;
        break;
    case IRP_MJ_INTERNAL_DEVICE_CONTROL:
        if (pdo->UsbId) return WhUsbInternalControl(pdo, irp);     /* URBs: completes the IRP */
        status = STATUS_INVALID_DEVICE_REQUEST;
        break;
    default:
        status = STATUS_INVALID_DEVICE_REQUEST;
        break;
    }
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

/* ------------------------------------------------------------- properties */

static NTSTATUS give(PVOID buffer, ULONG length, PULONG result, const VOID *data, ULONG bytes)
{
    *result = bytes;
    if (length < bytes) return STATUS_BUFFER_TOO_SMALL;
    WhCopy(buffer, data, bytes);
    return STATUS_SUCCESS;
}

static NTSTATUS giveText(PVOID buffer, ULONG length, PULONG result, PCWSTR text)
{
    return give(buffer, length, result, text, (ULONG)((WhWcsLen(text) + 1) * sizeof(WCHAR)));
}

NTSTATUS NTAPI WhIoGetDeviceProperty(PDEVICE_OBJECT device, DEVICE_REGISTRY_PROPERTY property,
                                     ULONG length, PVOID buffer, PULONG result)
{
    WH_PDO *pdo = WhPdoFromDevice(WhBottomDevice(device));
    ULONG value;
    *result = 0;
    if (!pdo) return STATUS_INVALID_DEVICE_REQUEST;
    switch (property) {
    case DevicePropertyDeviceDescription: case DevicePropertyFriendlyName:
        return giveText(buffer, length, result, L"PCI device on the WINWDM host");
    case DevicePropertyHardwareID: return give(buffer, length, result, pdo->HardwareIds, multiBytes(pdo->HardwareIds));
    case DevicePropertyCompatibleIDs: return give(buffer, length, result, pdo->CompatibleIds, multiBytes(pdo->CompatibleIds));
    case DevicePropertyBootConfiguration: return give(buffer, length, result, pdo->Raw, pdo->ResourceBytes);
    case DevicePropertyBootConfigurationTranslated: return give(buffer, length, result, pdo->Translated, pdo->ResourceBytes);
    case DevicePropertyClassName: return giveText(buffer, length, result, L"MEDIA");
    case DevicePropertyClassGuid: return giveText(buffer, length, result, L"{4D36E96C-E325-11CE-BFC1-08002BE10318}");
    case DevicePropertyDriverKeyName: return giveText(buffer, length, result, pdo->InstanceId);
    case DevicePropertyManufacturer: return giveText(buffer, length, result, L"PCI");
    case DevicePropertyLocationInformation: return giveText(buffer, length, result, pdo->Location);
    case DevicePropertyPhysicalDeviceObjectName: return giveText(buffer, length, result, pdo->Name);
    case DevicePropertyBusTypeGuid: return give(buffer, length, result, &busTypePci, sizeof(GUID));
    case DevicePropertyLegacyBusType: value = PCIBus; return give(buffer, length, result, &value, 4);
    case DevicePropertyBusNumber: return give(buffer, length, result, &pdo->Bus, 4);
    case DevicePropertyEnumeratorName: return giveText(buffer, length, result, L"PCI");
    case DevicePropertyAddress: value = (pdo->Slot << 16) | pdo->Function; return give(buffer, length, result, &value, 4);
    case DevicePropertyUINumber: return give(buffer, length, result, &pdo->Slot, 4);
    case DevicePropertyInstallState: value = 0; return give(buffer, length, result, &value, 4);
    case DevicePropertyRemovalPolicy: value = 1; return give(buffer, length, result, &value, 4);
    default: return STATUS_INVALID_PARAMETER_2;
    }
}

/* ------------------------------------------------------- registry keys */

NTSTATUS WhOpenDeviceKey(PDEVICE_OBJECT device, BOOLEAN hardware, ACCESS_MASK access, PHANDLE key)
{
    WH_PDO *pdo = WhPdoFromDevice(WhBottomDevice(device));
    HANDLE root, devices, instance;
    NTSTATUS status;
    (void)access;
    *key = NULL;
    if (!pdo) return STATUS_INVALID_DEVICE_REQUEST;
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, TRUE);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKey(&devices, root, L"Devices", TRUE);
    ZwClose(root);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKey(&instance, devices, pdo->InstanceId, TRUE);
    ZwClose(devices);
    if (!NT_SUCCESS(status)) return status;
    if (!hardware) { *key = instance; return status; }
    status = WhOpenKey(key, instance, L"Device Parameters", TRUE);
    ZwClose(instance);
    return status;
}

NTSTATUS NTAPI WhIoOpenDeviceRegistryKey(PDEVICE_OBJECT device, ULONG type, ACCESS_MASK access, PHANDLE key)
{
    return WhOpenDeviceKey(device, (type & PLUGPLAY_REGKEY_DEVICE) != 0, access, key);
}

/* ------------------------------------------------------ device interfaces */

static void guidText(PWCHAR out, const GUID *g, SIZE_T capacity)
{
    int i;
    out[0] = 0;
    WhWcsAppend(out, L"{", capacity);
    WhWcsAppendHex(out, g->Data1, 8, capacity); WhWcsAppend(out, L"-", capacity);
    WhWcsAppendHex(out, g->Data2, 4, capacity); WhWcsAppend(out, L"-", capacity);
    WhWcsAppendHex(out, g->Data3, 4, capacity); WhWcsAppend(out, L"-", capacity);
    for (i = 0; i < 8; ++i) {
        WhWcsAppendHex(out, g->Data4[i], 2, capacity);
        if (i == 1) WhWcsAppend(out, L"-", capacity);
    }
    WhWcsAppend(out, L"}", capacity);
}

static void interfaceAddReg(WH_PDO *pdo, PCWSTR reference, HANDLE entry);
void WhNotifyInterface(const GUID *category, PUNICODE_STRING link, BOOLEAN arrival);

static int WhStrICmpW(PCWSTR a, PCWSTR b)
{
    for (;; ++a, ++b) {
        WCHAR x = *a >= 'a' && *a <= 'z' ? *a - 32 : *a, y = *b >= 'a' && *b <= 'z' ? *b - 32 : *b;
        if (x != y || !x) return x - y;
    }
}

/* Interfaces get \DosDevices\WDMIF<n> links to "<PDO name>\<reference>"; the
 * host lists them under its Interfaces key for user-mode clients. */
NTSTATUS NTAPI WhIoRegisterDeviceInterface(PDEVICE_OBJECT device, CONST GUID *category,
                                           PUNICODE_STRING reference, PUNICODE_STRING link)
{
    WH_PDO *pdo = WhPdoFromDevice(WhBottomDevice(device));
    WCHAR name[40], target[160], guid[40], path[40];
    HANDLE root, list, entry;
    ULONG index;
    NTSTATUS status;
    if (!pdo || !link || !category) return STATUS_INVALID_DEVICE_REQUEST;
    index = interfaceCount++;
    WhWcsCopy(name, L"\\DosDevices\\WDMIF", 40);
    WhWcsAppendDec(name, index, 40);
    WhWcsCopy(target, pdo->Name, 160);
    if (reference && reference->Length) {
        UNICODE_STRING t;
        WhWcsAppend(target, L"\\", 160);
        t.Buffer = target; t.Length = (USHORT)(WhWcsLen(target) * 2); t.MaximumLength = sizeof(target) - 2;
        RtlAppendUnicodeStringToString(&t, reference);
        target[t.Length / 2] = 0;
    }
    link->Length = (USHORT)(WhWcsLen(name) * 2);
    link->MaximumLength = link->Length + 2;
    link->Buffer = ExAllocatePool(PagedPool, link->MaximumLength);
    if (!link->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    WhCopy(link->Buffer, name, link->MaximumLength);
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, TRUE);
    if (NT_SUCCESS(status)) {
        if (NT_SUCCESS(WhOpenKey(&list, root, L"Interfaces", TRUE))) {
            WCHAR key[12] = L"";
            WhWcsAppendDec(key, index, 12);
            if (NT_SUCCESS(WhOpenKey(&entry, list, key, TRUE))) {
                guidText(guid, category, 40);
                WhWcsCopy(path, L"\\\\.\\WDMIF", 40);
                WhWcsAppendDec(path, index, 40);
                WhSetValue(entry, L"Category", REG_SZ, guid, (ULONG)(WhWcsLen(guid) + 1) * 2);
                WhSetValue(entry, L"CategoryGuid", REG_BINARY, category, sizeof(GUID));
                WhSetValue(entry, L"Path", REG_SZ, path, (ULONG)(WhWcsLen(path) + 1) * 2);
                WhSetValue(entry, L"Target", REG_SZ, target, (ULONG)(WhWcsLen(target) + 1) * 2);
                WhSetValue(entry, L"Driver", REG_SZ, pdo->Driver->Service, (ULONG)(WhWcsLen(pdo->Driver->Service) + 1) * 2);
                {
                    ULONG zero = 0;
                    WhSetValue(entry, L"Enabled", REG_DWORD, &zero, 4);
                    if (reference && reference->Length) {
                        WCHAR ref[64];
                        ULONG n = reference->Length / 2u < 63 ? reference->Length / 2u : 63;
                        WhCopy(ref, reference->Buffer, n * 2);
                        ref[n] = 0;
                        WhSetValue(entry, L"Reference", REG_SZ, ref, (n + 1) * 2);
                        interfaceAddReg(pdo, ref, entry);
                    }
                }
                ZwClose(entry);
            }
            ZwClose(list);
        }
        ZwClose(root);
    }
    {
        UNICODE_STRING l, t;
        RtlInitUnicodeString(&l, name);
        RtlInitUnicodeString(&t, target);
        WhLog("host: interface %G %Z -> %Z\n", category, &l, &t);
    }
    pdo->Interfaces++;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI WhIoSetDeviceInterfaceState(PUNICODE_STRING link, BOOLEAN enable)
{
    WCHAR key[12], target[160];
    HANDLE root, list, entry;
    ULONG i, index = 0, bytes = sizeof(target) - 2, type, flag = enable;
    UNICODE_STRING t;
    NTSTATUS status;
    if (!link || link->Length < 30) return STATUS_INVALID_PARAMETER;
    for (i = 17; i < link->Length / 2u; ++i) index = index * 10 + (link->Buffer[i] - L'0');
    key[0] = 0;
    WhWcsAppendDec(key, index, 12);
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKey(&list, root, L"Interfaces", FALSE);
    ZwClose(root);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKey(&entry, list, key, FALSE);
    ZwClose(list);
    if (!NT_SUCCESS(status)) return status;
    status = WhQueryValue(entry, L"Target", &type, target, &bytes);
    if (NT_SUCCESS(status)) {
        target[bytes / 2] = 0;
        RtlInitUnicodeString(&t, target);
        IoDeleteSymbolicLink(link);
        status = enable ? IoCreateSymbolicLink(link, &t) : STATUS_SUCCESS;
        WhSetValue(entry, L"Enabled", REG_DWORD, &flag, 4);
        WhLog("host: interface %Z %s (%x)\n", link, enable ? "enabled" : "disabled", status);
    }
    {
        GUID category;
        ULONG n = sizeof(category);
        if (NT_SUCCESS(status) && NT_SUCCESS(WhQueryValue(entry, L"CategoryGuid", &type, &category, &n)) && n == sizeof(category)) {
            ZwClose(entry);
            WhNotifyInterface(&category, link, enable);
            return status;
        }
    }
    ZwClose(entry);
    return status;
}

/* Reads one Interfaces entry: category, target, enabled. */
static BOOLEAN interfaceEntry(HANDLE list, ULONG index, GUID *category, PWCHAR target, ULONG *enabled)
{
    WCHAR key[12] = L"";
    HANDLE entry;
    ULONG type, n = sizeof(GUID), t = 158 * 2;
    BOOLEAN ok;
    WhWcsAppendDec(key, index, 12);
    if (!NT_SUCCESS(WhOpenKey(&entry, list, key, FALSE))) return FALSE;
    ok = NT_SUCCESS(WhQueryValue(entry, L"CategoryGuid", &type, category, &n)) && n == sizeof(GUID) &&
         NT_SUCCESS(WhQueryValue(entry, L"Target", &type, target, &t));
    if (ok) target[t / 2] = 0;
    n = 4;
    *enabled = 0;
    WhQueryValue(entry, L"Enabled", &type, enabled, &n);
    ZwClose(entry);
    return ok;
}

static HANDLE openInterfaceList(void)
{
    HANDLE root, list = NULL;
    if (!NT_SUCCESS(WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE))) return NULL;
    if (!NT_SUCCESS(WhOpenKey(&list, root, L"Interfaces", FALSE))) list = NULL;
    ZwClose(root);
    return list;
}

static BOOLEAN guidSame(const GUID *a, const GUID *b) { return RtlCompareMemory(a, b, sizeof(GUID)) == sizeof(GUID); }

/* IoGetDeviceInterfaces: the \DosDevices\WDMIF<n> links of a category. */
NTSTATUS NTAPI WhIoGetDeviceInterfaces(const GUID *category, PDEVICE_OBJECT device, ULONG flags, PWSTR *out)
{
    HANDLE list = openInterfaceList();
    WH_PDO *pdo = device ? WhPdoFromDevice(WhBottomDevice(device)) : NULL;
    PWSTR result;
    ULONG used = 0, index, capacity = 2048;
    WCHAR target[160];
    *out = NULL;
    result = ExAllocatePool(PagedPool, capacity * 2);
    if (!result) { if (list) ZwClose(list); return STATUS_INSUFFICIENT_RESOURCES; }
    for (index = 0; list && index < interfaceCount; ++index) {
        GUID g;
        ULONG enabled, n;
        WCHAR link[40];
        if (!interfaceEntry(list, index, &g, target, &enabled) || !guidSame(&g, category)) continue;
        if (!enabled && !(flags & 1 /* DEVICE_INTERFACE_INCLUDE_NONACTIVE */)) continue;
        if (pdo) {
            n = (ULONG)WhWcsLen(pdo->Name);
            if (RtlCompareMemory(target, pdo->Name, n * 2) != n * 2 || (target[n] && target[n] != L'\\')) continue;
        }
        WhWcsCopy(link, L"\\DosDevices\\WDMIF", 40);
        WhWcsAppendDec(link, index, 40);
        n = (ULONG)WhWcsLen(link) + 1;
        if (used + n + 1 > capacity) break;
        WhCopy(result + used, link, n * 2);
        used += n;
    }
    result[used] = 0;
    if (list) ZwClose(list);
    *out = result;
    return STATUS_SUCCESS;
}

/* IoGetDeviceInterfaceAlias: the interface of another category on the same
 * device and reference string. */
NTSTATUS NTAPI WhIoGetDeviceInterfaceAlias(PUNICODE_STRING link, const GUID *category, PUNICODE_STRING alias)
{
    HANDLE list = openInterfaceList();
    WCHAR mine[160], target[160];
    ULONG index = 0, i, enabled;
    GUID g;
    NTSTATUS status = STATUS_OBJECT_NAME_NOT_FOUND;
    if (!list) return status;
    if (!link || link->Length < 30) { ZwClose(list); return STATUS_INVALID_PARAMETER; }
    for (i = 17; i < link->Length / 2u; ++i) index = index * 10 + (link->Buffer[i] - L'0');
    if (interfaceEntry(list, index, &g, mine, &enabled))
        for (i = 0; i < interfaceCount; ++i)
            if (interfaceEntry(list, i, &g, target, &enabled) && guidSame(&g, category) && !WhStrICmpW(mine, target)) {
                WCHAR name[40];
                WhWcsCopy(name, L"\\DosDevices\\WDMIF", 40);
                WhWcsAppendDec(name, i, 40);
                alias->Length = (USHORT)(WhWcsLen(name) * 2);
                alias->MaximumLength = alias->Length + 2;
                alias->Buffer = ExAllocatePool(PagedPool, alias->MaximumLength);
                if (!alias->Buffer) { status = STATUS_INSUFFICIENT_RESOURCES; break; }
                WhCopy(alias->Buffer, name, alias->MaximumLength);
                status = STATUS_SUCCESS;
                break;
            }
    ZwClose(list);
    return status;
}

/* ------------------------------------------------------------ resources */

static ULONG barCount(UCHAR header) { return (header & 0x7f) == 0 ? 6 : (header & 0x7f) == 1 ? 2 : 0; }

/* NT 3.1 without a PCI bus handler: read the firmware-assigned BARs. */
static NTSTATUS legacyResources(WH_PDO *pdo, PCM_RESOURCE_LIST *rawOut)
{
    ULONG bytes = sizeof(CM_RESOURCE_LIST) + 8 * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR), i, n = 0;
    PCM_RESOURCE_LIST raw = ExAllocatePool(PagedPool, bytes);
    PCM_PARTIAL_RESOURCE_DESCRIPTOR d;
    UCHAR line = pdo->Config[0x3c];
    if (!raw) return STATUS_INSUFFICIENT_RESOURCES;
    WhZero(raw, bytes);
    raw->Count = 1;
    raw->List[0].InterfaceType = PCIBus;
    raw->List[0].BusNumber = pdo->Bus;
    raw->List[0].PartialResourceList.Version = 1;
    raw->List[0].PartialResourceList.Revision = 1;
    d = raw->List[0].PartialResourceList.PartialDescriptors;
    for (i = 0; i < barCount(pdo->Config[0x0e]); ++i) {
        ULONG offset = 0x10 + 4 * i, value, size, ones = 0xffffffffUL, flags;
        WhCopy(&value, pdo->Config + offset, 4);
        if (!value) continue;
        /* Size the BAR with interrupts masked, then restore it. */
        __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
        configWrite(pdo->Bus, pdo->Slot, pdo->Function, &ones, offset, 4);
        configRead(pdo->Bus, pdo->Slot, pdo->Function, &size, offset, 4);
        configWrite(pdo->Bus, pdo->Slot, pdo->Function, &value, offset, 4);
        __asm__ volatile ("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
        if (value & 1) {
            size = ~(size & ~3UL) + 1;
            if (size > 0x10000) size &= 0xffff;
            d[n].Type = CmResourceTypePort;
            d[n].Flags = CM_RESOURCE_PORT_IO;
            d[n].u.Port.Start.QuadPart = value & ~3UL;
            d[n].u.Port.Length = size;
        } else {
            size = ~(size & ~15UL) + 1;
            d[n].Type = CmResourceTypeMemory;
            d[n].Flags = CM_RESOURCE_MEMORY_READ_WRITE;
            d[n].u.Memory.Start.QuadPart = value & ~15UL;
            d[n].u.Memory.Length = size;
            if ((value & 6) == 4) ++i;                 /* 64-bit BAR: upper half follows */
        }
        d[n].ShareDisposition = CmResourceShareDeviceExclusive;
        ++n;
    }
    if (line && line < 16 && pdo->Config[0x3d]) {
        d[n].Type = CmResourceTypeInterrupt;
        d[n].ShareDisposition = CmResourceShareShared;
        d[n].Flags = CM_RESOURCE_INTERRUPT_LEVEL_SENSITIVE;
        d[n].u.Interrupt.Level = line;
        d[n].u.Interrupt.Vector = line;
        d[n].u.Interrupt.Affinity = 0xffffffff;
        ++n;
    }
    raw->List[0].PartialResourceList.Count = n;
    *rawOut = raw;
    return STATUS_SUCCESS;
}

static ULONG listBytes(PCM_RESOURCE_LIST list)
{
    ULONG i, bytes = FIELD_OFFSET(CM_RESOURCE_LIST, List);
    PCM_FULL_RESOURCE_DESCRIPTOR full = list->List;
    for (i = 0; i < list->Count; ++i) {
        ULONG n = full->PartialResourceList.Count;
        ULONG b = FIELD_OFFSET(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList.PartialDescriptors) +
                  n * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR);
        bytes += b;
        full = (PCM_FULL_RESOURCE_DESCRIPTOR)((PUCHAR)full + b);
    }
    return bytes;
}

static NTSTATUS translate(WH_PDO *pdo, PCM_RESOURCE_LIST raw)
{
    ULONG bytes = listBytes(raw), i, j;
    PCM_RESOURCE_LIST cooked;
    PCM_FULL_RESOURCE_DESCRIPTOR full;
    INTERFACE_TYPE bus = legacyConfig ? Isa : PCIBus;
    ULONG busNumber = legacyConfig ? 0 : pdo->Bus;
    pdo->Raw = ExAllocatePool(NonPagedPool, bytes);
    cooked = ExAllocatePool(NonPagedPool, bytes);
    if (!pdo->Raw || !cooked) return STATUS_INSUFFICIENT_RESOURCES;
    WhCopy(pdo->Raw, raw, bytes);
    WhCopy(cooked, raw, bytes);
    pdo->Translated = cooked;
    pdo->ResourceBytes = bytes;
    full = cooked->List;
    for (i = 0; i < cooked->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = full->PartialResourceList.PartialDescriptors;
        for (j = 0; j < full->PartialResourceList.Count; ++j, ++d) {
            switch (d->Type) {
            case CmResourceTypePort: {
                ULONG space = 1;
                PHYSICAL_ADDRESS out;
                if (HalTranslateBusAddress(bus, busNumber, d->u.Port.Start, &space, &out)) {
                    d->u.Port.Start = out;
                    if (!space) { d->Type = CmResourceTypeMemory; d->Flags = CM_RESOURCE_MEMORY_READ_WRITE; }
                }
                WhLog("host:   port %x length %x\n", d->u.Port.Start.LowPart, d->u.Port.Length);
                break;
            }
            case CmResourceTypeMemory: {
                ULONG space = 0;
                PHYSICAL_ADDRESS out;
                if (HalTranslateBusAddress(bus, busNumber, d->u.Memory.Start, &space, &out)) d->u.Memory.Start = out;
                WhLog("host:   memory %x length %x\n", d->u.Memory.Start.LowPart, d->u.Memory.Length);
                break;
            }
            case CmResourceTypeInterrupt: {
                KIRQL irql;
                KAFFINITY affinity;
                ULONG level = d->u.Interrupt.Level, vector = d->u.Interrupt.Vector;
                d->u.Interrupt.Vector = HalGetInterruptVector(bus, busNumber, level, vector, &irql, &affinity);
                d->u.Interrupt.Level = irql;
                d->u.Interrupt.Affinity = affinity;
                d->Flags = CM_RESOURCE_INTERRUPT_LEVEL_SENSITIVE;
                d->ShareDisposition = CmResourceShareShared;
                WhLog("host:   interrupt line %u -> vector %x irql %u\n", level, d->u.Interrupt.Vector, irql);
                break;
            }
            default:
                break;
            }
        }
        full = (PCM_FULL_RESOURCE_DESCRIPTOR)d;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS assignResources(WH_PDO *pdo)
{
    PCM_RESOURCE_LIST raw = NULL;
    NTSTATUS status;
    WH_ASSIGN_SLOT assign = legacyConfig ? NULL : (WH_ASSIGN_SLOT)WhSystemRoutine("HalAssignSlotResources");
    if (assign) {
        status = assign(&WhHostRegistryPath, NULL, WhHostDriver, pdo->Self, PCIBus, pdo->Bus,
                        slotNumber(pdo->Slot, pdo->Function), &raw);
        if (!NT_SUCCESS(status)) {
            WhLog("host: HalAssignSlotResources failed %x, using firmware BARs\n", status);
            raw = NULL;
        } else {
            /* NT 3.51 and later may report PCI interrupt numbers of the HAL's
             * own encoding: keep them for HalGetInterruptVector. */
        }
    }
    if (!raw) {
        status = legacyResources(pdo, &raw);
        if (!NT_SUCCESS(status)) return status;
    }
    status = translate(pdo, raw);
    ExFreePool(raw);
    return status;
}

/* ------------------------------------------------------------ enumeration */

static WCHAR upper(WCHAR c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

static BOOLEAN matches(PCWSTR multi, PCWSTR candidates)
{
    PCWSTR a, b;
    for (a = multi; *a; a += WhWcsLen(a) + 1)
        for (b = candidates; *b; b += WhWcsLen(b) + 1) {
            PCWSTR x = a, y = b;
            while (*x && upper(*x) == upper(*y)) ++x, ++y;
            if (!*x && !*y) return TRUE;
        }
    return FALSE;
}

static void addId(PWCHAR multi, SIZE_T capacity, PCWSTR id)
{
    SIZE_T n = 0, len = WhWcsLen(id);
    while (multi[n]) n += WhWcsLen(multi + n) + 1;
    if (n + len + 2 > capacity) return;
    WhWcsCopy(multi + n, id, len + 1);
    multi[n + len + 1] = 0;
}

static void buildIds(WH_PDO *pdo)
{
    WCHAR id[80];
    USHORT vendor = *(PUSHORT)pdo->Config, device = *(PUSHORT)(pdo->Config + 2);
    ULONG subsys = *(PULONG)(pdo->Config + 0x2c);
    UCHAR rev = pdo->Config[8], prog = pdo->Config[9], sub = pdo->Config[10], base = pdo->Config[11];
    pdo->HardwareIds[0] = pdo->HardwareIds[1] = 0;
    pdo->CompatibleIds[0] = pdo->CompatibleIds[1] = 0;
#define START(x) (WhWcsCopy(id, L"PCI\\VEN_", 80), WhWcsAppendHex(id, vendor, 4, 80), WhWcsAppend(id, L"&DEV_", 80), WhWcsAppendHex(id, device, 4, 80))
    START(); WhWcsAppend(id, L"&SUBSYS_", 80); WhWcsAppendHex(id, subsys, 8, 80);
    WhWcsAppend(id, L"&REV_", 80); WhWcsAppendHex(id, rev, 2, 80); addId(pdo->HardwareIds, 256, id);
    START(); WhWcsAppend(id, L"&SUBSYS_", 80); WhWcsAppendHex(id, subsys, 8, 80); addId(pdo->HardwareIds, 256, id);
    START(); WhWcsAppend(id, L"&CC_", 80); WhWcsAppendHex(id, base, 2, 80); WhWcsAppendHex(id, sub, 2, 80);
    WhWcsAppendHex(id, prog, 2, 80); addId(pdo->HardwareIds, 256, id);
    START(); WhWcsAppend(id, L"&CC_", 80); WhWcsAppendHex(id, base, 2, 80); WhWcsAppendHex(id, sub, 2, 80); addId(pdo->HardwareIds, 256, id);
    START(); WhWcsAppend(id, L"&REV_", 80); WhWcsAppendHex(id, rev, 2, 80); addId(pdo->HardwareIds, 256, id);
    START(); addId(pdo->HardwareIds, 256, id);
#undef START
    WhWcsCopy(id, L"PCI\\VEN_", 80); WhWcsAppendHex(id, vendor, 4, 80); WhWcsAppend(id, L"&CC_", 80);
    WhWcsAppendHex(id, base, 2, 80); WhWcsAppendHex(id, sub, 2, 80); addId(pdo->CompatibleIds, 128, id);
    WhWcsCopy(id, L"PCI\\CC_", 80); WhWcsAppendHex(id, base, 2, 80); WhWcsAppendHex(id, sub, 2, 80);
    WhWcsAppendHex(id, prog, 2, 80); addId(pdo->CompatibleIds, 128, id);
    WhWcsCopy(id, L"PCI\\CC_", 80); WhWcsAppendHex(id, base, 2, 80); WhWcsAppendHex(id, sub, 2, 80); addId(pdo->CompatibleIds, 128, id);
}

static BOOLEAN claimed(ULONG bus, ULONG slot, ULONG function)
{
    ULONG i;
    for (i = 0; i < pdoCount; ++i) {
        WH_PDO *p = pdos[i]->DeviceExtension;
        if (p->Bus == bus && p->Slot == slot && p->Function == function) return TRUE;
    }
    return FALSE;
}

/* ------------------------------------------------- INF AddReg settings */

/* Copies the values and subkeys of one registry key into another. */
#define WH_COPY_BUFFER (sizeof(KEY_VALUE_FULL_INFORMATION) + 1024)
static void copyTree(HANDLE from, HANDLE to, ULONG depth)
{
    /* Pool, not stack: NT 3.1's 12 KB kernel stacks overflowed (double fault). */
    PUCHAR buffer = WhAlloc(PagedPool, WH_COPY_BUFFER);
    ULONG index, got;
    if (!buffer) return;
    for (index = 0;; ++index) {
        KEY_VALUE_FULL_INFORMATION *v = (KEY_VALUE_FULL_INFORMATION *)buffer;
        UNICODE_STRING name;
        if (!NT_SUCCESS(ZwEnumerateValueKey(from, index, KeyValueFullInformation, v, WH_COPY_BUFFER, &got))) break;
        name.Buffer = v->Name;
        name.Length = name.MaximumLength = (USHORT)v->NameLength;
        ZwSetValueKey(to, &name, 0, v->Type, (PUCHAR)v + v->DataOffset, v->DataLength);
    }
    for (index = 0; depth <= 4; ++index) {
        KEY_BASIC_INFORMATION *k = (KEY_BASIC_INFORMATION *)buffer;
        PWCHAR child = (PWCHAR)(buffer + WH_COPY_BUFFER - 160);
        HANDLE a, b;
        ULONG n;
        if (!NT_SUCCESS(ZwEnumerateKey(from, index, KeyBasicInformation, k, WH_COPY_BUFFER - 162, &got))) break;
        n = k->NameLength / 2u < 63 ? k->NameLength / 2u : 63;
        WhCopy(child, k->Name, n * 2);
        child[n] = 0;
        if (NT_SUCCESS(WhOpenKey(&a, from, child, FALSE))) {
            if (NT_SUCCESS(WhOpenKey(&b, to, child, TRUE))) { copyTree(a, b, depth + 1); ZwClose(b); }
            ZwClose(a);
        }
    }
    WhFree(buffer);
}

/* Opens a relative path one component at a time: NT 3.1 took a double
 * fault opening a multi-component relative path whose middle key did not
 * exist. */
static NTSTATUS openPath(HANDLE root, PCWSTR path, PHANDLE key)
{
    WCHAR part[100];
    HANDLE current = root, next;
    NTSTATUS status = STATUS_OBJECT_NAME_NOT_FOUND;
    while (*path) {
        ULONG n = 0;
        while (*path && *path != L'\\' && n < 99) part[n++] = *path++;
        part[n] = 0;
        if (*path == L'\\') ++path;
        status = WhOpenKey(&next, current, part, FALSE);
        if (current != root) ZwClose(current);
        if (!NT_SUCCESS(status)) return status;
        current = next;
    }
    if (current == root) return STATUS_OBJECT_NAME_NOT_FOUND;
    *key = current;
    return status;
}

/* Opens Drivers\<service>\AddReg\<id>\<part>; HOSTCTL stores there the
 * HKR entries of the INF install section for each hardware ID ('\' in the
 * ID becomes '#'). */
static NTSTATUS openAddReg(WH_DRIVER *driver, PCWSTR id, PCWSTR part, PHANDLE key)
{
    WCHAR path[260];
    HANDLE root;
    NTSTATUS status;
    SIZE_T i;
    WhWcsCopy(path, L"Drivers\\", 260);
    WhWcsAppend(path, driver->Service, 260);
    WhWcsAppend(path, L"\\AddReg\\", 260);
    i = WhWcsLen(path);
    WhWcsAppend(path, id, 260);
    for (; path[i]; ++i) if (path[i] == L'\\') path[i] = L'#';
    if (part) { WhWcsAppend(path, L"\\", 260); WhWcsAppend(path, part, 260); }
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE);
    if (!NT_SUCCESS(status)) return status;
    status = openPath(root, path, key);
    ZwClose(root);
    return status;
}

/* Applies the INF settings of the most specific matching ID to the
 * device's driver key (PLUGPLAY_REGKEY_DRIVER) and hardware key. */
static void applyAddReg(WH_DRIVER *driver, WH_PDO *pdo)
{
    PCWSTR lists[2], id;
    ULONG l;
    HANDLE source, target;
    lists[0] = pdo->HardwareIds;
    lists[1] = pdo->CompatibleIds;
    for (l = 0; l < 2 && !pdo->AddRegId[0]; ++l)
        for (id = lists[l]; *id && !pdo->AddRegId[0]; id += WhWcsLen(id) + 1)
            if (NT_SUCCESS(openAddReg(driver, id, NULL, &source))) { ZwClose(source); WhWcsCopy(pdo->AddRegId, id, 96); }
    if (!pdo->AddRegId[0]) return;
    if (NT_SUCCESS(openAddReg(driver, pdo->AddRegId, L"Driver", &source))) {
        if (NT_SUCCESS(WhOpenDeviceKey(pdo->Self, FALSE, KEY_ALL_ACCESS, &target))) { copyTree(source, target, 0); ZwClose(target); }
        ZwClose(source);
    }
    if (NT_SUCCESS(openAddReg(driver, pdo->AddRegId, L"Hardware", &source))) {
        if (NT_SUCCESS(WhOpenDeviceKey(pdo->Self, TRUE, KEY_ALL_ACCESS, &target))) { copyTree(source, target, 0); ZwClose(target); }
        ZwClose(source);
    }
    WhLog("host: INF settings of %S applied\n", pdo->AddRegId);
}

/* Copies an interface's INF settings (FriendlyName, CLSID) into its entry. */
static void interfaceAddReg(WH_PDO *pdo, PCWSTR reference, HANDLE entry)
{
    WCHAR part[80];
    HANDLE source;
    if (!pdo->AddRegId[0] || !reference || !*reference) return;
    WhWcsCopy(part, L"Interfaces\\", 80);
    WhWcsAppend(part, reference, 80);
    if (NT_SUCCESS(openAddReg(pdo->Driver, pdo->AddRegId, part, &source))) {
        copyTree(source, entry, 0);
        ZwClose(source);
    }
}

static NTSTATUS createPdo(WH_DRIVER *driver, ULONG bus, ULONG slot, ULONG function, PUCHAR config, PDEVICE_OBJECT *out)
{
    WCHAR name[32], link[32];
    UNICODE_STRING n, l;
    PDEVICE_OBJECT device;
    WH_PDO *pdo;
    NTSTATUS status;
    ULONG index = pdoCount;
    if (index >= sizeof(pdos) / sizeof(pdos[0])) return STATUS_INSUFFICIENT_RESOURCES;
    WhWcsCopy(name, L"\\Device\\WdmPdo", 32); WhWcsAppendDec(name, index, 32);
    WhWcsCopy(link, L"\\DosDevices\\WDMPDO", 32); WhWcsAppendDec(link, index, 32);
    RtlInitUnicodeString(&n, name);
    status = IoCreateDevice(WhHostDriver, sizeof(WH_PDO), &n, FILE_DEVICE_BUS_EXTENDER, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    WhAdoptDevice(WhBusDriver, device);
    pdo = device->DeviceExtension;
    WhZero(pdo, sizeof(*pdo));
    pdo->Tag = WH_TAG_PDO;
    pdo->Index = index;
    pdo->Bus = bus; pdo->Slot = slot; pdo->Function = function;
    pdo->Legacy = legacyConfig;
    pdo->Interface = legacyConfig ? Isa : PCIBus;
    WhCopy(pdo->Config, config, 256);
    pdo->Driver = driver;
    pdo->Self = device;
    pdo->Power = PowerDeviceD0;
    WhWcsCopy(pdo->Name, name, 32);
    WhWcsCopy(pdo->Link, link, 32);
    WhWcsCopy(pdo->InstanceId, L"", 16); WhWcsAppendDec(pdo->InstanceId, index, 16);
    WhWcsCopy(pdo->Location, L"PCI bus ", 64); WhWcsAppendDec(pdo->Location, bus, 64);
    WhWcsAppend(pdo->Location, L", device ", 64); WhWcsAppendDec(pdo->Location, slot, 64);
    WhWcsAppend(pdo->Location, L", function ", 64); WhWcsAppendDec(pdo->Location, function, 64);
    buildIds(pdo);
    device->Flags |= DO_POWER_PAGABLE;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    RtlInitUnicodeString(&l, link);
    IoCreateSymbolicLink(&l, &n);
    pdos[pdoCount++] = device;
    *out = device;
    return STATUS_SUCCESS;
}

static NTSTATUS startStack(WH_DRIVER *driver, PDEVICE_OBJECT pdoDevice)
{
    WH_PDO *pdo = pdoDevice->DeviceExtension;
    WH_ADD_DEVICE add = (WH_ADD_DEVICE)driver->Object->DriverExtension->AddDevice;
    DEVICE_CAPABILITIES caps;
    NTSTATUS status;
    POWER_STATE power;
    PDEVICE_OBJECT d;
    if (!add) { WhLog("host: %S has no AddDevice routine\n", driver->Service); return STATUS_INVALID_DEVICE_REQUEST; }
    if (!pdo->UsbId) {
        status = assignResources(pdo);
        if (!NT_SUCCESS(status)) return status;
    }
    status = add(driver->Object, pdoDevice);
    WhLog("host: %S AddDevice -> %x\n", driver->Service, status);
    if (!NT_SUCCESS(status)) return status;
    for (d = pdoDevice->AttachedDevice; d; d = d->AttachedDevice) d->Flags &= ~DO_DEVICE_INITIALIZING;
    WhZero(&caps, sizeof(caps));
    caps.Size = sizeof(caps);
    caps.Version = 1;
    caps.Address = caps.UINumber = (ULONG)-1;
    status = WhSendPnp(pdoDevice, IRP_MN_QUERY_CAPABILITIES, &caps, NULL, NULL);
    WhLog("host: query capabilities -> %x\n", status);
    status = WhSendPnp(pdoDevice, IRP_MN_START_DEVICE, pdo->Raw, pdo->Translated, NULL);
    WhLog("host: %S start device -> %x\n", driver->Service, status);
    if (!NT_SUCCESS(status)) return status;
    power.SystemState = PowerSystemWorking;
    WhSendPower(pdoDevice, IRP_MN_SET_POWER, SystemPowerState, power);
    driver->Devices++;
    return STATUS_SUCCESS;
}

/* A physical device object for a USB device of WINUSB that a hosted driver's INF lists
 * (husb.c, from its worker thread): USB hardware and compatible IDs as usbhub.sys gives them,
 * no resources; the driver's URBs go to WhUsbInternalControl. */
NTSTATUS WhPnpStartUsb(WH_DRIVER *driver, ULONG usbId, USHORT vid, USHORT pid, USHORT rev, UCHAR cls, UCHAR sub,
                       UCHAR proto, PVOID usb, PDEVICE_OBJECT *out)
{
    static UCHAR none[256];
    WCHAR id[80];
    PDEVICE_OBJECT device;
    WH_PDO *pdo;
    NTSTATUS status = createPdo(driver, 0, 0, 0, none, &device);
    if (!NT_SUCCESS(status)) return status;
    pdo = device->DeviceExtension;
    pdo->UsbId = usbId;
    pdo->Usb = usb;
    pdo->Interface = PNPBus;
    pdo->HardwareIds[0] = pdo->HardwareIds[1] = 0;
    pdo->CompatibleIds[0] = pdo->CompatibleIds[1] = 0;
#define VIDPID() (WhWcsCopy(id, L"USB\\VID_", 80), WhWcsAppendHex(id, vid, 4, 80), WhWcsAppend(id, L"&PID_", 80), WhWcsAppendHex(id, pid, 4, 80))
    VIDPID(); WhWcsAppend(id, L"&REV_", 80); WhWcsAppendHex(id, rev, 4, 80); addId(pdo->HardwareIds, 256, id);
    VIDPID(); addId(pdo->HardwareIds, 256, id);
#undef VIDPID
    WhWcsCopy(id, L"USB\\Class_", 80); WhWcsAppendHex(id, cls, 2, 80); WhWcsAppend(id, L"&SubClass_", 80);
    WhWcsAppendHex(id, sub, 2, 80); WhWcsAppend(id, L"&Prot_", 80); WhWcsAppendHex(id, proto, 2, 80); addId(pdo->CompatibleIds, 128, id);
    WhWcsCopy(id, L"USB\\Class_", 80); WhWcsAppendHex(id, cls, 2, 80); WhWcsAppend(id, L"&SubClass_", 80);
    WhWcsAppendHex(id, sub, 2, 80); addId(pdo->CompatibleIds, 128, id);
    WhWcsCopy(id, L"USB\\Class_", 80); WhWcsAppendHex(id, cls, 2, 80); addId(pdo->CompatibleIds, 128, id);
    WhWcsCopy(pdo->Location, L"WINUSB device ", 64); WhWcsAppendDec(pdo->Location, usbId, 64);
    applyAddReg(driver, pdo);
    status = startStack(driver, device);
    WhLog("host: %S on USB device %u (%04x:%04x) -> %x\n", driver->Service, usbId, vid, pid, status);
    *out = device;
    return status;
}

NTSTATUS WhPnpStartDriver(WH_DRIVER *driver)
{
    ULONG bus, slot, function, found = 0;
    probeConfig();
    if (!driver->HardwareIds) return STATUS_SUCCESS;
    if (legacyConfig && *processorCount != 1) return STATUS_NOT_SUPPORTED;
    for (bus = 0; bus < 4; ++bus)
        for (slot = 0; slot < 32; ++slot)
            for (function = 0; function < 8; ++function) {
                UCHAR config[256];
                WH_PDO probe;
                PDEVICE_OBJECT device;
                NTSTATUS status;
                if (configRead(bus, slot, function, config, 0, 256) < 64 || *(PUSHORT)config == 0xffff ||
                    *(PUSHORT)config == 0) {
                    if (!function) break;
                    continue;
                }
                WhCopy(probe.Config, config, 256);
                buildIds(&probe);
                if (matches(driver->HardwareIds, probe.HardwareIds) || matches(driver->HardwareIds, probe.CompatibleIds)) {
                    if (claimed(bus, slot, function)) continue;
                    WhLog("host: %S matches PCI %u:%u.%u %S\n", driver->Service, bus, slot, function, probe.HardwareIds);
                    status = createPdo(driver, bus, slot, function, config, &device);
                    if (NT_SUCCESS(status)) applyAddReg(driver, WhPdoFromDevice(device));
                    if (NT_SUCCESS(status)) status = startStack(driver, device);
                    if (NT_SUCCESS(status)) ++found;
                }
                if (!function && !(config[0x0e] & 0x80)) break;
            }
    return found ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}
