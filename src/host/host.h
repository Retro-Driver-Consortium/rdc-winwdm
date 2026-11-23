/* WINWDM driver host (WDMHOST.SYS) for native x86 NT 3.1 - 4.0.
 *
 * The host maps unmodified WDM .SYS images itself, resolves their imports
 * against the running NTOSKRNL/HAL and its own NTOSKRNL, HAL, PORTCLS, KS and
 * USBD emulation, and drives them through a small Plug and Play manager that
 * enumerates the PCI bus. */
#ifndef WINWDM_HOST_H
#define WINWDM_HOST_H

#define _KSDDK_
#include "../kernel/nt_legacy.h"
#include <ntimage.h>

/* The stdcall entry points of NT 3.1 - 4.0 instead of the DDK's macros. */
#undef KeRaiseIrql
#undef KeLowerIrql
#undef KeAcquireSpinLockAtDpcLevel
#undef KeReleaseSpinLockFromDpcLevel
NTHALAPI VOID NTAPI KeRaiseIrql(KIRQL level, PKIRQL previous);
NTHALAPI VOID NTAPI KeLowerIrql(KIRQL level);
NTKERNELAPI VOID NTAPI KeAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock);
NTKERNELAPI VOID NTAPI KeReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock);

#define WH_TAG_PDO 0x4f44504bUL        /* 'KPDO' */
#define WH_TAG_CONTROL 0x4c43484bUL    /* 'KHCL' */
#define WH_MAX_NAME 64

typedef struct {
    const char *Name;
    PVOID Address;
} WH_EXPORT;

typedef struct WH_MODULE {
    struct WH_MODULE *Next;
    char Name[WH_MAX_NAME];            /* lower-case base name */
    PUCHAR Base;
    ULONG Size;
    PVOID Allocation;                  /* host-mapped images only */
    BOOLEAN Hosted;
} WH_MODULE;

typedef struct WH_DRIVER {
    struct WH_DRIVER *Next;
    WCHAR Service[WH_MAX_NAME];        /* name of the configuration subkey */
    UNICODE_STRING RegistryPath;       /* passed to DriverEntry */
    UNICODE_STRING DriverName;         /* \Driver\<name> */
    WH_MODULE *Image;
    PDRIVER_OBJECT Object;             /* host-made driver object */
    PVOID ObjectBlock;
    PWCHAR HardwareIds;                /* REG_MULTI_SZ, upper case */
    ULONG Devices;
    struct WH_EXTENSION *Extensions;
} WH_DRIVER;

typedef struct WH_EXTENSION {
    struct WH_EXTENSION *Next;
    PVOID Id;
    ULONG Size;
    /* driver data follows */
} WH_EXTENSION;

/* Device extension of the PCI physical device objects the host creates. */
typedef struct WH_PDO {
    ULONG Tag;
    ULONG Index;
    ULONG Bus, Slot, Function;
    BOOLEAN Legacy;                    /* config mechanism 1 without a PCI HAL handler */
    INTERFACE_TYPE Interface;          /* for HAL translation and DMA adapters */
    UCHAR Config[256];
    PCM_RESOURCE_LIST Raw, Translated;
    ULONG ResourceBytes;
    WCHAR HardwareIds[256];
    WCHAR CompatibleIds[128];
    WCHAR InstanceId[16];
    WCHAR Location[64];
    WCHAR Name[32];                    /* \Device\WdmPdoN */
    WCHAR AddRegId[96];                /* Drivers\<svc>\AddReg subkey used for this device */
    WCHAR Link[32];                    /* \DosDevices\WDMPDON */
    WH_DRIVER *Driver;
    PDEVICE_OBJECT Self;
    BOOLEAN Started;
    ULONG Interfaces;
    DEVICE_POWER_STATE Power;
    ULONG UsbId;                       /* a USB device of WINUSB (husb.c), 0: a PCI function */
    PVOID Usb;                         /* husb.c's state of that device */
} WH_PDO;

extern PDRIVER_OBJECT WhHostDriver;
extern UNICODE_STRING WhHostRegistryPath;
extern WH_MODULE *WhModules;
extern WH_DRIVER *WhDrivers;
extern ULONG WhNtVersion;              /* 0x0310, 0x0350, 0x0351, 0x0400 */

/* hlog.c */
void WhLog(const char *format, ...);
void WhLogV(const char *format, __builtin_va_list args);
void WhLogWide(const char *prefix, PCWSTR text, ULONG chars);

/* hload.c */
NTSTATUS WhFindSystemModules(PDRIVER_OBJECT self);
WH_MODULE *WhFindModule(const char *name);
PVOID WhModuleExport(WH_MODULE *module, const char *name, USHORT ordinal, BOOLEAN byOrdinal);
PVOID WhSystemRoutine(const char *name);
NTSTATUS WhLoadImage(PCUNICODE_STRING path, const char *baseName, WH_MODULE **out);
NTSTATUS WhReadFile(PCUNICODE_STRING path, PVOID *data, ULONG *size);

/* hport.c */
extern ULONG WhPortQuirks;
PVOID WhPortWrap(const char *name, PVOID address);

/* hexport.c */
PVOID WhResolveImport(const char *module, const char *name);
extern const WH_EXPORT WhPortClsExports[], WhKsExports[], WhUsbdExports[];

