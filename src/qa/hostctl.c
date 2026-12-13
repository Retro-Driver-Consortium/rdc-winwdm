/* HOSTCTL.EXE - configures the WINWDM driver host (WDMHOST.SYS) on native
 * NT 3.1 - 4.0 and exercises the Kernel Streaming audio filters it exposes.
 * The ndis51 and wdm120 commands also configure loader-stub adoption on
 * Windows 2000. On Windows 98 Second Edition and Me, ndis51 adopts a Net
 * instance using a companion that matches the installed driver.
 *
 *   HOSTCTL ndis95 adopt NNNN | release NNNN | release all | scan | inuse
 *                            manage per-adapter NDIS stubs on Windows 95
 *   HOSTCTL ndis51 adopt SERVICE|NNNN
 *   HOSTCTL ndis51 release SERVICE|NNNN
 *   HOSTCTL ndis51 version SERVICE|NNNN 0|1
 *     Adoption inherits the kit's machine-wide Ndis51ReportVersion. Version
 *     writes the explicit override WkNdis51ReportVersion for the adopted
 *     adapter (0 for 5.0, 1 for 5.1). Release clears the override.
 *   HOSTCTL ndis51 transact recover
 *   HOSTCTL ndis51 transact adopt SERVICE [0|1]
 *   HOSTCTL ndis51 transact release SERVICE
 *   HOSTCTL ndis51 transact version SERVICE 0|1
 *   HOSTCTL ndis51 transact uninstall
 *                            journal and recover device and adoption changes
 *                            under one lock on Windows 2000, XP and Server
 *                            2003 (adopt only on Windows 2000). A level given
 *                            to adopt is written as the adapter's explicit
 *                            override; Setup gives none. Exit 0 done,
 *                            1 operation failed, 2 usage or unsupported OS,
 *                            3 (adopt) USBD.SYS missing, adoption skipped,
 *                            4 recovery outstanding, 5 another service is
 *                            recorded, 6 transaction lock timed out, 7 a
 *                            miniport is still adopted or the services could
 *                            not be read (uninstall and scan), or
 *                            the lock failed other than by a timeout (scan).
 *                            On Windows 2000 release and uninstall exit 8
 *                            when a released miniport would lack an import
 *                            the system does not export, 9 when whether it
 *                            binds could not be established.
 *   HOSTCTL ndis51 devices SERVICE disable|enable
 *   HOSTCTL ndis51 inuse       print the miniports still adopted through the
 *                            loader stubs; exit 0 when none is left, 1 when
 *                            some remain (each named), 2 when a key or value
 *                            could not be read
 *   HOSTCTL ndis51 oldstub     for Setup on Windows 2000: delete the exact
 *                            System32\drivers\WKN51K.SYS left by v1.2;
 *                            exit 0 deleted, 1 absent, 2 another file,
 *                            3 unreadable, 4 deletion could not be confirmed
 *   HOSTCTL ndis51 native [FILE]  for the uninstaller on Windows 2000: whether
 *                            each adopted miniport the system would load
 *                            (Start below 3, or a device instance, present
 *                            or not, naming its service) binds on this
 *                            Windows once released (its saved original's
 *                            imports against the system's own modules,
 *                            forwarders followed); exit 0 all would, 1 some
 *                            would not (each named), 2 unreadable. FILE, when
 *                            given, receives the names or the reason. ndis51
 *                            release refuses (exit 2) the same case.
 *
 *   HOSTCTL wdm120 adopt SERVICE
 *   HOSTCTL wdm120 release SERVICE
 *   HOSTCTL wdm120 inuse       the WDM 1.20 loader stubs (Windows 2000 only),
 *                            mirroring the ndis51 forms above
 *   HOSTCTL wdm120 placed      the kit's record of the stubs it placed on
 *                            Windows 2000, for the uninstaller: exit 0 none,
 *                            100 + the count of files moved, 2 unreadable
 *   HOSTCTL wdm120 mark        the uninstaller's take of the kit's mark for
 *                            the stubs, made only if not there (adopt takes
 *                            it too): exit 0 made, 1 there, 2 failed
 *
 *   HOSTCTL probe key KEY    print the read result and counts for an HKLM key
 *   HOSTCTL probe file PATH  print file attributes or the Windows error
 *
 *   HOSTCTL install NAME SYSFILE [/inf INFFILE ...] [/quirks N] [HWID ...] [/parse]
 *                            several /inf options may be given; the hardware
 *                            IDs of all of them are recorded
 *                            /parse prints the INF settings and IDs without installing
 *   HOSTCTL remove NAME
 *                            remove the driver's imported INF settings and
 *                            registration at next host start; exit 1 on a
 *                            registry error, 2 for an invalid name
 *   HOSTCTL host register    register the host's service alone, the service
 *                            made or found first and WDMHOST.SYS copied to
 *                            System32\Drivers only when made; exit 0 made the
 *                            service, 1 found it already there (left as found),
 *                            2 failed
 *   HOSTCTL host unregister  stop the host if it can, delete the service and
 *                            WDMHOST.SYS; nonzero when the service or the image
 *                            cannot be removed, what was not removed stays
 *   HOSTCTL start            start the host service (demand start)
 *   HOSTCTL boot [auto]      start the host with the system (system start),
 *                            or with "auto" from the Service Control Manager;
 *                            NT 3.1 keeps demand start (WDMWAVE.DLL starts it)
 *   HOSTCTL log [/saved]     print the host's diagnostic log, or with /saved
 *                            the log the host saved at its last shutdown
 *   HOSTCTL controllers [/machine]  list hosted PCI USB controllers and ports
 *   HOSTCTL tree             print the host's device tree with node numbers
 *   HOSTCTL eject N          ask the host to remove node N
 *   HOSTCTL restart N        ask the host to stop and start node N again
 *   HOSTCTL rescan [N]       ask the host to enumerate node N's children
 *                            again, or those of every node
 *   HOSTCTL busctl add N | del N | stat | fail
 *                            add or take away test child N of WKBUS.SYS
 *                            (src/qa/bus_test.c), show its children, or make
 *                            its bus FDO's next start fail
 *   HOSTCTL busctl watch N | veto N | custom N | async N | refuse N
 *                            WKBUS.SYS's target device notification on child
 *                            N: watch it, watch it refusing every query,
 *                            report a custom event on it synchronously or
 *                            not, or have its PDO refuse its next query
 *   HOSTCTL hold PATH SECONDS
 *                            open PATH (\\.\WDMIF3, say) and keep it open
 *                            that long, for a surprise removal with a handle
 *                            open
 *   HOSTCTL list             list the device interfaces the host registered
 *   HOSTCTL play [SECONDS] [REFERENCE] [RATE]
 *                            render a 997 Hz (left) / 1511 Hz (right) tone
 *                            through the first matching KS render pin
 *   HOSTCTL record [SECONDS] [REFERENCE] [RATE] [WAVFILE]
 *                            capture 16-bit stereo through the first KS
 *                            capture pin and optionally save it
 *   HOSTCTL wave install|remove
 *                            copy WDMWAVE.DLL to System32 and register it as
 *                            a WinMM wave driver ([Drivers32] waveN)
 *   HOSTCTL selftest         run the host's kernel service self test
 *   HOSTCTL usb              USB devices the host sees through WINUSB's client
 *                            interface (descriptor read through the bridge)
 *   HOSTCTL kstest [REFERENCE] [RATE]
 *   HOSTCTL midi [REFERENCE]           KS MIDI render (timed) and capture pins
 *                            clock, events (end of stream, looped position,
 *                            clock marks) and cancellation of queued
 *                            stream requests on a render pin
 */
#include "../host/hcontrol.h"
#include "../include/wkwdfx_ledger.h"
#define HOST_KEY "System\\CurrentControlSet\\Services\\WDMHOST"
#ifndef HOSTCTL_KMDF_TEST
#include <windows.h>
#include <winsvc.h>
#include <setupapi.h>
#include <ddk/cfg.h>
#include <winioctl.h>
#include "wkrt.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "hostctl_lib.h"
#include "hostctl_ndis6_win.h"
#include "hostctl_inf.h"
#include "wkwdfx/wkwdfx_win.h"
#include "hostctl_inventory.h"
#include "hostctl_midi_profile.h"
#include "hostctl_events.h"

int HcCollectCommand(int argc, char **argv);

#include "../include/wkvercap.h"
#define WH_LEVEL_CONSTANTS_ONLY
#include "../host/htree.h"
#undef WH_LEVEL_CONSTANTS_ONLY

#define WH_IOCTL_LOG CTL_CODE(FILE_DEVICE_UNKNOWN, 0x900, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_STATUS CTL_CODE(FILE_DEVICE_UNKNOWN, 0x901, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_SELFTEST CTL_CODE(FILE_DEVICE_UNKNOWN, 0x902, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_USB CTL_CODE(FILE_DEVICE_UNKNOWN, 0x903, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_TREE CTL_CODE(FILE_DEVICE_UNKNOWN, 0x904, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_SAVEDLOG CTL_CODE(FILE_DEVICE_UNKNOWN, 0x908, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_LEVELS CTL_CODE(FILE_DEVICE_UNKNOWN, 0x909, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_ALL_NODES 0xFFFFFFFFUL
typedef struct {
    ULONG Id;
    USHORT Vid, Pid, BcdDevice, BcdUsb;
    UCHAR Class, SubClass, Protocol, Speed;
    UCHAR NumInterfaces, MaxPacket0, Configurations, DescriptorStatus;
    ULONG DeviceStatus;
    char Product[48];
    char Match[64];
} WH_USB_DEVICE;
#define IOCTL_KS_PROPERTY CTL_CODE(0x2f, 0x000, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_KS_WRITE_STREAM CTL_CODE(0x2f, 0x004, METHOD_NEITHER, FILE_WRITE_ACCESS)
#define IOCTL_KS_READ_STREAM CTL_CODE(0x2f, 0x005, METHOD_NEITHER, FILE_READ_ACCESS)
#define IOCTL_KS_ENABLE_EVENT CTL_CODE(0x2f, 0x001, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_KS_DISABLE_EVENT CTL_CODE(0x2f, 0x002, METHOD_NEITHER, FILE_ANY_ACCESS)

typedef struct { GUID Set; ULONG Id; ULONG Flags; } KSPROPERTY;
typedef struct { KSPROPERTY Property; ULONG PinId; ULONG Reserved; } KSP_PIN;
typedef struct { KSPROPERTY Property; ULONG NodeId; ULONG Reserved; } KSNODEPROPERTY;
typedef struct { KSNODEPROPERTY NodeProperty; LONG Channel; ULONG Reserved; } KSNODEPROPERTY_AUDIO_CHANNEL;
typedef struct { GUID Set; ULONG Id; ULONG Flags; } KSIDENTIFIER;
typedef struct { ULONG Size; ULONG Count; } KSMULTIPLE_ITEM;
typedef struct { ULONG PriorityClass; ULONG PrioritySubClass; } KSPRIORITY;
typedef struct { KSIDENTIFIER Interface; KSIDENTIFIER Medium; ULONG PinId; HANDLE PinToHandle; KSPRIORITY Priority; } KSPIN_CONNECT;
typedef struct { ULONG FormatSize, Flags, SampleSize, Reserved; GUID MajorFormat, SubFormat, Specifier; } KSDATAFORMAT;
typedef struct { KSDATAFORMAT DataRange; ULONG MaximumChannels, MinimumBitsPerSample, MaximumBitsPerSample,
                 MinimumSampleFrequency, MaximumSampleFrequency; } KSDATARANGE_AUDIO;
#pragma pack(push, 1)
typedef struct { WORD wFormatTag, nChannels; DWORD nSamplesPerSec, nAvgBytesPerSec; WORD nBlockAlign, wBitsPerSample, cbSize; } WAVEFMT;
#pragma pack(pop)
typedef struct { KSDATAFORMAT DataFormat; WAVEFMT WaveFormatEx; UCHAR Pad[6]; } KSDATAFORMAT_WAVE;
typedef struct { LONGLONG Time; ULONG Numerator, Denominator; } KSTIME;
typedef struct { ULONG Size, TypeSpecificFlags; KSTIME PresentationTime; LONGLONG Duration;
                 ULONG FrameExtent, DataUsed; PVOID Data; ULONG OptionsFlags; ULONG Pad; } KSSTREAM_HEADER;
typedef struct { ULONGLONG PlayOffset, WriteOffset; } KSAUDIO_POSITION;

typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } USTRING;
typedef struct { ULONG Length; HANDLE RootDirectory; USTRING *ObjectName; ULONG Attributes; PVOID Sd, Qos; } OBJATTR;
typedef struct { LONG Status; ULONG Information; } IOSB;
typedef LONG (WINAPI *NTCREATEFILE)(PHANDLE, ACCESS_MASK, OBJATTR *, IOSB *, PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);

static const GUID KSPROPSETID_Pin = {0x8C134960, 0x51AD, 0x11CF, {0x87, 0x8A, 0x94, 0xF8, 0x01, 0xC1, 0x00, 0x00}};
static const GUID KSPROPSETID_Connection = {0x1D58C920, 0xAC9B, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSPROPSETID_Topology = {0x720D4AC0, 0x7533, 0x11D0, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSPROPSETID_Audio = {0x45FFAAA0, 0x6E1B, 0x11D0, {0xBC, 0xF2, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const GUID KSINTERFACESETID_Standard = {0x1A8766A0, 0x62CE, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSMEDIUMSETID_Standard = {0x4747B320, 0x62CE, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSDATAFORMAT_TYPE_AUDIO = {0x73647561, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID KSDATAFORMAT_SUBTYPE_PCM = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID KSDATAFORMAT_SPECIFIER_WAVEFORMATEX = {0x05589f81, 0xc356, 0x11ce, {0xbf, 0x01, 0x00, 0xaa, 0x00, 0x55, 0x59, 0x5a}};
static const GUID KSNODETYPE_VOLUME = {0x3A5ACC00, 0xC557, 0x11D0, {0x8A, 0x2B, 0x00, 0xA0, 0xC9, 0x25, 0x5A, 0xC1}};
static const GUID KSNODETYPE_MUTE = {0x02B223C0, 0xC557, 0x11D0, {0x8A, 0x2B, 0x00, 0xA0, 0xC9, 0x25, 0x5A, 0xC1}};
static const WCHAR pinName[] = L"{146F1A80-4791-11D0-A5D6-28DB04C10000}\\";
static const WCHAR clockName[] = L"{53172480-4791-11D0-A5D6-28DB04C10000}\\";
static const WCHAR allocatorName[] = L"{642F5D00-4791-11D0-A5D6-28DB04C10000}\\";
static const GUID KSPROPSETID_StreamAllocator = {0xCF6E4342, 0xEC87, 0x11CF, {0xA1, 0x30, 0x00, 0x20, 0xAF, 0xD1, 0x56, 0xE4}};
typedef struct { ULONG OptionsFlags, PoolType, Frames, FrameSize, FileAlignment, Reserved; } KSALLOCATOR_FRAMING;
static const GUID KSEVENTSETID_Connection = {0x7f4bcbe0, 0x9ea5, 0x11cf, {0xa5, 0xd6, 0x28, 0xdb, 0x04, 0xc1, 0x00, 0x00}};
static const GUID KSEVENTSETID_LoopedStreaming = {0x4682B940, 0xC6EF, 0x11D0, {0x96, 0xD8, 0x00, 0xAA, 0x00, 0x51, 0xE5, 0x1D}};
static const GUID KSEVENTSETID_Clock = {0x364D8E20, 0x62C7, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSPROPSETID_Clock = {0xDF12A4C0, 0xAC17, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};

static int fail(const char *what)
{
    printf("%s failed, error %lu\n", what, GetLastError());
    return 1;
}

/* host register's failure: exit 2, never the 1 that means a service of the
 * name is already there, so the installer does not take a failure for it. */
static int failRegister(const char *what)
{
    printf("%s failed, error %lu\n", what, GetLastError());
    return 2;
}

/* Registry adapter for the INF reader. */
static void *infRegCreate(void *context, void *parent, const char *name)
{
    HKEY key;
    (void)context;
    return RegCreateKey(parent ? (HKEY)parent : HKEY_LOCAL_MACHINE, name, &key) ? NULL : key;
}

static void infRegSet(void *context, void *key, const char *name, INFTYPE type,
                      const void *data, size_t size)
{
    static const DWORD types[] = {REG_SZ, REG_EXPAND_SZ, REG_MULTI_SZ, REG_DWORD, REG_BINARY};
    (void)context;
    RegSetValueEx((HKEY)key, name, 0, types[type], (const BYTE *)data, (DWORD)size);
}

static void infRegRemove(void *context, void *key, const char *name)
{
    (void)context;
    RegDeleteValue((HKEY)key, name);
}

static void infRegClose(void *context, void *key)
{
    (void)context;
    RegCloseKey((HKEY)key);
}

static const INFOPS infRegistry = {NULL, infRegCreate, infRegSet, infRegRemove, infRegClose, NULL};

/* The file operations of hostctl_lib.h on the real disk. */
static int diskExists(void *context, const char *path)
{
    (void)context;
    return GetFileAttributes(path) != 0xFFFFFFFF;
}

static int diskCopy(void *context, const char *from, const char *to)
{
    (void)context;
    return CopyFile(from, to, FALSE) != 0;
}

static int diskWritable(void *context, const char *path)
{
    (void)context;
    return SetFileAttributes(path, FILE_ATTRIBUTE_NORMAL) != 0;     /* CopyFile keeps a read-only source's attribute */
}

/* The driver host's image can still be mapped when it is removed. */
static int hostRemove(void *context, const char *path)
{
    (void)context;
    if (DeleteFile(path)) return 1;
    return MoveFileExA(path, NULL, MOVEFILE_DELAY_UNTIL_REBOOT) != 0;
}

static int hostOpen(void *context, void **out)
{
    (void)context;
    *out = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    return *out != NULL;
}

static int hostCreate(void *context, void *scm)
{
    SC_HANDLE svc;
    (void)context;
    svc = CreateService(scm, HC_HOST_SERVICE, "WINWDM driver host", SERVICE_ALL_ACCESS, SERVICE_KERNEL_DRIVER,
                        SERVICE_DEMAND_START, SERVICE_ERROR_NORMAL, "\\SystemRoot\\System32\\drivers\\" HC_HOST_NAME,
                        NULL, NULL, NULL, NULL, NULL);
    if (svc) { CloseServiceHandle(svc); return 1; }
    return GetLastError() == ERROR_SERVICE_EXISTS ? 0 : -1;
}

static int hostStop(void *context, void *scm)
{
    SC_HANDLE svc = OpenService(scm, HC_HOST_SERVICE, SERVICE_STOP | SERVICE_QUERY_STATUS);
    SERVICE_STATUS state;
    (void)context;
    if (!svc) return 0;                          /* best effort */
    ControlService(svc, SERVICE_CONTROL_STOP, &state);
    CloseServiceHandle(svc);
    return 1;
}

static int hostDelete(void *context, void *scm)
{
    SC_HANDLE svc = OpenService(scm, HC_HOST_SERVICE, DELETE);
    (void)context;
    if (!svc) return GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST;   /* nothing to remove */
    if (DeleteService(svc)) { CloseServiceHandle(svc); return 1; }
    CloseServiceHandle(svc);
    return 0;
}

static void hostClose(void *context, void *handle)
{
    (void)context;
    CloseServiceHandle(handle);
}

static int hostPresent(void *context, void *scm)
{
    SC_HANDLE service = OpenServiceA(scm, HC_HOST_SERVICE, SERVICE_QUERY_CONFIG);
    (void)context;
    if (!service) return GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST ? 0 : -1;
    CloseServiceHandle(service);
    return 1;
}

static int sameDiskFile(const char *from, const char *to)
{
    HANDLE a, b;
    BYTE left[1024], right[1024];
    DWORD n, m;
    int same = 0;
    a = CreateFile(from, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (a == INVALID_HANDLE_VALUE) return 0;
    b = CreateFile(to, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (b != INVALID_HANDLE_VALUE) {
        while (ReadFile(a, left, sizeof(left), &n, NULL) &&
               ReadFile(b, right, sizeof(right), &m, NULL) && n == m &&
               !memcmp(left, right, n)) {
            if (!n) { same = 1; break; }
        }
        CloseHandle(b);
    }
    CloseHandle(a);
    return same;
}

static int hostPrepare(void *context, const char *from, const char *to, int replace)
{
    char volume[] = "\\\\.\\X:";
    HANDLE disk;
    BOOL flushed = FALSE;
    DWORD error;
    (void)context;
    if (!to[0] || to[1] != ':' || to[2] != '\\') {
        SetLastError(ERROR_INVALID_DRIVE);
        return 0;
    }
    volume[4] = to[0];
    disk = CreateFileA(volume, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL, OPEN_EXISTING, 0, NULL);
    if (disk == INVALID_HANDLE_VALUE) return 0;
    if (!CopyFile(from, to, !replace)) {
        error = GetLastError();
        /* A retry may find the copy from a run interrupted before service
         * creation. A different image might belong to another installer. */
        if (replace || (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) ||
            !sameDiskFile(from, to))
            goto done;
    }
    flushed = FlushFileBuffers(disk);
    error = flushed ? ERROR_SUCCESS : GetLastError();
done:
    CloseHandle(disk);
    SetLastError(error);
    return flushed != 0;
}

static const HcHost hostOps = {
    NULL, hostRemove, hostOpen, hostCreate, hostStop, hostDelete,
    hostClose, hostPresent, hostPrepare
};

/* Whether the driver file imports MODULE; -1 for an unreadable or invalid image. */
static int fileImportScan(const char *file, const char *module)
{
    HANDLE h = CreateFile(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size, got = 0;
    unsigned char *data;
    int result = -1;
    if (h == INVALID_HANDLE_VALUE) return -1;
    size = GetFileSize(h, NULL);
    if (size != 0xFFFFFFFF && size < 0x1000000 && (data = (unsigned char *)malloc(size ? size : 1)) != NULL) {
        if (ReadFile(h, data, size, &got, NULL) && got == size) result = HcImportsModule(data, size, module);
        free(data);
    }
    CloseHandle(h);
    return result;
}

static int fileImports(const char *file, const char *module)
{ return fileImportScan(file, module) == 1; }

typedef struct {
    HKEY service, parameters;
    int madeParameters;
    const HcAdopt *desc;
    unsigned char *reportData;
    unsigned machine;
    const char *serviceName;
} AdoptionKeys;

/* The value name of index WHICH: 0 ImagePath, 1 and 2 the scheme's saved and
 * image values, 3 Start, 4 and 5 the other scheme's saved and image values,
 * 6 the stub copy name, 7 its identity, and HC_ADOPT_REPORT the NDIS 5.1
 * adapter override in Parameters. */
static const char *adoptionValueName(const HcAdopt *desc, int which)
{
    if (which == 0) return "ImagePath";
    if (which == 3) return "Start";
    if (which == 4) return desc->otherSaved;
    if (which == 5) return desc->otherImage;
    if (which == 6) return desc->copyValue;
    if (which == 7) return desc->copyIdValue;
    if (which == HC_ADOPT_REPORT) return desc->report;
    return desc->valueName[which];
}

static int adoptionRead(void *context, int which, HcValue *v)
{
    AdoptionKeys *k = (AdoptionKeys *)context;
    HKEY key = (which == 0 || which == 3) ? k->service : k->parameters;
    return adoptionQueryValue(key, adoptionValueName(k->desc, which), v,
                              which == HC_ADOPT_REPORT ? &k->reportData : NULL);
}

static int adoptionWrite(void *context, int which, const HcValue *v)
{
    AdoptionKeys *k = (AdoptionKeys *)context;
    HKEY key;
    if (which && !k->parameters) {
        if (!v->present) return 1;
        if (RegCreateKey(k->service, "Parameters", &k->parameters)) return 0;
        k->madeParameters = 1;
    }
    key = which ? k->parameters : k->service;
    return adoptionSetValue(key, adoptionValueName(k->desc, which), v);
}

static int adoptionImports(void *context, const char *path, const char *module)
{
    (void)context;
    return fileImportScan(path, module);
}

/* Check the WDM and KMDF client imports before publishing a stub. */
static int adoptionForeign(void *context, const char *path, char *out, int outCap)
{
    HANDLE h;
    DWORD size, got = 0;
    unsigned char *data;
    int result = -1;
    (void)context;
    if (outCap < HC_IMPORT_CAP) return -1;
    h = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    size = GetFileSize(h, NULL);
    if (size != 0xFFFFFFFF && size < 0x1000000 && (data = (unsigned char *)malloc(size ? size : 1)) != NULL) {
        if (ReadFile(h, data, size, &got, NULL) && got == size)
            result = HcWdmImports(data, size, out, outCap);
        free(data);
    }
    CloseHandle(h);
    return result;
}

static int adoptionStubExists(void *context, const char *path)
{
    DWORD attributes;
    (void)context;
    attributes = GetFileAttributes(path);
    if (attributes == 0xFFFFFFFF) {
        DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 0 : -1;
    }
    return !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

/* The registry operations of hostctl_lib.h's in-use scan on the real
 * registry. next maps RegEnumKey's ERROR_NO_MORE_ITEMS to the clean end and
 * any other failure to unreadable; openParameters and readImage map
 * ERROR_FILE_NOT_FOUND (no Parameters key, no value) to absent and any other
 * failure to unreadable, so the scan never takes a key or value it could not
 * read for free, as NSIS's EnumRegKey could. */
typedef struct { HKEY services, service, parameters; } InuseKeys;

static int inuseNext(void *context, unsigned index, char *name, int capacity)
{
    InuseKeys *k = (InuseKeys *)context;
    LONG r = RegEnumKey(k->services, index, name, capacity);
    return r == ERROR_SUCCESS ? 1 : r == ERROR_NO_MORE_ITEMS ? 0 : -1;
}

static int inuseOpenService(void *context, const char *name)
{
    InuseKeys *k = (InuseKeys *)context;
    k->service = NULL;
    return RegOpenKey(k->services, name, &k->service) == ERROR_SUCCESS ? 1 : -1;
}

static int inuseReadImagePath(void *context, char *value, int capacity)
{
    InuseKeys *k = (InuseKeys *)context;
    DWORD size = (DWORD)capacity, type;
    LONG r = RegQueryValueEx(k->service, "ImagePath", NULL, &type, (BYTE *)value, &size);
    return r == ERROR_SUCCESS ? 1 : r == ERROR_FILE_NOT_FOUND ? 0 : -1;
}

static int inuseOpenParameters(void *context)
{
    InuseKeys *k = (InuseKeys *)context;
    LONG r;
    k->parameters = NULL;
    r = RegOpenKey(k->service, "Parameters", &k->parameters);
    return r == ERROR_SUCCESS ? 1 : r == ERROR_FILE_NOT_FOUND ? 0 : -1;
}

static int inuseReadImage(void *context, char *value, int capacity)
{
    InuseKeys *k = (InuseKeys *)context;
    DWORD size = (DWORD)capacity, type;
    LONG r = RegQueryValueEx(k->parameters, "WkNdis51Image", NULL, &type, (BYTE *)value, &size);
    return r == ERROR_SUCCESS || r == ERROR_MORE_DATA ? 1 : r == ERROR_FILE_NOT_FOUND ? 0 : -1;
}

static int inuseReadImageWdm120(void *context, char *value, int capacity)
{
    InuseKeys *k = (InuseKeys *)context;
    DWORD size = (DWORD)capacity, type;
    LONG r = RegQueryValueEx(k->parameters, "WkW120Image", NULL, &type, (BYTE *)value, &size);
    return r == ERROR_SUCCESS || r == ERROR_MORE_DATA ? 1 : r == ERROR_FILE_NOT_FOUND ? 0 : -1;
}

static void inuseCloseKeys(void *context)
{
    InuseKeys *k = (InuseKeys *)context;
    if (k->parameters) { RegCloseKey(k->parameters); k->parameters = NULL; }
    if (k->service) { RegCloseKey(k->service); k->service = NULL; }
}

/* The native-load check shares the in-use scan's keys and takes one
 * loaded-module snapshot for all the saved images in the check. */
typedef struct {
    InuseKeys keys;                  /* first: the in-use scan's operations take it */
    char system[MAX_PATH];           /* System32 */
    char windows[MAX_PATH];
    unsigned char *loadedBuffer;
    unsigned long loadedCount;
    int loadedStatus;
} NativeKeys;

static int nativeOpenService(void *context, const char *name)
{
    InuseKeys *k = (InuseKeys *)context;
    LONG r;
    k->service = NULL;
    r = RegOpenKey(k->services, name, &k->service);
    return r == ERROR_SUCCESS ? 1 : r == ERROR_FILE_NOT_FOUND ? 0 : -1;
}

/* A REG_SZ or REG_EXPAND_SZ value read whole and NUL-ended: 1, 0 absent,
 * HC_STRING_LONG longer than the buffer, -1 any other failure, another
 * type or an embedded NUL. */
static int nativeQueryString(HKEY key, const char *name, char *value, int capacity)
{
    DWORD size = (DWORD)capacity - 1, type = 0;
    LONG r = RegQueryValueEx(key, name, NULL, &type, (BYTE *)value, &size);
    if (r == ERROR_FILE_NOT_FOUND) return 0;
    if (r == ERROR_MORE_DATA && (type == REG_SZ || type == REG_EXPAND_SZ)) return HC_STRING_LONG;
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || size >= (DWORD)capacity) return -1;
    value[size] = 0;
    if (hcStringLength(value, size) < 0) return -1;
    return 1;
}

static int nativeReadString(void *context, int where, const char *name, char *value, int capacity)
{
    InuseKeys *k = (InuseKeys *)context;
    return nativeQueryString(where ? k->parameters : k->service, name, value, capacity);
}

static int nativeStart(void *context, unsigned long *start)
{
    InuseKeys *k = (InuseKeys *)context;
    DWORD value = 0, size = sizeof(value), type = 0;
    LONG r = RegQueryValueEx(k->service, "Start", NULL, &type, (BYTE *)&value, &size);
    if (r == ERROR_FILE_NOT_FOUND) return 0;
    if (r != ERROR_SUCCESS || type != REG_DWORD || size != sizeof(value)) return -1;
    *start = value;
    return 1;
}

static int nativeSubkey(void *context, const char *path, unsigned index, char *name, int capacity)
{
    HKEY key;
    LONG r = RegOpenKey(HKEY_LOCAL_MACHINE, path, &key);
    (void)context;
    if (r == ERROR_FILE_NOT_FOUND) return 0;
    if (r != ERROR_SUCCESS) return -1;
    r = RegEnumKey(key, index, name, capacity);
    RegCloseKey(key);
    return r == ERROR_SUCCESS ? 1 : r == ERROR_NO_MORE_ITEMS ? 0 : -1;
}

static int nativeValue(void *context, const char *path, const char *name, char *value, int capacity)
{
    HKEY key;
    int result;
    LONG r = RegOpenKey(HKEY_LOCAL_MACHINE, path, &key);
    (void)context;
    if (r == ERROR_FILE_NOT_FOUND) return 0;
    if (r != ERROR_SUCCESS) return -1;
    result = nativeQueryString(key, name, value, capacity);
    RegCloseKey(key);
    return result;
}

/* RegQueryValueEx gives the required length before the allocation. Check
 * the type again on the read, in case it changed between the calls. */
static int nativeMultiValue(void *context, const char *path, const char *name,
                            char **data, unsigned long *length)
{
    HKEY key;
    DWORD size = 0, type = 0, capacity;
    char *buffer;
    LONG r;
    (void)context;
    r = RegOpenKey(HKEY_LOCAL_MACHINE, path, &key);
    if (r == ERROR_FILE_NOT_FOUND) return 0;
    if (r != ERROR_SUCCESS) return -1;
    r = RegQueryValueEx(key, name, NULL, &type, NULL, &size);
    if (r != ERROR_SUCCESS || type != REG_MULTI_SZ) {
        RegCloseKey(key);
        return r == ERROR_FILE_NOT_FOUND ? 0 : -1;
    }
    capacity = size ? size : 1;
    buffer = (char *)malloc(capacity);
    if (!buffer) {
        RegCloseKey(key);
        return -1;
    }
    r = RegQueryValueEx(key, name, NULL, &type, (BYTE *)buffer, &size);
    RegCloseKey(key);
    if (r != ERROR_SUCCESS || type != REG_MULTI_SZ || size > capacity) {
        free(buffer);
        return -1;
    }
    *data = buffer;
    *length = size;
    return 1;
}

static unsigned char *nativeReadFile(void *context, const char *path, unsigned long *length)
{
    (void)context;
    return readWholeFile(path, length, NULL);
}

/* Read the selected copy in System32 or its Drivers subdirectory. */
static int nativeModuleFile(void *context, const char *name, int inDrivers,
                            unsigned char **data, unsigned long *size)
{
    NativeKeys *n = (NativeKeys *)context;
    char path[MAX_PATH + HC_IMPORT_CAP];
    int absent = 0;
    if (!*name || strchr(name, '\\') || strchr(name, '/') || strchr(name, ':') ||
        strlen(n->system) + strlen(name) + 10 > sizeof(path)) return -1;
    strcpy(path, n->system);
    strcat(path, inDrivers ? "\\Drivers\\" : "\\");
    strcat(path, name);
    *data = readWholeFile(path, size, &absent);
    if (*data) return 1;
    return absent ? 0 : -1;
}

static int nativeDirectoryInfo(const char *path, BY_HANDLE_FILE_INFORMATION *info)
{
    typedef BOOL (WINAPI *FileInformation)(HANDLE, LPBY_HANDLE_FILE_INFORMATION);
    HMODULE kernel = GetModuleHandle("kernel32.dll");
    FileInformation query;
    HANDLE directory;
    int ok;
    if (!kernel) return 0;
    query = (FileInformation)GetProcAddress(kernel, "GetFileInformationByHandle");
    if (!query) return 0;
    directory = CreateFile(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (directory == INVALID_HANDLE_VALUE) return 0;
    ok = query(directory, info) && (info->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
    CloseHandle(directory);
    return ok;
}

static int nativeSameDirectory(void *context, const char *path, const char *expected)
{
    BY_HANDLE_FILE_INFORMATION a, b;
    (void)context;
    if (!nativeDirectoryInfo(path, &a) || !nativeDirectoryInfo(expected, &b)) return -1;
    return a.dwVolumeSerialNumber == b.dwVolumeSerialNumber &&
           a.nFileIndexHigh == b.nFileIndexHigh && a.nFileIndexLow == b.nFileIndexLow;
}

static int nativeLoadModules(NativeKeys *keys)
{
    typedef LONG (WINAPI *QuerySystemInformation)(ULONG, PVOID, ULONG, PULONG);
    typedef HMODULE (WINAPI *LoadModuleLibrary)(LPCSTR);
    typedef BOOL (WINAPI *FreeModuleLibrary)(HMODULE);
    typedef UINT (WINAPI *WindowsDirectory)(LPSTR, UINT);
    HMODULE kernel = GetModuleHandle("kernel32.dll"), ntdll;
    LoadModuleLibrary loadLibrary;
    FreeModuleLibrary freeLibrary;
    WindowsDirectory windowsDirectory;
    QuerySystemInformation query;
    unsigned char *buffer = NULL;
    ULONG capacity = 16384, length;
    UINT pathLength;
    LONG status = -1;

    /* HOSTCTL also runs on Windows versions that do not use this check. */
    if (!kernel) return -1;
    loadLibrary = (LoadModuleLibrary)GetProcAddress(kernel, "LoadLibraryA");
    freeLibrary = (FreeModuleLibrary)GetProcAddress(kernel, "FreeLibrary");
    windowsDirectory = (WindowsDirectory)GetProcAddress(kernel, "GetSystemWindowsDirectoryA");
    if (!windowsDirectory)
        windowsDirectory = (WindowsDirectory)GetProcAddress(kernel, "GetWindowsDirectoryA");
    if (!loadLibrary || !freeLibrary || !windowsDirectory) return -1;
    pathLength = windowsDirectory(keys->windows, sizeof(keys->windows));
    if (!pathLength || pathLength >= sizeof(keys->windows)) return -1;
    ntdll = loadLibrary("ntdll.dll");
    if (!ntdll) return -1;
    query = (QuerySystemInformation)GetProcAddress(ntdll, "NtQuerySystemInformation");
    if (query) {
        while (capacity <= 1024UL * 1024) {
            buffer = (unsigned char *)malloc(capacity);
            if (!buffer) break;
            length = 0;
            status = query(11, buffer, capacity, &length);
            if (status != (LONG)0xC0000004UL) break;
            free(buffer);
            buffer = NULL;
            capacity *= 2;
        }
    }
    freeLibrary(ntdll);
    if (!buffer) return -1;
    if (status >= 0 && HcParseModuleList(buffer, capacity, length, &keys->loadedCount) == 1) {
        keys->loadedBuffer = buffer;
        return 1;
    }
    free(buffer);
    return -1;
}

static int nativeFileSystem(void *context, char *service, unsigned size)
{
    typedef BOOL (WINAPI *VolumeInformation)(LPCSTR, LPSTR, DWORD, LPDWORD,
                                              LPDWORD, LPDWORD, LPSTR, DWORD);
    NativeKeys *keys = (NativeKeys *)context;
    HMODULE kernel;
    VolumeInformation query;
    const char *name;
    char root[] = "X:\\", fsname[MAX_PATH];
    if (!keys->system[0] || keys->system[1] != ':' ||
        (keys->system[2] && keys->system[2] != '\\')) return 0;
    root[0] = keys->system[0];
    kernel = GetModuleHandle("kernel32.dll");
    if (!kernel) return -1;
    query = (VolumeInformation)GetProcAddress(kernel, "GetVolumeInformationA");
    if (!query || !query(root, NULL, 0, NULL, NULL, NULL, fsname, sizeof(fsname))) return -1;
    name = hcFileSystemService(fsname);
    if (!name) return 0;
    if (strlen(name) >= size) return -1;
    strcpy(service, name);
    return 1;
}

static int nativeLoadedNext(void *context, unsigned index, HcLoadedImage *image)
{
    NativeKeys *keys = (NativeKeys *)context;
    if (!keys->loadedStatus) keys->loadedStatus = nativeLoadModules(keys);
    if (keys->loadedStatus < 0) return -1;
    return HcModuleListEntry(keys->loadedBuffer, keys->loadedCount, index, image);
}

/* The note HOSTCTL ndis51 native leaves for the uninstaller's message. */
static void nativeNote(const char *file, const char *text)
{
    HANDLE h;
    DWORD wrote;
    if (!file) return;
    h = CreateFile(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    WriteFile(h, text, (DWORD)strlen(text), &wrote, NULL);
    CloseHandle(h);
}

/* The operations, System32 and System32\Drivers (DRIVERS); 0 when the system
 * folder cannot be had. */
static int nativeOps(HcNative *ops, NativeKeys *keys, char drivers[MAX_PATH])
{
    UINT length;
    memset(keys, 0, sizeof(*keys));
    memset(ops, 0, sizeof(*ops));
    length = GetSystemDirectory(keys->system, MAX_PATH);
    if (!length || length >= MAX_PATH - 20) return 0;
    if (length > 3) keys->system[hcModuleFolderLength(keys->system)] = 0;
    strcpy(drivers, keys->system);
    strcat(drivers, "\\Drivers");
    ops->context = keys;
    ops->next = inuseNext;
    ops->openService = nativeOpenService;
    ops->openParameters = inuseOpenParameters;
    ops->readString = nativeReadString;
    ops->start = nativeStart;
    ops->closeKeys = inuseCloseKeys;
    ops->subkey = nativeSubkey;
    ops->value = nativeValue;
    ops->multiValue = nativeMultiValue;
    ops->readFile = nativeReadFile;
    ops->loaded.context = keys;
    ops->loaded.next = nativeLoadedNext;
    ops->loaded.read = nativeModuleFile;
    ops->loaded.windows = keys->windows;
    ops->loaded.system = keys->system;
    ops->loaded.sameDirectory = nativeSameDirectory;
    ops->loaded.fileSystem = nativeFileSystem;
    return 1;
}

/* The words the uninstaller's message and HOSTCTL share for a miniport that
 * cannot load once released. */
#define NATIVE_REFUSAL " cannot load on this Windows without the kit: released, it would stop " \
    "Windows at the next start (STOP c0000263). Remove that device first (for a driver that starts " \
    "with Windows, set its service to start on demand), then try again."

static int nativeHostSupported(void)
{
    typedef BOOL (WINAPI *QueryWow64)(HANDLE, PBOOL);
    typedef HANDLE (WINAPI *CurrentProcess)(void);
    HMODULE kernel;
    QueryWow64 queryWow64;
    CurrentProcess currentProcess;
    BOOL wow64;

    if ((GetVersion() & 0x8000FFFFUL) != 5) return 0;
    kernel = GetModuleHandle("kernel32.dll");
    if (!kernel) return 0;
    queryWow64 = (QueryWow64)GetProcAddress(kernel, "IsWow64Process");
    if (!queryWow64) return 1;       /* Windows 2000 RTM has no WOW64. */
    currentProcess = (CurrentProcess)GetProcAddress(kernel, "GetCurrentProcess");
    return currentProcess && queryWow64(currentProcess(), &wow64) && !wow64;
}

/* HOSTCTL ndis51 native [FILE] (record 0044, section 3.4): exit 0 when every
 * adopted miniport the system would load binds natively once released, 1
 * when some would not (named), 2 when a key, value or image could not be
 * read. */
static int ndis51Native(const char *file)
{
    NativeKeys keys;
    HcNative ops;
    char names[4096], what[1024], drivers[MAX_PATH];
    LONG r;
    int result;
    if (!nativeHostSupported()) {
        printf("ndis51 native: for Windows 2000\n");
        nativeNote(file, "HOSTCTL ndis51 native is for Windows 2000");
        return HC_NATIVE_UNREADABLE;
    }
    if (!nativeOps(&ops, &keys, drivers)) {
        printf("ndis51 native: cannot find the system directory\n");
        nativeNote(file, "cannot find the system directory");
        return HC_NATIVE_UNREADABLE;
    }
    r = RegOpenKey(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services", &keys.keys.services);
    if (r != ERROR_SUCCESS) {
        printf("ndis51 native: cannot open the Services key, error %ld\n", r);
        nativeNote(file, "cannot open the Services key");
        return HC_NATIVE_UNREADABLE;
    }
    result = HcNdis51Native(&ops, drivers, names, sizeof(names), what, sizeof(what));
    RegCloseKey(keys.keys.services);
    free(keys.loadedBuffer);
    if (result == HC_NATIVE_MISSING) {
        printf("ndis51 native: %s" NATIVE_REFUSAL "\n", names);
        nativeNote(file, names);
    } else if (result == HC_NATIVE_UNREADABLE) {
        printf("ndis51 native: %s\n", what);
        nativeNote(file, what);
    } else printf("ndis51 native: every adopted miniport the system would load binds natively\n");
    return result;
}

/* HOSTCTL ndis51 release SERVICE on Windows 2000 (record 0044, section 3.4).
 * The native check returns 0 to continue, 2 for a missing import that
 * would cause STOP c0000263, and 3 when it cannot read the load state. */
static int ndis51NativeRelease(const char *service)
{
    NativeKeys keys;
    HcNative ops;
    char names[1024], what[1024], drivers[MAX_PATH];
    int result;
    if (!nativeHostSupported()) {
        printf("ndis51 native: for Windows 2000\n");
        return HcNativeReleaseCode(HC_NATIVE_UNREADABLE);
    }
    names[0] = what[0] = 0;
    if (!nativeOps(&ops, &keys, drivers)) {
        printf("ndis51 %s: release refused: could not read the system directory\n", service);
        return HcNativeReleaseCode(HC_NATIVE_UNREADABLE);
    }
    if (RegOpenKey(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services", &keys.keys.services) != ERROR_SUCCESS) {
        printf("ndis51 %s: release refused: could not read the Services key\n", service);
        return HcNativeReleaseCode(HC_NATIVE_UNREADABLE);
    }
    result = HcNdis51NativeService(&ops, drivers, service, names, sizeof(names), what, sizeof(what));
    RegCloseKey(keys.keys.services);
    free(keys.loadedBuffer);
    if (result == HC_NATIVE_LOADS) return 0;
    if (result == HC_NATIVE_MISSING) printf("ndis51 %s: release refused: %s" NATIVE_REFUSAL "\n", service, names);
    else printf("ndis51 %s: release refused: could not establish native-load state (%s)\n", service, what);
    return HcNativeReleaseCode(result);
}

/* HOSTCTL ndis51 oldstub: v1.2's uninstaller left its WKN51K.SYS in
 * System32\drivers on Windows 2000 (it read the kit's Ndis51K mark after
 * deleting the kit's key). Setup asks this before refusing a WKN51K.SYS it
 * finds on a fresh install: only v1.2's exact file (size and SHA-256) is
 * deleted through the handle used to read it. */
static int ndis51OldStub(void)
{
    /* NT x86 ABI: ntifs.h NtSetInformationFile and IO_STATUS_BLOCK,
     * ntddk.h FILE_DISPOSITION_INFORMATION. Resolve at run time. */
    typedef struct {
        union {
            LONG status;
            PVOID pointer;
        } result;
        ULONG_PTR information;
    } OldStubIoStatus;
    typedef LONG (WINAPI *SetFileInfo)(HANDLE, OldStubIoStatus *, PVOID, ULONG, int);
    enum { OldStubDisposition = 13 }; /* FileDispositionInformation */
    OldStubIoStatus ioStatus;
    BOOLEAN disposition = TRUE; /* FILE_DISPOSITION_INFORMATION.DeleteFile */
    HMODULE ntdll;
    SetFileInfo setFileInfo;
    LONG status;
    char path[MAX_PATH];
    HANDLE file;
    DWORD size, high = 0, got = 0, error;
    unsigned char *data;
    int result;
    UINT length = GetSystemDirectory(path, MAX_PATH - 20);
    if (!length || length >= MAX_PATH - 20) {
        printf("ndis51 oldstub: cannot find the system directory\n");
        return HC_OLDSTUB_UNREADABLE;
    }
    strcat(path, "\\drivers\\WKN51K.SYS");
    /* Exclude writes, renames and deletion from open through disposition. */
    file = CreateFile(path, GENERIC_READ | DELETE, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            printf("ndis51 oldstub: no %s\n", path);
            return HC_OLDSTUB_ABSENT;
        }
        printf("ndis51 oldstub: cannot open %s, error %lu\n", path, (unsigned long)error);
        return HC_OLDSTUB_UNREADABLE;
    }
    size = GetFileSize(file, &high);
    if (size == 0xFFFFFFFF && GetLastError() != NO_ERROR) result = HC_OLDSTUB_UNREADABLE;
    else if (high || size != HC_V12_WKN51K_SIZE) result = HC_OLDSTUB_OTHER;
    else if ((data = (unsigned char *)malloc(size)) == NULL) result = HC_OLDSTUB_UNREADABLE;
    else {
        if (!ReadFile(file, data, size, &got, NULL) || got != size) result = HC_OLDSTUB_UNREADABLE;
        else result = HcOldStubImage(data, size);
        free(data);
    }
    if (result == HC_OLDSTUB_V12) {
        ntdll = GetModuleHandle("ntdll.dll");
        setFileInfo = ntdll ? (SetFileInfo)GetProcAddress(ntdll, "NtSetInformationFile") : NULL;
        if (!setFileInfo) result = HC_OLDSTUB_DELETE_FAILED;
        else {
            status = setFileInfo(file, &ioStatus, &disposition, sizeof(disposition), OldStubDisposition);
            if (status != 0) result = HC_OLDSTUB_DELETE_FAILED;
        }
    }
    if (!CloseHandle(file) && result == HC_OLDSTUB_V12)
        result = HC_OLDSTUB_DELETE_FAILED;
    if (result == HC_OLDSTUB_V12 &&
        (GetFileAttributes(path) != INVALID_FILE_ATTRIBUTES || GetLastError() != ERROR_FILE_NOT_FOUND))
        result = HC_OLDSTUB_DELETE_FAILED;
    printf("ndis51 oldstub: %s %s\n", path,
           result == HC_OLDSTUB_V12 ? "was the v1.2 kit's WKN51K.SYS and was deleted" :
           result == HC_OLDSTUB_DELETE_FAILED ? "is the v1.2 kit's WKN51K.SYS but deletion could not be confirmed" :
           result == HC_OLDSTUB_OTHER ? "is not the v1.2 kit's WKN51K.SYS" : "could not be read");
    return result;
}

/* HOSTCTL ndis51 inuse: whether any service under System\CurrentControlSet\Services
 * is still adopted through the NDIS 5.1 loader stubs (record 0044, section
 * 3.4; question 466). Exit 0 when none is left, 1 when one or more remain
 * (each name printed), 2 when a key or value could not be read. The
 * uninstaller runs it before deleting the stubs, since NSIS's EnumRegKey
 * cannot tell a clean end of the services from a failure. */
static int ndis51InUse(void)
{
    InuseKeys keys;
    HcInuse ops;
    char names[4096], what[512];
    LONG r;
    int result;
    memset(&keys, 0, sizeof(keys));
    r = RegOpenKey(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services", &keys.services);
    if (r != ERROR_SUCCESS) {
        printf("ndis51 inuse: cannot open the Services key, error %ld\n", r);
        return 2;
    }
    ops.context = &keys;
    ops.next = inuseNext;
    ops.openService = inuseOpenService;
    ops.readImagePath = inuseReadImagePath;
    ops.openParameters = inuseOpenParameters;
    ops.readImage = inuseReadImage;
    ops.closeKeys = inuseCloseKeys;
    result = HcNdis51InUse(&ops, names, sizeof(names), what, sizeof(what));
    RegCloseKey(keys.services);
    if (result == HC_INUSE_FOUND) printf("ndis51 inuse: adopted miniport(s): %s\n", names);
    else if (result == HC_INUSE_UNREADABLE) printf("ndis51 inuse: %s\n", what);
    else printf("ndis51 inuse: no adopted miniport remains\n");
    return result;
}

static int ndis51Version(const char *target, const char *setting)
{
    HKEY key;
    char path[512];
    DWORD value, type, size = 0;
    LONG error;
    if ((strcmp(setting, "0") && strcmp(setting, "1")) ||
        !HcNdis51VersionKey(path, target, (GetVersion() & 0x80000000UL) != 0)) {
        printf("usage: HOSTCTL ndis51 version SERVICE|NNNN 0|1\n");
        return 2;
    }
    value = (DWORD)(setting[0] - '0');
    error = RegOpenKey(HKEY_LOCAL_MACHINE, path, &key);
    if (error == ERROR_SUCCESS) {
        error = RegQueryValueEx(key, "WkNdis51Image", NULL, &type, NULL, &size);
        if (error == ERROR_SUCCESS && (type != REG_SZ || size <= 1)) error = ERROR_INVALID_DATA;
        if (error == ERROR_SUCCESS)
            error = RegSetValueEx(key, "WkNdis51ReportVersion", 0, REG_DWORD, (const BYTE *)&value, sizeof(value));
        /* Flushed, so that a transaction's rollback record outlives it. */
        if (error == ERROR_SUCCESS) error = RegFlushKey(key);
        RegCloseKey(key);
    }
    if (error != ERROR_SUCCESS) {
        printf("ndis51 version %s: cannot set the adopted driver's version, error %ld\n", target, error);
        return 1;
    }
    printf("ndis51 version %s: NDIS 5.%lu after reload\n", target, value);
    return 0;
}

static int netAdoptionRead(void *context, int which, HcValue *v)
{
    NetAdoptionKeys *keys = (NetAdoptionKeys *)context;
    return adoptionQueryValue(keys->key, hcNetNames[which], v,
                              which == HC_NET_REPORT ? &keys->reportData : NULL);
}

/* Check names alone so an empty or binary value also blocks Route A. The
 * managed NDIS 5 adoption's record and intent block the manual ndis51 path
 * too (record 0148, section 3.3): its release is ndis6 release. */
static int netAdoptionRouteBValues(void *context)
{
    NetAdoptionKeys *keys = (NetAdoptionKeys *)context;
    static const char prefix[] = "WkNdis6";
    const DWORD capacity = 16384;
    char *name = (char *)malloc(capacity);
    DWORD index;
    int result = -1;
    if (!name) return -1;
    for (index = 0; ; ++index) {
        DWORD length = capacity;
        LONG error = RegEnumValue(keys->key, index, name, &length, NULL, NULL, NULL, NULL);
        if (error == ERROR_NO_MORE_ITEMS) result = 0;
        if (error != ERROR_SUCCESS) break;
        if (hcModulePrefix(name, prefix, sizeof(prefix) - 1) ||
            hcSame(name, "WkNdis51Cleanup") || hcSame(name, "WkNdis51Intent")) {
            result = 1;
            break;
        }
    }
    free(name);
    return result;
}

static int netAdoptionWrite(void *context, int which, const HcValue *v)
{
    NetAdoptionKeys *keys = (NetAdoptionKeys *)context;
    return adoptionSetValue(keys->key, hcNetNames[which], v);
}

static int ndis51Net(const char *target, int release)
{
    NetAdoptionKeys keys;
    HANDLE mutex;
    DWORD wait;
    HcAdoption ops;
    char path[512], system[MAX_PATH];
    const char *why;
    int result;
    LONG error;
    UINT length = GetSystemDirectory(system, sizeof(system));
    memset(&keys, 0, sizeof(keys));
    memset(&ops, 0, sizeof(ops));
    ops.context = &keys;
    ops.read = netAdoptionRead;
    ops.write = netAdoptionWrite;
    ops.exists = adoptionStubExists;
    ops.readFile = netAdoptionReadFile;
    if (!HcNdis51VersionKey(path, target, 1) || !length || length >= sizeof(system)) {
        printf("ndis51: a four-digit Net class instance and a SYSTEM directory are required\n");
        return 2;
    }
    mutex = CreateMutex(NULL, FALSE, "WINWDM-NDIS51-Net-Adoption");
    if (!mutex) return fail("ndis51 adoption mutex");
    wait = WaitForSingleObject(mutex, INFINITE);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        CloseHandle(mutex);
        return fail("ndis51 wait for adoption mutex");
    }
    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_READ | KEY_WRITE, &keys.key);
    if (error != ERROR_SUCCESS) {
        printf("ndis51: cannot open Net class instance %s, error %ld\n", target, error);
        result = 0;
    } else {
        result = HcNdis51Net(&ops, netShortCompanion, netAdoptionRouteBValues, system, target, release, &why);
        while (keys.imageCount) CloseHandle(keys.images[--keys.imageCount]);
        free(keys.reportData);
        RegCloseKey(keys.key);
        printf("ndis51 %s: %s\n", target, why);
    }
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return result == 1 ? 0 : 1;
}

static void ndis95Usage(void)
{
    printf("HOSTCTL ndis95 adopt NNNN | release NNNN | release all | scan | inuse\n");
}

typedef struct {
    NetAdoptionKeys net;
    HANDLE copy;
    unsigned char *large[HC_95_VALUES];
} Ndis95Keys;

static int ndis95Read(void *context, int field, HcValue *value)
{
    Ndis95Keys *keys = (Ndis95Keys *)context;
    return adoptionQueryValue(keys->net.key, hcNdis95Values[field], value, &keys->large[field]);
}

static int ndis95Write(void *context, int field, const HcValue *value)
{
    Ndis95Keys *keys = (Ndis95Keys *)context;
    return adoptionSetValue(keys->net.key, hcNdis95Values[field], value);
}

static int ndis95ReadFile(void *context, const char *path, unsigned char **data, unsigned long *size)
{
    Ndis95Keys *keys = (Ndis95Keys *)context;
    int absent;
    *data = netReadHeld(&keys->net, path, size, &absent);
    return *data ? 1 : absent ? 0 : -1;
}

static int ndis95ReadCopy(void *context, const char *path, unsigned char **data, unsigned long *size)
{
    int absent;
    (void)context;
    /* The checked copy must be closed before Windows 95 can delete it. */
    *data = readWholeFile(path, size, &absent);
    return *data ? 1 : absent ? 0 : -1;
}

static int ndis95ReferencesCopy(void *context, const char *copyName)
{
    Ndis95Keys *keys = (Ndis95Keys *)context;
    const DWORD capacity = 16384;
    char *name = (char *)malloc(capacity);
    DWORD index;
    int result = -1;
    if (!name) return -1;
    for (index = 0; ; ++index) {
        DWORD length = capacity;
        HcValue value;
        unsigned char *data = NULL;
        LONG error;
        /* Enumerate names only. Do not depend on RegEnumValue sizing data
         * with a NULL buffer on Windows 95. */
        error = RegEnumValue(keys->net.key, index, name, &length, NULL, NULL, NULL, NULL);
        if (error == ERROR_NO_MORE_ITEMS) result = 0;
        if (error != ERROR_SUCCESS) break;
        value.present = adoptionQueryValue(keys->net.key, name, &value, &data);
        if (value.present > 0 && hc95ValueNamesCopy(&value, copyName)) result = 1;
        free(data);
        if (value.present <= 0 || result == 1) break;
    }
    free(name);
    return result;
}

static int ndis95Copy(void *context, const char *path, const unsigned char *data, unsigned long size)
{
    Ndis95Keys *keys = (Ndis95Keys *)context;
    DWORD put;
    /* Write the template bytes we checked, with exclusive access until the
     * target field is set. CREATE_NEW also protects unrelated files. */
    keys->copy = CreateFile(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (keys->copy == INVALID_HANDLE_VALUE) return 0;
    return WriteFile(keys->copy, data, size, &put, NULL) && put == size ? 1 : -1;
}

static int ndis95CloseCopy(Ndis95Keys *keys)
{
    if (keys->copy == INVALID_HANDLE_VALUE) return 1;
    if (!CloseHandle(keys->copy)) return 0;
    keys->copy = INVALID_HANDLE_VALUE;
    return 1;
}

static int ndis95Patch(void *context, unsigned long offset, const char *target)
{
    Ndis95Keys *keys = (Ndis95Keys *)context;
    DWORD put;
    return SetFilePointer(keys->copy, (LONG)offset, NULL, FILE_BEGIN) == offset &&
           WriteFile(keys->copy, target, 16, &put, NULL) && put == 16 &&
           ndis95CloseCopy(keys);
}

static int ndis95Remove(void *context, const char *path)
{
    DWORD error;
    if (!ndis95CloseCopy((Ndis95Keys *)context)) return 0;
    if (DeleteFile(path)) return 1;
    error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

typedef struct {
    HKEY root;
    char system[MAX_PATH];
} Ndis95List;

static int ndis95Apply(void *context, const char *instance, int mode, const char **why)
{
    Ndis95List *list = (Ndis95List *)context;
    Ndis95Keys keys;
    HcNdis95Ops ops = {NULL, ndis95Read, ndis95Write, ndis95ReadFile, ndis95ReadCopy,
                      ndis95ReferencesCopy, ndis95Copy, ndis95Patch, ndis95Remove};
    char path[512];
    int result, i;
    memset(&keys, 0, sizeof(keys));
    ops.context = &keys;
    keys.copy = INVALID_HANDLE_VALUE;
    *why = "expected a four-digit Net class instance";
    if (!HcNdis51VersionKey(path, instance, 1)) return HC_95_FAILED;
    *why = "cannot open Net class instance";
    if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0,
                     mode == HC_95_INUSE ? KEY_READ : KEY_READ | KEY_WRITE,
                     &keys.net.key) != ERROR_SUCCESS) return HC_95_FAILED;
    result = HcNdis95Net(&ops, list->system, instance, mode, why);
    for (i = 0; i < HC_95_VALUES; ++i) free(keys.large[i]);
    ndis95CloseCopy(&keys);
    while (keys.net.imageCount) CloseHandle(keys.net.images[--keys.net.imageCount]);
    RegCloseKey(keys.net.key);
    return result;
}

static int ndis95Next(void *context, unsigned index, char *name, int capacity)
{
    Ndis95List *list = (Ndis95List *)context;
    LONG error = RegEnumKey(list->root, index, name, capacity);
    return error == ERROR_SUCCESS ? 1 : error == ERROR_NO_MORE_ITEMS ? 0 : -1;
}

static void ndis95Report(void *context, const char *name, const char *why)
{
    (void)context;
    if (name) printf("ndis95 %s: %s\n", name, why);
    else printf("ndis95: %s\n", why);
}

static int ndis95(int argc, char **argv)
{
    DWORD version = GetVersion(), wait;
    HANDLE mutex;
    Ndis95List state;
    HcNdis95List list = {NULL, ndis95Next, ndis95Apply, ndis95Report};
    char path[512];
    const char *target = NULL, *why;
    int mode, result;
    UINT length;
    LONG error;
    list.context = &state;
    if (!(version & 0x80000000UL) || (version & 0xffff) != 4) {
        printf("ndis95 requires Windows 95\n");
        return 2;
    }
    if (argc == 3 && !stricmp(argv[2], "scan")) mode = HC_95_ADOPT;
    else if (argc == 3 && !stricmp(argv[2], "inuse")) mode = HC_95_INUSE;
    else if (argc == 4 && !stricmp(argv[2], "adopt")) {
        mode = HC_95_ADOPT;
        target = argv[3];
    } else if (argc == 4 && !stricmp(argv[2], "release")) {
        mode = HC_95_RELEASE;
        if (stricmp(argv[3], "all")) target = argv[3];
    } else {
        ndis95Usage();
        return 2;
    }
    if (target && !HcNdis51VersionKey(path, target, 1)) {
        ndis95Usage();
        return 2;
    }

    mutex = CreateMutex(NULL, FALSE, "WINWDM-NDIS95-Adoption");
    if (!mutex) {
        printf("ndis95: cannot create adoption mutex, error %lu\n", GetLastError());
        return mode == HC_95_INUSE ? 2 : 1;
    }
    wait = WaitForSingleObject(mutex, INFINITE);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        printf("ndis95: cannot take adoption mutex, wait result %lu\n", wait);
        CloseHandle(mutex);
        return mode == HC_95_INUSE ? 2 : 1;
    }
    memset(&state, 0, sizeof(state));
    length = mode == HC_95_INUSE ? 0 : GetSystemDirectory(state.system, sizeof(state.system));
    if (mode != HC_95_INUSE && (!length || length >= sizeof(state.system))) {
        ndis95Report(&state, NULL, "cannot find SYSTEM");
        result = 1;
    } else if (target) {
        result = ndis95Apply(&state, target, mode, &why);
        ndis95Report(&state, target, why);
        result = hc95SingleExit(mode, result);
    } else {
        error = RegOpenKey(HKEY_LOCAL_MACHINE, hcNetClassKey, &state.root);
        if (error == ERROR_SUCCESS) {
            result = HcNdis95All(&list, mode);
            RegCloseKey(state.root);
        } else {
            result = 0;
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) {
                ndis95Report(&state, NULL, "cannot open Net class");
                result = mode == HC_95_INUSE ? 2 : 1;
            }
        }
    }
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return result;
}

static int adoptionApply(const HcAdopt *desc, const char *name, int release, int win2000);
/* MODE: 0 adopt, 1 release, 2 settle (HcAdoptSettle), 3 settle of a
 * journaled release (HcAdoptSettle with RELEASE). */
enum { ADOPTION_ADOPT, ADOPTION_RELEASE, ADOPTION_SETTLE, ADOPTION_SETTLE_RELEASE };
static int adoptionCore(const HcAdopt *desc, const char *name, int mode, int win2000,
                        const char *journalCopy, const char *journalId, int transaction,
                        const char **whyOut);
static int ndisIntend(void *context, const char *copyName, const char *copyId);
static int ndis51TransactionTake(HANDLE *mutex, int win9x)
{
    DWORD wait;
    int result;
    /* Win9x has one namespace and does not accept the Global prefix. */
    if (win9x) *mutex = CreateMutex(NULL, FALSE, N6_NET_MUTEX);
    else *mutex = CreateMutex(NULL, FALSE, "Global\\WINWDM-NDIS51-Transaction");
    if (!*mutex) return fail("ndis51 transaction mutex");
    wait = WaitForSingleObject(*mutex, 60000);
    if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) return 0;
    if (wait == WAIT_TIMEOUT) {
        printf("ndis51: another NDIS 5.1 adoption or release is in progress\n");
        result = 6;
    } else result = fail("ndis51 wait for transaction mutex");
    CloseHandle(*mutex);
    return result;
}

static void ndis51TransactionDrop(HANDLE mutex)
{
    if (!mutex) return;
    ReleaseMutex(mutex);
    CloseHandle(mutex);
}

static int ndis51Devices(const char *name, int enable);
static int ndis51Transact(int argc, char **argv);
static int ndisJournalRead(void *context, HcNdis51Journal *j);

/* Called under the transaction mutex: a standalone change must not touch
 * a service while the journal of an interrupted transaction is there. */
static int ndis51PendingRefused(void)
{
    HcNdis51Journal j;
    memset(&j, 0, sizeof(j));
    if (ndisJournalRead(NULL, &j)) {
        printf("ndis51: the recovery journal cannot be read; run HOSTCTL ndis51 transact recover\n");
        return 1;
    }
    if (!*j.service && !*j.op && !*j.level && !*j.phase && !*j.copy && !*j.copyId && !*j.prior) return 0;
    printf("ndis51: recovery is outstanding for %s; run HOSTCTL ndis51 transact recover first\n",
           *j.service ? j.service : "an orphan journal value");
    return 1;
}

/* The uninstaller holds this named mutex while it removes the kit; Windows
 * frees the name when the uninstaller ends. The Global prefix is invalid
 * on 9x and NT 4.0. Access denied can mean the uninstaller's mutex
 * exists under a different security descriptor. */
static int ndis51RemovalActive(void)
{
    HANDLE marker = CreateMutex(NULL, FALSE, "Global\\WINWDM-NDIS51-Removal");
    int active;
    if (!marker) return GetLastError() == ERROR_ACCESS_DENIED;
    active = GetLastError() == ERROR_ALREADY_EXISTS;
    CloseHandle(marker);
    return active;
}

static int ndis51RemovalRefused(void)
{
    if (!ndis51RemovalActive()) return 0;
    printf("ndis51: the kit is being removed; nothing changed\n");
    return 1;
}

static void ndis51Usage(void)
{
    printf("HOSTCTL ndis51 adopt SERVICE|NNNN  (inherits the kit's NDIS level)\n"
           "HOSTCTL ndis51 release SERVICE|NNNN  (clears the adapter override)\n"
           "HOSTCTL ndis51 version SERVICE|NNNN 0|1  (override to 5.0 or 5.1 while adopted)\n"
           "HOSTCTL ndis51 devices SERVICE disable|enable\n"
           "HOSTCTL ndis51 inuse\n"
           "HOSTCTL ndis51 oldstub\n"
           "HOSTCTL ndis51 native [FILE]\n"
           "HOSTCTL ndis51 transact recover [level 0|1]\n"
           "HOSTCTL ndis51 transact adopt SERVICE [0|1] [level 0|1]\n"
           "  level: the machine-wide NDIS level, set under the lock once recovery succeeds;\n"
           "         an adoption that does not take place puts the earlier one back\n"
           "HOSTCTL ndis51 transact release SERVICE\n"
           "HOSTCTL ndis51 transact version SERVICE 0|1\n"
           "HOSTCTL ndis51 transact uninstall\n"
           "HOSTCTL ndis51 transact scan\n"
           "transact exits: 0 done, 1 failed, 2 usage or unsupported system,\n"
           "                3 (adopt) USBD.SYS missing, adoption skipped,\n"
           "                4 recovery outstanding, 5 another service recorded, 6 lock timeout,\n"
           "                7 a miniport is still adopted or the services could not be read,\n"
           "                  or (scan) the lock failed other than by a timeout,\n"
           "                8 (release, uninstall on Windows 2000) a released miniport would lack an import,\n"
           "                9 whether it would bind could not be established\n");
}

static int ndis51(int argc, char **argv)
{
    DWORD version, ntVersion;
    int release, win2000, win9x, result;
    HANDLE transaction;
    version = GetVersion();
    win9x = (version & 0x80000000UL) != 0;
    if (argc == 3 && !stricmp(argv[2], "inuse")) return ndis51InUse();
    if (argc == 3 && !stricmp(argv[2], "oldstub")) return ndis51OldStub();
    if ((argc == 3 || argc == 4) && !stricmp(argv[2], "native")) return ndis51Native(argc == 4 ? argv[3] : NULL);
    if (argc >= 3 && !stricmp(argv[2], "transact")) return ndis51Transact(argc, argv);
    if (argc == 5 && !stricmp(argv[2], "version")) {
        if (ndis51TransactionTake(&transaction, win9x)) return 1;
        if (!win9x && (ndis51RemovalRefused() || ndis51PendingRefused())) {
            ndis51TransactionDrop(transaction);
            return 1;
        }
        result = ndis51Version(argv[3], argv[4]);
        ndis51TransactionDrop(transaction);
        return result;
    }
    if (argc == 5 && !stricmp(argv[2], "devices") &&
        (!stricmp(argv[4], "disable") || !stricmp(argv[4], "enable"))) {
        if ((version & 0x8000ffffUL) != 5) {
            printf("ndis51 devices is for Windows 2000 only\n");
            return 2;
        }
        if (ndis51TransactionTake(&transaction, 0)) return 1;
        if (ndis51RemovalRefused() || ndis51PendingRefused()) {
            ndis51TransactionDrop(transaction);
            return 1;
        }
        result = ndis51Devices(argv[3], !stricmp(argv[4], "enable"));
        ndis51TransactionDrop(transaction);
        return result;
    }
    if (argc != 4 || (stricmp(argv[2], "adopt") && stricmp(argv[2], "release"))) {
        ndis51Usage();
        return 2;
    }
    release = !stricmp(argv[2], "release");
    ntVersion = version & 0xffffUL;
    win2000 = ntVersion == 5;
    if (!win9x && !win2000 && !(release && (ntVersion == 0x0105 || ntVersion == 0x0205))) {
        printf("ndis51 adopt is for Windows 2000 only, release for Windows 2000, XP and Server 2003\n");
        return 2;
    }
    if (!win9x && (!argv[3][0] || strchr(argv[3], '\\') || strchr(argv[3], '/') || strlen(argv[3]) > 400)) {
        printf("ndis51: invalid service name\n"); return 1;
    }
    if (!release && HcHostServiceRefused(argv[3], version)) {
        printf("ndis51 adopt: " HC_HOST_SERVICE_REFUSAL);
        return 2;
    }
    if (ndis51TransactionTake(&transaction, win9x)) return 1;
    /* 9x keeps no journal and no removal marker. */
    if (!win9x && (ndis51RemovalRefused() || ndis51PendingRefused())) {
        ndis51TransactionDrop(transaction);
        return 1;
    }
    /* A released miniport is loaded by Windows 2000 itself: one whose saved
     * original imports a name the system lacks, and which the system would
     * load, stays adopted (record 0044, section 3.8). */
    if (release && win2000) {
        result = ndis51NativeRelease(argv[3]);
        if (result) {
            ndis51TransactionDrop(transaction);
            return result;
        }
    }
    result = win9x ? ndis51Net(argv[3], release) :
                     adoptionApply(&HcNdis51Desc, argv[3], release, win2000);
    ndis51TransactionDrop(transaction);
    return result;
}

/* XP (NT 5.1), Server 2003/XP x64 (5.2) and Vista (6.0) use these stubs.
 * Windows 2000 uses WKW120; Windows 7 and later are outside record 0088. */
static int wdm600System(void)
{
    DWORD version = GetVersion() & 0x8000ffffUL;
    return version == 0x0105 || version == 0x0205 || version == 6;
}

/* HOSTCTL wdm120 inuse: whether any service under System\CurrentControlSet\Services
 * is still adopted through the WDM 1.20 loader stubs (record 0039, section
 * 3.2). Exit 0 when none is left, 1 when one or more remain (each name
 * printed), 2 when a key or value could not be read. */
static int wdm120InUse(void)
{
    InuseKeys keys;
    HcInuse ops;
    char names[4096], what[512];
    LONG r;
    int result;
    memset(&keys, 0, sizeof(keys));
    r = RegOpenKey(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services", &keys.services);
    if (r != ERROR_SUCCESS) {
        printf("wdm120 inuse: cannot open the Services key, error %ld\n", r);
        return 2;
    }
    ops.context = &keys;
    ops.next = inuseNext;
    ops.openService = inuseOpenService;
    ops.readImagePath = inuseReadImagePath;
    ops.openParameters = inuseOpenParameters;
    ops.readImage = inuseReadImageWdm120;
    ops.closeKeys = inuseCloseKeys;
    result = wdm600System() ? HcWdm600InUse(&ops, names, sizeof(names), what, sizeof(what))
                            : HcWdm120InUse(&ops, names, sizeof(names), what, sizeof(what));
    RegCloseKey(keys.services);
    if (result == HC_INUSE_FOUND) printf("wdm120 inuse: adopted driver(s): %s\n", names);
    else if (result == HC_INUSE_UNREADABLE) printf("wdm120 inuse: %s\n", what);
    else printf("wdm120 inuse: no adopted driver remains\n");
    return result;
}

/* One REG_DWORD of KEY as hostctl_lib.h's HcWdm120Placed takes it. */
static void readDword(HKEY key, const char *name, HcDword *d)
{
    DWORD type = 0, size = 4, value = 0;
    LONG r = RegQueryValueEx(key, name, NULL, &type, (BYTE *)&value, &size);
    d->found = r == ERROR_SUCCESS ? 1 : r == ERROR_FILE_NOT_FOUND ? 0 : -1;
    d->type = type; d->size = size; d->value = value;
}

/* HOSTCTL wdm120 placed: the kit's record of the WDM 1.20 stubs it placed on
 * Windows 2000, as an exit code for the uninstaller (hostctl_lib.h,
 * HcWdm120Placed): 0 none, 100 + the count of files moved, 2 unsure. */
static int wdm120Placed(void)
{
    HKEY h;
    HcDword record, count;
    LONG r;
    int key, result;
    memset(&record, 0, sizeof(record));
    memset(&count, 0, sizeof(count));
    r = RegOpenKey(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit", &h);
    key = r == ERROR_SUCCESS ? 0 : r == ERROR_FILE_NOT_FOUND ? 1 : -1;
    if (key == 0) {
        readDword(h, "Wdm120Supplement", &record);
        readDword(h, "Wdm120Moved", &count);
        RegCloseKey(h);
    }
    result = HcWdm120Placed(key, &record, &count);
    if (result == HC_PLACED_NONE) printf("wdm120 placed: no record of the kit's\n");
    else if (result == HC_PLACED_UNSURE) printf("wdm120 placed: the kit's record cannot be read\n");
    else printf("wdm120 placed: %d of the supplement and its stubs\n", result - HC_PLACED_BASE);
    return result;
}

#endif

#define WDM120_MARK_KEY "Software\\WdmKit\\Wdm120Busy"

/* The kit's mark for its WDM 1.20 stubs, made only if it is not there
 * (HcWdm120Mark): taken by the uninstaller for its scan and deletes and by
 * HOSTCTL wdm120 adopt for its checks and write, so that the two never run
 * at once. ERROR gets the create's result. */
static int wdm120Take(LONG *error)
{
    HKEY h;
    DWORD disposition = 0;
    LONG r = RegCreateKeyEx(HKEY_LOCAL_MACHINE, WDM120_MARK_KEY, 0, NULL, REG_OPTION_NON_VOLATILE,
                            KEY_READ, NULL, &h, &disposition);
    if (r == ERROR_SUCCESS) RegCloseKey(h);
    *error = r;
    return HcWdm120Mark(r == ERROR_SUCCESS && disposition == REG_CREATED_NEW_KEY,
                        r == ERROR_SUCCESS && disposition == REG_OPENED_EXISTING_KEY);
}

#include "../include/wkwdfroute_reg.h"

static void wdmLegacyUnlock(HANDLE mutex)
{
    if (!mutex) return;
    ReleaseMutex(mutex);
    CloseHandle(mutex);
}

static LONG wdmLegacyKmdfPending(int *pending)
{
    HKEY key;
    DWORD type, value, bytes = sizeof(value);
    LONG error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, WKWDFX_NT_KEY, 0, KEY_QUERY_VALUE, &key);

    *pending = 0;
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
        return ERROR_SUCCESS;
    if (error != ERROR_SUCCESS) return error;
    error = RegQueryValueEx(key, WKWDFX_PENDING_NAME, NULL, &type, (BYTE *)&value, &bytes);
    RegCloseKey(key);
    if (error == ERROR_FILE_NOT_FOUND) return ERROR_SUCCESS;
    if (error == ERROR_SUCCESS || error == ERROR_MORE_DATA) {
        *pending = 1;
        return ERROR_SUCCESS;
    }
    return error;
}

static int wdmLegacyCanLower(DWORD version, HANDLE *mutex)
{
    DWORD wait;
    LONG error;
    int route, pending;
    *mutex = NULL;
    if ((version & 0x80000000UL) || (version & 0xff) >= 5) return 1;

    *mutex = CreateMutex(NULL, FALSE, WK_WDF_WRITER_MUTEX);
    if (*mutex) {
        wait = WaitForSingleObject(*mutex, 60000);
        if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
            error = wdmLegacyKmdfPending(&pending);
            if (error != ERROR_SUCCESS) {
                wdmLegacyUnlock(*mutex);
                *mutex = NULL;
                printf("Could not check the WKWDFX pending journal (error %ld). The WDM level was not changed.\n",
                       error);
                return 0;
            }
            if (!pending) {
                error = kmdfReadConfiguredRoute(&route);
                if (error == ERROR_SUCCESS && route != WK_WDF_MICROSOFT) return 1;
            }
            wdmLegacyUnlock(*mutex);
            *mutex = NULL;
            if (error == ERROR_SUCCESS) {
                if (pending)
                    printf("A WKWDFX transaction is pending. The WDM level was not changed.\n");
                else
                    printf("Remove Microsoft's KMDF before choosing a WDM level below 6.00.\n");
                return 0;
            }
        } else {
            error = GetLastError();
            CloseHandle(*mutex);
            *mutex = NULL;
            if (wait == WAIT_TIMEOUT) {
                printf("Timed out waiting for the KMDF route mutex. The WDM level was not changed.\n");
                return 0;
            }
        }
    } else {
        error = GetLastError();
    }
    printf("Could not check the KMDF route (error %ld). The WDM level was not changed.\n", error);
    return 0;
}

#ifndef HOSTCTL_KMDF_TEST
/* HOSTCTL wdm120 mark: the uninstaller's take of the mark: exit 0 made, 1
 * there already, 2 failed. */
static int wdm120Mark(void)
{
    LONG r;
    int result = wdm120Take(&r);
    if (result == HC_MARK_MADE) printf("wdm120 mark: made\n");
    else if (result == HC_MARK_TAKEN)
        printf("wdm120 mark: setup, a removal, an adoption or a release holds it (the key HKEY_LOCAL_MACHINE\\%s)\n",
               WDM120_MARK_KEY);
    else printf("wdm120 mark: cannot be made, error %ld\n", r);
    return result;
}

/* HOSTCTL wdm120 adopt/release/inuse: the WDM 1.20 loader stubs on Windows
 * 2000 (record 0039, section 3.2; record 0042, section 6 step 5). */
static int wdm120Stubs(int argc, char **argv)
{
    DWORD ntVersion = GetVersion() & 0x8000ffffUL;
    int release = argc > 2 && !stricmp(argv[2], "release");
    int win2000 = ntVersion == 5;
    /* Windows 2000 adopts through the WDM 1.20 stubs, Windows XP, Server 2003 and Vista through
     * the WDM 6.00 stubs (record 0088, section 4.3); older systems and Windows 7 and later have
     * no stub. */
    if (ntVersion != 5 && ntVersion != 0x0105 && ntVersion != 0x0205 && ntVersion != 0x0006) {
        printf("wdm120 adopt, release and inuse are for Windows 2000, XP, Server 2003 and Vista\n");
        return 2;
    }
    if (argc == 3 && !stricmp(argv[2], "inuse")) return wdm120InUse();
    if (argc != 4 || (stricmp(argv[2], "adopt") && stricmp(argv[2], "release"))) {
        printf("usage: HOSTCTL wdm120 adopt SERVICE\n       HOSTCTL wdm120 release SERVICE\n       HOSTCTL wdm120 inuse\n");
        return 2;
    }
    if (!argv[3][0] || strchr(argv[3], '\\') || strchr(argv[3], '/') || strlen(argv[3]) > 400) {
        printf("wdm120: invalid service name\n"); return 1;
    }
    if (!release && HcHostServiceRefused(argv[3], GetVersion())) {
        printf("wdm120 adopt: " HC_HOST_SERVICE_REFUSAL);
        return 2;
    }
    /* ntVersion includes the minor version. Only Vista reaches this guard. */
    if (ntVersion == 0x0006 && HcWks600VistaProtected(argv[3])) {
        printf("wdm120: Vista's framework services are protected\n");
        return 1;
    }
    return adoptionApply(&HcWdm120Desc, argv[3], release, win2000);
}

/* The adoption or release of one service, its checks and its write. */
static HANDLE stubHeldFile = INVALID_HANDLE_VALUE;
static char stubHeldPath[HC_PATH_CAP];

static int stubHeldClose(void)
{
    int closed = 1;
    if (stubHeldFile != INVALID_HANDLE_VALUE) closed = CloseHandle(stubHeldFile) != 0;
    stubHeldFile = INVALID_HANDLE_VALUE;
    stubHeldPath[0] = 0;
    return closed;
}

static int stubNotFound(DWORD error)
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

static int removeHeldStub(const char *path, int verifyMissing)
{
    /* NT x86 ABI: NtSetInformationFile in ntifs.h, FILE_BASIC_INFORMATION
     * in wdm.h, and FILE_DISPOSITION_INFORMATION in ntddk.h. */
    typedef LONG (WINAPI *SetFileInfo)(HANDLE, IOSB *, PVOID, ULONG, int);
    typedef BOOL (WINAPI *GetFileInfo)(HANDLE, LPBY_HANDLE_FILE_INFORMATION);
    struct {
        LARGE_INTEGER creation, access, write, change;
        ULONG attributes, padding;
    } basic;
    enum { FileBasic = 4, FileDisposition = 13 };
    if (stubHeldFile != INVALID_HANDLE_VALUE && !stricmp(stubHeldPath, path)) {
        SetFileInfo setInfo = (SetFileInfo)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtSetInformationFile");
        GetFileInfo getInfo = (GetFileInfo)GetProcAddress(GetModuleHandle("KERNEL32.DLL"), "GetFileInformationByHandle");
        BY_HANDLE_FILE_INFORMATION info;
        IOSB io;
        BOOLEAN deleteFile = TRUE;
        int deleted = 0;
        if (setInfo && getInfo && getInfo(stubHeldFile, &info)) {
            LONG status = 0;
            if (info.dwFileAttributes & FILE_ATTRIBUTE_READONLY) {
                memset(&basic, 0, sizeof(basic));
                basic.attributes = FILE_ATTRIBUTE_NORMAL;
                status = setInfo(stubHeldFile, &io, &basic, sizeof(basic), FileBasic);
            }
            if (status == 0)
                deleted = setInfo(stubHeldFile, &io, &deleteFile, sizeof(deleteFile), FileDisposition) == 0;
        }
        if (!verifyMissing) {
            /* Keep the verified file open for a registration rollback if
             * the disposition was refused. */
            if (deleted) stubHeldClose();
            return deleted;
        }
        if (!stubHeldClose() || !deleted) return 0;
    }
    return verifyMissing && GetFileAttributes(path) == INVALID_FILE_ATTRIBUTES && stubNotFound(GetLastError());
}

static int copyRemove(void *context, const char *path)
{
    (void)context;
    return removeHeldStub(path, 1);
}

static int wksCopyRemove(void *context, const char *path)
{
    /* Identity verification or CREATE_NEW pins this exact file. Without
     * that handle, report failure rather than delete a replacement by name. */
    (void)context;
    return removeHeldStub(path, 0);
}

/* The stream of a stub copy that holds its ownership token: sixteen
 * lowercase hex digits, written once when the copy is made. */
#define STUB_TOKEN_STREAM ":WKN51OWN"

/* The ownership token the stream of the file at PATH holds, into TOKEN:
 * 1 read, 0 none (no such stream, a volume with no streams, or anything
 * but a token in it). The caller holds the file itself open with delete
 * rights and shares nothing; NTFS refuses a stream open that does not
 * share read, write and delete beside such a handle (sharing violation),
 * so the stream is opened sharing all three. The file's own data stream
 * stays unshared through its handle. */
static int stubTokenRead(const char *path, char token[17])
{
    char name[HC_PATH_CAP + sizeof(STUB_TOKEN_STREAM)], data[18];
    DWORD got = 0;
    HANDLE stream;
    int readOk;
    if (strlen(path) >= HC_PATH_CAP) return 0;
    strcpy(name, path);
    strcat(name, STUB_TOKEN_STREAM);
    stream = CreateFile(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                        OPEN_EXISTING, 0, NULL);
    if (stream == INVALID_HANDLE_VALUE) return 0;
    readOk = ReadFile(stream, data, sizeof(data), &got, NULL) && got == 16;
    CloseHandle(stream);
    data[16] = 0;
    if (!readOk || !hcIdentityHex(data, 16)) return 0;
    memcpy(token, data, 17);
    return 1;
}

/* A new ownership token: RtlGenRandom (SystemFunction036 of ADVAPI32, not
 * on every system), else a mix of the tick count, the performance counter,
 * the process id and SEED, the copy's identity text. */
static void stubTokenNew(const char *seed, char token[17])
{
    typedef BOOLEAN (WINAPI *GenRandom)(PVOID, ULONG);
    typedef BOOL (WINAPI *PerfCounter)(LARGE_INTEGER *);
    typedef DWORD (WINAPI *ProcessId)(void);
    HMODULE advapi = GetModuleHandle("ADVAPI32.DLL"), kernel = GetModuleHandle("KERNEL32.DLL");
    GenRandom genRandom = advapi ? (GenRandom)GetProcAddress(advapi, "SystemFunction036") : NULL;
    unsigned char bytes[8];
    unsigned long word[2];
    int i;
    if (genRandom && genRandom(bytes, sizeof(bytes))) {
        word[0] = (unsigned long)bytes[0] << 24 | (unsigned long)bytes[1] << 16 | (unsigned long)bytes[2] << 8 | bytes[3];
        word[1] = (unsigned long)bytes[4] << 24 | (unsigned long)bytes[5] << 16 | (unsigned long)bytes[6] << 8 | bytes[7];
    } else {
        PerfCounter perfCounter = kernel ? (PerfCounter)GetProcAddress(kernel, "QueryPerformanceCounter") : NULL;
        ProcessId processId = kernel ? (ProcessId)GetProcAddress(kernel, "GetCurrentProcessId") : NULL;
        DWORD counter[2];   /* a LARGE_INTEGER: low part, then high part */
        unsigned long mix[4];
        const unsigned char *p;
        counter[0] = counter[1] = 0;
        if (perfCounter) perfCounter((LARGE_INTEGER *)counter);
        mix[0] = GetTickCount();
        mix[1] = counter[0];
        mix[2] = counter[1];
        mix[3] = processId ? processId() : 0;
        word[0] = 2166136261UL;
        word[1] = 0x9E3779B9UL;
        for (i = 0; i < 16; ++i) {
            unsigned long b = (mix[i / 4] >> (8 * (i % 4))) & 0xFFUL;
            word[0] = ((word[0] ^ b) * 16777619UL) & 0xFFFFFFFFUL;
            word[1] = ((word[1] ^ b) * 2246822519UL + 374761393UL) & 0xFFFFFFFFUL;
        }
        for (p = (const unsigned char *)seed; *p; ++p) {
            word[0] = ((word[0] ^ *p) * 16777619UL) & 0xFFFFFFFFUL;
            word[1] = ((word[1] ^ *p) * 2246822519UL + 374761393UL) & 0xFFFFFFFFUL;
        }
    }
    sprintf(token, "%08lx%08lx", word[0] & 0xFFFFFFFFUL, word[1] & 0xFFFFFFFFUL);
}

/* Writes TOKEN into the new stream of the copy at PATH, made only where
 * none is, sharing read, write and delete as stubTokenRead says, beside the
 * copy's own unshared handle. 1 written; 0 the stream could not be made (a
 * volume that holds no stream, FAT, refuses it), ERROR the reason; -1 the
 * write failed, and the stream is taken away again. */
static int stubTokenWrite(const char *path, const char token[17], DWORD *error)
{
    char name[HC_PATH_CAP + sizeof(STUB_TOKEN_STREAM)];
    DWORD put = 0;
    HANDLE stream;
    int written;
    *error = ERROR_FILENAME_EXCED_RANGE;
    if (strlen(path) >= HC_PATH_CAP) return 0;
    strcpy(name, path);
    strcat(name, STUB_TOKEN_STREAM);
    stream = CreateFile(name, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (stream == INVALID_HANDLE_VALUE) {
        *error = GetLastError();
        return 0;
    }
    written = WriteFile(stream, token, 16, &put, NULL) && put == 16 && FlushFileBuffers(stream);
    *error = written ? ERROR_SUCCESS : GetLastError();
    CloseHandle(stream);
    if (!written) DeleteFile(name);
    return written ? 1 : -1;
}

/* The identity text of FILE, open as PATH, read from its start
 * (hcIdentityText): its size, the two content hashes, its volume serial
 * number and its file index, then the ownership token its stream holds,
 * read while FILE is held, if it holds one. 1 read, 2 read but the file has
 * more than one link, -1 unreadable. */
static int stubFingerprint(HANDLE file, const char *path, char *out, int cap)
{
    typedef BOOL (WINAPI *GetFileInfo)(HANDLE, LPBY_HANDLE_FILE_INFORMATION);
    GetFileInfo getInfo = (GetFileInfo)GetProcAddress(GetModuleHandle("KERNEL32.DLL"), "GetFileInformationByHandle");
    BY_HANDLE_FILE_INFORMATION info;
    unsigned char data[4096];
    unsigned long fnv = 2166136261UL, second = 0;
    DWORD size, high = 0, total = 0, got, i;
    char identity[HC_IDENTITY_CAP], token[17];
    int length;
    if (!getInfo || !getInfo(file, &info) || SetFilePointer(file, 0, NULL, FILE_BEGIN) != 0) return -1;
    size = GetFileSize(file, &high);
    if (size >= 0x1000000UL || high) return -1;
    while (ReadFile(file, data, sizeof(data), &got, NULL)) {
        if (!got) {
            if (total != size) return -1;
            length = sprintf(identity, "%lu-%08lx-%08lx-%08lx-%08lx%08lx", (unsigned long)size, fnv, second,
                             info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow);
            if (stubTokenRead(path, token)) length += sprintf(identity + length, "-%s", token);
            if (length >= cap) return -1;
            memcpy(out, identity, length + 1);
            return info.nNumberOfLinks > 1 ? 2 : 1;
        }
        total += got;
        if (total > size) return -1;
        for (i = 0; i < got; ++i) {
            fnv = ((fnv ^ data[i]) * 16777619UL) & 0xFFFFFFFFUL;
            second = (second * 31UL + data[i] + 1) & 0xFFFFFFFFUL;
        }
    }
    return -1;
}

/* The adoption's copy (HcAdoption's copy): TO is made only where no file
 * is (CREATE_NEW), shared with no other open, filled from FROM, with
 * WITHTOKEN (NDIS 5.1) given a new ownership token in its stream, and read back
 * through the same handle, which stays held so that the commit keeps and
 * the rollback deletes (copyRemove) the very file this run made. */
static int stubCopyMake(const char *from, const char *to, char *id, int cap, int withToken)
{
    unsigned char data[4096];
    DWORD got, put;
    HANDLE source, file;
    int copied = 1;
    stubHeldClose();
    source = CreateFile(from, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (source == INVALID_HANDLE_VALUE) return 0;
    file = CreateFile(to, GENERIC_READ | GENERIC_WRITE | DELETE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        CloseHandle(source);
        return 0;
    }
    stubHeldFile = file;
    strcpy(stubHeldPath, to);
    for (;;) {
        if (!ReadFile(source, data, sizeof(data), &got, NULL)) {
            copied = 0;
            break;
        }
        if (!got) break;
        if (!WriteFile(file, data, got, &put, NULL) || put != got) {
            copied = 0;
            break;
        }
    }
    CloseHandle(source);
    /* A WDM 1.20 copy (record 0039) gets no stream; the core records its
     * content part alone. */
    if (copied && !withToken) return stubFingerprint(file, to, id, cap) == 1 ? 1 : copyRemove(NULL, to) ? 0 : -1;
    if (copied && stubFingerprint(file, to, id, cap) == 1) {
        char token[17];
        DWORD error;
        int written;
        stubTokenNew(id, token);
        written = stubTokenWrite(to, token, &error);
        if (stubFingerprint(file, to, id, cap) == 1) {
            /* The read back decides with the write (HcStubTokenOutcome): the
             * token this run wrote and read back makes the copy the kit's
             * own. A copy with no token is kept and works, but is never
             * deleted automatically (hcIdentityHasToken); a token read back
             * after a failed write, or any other token, is not proof, and
             * the copy is removed. */
            int mine = HcStubTokenOutcome(written, hcIdentityTokenIs(id, token));
            if (mine > 0) return 1;
            if (mine == 0) {
                if (written == 0)
                    printf("%s: no ownership token, as the volume holds no streams or refused one (error %lu); "
                           "this copy will not be deleted automatically\n", to, (unsigned long)error);
                else if (written < 0)
                    printf("%s: the ownership token could not be written (error %lu); "
                           "this copy will not be deleted automatically\n", to, (unsigned long)error);
                else
                    printf("%s: the ownership token could not be read back; "
                           "this copy will not be deleted automatically\n", to);
                return 1;
            }
            printf("%s: the ownership token read back is not one this run wrote and kept; "
                   "the copy is removed and the adoption refused\n", to);
        }
    }
    return copyRemove(NULL, to) ? 0 : -1;
}

/* The NDIS 5.1 copy, with its ownership token (record 0044). */
static int stubCopyNew(void *context, const char *from, const char *to, char *id, int cap)
{
    (void)context;
    return stubCopyMake(from, to, id, cap, 1);
}

/* The WDM 1.20 copy, with no stream (record 0039). */
static int stubCopyPlain(void *context, const char *from, const char *to, char *id, int cap)
{
    (void)context;
    return stubCopyMake(from, to, id, cap, 0);
}

/* A WOW64 HOSTCTL must use the native Drivers directory even on XP x64,
 * which has no Sysnative alias. Scope the redirection change to adoption. */
typedef BOOL (WINAPI *WksRevertFs)(PVOID);
typedef struct {
    WksRevertFs revert;
    PVOID previous;
} WksNativeFs;

static int wksNativeDrivers(WksNativeFs *fs, char drivers[MAX_PATH], unsigned *machine)
{
    typedef VOID (WINAPI *NativeInfo)(LPSYSTEM_INFO);
    typedef UINT (WINAPI *SystemWindowsDirectory)(LPSTR, UINT);
    typedef BOOL (WINAPI *DisableFs)(PVOID *);
    typedef BOOL (WINAPI *QueryWow64)(HANDLE, PBOOL);
    typedef HANDLE (WINAPI *CurrentProcess)(void);
    HMODULE kernel = GetModuleHandle("KERNEL32.DLL");
    NativeInfo info = kernel ? (NativeInfo)GetProcAddress(kernel, "GetNativeSystemInfo") : NULL;
    SystemWindowsDirectory windows = kernel
        ? (SystemWindowsDirectory)GetProcAddress(kernel, "GetSystemWindowsDirectoryA") : NULL;
    SYSTEM_INFO system;
    UINT length;
    if (!info || !windows) return 0;
    info(&system);
    length = windows(drivers, MAX_PATH);
    if (!length || length >= MAX_PATH - sizeof("\\System32\\Drivers")) return 0;
    strcat(drivers, "\\System32\\Drivers");
    if (system.wProcessorArchitecture == 0) {
        *machine = HC_MACHINE_X86;
        return 1;
    }
    if (system.wProcessorArchitecture == 9) {
        QueryWow64 query = (QueryWow64)GetProcAddress(kernel, "IsWow64Process");
        CurrentProcess current = (CurrentProcess)GetProcAddress(kernel, "GetCurrentProcess");
        BOOL wow64;
        *machine = HC_MACHINE_AMD64;
        if (!query || !current || !query(current(), &wow64)) return 0;
        if (wow64) {
            DisableFs disable = (DisableFs)GetProcAddress(kernel, "Wow64DisableWow64FsRedirection");
            WksRevertFs revert = (WksRevertFs)GetProcAddress(kernel, "Wow64RevertWow64FsRedirection");
            if (!disable || !revert || !disable(&fs->previous)) return 0;
            fs->revert = revert;
        }
        return 1;
    }
    return 0;
}

static int wksDriverImports(void *context, const char *path, const char *module)
{
    const AdoptionKeys *keys = (const AdoptionKeys *)context;
    unsigned long size;
    unsigned char *data = readWholeFile(path, &size, NULL);
    int result = data ? HcWks600Imports(data, size, module, keys->machine) : -1;
    free(data);
    return result;
}

static int wksDriverClassify(void *context, const char *path, int *usb, char *foreign)
{
    const AdoptionKeys *keys = (const AdoptionKeys *)context;
    unsigned long size;
    unsigned char *data = readWholeFile(path, &size, NULL);
    int result = data ? HcWks600Classify(data, size, keys->machine, usb, foreign) : -1;
    free(data);
    return result;
}

/* Verify and retain the very handle that release may delete. Refuse links
 * and reparse points before the caller changes the service registration. */
static int wksCopyIdentity(void *context, const char *path, char *out, int cap, int remove)
{
    typedef BOOL (WINAPI *GetFileInfo)(HANDLE, LPBY_HANDLE_FILE_INFORMATION);
    GetFileInfo getInfo = (GetFileInfo)GetProcAddress(GetModuleHandle("KERNEL32.DLL"), "GetFileInformationByHandle");
    BY_HANDLE_FILE_INFORMATION info;
    HANDLE file;
    unsigned char *data;
    unsigned long size;
    int held = stubHeldFile != INVALID_HANDLE_VALUE && hcSame(stubHeldPath, path);
    int result = -1;
    (void)context;
    if (strlen(path) >= MAX_PATH || cap < 65 || !getInfo) return -1;
    file = held ? stubHeldFile : CreateFile(path, GENERIC_READ | (remove ? DELETE | FILE_WRITE_ATTRIBUTES : 0),
                                           remove ? 0 : FILE_SHARE_READ, NULL, OPEN_EXISTING,
                                           FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) return stubNotFound(GetLastError()) ? 0 : -1;
    if (getInfo(file, &info) && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        if (info.nNumberOfLinks != 1) result = 2;
        else if (SetFilePointer(file, 0, NULL, FILE_BEGIN) == 0 &&
                 (data = readWholeHandle(file, &size)) != NULL) {
            hcSha256Text(data, size, out);
            free(data);
            result = 1;
        }
    }
    if (!held) {
        if (result == 1 && remove) {
            stubHeldFile = file;
            strcpy(stubHeldPath, path);
        } else {
            CloseHandle(file);
        }
    }
    return result;
}

/* Hash the template bytes used for the copy, then read back and hash the
 * destination under its exclusive handle before publishing ImagePath. */
static int wksCopyNew(void *context, const char *from, const char *to, char *id, int cap)
{
    const AdoptionKeys *keys = (const AdoptionKeys *)context;
    unsigned long size;
    DWORD written;
    char wanted[65];
    unsigned char *data;
    int copied;
    if (strlen(to) >= MAX_PATH) return 0;
    data = readWholeFile(from, &size, NULL);
    if (!data) return 0;
    if (!hcWks600Template(data, size, hcPathLeaf(from), keys->machine)) {
        free(data);
        return 0;
    }
    hcSha256Text(data, size, wanted);
    stubHeldFile = CreateFile(to, GENERIC_READ | GENERIC_WRITE | DELETE, 0, NULL,
                              CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (stubHeldFile == INVALID_HANDLE_VALUE) {
        free(data);
        return 0;
    }
    strcpy(stubHeldPath, to);
    copied = WriteFile(stubHeldFile, data, size, &written, NULL) && written == size;
    free(data);
    if (copied && wksCopyIdentity(context, to, id, cap, 0) == 1 && !strcmp(id, wanted)) return 1;
    return wksCopyRemove(NULL, to) ? 0 : -1;
}

static int stubValueTaken(HKEY parameters, const char *value, const char *name)
{
    char copy[HC_VALUE_CAP + 1];
    DWORD size = sizeof(copy) - 1, type;
    LONG r = RegQueryValueEx(parameters, value, NULL, &type, (BYTE *)copy, &size);
    if (r == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ)) {
        /* RegQueryValueEx need not terminate a stored string. */
        copy[size] = 0;
        return hcSame(copy, name);
    }
    return r == ERROR_FILE_NOT_FOUND ? 0 : -1;
}

static int stubTaken(void *context, const char *name)
{
    InuseKeys keys = {0};
    unsigned index;
    int result;
    (void)context;
    if (RegOpenKey(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services", &keys.services) != ERROR_SUCCESS)
        return -1;
    for (index = 0; ; ++index) {
        char service[256];
        result = inuseNext(&keys, index, service, sizeof(service));
        if (result <= 0) break;
        result = inuseOpenService(&keys, service);
        if (result < 0) break;
        result = inuseOpenParameters(&keys);
        if (result == 1) {
            result = stubValueTaken(keys.parameters, HcWdm120Desc.copyValue, name);
            if (!result) result = stubValueTaken(keys.parameters, HcNdis51Desc.copyValue, name);
        }
        inuseCloseKeys(&keys);
        if (result != 0) break;
    }
    RegCloseKey(keys.services);
    return result;
}

/* Reserved names include other services' live paths, even when the
 * registry is the only remaining reference to a missing file. */
static int wksCopyTaken(void *context, const char *name)
{
    const AdoptionKeys *adoption = (const AdoptionKeys *)context;
    InuseKeys keys = {0};
    unsigned index;
    int result;
    if (RegOpenKey(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services", &keys.services) != ERROR_SUCCESS)
        return -1;
    for (index = 0; ; ++index) {
        char service[256];
        HcValue path;
        result = inuseNext(&keys, index, service, sizeof(service));
        if (result <= 0) break;
        if (hcSame(adoption->serviceName, service)) continue;
        result = inuseOpenService(&keys, service);
        if (result < 0) break;
        result = adoptionQueryValue(keys.service, "ImagePath", &path, NULL);
        path.present = result == 1;
        if (result == 1)
            result = hcString(&path) && hcSame(hcPathLeaf((const char *)path.data), name);
        if (!result) {
            result = inuseOpenParameters(&keys);
            if (result == 1) {
                result = stubValueTaken(keys.parameters, HcWdm600Desc.copyValue, name);
                if (!result) result = stubValueTaken(keys.parameters, HcNdis51Desc.copyValue, name);
            }
        }
        inuseCloseKeys(&keys);
        if (result != 0) break;
    }
    RegCloseKey(keys.services);
    return result;
}

static int stubIdentity(void *context, const char *path, char *out, int cap, int remove)
{
    HANDLE file;
    int result;
    (void)context;
    /* The copy this run made answers through the handle that made it. */
    if (stubHeldFile != INVALID_HANDLE_VALUE && !stricmp(stubHeldPath, path))
        return stubFingerprint(stubHeldFile, path, out, cap);
    stubHeldClose();
    /* A removal that follows needs delete rights, and other opens excluded
     * from the fingerprint through the deletion; a read alone (settle on XP
     * and 2003) asks for reading only, so a copy whose ACL denies delete
     * still reads. */
    file = CreateFile(path, remove ? GENERIC_READ | DELETE | FILE_WRITE_ATTRIBUTES : GENERIC_READ,
                      remove ? 0 : FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return stubNotFound(GetLastError()) ? 0 : -1;
    result = stubFingerprint(file, path, out, cap);
    /* Held for a removal also with a second link: WDM 1.20 removes by
     * content (record 0039), NDIS 5.1 never removes such a file. */
    if (result > 0 && remove) {
        stubHeldFile = file;
        strcpy(stubHeldPath, path);
    } else {
        CloseHandle(file);
    }
    return result;
}

static int serviceStopped(void *context, const char *service)
{
    typedef BOOL (WINAPI *ServiceStatusQuery)(SC_HANDLE, LPSERVICE_STATUS);
    /* Keep the WDMHOST program's imports fixed for its older NT targets. */
    ServiceStatusQuery query = (ServiceStatusQuery)GetProcAddress(GetModuleHandle("ADVAPI32.DLL"),
                                                                 "QueryServiceStatus");
    SC_HANDLE scm, svc;
    SERVICE_STATUS status;
    int result = -1;
    (void)context;
    if (!query) return -1;
    scm = OpenSCManager(NULL, NULL, SC_MANAGER_CONNECT);
    if (!scm) return -1;
    svc = OpenService(scm, service, SERVICE_QUERY_STATUS);
    if (svc) {
        if (query(svc, &status)) result = status.dwCurrentState == SERVICE_STOPPED;
        CloseServiceHandle(svc);
    }
    CloseServiceHandle(scm);
    return result;
}

/* Net class GUID from devguid.h. The CM calls use the cfgmgr32.h ABI:
 * DEVINST and CONFIGRET are DWORDs, MAX_DEVICE_ID_LEN is 200, and
 * CM_DISABLE_UI_NOT_OK is 4. Resolve the calls to keep the NT 3.1 imports. */
typedef HDEVINFO (WINAPI *NdisGetClass)(const GUID *, PCSTR, HWND, DWORD);
typedef BOOL (WINAPI *NdisEnumDevice)(HDEVINFO, DWORD, PSP_DEVINFO_DATA);
typedef BOOL (WINAPI *NdisGetProperty)(HDEVINFO, PSP_DEVINFO_DATA, DWORD, PDWORD, PBYTE, DWORD, PDWORD);
typedef BOOL (WINAPI *NdisDestroyList)(HDEVINFO);
typedef DWORD (WINAPI *NdisCmStatus)(PULONG, PULONG, DWORD, ULONG);
typedef DWORD (WINAPI *NdisCmGetId)(DWORD, PSTR, ULONG, ULONG);
typedef DWORD (WINAPI *NdisCmLocate)(PDWORD, PSTR, ULONG);
typedef DWORD (WINAPI *NdisCmChange)(DWORD, ULONG);
typedef int (WINAPI *NdisCompare)(LPCSTR, LPCSTR);

typedef struct {
    const char *service;
    char parameters[512];
    HDEVINFO list;
    SP_DEVINFO_DATA device;
    NdisGetClass getClass;
    NdisEnumDevice next;
    NdisGetProperty property;
    NdisCmStatus status;
    NdisCmGetId id;
    NdisCmLocate locate;
    NdisCmChange disable, enable;
} NdisDevices;

static unsigned long ndisDeviceNext(void *context, unsigned long index, char *service, int *found)
{
    static const GUID net = { 0x4d36e972, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
    NdisDevices *d = context;
    NdisGetClass getClass = d->getClass;
    DWORD type, length, error;
    *found = 0;
    if (d->list == INVALID_HANDLE_VALUE) {
        d->list = getClass(&net, NULL, NULL, DIGCF_PRESENT);
        if (d->list == INVALID_HANDLE_VALUE) return GetLastError();
    }
    d->device.cbSize = sizeof(d->device);
    if (!d->next(d->list, index, &d->device)) {
        error = GetLastError();
        return error == ERROR_NO_MORE_ITEMS ? 0 : error;
    }
    *found = 1;
    service[0] = 0;
    if (!d->property(d->list, &d->device, SPDRP_SERVICE, &type, (BYTE *)service,
                     HC_NDIS51_SERVICE_CAP, &length)) {
        error = GetLastError();
        /* No service, or a name longer than any accepted service name. */
        if (error != ERROR_INVALID_DATA && error != ERROR_INSUFFICIENT_BUFFER) return error;
        service[0] = 0;
    } else if (type != REG_SZ || !length || length > HC_NDIS51_SERVICE_CAP || service[length - 1]) {
        return ERROR_INVALID_DATA;
    }
    return 0;
}

static DWORD ndisDeviceDisabled(NdisDevices *d, DWORD node, int *disabled)
{
    ULONG status, problem;
    DWORD error = d->status(&status, &problem, node, 0);
    if (!error) *disabled = (status & DN_HAS_PROBLEM) && problem == CM_PROB_DISABLED;
    return error;
}

static unsigned long ndisDeviceIdentify(void *context, char *id, int *disabled)
{
    NdisDevices *d = context;
    DWORD error = ndisDeviceDisabled(d, d->device.DevInst, disabled);
    if (error) return error;
    error = d->id(d->device.DevInst, id, HC_NDIS51_ID_CAP + 1, 0);
    id[HC_NDIS51_ID_CAP] = 0;
    if (!error && strlen(id) >= HC_NDIS51_ID_CAP) return ERROR_INVALID_DATA;
    return error;
}

static unsigned long ndisDeviceDisable(void *context)
{
    NdisDevices *d = context;
    return d->disable(d->device.DevInst, 4); /* CM_DISABLE_UI_NOT_OK */
}

static unsigned long ndisDeviceEnable(void *context, char *id, int *gone)
{
    NdisDevices *d = context;
    DWORD node, error = d->locate(&node, id, 0); /* CM_LOCATE_DEVNODE_NORMAL */
    int disabled;
    *gone = 0;
    if (error == 0x0d) { /* CR_NO_SUCH_DEVNODE */
        error = d->locate(&node, id, 1); /* CM_LOCATE_DEVNODE_PHANTOM */
        if (!error) {
            printf("%s is not present; plug it in and run enable again\n", id);
            return 0x0d;
        }
        if (error == 0x0d) *gone = 1;
        return error;
    }
    if (error) return error;
    error = ndisDeviceDisabled(d, node, &disabled);
    if (error) return error;
    if (!disabled) return 0;
    return d->enable(node, 0);
}

static const char ndisDisabledValue[] = "WkNdis51Disabled";

static unsigned long ndisDeviceRead(void *context, char **ids, size_t *size)
{
    NdisDevices *d = context;
    HKEY key;
    DWORD type, length;
    LONG error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, d->parameters, 0, KEY_QUERY_VALUE, &key);
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return 0;
    if (error != ERROR_SUCCESS) return error;
    error = RegQueryValueEx(key, ndisDisabledValue, NULL, &type, NULL, &length);
    if (error == ERROR_FILE_NOT_FOUND) error = ERROR_SUCCESS;
    else if (error == ERROR_SUCCESS) {
        if (type != REG_MULTI_SZ || !length) error = ERROR_INVALID_DATA;
        else if (!(*ids = malloc(length))) error = ERROR_NOT_ENOUGH_MEMORY;
        else {
            error = RegQueryValueEx(key, ndisDisabledValue, NULL, &type, (BYTE *)*ids, &length);
            if (error == ERROR_SUCCESS && (type != REG_MULTI_SZ || !length)) error = ERROR_INVALID_DATA;
            if (error == ERROR_SUCCESS) *size = length;
        }
    }
    RegCloseKey(key);
    return error;
}

static unsigned long ndisDeviceWrite(void *context, const char *ids, size_t size)
{
    NdisDevices *d = context;
    HKEY key, service;
    char path[512];
    DWORD access = KEY_SET_VALUE | KEY_QUERY_VALUE; /* RegFlushKey requires query access. */
    LONG error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, d->parameters, 0, access, &key);
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
        if (!size) return 0;
        sprintf(path, "System\\CurrentControlSet\\Services\\%s", d->service);
        error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_CREATE_SUB_KEY, &service);
        if (error != ERROR_SUCCESS) return error;
        error = RegCreateKeyEx(service, "Parameters", 0, NULL, REG_OPTION_NON_VOLATILE,
                               access, NULL, &key, NULL);
        RegCloseKey(service);
    }
    if (error != ERROR_SUCCESS) return error;
    if (size) error = RegSetValueEx(key, ndisDisabledValue, 0, REG_MULTI_SZ, (const BYTE *)ids, (DWORD)size);
    else {
        error = RegDeleteValue(key, ndisDisabledValue);
        if (error == ERROR_FILE_NOT_FOUND) error = ERROR_SUCCESS;
    }
    if (error == ERROR_SUCCESS) error = RegFlushKey(key);
    RegCloseKey(key);
    return error;
}

static int ndisDeviceCompare(const char *a, const char *b)
{
    NdisCompare compare = (NdisCompare)GetProcAddress(GetModuleHandle("KERNEL32.DLL"), "lstrcmpiA");
    return compare ? compare(a, b) : !hcSame(a, b);
}

static unsigned long ndisDeviceTicks(void *context)
{
    (void)context;
    return GetTickCount();
}

static void ndisDeviceSleep(void *context, unsigned long delay)
{
    (void)context;
    Sleep(delay);
}

/* Set by the transaction around its disable (HcNdis51DevicesKeep). */
static int ndisKeepRecord;

static int ndis51Devices(const char *name, int enable)
{
    NdisDevices devices;
    HcNdis51DeviceOps ops = { NULL, ndisDeviceNext, ndisDeviceIdentify, ndisDeviceDisable, ndisDeviceEnable,
                            ndisDeviceRead, ndisDeviceWrite, ndisDeviceCompare, serviceStopped,
                            ndisDeviceTicks, ndisDeviceSleep };
    HANDLE mutex;
    HMODULE cfg = NULL, setup = NULL;
    NdisDestroyList destroy = NULL;
    DWORD wait;
    int result = 1;
    if (!HcNdis51VersionKey(devices.parameters, name, 0)) {
        printf("ndis51: invalid service name\n");
        return 1;
    }
    devices.service = name;
    devices.list = INVALID_HANDLE_VALUE;
    ops.context = &devices;
    /* Two HOSTCTL processes must not overwrite each other's recovery record. */
    mutex = CreateMutex(NULL, FALSE, "Global\\WINWDM-NDIS51-Devices");
    if (!mutex) {
        result = fail("ndis51 devices mutex");
        goto done;
    }
    wait = WaitForSingleObject(mutex, 60000);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        if (wait == WAIT_TIMEOUT)
            printf("ndis51 devices %s: timed out waiting for the devices mutex\n", name);
        else result = fail("ndis51 devices wait for mutex");
        goto done;
    }
    cfg = LoadLibrary("CFGMGR32.DLL");
    if (!cfg) {
        result = fail("ndis51 devices load CFGMGR32.DLL");
        goto unlock;
    }
    devices.status = (NdisCmStatus)GetProcAddress(cfg, "CM_Get_DevNode_Status");
    devices.locate = (NdisCmLocate)GetProcAddress(cfg, "CM_Locate_DevNodeA");
    devices.enable = (NdisCmChange)GetProcAddress(cfg, "CM_Enable_DevNode");
    if (!devices.status || !devices.locate || !devices.enable) {
        printf("ndis51 devices %s: Configuration Manager enable API unavailable\n", name);
        goto unlock;
    }
    if (!enable) {
        setup = LoadLibrary("SETUPAPI.DLL");
        if (!setup) {
            result = fail("ndis51 devices load SETUPAPI.DLL");
            goto unlock;
        }
        devices.getClass = (NdisGetClass)GetProcAddress(setup, "SetupDiGetClassDevsA");
        destroy = (NdisDestroyList)GetProcAddress(setup, "SetupDiDestroyDeviceInfoList");
        devices.next = (NdisEnumDevice)GetProcAddress(setup, "SetupDiEnumDeviceInfo");
        devices.property = (NdisGetProperty)GetProcAddress(setup, "SetupDiGetDeviceRegistryPropertyA");
        devices.id = (NdisCmGetId)GetProcAddress(cfg, "CM_Get_Device_IDA");
        devices.disable = (NdisCmChange)GetProcAddress(cfg, "CM_Disable_DevNode");
        if (!devices.getClass || !destroy || !devices.next || !devices.property ||
            !devices.id || !devices.disable) {
            printf("ndis51 devices %s: SetupAPI or Configuration Manager disable API unavailable\n", name);
            goto unlock;
        }
    }
    result = HcNdis51DevicesKeep(&ops, name, enable, ndisKeepRecord);
    if (devices.list != INVALID_HANDLE_VALUE) destroy(devices.list);
unlock:
    if (setup) FreeLibrary(setup);
    if (cfg) FreeLibrary(cfg);
    ReleaseMutex(mutex);
done:
    if (mutex) CloseHandle(mutex);
    return result;
}

/* The standalone adopt and release: 0 done, 1 failed or refused, 3 an
 * adoption skipped as USBD.SYS is missing (HcAdoptExitCode). */
static int adoptionApply(const HcAdopt *desc, const char *name, int release, int win2000)
{
    const char *why;
    int core = adoptionCore(desc, name, release ? ADOPTION_RELEASE : ADOPTION_ADOPT, win2000, NULL, NULL, 0, &why);
    return HcAdoptExitCode(core, why);
}

/* The core's own result (1, 0, -1; for MODE settle 1, 2, 0, -1), 0 when the
 * lock, the mark or a key cannot be had. TRANSACTION: an NDIS 5.1 transaction,
 * whose adoption records its stub copy name in the journal before making it
 * and the copy's identity before the service values; settle gets both.
 * WHYOUT, when given, receives the core's reason, or NULL when the core did
 * not run. */
static int adoptionCore(const HcAdopt *desc, const char *name, int mode, int win2000,
                        const char *journalCopy, const char *journalId, int transaction,
                        const char **whyOut)
{
    typedef SC_LOCK (WINAPI *LockDatabase)(SC_HANDLE);
    typedef BOOL (WINAPI *UnlockDatabase)(SC_LOCK);
    HMODULE advapi = GetModuleHandle("ADVAPI32.DLL");
    LockDatabase lockDatabase = advapi ? (LockDatabase)GetProcAddress(advapi, "LockServiceDatabase") : NULL;
    UnlockDatabase unlockDatabase = advapi ? (UnlockDatabase)GetProcAddress(advapi, "UnlockServiceDatabase") : NULL;
    SC_HANDLE scm = NULL;
    SC_LOCK lock = NULL;
    DWORD error = ERROR_PROC_NOT_FOUND;
    AdoptionKeys keys;
    WksNativeFs fs = {0};
    HcAdoption ops = {0};
    char service[512], drivers[MAX_PATH];
    const char *why;
    LONG r;
    UINT length;
    int wdm120 = desc == &HcWdm120Desc;
    int copySupported;
    const char *command = wdm120 ? "wdm120" : "ndis51";
    int release = mode == ADOPTION_RELEASE, coreResult = 0;
    int settle = mode == ADOPTION_SETTLE || mode == ADOPTION_SETTLE_RELEASE;
    if (whyOut) *whyOut = NULL;
    /* Acquire the lock before opening the service key or making the WDM
     * kit's mark. The stopped check then excludes new SCM starts. */
    if (lockDatabase && unlockDatabase) {
        scm = OpenSCManager(NULL, NULL, SC_MANAGER_LOCK);
        if (scm) lock = lockDatabase(scm);
        if (!lock) error = GetLastError();
    }
    if (!lock) {
        printf("%s %s: cannot lock the service database, error %lu; nothing changed\n",
               command, name, (unsigned long)error);
        if (scm) CloseServiceHandle(scm);
        return 0;
    }
    /* The mark serializes the service writes and rollback with setup and
     * the uninstaller's scan and deletes. */
    if (wdm120) {
        int held = wdm120Take(&r);
        if (held != HC_MARK_MADE) {
            if (held == HC_MARK_TAKEN)
                printf("wdm120 %s: the kit is being installed or removed, or another adoption or release is under way; nothing changed. "
                       "If none is running, delete the key HKEY_LOCAL_MACHINE\\%s with the registry editor, then try again.\n",
                       name, WDM120_MARK_KEY);
            else
                printf("wdm120 %s: cannot make the kit's mark, error %ld; nothing changed\n", name, r);
            goto unlock;
        }
    }
    memset(&keys, 0, sizeof(keys));
    keys.desc = desc;
    keys.serviceName = name;
    strcpy(service, "System\\CurrentControlSet\\Services\\"); strcat(service, name);
    r = RegOpenKey(HKEY_LOCAL_MACHINE, service, &keys.service);
    if (r) {
        if (settle && (r == ERROR_FILE_NOT_FOUND || r == ERROR_PATH_NOT_FOUND)) {
            printf("%s %s: settle: the service no longer exists; nothing to settle\n", command, name);
            if (journalCopy && *journalCopy)
                printf("%s %s: delete %s from System32\\Drivers by hand if it is the kit's stub copy\n",
                       command, name, journalCopy);
            coreResult = 1;
        } else {
            printf("%s: cannot open service %s, error %ld\n", command, name, r);
        }
        goto removeMark;
    }
    r = RegOpenKey(keys.service, "Parameters", &keys.parameters);
    if (r != ERROR_SUCCESS && r != ERROR_FILE_NOT_FOUND) {
        printf("%s: cannot open Parameters, error %ld\n", command, r);
        goto closeService;
    }
    /* A release of an older WKW120 binding retains its existing scheme. */
    if (wdm120 && !settle && wdm600System()) {
        if (!release) keys.desc = &HcWdm600Desc;
        else {
            HcValue image = {0};
            int read = adoptionRead(&keys, 0, &image);
            const char *leaf;
            image.present = read == 1;
            if (read < 0 || (read == 1 && !hcString(&image))) {
                printf("%s: cannot read ImagePath for %s\n", command, name);
                if (keys.parameters) RegCloseKey(keys.parameters);
                goto closeService;
            }
            leaf = read == 1 ? hcPathLeaf((const char *)image.data) : "";
            if (hcIsStubCopy(leaf, hcWdm600CopyLead, hcWdm600CopyKinds))
                keys.desc = &HcWdm600LegacyDesc;
            else if (hcSame(leaf, "WKS600L.SYS") || hcSame(leaf, "WKS600U.SYS") ||
                hcIsWks600Copy(leaf, NULL))
                keys.desc = &HcWdm600Desc;
        }
    }
    if (keys.desc->perService) {
        if (!wksNativeDrivers(&fs, drivers, &keys.machine)) {
            printf("%s: cannot access the native System32\\Drivers directory\n", command);
            if (keys.parameters) RegCloseKey(keys.parameters);
            goto closeService;
        }
    } else {
        length = GetSystemDirectory(drivers, sizeof(drivers));
        if (!length || length >= sizeof(drivers) - 9) {
            printf("%s: cannot find System32\\Drivers\n", command);
            if (keys.parameters) RegCloseKey(keys.parameters);
            goto closeService;
        }
        strcat(drivers, "\\Drivers");
    }
    ops.context = &keys; ops.read = adoptionRead; ops.write = adoptionWrite;
    ops.imports = adoptionImports; ops.exists = adoptionStubExists;
    ops.foreign = wdm120 ? adoptionForeign : NULL;
    ops.service = name; ops.stopped = serviceStopped;
    /* Each WDM scheme owns its own copy names. WDM copies keep record
     * 0039's content record. NDIS 5.1 copies carry an ownership token. */
    copySupported = win2000 || keys.desc == &HcWdm600LegacyDesc;
    ops.copy = !copySupported ? NULL : keys.desc->strictCopy ? stubCopyNew : stubCopyPlain;
    ops.remove = copySupported ? copyRemove : NULL;
    ops.taken = copySupported ? stubTaken : NULL;
    ops.identity = copySupported || settle ? stubIdentity : NULL;
    ops.intend = transaction && !wdm120 && !settle ? ndisIntend : NULL;
    if (keys.desc->perService) {
        ops.wks600Classify = wksDriverClassify;
        ops.copy = wksCopyNew;
        ops.remove = wksCopyRemove;
        ops.taken = wksCopyTaken;
        ops.identity = wksCopyIdentity;
    }
    if (settle)
        coreResult = HcAdoptSettle(&ops, desc, drivers, journalCopy ? journalCopy : "",
                                   journalId ? journalId : "", mode == ADOPTION_SETTLE_RELEASE, &why);
    else if (!wdm120)
        coreResult = HcNdis51(&ops, drivers, release, &why);
    else if (keys.desc == &HcWdm600LegacyDesc)
        coreResult = HcAdoptCore(&ops, keys.desc, drivers, release, &why);
    else
        coreResult = keys.desc == &HcWdm600Desc ? HcWdm600(&ops, drivers, release, &why)
                                                : HcWdm120(&ops, drivers, release, &why);
    stubHeldClose();
    if (fs.revert && !fs.revert(fs.previous))
        printf("wdm120: cannot restore WOW64 file redirection\n");
    free(keys.reportData);
    if (keys.parameters) RegCloseKey(keys.parameters);
    if (!coreResult && keys.madeParameters) {
        r = RegDeleteKey(keys.service, "Parameters");
        if (r) printf("%s: cannot remove new Parameters key, error %ld\n", command, r);
    }
    printf("%s %s: %s%s\n", command, name, settle ? "settle: " : "", why);
    if (whyOut) *whyOut = why;
closeService:
    RegCloseKey(keys.service);
removeMark:
    if (wdm120) {
        r = RegDeleteKey(HKEY_LOCAL_MACHINE, WDM120_MARK_KEY);
        if (r != ERROR_SUCCESS) {
            printf("wdm120: cannot take away the kit's mark, error %ld; delete the key HKEY_LOCAL_MACHINE\\%s with the registry editor\n",
                   r, WDM120_MARK_KEY);
            if (coreResult > 0) coreResult = 0;
        }
    }
unlock:
    unlockDatabase(lock);
    CloseServiceHandle(scm);
    return coreResult;
}

static const char ndisKitKey[] = "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit";
static const char *const ndisJournalValues[HC_N51_FIELDS] = {
    "Ndis51PendingOp", "Ndis51PendingLevel", "Ndis51PendingPhase", "Ndis51PendingCopy", "Ndis51PendingCopyId",
    "Ndis51Pending", "Ndis51PendingPrior"
};
static const char ndisOwnerValue[] = "Ndis51Service";

static LONG ndisReadString(HKEY key, const char *value, char *buffer, DWORD capacity)
{
    DWORD type, size = capacity;
    LONG error = RegQueryValueEx(key, value, NULL, &type, (BYTE *)buffer, &size);
    if (error == ERROR_FILE_NOT_FOUND) buffer[0] = 0;
    if (error == ERROR_SUCCESS &&
        (type != REG_SZ || !size || size > capacity || buffer[size - 1] || strlen(buffer) + 1 != size))
        error = ERROR_INVALID_DATA;
    return error;
}

static int ndisMissing(LONG error)
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

/* Every field is read whether or not Pending is there, so that recovery
 * can clear what a stop left before Pending was written or after it went. */
static int ndisJournalRead(void *context, HcNdis51Journal *j)
{
    HKEY key;
    char *values[HC_N51_FIELDS];
    DWORD capacity[HC_N51_FIELDS];
    int i;
    LONG error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, ndisKitKey, 0, KEY_QUERY_VALUE, &key);
    int allowEmptyOp = context && *(const int *)context;
    if (ndisMissing(error)) return 0;
    values[HC_N51_OP] = j->op; capacity[HC_N51_OP] = sizeof(j->op);
    values[HC_N51_LEVEL] = j->level; capacity[HC_N51_LEVEL] = sizeof(j->level);
    values[HC_N51_PHASE] = j->phase; capacity[HC_N51_PHASE] = sizeof(j->phase);
    values[HC_N51_COPY] = j->copy; capacity[HC_N51_COPY] = sizeof(j->copy);
    values[HC_N51_COPY_ID] = j->copyId; capacity[HC_N51_COPY_ID] = sizeof(j->copyId);
    values[HC_N51_PENDING] = j->service; capacity[HC_N51_PENDING] = sizeof(j->service);
    values[HC_N51_PRIOR] = j->prior; capacity[HC_N51_PRIOR] = sizeof(j->prior);
    if (error == ERROR_SUCCESS) {
        for (i = 0; i < HC_N51_FIELDS && error == ERROR_SUCCESS; ++i) {
            error = ndisReadString(key, ndisJournalValues[i], values[i], capacity[i]);
            if (error == ERROR_FILE_NOT_FOUND) error = ERROR_SUCCESS;
            else if (error != ERROR_SUCCESS) values[i][0] = 0;
            /* Recovery requires a present operation value to name one. */
            else if (i == HC_N51_OP && !allowEmptyOp && !*j->op) error = ERROR_INVALID_DATA;
            /* A present but empty service or rollback record would read as
             * absent (no journal, or a committed level): malformed instead. */
            else if (!HcNdis51JournalValueValid(i, values[i])) error = ERROR_INVALID_DATA;
        }
        RegCloseKey(key);
    }
    if (error != ERROR_SUCCESS)
        printf("ndis51 transact %s: cannot read the journal, error %ld\n", j->service, error);
    return error != ERROR_SUCCESS;
}

static LONG ndisKitWrite(const char *value, const char *data)
{
    HKEY key;
    DWORD access = KEY_SET_VALUE | KEY_QUERY_VALUE;
    LONG error;
    if (data)
        error = RegCreateKeyEx(HKEY_LOCAL_MACHINE, ndisKitKey, 0, NULL, REG_OPTION_NON_VOLATILE,
                               access, NULL, &key, NULL);
    else
        error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, ndisKitKey, 0, access, &key);
    if (!data && ndisMissing(error)) return ERROR_SUCCESS;
    if (error != ERROR_SUCCESS) return error;
    if (data)
        error = RegSetValueEx(key, value, 0, REG_SZ, (const BYTE *)data, (DWORD)strlen(data) + 1);
    else {
        error = RegDeleteValue(key, value);
        if (error == ERROR_FILE_NOT_FOUND) error = ERROR_SUCCESS;
    }
    if (error == ERROR_SUCCESS) error = RegFlushKey(key);
    RegCloseKey(key);
    return error;
}

static int ndisJournalWrite(void *context, int field, const char *value)
{
    LONG error = ndisKitWrite(ndisJournalValues[field], value);
    (void)context;
    if (error != ERROR_SUCCESS)
        printf("ndis51 transact: cannot %s %s, error %ld\n",
               value ? "write" : "delete", ndisJournalValues[field], error);
    return error != ERROR_SUCCESS;
}

/* The apply's hook: the stub copy name goes into the journal before the
 * copy is made or deleted, its identity (COPYID) once it is verified and
 * before any service value changes. */
static int ndisIntend(void *context, const char *copyName, const char *copyId)
{
    int field = copyId ? HC_N51_COPY_ID : HC_N51_COPY;
    const char *data = copyId ? copyId : copyName;
    LONG error = ndisKitWrite(ndisJournalValues[field], data);
    (void)context;
    printf("ndis51 transact: write %s %s, result %ld\n", ndisJournalValues[field], data, error);
    return error == ERROR_SUCCESS;
}

static int ndisOwnerRead(void *context, char *owner)
{
    HKEY key;
    LONG error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, ndisKitKey, 0, KEY_QUERY_VALUE, &key);
    (void)context;
    *owner = 0;
    if (error == ERROR_SUCCESS) {
        error = ndisReadString(key, ndisOwnerValue, owner, HC_NDIS51_SERVICE_CAP);
        RegCloseKey(key);
    }
    if (ndisMissing(error)) return 0;
    if (error != ERROR_SUCCESS) printf("ndis51 transact: cannot read %s, error %ld\n", ndisOwnerValue, error);
    return error != ERROR_SUCCESS;
}

static int ndisOwnerWrite(void *context, const char *name)
{
    LONG error = ndisKitWrite(ndisOwnerValue, name);
    (void)context;
    printf("ndis51 transact %s: write %s, result %ld\n", name, ndisOwnerValue, error);
    return error != ERROR_SUCCESS;
}

static int ndisTransactAdopted(void *context, const char *name)
{
    char path[512], image[512];
    HKEY key;
    LONG error;
    (void)context;
    if (!HcNdis51VersionKey(path, name, 0)) return -1;
    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &key);
    if (error == ERROR_SUCCESS) {
        error = ndisReadString(key, "WkNdis51Image", image, sizeof(image));
        RegCloseKey(key);
    }
    if (ndisMissing(error)) return 0;
    if (error == ERROR_SUCCESS) return *image != 0;
    printf("ndis51 transact %s: cannot read WkNdis51Image, error %ld\n", name, error);
    return -1;
}

static int ndisTransactVersion(void *context, const char *name, const char *level)
{
    (void)context;
    return ndis51Version(name, level);
}

/* 0 done, 1 refused or rolled back, 4 a failed rollback or cleanup (unresolved). */
static int ndisTransactApply(void *context, const char *name, int release, int win2000)
{
    const char *why;
    int core;
    (void)context;
    core = adoptionCore(&HcNdis51Desc, name, release ? ADOPTION_RELEASE : ADOPTION_ADOPT, win2000,
                        NULL, NULL, 1, &why);
    return HcAdoptApplyResult(core, why);
}

static int ndisTransactSettle(void *context, const char *name, const char *journalCopy,
                              const char *journalId, int release, int win2000)
{
    (void)context;
    return adoptionCore(&HcNdis51Desc, name, release ? ADOPTION_SETTLE_RELEASE : ADOPTION_SETTLE, win2000,
                        journalCopy, journalId, 1, NULL);
}

/* The native-load checks of a transaction on Windows 2000 (record 0044,
 * section 3.8), in the transact exits: those of ndis51NativeRelease for
 * one service, of ndis51Native for every adopted miniport. */
static int ndisTransactNative(void *context, const char *service)
{
    int result;
    (void)context;
    result = ndis51NativeRelease(service);
    return !result ? 0 : result == 2 ? HC_N51_NATIVE_MISSING : HC_N51_NATIVE_UNREADABLE;
}

static int ndisTransactNativeAll(void *context)
{
    int result;
    (void)context;
    result = ndis51Native(NULL);
    return result == HC_NATIVE_LOADS ? 0 : result == HC_NATIVE_MISSING ? HC_N51_NATIVE_MISSING :
           HC_N51_NATIVE_UNREADABLE;
}

static int ndisTransactDevices(void *context, const char *name, int enable)
{
    int result;
    (void)context;
    ndisKeepRecord = !enable;
    result = ndis51Devices(name, enable);
    ndisKeepRecord = 0;
    return result;
}

static int ndisRecordedAndStopped(void *context, const char *name)
{
    NdisDevices devices;
    char *ids = NULL;
    size_t size = 0;
    int recorded;
    unsigned long error;
    if (!HcNdis51VersionKey(devices.parameters, name, 0)) return 0;
    error = ndisDeviceRead(&devices, &ids, &size);
    recorded = !error && size && hcNdis51IdsValid(ids, size) && *ids;
    free(ids);
    return recorded && serviceStopped(context, name) == 1;
}

static int ndisTransactRemoving(void *context)
{
    (void)context;
    return ndis51RemovalActive();
}

/* One of the kit's ownership marks in its open uninstall entry KEY: 0
 * absent, 1 REG_DWORD 1, -1 any other value or one that cannot be read. */
static int ndisMarkRead(HKEY key, const char *name)
{
    DWORD type, value = 0, size = sizeof(value);
    LONG error = RegQueryValueEx(key, name, NULL, &type, (BYTE *)&value, &size);
    if (ndisMissing(error)) return 0;
    if (error == ERROR_SUCCESS && (type != REG_DWORD || size != sizeof(value))) error = ERROR_INVALID_DATA;
    if (error == ERROR_SUCCESS && value == 1) return 1;
    if (error == ERROR_SUCCESS) error = ERROR_INVALID_DATA;
    printf("ndis51 transact uninstall: %s is not REG_DWORD 1 or cannot be read, error %ld; scanning the services\n",
           name, error);
    return -1;
}

/* The in-use scan of the uninstall, when either of the kit's marks for the
 * NDIS 5.1 stubs (its uninstall entry's DWORDs Ndis51 and Ndis51K) is there:
 * one that is there but cannot be read is not taken as clear, and the scan
 * is skipped only when both are absent (HcNdis51MarksScan). ALWAYS (transact
 * scan, for component removal): the scan runs whatever the marks. */
static int ndisTransactInUse(void *context, int always)
{
    HKEY key;
    LONG error;
    int ndis51 = -1, ndis51k = -1;
    (void)context;
    if (always) return ndis51InUse();
    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, ndisKitKey, 0, KEY_QUERY_VALUE, &key);
    if (ndisMissing(error)) return 0;
    if (error == ERROR_SUCCESS) {
        ndis51 = ndisMarkRead(key, "Ndis51");
        ndis51k = ndisMarkRead(key, "Ndis51K");
        RegCloseKey(key);
    } else {
        printf("ndis51 transact uninstall: cannot open the kit's entry, error %ld; scanning the services\n", error);
    }
    if (!HcNdis51MarksScan(ndis51, ndis51k)) return 0;
    return ndis51InUse();
}

/* The machine-wide Ndis51ReportVersion (record 0044, section 3.2.1), the
 * value the stubs read at load, for the transaction's level. */
static const char ndisMachineKey[] = "System\\CurrentControlSet\\Control\\WdmKit";

static int ndisMachineRead(void *context, char *prior)
{
    HKEY key;
    DWORD type, value = 0, size = sizeof(value);
    LONG error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, ndisMachineKey, 0, KEY_QUERY_VALUE, &key);
    (void)context;
    if (error == ERROR_SUCCESS) {
        error = RegQueryValueEx(key, "Ndis51ReportVersion", NULL, &type, (BYTE *)&value, &size);
        RegCloseKey(key);
    }
    if (ndisMissing(error)) {
        strcpy(prior, "-");
        return 0;
    }
    if (error == ERROR_SUCCESS && (type != REG_DWORD || size != sizeof(value) || value > 1))
        error = ERROR_INVALID_DATA;
    if (error != ERROR_SUCCESS) {
        printf("ndis51 transact: cannot read Ndis51ReportVersion as REG_DWORD 0 or 1, error %ld\n", error);
        return 1;
    }
    strcpy(prior, value ? "1" : "0");
    return 0;
}

static int ndisMachineWrite(void *context, const char *value)
{
    HKEY key;
    DWORD data = value && *value == '1';
    LONG error;
    (void)context;
    if (value)
        error = RegCreateKeyEx(HKEY_LOCAL_MACHINE, ndisMachineKey, 0, NULL, REG_OPTION_NON_VOLATILE,
                               KEY_SET_VALUE | KEY_QUERY_VALUE, NULL, &key, NULL);
    else
        error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, ndisMachineKey, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, &key);
    if (!value && ndisMissing(error)) return 0;
    if (error == ERROR_SUCCESS) {
        if (value) error = RegSetValueEx(key, "Ndis51ReportVersion", 0, REG_DWORD, (const BYTE *)&data, sizeof(data));
        else if ((error = RegDeleteValue(key, "Ndis51ReportVersion")) == ERROR_FILE_NOT_FOUND) error = ERROR_SUCCESS;
        if (error == ERROR_SUCCESS) error = RegFlushKey(key);
        RegCloseKey(key);
    }
    if (error != ERROR_SUCCESS)
        printf("ndis51 transact: cannot %s Ndis51ReportVersion, error %ld\n", value ? "write" : "delete", error);
    return error != ERROR_SUCCESS;
}

/* Setup's migration on Windows 2000 (record 0044, section 3.2.1): the
 * override of SERVICE's adapters, journaled ("-" none, "0", "1") before
 * it goes so that a rollback puts it back. */
static int ndisMachineReadOverride(void *context, const char *service, char *prior)
{
    char path[512];
    HKEY key;
    DWORD type, value = 0, size = sizeof(value);
    LONG error;
    (void)context;
    if (!HcNdis51VersionKey(path, service, 0)) return 1;
    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &key);
    if (error == ERROR_SUCCESS) {
        error = RegQueryValueEx(key, "WkNdis51ReportVersion", NULL, &type, (BYTE *)&value, &size);
        RegCloseKey(key);
    }
    if (ndisMissing(error)) {
        strcpy(prior, "-");
        return 0;
    }
    if (error == ERROR_SUCCESS && (type != REG_DWORD || size != sizeof(value) || value > 1))
        error = ERROR_INVALID_DATA;
    if (error != ERROR_SUCCESS) {
        printf("ndis51 transact %s: cannot read WkNdis51ReportVersion as REG_DWORD 0 or 1, error %ld\n",
               service, error);
        return 1;
    }
    strcpy(prior, value ? "1" : "0");
    return 0;
}

/* VALUE "0" or "1" (a put-back), NULL deletes (the migration); a flush
 * follows a change that took effect. */
static int ndisMachineWriteOverride(void *context, const char *service, const char *value)
{
    char path[512];
    HKEY key;
    DWORD data = value && *value == '1';
    LONG error;
    (void)context;
    if (!HcNdis51VersionKey(path, service, 0)) return 1;
    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, &key);
    if (!value && ndisMissing(error)) return 0;
    if (error == ERROR_SUCCESS) {
        if (value) {
            error = RegSetValueEx(key, "WkNdis51ReportVersion", 0, REG_DWORD, (const BYTE *)&data, sizeof(data));
            if (error == ERROR_SUCCESS) error = RegFlushKey(key);
        } else {
            error = RegDeleteValue(key, "WkNdis51ReportVersion");
            if (error == ERROR_FILE_NOT_FOUND) error = ERROR_SUCCESS;
            else if (error == ERROR_SUCCESS) error = RegFlushKey(key);
        }
        RegCloseKey(key);
    }
    if (error != ERROR_SUCCESS)
        printf("ndis51 transact %s: cannot %s WkNdis51ReportVersion, error %ld\n", service,
               value ? "write" : "delete", error);
    return error != ERROR_SUCCESS;
}

static int ndis51Transact(int argc, char **argv)
{
    static const HcNdis51TransactionOps ops = {
        NULL, ndisJournalRead, ndisJournalWrite, ndisOwnerRead, ndisOwnerWrite,
        ndisTransactAdopted, ndisTransactVersion, ndisTransactApply,
        ndisTransactDevices, ndisRecordedAndStopped, serviceStopped, ndisTransactSettle,
        ndisTransactRemoving, ndisTransactInUse, ndisTransactNative, ndisTransactNativeAll
    };
    DWORD version = GetVersion() & 0x8000ffffUL;
    HANDLE transaction;
    HcNdis51Machine machine = { NULL, ndisMachineRead, ndisMachineWrite, NULL, ndisMachineReadOverride,
                                ndisMachineWriteOverride };
    const char *name = "", *level = "";
    char path[512];
    int command, result;
    /* A trailing "level 0|1" (recover and adopt): the machine-wide level,
     * taken only where the command's shape leaves room for it, so that a
     * service named "level" can still be given an adapter level. */
    if (!stricmp(argv[argc - 2], "level") &&
        ((argc == 6 && !stricmp(argv[3], "recover")) ||
         ((argc == 7 || argc == 8) && !stricmp(argv[3], "adopt")))) {
        machine.value = argv[argc - 1];
        argc -= 2;
        if (strcmp(machine.value, "0") && strcmp(machine.value, "1")) {
            ndis51Usage();
            return 2;
        }
    }
    if (argc == 4 && !stricmp(argv[3], "recover")) command = HC_N51_RECOVER;
    else if (argc == 4 && !stricmp(argv[3], "uninstall")) command = HC_N51_UNINSTALL;
    else if (argc == 4 && !stricmp(argv[3], "scan")) command = HC_N51_SCAN;
    else if ((argc == 5 || argc == 6) && !stricmp(argv[3], "adopt")) command = HC_N51_ADOPT;
    else if (argc == 5 && !stricmp(argv[3], "release")) command = HC_N51_RELEASE;
    else if (argc == 6 && !stricmp(argv[3], "version")) command = HC_N51_VERSION;
    else {
        ndis51Usage();
        return 2;
    }
    if (argc == 6) {
        level = argv[5];
        if (strcmp(level, "0") && strcmp(level, "1")) {
            ndis51Usage();
            return 2;
        }
    }
    if (command != HC_N51_RECOVER && command != HC_N51_UNINSTALL && command != HC_N51_SCAN) {
        name = argv[4];
        if (!HcNdis51VersionKey(path, name, 0)) {
            printf("ndis51 transact: invalid service name\n");
            return 2;
        }
    }
    /* An upgrade can carry NDIS 5.1 state onto an unsupported system: keep
     * the kit and its recovery records if any state remains, and its stubs
     * while a miniport is still adopted through them, decided under the
     * transaction mutex (HcNdis51Elsewhere). */
    if ((command == HC_N51_UNINSTALL || command == HC_N51_SCAN) &&
        version != 5 && version != 0x0105 && version != 0x0205) {
        HcNdis51TransactionOps elsewhere = ops;
        int allowEmptyOp = 1;
        elsewhere.context = &allowEmptyOp;
        result = ndis51TransactionTake(&transaction, 0);
        if (result) return HcNdis51LockExit(command, result);
        result = HcNdis51Elsewhere(&elsewhere, command);
        ndis51TransactionDrop(transaction);
        return result;
    }
    if (version != 5 && (command == HC_N51_ADOPT || (version != 0x0105 && version != 0x0205))) {
        printf("ndis51 transact requires Windows 2000, XP or Server 2003; adopt requires Windows 2000\n");
        return 2;
    }
    if (command == HC_N51_ADOPT && HcHostServiceRefused(name, version)) {
        printf("ndis51 transact adopt: " HC_HOST_SERVICE_REFUSAL);
        return 2;
    }
    result = ndis51TransactionTake(&transaction, 0);
    if (result) return HcNdis51LockExit(command, result);
    result = HcNdis51TransactMachine(&ops, &machine, version == 5, command, name, level);
    ndis51TransactionDrop(transaction);
    return result;
}

/* Keep the error of a failed staging, copy or move before removing the
 * staging file or checking the destination can change it. */
static DWORD dataError;

static int dataMakeTemp(void *context, const char *folder, char *out)
{
    int done = diskMakeTemp(context, folder, out);
    if (!done) dataError = GetLastError();
    return done;
}

static int dataCopy(void *context, const char *from, const char *to)
{
    int done = diskCopy(context, from, to);
    if (!done) dataError = GetLastError();
    return done;
}

static int dataMoveNew(void *context, const char *from, const char *to)
{
    int done = diskMoveNew(context, from, to);
    if (!done) dataError = GetLastError();
    return done;
}

/* A driver that imports stream.sys needs it in System32\Drivers, where the
 * host's loader looks (design record 0033, section 3.9, question 327): put
 * the STREAM.SYS beside HOSTCTL.EXE there when none is, and never over one
 * that is. */
static void placeStreamLibrary(const char *driverFile)
{
    static const HcFiles disk = {NULL, dataMakeTemp, diskExists, dataCopy, dataMoveNew, diskWritable, diskRemove};
    char drivers[MAX_PATH], here[MAX_PATH], stray[HC_PATH_CAP];
    int result;
    if (!fileImports(driverFile, "stream.sys")) return;
    if (!GetSystemDirectory(drivers, MAX_PATH - 20)) return;
    strcat(drivers, "\\drivers");
    if (!GetModuleFileName(NULL, here, MAX_PATH) || !strrchr(here, '\\')) return;
    *strrchr(here, '\\') = 0;
    dataError = 0;
    result = HcPlaceLibrary(&disk, drivers, here, HC_STREAM_NAME, stray);
    switch (result) {
    case HC_PLACED: printf("placed %s in %s\n", HC_STREAM_NAME, drivers); break;
    case HC_PRESENT: printf("%s is already in %s and is left as it is\n", HC_STREAM_NAME, drivers); break;
    case HC_NO_SOURCE: printf("the driver imports stream.sys; %s is not beside HOSTCTL.EXE and not in %s, copy it there\n",
                              HC_STREAM_NAME, drivers); break;
    default: printf("%s could not be placed in %s, error %lu\n", HC_STREAM_NAME, drivers, dataError); break;
    }
    if (stray[0]) printf("the staging file %s could not be removed, delete it\n", stray);
}

/* Apply Setup's pending settings only to a newly created service. */
static int applySetupLevels(const char *drivers)
{
    static const char *const names[] = { "WdmApproximate", "WdmMaxLevel", "NdisMaxLevel" };
    HKEY settings, service;
    LONG result;
    int refused = 0;
    unsigned i;
    result=RegOpenKey(HKEY_LOCAL_MACHINE,
        "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit", &settings);
    if (result==ERROR_FILE_NOT_FOUND) return 1;
    if (result==ERROR_SUCCESS) {
        result=RegOpenKey(HKEY_LOCAL_MACHINE, HOST_KEY, &service);
        if (result==ERROR_SUCCESS) {
            for (i=0;i<sizeof(names)/sizeof(names[0]);++i) {
                DWORD value, type, bytes=4;
                result=RegQueryValueEx(settings,names[i],NULL,&type,(BYTE *)&value,&bytes);
                if (result==ERROR_FILE_NOT_FOUND || result==ERROR_MORE_DATA) {
                    result=ERROR_SUCCESS;
                    continue;
                }
                if (result!=ERROR_SUCCESS) break;
                if (type!=REG_DWORD || bytes!=4 ||
                    (i==0 ? value>2 : !HcHostCapLevel(i==1 ? WKVC_WDM : WKVC_NDIS,value))) continue;
                if ((i==0 && value==2) || (i==2 && value==0x614)) {
                    const char *record=i==0 ? "SetupWdmApproximate" : "SetupNdisMaxLevel";
                    DWORD previous=2, live;
                    bytes=4;
                    result=RegQueryValueEx(service,names[i],NULL,&type,(BYTE *)&live,&bytes);
                    if (result==ERROR_SUCCESS || result==ERROR_MORE_DATA) {
                        result=ERROR_SUCCESS;
                        continue;
                    }
                    if (result!=ERROR_FILE_NOT_FOUND) break;
                    if (i==2) {
                        bytes=4;
                        result=RegQueryValueEx(settings,record,NULL,&type,(BYTE *)&previous,&bytes);
                        if (result==ERROR_FILE_NOT_FOUND) previous=1;
                        else if (result!=ERROR_SUCCESS || type!=REG_DWORD || bytes!=4 || !previous) {
                            if (result==ERROR_SUCCESS) result=ERROR_INVALID_DATA;
                            break;
                        }
                    }
                    result=RegSetValueEx(service,record,0,REG_DWORD,(BYTE *)&previous,4);
                    if (result!=ERROR_SUCCESS) break;
                }
                if ((i==0 && value<2) || i==1) {
                    HANDLE mutex;
                    if (!wdmLegacyCanLower(GetVersion(), &mutex)) {
                        refused=1;
                        break;
                    }
                    /* Only a service created by this call gets pending
                     * settings, so zero can leave WdmApproximate absent.
                     * The Microsoft route still requires the floor check. */
                    if (i==1 || value!=0)
                        result=RegSetValueEx(service,names[i],0,REG_DWORD,(BYTE *)&value,4);
                    wdmLegacyUnlock(mutex);
                } else {
                    result=RegSetValueEx(service,names[i],0,REG_DWORD,(BYTE *)&value,4);
                }
                if (result!=ERROR_SUCCESS) break;
            }
            RegCloseKey(service);
        }
        RegCloseKey(settings);
    }
    if (result==ERROR_SUCCESS && !refused) return 1;
    if (!refused)
        printf("Setup's reported levels could not be saved in the host's service key, error %ld.\n", result);
    if (HcHostUnregister(&hostOps, drivers)!=HC_HOST_REMOVED)
        printf("The new WDMHOST service could not be removed. Set its reported levels with HOSTCTL before starting it.\n");
    return 0;
}

static int installHeld(char **argv, const INFHELD *held, const IDLIST *ids, unsigned long quirks);

static int install(int argc, char **argv)
{
    static char multi[32768];                       /* several INFs; an xHCI INF alone takes 3.4 KB */
    IDLIST ids;
    INFHELD held;
    unsigned long quirks = 0;
    int result;
    if (argc < 4) { printf("usage: HOSTCTL install NAME SYSFILE [/inf INF ...] [/quirks N] [HWID ...] [/parse]\n"); return 2; }
    multi[0] = multi[1] = 0;
    ids.multi = multi;
    ids.used = 0;
    ids.capacity = sizeof(multi);
    if (infParseRequested(argc, argv))
        return infParse(argc, argv, HOST_KEY "\\Drivers\\", &ids, stdout);
    if (!HcHostDriversApply(GetVersion())) {
        printf("install: the WDM driver host runs on NT 3.1 to 4.0 only. On Windows 2000 and later, "
               "install the driver from its INF with Add Hardware or Have Disk (convert it with the "
               "RDC INF Converter if it needs one); nothing was changed.\n");
        return 2;
    }
    /* Every /inf INF is read, parsed and held before anything is changed,
     * so an INF that cannot be opened or read, or memory that runs out,
     * stops the command with the host, the driver file and the registry as
     * they were; the IDs and the AddReg import both come from what is held. */
    if (infHoldArgs(argc, argv, HOST_KEY "\\Drivers\\", &held, &ids, &quirks)) return 1;
    result = installHeld(argv, &held, &ids, quirks);
    infRelease(&held);
    return result;
}

/* The data files an INF copies to System32\Drivers beside its driver (the
 * tables a wireless driver opens by name). Each is taken from the INF's own
 * folder. A file already there with the same content is left; a different
 * one is kept and named; a file missing beside the INF, one the INF sends
 * elsewhere and one a file system cannot take are named and the install goes
 * on. Only a copy that fails otherwise stops the install, before the
 * driver's key is written. */
typedef struct { const char *inf; const char *drivers; int failed; } DATAPLACE;

static void placeDataFile(const char *dest, const char *source, int result, int dirid, int subdir, void *context)
{
    static const HcFiles disk = {NULL, dataMakeTemp, diskExists, dataCopy, dataMoveNew, diskWritable, diskRemove};
    DATAPLACE *p = context;
    char from[HC_PATH_CAP], to[HC_PATH_CAP], stray[HC_PATH_CAP];
    int placed;
    if (result == INF_DATA_ELSEWHERE) {
        printf("data file %s goes to directory %d%s in the INF, not to %s; it is not copied, "
               "copy it to the folder the INF's DestinationDirs names\n",
               dest, dirid, subdir ? " (a subdirectory)" : "", p->drivers);
        return;
    }
    if (result == INF_DATA_BADNAME) {
        printf("data file %s is not copied: its INF name is not a plain file name; copy it to %s by hand\n",
               dest, p->drivers);
        return;
    }
    if (result == INF_DATA_TOOLONG || result == INF_DATA_TOOMANY) {
        printf("data file %s is not copied: %s; copy it to %s by hand\n", dest,
               result == INF_DATA_TOOLONG ? "its name is too long" : "the INF lists more files than are read",
               p->drivers);
        return;
    }
    if (!hcSibling(from, p->inf, source) || !hcJoin(to, p->drivers, dest)) {
        printf("data file %s is not copied: path too long; copy it to %s by hand\n", dest, p->drivers);
        return;
    }
    dataError = 0;
    placed = HcPlaceFile(&disk, p->drivers, from, to, stray);
    if (stray[0]) printf("the staging file %s could not be removed, delete it\n", stray);
    switch (placed) {
    case HC_PLACED: printf("copied %s to %s\n", dest, p->drivers); break;
    case HC_PRESENT:
        if (!diskExists(NULL, from))
            printf("%s is already in %s and is left as it is; the INF's copy is not beside it\n",
                   dest, p->drivers);
        else if (sameDiskFile(from, to)) printf("%s is already in %s\n", dest, p->drivers);
        else printf("%s in %s differs from the INF's copy and is left as it is\n", dest, p->drivers);
        break;
    case HC_NO_SOURCE:
        printf("data file %s is not beside the INF (%s); the driver may need it in %s\n", dest, from, p->drivers);
        break;
    default:
        if (dataError == ERROR_INVALID_NAME || dataError == ERROR_FILENAME_EXCED_RANGE) {
            printf("data file %s is not copied: the file system of %s does not take this name "
                   "(FAT on Windows NT 3.1 takes 8.3 names only); the driver cannot open it there\n",
                   dest, p->drivers);
            break;
        }
        printf("copy data file %s failed, error %lu\n", dest, dataError);
        p->failed = 1;
        break;
    }
}

static int installHeld(char **argv, const INFHELD *held, const IDLIST *ids, unsigned long quirks)
{
    char sourceDir[MAX_PATH], drivers[MAX_PATH], image[MAX_PATH], key[256];
    HKEY h;
    int made;
    DWORD start = 3;
    /* The driver host's image and service, as install always made them: the
     * image beside HOSTCTL.EXE is refreshed in System32\Drivers and the
     * WDMHOST service is made through the Service Control Manager. */
    if (!GetModuleFileName(NULL, sourceDir, MAX_PATH) || !strrchr(sourceDir, '\\'))
        return fail("GetModuleFileName");
    *strrchr(sourceDir, '\\') = 0;
    if (!GetSystemDirectory(drivers, MAX_PATH - 9)) return fail("GetSystemDirectory");
    strcat(drivers, "\\drivers");
    made = HcHostInstall(&hostOps, drivers, sourceDir);
    if (made == HC_HOST_FAILED) return fail("register WDMHOST");
    if (made == HC_HOST_CREATED && !applySetupLevels(drivers)) return 1;
    /* The driver goes to System32\Drivers like an INF installation, so that
     * the host also finds it when it starts with the system (drive letters
     * do not exist yet then). */
    {
        char full[MAX_PATH], *base, target[MAX_PATH];
        GetFullPathName(argv[3], MAX_PATH, full, &base);
        GetSystemDirectory(target, MAX_PATH);
        strcat(target, "\\drivers\\");
        strcat(target, base);
        if (stricmp(full, target) && !CopyFile(full, target, FALSE)) return fail("copy driver");
        placeStreamLibrary(full);
        sprintf(image, "\\SystemRoot\\System32\\drivers\\%s", base);
    }
    {
        DATAPLACE place;
        int i;
        place.drivers = drivers;
        place.failed = 0;
        for (i = 0; i < held->count; ++i) {
            place.inf = held->inf[i].path;
            infDataFiles(&held->inf[i].doc, placeDataFile, &place);
        }
        if (place.failed) return 1;
    }
    sprintf(key, HOST_KEY "\\Drivers\\%s", argv[2]);
    if (RegCreateKey(HKEY_LOCAL_MACHINE, key, &h)) return fail("RegCreateKey");
    RegSetValueEx(h, "ImagePath", 0, REG_SZ, (BYTE *)image, (DWORD)strlen(image) + 1);
    if (ids->used) RegSetValueEx(h, "HardwareIds", 0, REG_MULTI_SZ, (BYTE *)ids->multi, ids->used + 1);
    RegSetValueEx(h, "Start", 0, REG_DWORD, (BYTE *)&start, 4);
    if (quirks) RegSetValueEx(h, "PortQuirks", 0, REG_DWORD, (BYTE *)&quirks, 4);
    else RegDeleteValue(h, "PortQuirks");
    RegCloseKey(h);
    {
        char key2[256];
        sprintf(key2, HOST_KEY "\\Drivers\\%s\\AddReg", argv[2]);
        RegDeleteKey(HKEY_LOCAL_MACHINE, key2);     /* only removes an empty key; old IDs are overwritten */
    }
    infImportHeld(held, &infRegistry, stdout);
    printf("installed %s: %s\n", argv[2], image);
    infPrintIds(stdout, ids);
    return 0;
}

/* HOSTCTL host register: the driver host alone, without a hosted driver.
 * Exit 0 when the WDMHOST service was made by this call, 1 when a service
 * of the name was already there and is left as found, 2 when the copy or
 * the manager failed or, on Windows 2000 and later, when it is refused. */
static int hostRegister(int argc, char **argv)
{
    char sourceDir[MAX_PATH], drivers[MAX_PATH];
    int result;
    if (argc != 3) { printf("usage: HOSTCTL host register\n"); return 2; }
    if (!HcHostDriversApply(GetVersion())) {
        printf("host register: the WDM driver host runs on NT 3.1 to 4.0 only; nothing was changed.\n");
        return 2;
    }
    if (!GetModuleFileName(NULL, sourceDir, MAX_PATH) || !strrchr(sourceDir, '\\'))
        return failRegister("GetModuleFileName");
    *strrchr(sourceDir, '\\') = 0;
    if (!GetSystemDirectory(drivers, MAX_PATH - 9)) return failRegister("GetSystemDirectory");
    strcat(drivers, "\\drivers");
    result = HcHostRegister(&hostOps, drivers, sourceDir);
    if (result == HC_HOST_CREATED && !applySetupLevels(drivers)) return 2;
    if (result == HC_HOST_CREATED) { printf("registered the WDMHOST service\n"); return HcHostExit(result); }
    if (result == HC_HOST_PRESENT) { printf("the WDMHOST service is already there and is left as it is\n"); return HcHostExit(result); }
    return failRegister("register WDMHOST");
}

/* HOSTCTL host unregister: stops the host if it can, deletes the service
 * and the image. Exit 0 when both were removed, nonzero when either could
 * not be; what was not removed stays. */
static int hostUnregister(int argc, char **argv)
{
    char drivers[MAX_PATH];
    int result;
    if (argc != 3) { printf("usage: HOSTCTL host unregister\n"); return 2; }
    if (!GetSystemDirectory(drivers, MAX_PATH - 9)) return fail("GetSystemDirectory");
    strcat(drivers, "\\drivers");
    result = HcHostUnregister(&hostOps, drivers);
    if (result == HC_HOST_REMOVED) { printf("removed the WDMHOST service\n"); return 0; }
    printf("the WDMHOST service or its image could not be removed\n");
    return 1;
}

#include "hostctl_remove.h"

static int removeDriver(const char *name)
{
    static const char prefix[] = HOST_KEY "\\Drivers\\";
    char key[sizeof(prefix) + 255 + sizeof("\\AddReg") - 1];
    LONG result;
    if (!*name || strlen(name) > 255 || strchr(name, '\\')) {
        printf("remove: NAME must be 1 to 255 characters without a backslash\n");
        return 2;
    }
    sprintf(key, "%s%s\\AddReg", prefix, name);
    result = removeInfKey(HKEY_LOCAL_MACHINE, key);
    if (result == ERROR_SUCCESS) {
        key[strlen(prefix) + strlen(name)] = 0;
        result = RegDeleteKey(HKEY_LOCAL_MACHINE, key);
    }
    if (result != ERROR_SUCCESS) {
        printf("remove: cannot remove registry key or its INF settings: %s, error %ld\n",
               key, result);
        return 1;
    }
    printf("removed %s (takes effect at the next host start)\n", name);
    return 0;
}

static HANDLE openHost(DWORD access)
{
    return CreateFile("\\\\.\\WDMHOST", access, 0, NULL, OPEN_EXISTING, 0, NULL);
}

/* Closes the host's handle after a failed request without losing its error. */
static int hostFail(HANDLE h, const char *what)
{
    DWORD error = GetLastError();
    CloseHandle(h);
    SetLastError(error);
    return fail(what);
}

static unsigned long hostInventoryQuery(void *context, unsigned long code,
    void *buffer, unsigned long capacity, unsigned long *received)
{
    return DeviceIoControl((HANDLE)context, code, NULL, 0, buffer, capacity, received, NULL) ?
        ERROR_SUCCESS : GetLastError();
}

static int hostControllers(int argc, char **argv)
{
    WK_HOST_INV_HEADER_V2 first;
    WK_HOST_INV_HEADER *snapshot = &first.Prefix;
    DWORD capacity = sizeof(first), got, error, code = WK_IOCTL_HOST_CONTROLLERS_V2;
    HANDLE h;
    int attempt, result = 1;
    int machine = argc == 3 && !stricmp(argv[2], "/machine");
    if (argc != 2 && !machine) {
        fprintf(stderr, "usage: HOSTCTL controllers [/machine]\n");
        return 2;
    }
    h = openHost(GENERIC_READ);
    if (h == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "controllers: cannot open WDMHOST, error %lu\n", GetLastError());
        return 1;
    }
    for (attempt = 0; attempt < 5; ++attempt) {
        error = hcInventoryQuery(hostInventoryQuery, h, &code, snapshot, capacity, &got);
        if (error) {
            fprintf(stderr, "controllers: query failed, error %lu\n", error);
            break;
        }
        switch (hcInventoryCheck(snapshot, got, capacity)) {
        case HC_INV_FULL:
            if (snapshot->Version != (code == WK_IOCTL_HOST_CONTROLLERS_V2 ?
                WK_HOST_INV_VERSION_2 : WK_HOST_INV_VERSION)) {
                fprintf(stderr, "controllers: invalid inventory version\n");
                goto done;
            }
            result = hcInventoryPrint(stdout, snapshot, machine) ? 0 : 1;
            goto done;
        case HC_INV_BAD:
            fprintf(stderr, "controllers: invalid inventory reply\n");
            goto done;
        }
        capacity = snapshot->Size;
        if (snapshot != &first.Prefix) free(snapshot);
        snapshot = malloc(capacity);
        if (!snapshot) {
            fprintf(stderr, "controllers: cannot allocate inventory buffer\n");
            break;
        }
    }
    if (attempt == 5) fprintf(stderr, "controllers: inventory size kept changing\n");
done:
    if (snapshot != &first.Prefix) free(snapshot);
    CloseHandle(h);
    return result;
}

/* Prints the text the host returns for a request without input. */
static int hostText(DWORD code, const char *what)
{
    static char text[65536];
    DWORD got = 0;
    HANDLE h = openHost(GENERIC_READ);
    if (h == INVALID_HANDLE_VALUE) return fail("open WDMHOST");
    if (!DeviceIoControl(h, code, NULL, 0, text, sizeof(text), &got, NULL)) return hostFail(h, what);
    CloseHandle(h);
    fwrite(text, 1, got, stdout);
    if (got == sizeof(text)) printf("\n(%s filled the whole %lu-byte buffer and may be cut)\n", what, (DWORD)sizeof(text));
    return 0;
}

/* Sends a node request (eject, restart, rescan) and prints the NTSTATUS the
 * host returns for it; the request itself succeeds whatever that status. */
static int hostNode(DWORD code, const char *verb, ULONG node)
{
    ULONG status = 0;
    DWORD got = 0;
    HANDLE h = openHost(GENERIC_READ | GENERIC_WRITE);
    if (h == INVALID_HANDLE_VALUE) return fail("open WDMHOST");
    if (!DeviceIoControl(h, code, &node, sizeof(node), &status, sizeof(status), &got, NULL)) return hostFail(h, verb);
    CloseHandle(h);
    if (got < sizeof(status)) { printf("%s: the host returned no status\n", verb); return 1; }
    if (node == WH_ALL_NODES) printf("%s all: status %08lX\n", verb, status);
    else printf("%s %lu: status %08lX\n", verb, node, status);
    return (LONG)status < 0 ? 1 : 0;
}


/* The configured option is distinct from this start's effective option.
 * WH_IOCTL_LEVELS reports the level in force, including a failed mark. */
static unsigned configuredApproximate(void)
{
    HKEY h;
    DWORD type = 0, bytes = 4, value = 0;
    LONG result;
    unsigned notes;
    if (RegOpenKey(HKEY_LOCAL_MACHINE, HOST_KEY, &h) != ERROR_SUCCESS) return 0;
    result = RegQueryValueEx(h, "WdmApproximate", NULL, &type, (BYTE *)&value, &bytes);
    RegCloseKey(h);
    return WkVerCapOptInLevel(result != ERROR_FILE_NOT_FOUND, result == ERROR_SUCCESS ? type : 0,
        result == ERROR_SUCCESS ? bytes : 0, value, &notes);
}

static const char *approximateStatus(unsigned level)
{
    if (level == WH_LEVEL_600) return "6.00";
    return level ? "on" : "off";
}

#endif

/* KEY_WOW64_64KEY, from the Windows SDK's winnt.h. On XP and later this
 * opens the SOFTWARE view read by the kernel stubs. The kit receipt and
 * the shared Setup mark are still looked up in their original view. */
#ifndef KEY_WOW64_64KEY
#define KEY_WOW64_64KEY 0x0100
#endif

#ifndef HOSTCTL_KMDF_TEST
static LONG wdm120DeleteSoftware(const char *key, DWORD view)
{
    typedef LONG (WINAPI *DeleteKeyView)(HKEY, LPCSTR, REGSAM, DWORD);
    HMODULE advapi = GetModuleHandle("ADVAPI32.DLL");
    DeleteKeyView drop = advapi
        ? (DeleteKeyView)GetProcAddress(advapi, "RegDeleteKeyExA") : NULL;

    /* XP x86 can lack RegDeleteKeyEx; there is only one view there. */
    if (view && drop) return drop(HKEY_LOCAL_MACHINE, key, view, 0);
    return RegDeleteKey(HKEY_LOCAL_MACHINE, key);
}
#endif

static DWORD wdm120SoftwareView(DWORD version)
{
    return HcWdm120AdoptedLevel(version) && (version & 0xffff) != 5 ? KEY_WOW64_64KEY : 0;
}

#ifndef HOSTCTL_KMDF_TEST
static int wdmKmdfReadImage(void *context, char *image, int capacity)
{
    InuseKeys *keys = (InuseKeys *)context;
    DWORD type, size = (DWORD)capacity;
    LONG r = RegQueryValueEx(keys->parameters, "WkW120Image", NULL, &type, (BYTE *)image, &size);
    if (r == ERROR_FILE_NOT_FOUND) return 0;
    if (r != ERROR_SUCCESS || type != REG_SZ || size < 2 || image[size - 1] ||
        strlen(image) != size - 1) return -1;
    return 1;
}

/* Setup can call this read-only check while it holds Wdm120Busy. */
static int wdmKmdfInUse(void)
{
    InuseKeys keys = {0};
    HcInuse ops = {0};
    WksNativeFs fs = {0};
    AdoptionKeys image = {0};
    char service[256] = "", drivers[MAX_PATH], path[HC_PATH_CAP];
    int result;
    if (wdm600System()) {
        if (!wksNativeDrivers(&fs, drivers, &image.machine)) return HC_INUSE_UNREADABLE;
    } else {
        UINT length = GetSystemDirectory(drivers, sizeof(drivers));
        if (!length || length >= sizeof(drivers) - 9) return HC_INUSE_UNREADABLE;
        strcat(drivers, "\\Drivers");
        image.machine = HC_MACHINE_X86;
    }
    result = HC_INUSE_UNREADABLE;
    if (RegOpenKey(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services", &keys.services) == ERROR_SUCCESS) {
        ops.context = &keys;
        ops.next = inuseNext;
        ops.openService = inuseOpenService;
        ops.openParameters = inuseOpenParameters;
        ops.readImagePath = inuseReadImagePath;
        ops.readImage = wdmKmdfReadImage;
        ops.closeKeys = inuseCloseKeys;
        result = HcWdmKmdfInUse(&ops, drivers, wksDriverImports, &image, service, sizeof(service), path);
        RegCloseKey(keys.services);
    }
    if (fs.revert && !fs.revert(fs.previous)) result = HC_INUSE_UNREADABLE;
    if (result == HC_INUSE_FOUND) printf("wdm120: adopted KMDF service %s requires WDM 6.00\n", service);
    if (result == HC_INUSE_UNREADABLE) printf("wdm120: cannot check adopted KMDF services (%s)\n", service);
    return result;
}

#endif

#ifndef HOSTCTL_KMDF_TEST
static int wdm600VistaOptInAvailable(void)
{
    typedef VOID (WINAPI *NativeInfo)(LPSYSTEM_INFO);
    HMODULE kernel = GetModuleHandle("KERNEL32.DLL");
    NativeInfo info = kernel ? (NativeInfo)GetProcAddress(kernel, "GetNativeSystemInfo") : NULL;
    SYSTEM_INFO system;
    HKEY key;
    char product[16];
    DWORD bytes = sizeof(product), type;
    LONG result;

    if (!info) return 0;
    info(&system);
    if (system.wProcessorArchitecture != 0) return 0; /* x86 */
    result = RegOpenKeyEx(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Control\\ProductOptions",
                          0, KEY_QUERY_VALUE, &key);
    if (result != ERROR_SUCCESS) return 0;
    result = RegQueryValueEx(key, "ProductType", NULL, &type, (BYTE *)product, &bytes);
    RegCloseKey(key);
    return result == ERROR_SUCCESS && type == REG_SZ && bytes == sizeof("WinNT") &&
           !memcmp(product, "WinNT", sizeof("WinNT"));
}
#endif

/* The option's write (HOSTCTL wdm120 on|off|600): on 2000 and later both
 * copies, the SYSTEM one first (design record 0099, item 4a). */
static int wdm120Set(DWORD version, int choice, int hostIoctl, const char *key, int kitFound)
{
    HKEY h = NULL;
    LONG result;
    DWORD option, created = 0, sysCreated = 0, view = hostIoctl ? 0 : wdm120SoftwareView(version);
    const char *boot;

    if (!hostIoctl && choice < 2 && HcWdm120AdoptedLevel(version) &&
        wdmKmdfInUse() != HC_INUSE_NONE) return 1;

    result = view ? RegOpenKeyEx(HKEY_LOCAL_MACHINE, key, 0,
                                KEY_QUERY_VALUE | KEY_SET_VALUE | view, &h)
                  : RegOpenKey(HKEY_LOCAL_MACHINE, key, &h);
    /* The kit's receipt can be present only in the Win32 view. Defer
     * creation in the native view until the SYSTEM write has succeeded. */
    if (view && kitFound && HcWdm120BootKey(version, &boot) &&
        (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND))
        result = ERROR_SUCCESS;
    if (result != ERROR_SUCCESS) {
        if (hostIoctl) return fail("open WDMHOST key");
        /* Only a key that is not there is the option off already; any other
         * failure leaves the value unknown and is reported. */
        if (kitFound || (result != ERROR_FILE_NOT_FOUND && result != ERROR_PATH_NOT_FOUND)) {
            printf("wdm120: cannot open %s, error %ld\n", key, result);
            return 1;
        }
        if (choice) {
            printf("wdm120: %s is not there; the WDM 1.20 kit is not installed\n", key);
            return 1;
        }
        /* The SYSTEM copy may be there without the kit's key. */
        if (HcWdm120BootKey(version, &boot)) {
            result = RegOpenKey(HKEY_LOCAL_MACHINE, boot, &h);
            if (result == ERROR_SUCCESS) {
                result = RegDeleteValue(h, "WdmApproximate");
                RegCloseKey(h);
            }
            if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
                printf("WdmApproximate could not be changed under %s, error %ld\n", boot, result);
                return 1;
            }
        }
        printf("WdmApproximate is off.\n");
        return 0;
    }
    option = (DWORD)choice;
    /* The SYSTEM copy, which the stubs read first, changes first; off
     * removes it rather than leave a stale value. Its earlier state is kept,
     * so that a failure of the kit's key puts it back and the two copies
     * never part. The caller holds the kit's mark. */
    if (!hostIoctl && HcWdm120BootKey(version, &boot)) {
        HKEY s;
        LONG sys = choice ? RegCreateKeyEx(HKEY_LOCAL_MACHINE, boot, 0, NULL, REG_OPTION_NON_VOLATILE,
                                          KEY_READ | KEY_WRITE, NULL, &s, &sysCreated)
                          : RegOpenKey(HKEY_LOCAL_MACHINE, boot, &s);
        if (sys == ERROR_SUCCESS) {
            BYTE saved[64];
            DWORD savedType = 0, savedBytes = sizeof(saved);
            LONG had = RegQueryValueEx(s, "WdmApproximate", NULL, &savedType, saved, &savedBytes);
            if (had != ERROR_SUCCESS && had != ERROR_FILE_NOT_FOUND) sys = had;
            else if (choice) sys = RegSetValueEx(s, "WdmApproximate", 0, REG_DWORD, (BYTE *)&option, 4);
            else {
                sys = RegDeleteValue(s, "WdmApproximate");
                if (sys == ERROR_FILE_NOT_FOUND) sys = ERROR_SUCCESS;
            }
            if (sys == ERROR_SUCCESS) {
                if (choice) {
                    if (!h) result = RegCreateKeyEx(HKEY_LOCAL_MACHINE, key, 0, NULL,
                                                    REG_OPTION_NON_VOLATILE, KEY_SET_VALUE | view, NULL, &h, &created);
                    if (result == ERROR_SUCCESS)
                        result = RegSetValueEx(h, "WdmApproximate", 0, REG_DWORD, (BYTE *)&option, 4);
                } else if (h) {
                    result = RegDeleteValue(h, "WdmApproximate");
                    if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
                }
                if (result != ERROR_SUCCESS) {
                    LONG back = had == ERROR_SUCCESS ?
                        RegSetValueEx(s, "WdmApproximate", 0, savedType, saved, savedBytes) :
                        RegDeleteValue(s, "WdmApproximate");
                    if (had == ERROR_FILE_NOT_FOUND && back == ERROR_FILE_NOT_FOUND) back = ERROR_SUCCESS;
                    RegCloseKey(s);
                    if (h) RegCloseKey(h);
                    if (created == REG_CREATED_NEW_KEY && wdm120DeleteSoftware(key, view) != ERROR_SUCCESS)
                        back = ERROR_ACCESS_DENIED;
                    if (sysCreated == REG_CREATED_NEW_KEY && RegDeleteKey(HKEY_LOCAL_MACHINE, boot) != ERROR_SUCCESS)
                        back = ERROR_ACCESS_DENIED;
                    printf("WdmApproximate could not be changed, error %ld; %s\n", result,
                           back == ERROR_SUCCESS ? "nothing changed" : "the previous registry state could not be put back");
                    return 1;
                }
            }
            RegCloseKey(s);
            if (sys != ERROR_SUCCESS && sysCreated == REG_CREATED_NEW_KEY &&
                RegDeleteKey(HKEY_LOCAL_MACHINE, boot) != ERROR_SUCCESS) {
                if (h) RegCloseKey(h);
                printf("WdmApproximate could not be changed, error %ld; the new SYSTEM key could not be removed\n", sys);
                return 1;
            }
        } else if (!choice && sys == ERROR_FILE_NOT_FOUND) {
            sys = ERROR_SUCCESS;
            if (h) result = RegDeleteValue(h, "WdmApproximate");
            if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
            if (result != ERROR_SUCCESS) {
                if (h) RegCloseKey(h);
                printf("WdmApproximate could not be changed, error %ld\n", result);
                return 1;
            }
        }
        if (h) RegCloseKey(h);
        if (sys != ERROR_SUCCESS) {
            printf("WdmApproximate could not be changed under %s, error %ld; nothing changed\n", boot, sys);
            return 1;
        }
    } else {
        if (choice) result = RegSetValueEx(h, "WdmApproximate", 0, REG_DWORD, (BYTE *)&option, 4);
        else {
            result = RegDeleteValue(h, "WdmApproximate");
            if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
        }
        RegCloseKey(h);
        if (result != ERROR_SUCCESS) { printf("WdmApproximate could not be changed, error %ld\n", result); return 1; }
    }
    {
        const char *name = choice == 2 ? "6.00" : choice ? "on" : "off";
        if (hostIoctl) printf("WdmApproximate is %s. Takes effect at the next start.\n", name);
        else if (HcWdm120AdoptedLevel(version) && (version & 0xffff) != 5)
            printf("WdmApproximate is %s. Takes effect at the next load of each adopted driver.\n", name);
        else
            printf("WdmApproximate is %s. Takes effect at the next load of the WDM 1.20 supplement, at the latest at the next start.\n", name);
    }
    return 0;
}

/* Wording approval: roadmap question 566 (records 0040 and 0042). */
static void wdm120Busy(void)
{
    printf("wdm120: the kit is being installed or removed, or another adoption, release or wdm120 change is under way; nothing changed. "
           "If none is running, delete the key HKEY_LOCAL_MACHINE\\%s with the registry editor, then try again.\n",
           WDM120_MARK_KEY);
}

static int wdm120(int argc, char **argv)
{
    HKEY h;
    LONG result;
    DWORD version = GetVersion();
    int choice;
    const char *key, *boot;
    int hostIoctl, supports600;
    if (argc > 2 && (!stricmp(argv[2], "adopt") || !stricmp(argv[2], "release") || !stricmp(argv[2], "inuse")))
        return wdm120Stubs(argc, argv);
    if (argc == 3 && !stricmp(argv[2], "inuse-kmdf"))
        return HcWdm120AdoptedLevel(version) ? wdmKmdfInUse() : HC_INUSE_UNREADABLE;
    if (argc == 3 && !stricmp(argv[2], "placed")) return wdm120Placed();
    if (argc == 3 && !stricmp(argv[2], "mark")) return wdm120Mark();
    hostIoctl = HcWdm120Key(version, &key);
    supports600 = hostIoctl || HcWdm120AdoptedLevel(version);
    if (argc == 2) {
        if (hostIoctl) {
            printf("WdmApproximate is %s for the next start.\n", approximateStatus(configuredApproximate()));
            return hostText(WH_IOCTL_LEVELS, "wdm120");
        }
        /* The stubs read the SYSTEM copy first and the kit's key only when
         * that key or value is absent (design record 0099, item 4a). */
        if (HcWdm120BootKey(version, &boot)) {
            result = RegOpenKey(HKEY_LOCAL_MACHINE, boot, &h);
            if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
                printf("wdm120: cannot open %s, error %ld\n", boot, result);
                return 1;
            }
            if (result == ERROR_SUCCESS) {
                DWORD type = 0, bytes = 4, value = 0;
                result = RegQueryValueEx(h, "WdmApproximate", NULL, &type, (BYTE *)&value, &bytes);
                RegCloseKey(h);
                if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND && result != ERROR_MORE_DATA) {
                    printf("wdm120: cannot read WdmApproximate under %s, error %ld\n", boot, result);
                    return 1;
                }
                if (result != ERROR_FILE_NOT_FOUND) {
                    printf("WdmApproximate is %s.\n", HcWdmApproximateName(version, 1,
                        result == ERROR_SUCCESS ? type : 0, result == ERROR_SUCCESS ? bytes : 0, value));
                    return 0;
                }
            }
        }
        /* Only a kit key or value that is not there is the option off; a
         * key or value that cannot be read is reported, never taken as off. */
        result = RegOpenKeyEx(HKEY_LOCAL_MACHINE, key, 0,
                              KEY_QUERY_VALUE | wdm120SoftwareView(version), &h);
        if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) {
            printf("WdmApproximate is off.\n");
            return 0;
        }
        if (result != ERROR_SUCCESS) { printf("wdm120: cannot open %s, error %ld\n", key, result); return 1; }
        {
            DWORD type = 0, bytes = 4, value = 0;
            result = RegQueryValueEx(h, "WdmApproximate", NULL, &type, (BYTE *)&value, &bytes);
            RegCloseKey(h);
            /* ERROR_MORE_DATA is a value too long for a REG_DWORD, which the
             * shared rule ignores as malformed, so the option is off. */
            if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND && result != ERROR_MORE_DATA) {
                printf("wdm120: cannot read WdmApproximate, error %ld\n", result);
                return 1;
            }
            printf("WdmApproximate is %s.\n", HcWdmApproximateName(version, result != ERROR_FILE_NOT_FOUND,
                result == ERROR_SUCCESS ? type : 0, result == ERROR_SUCCESS ? bytes : 0, value));
        }
        return 0;
    }
    choice = HcWdmApproximateChoice(argc == 3 ? argv[2] : NULL, supports600);
    if (choice < 0) {
        printf("HOSTCTL wdm120 %s | adopt SERVICE | release SERVICE | inuse | inuse-kmdf | placed | mark\n",
               supports600 ? "[on|off|600]" : "[on|off]");
        return 2;
    }
    if (choice == 2 && (version & 0x8000ffffUL) == 6 && !wdm600VistaOptInAvailable()) {
        printf("wdm120: on NT 6.0, WDM 6.00 for adopted drivers requires 32-bit Windows Vista. "
               "Support for 64-bit Vista is deferred to the next release with NDIS route D.\n");
        return 2;
    }
    /* The kit's mark serializes the write with another HOSTCTL wdm120 run,
     * setup and the uninstaller, as for adopt and release. */
    if (!hostIoctl && HcWdm120BootKey(version, &boot)) {
        LONG r;
        int held, set;
        result = RegOpenKeyEx(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &h);
        if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) {
            /* Honor a mark left by an in-progress change without creating
             * the kit's mark or its parent on a machine without the kit. */
            result = RegOpenKeyEx(HKEY_LOCAL_MACHINE, WDM120_MARK_KEY, 0, KEY_READ, &h);
            if (result == ERROR_SUCCESS) {
                RegCloseKey(h);
                wdm120Busy();
                return 1;
            }
            if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) {
                if (choice) {
                    printf("wdm120: %s is not there; the WDM 1.20 kit is not installed\n", key);
                    return 1;
                }
                return wdm120Set(version, choice, hostIoctl, key, 0);
            }
            printf("wdm120: cannot open %s, error %ld\n", WDM120_MARK_KEY, result);
            return 1;
        }
        if (result != ERROR_SUCCESS) {
            printf("wdm120: cannot open %s, error %ld\n", key, result);
            return 1;
        }
        RegCloseKey(h);
        held = wdm120Take(&r);
        if (held != HC_MARK_MADE) {
            if (held == HC_MARK_TAKEN)
                wdm120Busy();
            else
                printf("wdm120: cannot make the kit's mark, error %ld; nothing changed\n", r);
            return 1;
        }
        set = wdm120Set(version, choice, hostIoctl, key, 1);
        r = RegDeleteKey(HKEY_LOCAL_MACHINE, WDM120_MARK_KEY);
        if (r != ERROR_SUCCESS) {
            printf("wdm120: cannot take away the kit's mark, error %ld; delete the key HKEY_LOCAL_MACHINE\\%s with the registry editor\n",
                   r, WDM120_MARK_KEY);
            if (!set) set = 1;
        }
        return set;
    }
    if (hostIoctl && choice < 2) {
        HANDLE mutex;
        int set;
        if (!wdmLegacyCanLower(version, &mutex)) return 1;
        set = wdm120Set(version, choice, hostIoctl, key, 0);
        wdmLegacyUnlock(mutex);
        return set;
    }
    return wdm120Set(version, choice, hostIoctl, key, 0);
}

#ifndef HOSTCTL_KMDF_TEST
/* Draft wording. The host reads EtwLog once per start. */
static int etwLogOption(int argc, char **argv)
{
    const char *key;
    HKEY h;
    LONG result;
    DWORD value;
    if (argc != 3 || (stricmp(argv[2], "on") && stricmp(argv[2], "off"))) {
        printf("HOSTCTL etwlog on|off\n");
        return 2;
    }
    if (!HcWdm120Key(GetVersion() & 0xff, &key)) return 2;
    value = (DWORD)!stricmp(argv[2], "on");
    result = RegOpenKey(HKEY_LOCAL_MACHINE, key, &h);
    if (result == ERROR_SUCCESS) {
        result = RegSetValueEx(h, "EtwLog", 0, REG_DWORD, (BYTE *)&value, sizeof(value));
        RegCloseKey(h);
    }
    if (result != ERROR_SUCCESS) {
        printf("EtwLog could not be changed, error %ld\n", result);
        return 1;
    }
    printf("EtwLog is %s from the host's next start.\n", value ? "on" : "off");
    return 0;
}

static DWORD configuredWdmLevel(void)
{
    unsigned level = configuredApproximate();
    return level ? level : WH_LEVEL_HOST;
}

/* HOSTCTL level NAME 1.0|1.05|1.10|1.20|6.00|auto: the WdmLevel value of a driver's
 * entry (design record 0006, section 9; wording approval in roadmap question
 * 566). It takes effect at the driver's next load. The host reports
 * 1.10 by default, or 1.20 or 6.00 with WdmApproximate. A higher value
 * cannot take effect. A library a hosted image imports has an entry of its
 * own by its file name without the extension (section 12). This command
 * makes the entry if the library is in System32\Drivers and has none yet. */
static int setLevel(const char *name, const char *value)
{
    char key[300], file[MAX_PATH];
    HKEY h;
    LONG result;
    unsigned long level = 0;
    if (!HcHostDriversApply(GetVersion())) {
        printf("level: a driver's own WDM level is the driver host's, on NT 3.1 to 4.0 only. "
               "On Windows 2000 and later use HOSTCTL wdm120 for adopted drivers; nothing was changed.\n");
        return 2;
    }
    if (!HcParseWdmLevel(value, &level) && stricmp(value, "auto")) {
        printf("level: expected 1.0, 1.05, 1.10, 1.20, 6.00 or auto, got %s\n", value); return 2; }
    if (level > configuredWdmLevel()) { printf("%s is above what this host implements with the configured option; nothing was changed.\n", value); return 1; }
    if (strlen(name) > 200) { printf("level: the name %s is too long\n", name); return 2; }
    sprintf(key, HOST_KEY "\\Drivers\\%s", name);
    if (RegOpenKey(HKEY_LOCAL_MACHINE, key, &h)) {
        UINT n = GetSystemDirectory(file, MAX_PATH - 220);
        if (!n || n >= MAX_PATH - 220) return fail("GetSystemDirectory");
        sprintf(file + n, "\\drivers\\%s.sys", name);
        if (GetFileAttributes(file) == 0xFFFFFFFF) { printf("no driver or library %s is installed\n", name); return 1; }
        if ((result = RegCreateKey(HKEY_LOCAL_MACHINE, key, &h)) != ERROR_SUCCESS) {
            printf("level: the entry of %s could not be made, error %ld\n", name, result);
            return 1;
        }
        printf("%s: an entry made for the library %s\n", name, file);
    }
    if (level) result = RegSetValueEx(h, "WdmLevel", 0, REG_DWORD, (BYTE *)&level, 4);
    else {
        result = RegDeleteValue(h, "WdmLevel");
        if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
    }
    RegCloseKey(h);
    if (result != ERROR_SUCCESS) {
        printf("level: WdmLevel of %s could not be changed, error %ld; nothing was changed.\n", name, result);
        return 1;
    }
    if (level) printf("%s will be told WDM %s from its next start.\n", name, value);
    else printf("%s will be told what the host reports from its next start.\n", name);
    return 0;
}

#endif

/* HOSTCTL maxlevel [wdm|ndis LEVEL|auto] reads or writes the host's
 * WdmMaxLevel and NdisMaxLevel settings (design record 0006, section 13).
 * The ceilings take effect at the next start. WDM 1.20 requires the host
 * opt-in. The NDIS 6 settings select the advertised level. */
static const char *maxName(DWORD kind, DWORD level)
{
    return HcHostCapLevel(kind, level) ? WkVerCapName(kind, level) : "not a level";
}

static int maxLevel(int argc, char **argv)
{
    static const char *const values[2] = { "WdmMaxLevel", "NdisMaxLevel" };
    static const char *const kinds[2] = { "WDM", "NDIS" };
    HKEY h;
    LONG result;
    DWORD kind, level = 0, type, bytes, data;
    HANDLE mutex = NULL;
    if (argc == 2) {
        int failed = 0;
        if ((result = RegOpenKey(HKEY_LOCAL_MACHINE, HOST_KEY, &h)) != ERROR_SUCCESS) {
            printf("maxlevel: the host's key could not be opened, error %ld\n", result);
            return 1;
        }
        for (kind = 0; kind < 2; ++kind) {
            DWORD above = kind == 0 ? configuredWdmLevel() : 0x614;
            bytes = 4;
            data = 0;
            result = RegQueryValueEx(h, values[kind], NULL, &type, (BYTE *)&data, &bytes);
            if (result == ERROR_FILE_NOT_FOUND) printf("%s: no maximum (the default)\n", kinds[kind]);
            else if (result == ERROR_MORE_DATA || (result == ERROR_SUCCESS && (type != REG_DWORD || bytes != 4)))
                printf("%s: %s is not a REG_DWORD level; it is ignored\n", kinds[kind], values[kind]);
            else if (result != ERROR_SUCCESS) { printf("%s: %s could not be read, error %ld\n", kinds[kind], values[kind], result); failed = 1; }
            else if (!strcmp(maxName(kind, data), "not a level")) printf("%s: %s is %lX, which is not a level; it is ignored\n", kinds[kind], values[kind], (unsigned long)data);
            else if (data > above) printf("%s: set to %s, above what is reported; it is ignored\n", kinds[kind], maxName(kind, data));
            else printf("%s: maximum %s\n", kinds[kind], maxName(kind, data));
        }
        RegCloseKey(h);
        if (hostText(WH_IOCTL_LEVELS, "maxlevel")) failed = 1;
        return failed;
    }
    if (argc != 4) { printf("maxlevel: HOSTCTL maxlevel [wdm|ndis LEVEL|auto]\n"); return 2; }
    kind = !stricmp(argv[2], "wdm") ? 0 : !stricmp(argv[2], "ndis") ? 1 : 2;
    if (kind == 2) { printf("maxlevel: %s is not wdm or ndis\n", argv[2]); return 2; }
    {
        unsigned long parsed;
        if (HcParseHostCap(kind, argv[3], &parsed)) level = parsed;
    }
    if (!level && stricmp(argv[3], "auto")) {
        printf("maxlevel: %s is not %s or auto\n", argv[3], kind == 0 ? "1.0, 1.05, 1.10, 1.20" : "5.0, 5.1, 6.0, 6.1, 6.20");
        return 2;
    }
    {
        DWORD os = GetVersion();
        unsigned major = os & 0xff;
        int win9x = (os & 0x80000000UL) != 0;
        if (kind == 1 && !HcMaxLevelNdisApplies(major, win9x, level)) {
            printf("maxlevel: on Windows 2000 and later only 6.0, 6.1, 6.20 or auto apply; nothing was changed.\n");
            return 2;
        }
        if (kind == 0 && !HcMaxLevelWdmApplies(major, win9x, level)) {
            printf("maxlevel: on Windows 2000 and later the WDM level is the system's own; use HOSTCTL wdm120 for adopted drivers. Nothing was changed.\n");
            return 2;
        }
    }
    if (kind == 0 && level > configuredWdmLevel()) { printf("%s is above what this host implements with the configured option; nothing was changed.\n", argv[3]); return 1; }
    if (kind == 0 && level && !wdmLegacyCanLower(GetVersion(), &mutex)) return 1;
    if ((result = RegOpenKey(HKEY_LOCAL_MACHINE, HOST_KEY, &h)) != ERROR_SUCCESS) {
        wdmLegacyUnlock(mutex);
        printf("maxlevel: the host's key is not there, error %ld; nothing was changed.\n", result);
        return 1;
    }
    if (level) result = RegSetValueEx(h, values[kind], 0, REG_DWORD, (BYTE *)&level, 4);
    else {
        result = RegDeleteValue(h, values[kind]);
        if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
    }
    RegCloseKey(h);
    wdmLegacyUnlock(mutex);
    if (result != ERROR_SUCCESS) {
        printf("maxlevel: %s could not be changed, error %ld; nothing was changed.\n", values[kind], result);
        return 1;
    }
    if (level) printf("The maximum reported %s level is %s from the next start of the system.\n", kinds[kind], argv[3]);
    else printf("The maximum reported %s level is removed from the next start of the system.\n", kinds[kind]);
    return 0;
}

#ifndef HOSTCTL_KMDF_TEST
/* A node named by its number, or by its device ID as the tree prints it, so
 * that a test script need not know the numbers a system's PCI walk gives:
 * the first line whose ID is the text. ~0 when there is none. */
static ULONG nodeArg(const char *arg)
{
    static char text[65536];
    DWORD got = 0;
    size_t length = strlen(arg);
    char *line, *end;
    HANDLE h;
    if (*arg >= '0' && *arg <= '9') return strtoul(arg, NULL, 10);
    h = openHost(GENERIC_READ);
    if (h == INVALID_HANDLE_VALUE) return ~0UL;
    if (!DeviceIoControl(h, WH_IOCTL_TREE, NULL, 0, text, sizeof(text) - 1, &got, NULL)) got = 0;
    CloseHandle(h);
    text[got] = 0;
    for (line = text; *line; line = *end ? end + 1 : end) {
        char *p;
        for (end = line; *end && *end != '\n'; ++end) ;
        for (p = line; p + length < end; ++p)
            if (p[0] == ' ' && !strnicmp(p + 1, arg, length) && (p[length + 1] == ' ' || p[length + 1] == '\r')) {
                while (*line == ' ') ++line;
                return strtoul(line, NULL, 10);
            }
    }
    printf("no node %s in the tree\n", arg);
    return ~0UL;
}

/* WKBUS.SYS's control device (src/qa/bus_test.c): a test child added or
 * taken away, so that the host sees a bus driver's relations change. */
static int busControl(const char *verb, ULONG child)
{
    static char text[256];
    static const char *watches[] = { "watch", "veto", "custom", "async", "refuse" };
    ULONG input[2];
    DWORD code = !stricmp(verb, "add") ? 0x222004 : !stricmp(verb, "del") ? 0x222008 :
                 !stricmp(verb, "fail") ? 0x222010 : 0x22200C, got = 0;
    HANDLE h;
    input[0] = child;
    for (input[1] = 0; input[1] < 5; ++input[1])
        if (!stricmp(verb, watches[input[1]])) { code = 0x222014; break; }
    h = CreateFile("\\\\.\\WKBUSCTL", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return fail("open WKBUSCTL");
    if (code == 0x22200C) {
        if (!DeviceIoControl(h, code, NULL, 0, text, sizeof(text) - 1, &got, NULL)) return hostFail(h, "busctl stat");
        text[got] = 0;
        fputs(text, stdout);
    } else if (!DeviceIoControl(h, code, input, code == 0x222014 ? sizeof(input) : sizeof(child), NULL, 0, &got, NULL))
        return hostFail(h, verb);
    else printf("busctl %s %lu: done\n", verb, child);
    CloseHandle(h);
    return 0;
}

/* Keeps a device open for a time: the host holds the final removal of a
 * surprise-removed device until its handles close (design record 0003). */
static int holdOpen(const char *path, DWORD seconds)
{
    HANDLE h = CreateFile(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return fail("open");
    printf("hold %s: open for %lu s\n", path, seconds);
    fflush(stdout);
    Sleep(seconds * 1000);
    CloseHandle(h);
    printf("hold %s: closed\n", path);
    return 0;
}

static void printLog(void)
{
    HANDLE h = openHost(GENERIC_READ);
    static char log[16384];
    DWORD got = 0, status[2];
    if (h == INVALID_HANDLE_VALUE) { printf("host not running (error %lu)\n", GetLastError()); return; }
    if (DeviceIoControl(h, WH_IOCTL_STATUS, NULL, 0, status, sizeof(status), &got, NULL))
        printf("host: NT %lx.%02lx, %lu hosted device(s)\n", status[0] >> 8, status[0] & 0xff, status[1]);
    if (DeviceIoControl(h, WH_IOCTL_LOG, NULL, 0, log, sizeof(log) - 1, &got, NULL)) {
        log[got] = 0;
        fputs(log, stdout);
    }
    CloseHandle(h);
}

typedef struct {
    HANDLE File;
    char Temp[MAX_PATH];
    char Destination[MAX_PATH];
} EVENT_SAVE;

static int writeEventFile(void *context, const char *line, unsigned bytes)
{
    EVENT_SAVE *save = context;
    DWORD done;
    return WriteFile(save->File, line, bytes, &done, NULL) && done == bytes;
}

static int closeEventFile(void *context)
{
    EVENT_SAVE *save = context;
    return CloseHandle(save->File) != 0;
}

static int replaceEventFile(void *context)
{
    EVENT_SAVE *save = context;
    return MoveFileExA(save->Temp, save->Destination, MOVEFILE_REPLACE_EXISTING) != 0;
}

static void discardEventFile(void *context)
{
    EVENT_SAVE *save = context;
    DeleteFileA(save->Temp);
}

static int saveEvents(const HC_EVENT_SNAPSHOT *snapshot, const char *path)
{
    static const HC_EVENT_SAVE ops = {writeEventFile, closeEventFile, replaceEventFile, discardEventFile};
    EVENT_SAVE save;
    char *leaf;
    DWORD length = GetFullPathNameA(path, sizeof(save.Destination), save.Destination, &leaf);
    DWORD stamp = GetTickCount();
    unsigned prefix, attempt;

    if (!length || length >= sizeof(save.Destination) || !leaf) return 1;
    prefix = (unsigned)(leaf - save.Destination);
    if (prefix + sizeof("WE0000000000.tmp") > sizeof(save.Temp)) return 1;
    memcpy(save.Temp, save.Destination, prefix);
    for (attempt = 0; attempt < 256; ++attempt) {
        DWORD error;
        sprintf(save.Temp + prefix, "WE%08lx%02x.tmp", stamp, attempt);
        if (!stricmp(save.Temp, save.Destination)) continue;
        save.File = CreateFileA(save.Temp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (save.File != INVALID_HANDLE_VALUE) return !HcSaveEvents(snapshot, &ops, &save);
        error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) break;
    }
    return 1;
}

static int printEventLine(void *context, const char *line, unsigned bytes)
{
    FILE *out = context;
    if (bytes < 2) return 0;
    /* The text stream itself expands LF to CRLF. */
    return fwrite(line, 1, bytes - 2, out) == bytes - 2 && fwrite("\n", 1, 1, out) == 1;
}

static int eventCommand(int argc, char **argv)
{
    static HC_EVENT_SNAPSHOT snapshot;
    WK_EVLOG_REQUEST request = {WK_EVLOG_VERSION, WK_EVLOG_READ, 0};
    const char *path = NULL;
    HANDLE host;
    DWORD got;

    if (!stricmp(argv[2], "level")) {
        if (argc != 4 || argv[3][0] < '1' || argv[3][0] > '4' || argv[3][1]) return 1;
        request.Operation = WK_EVLOG_SET_LEVEL;
        request.Level = argv[3][0] - '0';
    } else if (argc == 5 && !stricmp(argv[3], "save")) {
        path = argv[4];
    } else if (argc != 3) {
        return 1;
    }

    host = openHost(request.Operation == WK_EVLOG_READ ? GENERIC_READ : GENERIC_READ | GENERIC_WRITE);
    if (host == INVALID_HANDLE_VALUE) return fail("open WDMHOST");
    if (request.Operation == WK_EVLOG_SET_LEVEL) {
        if (!DeviceIoControl(host, WH_IOCTL_EVENTS_LEVEL, &request, sizeof(request), NULL, 0, &got, NULL))
            return hostFail(host, "log level");
        CloseHandle(host);
        return 0;
    }
    if (!DeviceIoControl(host, WH_IOCTL_EVENTS, &request, sizeof(request), &snapshot, sizeof(snapshot), &got, NULL))
        return hostFail(host, "log events");
    CloseHandle(host);
    if (!HcEventValidHeader(&snapshot, got)) {
        fprintf(stderr, "Invalid common event snapshot.\n");
        return 1;
    }
    if (path) {
        if (!saveEvents(&snapshot, path)) return 0;
        fprintf(stderr, "Could not save common events.\n");
        return 1;
    }
    return !HcWriteEvents(&snapshot, printEventLine, stdout);
}

static int setBoot(int early)
{
    SC_HANDLE scm, svc;
    if (!HcHostDriversApply(GetVersion())) {
        printf("boot: the WDM driver host runs on NT 3.1 to 4.0 only; nothing was changed.\n");
        return 2;
    }
    scm = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    if (!scm) return fail("OpenSCManager");
    svc = OpenService(scm, HC_HOST_SERVICE, SERVICE_ALL_ACCESS);
    if (!svc) return fail("OpenService");
    if (!ChangeServiceConfig(svc, SERVICE_NO_CHANGE, early ? SERVICE_SYSTEM_START : SERVICE_AUTO_START, SERVICE_NO_CHANGE,
                             NULL, NULL, NULL, NULL, NULL, NULL, NULL))
        return fail("ChangeServiceConfig");
    printf("WDMHOST starts %s\n", early ? "with the kernel (system start)" : "automatically (Service Control Manager)");
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return 0;
}

static int startHost(void)
{
    SC_HANDLE scm, svc;
    if (!HcHostDriversApply(GetVersion())) {
        printf("start: the WDM driver host runs on NT 3.1 to 4.0 only; nothing was changed.\n");
        return 2;
    }
    scm = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    if (!scm) return fail("OpenSCManager");
    svc = OpenService(scm, HC_HOST_SERVICE, SERVICE_ALL_ACCESS);
    if (!svc) return fail("OpenService");
    if (!StartService(svc, 0, NULL) && GetLastError() != ERROR_SERVICE_ALREADY_RUNNING) {
        printf("StartService failed, error %lu\n", GetLastError());
        CloseServiceHandle(svc);
        return 1;
    }
    printf("WDMHOST running\n");
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    printLog();
    return 0;
}

/* Finds the user-mode path of the interface registered with a reference string. */
static int findInterface(const char *reference, char *path, int show)
{
    HKEY list, entry;
    char name[32], value[260], ref[64];
    DWORD i, bytes, type, enabled;
    int found = 0;
    if (RegOpenKey(HKEY_LOCAL_MACHINE, HOST_KEY "\\Interfaces", &list)) return 0;
    for (i = 0; !RegEnumKey(list, i, name, sizeof(name)); ++i) {
        if (RegOpenKey(list, name, &entry)) continue;
        ref[0] = 0;
        bytes = sizeof(ref);
        RegQueryValueEx(entry, "Reference", NULL, &type, (BYTE *)ref, &bytes);
        bytes = sizeof(value);
        RegQueryValueEx(entry, "Path", NULL, &type, (BYTE *)value, &bytes);
        bytes = 4;
        enabled = 0;
        RegQueryValueEx(entry, "Enabled", NULL, &type, (BYTE *)&enabled, &bytes);
        if (show) {
            char category[64], target[260];
            bytes = sizeof(category); category[0] = 0;
            RegQueryValueEx(entry, "Category", NULL, &type, (BYTE *)category, &bytes);
            bytes = sizeof(target); target[0] = 0;
            RegQueryValueEx(entry, "Target", NULL, &type, (BYTE *)target, &bytes);
            printf("%s %s %s -> %s%s\n", value, category, ref, target, enabled ? "" : " (disabled)");
        }
        if (!found && reference && enabled && !stricmp(ref, reference)) { strcpy(path, value); found = 1; }
        RegCloseKey(entry);
    }
    RegCloseKey(list);
    return found;
}

static BOOL property(HANDLE h, const GUID *set, ULONG id, ULONG flags, void *in, ULONG inBytes, void *out, ULONG outBytes, ULONG *got)
{
    KSPROPERTY *p = in;
    DWORD n = 0;
    BOOL ok;
    p->Set = *set;
    p->Id = id;
    p->Flags = flags;
    ok = DeviceIoControl(h, IOCTL_KS_PROPERTY, in, inBytes, out, outBytes, &n, NULL);
    if (got) *got = n;
    return ok;
}

static BOOL pinProperty(HANDLE h, ULONG pin, ULONG id, void *out, ULONG bytes, ULONG *got)
{
    KSP_PIN p;
    memset(&p, 0, sizeof(p));
    p.PinId = pin;
    return property(h, &KSPROPSETID_Pin, id, 1, &p, sizeof(p), out, bytes, got);
}

/* Unmutes and raises every volume and mute node of the topology filter. */
static void openMixer(void)
{
    char path[260];
    HANDLE h;
    static BYTE buffer[4096];
    KSMULTIPLE_ITEM *nodes = (KSMULTIPLE_ITEM *)buffer;
    ULONG got, i;
    KSPROPERTY p;
    if (!findInterface("Topology", path, 0)) { printf("no topology filter\n"); return; }
    h = CreateFile(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { printf("open %s failed, error %lu\n", path, GetLastError()); return; }
    memset(&p, 0, sizeof(p));
    if (!property(h, &KSPROPSETID_Topology, 1, 1, &p, sizeof(p), buffer, sizeof(buffer), &got)) {
        printf("topology nodes query failed, error %lu\n", GetLastError());
        CloseHandle(h);
        return;
    }
    for (i = 0; i < nodes->Count; ++i) {
        const GUID *type = (const GUID *)(nodes + 1) + i;
        KSNODEPROPERTY_AUDIO_CHANNEL c;
        LONG channel, level;
        int changed = 0;
        for (channel = 0; channel < 2; ++channel) {
            memset(&c, 0, sizeof(c));
            c.NodeProperty.NodeId = i;
            c.Channel = channel;
            if (!memcmp(type, &KSNODETYPE_VOLUME, sizeof(GUID))) {
                level = -6 * 65536;                          /* -6 dB */
                changed += property(h, &KSPROPSETID_Audio, 4, 2 | 0x10000000, &c, sizeof(c), &level, 4, &got) ? 1 : 0;
            } else if (!memcmp(type, &KSNODETYPE_MUTE, sizeof(GUID))) {
                BOOL off = FALSE;
                changed += property(h, &KSPROPSETID_Audio, 13, 2 | 0x10000000, &c, sizeof(c), &off, 4, &got) ? 1 : 0;
            }
        }
        if (changed) printf("node %lu: %s set on %d channel(s)\n", i, !memcmp(type, &KSNODETYPE_VOLUME, sizeof(GUID)) ? "volume" : "mute", changed);
    }
    CloseHandle(h);
}

#define RATE rate
#define CHUNK 4800                      /* 25 ms of 16-bit stereo */
#define DEPTH 12

static int play(int seconds, const char *reference, ULONG wanted)
{
    char path[260];
    HANDLE filter, pin = NULL;
    ULONG pins = 0, got, i, chosen = (ULONG)-1, rate = wanted;
    static BYTE ranges[2048];
    NTCREATEFILE create = (NTCREATEFILE)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtCreateFile");
    struct { KSPIN_CONNECT c; KSDATAFORMAT_WAVE f; } connect;
    BYTE name[sizeof(pinName) + sizeof(connect) + 2];
    USTRING u;
    OBJATTR oa;
    IOSB io;
    LONG status;
    ULONG state;
    KSPROPERTY p;
    static short audio[DEPTH][CHUNK / 2];
    KSSTREAM_HEADER headers[DEPTH];
    OVERLAPPED ov[DEPTH];
    ULONG total = 0, written = 0, completed = 0, frame = 0, start;
    KSAUDIO_POSITION position;
    if (!findInterface(reference, path, 0)) { printf("no enabled interface with reference %s\n", reference); return 1; }
    openMixer();
    filter = CreateFile(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (filter == INVALID_HANDLE_VALUE) return fail("open filter");
    if (!pinProperty(filter, 0, 1, &pins, 4, &got)) return fail("KSPROPERTY_PIN_CTYPES");
    printf("filter %s: %lu pin factories\n", path, pins);
    for (i = 0; i < pins; ++i) {
        ULONG flow = 0, comm = 0;
        KSMULTIPLE_ITEM *list = (KSMULTIPLE_ITEM *)ranges;
        pinProperty(filter, i, 2, &flow, 4, &got);
        pinProperty(filter, i, 7, &comm, 4, &got);
        if (!pinProperty(filter, i, 3, ranges, sizeof(ranges), &got)) list->Count = 0;
        printf("  pin %lu: data flow %lu, communication %lu, %lu data range(s)\n", i, flow, comm, list->Count);
        if (chosen == (ULONG)-1 && flow == 1 && (comm == 1 || comm == 3) && list->Count) {
            KSDATARANGE_AUDIO *r = (KSDATARANGE_AUDIO *)(list + 1);
            if (!memcmp(&r->DataRange.MajorFormat, &KSDATAFORMAT_TYPE_AUDIO, sizeof(GUID))) {
                printf("    audio: up to %lu channel(s), %lu-%lu bit, %lu-%lu Hz\n", r->MaximumChannels,
                       r->MinimumBitsPerSample, r->MaximumBitsPerSample, r->MinimumSampleFrequency, r->MaximumSampleFrequency);
                chosen = i;
                if (rate > r->MaximumSampleFrequency) rate = r->MaximumSampleFrequency;
                if (rate < r->MinimumSampleFrequency) rate = r->MinimumSampleFrequency;
            }
        }
    }
    if (chosen == (ULONG)-1) { printf("no PCM render sink pin\n"); return 1; }
    total = (ULONG)seconds * rate;
    memset(&connect, 0, sizeof(connect));
    connect.c.Interface.Set = KSINTERFACESETID_Standard;
    connect.c.Medium.Set = KSMEDIUMSETID_Standard;
    connect.c.PinId = chosen;
    connect.c.Priority.PriorityClass = 0x40000000;
    connect.c.Priority.PrioritySubClass = 1;
    connect.f.DataFormat.FormatSize = sizeof(connect.f);
    connect.f.DataFormat.SampleSize = 4;
    connect.f.DataFormat.MajorFormat = KSDATAFORMAT_TYPE_AUDIO;
    connect.f.DataFormat.SubFormat = KSDATAFORMAT_SUBTYPE_PCM;
    connect.f.DataFormat.Specifier = KSDATAFORMAT_SPECIFIER_WAVEFORMATEX;
    connect.f.WaveFormatEx.wFormatTag = 1;
    connect.f.WaveFormatEx.nChannels = 2;
    connect.f.WaveFormatEx.nSamplesPerSec = RATE;
    connect.f.WaveFormatEx.nAvgBytesPerSec = RATE * 4;
    connect.f.WaveFormatEx.nBlockAlign = 4;
    connect.f.WaveFormatEx.wBitsPerSample = 16;
    memcpy(name, pinName, sizeof(pinName) - 2);
    memcpy(name + sizeof(pinName) - 2, &connect, sizeof(connect));
    u.Length = u.MaximumLength = (USHORT)((sizeof(pinName) - 2 + sizeof(connect) + 1) & ~1u);
    u.Buffer = (PWSTR)name;
    memset(&oa, 0, sizeof(oa));
    oa.Length = sizeof(oa);
    oa.RootDirectory = filter;
    oa.ObjectName = &u;
    oa.Attributes = 0x40;
    status = create(&pin, GENERIC_WRITE | GENERIC_READ, &oa, &io, NULL, 0, 0, 1 /* FILE_OPEN */, 0, NULL, 0);
    printf("pin %lu create at %lu Hz: status %08lx\n", chosen, rate, status);
    if (status < 0) return 1;
    for (state = 1; state <= 3; ++state) {
        memset(&p, 0, sizeof(p));
        if (!property(pin, &KSPROPSETID_Connection, 0, 2, &p, sizeof(p), &state, 4, &got))
            printf("set state %lu failed, error %lu\n", state, GetLastError());
    }
    start = GetTickCount();
    memset(headers, 0, sizeof(headers));
    for (i = 0; i < DEPTH; ++i) { memset(&ov[i], 0, sizeof(ov[i])); ov[i].hEvent = CreateEvent(NULL, TRUE, TRUE, NULL); }
    while (completed < total) {
        for (i = 0; i < DEPTH; ++i) {
            DWORD n;
            if (WaitForSingleObject(ov[i].hEvent, 0) != WAIT_OBJECT_0) continue;
            if (headers[i].Size) {
                if (!GetOverlappedResult(pin, &ov[i], &n, FALSE)) { printf("stream write failed, error %lu\n", GetLastError()); total = 0; break; }
                completed += headers[i].DataUsed / 4;
                headers[i].Size = 0;
            }
            if (written < total) {
                ULONG f, frames = CHUNK / 4;
                if (frames > total - written) frames = total - written;
                for (f = 0; f < frames; ++f, ++frame) {
                    audio[i][2 * f] = (short)(8000.0 * sin(2 * 3.14159265358979 * 997.0 * frame / RATE));
                    audio[i][2 * f + 1] = (short)(8000.0 * sin(2 * 3.14159265358979 * 1511.0 * frame / RATE));
                }
                memset(&headers[i], 0, sizeof(headers[i]));
                headers[i].Size = 48;
                headers[i].PresentationTime.Numerator = headers[i].PresentationTime.Denominator = 1;
                headers[i].FrameExtent = CHUNK;
                headers[i].DataUsed = frames * 4;
                headers[i].Data = audio[i];
                ResetEvent(ov[i].hEvent);
                written += frames;
                if (!DeviceIoControl(pin, IOCTL_KS_WRITE_STREAM, NULL, 0, &headers[i], 48, &n, &ov[i]) &&
                    GetLastError() != ERROR_IO_PENDING) { printf("stream write error %lu\n", GetLastError()); total = 0; break; }
            }
        }
        if (GetTickCount() - start > (DWORD)seconds * 1000 + 15000) { printf("timeout\n"); break; }
        Sleep(5);
    }
    memset(&p, 0, sizeof(p));
    if (property(pin, &KSPROPSETID_Audio, 5, 1, &p, sizeof(p), &position, sizeof(position), &got))
        printf("position: play %lu, write %lu bytes\n", (ULONG)position.PlayOffset, (ULONG)position.WriteOffset);
    printf("played %lu of %lu frames in %lu ms\n", completed, (ULONG)seconds * RATE, GetTickCount() - start);
    for (state = 3; state-- > 0;) {
        memset(&p, 0, sizeof(p));
        property(pin, &KSPROPSETID_Connection, 0, 2, &p, sizeof(p), &state, 4, &got);
    }
    CloseHandle(pin);
    CloseHandle(filter);
    return completed == (ULONG)seconds * RATE ? 0 : 1;
}

/* Opens the first PCM pin of the given data flow (1 = render sink, 2 =
 * capture) on the filter with the reference string, at the nearest rate. */
static HANDLE openStream(const char *reference, ULONG flow, ULONG *rate, HANDLE *filterOut, ULONG *pinOut)
{
    char path[260];
    HANDLE filter, pin = NULL;
    ULONG pins = 0, got, i, chosen = (ULONG)-1;
    static BYTE ranges[2048];
    NTCREATEFILE create = (NTCREATEFILE)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtCreateFile");
    struct { KSPIN_CONNECT c; KSDATAFORMAT_WAVE f; } connect;
    BYTE name[sizeof(pinName) + sizeof(connect) + 2];
    USTRING u;
    OBJATTR oa;
    IOSB io;
    LONG status;
    if (!findInterface(reference, path, 0)) { printf("no enabled interface with reference %s\n", reference); return NULL; }
    filter = CreateFile(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (filter == INVALID_HANDLE_VALUE) { fail("open filter"); return NULL; }
    pinProperty(filter, 0, 1, &pins, 4, &got);
    for (i = 0; i < pins && chosen == (ULONG)-1; ++i) {
        ULONG f = 0, comm = 0;
        KSMULTIPLE_ITEM *list = (KSMULTIPLE_ITEM *)ranges;
        pinProperty(filter, i, 2, &f, 4, &got);
        pinProperty(filter, i, 7, &comm, 4, &got);
        if (!pinProperty(filter, i, 3, ranges, sizeof(ranges), &got)) list->Count = 0;
        if (f == flow && (comm == 1 || comm == 3) && list->Count) {
            KSDATARANGE_AUDIO *r = (KSDATARANGE_AUDIO *)(list + 1);
            if (memcmp(&r->DataRange.MajorFormat, &KSDATAFORMAT_TYPE_AUDIO, sizeof(GUID))) continue;
            printf("pin %lu: %s, up to %lu channel(s), %lu-%lu bit, %lu-%lu Hz\n", i, flow == 1 ? "render" : "capture",
                   r->MaximumChannels, r->MinimumBitsPerSample, r->MaximumBitsPerSample, r->MinimumSampleFrequency, r->MaximumSampleFrequency);
            chosen = i;
            if (*rate > r->MaximumSampleFrequency) *rate = r->MaximumSampleFrequency;
            if (*rate < r->MinimumSampleFrequency) *rate = r->MinimumSampleFrequency;
        }
    }
    if (chosen == (ULONG)-1) { printf("no PCM %s pin\n", flow == 1 ? "render" : "capture"); CloseHandle(filter); return NULL; }
    memset(&connect, 0, sizeof(connect));
    connect.c.Interface.Set = KSINTERFACESETID_Standard;
    connect.c.Medium.Set = KSMEDIUMSETID_Standard;
    connect.c.PinId = chosen;
    connect.c.Priority.PriorityClass = 0x40000000;
    connect.c.Priority.PrioritySubClass = 1;
    connect.f.DataFormat.FormatSize = sizeof(connect.f);
    connect.f.DataFormat.SampleSize = 4;
    connect.f.DataFormat.MajorFormat = KSDATAFORMAT_TYPE_AUDIO;
    connect.f.DataFormat.SubFormat = KSDATAFORMAT_SUBTYPE_PCM;
    connect.f.DataFormat.Specifier = KSDATAFORMAT_SPECIFIER_WAVEFORMATEX;
    connect.f.WaveFormatEx.wFormatTag = 1;
    connect.f.WaveFormatEx.nChannels = 2;
    connect.f.WaveFormatEx.nSamplesPerSec = *rate;
    connect.f.WaveFormatEx.nAvgBytesPerSec = *rate * 4;
    connect.f.WaveFormatEx.nBlockAlign = 4;
    connect.f.WaveFormatEx.wBitsPerSample = 16;
    memcpy(name, pinName, sizeof(pinName) - 2);
    memcpy(name + sizeof(pinName) - 2, &connect, sizeof(connect));
    u.Length = u.MaximumLength = (USHORT)((sizeof(pinName) - 2 + sizeof(connect) + 1) & ~1u);
    u.Buffer = (PWSTR)name;
    memset(&oa, 0, sizeof(oa));
    oa.Length = sizeof(oa);
    oa.RootDirectory = filter;
    oa.ObjectName = &u;
    oa.Attributes = 0x40;
    status = create(&pin, GENERIC_WRITE | GENERIC_READ, &oa, &io, NULL, 0, 0, 1, 0, NULL, 0);
    printf("pin %lu create at %lu Hz: status %08lx\n", chosen, *rate, status);
    if (status < 0) { CloseHandle(filter); return NULL; }
    *filterOut = filter;
    if (pinOut) *pinOut = chosen;
    return pin;
}

static void setPinState(HANDLE pin, ULONG target)
{
    KSPROPERTY p;
    ULONG got;
    memset(&p, 0, sizeof(p));
    if (!property(pin, &KSPROPSETID_Connection, 0, 2, &p, sizeof(p), &target, 4, &got))
        printf("set state %lu failed, error %lu\n", target, GetLastError());
}

static void putLong(FILE *f, ULONG v) { fwrite(&v, 4, 1, f); }

static int record(int seconds, const char *reference, ULONG rate, const char *file)
{
    HANDLE filter, pin;
    static short audio[DEPTH][CHUNK / 2];
    KSSTREAM_HEADER headers[DEPTH];
    OVERLAPPED ov[DEPTH];
    ULONG total, captured = 0, submitted = 0, i, start, packets = 0, state;
    int peak = 0;
    FILE *out = NULL;
    pin = openStream(reference, 2, &rate, &filter, NULL);
    if (!pin) return 1;
    total = (ULONG)seconds * rate * 4;
    if (file && (out = fopen(file, "wb")) != NULL) {
        fwrite("RIFF", 4, 1, out); putLong(out, 36 + total); fwrite("WAVEfmt ", 8, 1, out);
        putLong(out, 16); putLong(out, 0x00020001); putLong(out, rate); putLong(out, rate * 4); putLong(out, 0x00100004);
        fwrite("data", 4, 1, out); putLong(out, total);
    }
    for (state = 1; state <= 3; ++state) setPinState(pin, state);
    start = GetTickCount();
    memset(headers, 0, sizeof(headers));
    for (i = 0; i < DEPTH; ++i) { memset(&ov[i], 0, sizeof(ov[i])); ov[i].hEvent = CreateEvent(NULL, TRUE, TRUE, NULL); }
    while (captured < total) {
        for (i = 0; i < DEPTH; ++i) {
            DWORD n;
            if (WaitForSingleObject(ov[i].hEvent, 0) != WAIT_OBJECT_0) continue;
            if (headers[i].Size) {
                ULONG k, used;
                if (!GetOverlappedResult(pin, &ov[i], &n, FALSE)) { printf("stream read failed, error %lu\n", GetLastError()); total = 0; break; }
                used = headers[i].DataUsed;
                if (used > total - captured) used = total - captured;
                for (k = 0; k < used / 2; ++k) if (abs(audio[i][k]) > peak) peak = abs(audio[i][k]);
                if (out) fwrite(audio[i], 1, used, out);
                captured += used;
                ++packets;
                headers[i].Size = 0;
            }
            if (submitted < total) {
                memset(&headers[i], 0, sizeof(headers[i]));
                headers[i].Size = 48;
                headers[i].PresentationTime.Numerator = headers[i].PresentationTime.Denominator = 1;
                headers[i].FrameExtent = CHUNK;
                headers[i].Data = audio[i];
                ResetEvent(ov[i].hEvent);
                submitted += CHUNK;
                if (!DeviceIoControl(pin, IOCTL_KS_READ_STREAM, NULL, 0, &headers[i], 48, &n, &ov[i]) &&
                    GetLastError() != ERROR_IO_PENDING) { printf("stream read error %lu\n", GetLastError()); total = 0; break; }
            }
        }
        if (GetTickCount() - start > (DWORD)seconds * 1000 + 15000) { printf("timeout\n"); break; }
        Sleep(5);
    }
    printf("captured %lu bytes (%lu frames) in %lu packets, %lu ms, peak %d\n", captured, captured / 4, packets,
           GetTickCount() - start, peak);
    for (state = 3; state-- > 0;) setPinState(pin, state);
    if (out) fclose(out);
    CloseHandle(pin);
    CloseHandle(filter);
    return captured == (ULONG)seconds * rate * 4 ? 0 : 1;
}

typedef struct { ULONG NotificationType; HANDLE Handle; ULONG Reserved; LONG Adjustment; } EVENTDATA;
typedef struct { EVENTDATA Data; ULONGLONG Value; ULONGLONG Value2; } EVENTDATA_EX;

static BOOL enableEvent(HANDLE h, const GUID *set, ULONG id, EVENTDATA_EX *data, ULONG bytes)
{
    KSPROPERTY e;
    DWORD n;
    e.Set = *set;
    e.Id = id;
    e.Flags = 1;
    if (!DeviceIoControl(h, IOCTL_KS_ENABLE_EVENT, &e, sizeof(e), data, bytes, &n, NULL)) {
        printf("enable event %lu failed, error %lu\n", id, GetLastError());
        return FALSE;
    }
    return TRUE;
}

static short cancelAudio[4][CHUNK / 2];
static KSSTREAM_HEADER cancelHeaders[4];
static OVERLAPPED cancelOv[4];

static DWORD WINAPI cancelThread(LPVOID context)
{
    HANDLE pin = context;
    short (*audio)[CHUNK / 2] = cancelAudio;
    KSSTREAM_HEADER *headers = cancelHeaders;
    OVERLAPPED *ov = cancelOv;
    ULONG i;
    DWORD n;
    for (i = 0; i < 4; ++i) {
        memset(&headers[i], 0, sizeof(headers[i]));
        headers[i].Size = 48;
        headers[i].PresentationTime.Numerator = headers[i].PresentationTime.Denominator = 1;
        headers[i].FrameExtent = headers[i].DataUsed = CHUNK;
        headers[i].Data = audio[i];
        ov[i].hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        if (!DeviceIoControl(pin, IOCTL_KS_WRITE_STREAM, NULL, 0, &headers[i], 48, &n, &ov[i]) && GetLastError() != ERROR_IO_PENDING)
            printf("cancel test write error %lu\n", GetLastError());
    }
    return 0;                          /* thread exit cancels the pending requests */
}

static int kstest(const char *reference, ULONG rate)
{
    HANDLE filter, pin, clock = NULL, eos, mark, ticks, looped, thread;
    NTCREATEFILE create = (NTCREATEFILE)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtCreateFile");
    BYTE name[sizeof(clockName) + 8];
    ULONG flags = 0, got, i, frame = 0, total, written = 0, completed = 0, start, tickCount = 0, failures = 0;
    USTRING u;
    OBJATTR oa;
    IOSB io;
    LONG status;
    EVENTDATA_EX eosData, markData, tickData, loopData;
    static short audio[DEPTH][CHUNK / 2];
    KSSTREAM_HEADER headers[DEPTH];
    OVERLAPPED ov[DEPTH];
    KSPROPERTY p;
    LONGLONG t;
    struct { LONGLONG Time, System; } correlated;
    DWORD tid;
    pin = openStream(reference, 1, &rate, &filter, NULL);
    if (!pin) return 1;
    memcpy(name, clockName, sizeof(clockName) - 2);
    memcpy(name + sizeof(clockName) - 2, &flags, 4);
    u.Length = u.MaximumLength = (USHORT)(sizeof(clockName) - 2 + 4);
    u.Buffer = (PWSTR)name;
    memset(&oa, 0, sizeof(oa));
    oa.Length = sizeof(oa);
    oa.RootDirectory = pin;
    oa.ObjectName = &u;
    oa.Attributes = 0x40;
    status = create(&clock, GENERIC_READ, &oa, &io, NULL, 0, 0, 1, 0, NULL, 0);
    printf("clock create: status %08lx\n", status);
    if (status < 0) { ++failures; clock = NULL; }
    eos = CreateEvent(NULL, TRUE, FALSE, NULL);
    mark = CreateEvent(NULL, TRUE, FALSE, NULL);
    looped = CreateEvent(NULL, TRUE, FALSE, NULL);
    ticks = CreateSemaphore(NULL, 0, 1000, NULL);
    memset(&eosData, 0, sizeof(eosData)); eosData.Data.NotificationType = 1; eosData.Data.Handle = eos;
    memset(&loopData, 0, sizeof(loopData)); loopData.Data.NotificationType = 1; loopData.Data.Handle = looped;
    loopData.Value = rate * 4;                                 /* one second of data */
    failures += !enableEvent(pin, &KSEVENTSETID_Connection, 4, &eosData, sizeof(EVENTDATA));
    failures += !enableEvent(pin, &KSEVENTSETID_LoopedStreaming, 0, &loopData, sizeof(EVENTDATA) + 8);
    if (clock) {
        memset(&markData, 0, sizeof(markData)); markData.Data.NotificationType = 1; markData.Data.Handle = mark;
        markData.Value = 5000000;                              /* 500 ms */
        memset(&tickData, 0, sizeof(tickData)); tickData.Data.NotificationType = 2; tickData.Data.Handle = ticks;
        tickData.Data.Adjustment = 1;
        tickData.Value = 0; tickData.Value2 = 2500000;         /* every 250 ms */
        failures += !enableEvent(clock, &KSEVENTSETID_Clock, 1, &markData, sizeof(EVENTDATA) + 8);
        failures += !enableEvent(clock, &KSEVENTSETID_Clock, 0, &tickData, sizeof(EVENTDATA) + 16);
    }
    for (i = 1; i <= 3; ++i) setPinState(pin, i);
    total = 2 * rate;
    start = GetTickCount();
    memset(headers, 0, sizeof(headers));
    for (i = 0; i < DEPTH; ++i) { memset(&ov[i], 0, sizeof(ov[i])); ov[i].hEvent = CreateEvent(NULL, TRUE, TRUE, NULL); }
    while (completed < total) {
        for (i = 0; i < DEPTH; ++i) {
            DWORD n;
            if (WaitForSingleObject(ov[i].hEvent, 0) != WAIT_OBJECT_0) continue;
            if (headers[i].Size) {
                if (!GetOverlappedResult(pin, &ov[i], &n, FALSE)) { printf("stream write failed, error %lu\n", GetLastError()); total = 0; break; }
                completed += headers[i].DataUsed / 4;
                headers[i].Size = 0;
            }
            if (written < total) {
                ULONG f, frames = CHUNK / 4;
                if (frames > total - written) frames = total - written;
                for (f = 0; f < frames; ++f, ++frame) {
                    audio[i][2 * f] = (short)(8000.0 * sin(2 * 3.14159265358979 * 997.0 * frame / rate));
                    audio[i][2 * f + 1] = (short)(8000.0 * sin(2 * 3.14159265358979 * 1511.0 * frame / rate));
                }
                memset(&headers[i], 0, sizeof(headers[i]));
                headers[i].Size = 48;
                headers[i].PresentationTime.Numerator = headers[i].PresentationTime.Denominator = 1;
                headers[i].FrameExtent = CHUNK;
                headers[i].DataUsed = frames * 4;
                headers[i].Data = audio[i];
                written += frames;
                if (written == total) headers[i].OptionsFlags = 0x200;   /* KSSTREAM_HEADER_OPTIONSF_ENDOFSTREAM */
                ResetEvent(ov[i].hEvent);
                if (!DeviceIoControl(pin, IOCTL_KS_WRITE_STREAM, NULL, 0, &headers[i], 48, &n, &ov[i]) &&
                    GetLastError() != ERROR_IO_PENDING) { printf("stream write error %lu\n", GetLastError()); total = 0; break; }
            }
        }
        if (clock && GetTickCount() - start >= 500 * (tickCount + 1) && tickCount < 4) {
            memset(&p, 0, sizeof(p));
            if (property(clock, &KSPROPSETID_Clock, 0, 1, &p, sizeof(p), &t, 8, &got))
                printf("clock time %lu ms at %lu ms\n", (ULONG)(t / 10000), GetTickCount() - start);
            else { printf("clock time failed, error %lu\n", GetLastError()); ++failures; }
            ++tickCount;
        }
        if (GetTickCount() - start > 20000) { printf("timeout\n"); break; }
        Sleep(5);
    }
    printf("played %lu of %lu frames in %lu ms\n", completed, 2 * rate, GetTickCount() - start);
    i = WaitForSingleObject(eos, 2000);
    printf("end-of-stream event: %s\n", i == WAIT_OBJECT_0 ? "signaled" : "not signaled");
    failures += i != WAIT_OBJECT_0;
    i = WaitForSingleObject(looped, 0);
    printf("looped-streaming position event (1 s): %s\n", i == WAIT_OBJECT_0 ? "signaled" : "not signaled");
    failures += i != WAIT_OBJECT_0;
    if (clock) {
        ULONG count = 0;
        i = WaitForSingleObject(mark, 0);
        printf("clock position mark (500 ms): %s\n", i == WAIT_OBJECT_0 ? "signaled" : "not signaled");
        failures += i != WAIT_OBJECT_0;
        while (WaitForSingleObject(ticks, 0) == WAIT_OBJECT_0) ++count;
        printf("clock interval mark (250 ms): %lu signal(s)\n", count);
        failures += count < 6;
        memset(&p, 0, sizeof(p));
        if (property(clock, &KSPROPSETID_Clock, 2, 1, &p, sizeof(p), &correlated, sizeof(correlated), &got))
            printf("correlated time %lu ms, system %lu ms\n", (ULONG)(correlated.Time / 10000), (ULONG)(correlated.System / 10000));
        else ++failures;
        memset(&p, 0, sizeof(p));
        if (property(clock, &KSPROPSETID_Clock, 5, 1, &p, sizeof(p), &flags, 4, &got)) printf("clock state %lu\n", flags);
        else ++failures;
    }
    {
        /* Default allocator opened relative to the pin. */
        struct { KSALLOCATOR_FRAMING Framing; ULONG Allocated, Reserved; } st;
        KSALLOCATOR_FRAMING framing;
        BYTE an[sizeof(allocatorName) + sizeof(KSALLOCATOR_FRAMING)];
        HANDLE allocator = NULL;
        memset(&framing, 0, sizeof(framing));
        framing.Frames = 4;
        framing.FrameSize = 4096;
        framing.FileAlignment = 3;
        memcpy(an, allocatorName, sizeof(allocatorName) - 2);
        memcpy(an + sizeof(allocatorName) - 2, &framing, sizeof(framing));
        u.Length = u.MaximumLength = (USHORT)(sizeof(allocatorName) - 2 + sizeof(framing));
        u.Buffer = (PWSTR)an;
        status = create(&allocator, GENERIC_READ, &oa, &io, NULL, 0, 0, 1, 0, NULL, 0);
        printf("allocator create: status %08lx\n", status);
        memset(&p, 0, sizeof(p));
        if (status >= 0 && property(allocator, &KSPROPSETID_StreamAllocator, 1, 1, &p, sizeof(p), &st, sizeof(st), &got))
            printf("allocator status: %lu frame(s) of %lu bytes, %lu allocated\n", st.Framing.Frames, st.Framing.FrameSize, st.Allocated);
        else ++failures;
        if (status >= 0) CloseHandle(allocator);
    }
    /* Cancellation: queue requests on a paused pin from a thread that exits. */
    setPinState(pin, 2);
    thread = CreateThread(NULL, 0, cancelThread, pin, 0, &tid);
    WaitForSingleObject(thread, 5000);
    CloseHandle(thread);
    for (i = 0; i < 4; ++i) {
        DWORD n, error = 0;
        if (WaitForSingleObject(cancelOv[i].hEvent, 3000) != WAIT_OBJECT_0) { printf("queued request %lu still pending\n", i); ++failures; continue; }
        if (!GetOverlappedResult(pin, &cancelOv[i], &n, FALSE)) error = GetLastError();
        printf("queued request %lu after thread exit: error %lu\n", i, error);
        failures += error != ERROR_OPERATION_ABORTED;
    }
    for (i = 3; i-- > 0;) setPinState(pin, i);
    if (clock) CloseHandle(clock);
    CloseHandle(pin);
    CloseHandle(filter);
    printf("kstest: %lu failure(s)\n", failures);
    return failures ? 1 : 0;
}

/* MIDI through a KS MIDI pin (IPortMidi): every filter whose reference is REFERENCE (or,
 * without one, the first with a MIDI render pin) gets a render pin; three packets of
 * KSMUSICFORMAT events (note on / note off 300 ms later / all notes off) are written at
 * KSSTATE_RUN and timed; a capture pin, when there is one, gets one read that is
 * cancelled after 500 ms when nothing arrives. */
static const GUID KSDATAFORMAT_TYPE_MUSIC = {0xE725D360, 0x62CC, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSDATAFORMAT_SUBTYPE_MIDI = {0x1D262760, 0xE957, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSDATAFORMAT_SPECIFIER_NONE = {0x0F6417D6, 0xC318, 0x11D0, {0xA4, 0x3F, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96}};

static HANDLE midiPin(HANDLE filter, ULONG pinId)
{
    NTCREATEFILE create = (NTCREATEFILE)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtCreateFile");
    struct { KSPIN_CONNECT c; KSDATAFORMAT f; } connect;
    BYTE name[sizeof(pinName) + sizeof(connect) + 2];
    USTRING u;
    OBJATTR oa;
    IOSB io;
    LONG status;
    HANDLE pin = NULL;
    memset(&connect, 0, sizeof(connect));
    connect.c.Interface.Set = KSINTERFACESETID_Standard;
    connect.c.Medium.Set = KSMEDIUMSETID_Standard;
    connect.c.PinId = pinId;
    connect.c.Priority.PriorityClass = 0x40000000;
    connect.c.Priority.PrioritySubClass = 1;
    connect.f.FormatSize = sizeof(connect.f);
    connect.f.MajorFormat = KSDATAFORMAT_TYPE_MUSIC;
    connect.f.SubFormat = KSDATAFORMAT_SUBTYPE_MIDI;
    connect.f.Specifier = KSDATAFORMAT_SPECIFIER_NONE;
    memcpy(name, pinName, sizeof(pinName) - 2);
    memcpy(name + sizeof(pinName) - 2, &connect, sizeof(connect));
    u.Length = u.MaximumLength = (USHORT)((sizeof(pinName) - 2 + sizeof(connect) + 1) & ~1u);
    u.Buffer = (PWSTR)name;
    memset(&oa, 0, sizeof(oa));
    oa.Length = sizeof(oa);
    oa.RootDirectory = filter;
    oa.ObjectName = &u;
    oa.Attributes = 0x40;
    status = create(&pin, GENERIC_WRITE | GENERIC_READ, &oa, &io, NULL, 0, 0, 1, 0, NULL, 0);
    printf("MIDI pin %lu create: status %08lx\n", pinId, status);
    return status < 0 ? NULL : pin;
}

static int miditest(const char *reference)
{
    char path[260];
    HANDLE filter, pin;
    ULONG pins = 0, got, i, render = (ULONG)-1, capture = (ULONG)-1, failures = 0, start, took;
    static BYTE ranges[1024];
    static ULONG events[3][8];
    KSSTREAM_HEADER headers[3], rh;
    OVERLAPPED ov[3], rov;
    static BYTE in[256];
    if (!findInterface(reference, path, 0)) { printf("no enabled interface with reference %s\n", reference); return 1; }
    filter = CreateFile(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (filter == INVALID_HANDLE_VALUE) return fail("open filter");
    pinProperty(filter, 0, 1, &pins, 4, &got);
    printf("filter %s: %lu pin(s)\n", reference, pins);
    for (i = 0; i < pins; ++i) {
        ULONG f = 0, comm = 0;
        KSMULTIPLE_ITEM *list = (KSMULTIPLE_ITEM *)ranges;
        KSDATAFORMAT *r = (KSDATAFORMAT *)(list + 1);
        pinProperty(filter, i, 2, &f, 4, &got);
        pinProperty(filter, i, 7, &comm, 4, &got);
        if (!pinProperty(filter, i, 3, ranges, sizeof(ranges), &got)) list->Count = 0;
        printf("pin %lu: flow %lu, communication %lu, %lu range(s)%s\n", i, f, comm, list->Count,
               list->Count && !memcmp(&r->MajorFormat, &KSDATAFORMAT_TYPE_MUSIC, sizeof(GUID)) ?
               (!memcmp(&r->SubFormat, &KSDATAFORMAT_SUBTYPE_MIDI, sizeof(GUID)) ? ", MIDI" : ", music (bridge)") : "");
        if (!list->Count || memcmp(&r->MajorFormat, &KSDATAFORMAT_TYPE_MUSIC, sizeof(GUID)) ||
            memcmp(&r->SubFormat, &KSDATAFORMAT_SUBTYPE_MIDI, sizeof(GUID)) || (comm != 1 && comm != 3)) continue;
        if (f == 1 && render == (ULONG)-1) render = i;
        if (f == 2 && capture == (ULONG)-1) capture = i;
    }
    if (render == (ULONG)-1) { printf("no MIDI render pin\n"); CloseHandle(filter); return 1; }
    pin = midiPin(filter, render);
    if (!pin) { CloseHandle(filter); return 1; }
    for (i = 1; i <= 3; ++i) setPinState(pin, i);
    /* KSMUSICFORMAT: delta ms, byte count, bytes padded to 4 */
    events[0][0] = 0;   events[0][1] = 3; events[0][2] = 0x00403C90;      /* note on C4 */
    events[1][0] = 300; events[1][1] = 3; events[1][2] = 0x00003C80;      /* note off after 300 ms */
    events[2][0] = 100; events[2][1] = 3; events[2][2] = 0x00007BB0;      /* all notes off after 100 ms */
    start = GetTickCount();
    for (i = 0; i < 3; ++i) {
        DWORD n;
        memset(&headers[i], 0, sizeof(headers[i]));
        memset(&ov[i], 0, sizeof(ov[i]));
        ov[i].hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        headers[i].Size = 48;
        headers[i].PresentationTime.Numerator = headers[i].PresentationTime.Denominator = 1;
        headers[i].FrameExtent = headers[i].DataUsed = 12;
        headers[i].Data = events[i];
        if (!DeviceIoControl(pin, IOCTL_KS_WRITE_STREAM, NULL, 0, &headers[i], 48, &n, &ov[i]) &&
            GetLastError() != ERROR_IO_PENDING) { printf("MIDI write %lu error %lu\n", i, GetLastError()); ++failures; }
    }
    for (i = 0; i < 3; ++i) {
        DWORD n;
        if (WaitForSingleObject(ov[i].hEvent, 5000) != WAIT_OBJECT_0) { printf("MIDI packet %lu still pending\n", i); ++failures; continue; }
        if (!GetOverlappedResult(pin, &ov[i], &n, FALSE)) { printf("MIDI packet %lu failed, error %lu\n", i, GetLastError()); ++failures; }
        else printf("MIDI packet %lu done at %lu ms\n", i, GetTickCount() - start);
    }
    took = GetTickCount() - start;
    printf("MIDI render: 3 packets in %lu ms (events at 0, 300, 400 ms)\n", took);
    if (took < 350 || took > 1500) { printf("MIDI render timing off\n"); ++failures; }
    for (i = 3; i-- > 0;) setPinState(pin, i);
    CloseHandle(pin);
    if (capture != (ULONG)-1 && (pin = midiPin(filter, capture)) != NULL) {
        DWORD n, error = 0;
        for (i = 1; i <= 3; ++i) setPinState(pin, i);
        memset(&rh, 0, sizeof(rh));
        memset(&rov, 0, sizeof(rov));
        rov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        rh.Size = 48;
        rh.PresentationTime.Numerator = rh.PresentationTime.Denominator = 1;
        rh.FrameExtent = sizeof(in);
        rh.Data = in;
        if (!DeviceIoControl(pin, IOCTL_KS_READ_STREAM, NULL, 0, &rh, 48, &n, &rov) && GetLastError() != ERROR_IO_PENDING) {
            printf("MIDI read error %lu\n", GetLastError());
            ++failures;
        } else if (WaitForSingleObject(rov.hEvent, 500) == WAIT_OBJECT_0) {
            GetOverlappedResult(pin, &rov, &n, FALSE);
            printf("MIDI capture: %lu byte(s) arrived\n", rh.DataUsed);
        } else {
            setPinState(pin, 0);                             /* stop returns the request */
            if (WaitForSingleObject(rov.hEvent, 2000) != WAIT_OBJECT_0) { printf("MIDI read not returned at stop\n"); ++failures; }
            else {
                if (!GetOverlappedResult(pin, &rov, &n, FALSE)) error = GetLastError();
                printf("MIDI capture: nothing arrived, read returned at stop (error %lu)\n", error);
            }
        }
        for (i = 3; i-- > 0;) setPinState(pin, i);
        CloseHandle(pin);
    }
    CloseHandle(filter);
    printf("miditest: %lu failure(s)\n", failures);
    return failures ? 1 : 0;
}

/* Registers WDMWAVE.DLL as a [Drivers32] wave driver; NT maps the section
 * to HKLM\Software\Microsoft\Windows NT\CurrentVersion\Drivers32. NT 3.1's
 * WinMM loads only the "wave" entry, so there the previous value is kept in
 * "wdmwave.prev" and restored on removal; later releases also load wave1 -
 * wave9 and get the first free one. */
static int waveDriver(const char *action)
{
    static const char *keys[] = { "wave", "wave1", "wave2", "wave3", "wave4", "wave5", "wave6", "wave7", "wave8", "wave9" };
    char value[MAX_PATH], from[MAX_PATH], to[MAX_PATH];
    int i, free = -1, only = (GetVersion() & 0xffff) == 0x0a03;     /* 3.10 */
    for (i = 0; i < 10; ++i) {
        GetPrivateProfileString("Drivers32", keys[i], "", value, sizeof(value), "system.ini");
        if (!stricmp(value, "wdmwave.dll")) break;
        if (!value[0] && free < 0 && (i || !only)) free = i;
    }
    if (!stricmp(action, "remove")) {
        GetPrivateProfileString("Drivers32", "wdmwave.prev", "", value, sizeof(value), "system.ini");
        if (i < 10 && !WritePrivateProfileString("Drivers32", keys[i], value[0] && !i ? value : NULL, "system.ini"))
            return fail("WritePrivateProfileString");
        if (value[0] && !WritePrivateProfileString("Drivers32", "wdmwave.prev", NULL, "system.ini"))
            return fail("WritePrivateProfileString wdmwave.prev");
        printf("WDMWAVE.DLL %s\n", i < 10 ? "unregistered" : "was not registered");
        return 0;
    }
    GetModuleFileName(NULL, from, MAX_PATH);
    strcpy(strrchr(from, '\\') + 1, "WDMWAVE.DLL");
    GetSystemDirectory(to, MAX_PATH);
    strcat(to, "\\WDMWAVE.DLL");
    if (!CopyFile(from, to, FALSE)) return fail("copy WDMWAVE.DLL");
    if (i == 10) {
        if (only) {
            GetPrivateProfileString("Drivers32", "wave", "", value, sizeof(value), "system.ini");
            if (value[0]) WritePrivateProfileString("Drivers32", "wdmwave.prev", value, "system.ini");
            i = 0;
        } else if (free < 0) { printf("no free [Drivers32] wave entry\n"); return 1; }
        else i = free;
        if (!WritePrivateProfileString("Drivers32", keys[i], "wdmwave.dll", "system.ini")) return fail("WritePrivateProfileString");
    }
    printf("WDMWAVE.DLL registered as %s\n", keys[i]);
    return 0;
}


static int midiPlace(void *context)
{
    char from[MAX_PATH], to[MAX_PATH], *base;
    DWORD n;
    (void)context;
    n = GetModuleFileName(NULL, from, sizeof(from));
    if (!n || n >= sizeof(from) || !(base = strrchr(from, '\\')) ||
        sizeof(from) - (base + 1 - from) < sizeof(HC_MIDI_DLL)) return 0;
    strcpy(base + 1, "WDMWAVE.DLL");
    n = GetSystemDirectory(to, sizeof(to));
    if (!n || n >= sizeof(to) || sizeof(to) - n < sizeof("\\WDMWAVE.DLL")) return 0;
    strcat(to, "\\WDMWAVE.DLL");
    /* A wave client can already have the identical DLL mapped. */
    return sameDiskFile(from, to) || CopyFile(from, to, FALSE);
}

static int midiDriver(int remove)
{
    static const HcMidiProfile profile = {NULL, midiProfileRead, midiProfileWrite, midiPlace};
    HANDLE mutex = CreateMutex(NULL, FALSE, "WdmKitDrivers32Midi");
    DWORD wait;
    int result;
    if (!mutex) return fail("CreateMutex");
    wait = WaitForSingleObject(mutex, INFINITE);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        CloseHandle(mutex);
        return fail("wait for Drivers32 MIDI");
    }
    /* NT 3.1 primary-slot takeover awaits the reading in record 0049. */
    result = HcMidiRegister(&profile, remove, (GetVersion() & 0xffff) == 0x0a03, 0);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    if (result == HC_MIDI_FULL) printf("no free [Drivers32] MIDI entry\n");
    if (result == HC_MIDI_FAILED) printf("could not update [Drivers32] MIDI registration\n");
    return result != HC_MIDI_OK;
}

#endif

#define KMDF_CONTROL "System\\CurrentControlSet\\Control\\"
#define KMDF_WDF KMDF_CONTROL "Wdf\\Kmdf\\KmdfLibrary\\Versions"
#define KMDF_SAFE KMDF_CONTROL "SafeBoot"
#include "hostctl_registry_paths.h"

typedef struct {
    const char *Name, *Text;
    DWORD Number;
} KMDF_VALUE;

static const KMDF_VALUE kmdfMapping[] = { {"Service", "Wdf01000", 0} };
static const KMDF_VALUE kmdfService[] = {
    {"Type", NULL, 1}, {"Start", NULL, 3}, {"ErrorControl", NULL, 1},
    {"ImagePath", "System32\\Drivers\\wdf01000.sys", 0},
    {"DisplayName", "Kernel Mode Driver Frameworks Service", 0}
};
static const KMDF_VALUE kmdfSafe[] = { {NULL, "Driver", 0} };

typedef struct {
    const char *Path, *Record;
    const KMDF_VALUE *Values;
    unsigned Count;
} KMDF_KEY;

#define KMDF_SERVICE_PATH "System\\CurrentControlSet\\Services\\Wdf01000"
#define KMDF_PARAMETERS KMDF_SERVICE_PATH "\\Parameters"
#define KMDF_REGISTRATION_MUTEX "WINWDM-KMDF-Registration"
#ifndef HOSTCTL_KMDF_TEST
#include "hostctl_kmdf_win.h"
#endif

static const KMDF_VALUE kmdfTraceOff[] = { {"DbgPrintOn", NULL, 0} };
static const KMDF_VALUE kmdfTraceOn = { "DbgPrintOn", NULL, 1 };

enum {
    KMDF_CONTROL_WDF_KEY = 0, KMDF_CONTROL_KMDF_KEY = 1, KMDF_SERVICE_KEY = 5,
    KMDF_PARAMETERS_KEY = 11, KMDF_TRACE_CONTROL, KMDF_TRACE_SERVICE
};

static const KMDF_KEY kmdfKeys[] = {
    {KMDF_CONTROL "Wdf", "Wdf", NULL, 0},
    {KMDF_CONTROL "Wdf\\Kmdf", "Kmdf", NULL, 0},
    {KMDF_CONTROL "Wdf\\Kmdf\\KmdfLibrary", "KmdfLibrary", NULL, 0},
    {KMDF_WDF, "Versions", NULL, 0},
    {KMDF_WDF "\\1", KMDF_MAPPING_RECORD, kmdfMapping, 1},
    {KMDF_SERVICE_PATH, KMDF_SERVICE_RECORD, kmdfService, 5},
    {KMDF_SAFE, "SafeBoot", NULL, 0},
    {KMDF_SAFE "\\Minimal", "Minimal", NULL, 0},
    {KMDF_SAFE "\\Minimal\\Wdf01000.sys", "MinimalWdf", kmdfSafe, 1},
    {KMDF_SAFE "\\Network", "Network", NULL, 0},
    {KMDF_SAFE "\\Network\\Wdf01000.sys", "NetworkWdf", kmdfSafe, 1},
    {KMDF_PARAMETERS, "TraceParameters", NULL, 0},
    {KMDF_CONTROL "Wdf\\Kmdf\\Diagnostics", "TraceDiagnostics", kmdfTraceOff, 1},
    {KMDF_PARAMETERS "\\Wdf", "TraceWdf", kmdfTraceOff, 1}
};

static int kmdfFile(const char *system, const char *name)
{
    char path[MAX_PATH];
    DWORD attrs;
    strcpy(path, system);
    strcat(path, "\\Drivers\\");
    strcat(path, name);
    attrs = GetFileAttributes(path);
    return attrs != (DWORD)-1 && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

typedef struct {
    DWORD Flags;
    FILETIME Written;
} KMDF_OWNERSHIP;

#define KMDF_LEDGER_VERSION 2
#define KMDF_TRACE_ENABLED 0x200UL
#define KMDF_REFRESH_PARENT 1
#define KMDF_SET_TRACE_ON 2
#define KMDF_FRAMEWORK_DELETE (HC_KMDF_DISOWNED + 1)
#define KMDF_FRAMEWORK_DROP_PARAMETERS 1

typedef struct {
    KMDF_OWNERSHIP Prior;
    DWORD Version, Operation, Index, Type, Bytes;
    BYTE Data[HC_KMDF_DATA_SIZE];
    DWORD Options;
} KMDF_RECORD;

/* NT 3.5 and 3.1's RegQueryInfoKey dereference the output pointers the
 * later systems accept as NULL (the 3.50 and 3.1 guests ended the program
 * with an access violation), so every one is given a place. */
static LONG kmdfKeyInfo(HKEY key, DWORD *children, DWORD *values, FILETIME *written)
{
    char className[64];
    DWORD classBytes = sizeof(className), subkeys, subkeyBytes, classMax, valueCount, nameBytes, dataBytes, securityBytes;
    LONG error = RegQueryInfoKey(key, className, &classBytes, NULL, &subkeys, &subkeyBytes, &classMax,
        &valueCount, &nameBytes, &dataBytes, &securityBytes, written);
    if (error != ERROR_SUCCESS) return error;
    if (children) *children = subkeys;
    if (values) *values = valueCount;
    return ERROR_SUCCESS;
}

static int kmdfSameWrite(const KMDF_OWNERSHIP *record, const FILETIME *written)
{
    return HcKmdfSameWrite(record->Written.dwLowDateTime, record->Written.dwHighDateTime,
                          written->dwLowDateTime, written->dwHighDateTime);
}

static LONG kmdfSave(HKEY ledger, const KMDF_KEY *key, const KMDF_RECORD *record)
{
    LONG error = RegSetValueEx(ledger, key->Record, 0, REG_BINARY, (const BYTE *)record, sizeof(*record));

    return error == ERROR_SUCCESS ? RegFlushKey(ledger) : error;
}

static LONG kmdfOwnership(HKEY ledger, const KMDF_KEY *key, KMDF_RECORD *record)
{
    DWORD type, bytes = sizeof(*record);
    LONG error;

    memset(record, 0, sizeof(*record));
    if (!ledger) return ERROR_SUCCESS;
    error = RegQueryValueEx(ledger, key->Record, NULL, &type, (BYTE *)record, &bytes);
    if (error == ERROR_FILE_NOT_FOUND) return ERROR_SUCCESS;
    if (error != ERROR_SUCCESS) return error;
    if (type != REG_BINARY ||
        (bytes != sizeof(record->Prior) &&
         (bytes != sizeof(*record) - sizeof(record->Options) || record->Version != 1) &&
         (bytes != sizeof(*record) || record->Version != KMDF_LEDGER_VERSION)) ||
        (record->Prior.Flags & ~(HC_KMDF_KEY_CREATED | ((1UL << key->Count) - 1) |
         (key->Values == kmdfTraceOff ? KMDF_TRACE_ENABLED : 0))) ||
        record->Operation > KMDF_FRAMEWORK_DELETE ||
        (record->Operation == KMDF_FRAMEWORK_DELETE &&
         (key != &kmdfKeys[KMDF_SERVICE_KEY] || record->Version != KMDF_LEDGER_VERSION ||
          !(record->Prior.Flags & HC_KMDF_KEY_CREATED) ||
          record->Index > KMDF_FRAMEWORK_DROP_PARAMETERS || record->Options)) ||
        (record->Options & ~(KMDF_REFRESH_PARENT | KMDF_SET_TRACE_ON)) ||
        ((record->Options & KMDF_REFRESH_PARENT) &&
         (key != &kmdfKeys[KMDF_PARAMETERS_KEY] && key != &kmdfKeys[KMDF_TRACE_SERVICE])) ||
        ((record->Options & KMDF_SET_TRACE_ON) && key->Values != kmdfTraceOff))
        return ERROR_INVALID_DATA;
    return ERROR_SUCCESS;
}

static LONG kmdfPut(HKEY handle, const KMDF_VALUE *value)
{
    if (value->Text)
        return RegSetValueEx(handle, value->Name, 0, REG_SZ,
            (const BYTE *)value->Text, (DWORD)strlen(value->Text) + 1);
    return RegSetValueEx(handle, value->Name, 0, REG_DWORD, (const BYTE *)&value->Number, sizeof(DWORD));
}

/* Oversize or unfamiliar values are present and belong to the other writer. */
static LONG kmdfRead(HKEY handle, const KMDF_VALUE *value, int *present, int *matches, int show, int usable)
{
    char data[260];
    DWORD type, bytes = sizeof(data), number;
    LONG error = RegQueryValueEx(handle, value->Name, NULL, &type, (BYTE *)data, &bytes);
    *present = error == ERROR_SUCCESS || error == ERROR_MORE_DATA;
    *matches = 0;
    if (error == ERROR_SUCCESS) {
        if ((type == REG_SZ || type == REG_EXPAND_SZ) && bytes && data[bytes - 1] == '\0') {
            *matches = type == REG_SZ && value->Text && bytes == strlen(value->Text) + 1 &&
                !memcmp(value->Text, data, bytes);
            if (usable && value->Text && strlen(data) == bytes - 1) {
                if (value == &kmdfMapping[0])
                    *matches = type == REG_SZ && !stricmp(data, value->Text);
                else if (value == &kmdfService[3])
                    *matches = !stricmp(data, value->Text) ||
                        !stricmp(data, "\\SystemRoot\\System32\\Drivers\\wdf01000.sys");
            }
            if (show) printf("  %s = %s\n", value->Name ? value->Name : "(Default)", data);
            return ERROR_SUCCESS;
        }
        if (type == REG_DWORD && bytes == sizeof(number)) {
            memcpy(&number, data, sizeof(number));
            *matches = !value->Text && number == value->Number;
            if (usable && (value == &kmdfService[1] || value == &kmdfService[2]))
                *matches = number <= 3;
            if (show) printf("  %s = %lu\n", value->Name ? value->Name : "(Default)", (unsigned long)number);
            return ERROR_SUCCESS;
        }
    }
    if (show && (*present || error == ERROR_FILE_NOT_FOUND))
        printf("  %s %s\n", value->Name ? value->Name : "(Default)", *present ? "has another format" : "is absent");
    return *present || error == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : error;
}

static LONG kmdfExpected(KMDF_RECORD *record, const KMDF_VALUE *value)
{
    size_t bytes = HcKmdfExpectedSize(value->Text, sizeof(value->Number));

    if (!bytes || bytes > sizeof(record->Data)) return ERROR_INVALID_DATA;
    record->Type = value->Text ? REG_SZ : REG_DWORD;
    record->Bytes = (DWORD)bytes;
    memcpy(record->Data, value->Text ? (const void *)value->Text : (const void *)&value->Number,
           record->Bytes);
    return ERROR_SUCCESS;
}

static LONG kmdfCheckTable(void)
{
    KMDF_RECORD record;
    unsigned i, j;

    for (i = 0; i < sizeof(kmdfKeys) / sizeof(kmdfKeys[0]); ++i)
        for (j = 0; j < kmdfKeys[i].Count; ++j)
            if (kmdfExpected(&record, &kmdfKeys[i].Values[j]) != ERROR_SUCCESS)
                return ERROR_INVALID_DATA;
    return ERROR_SUCCESS;
}

static LONG kmdfCheckpoint(HKEY ledger, const KMDF_KEY *key, KMDF_OWNERSHIP prior)
{
    KMDF_RECORD next;
    LONG error;

    if (!prior.Flags) {
        error = RegDeleteValue(ledger, key->Record);
        if (error == ERROR_FILE_NOT_FOUND) return ERROR_SUCCESS;
        return error == ERROR_SUCCESS ? RegFlushKey(ledger) : error;
    }
    memset(&next, 0, sizeof(next));
    next.Version = KMDF_LEDGER_VERSION;
    next.Prior = prior;
    return kmdfSave(ledger, key, &next);
}

static LONG kmdfFlushSystem(void)
{
    HKEY system;
    LONG error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, "System", 0, KEY_QUERY_VALUE, &system);

    if (error == ERROR_SUCCESS) {
        error = RegFlushKey(system);
        RegCloseKey(system);
    }
    return error;
}

static const KMDF_VALUE *kmdfOwnedValue(const KMDF_KEY *key, unsigned index, DWORD flags)
{
    if (key->Values == kmdfTraceOff && (flags & KMDF_TRACE_ENABLED))
        return &kmdfTraceOn;
    return &key->Values[index];
}

static DWORD kmdfAfter(const KMDF_RECORD *record)
{
    DWORD flags = HcKmdfAfter(record->Operation, record->Prior.Flags, record->Index);

    if (record->Operation == HC_KMDF_SET || record->Operation == HC_KMDF_DELETE) {
        flags &= ~KMDF_TRACE_ENABLED;
        if (record->Options & KMDF_SET_TRACE_ON) flags |= KMDF_TRACE_ENABLED;
    }
    return flags;
}

static int kmdfNeedsTimestamp(const KMDF_KEY *key)
{
    return key->Count || key == &kmdfKeys[KMDF_PARAMETERS_KEY];
}

/* Counts plus exact bytes for each expected value also exclude unknown names. */
static LONG kmdfExactContents(HKEY handle, const KMDF_KEY *key, DWORD flags,
                             DWORD values, int *exact)
{
    unsigned i;
    int present, matches;
    LONG error;

    *exact = 0;
    for (i = 0; i < key->Count; ++i) {
        if (!(flags & (1UL << i))) continue;
        if (!values) return ERROR_SUCCESS;
        error = kmdfRead(handle, kmdfOwnedValue(key, i, flags), &present, &matches, 0, 0);
        if (error != ERROR_SUCCESS || !matches) return error;
        --values;
    }
    *exact = !values;
    return ERROR_SUCCESS;
}

/* Return an observation independently of whether the ledger is writable. */
static LONG kmdfObserve(const KMDF_KEY *key, const KMDF_RECORD *record,
                       FILETIME *written, int *applied)
{
    HKEY handle;
    DWORD children, values, type, bytes = HC_KMDF_DATA_SIZE;
    BYTE data[HC_KMDF_DATA_SIZE];
    const KMDF_VALUE *value = NULL;
    int present, expected, exact, same;
    LONG error;

    if (record->Operation == HC_KMDF_SET || record->Operation == HC_KMDF_DELETE) {
        if (record->Index >= key->Count || !record->Bytes || record->Bytes > sizeof(data))
            return ERROR_INVALID_DATA;
        value = &key->Values[record->Index];
    }
    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, key->Path, 0, KEY_READ, &handle);
    if (error == ERROR_FILE_NOT_FOUND) {
        memset(written, 0, sizeof(*written));
        *applied = HcKmdfApplied(record->Operation, 0, 0);
        if (record->Operation == HC_KMDF_DISOWNED) *applied = 0;
        if (record->Operation == HC_KMDF_IDLE) *applied = HC_KMDF_UNPROVEN;
        return ERROR_SUCCESS;
    }
    if (error != ERROR_SUCCESS) return error;
    error = kmdfKeyInfo(handle, &children, &values, written);
    if (error != ERROR_SUCCESS) {
        RegCloseKey(handle);
        return error;
    }
    same = kmdfSameWrite(&record->Prior, written);
    *applied = 0;
    if (record->Operation == HC_KMDF_IDLE) {
        if (kmdfNeedsTimestamp(key) && !same) *applied = HC_KMDF_UNPROVEN;
    } else if (record->Operation == HC_KMDF_DISOWNED) {
        *applied = HC_KMDF_UNPROVEN;
    } else if (record->Operation == HC_KMDF_CREATE) {
        *applied = !children && !values ? 1 : HC_KMDF_UNPROVEN;
    } else if (record->Operation == HC_KMDF_DROP) {
        /* An older DROP record may still have values it was to drop. */
        exact = !values;
        if (values && record->Version == 1)
            error = kmdfExactContents(handle, key, record->Prior.Flags, values, &exact);
        *applied = HcKmdfApplied(record->Operation, 1, !children && same && exact);
    } else if (value) {
        error = RegQueryValueEx(handle, value->Name, NULL, &type, data, &bytes);
        present = error != ERROR_FILE_NOT_FOUND;
        expected = error == ERROR_SUCCESS && type == record->Type &&
                   bytes == record->Bytes && !memcmp(data, record->Data, bytes);
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_MORE_DATA) error = ERROR_SUCCESS;
        if (error == ERROR_SUCCESS && record->Operation == HC_KMDF_SET) {
            if (expected) {
                error = kmdfExactContents(handle, key, kmdfAfter(record), values, &exact);
                *applied = exact && !children ? 1 : HC_KMDF_UNPROVEN;
            } else if (same && (record->Prior.Flags & (1UL << record->Index))) {
                error = kmdfRead(handle, kmdfOwnedValue(key, record->Index, record->Prior.Flags),
                                 &present, &exact, 0, 0);
                if (!exact) *applied = HC_KMDF_UNPROVEN;
            } else if (present || (record->Prior.Flags && !same)) {
                *applied = HC_KMDF_UNPROVEN;
            }
        } else if (error == ERROR_SUCCESS) {
            *applied = HcKmdfApplied(record->Operation, present, expected && same);
            if (*applied == 1 && key->Values == kmdfService) {
                error = kmdfExactContents(handle, key, kmdfAfter(record), values, &exact);
                if (!exact || children) *applied = -1;
            }
        }
    }
    RegCloseKey(handle);
    return error;
}

static const char *kmdfTargetName(const KMDF_KEY *key, const KMDF_RECORD *record)
{
    if ((record->Operation == HC_KMDF_SET || record->Operation == HC_KMDF_DELETE) &&
        record->Index < key->Count)
        return key->Values[record->Index].Name ? key->Values[record->Index].Name : "(Default)";
    return "(key)";
}

static LONG kmdfStatusRecord(HKEY ledger, const KMDF_KEY *key)
{
    KMDF_RECORD record;
    FILETIME written;
    int applied;
    LONG error = kmdfOwnership(ledger, key, &record);

    if (error != ERROR_SUCCESS || (!record.Operation && !record.Prior.Flags)) return error;
    error = kmdfObserve(key, &record, &written, &applied);
    if (error != ERROR_SUCCESS) return error;
    if (record.Operation == HC_KMDF_DISOWNED || applied == HC_KMDF_UNPROVEN)
        printf("Unproven KMDF ownership at HKLM\\%s, %s.\n",
               key->Path, kmdfTargetName(key, &record));
    if (record.Operation && record.Operation != HC_KMDF_DISOWNED)
        printf("Pending KMDF change at HKLM\\%s, %s%s.\n", key->Path,
               kmdfTargetName(key, &record), applied < 0 ? " (target changed)" : "");
    return ERROR_SUCCESS;
}

/* Keep the child intent pending until its parent's proof is saved. Only a
 * proof valid before the operation can be refreshed, and only if the
 * parent's entire contents still agree with the operation. */
static LONG kmdfParentProof(HKEY ledger, const KMDF_KEY *child, DWORD childrenExpected,
                          int refresh, int *valid)
{
    const KMDF_KEY *key = child == &kmdfKeys[KMDF_PARAMETERS_KEY] ?
        &kmdfKeys[KMDF_SERVICE_KEY] : &kmdfKeys[KMDF_PARAMETERS_KEY];
    KMDF_RECORD record;
    HKEY handle;
    FILETIME written;
    DWORD children, values;
    LONG error = kmdfOwnership(ledger, key, &record);

    *valid = 0;
    if (error != ERROR_SUCCESS || record.Operation ||
        !(record.Prior.Flags & HC_KMDF_KEY_CREATED)) return error;
    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, key->Path, 0, KEY_READ, &handle);
    if (error == ERROR_FILE_NOT_FOUND) return ERROR_SUCCESS;
    if (error != ERROR_SUCCESS) return error;
    error = kmdfKeyInfo(handle, &children, &values, &written);
    if (error == ERROR_SUCCESS && children == childrenExpected &&
        (refresh || kmdfSameWrite(&record.Prior, &written)))
        error = kmdfExactContents(handle, key, record.Prior.Flags, values, valid);
    RegCloseKey(handle);
    if (error == ERROR_SUCCESS && *valid && refresh && !kmdfSameWrite(&record.Prior, &written)) {
        record.Prior.Written = written;
        error = kmdfCheckpoint(ledger, key, record.Prior);
    }
    return error;
}

static LONG kmdfRecoverServiceDelete(HKEY ledger, KMDF_RECORD *record, int command);

static LONG kmdfReconcile(HKEY ledger, const KMDF_KEY *key, int unregisterPreflight)
{
    KMDF_RECORD record;
    FILETIME written;
    int applied, valid;
    LONG error = kmdfOwnership(ledger, key, &record);

    /* Framework deletion also depends on the reconciled trace records. */
    if (error != ERROR_SUCCESS || !record.Operation || record.Operation == KMDF_FRAMEWORK_DELETE)
        return error;
    if (unregisterPreflight && key == &kmdfKeys[KMDF_SERVICE_KEY] && record.Operation == HC_KMDF_DELETE) {
        error = kmdfRecoverServiceDelete(ledger, &record, HC_KMDF_UNREGISTER);
        if (error != ERROR_SUCCESS || record.Operation == KMDF_FRAMEWORK_DELETE) return error;
    }
    error = kmdfObserve(key, &record, &written, &applied);
    if (error != ERROR_SUCCESS) return error;
    if (applied == HC_KMDF_UNPROVEN) {
        printf("Unproven KMDF change at HKLM\\%s, %s. Contents differ from the intent.\n",
               key->Path, kmdfTargetName(key, &record));
        printf("The record is kept. Run HOSTCTL kmdf repair: it shows the key and drops the record, leaving the key as it is.\n");
        return ERROR_INVALID_DATA;
    }
    if (applied < 0) {
        printf("Pending KMDF deletion conflicts at HKLM\\%s, %s.\n",
               key->Path, kmdfTargetName(key, &record));
        printf("The record is kept. Run HOSTCTL kmdf repair to keep the changed target; this gives up ownership of the entire target key.\n");
        return ERROR_INVALID_DATA;
    }
    if (applied) {
        /* The ledger and target keys live in different hives. */
        error = kmdfFlushSystem();
        if (error != ERROR_SUCCESS) return error;
        if (record.Options & KMDF_REFRESH_PARENT) {
            error = kmdfParentProof(ledger, key, record.Operation == HC_KMDF_CREATE, 1, &valid);
            if (error != ERROR_SUCCESS) return error;
        }
        record.Prior.Flags = kmdfAfter(&record);
        record.Prior.Written = written;
    }
    return kmdfCheckpoint(ledger, key, record.Prior);
}

static LONG kmdfCreate(HKEY *created, const KMDF_KEY *key, DWORD *disposition)
{
    HKEY parent = HKEY_LOCAL_MACHINE;
    const char *path = key->Path;
    const char *parentPath = NULL;
    LONG error;

    /* Creating by a full path would recreate a service or Parameters
     * that another process removed after trace validated it. */
    if (key == &kmdfKeys[KMDF_PARAMETERS_KEY]) parentPath = KMDF_SERVICE_PATH;
    if (key == &kmdfKeys[KMDF_TRACE_SERVICE]) parentPath = KMDF_PARAMETERS;
    if (parentPath) {
        error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, parentPath, 0, KEY_READ | KEY_WRITE, &parent);
        if (error != ERROR_SUCCESS) return error;
        path += strlen(parentPath) + 1;
    }
    error = RegCreateKeyEx(parent, path, 0, NULL, REG_OPTION_NON_VOLATILE,
                          KEY_READ | KEY_WRITE, NULL, created, disposition);
    if (parentPath) RegCloseKey(parent);
    return error;
}

/* A key HOSTCTL wrote that someone changed afterwards keeps its record and
 * the command reports it: ownership is never given up silently. Only
 * HOSTCTL kmdf repair drops the record (and leaves the key as it is). */
static LONG kmdfStale(const KMDF_KEY *key)
{
    printf("HKLM\\%s changed after HOSTCTL wrote it; its record is kept. Run HOSTCTL kmdf repair.\n",
           key->Path);
    return ERROR_INVALID_DATA;
}

/* A single registry value holds both the previous checkpoint and the
 * pending operation. Checkpoint from the observed registry even when the
 * mutation reports a failure. If that write fails, the intent remains. */
static LONG kmdfChange(HKEY ledger, const KMDF_KEY *key, HKEY handle, KMDF_OWNERSHIP prior,
                       unsigned operation, unsigned index, int traceOn)
{
    KMDF_RECORD record;
    const KMDF_VALUE *value = NULL;
    HKEY created;
    DWORD disposition;
    FILETIME written;
    DWORD children, values;
    int present, matches, refresh;
    LONG error, saved;

    memset(&record, 0, sizeof(record));
    record.Prior = prior;
    record.Version = KMDF_LEDGER_VERSION;
    record.Operation = operation;
    record.Index = index;
    if ((key == &kmdfKeys[KMDF_PARAMETERS_KEY] || key == &kmdfKeys[KMDF_TRACE_SERVICE]) &&
        (operation == HC_KMDF_CREATE || operation == HC_KMDF_DROP)) {
        error = kmdfParentProof(ledger, key, operation == HC_KMDF_DROP, 0, &refresh);
        if (error != ERROR_SUCCESS) return error;
        if (refresh) record.Options |= KMDF_REFRESH_PARENT;
    }
    if (operation == HC_KMDF_SET || operation == HC_KMDF_DELETE) {
        if (index >= key->Count) return ERROR_INVALID_DATA;
        if (traceOn) record.Options |= KMDF_SET_TRACE_ON;
        value = traceOn ? &kmdfTraceOn : kmdfOwnedValue(key, index,
            operation == HC_KMDF_DELETE ? prior.Flags : 0);
        error = kmdfExpected(&record, value);
        if (error != ERROR_SUCCESS) return error;
    }
    error = kmdfSave(ledger, key, &record);
    if (error != ERROR_SUCCESS) return error;
    if (value) {
        error = kmdfKeyInfo(handle, NULL, NULL, &written);
        if (error != ERROR_SUCCESS) return error;
        error = kmdfRead(handle, kmdfOwnedValue(key, index, prior.Flags), &present, &matches, 0, 0);
        if (error != ERROR_SUCCESS) return error;
        if ((prior.Flags && !kmdfSameWrite(&prior, &written)) ||
            (present != !!(prior.Flags & (1UL << index))) || (present && !matches)) {
            printf("KMDF value changed at HKLM\\%s, %s. Run HOSTCTL kmdf repair.\n", key->Path,
                   value->Name ? value->Name : "(Default)");
            error = kmdfCheckpoint(ledger, key, prior);
            return error == ERROR_SUCCESS ? ERROR_INVALID_DATA : error;
        }
    }
    switch (operation) {
    case HC_KMDF_CREATE:
        error = kmdfCreate(&created, key, &disposition);
        if (error != ERROR_SUCCESS) break;
        if (disposition != REG_CREATED_NEW_KEY) {
            RegCloseKey(created);
            /* We observed another writer win. Disown the key. */
            error = kmdfCheckpoint(ledger, key, prior);
            return error == ERROR_SUCCESS ? ERROR_ALREADY_EXISTS : error;
        }
        RegCloseKey(created);
        return kmdfReconcile(ledger, key, 0);
    case HC_KMDF_SET:
        error = kmdfPut(handle, value);
        if (error != ERROR_SUCCESS) break;
        error = kmdfKeyInfo(handle, NULL, NULL, &prior.Written);
        if (error == ERROR_SUCCESS) error = kmdfFlushSystem();
        if (error != ERROR_SUCCESS) return error;
        prior.Flags = kmdfAfter(&record);
        return kmdfCheckpoint(ledger, key, prior);
    case HC_KMDF_DELETE:
        error = RegDeleteValue(handle, value->Name);
        break;
    default:
        error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, key->Path, 0, KEY_READ, &handle);
        if (error == ERROR_SUCCESS) {
            error = kmdfKeyInfo(handle, &children, &values, &written);
            RegCloseKey(handle);
            if (error == ERROR_SUCCESS && (children || values || !kmdfSameWrite(&prior, &written))) {
                error = kmdfCheckpoint(ledger, key, prior);
                return error == ERROR_SUCCESS ? ERROR_INVALID_DATA : error;
            }
            if (error == ERROR_SUCCESS)
                error = RegDeleteKey(HKEY_LOCAL_MACHINE, key->Path);
        }
        break;
    }
    saved = kmdfReconcile(ledger, key, 0);
    /* A volatile-parent refusal is safe to handle only after clearing its intent. */
    if (error == ERROR_CHILD_MUST_BE_VOLATILE && saved != ERROR_SUCCESS)
        return saved;
    return error == ERROR_SUCCESS ? saved : error;
}

static LONG kmdfCheckRequired(HKEY ledger, const KMDF_KEY *key, int planning)
{
    HKEY handle;
    KMDF_RECORD record;
    FILETIME written;
    unsigned i, count = key->Values == kmdfService ? 4 : 1;
    int present, matches;
    LONG error = kmdfOwnership(ledger, key, &record);

    if (error != ERROR_SUCCESS) return error;
    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, key->Path, 0, KEY_READ, &handle);
    if (error == ERROR_FILE_NOT_FOUND) {
        if (planning) return ERROR_SUCCESS;
        printf("KMDF registration blocked at HKLM\\%s, %s (key is absent).\n",
               key->Path, key->Values[0].Name);
        return ERROR_FILE_NOT_FOUND;
    }
    if (error != ERROR_SUCCESS) return error;
    error = kmdfKeyInfo(handle, NULL, NULL, &written);
    if (error == ERROR_SUCCESS && !kmdfSameWrite(&record.Prior, &written))
        record.Prior.Flags = 0;
    for (i = 0; i < count && error == ERROR_SUCCESS; ++i) {
        const KMDF_VALUE *value = &key->Values[i];
        error = kmdfRead(handle, value, &present, &matches, 0, 1);
        if (error == ERROR_SUCCESS &&
            (planning ? HcKmdfConflict(key->Values == kmdfService, record.Prior.Flags, present, matches)
                      : !matches)) {
            printf("KMDF registration blocked at HKLM\\%s, %s (%s).\n",
                   key->Path, value->Name, present ? "conflicting value" : "required value is absent");
            error = ERROR_INVALID_DATA;
        }
    }
    RegCloseKey(handle);
    return error;
}

static LONG kmdfOpenOrCreate(HKEY ledger, const KMDF_KEY *key, HKEY *handle)
{
    KMDF_OWNERSHIP prior;
    LONG error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, key->Path, 0, KEY_READ | KEY_WRITE, handle);

    if (error == ERROR_FILE_NOT_FOUND) {
        memset(&prior, 0, sizeof(prior));
        error = kmdfChange(ledger, key, NULL, prior, HC_KMDF_CREATE, 0, 0);
        if (error == ERROR_SUCCESS)
            error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, key->Path, 0, KEY_READ | KEY_WRITE, handle);
    }
    return error;
}

static LONG kmdfRegisterKey(HKEY ledger, const KMDF_KEY *key)
{
    HKEY handle;
    KMDF_RECORD record;
    FILETIME written;
    unsigned i;
    int present, matches;
    LONG error = kmdfOpenOrCreate(ledger, key, &handle);

    if (error != ERROR_SUCCESS) return error;
    error = kmdfOwnership(ledger, key, &record);
    if (error == ERROR_SUCCESS && key->Count && record.Prior.Flags) {
        error = kmdfKeyInfo(handle, NULL, NULL, &written);
        if (error == ERROR_SUCCESS && !kmdfSameWrite(&record.Prior, &written))
            error = kmdfStale(key);
    }
    for (i = 0; i < key->Count && error == ERROR_SUCCESS; ++i) {
        error = kmdfRead(handle, &key->Values[i], &present, &matches, 0, 0);
        if (error == ERROR_SUCCESS &&
            HcKmdfWriteValue(key->Values == kmdfService, record.Prior.Flags, present)) {
            error = kmdfChange(ledger, key, handle, record.Prior, HC_KMDF_SET, i, 0);
            if (error == ERROR_SUCCESS) error = kmdfOwnership(ledger, key, &record);
        }
    }
    RegCloseKey(handle);
    return error;
}

static void kmdfServiceSubkeyRemedies(void)
{
    printf("If Parameters contains foreign values, remove them and run HOSTCTL kmdf unregister again; "
           "this can leave an empty Parameters that HOSTCTL does not own, which still blocks the deletion of the service. "
           "To leave the service as it is (this always works), delete the Service value under HKLM\\" KMDF_OWN_KEY ".\n");
}

static LONG kmdfUnregisterKey(HKEY ledger, const KMDF_KEY *key)
{
    HKEY handle;
    FILETIME written;
    KMDF_RECORD record;
    DWORD subkeys = 0, values = 0;
    unsigned i;
    int present, matches, deleteKey = 0;
    LONG error = kmdfOwnership(ledger, key, &record);

    if (error != ERROR_SUCCESS || !record.Prior.Flags) return error;
    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, key->Path, 0, KEY_READ | KEY_WRITE, &handle);
    if (error == ERROR_FILE_NOT_FOUND) {
        memset(&record.Prior, 0, sizeof(record.Prior));
        return kmdfCheckpoint(ledger, key, record.Prior);
    }
    if (error != ERROR_SUCCESS) return error;
    /* The registration scaffolding has no value proof to preserve when its
     * children change. Trace journals updates to its parent proofs. A key
     * whose proof no longer matches keeps its record (kmdfStale). */
    error = kmdfKeyInfo(handle, &subkeys, NULL, &written);
    if (error == ERROR_SUCCESS && kmdfNeedsTimestamp(key) && !kmdfSameWrite(&record.Prior, &written))
        error = kmdfStale(key);
    /* A service DELETE cannot be proven after a stop if a subkey remains. */
    if (error == ERROR_SUCCESS && key->Values == kmdfService && subkeys &&
        (record.Prior.Flags & ((1UL << key->Count) - 1))) {
        printf("HKLM\\%s still has subkeys; its values and record are kept.\n", key->Path);
        kmdfServiceSubkeyRemedies();
        error = ERROR_INVALID_DATA;
    }
    /* Journal each value deletion separately so it can be resumed. */
    for (i = 0; i < key->Count && error == ERROR_SUCCESS; ++i) {
        if (!(record.Prior.Flags & (1UL << i))) continue;
        error = kmdfRead(handle, kmdfOwnedValue(key, i, record.Prior.Flags), &present, &matches, 0, 0);
        if (error == ERROR_SUCCESS && !present) {
            /* A missing value, like a deleted one, needs no ledger bit. */
            record.Prior.Flags = HcKmdfAfterDelete(record.Prior.Flags, i, 1);
            error = kmdfCheckpoint(ledger, key, record.Prior);
        } else if (error == ERROR_SUCCESS && HcKmdfRemoveValue(record.Prior.Flags, i, matches)) {
            error = kmdfChange(ledger, key, handle, record.Prior, HC_KMDF_DELETE, i, 0);
            if (error == ERROR_SUCCESS) error = kmdfOwnership(ledger, key, &record);
        }
    }
    /* An owned value that no longer holds what HOSTCTL wrote stays owned. */
    if (error == ERROR_SUCCESS && key->Count && (record.Prior.Flags & ((1UL << key->Count) - 1)))
        error = kmdfStale(key);
    if (error == ERROR_SUCCESS)
        error = kmdfKeyInfo(handle, &subkeys, &values, &written);
    if (error == ERROR_SUCCESS && kmdfNeedsTimestamp(key) && !kmdfSameWrite(&record.Prior, &written))
        error = kmdfStale(key);
    if (error == ERROR_SUCCESS) {
        deleteKey = HcKmdfRemoveKey(record.Prior.Flags, subkeys, values);
        if (deleteKey) record.Prior.Written = written;
    }
    RegCloseKey(handle);
    if (error != ERROR_SUCCESS) return error;
    if (deleteKey) return kmdfChange(ledger, key, NULL, record.Prior, HC_KMDF_DROP, 0, 0);
    if (HcKmdfKeepCreated(record.Prior.Flags, !kmdfNeedsTimestamp(key))) {
        printf("HKLM\\%s was created by HOSTCTL and stays while it holds %lu other subkeys; its record is kept.\n",
               key->Path, (unsigned long)subkeys);
        return ERROR_SUCCESS;
    }
    if (record.Prior.Flags & HC_KMDF_KEY_CREATED)
        printf("HKLM\\%s was created by HOSTCTL and is left in place: it holds %lu subkeys and %lu values HOSTCTL did not write.\n",
               key->Path, (unsigned long)subkeys, (unsigned long)values);
    memset(&record.Prior, 0, sizeof(record.Prior));
    return kmdfCheckpoint(ledger, key, record.Prior);
}

static LONG kmdfMakeTraceKey(HKEY ledger, const KMDF_KEY *key)
{
    HKEY handle;
    LONG error = kmdfOpenOrCreate(ledger, key, &handle);

    if (error == ERROR_SUCCESS) RegCloseKey(handle);
    return error;
}

/* An existing foreign DbgPrintOn is an explicit trace setting, but remains
 * foreign even after the user changes it with this command. */
static LONG kmdfSetTrace(HKEY ledger, const KMDF_KEY *key, HKEY handle, int on)
{
    KMDF_RECORD record;
    FILETIME written;
    int present, matches, owned;
    LONG error = kmdfOwnership(ledger, key, &record);

    if (error != ERROR_SUCCESS) return error;
    error = kmdfKeyInfo(handle, NULL, NULL, &written);
    if (error != ERROR_SUCCESS) return error;
    if (record.Prior.Flags && !kmdfSameWrite(&record.Prior, &written))
        return kmdfStale(key);
    error = kmdfRead(handle, kmdfOwnedValue(key, 0, record.Prior.Flags), &present, &matches, 0, 0);
    if (error != ERROR_SUCCESS) return error;
    owned = present && matches && (record.Prior.Flags & 1);
    if ((record.Prior.Flags & 1) && !owned)
        return kmdfStale(key);
    if (present && !owned)
        return kmdfPut(handle, on ? &kmdfTraceOn : kmdfTraceOff);
    if (owned && on == !!(record.Prior.Flags & KMDF_TRACE_ENABLED))
        return ERROR_SUCCESS;
    return kmdfChange(ledger, key, handle, record.Prior, HC_KMDF_SET, 0, on);
}

static LONG kmdfTrace(HKEY ledger, int on, int *volatileParameters)
{
    const KMDF_KEY *service = &kmdfKeys[KMDF_TRACE_SERVICE];
    const KMDF_KEY *diagnostics = &kmdfKeys[KMDF_TRACE_CONTROL];
    HKEY handle;
    LONG error = kmdfMakeTraceKey(ledger, &kmdfKeys[KMDF_PARAMETERS_KEY]);

    /* Finish the service-side work before touching Diagnostics. A refused
     * create (including a retry of its intent) then has nothing to undo,
     * even when DbgPrintOn is foreign and has no ownership record. */
    if (error != ERROR_SUCCESS) return error;
    error = kmdfOpenOrCreate(ledger, service, &handle);
    if (error == ERROR_CHILD_MUST_BE_VOLATILE) {
        if (on) {
            *volatileParameters = 1;
            return error;
        }
        /* No service trace key to turn off. */
        error = ERROR_SUCCESS;
    } else if (error == ERROR_SUCCESS) {
        error = kmdfSetTrace(ledger, service, handle, on);
        RegCloseKey(handle);
    }
    if (error == ERROR_SUCCESS) error = kmdfMakeTraceKey(ledger, &kmdfKeys[KMDF_CONTROL_WDF_KEY]);
    if (error == ERROR_SUCCESS) error = kmdfMakeTraceKey(ledger, &kmdfKeys[KMDF_CONTROL_KMDF_KEY]);
    if (error == ERROR_SUCCESS) error = kmdfOpenOrCreate(ledger, diagnostics, &handle);
    if (error == ERROR_SUCCESS) {
        error = kmdfSetTrace(ledger, diagnostics, handle, on);
        RegCloseKey(handle);
    }
    return error;
}

/* Repair shows a key whose record no longer proves ownership and drops the
 * record, leaving the key and its values as they are: HOSTCTL cannot tell
 * its own values from the same values another installer wrote. A pending
 * change that can be proven is finished or undone first, as the next
 * register or unregister would; a record that still matches its key is
 * kept, so repair never takes a key register and unregister accept. */
static LONG kmdfRepairKey(HKEY ledger, const KMDF_KEY *key, int *reconciled)
{
    HKEY handle;
    KMDF_RECORD record;
    FILETIME written;
    DWORD claimed;
    unsigned i;
    int applied, present, matches, readable = 1, current = 0, unproven = 0, action;
    const char *reason;
    LONG error = kmdfOwnership(ledger, key, &record), read;

    if (error == ERROR_INVALID_DATA) {
        readable = 0;
        memset(&record, 0, sizeof(record));
    } else if (error != ERROR_SUCCESS) {
        return error;
    } else if (!record.Operation && !record.Prior.Flags) {
        return ERROR_SUCCESS;
    }
    if (readable && record.Operation) {
        if (key == &kmdfKeys[KMDF_SERVICE_KEY] && record.Operation == HC_KMDF_DELETE) {
            error = kmdfRecoverServiceDelete(ledger, &record, HC_KMDF_REPAIR);
            if (error != ERROR_SUCCESS) return error;
        }
        error = kmdfObserve(key, &record, &written, &applied);
        if (error != ERROR_SUCCESS) return error;
        if (record.Operation != HC_KMDF_DISOWNED && applied >= 0 && applied != HC_KMDF_UNPROVEN) {
            error = kmdfReconcile(ledger, key, 0);
            if (error == ERROR_SUCCESS) *reconciled = 1;
            if (error == ERROR_SUCCESS) error = kmdfOwnership(ledger, key, &record);
            if (error != ERROR_SUCCESS) return error;
            if (!record.Prior.Flags) return ERROR_SUCCESS;
        } else {
            unproven = 1;
        }
    }
    claimed = record.Prior.Flags;
    if (unproven && record.Operation == HC_KMDF_CREATE) claimed |= HC_KMDF_KEY_CREATED;
    if (unproven && record.Operation == HC_KMDF_SET && record.Index < key->Count)
        claimed |= 1UL << record.Index;
    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, key->Path, 0, KEY_READ, &handle);
    if (error != ERROR_SUCCESS && error != ERROR_FILE_NOT_FOUND) return error;
    if (error == ERROR_SUCCESS && readable && !unproven && claimed)
        current = !kmdfNeedsTimestamp(key) ||
            (kmdfKeyInfo(handle, NULL, NULL, &written) == ERROR_SUCCESS && kmdfSameWrite(&record.Prior, &written));
    action = HcKmdfRepairAction(claimed, error == ERROR_SUCCESS, readable, current);
    if (action == HC_KMDF_REPAIR_KEEP) {
        RegCloseKey(handle);
        printf("HKLM\\%s: record matches its key, kept\n", key->Path);
        return ERROR_SUCCESS;
    }
    reason = action == HC_KMDF_REPAIR_UNREADABLE ? "unreadable" :
        action == HC_KMDF_REPAIR_EMPTY ? "owns nothing" : "key is gone";
    if (action == HC_KMDF_REPAIR_UNREADABLE && error == ERROR_SUCCESS) {
        /* No claim can be read: show every value the tool could have written. */
        claimed = HC_KMDF_KEY_CREATED | ((1UL << key->Count) - 1);
        action = HC_KMDF_REPAIR_REPORT_AND_DROP;
    }
    if (action == HC_KMDF_REPAIR_REPORT_AND_DROP) {
        printf("HKLM\\%s:\n", key->Path);
        if (unproven)
            printf("  an interrupted change of %s could not be proven\n", kmdfTargetName(key, &record));
        for (i = 0; i < key->Count; ++i) {
            const KMDF_VALUE *value = &key->Values[i];
            const char *name = value->Name ? value->Name : "(Default)";
            read = kmdfRead(handle, value, &present, &matches, 1, 0);
            if (read != ERROR_SUCCESS) printf("  %s could not be read (%ld)\n", name, read);
            if ((claimed & (1UL << i)) && (present || read != ERROR_SUCCESS))
                printf("  %s may have been written by HOSTCTL. It was left in place; remove by hand if no other installer uses it.\n", name);
        }
        if (claimed & HC_KMDF_KEY_CREATED)
            printf("  HOSTCTL may have created this key. The key was left in place.\n");
        reason = readable ? "ownership cleared" : "unreadable";
    }
    if (error == ERROR_SUCCESS) RegCloseKey(handle);
    memset(&record.Prior, 0, sizeof(record.Prior));
    error = kmdfCheckpoint(ledger, key, record.Prior);
    if (error != ERROR_SUCCESS) return error;
    printf("HKLM\\%s: record dropped (%s)\n", key->Path, reason);
    return ERROR_SUCCESS;
}

/* Status names a key's subkeys and what the record claims, so that a key
 * left behind can be told apart: HOSTCTL's own, someone else's, or changed. */
static LONG kmdfShowOwnership(HKEY ledger, const KMDF_KEY *key, HKEY handle)
{
    KMDF_RECORD record;
    FILETIME written;
    DWORD index;
    char name[MAX_PATH];
    unsigned i;
    LONG error;

    for (index = 0; (error = RegEnumKey(handle, index, name, sizeof(name))) == ERROR_SUCCESS; ++index)
        printf("  subkey %s\n", name);
    if (error != ERROR_NO_MORE_ITEMS) return error;
    /* A key without values of its own (Parameters) names any value someone put there. */
    for (index = 0; !key->Count; ++index) {
        DWORD length = sizeof(name);
        error = RegEnumValue(handle, index, name, &length, NULL, NULL, NULL, NULL);
        if (error == ERROR_NO_MORE_ITEMS) break;
        if (error != ERROR_SUCCESS && error != ERROR_MORE_DATA) return error;
        printf("  value %s\n", error == ERROR_SUCCESS ? (name[0] ? name : "(Default)") : "(long name)");
    }
    error = kmdfOwnership(ledger, key, &record);
    if (error == ERROR_INVALID_DATA) {
        printf("  HOSTCTL record unreadable\n");
        return ERROR_SUCCESS;
    }
    if (error != ERROR_SUCCESS || !record.Prior.Flags) return error;
    error = kmdfKeyInfo(handle, NULL, NULL, &written);
    if (error != ERROR_SUCCESS) return error;
    printf("  HOSTCTL owns:%s", (record.Prior.Flags & HC_KMDF_KEY_CREATED) ? " the key" : "");
    for (i = 0; i < key->Count; ++i)
        if (record.Prior.Flags & (1UL << i))
            printf(" %s", key->Values[i].Name ? key->Values[i].Name : "(Default)");
    printf(" (record %s)\n", !kmdfNeedsTimestamp(key) || kmdfSameWrite(&record.Prior, &written) ? "matches the key" :
           "does not match the key");
    return ERROR_SUCCESS;
}

/* A framework load writes these three DWORDs. A complete set can explain
 * a changed Parameters proof. A partial set needs an existing delete intent. */
static const char *const kmdfFrameworkNames[] = { "MajorVersion", "MinorVersion", "BuildNumber" };

static LONG kmdfFrameworkValues(HKEY handle, DWORD *found)
{
    unsigned i;
    DWORD type, number, bytes;
    LONG error;

    *found = 0;
    for (i = 0; i < sizeof(kmdfFrameworkNames) / sizeof(kmdfFrameworkNames[0]); ++i) {
        bytes = sizeof(number);
        error = RegQueryValueEx(handle, kmdfFrameworkNames[i], NULL, &type, (BYTE *)&number, &bytes);
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_MORE_DATA) continue;
        if (error != ERROR_SUCCESS) return error;
        if (type == REG_DWORD && bytes == sizeof(number)) ++*found;
    }
    return ERROR_SUCCESS;
}

static LONG kmdfFrameworkContents(HKEY ledger, HKEY handle, int pending, int *valid,
                                  int *trace, FILETIME *written)
{
    const KMDF_KEY *wdf = &kmdfKeys[KMDF_TRACE_SERVICE];
    KMDF_RECORD record;
    HKEY child;
    DWORD children, values, versions, grandChildren;
    FILETIME childWritten;
    LONG error;

    *valid = *trace = 0;
    error = kmdfKeyInfo(handle, &children, &values, written);
    if (error == ERROR_SUCCESS) error = kmdfFrameworkValues(handle, &versions);
    if (error != ERROR_SUCCESS || values != versions || (!pending && versions != 3) ||
        children > 1) return error;
    if (!children) {
        *valid = 1;
        return ERROR_SUCCESS;
    }
    error = kmdfOwnership(ledger, wdf, &record);
    if (error != ERROR_SUCCESS || record.Operation ||
        !(record.Prior.Flags & HC_KMDF_KEY_CREATED)) return error;
    error = RegOpenKeyEx(handle, "Wdf", 0, KEY_READ, &child);
    if (error == ERROR_FILE_NOT_FOUND) return ERROR_SUCCESS;
    if (error != ERROR_SUCCESS) return error;
    error = kmdfKeyInfo(child, &grandChildren, &values, &childWritten);
    if (error == ERROR_SUCCESS && !grandChildren && kmdfSameWrite(&record.Prior, &childWritten))
        error = kmdfExactContents(child, wdf, record.Prior.Flags, values, valid);
    RegCloseKey(child);
    *trace = *valid;
    return error;
}

static LONG kmdfFrameworkInspect(HKEY ledger, HKEY serviceKey, HKEY parametersKey,
                                const KMDF_RECORD *service, int ownParameters,
                                FILETIME *serviceWritten, FILETIME *parametersWritten,
                                int *valid, int *trace)
{
    DWORD children, values;
    int pending = service->Operation == KMDF_FRAMEWORK_DELETE;
    LONG error;

    *valid = *trace = 0;
    if (!parametersKey && (!pending || ownParameters)) return ERROR_SUCCESS;
    error = kmdfKeyInfo(serviceKey, &children, &values, serviceWritten);
    /* With our Parameters, a framework load cannot change the service's
     * write time. With a framework-made Parameters, creation (or deletion
     * under our pending intent) can change it, but every service value must
     * still match and Parameters must be its sole child when present. */
    if (error != ERROR_SUCCESS || children != (DWORD)!!parametersKey ||
        ((ownParameters || (pending && parametersKey)) &&
         !kmdfSameWrite(&service->Prior, serviceWritten))) return error;
    error = kmdfExactContents(serviceKey, &kmdfKeys[KMDF_SERVICE_KEY],
                              service->Prior.Flags, values, valid);
    if (error == ERROR_SUCCESS && *valid && parametersKey)
        error = kmdfFrameworkContents(ledger, parametersKey, pending, valid, trace, parametersWritten);
    /* A trace child establishes that Parameters was there when HOSTCTL
     * last validated the service. A new child cannot explain the change. */
    if (*trace && !kmdfSameWrite(&service->Prior, serviceWritten)) *valid = 0;
    return error;
}

/* Replace the applied service DELETE with the framework cleanup intent in
 * one ledger write. The ordinary framework path can then resume that intent
 * even after some version values or Parameters itself have gone. */
static LONG kmdfRecoverServiceDelete(HKEY ledger, KMDF_RECORD *record, int command)
{
    const KMDF_KEY *service = &kmdfKeys[KMDF_SERVICE_KEY];
    HKEY serviceKey, parametersKey;
    KMDF_RECORD cleanup, child;
    FILETIME written, parametersWritten;
    DWORD children, values;
    int exact, trace, valid = 0;
    LONG error;

    if (!(record->Prior.Flags & HC_KMDF_KEY_CREATED) || record->Index >= service->Count ||
        !(record->Prior.Flags & (1UL << record->Index)) || !record->Bytes ||
        record->Bytes > sizeof(record->Data)) return ERROR_SUCCESS;
    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, service->Path, 0, KEY_READ, &serviceKey);
    if (error == ERROR_FILE_NOT_FOUND) return ERROR_SUCCESS;
    if (error != ERROR_SUCCESS) return error;
    error = kmdfKeyInfo(serviceKey, &children, &values, &written);
    if (error != ERROR_SUCCESS || !children) goto done;
    cleanup = *record;
    cleanup.Prior.Flags = kmdfAfter(record);
    cleanup.Operation = HC_KMDF_IDLE;
    error = kmdfExactContents(serviceKey, service, cleanup.Prior.Flags, values, &exact);
    if (error != ERROR_SUCCESS || !exact) goto done;
    error = kmdfOwnership(ledger, &kmdfKeys[KMDF_PARAMETERS_KEY], &child);
    if (error != ERROR_SUCCESS) goto done;
    if (child.Operation || child.Prior.Flags) goto conflict;
    error = kmdfOwnership(ledger, &kmdfKeys[KMDF_TRACE_SERVICE], &child);
    if (error != ERROR_SUCCESS) goto done;
    if (child.Operation || child.Prior.Flags) goto conflict;
    error = RegOpenKeyEx(serviceKey, "Parameters", 0, KEY_READ, &parametersKey);
    if (error == ERROR_FILE_NOT_FOUND) goto conflict;
    if (error != ERROR_SUCCESS) goto done;
    error = kmdfFrameworkInspect(ledger, serviceKey, parametersKey, &cleanup, 0,
                                 &written, &parametersWritten, &exact, &trace);
    RegCloseKey(parametersKey);
    if (error != ERROR_SUCCESS) goto done;
    valid = exact && !trace;
    if (!valid || command == HC_KMDF_REPAIR) goto conflict;
    error = kmdfFlushSystem();
    if (error != ERROR_SUCCESS) goto done;
    cleanup.Version = KMDF_LEDGER_VERSION;
    cleanup.Operation = KMDF_FRAMEWORK_DELETE;
    cleanup.Index = KMDF_FRAMEWORK_DROP_PARAMETERS;
    cleanup.Options = 0;
    cleanup.Prior.Written = written;
    error = kmdfSave(ledger, service, &cleanup);
    if (error == ERROR_SUCCESS) *record = cleanup;
    goto done;

conflict:
    printf("Pending KMDF service deletion at HKLM\\" KMDF_SERVICE_PATH " still has subkeys. The record is kept.\n");
    if (valid)
        printf("Run HOSTCTL kmdf unregister to finish cleanup.\n");
    else
        kmdfServiceSubkeyRemedies();
    error = ERROR_INVALID_DATA;
done:
    RegCloseKey(serviceKey);
    return error;
}

static LONG kmdfFrameworkRemoveValues(HKEY handle, int trace, FILETIME *written)
{
    unsigned i;
    DWORD type, number, bytes, children, values;
    LONG error;

    for (i = 0; i < sizeof(kmdfFrameworkNames) / sizeof(kmdfFrameworkNames[0]); ++i) {
        bytes = sizeof(number);
        error = RegQueryValueEx(handle, kmdfFrameworkNames[i], NULL, &type, (BYTE *)&number, &bytes);
        if (error == ERROR_FILE_NOT_FOUND) continue;
        if (error == ERROR_MORE_DATA ||
            (error == ERROR_SUCCESS && (type != REG_DWORD || bytes != sizeof(number))))
            return ERROR_INVALID_DATA;
        if (error != ERROR_SUCCESS) return error;
        error = RegDeleteValue(handle, kmdfFrameworkNames[i]);
        if (error != ERROR_SUCCESS && error != ERROR_FILE_NOT_FOUND) return error;
    }
    error = kmdfKeyInfo(handle, &children, &values, written);
    if (error == ERROR_SUCCESS && (values || children != (DWORD)trace))
        error = ERROR_INVALID_DATA;
    return error;
}

static LONG kmdfFramework(HKEY ledger, int command, int *pendingOut)
{
    const KMDF_KEY *service = &kmdfKeys[KMDF_SERVICE_KEY], *parameters = &kmdfKeys[KMDF_PARAMETERS_KEY];
    KMDF_RECORD serviceRecord, parametersRecord;
    HKEY serviceKey = NULL, parametersKey = NULL;
    FILETIME serviceWritten, parametersWritten;
    int pending, ownParameters, valid = 0, trace, status = command == HC_KMDF_STATUS;
    DWORD access;
    LONG error = kmdfOwnership(ledger, service, &serviceRecord);

    pending = error == ERROR_SUCCESS && serviceRecord.Operation == KMDF_FRAMEWORK_DELETE;
    if (pendingOut) *pendingOut = pending;
    if (error != ERROR_SUCCESS || !(serviceRecord.Prior.Flags & HC_KMDF_KEY_CREATED) ||
        (serviceRecord.Operation && !pending) ||
        (!pending && status)) return error;
    access = status || (!pending && command == HC_KMDF_REPAIR) ? KEY_READ : KEY_READ | KEY_WRITE;
    error = kmdfOwnership(ledger, parameters, &parametersRecord);
    if (error != ERROR_SUCCESS) return error;
    ownParameters = !!(parametersRecord.Prior.Flags & HC_KMDF_KEY_CREATED);
    if (parametersRecord.Operation) return pending ? ERROR_INVALID_DATA : ERROR_SUCCESS;
    if (pending && (serviceRecord.Index == KMDF_FRAMEWORK_DROP_PARAMETERS) == ownParameters)
        return ERROR_INVALID_DATA;

    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, service->Path, 0, access, &serviceKey);
    if (error == ERROR_FILE_NOT_FOUND) {
        serviceKey = NULL;
        error = ERROR_SUCCESS;
    }
    if (error == ERROR_SUCCESS && serviceKey) {
        error = RegOpenKeyEx(serviceKey, "Parameters", 0, access, &parametersKey);
        if (error == ERROR_FILE_NOT_FOUND) {
            parametersKey = NULL;
            error = ERROR_SUCCESS;
        }
    }
    if (error == ERROR_SUCCESS && serviceKey)
        error = kmdfFrameworkInspect(ledger, serviceKey, parametersKey, &serviceRecord,
                                     ownParameters, &serviceWritten, &parametersWritten, &valid, &trace);
    if (error != ERROR_SUCCESS || status || !valid) goto done;

    /* Remove our trace child through its own journal first when Parameters
     * is the framework's. As long as all three versions are still present,
     * an interruption of the trace removal needs only its ordinary intent. */
    if (!ownParameters && trace && (pending || command == HC_KMDF_UNREGISTER)) {
        error = kmdfUnregisterKey(ledger, &kmdfKeys[KMDF_TRACE_SERVICE]);
        if (error == ERROR_SUCCESS)
            error = kmdfFrameworkInspect(ledger, serviceKey, parametersKey, &serviceRecord,
                                         ownParameters, &serviceWritten, &parametersWritten, &valid, &trace);
        if (error != ERROR_SUCCESS || !valid || trace) {
            if (error == ERROR_SUCCESS) error = ERROR_INVALID_DATA;
            goto done;
        }
    }
    if (!pending && command != HC_KMDF_UNREGISTER) {
        KMDF_OWNERSHIP proof = ownParameters ? parametersRecord.Prior : serviceRecord.Prior;
        const FILETIME *written = ownParameters ? &parametersWritten : &serviceWritten;
        if (!kmdfSameWrite(&proof, written)) {
            proof.Written = *written;
            error = kmdfCheckpoint(ledger, ownParameters ? parameters : service, proof);
        }
        goto done;
    }
    if (!pending) {
        serviceRecord.Version = KMDF_LEDGER_VERSION;
        serviceRecord.Operation = KMDF_FRAMEWORK_DELETE;
        serviceRecord.Prior.Written = serviceWritten;
        serviceRecord.Index = ownParameters ? 0 : KMDF_FRAMEWORK_DROP_PARAMETERS;
        error = kmdfSave(ledger, service, &serviceRecord);
        if (error != ERROR_SUCCESS) goto done;
        pending = 1;
        if (pendingOut) *pendingOut = pending;
        error = kmdfFrameworkInspect(ledger, serviceKey, parametersKey, &serviceRecord,
                                     ownParameters, &serviceWritten, &parametersWritten, &valid, &trace);
        if (error != ERROR_SUCCESS || !valid || (!ownParameters && trace)) {
            if (error == ERROR_SUCCESS) error = ERROR_INVALID_DATA;
            goto done;
        }
    }
    if (parametersKey) {
        error = kmdfFrameworkRemoveValues(parametersKey, trace, &parametersWritten);
        if (error != ERROR_SUCCESS) goto done;
        if (!ownParameters) {
            RegCloseKey(parametersKey);
            parametersKey = NULL;
            error = RegDeleteKey(serviceKey, "Parameters");
            if (error != ERROR_SUCCESS && error != ERROR_FILE_NOT_FOUND) goto done;
        }
    }
    /* Checkpoint the dependent proof first, with the flushed intent still
     * present so either checkpoint can be retried after a stop. */
    error = kmdfFrameworkInspect(ledger, serviceKey, parametersKey, &serviceRecord,
                                 ownParameters, &serviceWritten, &parametersWritten, &valid, &trace);
    if (error != ERROR_SUCCESS || !valid) goto done;
    error = kmdfFlushSystem();
    if (error == ERROR_SUCCESS && ownParameters) {
        parametersRecord.Prior.Written = parametersWritten;
        error = kmdfCheckpoint(ledger, parameters, parametersRecord.Prior);
    }
    if (error == ERROR_SUCCESS) {
        serviceRecord.Prior.Written = serviceWritten;
        error = kmdfCheckpoint(ledger, service, serviceRecord.Prior);
    }
done:
    if (parametersKey) RegCloseKey(parametersKey);
    if (serviceKey) RegCloseKey(serviceKey);
    return error == ERROR_SUCCESS && pending && !valid ? ERROR_INVALID_DATA : error;
}

#define KMDF_FRAMEWORK_MASK ((1UL << KMDF_SERVICE_KEY) | (1UL << KMDF_PARAMETERS_KEY) | \
                             (1UL << KMDF_TRACE_SERVICE))

static void kmdfCleanupError(int command, unsigned index, LONG error)
{
    printf("HKLM\\%s: %s failed (%ld)\n", kmdfKeys[index].Path,
           command == HC_KMDF_REPAIR ? "repair" : "unregister", (long)error);
}

static unsigned long kmdfAncestors(unsigned index)
{
    const char *path = kmdfKeys[index].Path;
    unsigned long mask = 0;
    unsigned i;

    for (i = 0; i < sizeof(kmdfKeys) / sizeof(kmdfKeys[0]); ++i) {
        size_t length = strlen(kmdfKeys[i].Path);
        if (!strncmp(path, kmdfKeys[i].Path, length) && path[length] == '\\')
            mask |= 1UL << i;
    }
    return mask;
}

static void kmdfReportFrameworkError(int command, unsigned long skip, LONG error)
{
    unsigned i;

    for (i = 0; i < sizeof(kmdfKeys) / sizeof(kmdfKeys[0]); ++i)
        if ((KMDF_FRAMEWORK_MASK & ~skip) & (1UL << i))
            kmdfCleanupError(command, i, error);
}

static int kmdfCommand(int argc, char **argv, int command, HKEY ledger, unsigned long blocked,
                       unsigned long deferred, LONG error)
{
    int registration = command == HC_KMDF_REGISTER, status = command == HC_KMDF_STATUS;
    int loader = 0, library = 0, present, matches, i, frameworkPending, volatileParameters = 0;
    const char *missing;
    char system[MAX_PATH];
    HKEY newLedger = NULL, handle;
    DWORD length;
    unsigned j;
    int count = sizeof(kmdfKeys) / sizeof(kmdfKeys[0]);

    if (argc >= 4 && argc <= 6 && !stricmp(argv[2], "extract")) {
        const char *dest = NULL;
        char drivers[MAX_PATH];
        int force = 0, k;
        for (k = 4; k < argc; ++k) {
            if (!stricmp(argv[k], "/force")) force = 1;
            else if (argv[k][0] == '/') { dest = NULL; force = -1; break; }
            else if (!dest) dest = argv[k];
            else { dest = NULL; force = -1; }
        }
        if (force < 0) { printf("HOSTCTL kmdf extract SOURCE [DESTDIR] [/FORCE]\n"); return 2; }
        if (!dest) {
            length = GetSystemDirectory(drivers, MAX_PATH);
            if (!length || length >= MAX_PATH - sizeof("\\Drivers")) return fail("GetSystemDirectory");
            strcat(drivers, "\\Drivers");
            dest = drivers;
        }
        return WkwdfxWinExtract(argv[3], dest, force);
    }
    if (command == HC_KMDF_NO_LEDGER) {
        printf("HOSTCTL kmdf register 1 | status | unregister | repair | trace on|off | extract SOURCE [DESTDIR] [/FORCE]\n"
               "  repair shows the keys whose records no longer match and drops those records. Settings are left in place.\n");
        return 2;
    }
    if (registration || status) {
        length = GetSystemDirectory(system, MAX_PATH);
        if (!length || length >= MAX_PATH - sizeof("\\Drivers\\wdf01000.sys")) return fail("GetSystemDirectory");
        loader = kmdfFile(system, "wdfldr.sys");
        library = kmdfFile(system, "wdf01000.sys");
    }
    if (registration && (missing = HcKmdfMissingFile(loader, library)) != NULL) {
        printf("Missing %s\\Drivers\\%s\n", system, missing);
        return 1;
    }
    if (status) {
        printf("wdfldr.sys %s\nwdf01000.sys %s\n", loader ? "present" : "absent",
            library ? "present" : "absent");
        error = kmdfFramework(ledger, command, &frameworkPending);
        if (frameworkPending && (error == ERROR_SUCCESS || error == ERROR_INVALID_DATA)) {
            if (error == ERROR_INVALID_DATA)
                printf("Unproven KMDF ownership at HKLM\\%s, (framework version).\n", KMDF_SERVICE_PATH);
            printf("Pending KMDF change at HKLM\\%s, (framework version)%s.\n", KMDF_SERVICE_PATH,
                   error == ERROR_INVALID_DATA ? " (target changed)" : "");
            error = ERROR_SUCCESS;
        }
        for (i = 0; i < count && error == ERROR_SUCCESS; ++i) {
            const KMDF_KEY *key = &kmdfKeys[i];
            if (!frameworkPending || (i != KMDF_SERVICE_KEY && i != KMDF_PARAMETERS_KEY))
                error = kmdfStatusRecord(ledger, key);
            /* Parameters has no values of its own but a write-time proof: show it too. */
            if (error != ERROR_SUCCESS || (!key->Count && key != &kmdfKeys[KMDF_PARAMETERS_KEY])) continue;
            error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, key->Path, 0, KEY_READ, &handle);
            printf("%s%s\n", key->Path, error == ERROR_FILE_NOT_FOUND ? " is absent" : "");
            if (error == ERROR_FILE_NOT_FOUND) { error = ERROR_SUCCESS; continue; }
            if (error != ERROR_SUCCESS) break;
            for (j = 0; j < key->Count && error == ERROR_SUCCESS; ++j)
                error = kmdfRead(handle, &key->Values[j], &present, &matches, 1, 0);
            if (error == ERROR_SUCCESS) error = kmdfShowOwnership(ledger, key, handle);
            RegCloseKey(handle);
        }
    } else if (registration || command == HC_KMDF_TRACE) {
        if (registration) {
            for (i = 0; i < KMDF_PARAMETERS_KEY && error == ERROR_SUCCESS; ++i)
                if (kmdfKeys[i].Values == kmdfMapping || kmdfKeys[i].Values == kmdfService)
                    error = kmdfCheckRequired(ledger, &kmdfKeys[i], 1);
        } else {
            error = kmdfCheckRequired(ledger, &kmdfKeys[KMDF_SERVICE_KEY], 0);
            if (error != ERROR_SUCCESS)
                printf("KMDF trace requires an existing, valid Wdf01000 service. Check HOSTCTL kmdf status.\n");
        }
        if (error == ERROR_SUCCESS && !ledger) {
            error = RegCreateKeyEx(HKEY_LOCAL_MACHINE, KMDF_OWN_KEY, 0, NULL,
                                   REG_OPTION_NON_VOLATILE, KEY_READ | KEY_WRITE, NULL, &newLedger, NULL);
            ledger = newLedger;
        }
        if (registration) {
            for (i = 0; i < KMDF_PARAMETERS_KEY && error == ERROR_SUCCESS; ++i)
                error = kmdfRegisterKey(ledger, &kmdfKeys[i]);
            for (i = 0; i < KMDF_PARAMETERS_KEY && error == ERROR_SUCCESS; ++i)
                if (kmdfKeys[i].Values == kmdfMapping || kmdfKeys[i].Values == kmdfService)
                    error = kmdfCheckRequired(ledger, &kmdfKeys[i], 0);
        } else if (error == ERROR_SUCCESS) {
            error = kmdfTrace(ledger, !strcmp(argv[3], "on"), &volatileParameters);
        }
    } else if (ledger) {
        /* A failed child can still need its parent's contents and proof on
         * retry. Its ancestors come later, so defer them and keep walking. */
        LONG each;
        unsigned long completed = 0;
        for (i = count - 1; i >= 0; --i) {
            int reconciled = 0;

            if (blocked & (1UL << i)) continue;
            if (deferred & (1UL << i)) {
                printf("HKLM\\%s: %s deferred because a subkey failed\n", kmdfKeys[i].Path,
                       command == HC_KMDF_REPAIR ? "repair" : "unregister");
                continue;
            }
            each = command == HC_KMDF_REPAIR ? kmdfRepairKey(ledger, &kmdfKeys[i], &reconciled)
                                             : kmdfUnregisterKey(ledger, &kmdfKeys[i]);
            if (each != ERROR_SUCCESS) {
                kmdfCleanupError(command, i, each);
                deferred |= kmdfAncestors(i);
                if (error == ERROR_SUCCESS) error = each;
                continue;
            }
            completed |= 1UL << i;
            if (reconciled && (i == KMDF_TRACE_SERVICE || i == KMDF_PARAMETERS_KEY)) {
                /* The first inspection could not use a pending child as
                 * proof. Recheck before the walk judges its parent's time. */
                each = kmdfFramework(ledger, command, NULL);
                if (each != ERROR_SUCCESS && each != ERROR_INVALID_DATA) {
                    kmdfReportFrameworkError(command, blocked | completed, each);
                    blocked |= KMDF_FRAMEWORK_MASK;
                    if (error == ERROR_SUCCESS) error = each;
                }
            }
        }
    }
    if (newLedger) RegCloseKey(newLedger);
    if (volatileParameters && error == ERROR_CHILD_MUST_BE_VOLATILE) {
        printf("Cannot create HKLM\\" KMDF_PARAMETERS "\\Wdf (1021). "
               "The framework made Parameters a volatile key when it loaded. "
               "After a restart, turn tracing on before the framework loads and before any KMDF driver starts.\n");
        return ERROR_CHILD_MUST_BE_VOLATILE;
    }
    if (error == ERROR_SUCCESS) return 0;
    printf("KMDF registry operation failed (%ld)\n", error);
    return 1;
}

static int kmdfAcquireHost(HANDLE *host)
{
    DWORD operation = WH_KMDF_REGISTRY_ACQUIRE, got, error;
    HANDLE file = CreateFile("\\\\.\\WDMHOST", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             NULL, OPEN_EXISTING, 0, NULL);

    if (file == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return 1;
        printf("Cannot open WDMHOST for KMDF registry changes (%lu).\n", (unsigned long)error);
        return 0;
    }
    if (DeviceIoControl(file, WH_IOCTL_KMDF_REGISTRY, &operation, sizeof(operation),
                        NULL, 0, &got, NULL)) {
        *host = file;
        return 1;
    }
    error = GetLastError();
    CloseHandle(file);
    if (error == ERROR_BUSY || error == ERROR_SEM_TIMEOUT)
        printf("WDMHOST is busy loading a driver or holding KMDF registry access. Try again.\n");
    else if (error == ERROR_INVALID_FUNCTION || error == ERROR_NOT_SUPPORTED)
        printf("HOSTCTL and WDMHOST must come from the same build for KMDF registry changes.\n");
    else
        printf("Could not acquire WDMHOST KMDF registry access (%lu).\n", (unsigned long)error);
    return 0;
}

static int kmdf(int argc, char **argv)
{
    HANDLE mutex, host = INVALID_HANDLE_VALUE;
    HKEY ledger = NULL;
    DWORD wait;
    LONG error, first = ERROR_SUCCESS, frameworkError = ERROR_SUCCESS;
    int i, count = sizeof(kmdfKeys) / sizeof(kmdfKeys[0]);
    unsigned long blocked = 0, deferred = 0;
    int rc = 1, command = HcKmdfLedgerCommand(argc, argv), frameworkPending;

#ifndef HOSTCTL_KMDF_TEST
    int routeStatus = 0;
    if (argc >= 3 && hcSame(argv[2], "route")) return kmdfRouteCommand(argc, argv);
    if (command == HC_KMDF_STATUS) routeStatus = kmdfRouteStatus();
#endif
    if (command == HC_KMDF_NO_LEDGER)
        return kmdfCommand(argc, argv, command, NULL, 0, 0, ERROR_SUCCESS);

    error = kmdfCheckTable();
    if (error != ERROR_SUCCESS) {
        printf("KMDF registration contains a value too large for its journal.\n");
        return 1;
    }
    mutex = CreateMutex(NULL, FALSE, KMDF_REGISTRATION_MUTEX);
    if (!mutex) return fail("CreateMutex");
    wait = WaitForSingleObject(mutex, INFINITE);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        CloseHandle(mutex);
        return 1;
    }
    if (command != HC_KMDF_STATUS && !kmdfAcquireHost(&host)) goto done;
    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, KMDF_OWN_KEY, 0,
                         command == HC_KMDF_STATUS ? KEY_READ : KEY_READ | KEY_SET_VALUE, &ledger);
    if (error == ERROR_FILE_NOT_FOUND) {
        error = ERROR_SUCCESS;
    } else if (error == ERROR_SUCCESS && command == HC_KMDF_UNREGISTER) {
        /* Reconcile children first so a failure also protects their
         * ancestors during preflight. */
        for (i = count - 1; i >= 0; --i) {
            LONG each;

            if (deferred & (1UL << i)) continue;
            if (frameworkError != ERROR_SUCCESS && (KMDF_FRAMEWORK_MASK & (1UL << i))) continue;
            each = kmdfReconcile(ledger, &kmdfKeys[i], 1);
            if (each != ERROR_SUCCESS) {
                if (first == ERROR_SUCCESS) first = each;
                if ((KMDF_FRAMEWORK_MASK & (1UL << i)) && frameworkError == ERROR_SUCCESS)
                    frameworkError = each;
                blocked |= 1UL << i;
                deferred |= kmdfAncestors(i);
                kmdfCleanupError(command, i, each);
            }
        }
    } else if (error == ERROR_SUCCESS && command != HC_KMDF_STATUS && command != HC_KMDF_REPAIR) {
        for (i = 0; i < count && error == ERROR_SUCCESS; ++i)
            error = kmdfReconcile(ledger, &kmdfKeys[i], 0);
    }
    if (error == ERROR_SUCCESS && ledger && command != HC_KMDF_STATUS &&
        frameworkError == ERROR_SUCCESS) {
        error = kmdfFramework(ledger, command, &frameworkPending);
        if (error == ERROR_INVALID_DATA && frameworkPending) {
            printf("Pending KMDF framework deletion conflicts at HKLM\\" KMDF_SERVICE_PATH ". "
                   "The intent and ownership records are kept. Check HOSTCTL kmdf status. "
                   "Restore changed service values and remove extra values or subkeys. "
                   "Under Parameters, remove unexpected values or restore MajorVersion, MinorVersion and "
                   "BuildNumber to DWORDs. Keep only HOSTCTL's recorded Parameters\\Wdf subkey. "
                   "A changed service key write time can still keep the intent pending. "
                   "After checking the service with HOSTCTL kmdf status, you can give up ownership "
                   "of the service by manually deleting the Service value under "
                   "HKLM\\" KMDF_OWN_KEY ".\n");
        }
        if (command == HC_KMDF_UNREGISTER ||
            (command == HC_KMDF_REPAIR && (frameworkPending || error != ERROR_INVALID_DATA))) {
            frameworkError = error;
            error = ERROR_SUCCESS;
        } else if (command == HC_KMDF_REPAIR && error == ERROR_INVALID_DATA) {
            /* An unreadable ordinary record is handled by repair's key walk. */
            error = ERROR_SUCCESS;
        }
    }
    if (frameworkError != ERROR_SUCCESS) {
        if (first == ERROR_SUCCESS) first = frameworkError;
        kmdfReportFrameworkError(command, blocked | deferred, frameworkError);
        blocked |= KMDF_FRAMEWORK_MASK & ~deferred;
    }
    if (error == ERROR_SUCCESS)
        rc = kmdfCommand(argc, argv, command, ledger, blocked, deferred, first);
    else
        printf("Could not reconcile the KMDF registration ledger (%ld).\n", error);
    if (ledger) RegCloseKey(ledger);
done:
    if (host != INVALID_HANDLE_VALUE) {
        DWORD operation = WH_KMDF_REGISTRY_RELEASE, got;
        DeviceIoControl(host, WH_IOCTL_KMDF_REGISTRY, &operation, sizeof(operation),
                        NULL, 0, &got, NULL);
        /* Cleanup also releases the hold if the release request failed. */
        CloseHandle(host);
    }
    ReleaseMutex(mutex);
    CloseHandle(mutex);
#ifndef HOSTCTL_KMDF_TEST
    if (!rc) rc = routeStatus;
#endif
    return rc;
}

#ifndef HOSTCTL_KMDF_TEST
/* HOSTCTL svcload NAME: a demand-start kernel service for
 * \SystemRoot\System32\Drivers\NAME.SYS (created when absent), started
 * once. The KS file I/O probe's standalone KS.SYS leg loads WKKSION.SYS so
 * on NT 3.1-4.0, where no service tool ships. Exit 0 when it started. */
static int serviceLoad(const char *name)
{
    char image[MAX_PATH];
    SC_HANDLE scm, svc;
    DWORD error = 0;
    if (strlen(name) > 64) { printf("usage: HOSTCTL svcload NAME\n"); return 2; }
    if (HcHostServiceRefused(name, GetVersion())) {
        printf("svcload: " HC_HOST_SERVICE_REFUSAL);
        return 2;
    }
    sprintf(image, "\\SystemRoot\\System32\\Drivers\\%s.SYS", name);
    scm = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    if (!scm) return fail("OpenSCManager");
    svc = CreateService(scm, name, name, SERVICE_ALL_ACCESS, SERVICE_KERNEL_DRIVER, SERVICE_DEMAND_START,
                        SERVICE_ERROR_NORMAL, image, NULL, NULL, NULL, NULL, NULL);
    if (!svc && GetLastError() == ERROR_SERVICE_EXISTS) svc = OpenService(scm, name, SERVICE_ALL_ACCESS);
    if (!svc) { CloseServiceHandle(scm); return fail("CreateService"); }
    if (!StartService(svc, 0, NULL)) error = GetLastError();
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    printf("svcload %s (%s): %s %lu\n", name, image, error ? "StartService error" : "started", error);
    return error ? 1 : 0;
}

#include "hostctl_ndis6_scan_win.h"

static int ndis6Image(HcNdis6Action action, unsigned major, int win9x, int ini, char **argv)
{
    char path[512], image[MAX_PATH];
    HKEY key, service;
    const char *name;
    size_t parent;
    DWORD type = 0, bytes = sizeof(image);
    LONG result;
    if (!HcNdis6ImageKey(path, argv[3], major, win9x, ini, &name, &parent)) {
        printf("ndis6: an adapter service name or a four-digit Net instance is required\n");
        return 2;
    }
    if (action == HC_NDIS6_IMAGE && HcHostServiceRefused(argv[3], GetVersion())) {
        printf("ndis6 image: " HC_HOST_SERVICE_REFUSAL);
        return 2;
    }
    if (parent && action == HC_NDIS6_IMAGE) {
        path[parent] = 0;
        result = RegOpenKey(HKEY_LOCAL_MACHINE, path, &service);
        if (result == ERROR_SUCCESS) {
            result = RegCreateKey(service, path + parent + 1, &key);
            RegCloseKey(service);
        }
    } else result = RegOpenKey(HKEY_LOCAL_MACHINE, path, &key);
    if (result == ERROR_SUCCESS) {
        if (action == HC_NDIS6_IMAGE && !strcmp(name, "NTMPDriver")) {
            result = RegQueryValueEx(key, "DevLoader", NULL, &type, (BYTE *)image, &bytes);
            if (result != ERROR_SUCCESS || type != REG_SZ || bytes != sizeof("*WDMKIT") ||
                image[bytes - 1] != 0 || stricmp(image, "*WDMKIT")) {
                RegCloseKey(key);
                printf("ndis6 %s: select an adapter already configured for RDC WinWDM\n", argv[3]);
                return 1;
            }
            bytes = sizeof(image);
        }
        if (action == HC_NDIS6_IMAGE) {
            image[0] = 0;
            if (!win9x && major < 5) strcpy(image, "\\SystemRoot\\System32\\Drivers\\");
            if (strlen(image) + strlen(argv[4]) >= sizeof(image)) {
                RegCloseKey(key);
                return 2;
            }
            strcat(image, argv[4]);
            result = RegSetValueEx(key, name, 0, REG_SZ, (const BYTE *)image,
                (DWORD)strlen(image) + 1);
        }
        if (result == ERROR_SUCCESS)
            result = RegQueryValueEx(key, name, NULL, &type, (BYTE *)image, &bytes);
        RegCloseKey(key);
        if (result == ERROR_SUCCESS) {
            if (type == REG_SZ && bytes && bytes <= sizeof(image) &&
                image[bytes - 1] == 0 && strlen(image) + 1 == bytes) {
                printf("ndis6 %s: %s%s\n", argv[3], image,
                    action == HC_NDIS6_IMAGE ? " (from the next load)" : "");
                return 0;
            }
            result = ERROR_INVALID_DATA;
        }
        if (action == HC_NDIS6_IMAGE_STATUS && result == ERROR_FILE_NOT_FOUND) {
            printf("ndis6 %s: no vendor image configured\n", argv[3]);
            return 0;
        }
    }
    printf("ndis6 %s: could not access the vendor image setting, error %ld\n", argv[3], result);
    return 1;
}

static int ndis6(int argc, char **argv)
{
    unsigned long level = 0;
    HcNdis6Action action = HcNdis6Command(argc, argv, &level);
    DWORD os = GetVersion(), disabled = 0, cap = 0, type, bytes;
    unsigned major = os & 0xff, minor = (os >> 8) & 0xff;
    int win9x = (os & 0x80000000UL) != 0;
    int ini = win9x && major == 4 && minor == 0;
    int iniLevel = HcNdis6LevelIni(win9x);
    const char *path = HcNdis6Key(major, minor, win9x);
    HKEY key = NULL;
    LONG result;
    char text[32];
    if (argc == 4 && hcSame(argv[2], "settle-removed") && ndis6NetSystem(os)) {
        HANDLE transaction;
        int changed = ndis51TransactionTake(&transaction, 1);
        if (changed) return changed;
        changed = ndis6SettleRemoved(argv[3]);
        ndis51TransactionDrop(transaction);
        return changed;
    }
    if (action == HC_NDIS6_USAGE) {
        printf("usage: HOSTCTL ndis6 on|off|status\n"
               "       HOSTCTL ndis6 version 6.0|6.1|6.20|auto\n"
               "       HOSTCTL ndis6 image SERVICE|NNNN FILE.SYS\n"
               "       HOSTCTL ndis6 status SERVICE|NNNN\n"
               "       HOSTCTL ndis6 adopt [NNNN [PATH\\]VENDOR.SYS] (98 SE/Me)\n"
               "       HOSTCTL ndis6 release [NNNN] (98 SE/Me)\n"
               "       HOSTCTL ndis6 list (98 SE/Me)\n"
               "       HOSTCTL ndis6 settle-removed NNNN (98 SE/Me)\n");
        return 2;
    }
    if (action == HC_NDIS6_ADOPT_ALL || action == HC_NDIS6_RELEASE_ALL || action == HC_NDIS6_LIST) {
        /* Every Net instance, each through its own transaction (98 SE/Me). */
        HANDLE transaction;
        int changed, list = action == HC_NDIS6_LIST;
        if (!ndis6NetSystem(os)) {
            printf("ndis6: Net class adoption and release require Windows 98 SE or Me\n");
            return 2;
        }
        changed = ndis51TransactionTake(&transaction, 1);
        if (changed) return list ? 2 : changed;
        changed = ndis6ScanAll(action == HC_NDIS6_ADOPT_ALL ? 'a' : action == HC_NDIS6_RELEASE_ALL ? 'r' : 'l');
        ndis51TransactionDrop(transaction);
        return changed;
    }
    if (action == HC_NDIS6_ADOPT || action == HC_NDIS6_RELEASE ||
        (win9x && action == HC_NDIS6_IMAGE)) {
        HANDLE transaction;
        int changed;
        if (action != HC_NDIS6_IMAGE && !ndis6NetSystem(os)) {
            printf("ndis6: Net class adoption and release require Windows 98 SE or Me\n");
            return 2;
        }
        /* The kit's 9x removal scan and Route A take this same mutex. */
        changed = ndis51TransactionTake(&transaction, 1);
        if (changed) return changed;
        changed = action == HC_NDIS6_IMAGE ? ndis6Image(action, major, win9x, ini, argv) :
            action == HC_NDIS6_RELEASE ? ndis6Release(argv[3]) :
            ndis6Net(argv[3], argv[4], NULL, NULL, NULL);
        ndis51TransactionDrop(transaction);
        return changed;
    }
    if (action == HC_NDIS6_IMAGE || action == HC_NDIS6_IMAGE_STATUS)
        return ndis6Image(action, major, win9x, ini, argv);
    if ((action == HC_NDIS6_ON || action == HC_NDIS6_OFF) &&
        !HcNdis6SwitchApplies(major, minor, win9x)) {
        printf("ndis6: on and off apply to NT 3.1 to 4.0 and Windows 95 only\n");
        return 2;
    }
    if (action == HC_NDIS6_VERSION && iniLevel) {
        if (!WritePrivateProfileString("WINWDM", HC_NDIS6_LEVEL,
                level ? WkVerCapName(WKVC_NDIS, level) : NULL, "system.ini"))
            return fail("ndis6: write SYSTEM.INI");
        action = HC_NDIS6_STATUS;
    }
    if (action == HC_NDIS6_STATUS || ini || (!win9x && major < 5))
        result = RegOpenKey(HKEY_LOCAL_MACHINE, path, &key);
    else result = RegCreateKey(HKEY_LOCAL_MACHINE, path, &key);
    if (result != ERROR_SUCCESS && !(action == HC_NDIS6_STATUS && result == ERROR_FILE_NOT_FOUND))
        goto error;
    if (action == HC_NDIS6_ON || action == HC_NDIS6_OFF) {
        disabled = action == HC_NDIS6_OFF;
        result = RegSetValueEx(key, HC_NDIS6_DISABLED, 0, REG_DWORD,
            (const BYTE *)&disabled, sizeof(disabled));
        if (result != ERROR_SUCCESS) goto error;
    }
    if (action == HC_NDIS6_VERSION) {
        cap = (DWORD)level;
        result = cap ? RegSetValueEx(key, HC_NDIS6_LEVEL, 0, REG_DWORD,
            (const BYTE *)&cap, sizeof(cap)) : RegDeleteValue(key, HC_NDIS6_LEVEL);
        if (result != ERROR_SUCCESS && !(cap == 0 && result == ERROR_FILE_NOT_FOUND)) goto error;
    }
    if (key) {
        bytes = sizeof(disabled);
        result = RegQueryValueEx(key, HC_NDIS6_DISABLED, NULL, &type, (BYTE *)&disabled, &bytes);
        if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND && result != ERROR_MORE_DATA)
            goto error;
        if (result != ERROR_SUCCESS || type != REG_DWORD || bytes != sizeof(disabled)) disabled = 0;
        if (!iniLevel) {
            bytes = sizeof(cap);
            result = RegQueryValueEx(key, HC_NDIS6_LEVEL, NULL, &type, (BYTE *)&cap, &bytes);
            if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND && result != ERROR_MORE_DATA)
                goto error;
            if (result != ERROR_SUCCESS || type != REG_DWORD || bytes != sizeof(cap)) cap = 0;
        }
        RegCloseKey(key);
    }
    if (iniLevel && GetPrivateProfileString("WINWDM", HC_NDIS6_LEVEL, "", text,
            sizeof(text), "system.ini") < sizeof(text) - 1 &&
            WkVerCapParseText(WKVC_NDIS, text, &level)) cap = (DWORD)level;
    printf("ndis6: %s; NdisMaxLevel %s (settings apply at the next load)\n",
        disabled == 1 ? "disabled" : "enabled when installed",
        WkVerCapIsLevel(WKVC_NDIS, cap) ? WkVerCapName(WKVC_NDIS, cap) : "auto");
    return 0;

error:
    if (key) RegCloseKey(key);
    printf("ndis6: could not access the layer settings, error %ld\n", result);
    return 1;
}

static void probeKey(char *line, size_t capacity, const char *key, const char *subkey)
{
    typedef LONG (WINAPI *OpenKeyEx)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
    HMODULE advapi = GetModuleHandle("ADVAPI32.DLL");
    OpenKeyEx openKey = advapi ? (OpenKeyEx)GetProcAddress(advapi, "RegOpenKeyExA") : NULL;
    HKEY handle;
    FILETIME written;
    LONG opened = ERROR_PROC_NOT_FOUND, info = ERROR_PROC_NOT_FOUND;
    DWORD values = 0, subkeys = 0;

    if (openKey) opened = openKey(HKEY_LOCAL_MACHINE, subkey, 0, KEY_READ, &handle);
    if (opened == ERROR_SUCCESS) {
        info = kmdfKeyInfo(handle, &subkeys, &values, &written);
        RegCloseKey(handle);
    }
    HcProbeKeyLine(line, capacity, key, opened, info, values, subkeys);
}

static int probe(int argc, char **argv)
{
    const char *subkey;
    int kind = HcProbeArgs(argc, argv, &subkey);
    size_t capacity;
    char *line;

    if (kind == HC_PROBE_USAGE) {
        printf("usage: HOSTCTL probe key KEY | HOSTCTL probe file PATH\n");
        return 2;
    }
    if (kind == HC_PROBE_BAD_ROOT) {
        printf("HOSTCTL probe key requires HKLM\\... or HKEY_LOCAL_MACHINE\\...\n");
        return 2;
    }
    capacity = strlen(argv[3]) + HC_PROBE_LINE_OVERHEAD;
    line = (char *)malloc(capacity);
    if (!line) {
        printf("HOSTCTL probe could not allocate its output buffer\n");
        return 1;
    }

    if (kind == HC_PROBE_KEY) {
        probeKey(line, capacity, argv[3], subkey);
    } else {
        DWORD attributes = GetFileAttributes(argv[3]);
        DWORD error = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : 0;
        HcProbeFileLine(line, capacity, argv[3], attributes, error);
    }
    fputs(line, stdout);
    free(line);
    return 0;
}

static LONG listDebugFilter(HKEY key)
{
    static char name[16384];             /* Registry value names can be up to 16383 characters. */
    DWORD i, count = 0;
    for (i = 0; ; ++i) {
        DWORD chars = sizeof(name), bytes = sizeof(DWORD), type, mask;
        LONG result = RegEnumValue(key, i, name, &chars, NULL, &type, (BYTE *)&mask, &bytes);
        if (result == ERROR_NO_MORE_ITEMS) break;
        if (result == ERROR_MORE_DATA) continue;
        if (result != ERROR_SUCCESS) return result;
        if (type != REG_DWORD || bytes != sizeof(mask)) continue;
        printf("%s 0x%08lX\n", name, mask);
        ++count;
    }
    if (!count) printf("No debug print masks are set.\n");
    return ERROR_SUCCESS;
}

static int usage(void)
{
    ndis95Usage();
    printf("HOSTCTL ndis6 on|off|status|version|image|adopt|release|list\n");
    ndis51Usage();
    printf("HOSTCTL wdm120 adopt SERVICE\n"
           "HOSTCTL wdm120 release SERVICE\n"
           "HOSTCTL wdm120 inuse\n"
           "HOSTCTL probe key KEY\n"
           "HOSTCTL probe file PATH\n"
           "HOSTCTL install NAME SYSFILE [/inf INF ...] [/quirks N] [HWID ...] [/parse]\n"
           "  /parse      list INF settings and hardware IDs without installing\n"
           "HOSTCTL remove|start|boot|log|list|play|record|wave|selftest|usb|usbtest|kstest|midi\n"
           "HOSTCTL midi install|remove | midi [reference]\n"
           "HOSTCTL kmdf register 1 | status | unregister | repair | trace on|off | extract SOURCE [DESTDIR] [/FORCE]\n"
           "HOSTCTL kmdf route own|microsoft\n"
           "HOSTCTL host register|unregister   the host's service alone, without a driver\n"
           "HOSTCTL debugfilter\n"
           "HOSTCTL debugfilter NAME MASK\n"
           "HOSTCTL debugfilter NAME /delete\n"
           "HOSTCTL controllers [/machine]\n"
           "HOSTCTL tree | eject N | restart N | rescan [N] | log /saved\n"
           "  tree        the host's device tree; N is a node number it prints\n"
           "  eject N     remove node N; restart N: stop and start it again\n"
           "              (N may be a device ID as the tree prints it)\n"
           "  rescan [N]  enumerate node N's children again, or every node's\n"
           "  log /saved  the log the host saved at its last shutdown\n"
           "  log events [save FILE] | log level N\n"
           "  log collect FILE  save a diagnostic report\n"
           "HOSTCTL busctl add N | del N | stat | fail   WKBUS.SYS's test children\n"
           "HOSTCTL busctl watch N | veto N | custom N | async N | refuse N   their target notification\n"
           "HOSTCTL hold PATH SECONDS   keep PATH open that long\n"
           "HOSTCTL svcload NAME   create and start the kernel service NAME (System32\\Drivers\\NAME.SYS)\n"
           "HOSTCTL usbtest [wkhcf|wkksio]   a test driver's result text\n"
           "HOSTCTL level [NAME 1.0|1.05|1.10|1.20|6.00|auto]   the WDM level each image is told, or a driver's setting\n"
           "HOSTCTL etwlog on|off        log hosted ETW writes from the next host start\n"
           "HOSTCTL wdm120 [on|off|600]   configure the WDM level for hosted or adopted drivers\n"
           "HOSTCTL maxlevel [wdm 1.0|1.05|1.10|1.20|auto | ndis 5.0|5.1|6.0|6.1|6.20|auto]   the maximum WDM or NDIS level reported\n");
    return 2;
}

static int debugFilter(int argc, char **argv)
{
    HKEY key;
    LONG result;
    const char *name = NULL;
    unsigned long mask = 0;
    int remove = 0, absent = 0;

    if (argc != 2) {
        if (argc != 4 || !(name = HcDebugFilterName(argv[2]))) return usage();
        remove = hcSame(argv[3], "/delete");
        if (!remove && !HcDebugFilterMask(argv[3], &mask)) return usage();
    }
    if (name && !remove)
        result = RegCreateKeyEx(HKEY_LOCAL_MACHINE, WK_DEBUG_FILTER_KEY, 0, NULL,
                                REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &key, NULL);
    else
        result = RegOpenKey(HKEY_LOCAL_MACHINE, WK_DEBUG_FILTER_KEY, &key);

    if (result == ERROR_SUCCESS) {
        if (!name) result = listDebugFilter(key);
        else if (remove) result = RegDeleteValue(key, name);
        else result = RegSetValueEx(key, name, 0, REG_DWORD, (const BYTE *)&mask, sizeof(mask));
        RegCloseKey(key);
    } else if (!name && result == ERROR_FILE_NOT_FOUND) {
        printf("No debug print masks are set.\n");
        result = ERROR_SUCCESS;
    }
    if (remove && result == ERROR_FILE_NOT_FOUND) {
        absent = 1;
        result = ERROR_SUCCESS;
    }
    if (result != ERROR_SUCCESS) {
        printf("debugfilter failed, error %ld\n", result);
        return 1;
    }
    if (name && remove && absent) printf("Debug print mask %s is absent from the registry.\n", name);
    else if (name && remove) printf("Debug print mask %s deleted from the registry.\n", name);
    else if (name) printf("Debug print mask %s set to 0x%08lX in the registry.\n", name, mask);
    if (name) printf("RDC WinWDM reads these values when it starts; a copy already running keeps the masks it read.\n");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) return usage();
    if (!stricmp(argv[1], "debugfilter")) return debugFilter(argc, argv);
    if (!stricmp(argv[1], "kmdf")) return kmdf(argc, argv);
    if (!stricmp(argv[1], "ndis6")) return ndis6(argc, argv);
    if (!stricmp(argv[1], "ndis95")) return ndis95(argc, argv);
    if (!stricmp(argv[1], "ndis51")) return ndis51(argc, argv);
    if (!stricmp(argv[1], "probe")) return probe(argc, argv);
    if (!stricmp(argv[1], "install")) return install(argc, argv);
    if (!stricmp(argv[1], "host") && argc > 2 && !stricmp(argv[2], "register")) return hostRegister(argc, argv);
    if (!stricmp(argv[1], "host") && argc > 2 && !stricmp(argv[2], "unregister")) return hostUnregister(argc, argv);
    if (!stricmp(argv[1], "remove") && argc > 2) return removeDriver(argv[2]);
    if (!stricmp(argv[1], "start")) return startHost();
    if (!stricmp(argv[1], "boot")) return setBoot(!(argc > 2 && !stricmp(argv[2], "auto")));
    if (!stricmp(argv[1], "log") && argc > 2 && !stricmp(argv[2], "/saved")) return hostText(WH_IOCTL_SAVEDLOG, "saved log");
    if (!stricmp(argv[1], "log") && argc > 2 &&
        (!stricmp(argv[2], "events") || !stricmp(argv[2], "level"))) return eventCommand(argc, argv);
    if (!stricmp(argv[1], "log") && argc > 2 && !stricmp(argv[2], "collect"))
        return HcCollectCommand(argc, argv);
    if (!stricmp(argv[1], "log")) { printLog(); return 0; }
    if (!stricmp(argv[1], "tree")) return hostText(WH_IOCTL_TREE, "tree");
    if (!stricmp(argv[1], "controllers")) return hostControllers(argc, argv);
    if (!stricmp(argv[1], "level") && argc > 3) return setLevel(argv[2], argv[3]);
    if (!stricmp(argv[1], "level")) return hostText(WH_IOCTL_LEVELS, "level");
    if (!stricmp(argv[1], "wdm120")) return wdm120(argc, argv);
    if (!stricmp(argv[1], "etwlog")) return etwLogOption(argc, argv);
    if (!stricmp(argv[1], "maxlevel")) return maxLevel(argc, argv);
    /* Reject a failed device-ID lookup before submitting a node request; the
     * node is resolved once and that value is the one submitted. */
    if ((!stricmp(argv[1], "eject") || !stricmp(argv[1], "restart")) && argc > 2) {
        ULONG node = nodeArg(argv[2]);
        if (node == ~0UL) return 1;
        return !stricmp(argv[1], "eject") ? hostNode(WH_IOCTL_REMOVE, "eject", node)
                                          : hostNode(WH_IOCTL_RESTART, "restart", node);
    }
    if (!stricmp(argv[1], "rescan"))
        return hostNode(WH_IOCTL_RESCAN, "rescan", argc > 2 ? strtoul(argv[2], NULL, 10) : WH_ALL_NODES);
    if (!stricmp(argv[1], "hold") && argc > 3) return holdOpen(argv[2], strtoul(argv[3], NULL, 10));
    if (!stricmp(argv[1], "svcload") && argc > 2) return serviceLoad(argv[2]);
    if (!stricmp(argv[1], "busctl") && argc > 2)
        return busControl(argv[2], argc > 3 ? strtoul(argv[3], NULL, 10) : 0);
    if (!stricmp(argv[1], "list")) { char p[260]; findInterface(NULL, p, 1); return 0; }
    if (!stricmp(argv[1], "play"))
        return play(argc > 2 ? atoi(argv[2]) : 3, argc > 3 ? argv[3] : "Wave", argc > 4 ? (ULONG)atol(argv[4]) : 48000);
    if (!stricmp(argv[1], "record"))
        return record(argc > 2 ? atoi(argv[2]) : 3, argc > 3 ? argv[3] : "Wave", argc > 4 ? (ULONG)atol(argv[4]) : 48000,
                      argc > 5 ? argv[5] : NULL);
    if (!stricmp(argv[1], "wave") && argc > 2) return waveDriver(argv[2]);
    if (!stricmp(argv[1], "selftest")) {
        HANDLE h = openHost(GENERIC_READ);
        DWORD failures = 1, got = 0;
        if (h == INVALID_HANDLE_VALUE) return fail("open WDMHOST");
        if (!DeviceIoControl(h, WH_IOCTL_SELFTEST, NULL, 0, &failures, 4, &got, NULL)) failures = 1;
        CloseHandle(h);
        printLog();
        printf("selftest: %lu failure(s)\n", failures);
        return failures ? 1 : 0;
    }
    if (!stricmp(argv[1], "usb")) {
        HANDLE h = openHost(GENERIC_READ);
        static WH_USB_DEVICE list[16];
        DWORD got = 0, i;
        if (h == INVALID_HANDLE_VALUE) return fail("open WDMHOST");
        if (!DeviceIoControl(h, WH_IOCTL_USB, NULL, 0, list, sizeof(list), &got, NULL)) got = 0;
        CloseHandle(h);
        printf("USB devices through WINUSB: %lu\n", got / sizeof(WH_USB_DEVICE));
        for (i = 0; i < got / sizeof(WH_USB_DEVICE); ++i) {
            WH_USB_DEVICE *d = &list[i];
            printf("  %lu: %04X:%04X class %02X/%02X/%02X speed %u, %u interface(s), \"%s\"\n", d->Id, d->Vid, d->Pid,
                   d->Class, d->SubClass, d->Protocol, d->Speed, d->NumInterfaces, d->Product);
            printf("     device descriptor via bridge: status %u, bcdUSB %X, ep0 %u bytes, %u configuration(s); GET_STATUS %lX%s%s\n",
                   d->DescriptorStatus, d->BcdUsb, d->MaxPacket0, d->Configurations, d->DeviceStatus,
                   d->Match[0] ? "; INF match: " : "", d->Match);
        }
        printLog();
        return got ? 0 : 1;
    }
    if (!stricmp(argv[1], "usbtest")) {                 /* the result text of WKUSBT.SYS */
        static char text[4096];
        HANDLE h = INVALID_HANDLE_VALUE;
        DWORD got = 0, tries;
        for (tries = 0; tries < 30 && h == INVALID_HANDLE_VALUE; ++tries) {
            h = CreateFile(argc > 2 && !stricmp(argv[2], "wkhcf") ? "\\\\.\\WKHCF" :
                           argc > 2 && !stricmp(argv[2], "wkksio") ? "\\\\.\\WKKSIO" : "\\\\.\\WKUSBT",
                           GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
            if (h == INVALID_HANDLE_VALUE) Sleep(1000);
        }
        if (h == INVALID_HANDLE_VALUE) { printLog(); return fail("open WKUSBT"); }
        for (tries = 0; tries < 30; ++tries) {
            if (DeviceIoControl(h, 0x222000, NULL, 0, text, sizeof(text) - 1, &got, NULL)) break;
            Sleep(1000);
        }
        CloseHandle(h);
        text[got] = 0;
        printf("%s", text);
        printLog();
        return strstr(text, "RESULT PASS") ? 0 : 1;
    }
    if (!stricmp(argv[1], "midi")) {
        if (argc > 2 && !stricmp(argv[2], "install")) return midiDriver(0);
        if (argc > 2 && !stricmp(argv[2], "remove")) return midiDriver(1);
        return miditest(argc > 2 ? argv[2] : "Uart");
    }
    if (!stricmp(argv[1], "kstest")) return kstest(argc > 2 ? argv[2] : "Wave", argc > 3 ? (ULONG)atol(argv[3]) : 48000);
    printf("unknown command %s\n", argv[1]);
    return usage();
}
#endif
