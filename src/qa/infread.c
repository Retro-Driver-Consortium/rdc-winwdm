/*
 * INFREAD.EXE: the parse-only reading of RDC INF Converter's output
 * on Windows 2000 and XP (design record 0111, section 12). Windows' own
 * INF reader, SetupAPI, lists what it would install from one INF, with no
 * device and no driver loaded:
 *
 *     INFREAD <inf path>
 *
 * prints the INF's class and class GUID, then the class driver list built
 * from that INF alone on an empty device information set (the system's
 * own models selection), and for each driver its actual install section
 * and the files a copy of that section would copy, read from a file queue
 * that is closed and never committed. Exit 0 when at least one driver is
 * listed, 1 when none, 2 on an error.
 *
 * SetupAPI is looked up at run time from setupapi.dll, so the image
 * imports only from kernel32. A QA program; not in the kit.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <setupapi.h>
#include "wkrt.h"

#ifndef SPQ_SCAN_USE_CALLBACKEX
#define SPQ_SCAN_USE_CALLBACKEX 0x00000008L
#endif
#ifndef SPFILENOTIFY_QUEUESCAN_EX
#define SPFILENOTIFY_QUEUESCAN_EX 0x00000018L
#endif

typedef BOOL (WINAPI *GetInfClassFn)(PCSTR, LPGUID, PSTR, DWORD, PDWORD);
typedef HDEVINFO (WINAPI *CreateListFn)(const GUID *, HWND);
typedef BOOL (WINAPI *DestroyListFn)(HDEVINFO);
typedef BOOL (WINAPI *InstallParamsFn)(HDEVINFO, PSP_DEVINFO_DATA, PSP_DEVINSTALL_PARAMS_A);
typedef BOOL (WINAPI *BuildDriversFn)(HDEVINFO, PSP_DEVINFO_DATA, DWORD);
typedef BOOL (WINAPI *DestroyDriversFn)(HDEVINFO, PSP_DEVINFO_DATA, DWORD);
typedef BOOL (WINAPI *EnumDriverFn)(HDEVINFO, PSP_DEVINFO_DATA, DWORD, DWORD, SP_DRVINFO_DATA_V2_A *);
typedef BOOL (WINAPI *DriverDetailFn)(HDEVINFO, PSP_DEVINFO_DATA, SP_DRVINFO_DATA_V2_A *,
                                      PSP_DRVINFO_DETAIL_DATA_A, DWORD, PDWORD);
typedef HINF (WINAPI *OpenInfFn)(PCSTR, PCSTR, DWORD, PUINT);
typedef BOOL (WINAPI *AppendInfFn)(PCSTR, HINF, PUINT);
typedef void (WINAPI *CloseInfFn)(HINF);
typedef BOOL (WINAPI *ActualSectionFn)(HINF, PCSTR, PSTR, DWORD, PDWORD, PSTR *);
typedef HSPFILEQ (WINAPI *OpenQueueFn)(void);
typedef BOOL (WINAPI *CloseQueueFn)(HSPFILEQ);
typedef BOOL (WINAPI *InstallFilesFn)(HINF, HINF, HSPFILEQ, PCSTR, PCSTR, UINT);
typedef BOOL (WINAPI *ScanQueueFn)(HSPFILEQ, DWORD, HWND, PSP_FILE_CALLBACK_A, PVOID, PDWORD);

static struct {
    GetInfClassFn get_class;
    CreateListFn create_list;
    DestroyListFn destroy_list;
    InstallParamsFn get_params, set_params;
    BuildDriversFn build_drivers;
    DestroyDriversFn destroy_drivers;
    EnumDriverFn enum_driver;
    DriverDetailFn driver_detail;
    OpenInfFn open_inf;
    AppendInfFn append_inf;
    CloseInfFn close_inf;
    ActualSectionFn actual_section;
    OpenQueueFn open_queue;
    CloseQueueFn close_queue;
    InstallFilesFn install_files;
    ScanQueueFn scan_queue;
} api;

static int load(void)
{
    HMODULE m = LoadLibraryA("setupapi.dll");
    if (!m)
        return 0;
#define GET(field, type, name) if (!(api.field = (type)GetProcAddress(m, name))) return 0
    GET(get_class, GetInfClassFn, "SetupDiGetINFClassA");
    GET(create_list, CreateListFn, "SetupDiCreateDeviceInfoList");
    GET(destroy_list, DestroyListFn, "SetupDiDestroyDeviceInfoList");
    GET(get_params, InstallParamsFn, "SetupDiGetDeviceInstallParamsA");
    GET(set_params, InstallParamsFn, "SetupDiSetDeviceInstallParamsA");
    GET(build_drivers, BuildDriversFn, "SetupDiBuildDriverInfoList");
    GET(destroy_drivers, DestroyDriversFn, "SetupDiDestroyDriverInfoList");
    GET(enum_driver, EnumDriverFn, "SetupDiEnumDriverInfoA");
    GET(driver_detail, DriverDetailFn, "SetupDiGetDriverInfoDetailA");
    GET(open_inf, OpenInfFn, "SetupOpenInfFileA");
    GET(append_inf, AppendInfFn, "SetupOpenAppendInfFileA");
    GET(close_inf, CloseInfFn, "SetupCloseInfFile");
    GET(actual_section, ActualSectionFn, "SetupDiGetActualSectionToInstallA");
    GET(open_queue, OpenQueueFn, "SetupOpenFileQueue");
    GET(close_queue, CloseQueueFn, "SetupCloseFileQueue");
    GET(install_files, InstallFilesFn, "SetupInstallFilesFromInfSectionA");
    GET(scan_queue, ScanQueueFn, "SetupScanFileQueueA");
#undef GET
    return 1;
}

static void print_guid(const GUID *g)
{
    printf("{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
           (unsigned long)g->Data1, g->Data2, g->Data3, g->Data4[0], g->Data4[1],
           g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6], g->Data4[7]);
}

static unsigned queued;

static UINT CALLBACK scan(PVOID context, UINT note, UINT_PTR param1, UINT_PTR param2)
{
    const FILEPATHS_A *paths;
    (void)context;
    (void)param2;
    if (note == SPFILENOTIFY_QUEUESCAN_EX) {
        paths = (const FILEPATHS_A *)param1;
        printf("    copy: %s <- %s\n", paths->Target ? paths->Target : "",
               paths->Source ? paths->Source : "");
        ++queued;
    } else if (note == SPFILENOTIFY_QUEUESCAN) {
        printf("    copy: %s\n", (const char *)param1);
        ++queued;
    }
    return NO_ERROR;
}

static void print_ids(const char *list, DWORD count)
{
    const char *p = list, *end = list + count;
    while (p < end && *p) {
        printf(" %s", p);
        p += strlen(p) + 1;
    }
}

static int list_files(HINF hinf, const char *section, const char *root)
{
    HSPFILEQ queue = api.open_queue();
    DWORD result = 0;
    int ok;
    if (queue == INVALID_HANDLE_VALUE) {
        printf("    error: SetupOpenFileQueue failed (%lu)\n", (unsigned long)GetLastError());
        return 0;
    }
    if (!api.install_files(hinf, NULL, queue, section, root, SP_COPY_NEWER)) {
        printf("    error: SetupInstallFilesFromInfSection failed (%lu)\n", (unsigned long)GetLastError());
        api.close_queue(queue);
        return 0;
    }
    queued = 0;
    ok = api.scan_queue(queue, SPQ_SCAN_USE_CALLBACKEX, NULL, scan, NULL, &result);
    if (!ok)
        ok = api.scan_queue(queue, SPQ_SCAN_USE_CALLBACK, NULL, scan, NULL, &result);
    if (!ok)
        printf("    error: SetupScanFileQueue failed (%lu)\n", (unsigned long)GetLastError());
    else
        printf("    files queued: %u\n", queued);
    /* Never committed. */
    api.close_queue(queue);
    return ok;
}