/* hdriver.c */
NTSTATUS WhCreateDriver(WH_DRIVER *driver);
WH_DRIVER *WhDriverFromObject(PDRIVER_OBJECT object);
PDRIVER_OBJECT WhRealDriver(PDRIVER_OBJECT object);
NTSTATUS NTAPI WhIoCreateDevice(PDRIVER_OBJECT driver, ULONG extension, PUNICODE_STRING name,
    DEVICE_TYPE type, ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device);
NTSTATUS NTAPI WhInvalidRequest(PDEVICE_OBJECT device, PIRP irp);
ULONG WhMajorFunctions(PDRIVER_OBJECT object);
extern PDRIVER_OBJECT WhBusDriver;
NTSTATUS WhCreateBusDriver(PDRIVER_DISPATCH dispatch);
void WhAdoptDevice(PDRIVER_OBJECT object, PDEVICE_OBJECT device);

/* hpnp.c */
NTSTATUS WhPnpStartDriver(WH_DRIVER *driver);
NTSTATUS WhPnpStartUsb(WH_DRIVER *driver, ULONG usbId, USHORT vid, USHORT pid, USHORT rev, UCHAR cls, UCHAR sub,
                       UCHAR proto, PVOID usb, PDEVICE_OBJECT *out);
/* husb.c */
NTSTATUS WhUsbInternalControl(WH_PDO *pdo, PIRP irp);
NTSTATUS NTAPI WhPdoDispatch(PDEVICE_OBJECT device, PIRP irp);
WH_PDO *WhPdoFromDevice(PDEVICE_OBJECT device);
NTSTATUS WhSendPnp(PDEVICE_OBJECT top, UCHAR minor, PVOID arg1, PVOID arg2, ULONG_PTR *information);
NTSTATUS WhSendPower(PDEVICE_OBJECT top, UCHAR minor, POWER_STATE_TYPE type, POWER_STATE state);
NTSTATUS WhCallSync(PDEVICE_OBJECT device, PIRP irp);
ULONG WhPciRead(WH_PDO *pdo, PVOID buffer, ULONG offset, ULONG length);
ULONG WhPciWrite(WH_PDO *pdo, PVOID buffer, ULONG offset, ULONG length);
NTSTATUS NTAPI WhIoGetDeviceProperty(PDEVICE_OBJECT device, DEVICE_REGISTRY_PROPERTY property,
    ULONG length, PVOID buffer, PULONG result);
NTSTATUS NTAPI WhIoRegisterDeviceInterface(PDEVICE_OBJECT pdo, CONST GUID *category,
    PUNICODE_STRING reference, PUNICODE_STRING link);
NTSTATUS NTAPI WhIoSetDeviceInterfaceState(PUNICODE_STRING link, BOOLEAN enable);
NTSTATUS NTAPI WhIoOpenDeviceRegistryKey(PDEVICE_OBJECT device, ULONG type, ACCESS_MASK access, PHANDLE key);
NTSTATUS WhOpenDeviceKey(PDEVICE_OBJECT device, BOOLEAN hardware, ACCESS_MASK access, PHANDLE key);
PDEVICE_OBJECT WhBottomDevice(PDEVICE_OBJECT device);

/* hdma.c */
PDMA_ADAPTER NTAPI WhIoGetDmaAdapter(PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION description, PULONG mapRegisters);
PDMA_ADAPTER WhGetDmaAdapter(PDEVICE_OBJECT device, PDEVICE_DESCRIPTION description, PULONG mapRegisters);

/* hkernel.c */
NTSTATUS WhKernelInit(void);
PVOID WhAlloc(POOL_TYPE pool, SIZE_T bytes);
void WhFree(PVOID block);
void WhZero(PVOID block, SIZE_T bytes);
void WhCopy(PVOID to, const VOID *from, SIZE_T bytes);
int WhStrICmp(const char *a, const char *b);
SIZE_T WhStrLen(const char *text);
SIZE_T WhWcsLen(PCWSTR text);
void WhWcsCopy(PWCHAR to, PCWSTR from, SIZE_T capacity);
void WhWcsAppend(PWCHAR to, PCWSTR from, SIZE_T capacity);
void WhWcsAppendHex(PWCHAR to, ULONG value, int digits, SIZE_T capacity);
void WhWcsAppendDec(PWCHAR to, ULONG value, SIZE_T capacity);
LONG WhInterlockedAdd(volatile LONG *value, LONG add);
NTSTATUS WhOpenKey(PHANDLE key, HANDLE root, PCWSTR path, BOOLEAN create);
NTSTATUS WhSetValue(HANDLE key, PCWSTR name, ULONG type, const VOID *data, ULONG bytes);
NTSTATUS WhQueryValue(HANDLE key, PCWSTR name, PULONG type, PVOID data, PULONG bytes);
void WhInvokeDpcWait(void);

/* hmain.c */
extern KSPIN_LOCK WhGlobalLock;

/* husb.c: WINUSB client bridge */
NTSTATUS WhUsbBridgeStart(void);
ULONG WhUsbList(PVOID buffer, ULONG capacity);

/* PortCls / KS (pc*.c) */
NTSTATUS WhPortClsInit(void);

#endif
