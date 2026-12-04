/* Hosted probes for the NT loader readings in task 4.6-R.
 * The Windows 2000 DDK's ntddk.h supplies the x86 shared-page layout and
 * device property declarations. The USBD signatures are those used by
 * kernel/usbd_legacy.c (design record 0024, section 3.6).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

#if defined(WK_PROBE_CLASS)
static VOID property(PDEVICE_OBJECT pdo, DEVICE_REGISTRY_PROPERTY kind, PCSTR label)
{
    WCHAR wide[80];
    CHAR text[80];
    ULONG bytes = 0, i;
    NTSTATUS status = IoGetDeviceProperty(pdo, kind, sizeof(wide), wide, &bytes);

    if (NT_SUCCESS(status) && bytes >= sizeof(WCHAR) && bytes <= sizeof(wide) &&
        bytes % sizeof(WCHAR) == 0 && wide[bytes / sizeof(WCHAR) - 1] == 0) {
        for (i = 0; i < bytes / sizeof(WCHAR); ++i)
            text[i] = wide[i] <= 0x7f ? (CHAR)wide[i] : '?';
        DbgPrint("WKCLASS: %s %s\n", label, text);
    } else {
        DbgPrint("WKCLASS: %s failed %08lx (%lu bytes)\n", label, status, bytes);
    }
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    (void)driver;
    property(pdo, DevicePropertyClassName, "Class");
    property(pdo, DevicePropertyClassGuid, "ClassGuid");
    /* The probe observes the PDO and leaves the stack unmodified. */
    return STATUS_NOT_SUPPORTED;
}
#elif defined(WK_PROBE_USBD)
__declspec(dllimport) ULONG NTAPI USBD_CalculateUsbBandwidth(ULONG, UCHAR, BOOLEAN);
__declspec(dllimport) VOID NTAPI USBD_Debug_LogEntry(CHAR *, ULONG, ULONG, ULONG);
#elif defined(WK_PROBE_MISSING)
__declspec(dllimport) VOID __cdecl WkMissingProbe(VOID);
#endif

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)driver;
    (void)path;
#if defined(WK_PROBE_CLASS)
    driver->DriverExtension->AddDevice = addDevice;
#elif defined(WK_PROBE_USBD)
    {
        CHAR tag[] = "WKUB";
        /* Full-speed interrupt endpoint, 8 bytes, per usbd_legacy_test.c. */
        ULONG bandwidth = USBD_CalculateUsbBandwidth(8, 3, FALSE);
        USBD_Debug_LogEntry(tag, bandwidth, 2, 3);
        DbgPrint("WKUSBD: bandwidth %lu; debug call returned\n", bandwidth);
    }
#elif defined(WK_PROBE_MISSING)
    WkMissingProbe();
    DbgPrint("WKMISS: unexpected DriverEntry\n");
#elif defined(WK_PROBE_STOP)
    if (!IoIsWdmVersionAvailable(1, 0x10)) {
        LARGE_INTEGER delay;
        delay.QuadPart = -900000000;
        /* The rig powers off here, after the host has flushed its mark. */
        DbgPrint("WKSTOP: interrupt start now\n");
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
        DbgPrint("WKSTOP: interruption missed\n");
    } else {
        DbgPrint("WKSTOP: override bypassed\n");
    }
#else
    {
        volatile const KUSER_SHARED_DATA *shared = SharedUserData;
        ULONG major = 0, minor = 0;
        PsGetVersion(&major, &minor, NULL, NULL);
        /* On NT 3.x the later layout offsets are only raw readings. */
        DbgPrint("WKSHARE: shared %lu.%lu, PsGetVersion %lu.%lu\n",
                 shared->NtMajorVersion, shared->NtMinorVersion, major, minor);
    }
#endif
    return STATUS_SUCCESS;
}