int main(int argc, char **argv)
{
    char path[MAX_PATH + 1], root[MAX_PATH + 1], name[256], actual[256], *part;
    GUID guid, none;
    HDEVINFO set;
    HINF hinf;
    SP_DEVINSTALL_PARAMS_A params;
    SP_DRVINFO_DATA_V2_A drv;
    SP_DRVINFO_DETAIL_DATA_A *detail;
    DWORD need, i, n, detail_size = 16384;
    UINT line;
    int errors = 0, drivers = 0, null_class, ok;
    if (argc != 2) {
        printf("Usage: INFREAD <inf path>\n");
        return 2;
    }
    n = GetFullPathNameA(argv[1], sizeof(path), path, &part);
    if (!n || n >= sizeof(path) || !part) {
        printf("error: bad path %s\n", argv[1]);
        return 2;
    }
    strcpy(root, path);
    root[part - path] = 0;
    if (part - path > 3)
        root[part - path - 1] = 0;
    if (!load()) {
        printf("error: SetupAPI (setupapi.dll) is not available\n");
        return 2;
    }
    printf("INF: %s\n", path);
    if (!api.get_class(path, &guid, name, sizeof(name), NULL)) {
        printf("error: SetupDiGetINFClass failed (%lu)\n", (unsigned long)GetLastError());
        return 2;
    }
    printf("Class: %s ", name);
    print_guid(&guid);
    printf("\n");
    memset(&none, 0, sizeof(none));
    null_class = !memcmp(&guid, &none, sizeof(guid));
    hinf = api.open_inf(path, NULL, INF_STYLE_WIN4, &line);
    if (hinf == INVALID_HANDLE_VALUE) {
        printf("error: SetupOpenInfFile failed (%lu), line %u\n", (unsigned long)GetLastError(), line);
        return 2;
    }
    api.append_inf(NULL, hinf, NULL);
    set = api.create_list(null_class ? NULL : &guid, NULL);
    if (set == INVALID_HANDLE_VALUE) {
        printf("error: SetupDiCreateDeviceInfoList failed (%lu)\n", (unsigned long)GetLastError());
        api.close_inf(hinf);
        return 2;
    }
    memset(&params, 0, sizeof(params));
    params.cbSize = sizeof(params);
    if (!api.get_params(set, NULL, &params)) {
        printf("error: SetupDiGetDeviceInstallParams failed (%lu)\n", (unsigned long)GetLastError());
        errors = 1;
    } else {
        params.Flags |= DI_ENUMSINGLEINF;
        params.FlagsEx |= DI_FLAGSEX_ALLOWEXCLUDEDDRVS;
        if (strlen(path) >= sizeof(params.DriverPath)) {
            printf("error: the INF path is too long\n");
            errors = 1;
        } else
            strcpy(params.DriverPath, path);
        if (!errors && !api.set_params(set, NULL, &params)) {
            printf("error: SetupDiSetDeviceInstallParams failed (%lu)\n", (unsigned long)GetLastError());
            errors = 1;
        }
    }
    if (!errors && !api.build_drivers(set, NULL, SPDIT_CLASSDRIVER)) {
        printf("error: SetupDiBuildDriverInfoList failed (%lu)\n", (unsigned long)GetLastError());
        errors = 1;
    }
    detail = malloc(detail_size);
    if (!detail)
        errors = 1;
    for (i = 0; !errors; ++i) {
        memset(&drv, 0, sizeof(drv));
        drv.cbSize = sizeof(drv);
        if (!api.enum_driver(set, NULL, SPDIT_CLASSDRIVER, i, &drv)) {
            if (GetLastError() != ERROR_NO_MORE_ITEMS) {
                printf("error: SetupDiEnumDriverInfo failed (%lu)\n", (unsigned long)GetLastError());
                errors = 1;
            }
            break;
        }
        ++drivers;
        printf("Driver %lu: %s\n", (unsigned long)i, drv.Description);
        printf("  Manufacturer: %s\n", drv.MfgName);
        printf("  Provider: %s\n", drv.ProviderName);
        memset(detail, 0, detail_size);
        detail->cbSize = sizeof(*detail);
        need = 0;
        ok = api.driver_detail(set, NULL, &drv, detail, detail_size, &need);
        if (!ok && GetLastError() == ERROR_INSUFFICIENT_BUFFER && need > detail_size) {
            /* The ID list did not fit: take the size SetupAPI asked for and read again. */
            void *bigger = malloc(need);     /* the run time has no realloc */
            if (bigger) {
                free(detail);
                detail = bigger;
                detail_size = need;
                memset(detail, 0, detail_size);
                detail->cbSize = sizeof(*detail);
                ok = api.driver_detail(set, NULL, &drv, detail, detail_size, &need);
            }
        }
        if (!ok && GetLastError() == ERROR_INSUFFICIENT_BUFFER)
            ok = 1;     /* the fixed part is filled; only the ID list is cut */
        if (!ok) {
            printf("  error: SetupDiGetDriverInfoDetail failed (%lu)\n", (unsigned long)GetLastError());
            errors = 1;
            continue;
        }
        printf("  Description: %s\n", detail->DrvDescription);
        printf("  INF: %s\n", detail->InfFileName);
        printf("  Section: %s\n", detail->SectionName);
        printf("  Hardware ID:");
        /* The hardware ID, then from CompatIDsOffset the compatible IDs. */
        if (detail->HardwareID[0])
            printf(" %s", detail->HardwareID);
        printf("\n  Compatible IDs:");
        if (detail->CompatIDsLength && detail->CompatIDsOffset &&
            detail->CompatIDsOffset + detail->CompatIDsLength <=
                (detail_size - (DWORD)((char *)detail->HardwareID - (char *)detail)))
            print_ids(detail->HardwareID + detail->CompatIDsOffset, detail->CompatIDsLength);
        printf("\n");
        if (!api.actual_section(hinf, detail->SectionName, actual, sizeof(actual), NULL, NULL)) {
            printf("  error: SetupDiGetActualSectionToInstall failed (%lu)\n", (unsigned long)GetLastError());
            errors = 1;
            continue;
        }
        printf("  Install section: %s\n", actual);
        if (!list_files(hinf, actual, root))
            errors = 1;
    }
    printf("Drivers: %d\n", drivers);
    free(detail);
    api.destroy_drivers(set, NULL, SPDIT_CLASSDRIVER);
    api.destroy_list(set);
    api.close_inf(hinf);
    return errors ? 2 : drivers ? 0 : 1;
}
