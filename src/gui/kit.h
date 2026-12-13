#ifndef WDM_KIT_GUI_H
#define WDM_KIT_GUI_H
#include <windows.h>
#include "protocol.h"
#include "wdm_target.h"
typedef struct { unsigned version; const char *label, *stem; } WK_TARGET_OPTION;
extern const WK_TARGET_OPTION WkTargets[WK_TARGET_COUNT];
int WkActiveTarget(void);
#define KIT_TITLE "RDC WinWDM"
#define KIT_DIR "WINWDM"
#define PATH_CAP 260
#ifdef WK_INSTALL_TRACE
void WkInstallTrace(const char *step, const char *detail, DWORD status);
#define WK_TRACE(step, detail, status) WkInstallTrace(step, detail, status)
#else
#define WK_TRACE(step, detail, status) ((void)0)
#endif
#ifndef _WIN32
#define WK_EXPORT __export
#else
#define WK_EXPORT
#endif
BOOL WkKernelReady(void);
BOOL WkPciCheck(void);
BOOL WkInstall(HWND owner, unsigned selection, BOOL ndis, BOOL wpa, int approximate,
               unsigned wdmLevel, unsigned ndisLevel, BOOL ndis620, BOOL silent);
int WkInstallExitCode(void);
BOOL WkWirelessGroup(HWND owner,const char *dir,BOOL install);
BOOL WkInstalledComponents(BOOL *ndis, BOOL *wpa);
BOOL WkNdis620Installed(void);
BOOL WkUnsupportedKit(void);
BOOL WkReadLevels(unsigned *wdm, unsigned *ndis, unsigned *approximate);
BOOL WkHostKeepsLevels(BOOL *kept);
BOOL WkChangeLevels(unsigned wdm, unsigned ndis, int optIn, BOOL ownedApproximate,BOOL owned600,
                    BOOL (*finish)(void *), void *context);
BOOL WkClearSetupChoice(void);
BOOL WkRemoveNdis6Levels(BOOL (*removeLayer)(void *),void *context,BOOL pendingLayer,BOOL keepPending);
BOOL WkSaveLevels(unsigned wdm, unsigned ndis);
BOOL WkClearPendingLevels(void);
BOOL WkKeepSetupRecord(BOOL *kept);
BOOL WkUninstall(HWND owner);
LRESULT WkDdeMessage(HWND w, UINT msg, WPARAM wp, LPARAM lp);
BOOL WkEditVxd(const char *driverPath, BOOL install);
BOOL WkNtHost(void);
BOOL WkApproximateChoice(BOOL install, unsigned choice);
BOOL WkService(const char *path, BOOL install);
#if defined(_WIN32) && defined(WK_INFO)
DWORD WkVendorCommand(const char *command);
void WkChooseVendor(HWND owner, BOOL load);
void WkHostStatus(HWND owner);
#endif
#endif
