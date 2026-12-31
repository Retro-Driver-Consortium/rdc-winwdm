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
BOOL WkInstall(HWND owner, unsigned selection, int approximate, unsigned wdmLevel, BOOL silent);
int WkInstallExitCode(void);
void WkSetRedist(void);
int WkInstallDoneCode(void);
BOOL WkCheckSetupSystem(HWND owner, BOOL quiet);
BOOL WkRefuseUnsupportedKit(HWND owner, BOOL quiet);
BOOL WkInstalledComponents(void);
#define WK_NOTICE_CAP 80
BOOL WkInstalledNotice(char *line, char *detail);
BOOL WkUnsupportedKit(void);
BOOL WkReadLevels(unsigned *wdm, unsigned *approximate);
BOOL WkHostKeepsLevels(BOOL *kept);
BOOL WkChangeLevels(unsigned wdm, int optIn, BOOL ownedApproximate, BOOL owned600);
BOOL WkClearSetupChoice(void);
BOOL WkSaveLevels(unsigned wdm);
BOOL WkClearPendingLevels(void);
/* VolumeControl, SoftwareMixer and RateConversionQuality, in this order. */
BOOL WkReadAudio(DWORD values[3]);
BOOL WkSaveAudio(const DWORD values[3], BOOL *restart);
BOOL WkRestoreAudio(void);
BOOL WkClearPendingAudio(void);
BOOL WkRefreshWave(const char *hostctl);
BOOL WkConnectSound(const char *hostctl);
extern DWORD WkAudioChoice[3];
BOOL WkKeepSetupRecord(BOOL *kept);
BOOL WkUninstall(HWND owner);
/* The KMDF component on NT 3.1 to 3.51: -1 as it is, 0 remove, 1 keep. */
void WkSetKmdfChoice(int choice);
LRESULT WkDdeMessage(HWND w, UINT msg, WPARAM wp, LPARAM lp);
BOOL WkEditVxd(const char *driverPath, BOOL install);
BOOL WkNtHost(void);
BOOL WkApproximateChoice(BOOL install, unsigned choice);
BOOL WkService(const char *path, BOOL install);
#if defined(_WIN32) && defined(WK_INFO)
#include "nativeparse.h"
WkInfoSystem WkInfoSystemVersion(void);
LRESULT WkNativeInfo(HWND w, UINT msg, WPARAM wp, LPARAM lp, HINSTANCE instance,
                     HFONT titleFont, WkInfoSystem system);
DWORD WkVendorCommand(const char *command);
void WkChooseVendor(HWND owner, BOOL load);
void WkHostStatus(HWND owner);
#endif
#endif
