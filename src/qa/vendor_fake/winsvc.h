/* The service declarations of qa/vendor_fake/windows.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define SC_MANAGER_CONNECT 1
#define SC_MANAGER_CREATE_SERVICE 2
#define SERVICE_QUERY_CONFIG 1
#define SERVICE_QUERY_STATUS 4
#define SERVICE_START 0x10
#define SERVICE_STOP 0x20
#define DELETE 0x10000
#define SERVICE_KERNEL_DRIVER 1
#define SERVICE_DEMAND_START 3
#define SERVICE_ERROR_NORMAL 1
#define SERVICE_CONTROL_STOP 1
#define SERVICE_STOPPED 1
#define SERVICE_STOP_PENDING 3
#define SERVICE_RUNNING 4

typedef struct { DWORD dwCurrentState; } SERVICE_STATUS;
typedef struct {
    DWORD dwServiceType, dwStartType;
    char *lpBinaryPathName, *lpDisplayName;
} QUERY_SERVICE_CONFIGA;

SC_HANDLE OpenSCManagerA(const char *machine, const char *database, DWORD access);
SC_HANDLE CreateServiceA(SC_HANDLE manager, const char *name, const char *display, DWORD access, DWORD type,
                         DWORD start, DWORD control, const char *path, const char *group, DWORD *tag,
                         const char *depends, const char *account, const char *password);
SC_HANDLE OpenServiceA(SC_HANDLE manager, const char *name, DWORD access);
BOOL QueryServiceConfigA(SC_HANDLE service, QUERY_SERVICE_CONFIGA *config, DWORD bytes, DWORD *needed);
BOOL QueryServiceStatus(SC_HANDLE service, SERVICE_STATUS *state);
BOOL ControlService(SC_HANDLE service, DWORD control, SERVICE_STATUS *state);
BOOL StartServiceA(SC_HANDLE service, DWORD argc, const char **argv);
BOOL DeleteService(SC_HANDLE service);
BOOL CloseServiceHandle(SC_HANDLE service);
