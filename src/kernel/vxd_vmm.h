/* Stage 2 of the VMM backend (design record 0004): the Windows 95
 * platform's own services, beyond the platform interface of vxd_host.h,
 * for the parts that are Windows 95's alone: the Plug and Play manager on
 * CONFIGMG (vxd_pnp.c), interrupts through VPICD (vxd_irq.c) and the
 * loader's file access. A Windows 3.x platform has none of these and puts
 * its own device tree and file access behind the same calls.
 *
 * The values and layouts are facts from the Windows 98 SE DDK's headers
 * (docs/references/README.md names each file with its SHA-256): CONFIGMG.H
 * for the configuration manager, VMM.H for the control messages, VPICD.H
 * and VPICD.INC for VPICD, IFS.H for the ring-0 file functions.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_VMM_H
#define WINWDM_VXD_VMM_H

/* ------------------------------------------------------------------ */
/* CONFIGMG                                                            */
/* ------------------------------------------------------------------ */

typedef unsigned long WK_DEVNODE;
typedef unsigned long WK_CONFIGRET;

#define WK_CR_SUCCESS           0x00000000UL
#define WK_CR_DEFAULT           0x00000001UL
#define WK_CR_OUT_OF_MEMORY     0x00000002UL
#define WK_CR_INVALID_DEVNODE   0x00000005UL
#define WK_CR_NO_SUCH_DEVNODE   0x0000000DUL
#define WK_CR_NO_MORE_LOG_CONF  0x0000000EUL  /* Windows 95 DDK CONFIGMG.INC */
#define WK_CR_ALREADY_SUCH_DEVNODE 0x00000010UL
#define WK_CR_NO_REGISTRY_HANDLE 0x0000001CUL
#define WK_CR_INVALID_API       0x00000020UL
#define WK_CR_NO_SUCH_VALUE     0x00000025UL
#define WK_CR_BUFFER_SMALL      0x0000001AUL
#define WK_CR_FAILURE           0x00000013UL
#define WK_CR_REMOVE_VETOED     0x00000017UL

/* Control message of a devloader (VMM.H) and its load types (CONFIGMG.H). */
#define WK_PNP_NEW_DEVNODE      0x22
#define WK_DLVXD_LOAD_ENUMERATOR 0
#define WK_DLVXD_LOAD_DEVLOADER 1
#define WK_DLVXD_LOAD_DRIVER    2

/* Configuration functions a driver's handler receives. */
#define WK_CONFIG_FILTER        0x00
#define WK_CONFIG_START         0x01
#define WK_CONFIG_STOP          0x02
#define WK_CONFIG_TEST          0x03
#define WK_CONFIG_REMOVE        0x04
#define WK_CONFIG_ENUMERATE     0x05
#define WK_CONFIG_SETUP         0x06
#define WK_CONFIG_CALLBACK      0x07
#define WK_CONFIG_APM           0x08
#define WK_CONFIG_TEST_FAILED   0x09
#define WK_CONFIG_TEST_SUCCEEDED 0x0A
#define WK_CONFIG_VERIFY_DEVICE 0x0B
#define WK_CONFIG_PREREMOVE     0x0C
#define WK_CONFIG_SHUTDOWN      0x0D
#define WK_CONFIG_PREREMOVE2    0x0E
#define WK_CONFIG_READY         0x0F
#define WK_CONFIG_PRESHUTDOWN   0x12  /* Windows 95 DDK CONFIGMG.H */
#define WK_CM_EXPLICIT_RESULT   0x80000000UL
#define WK_CONFIG_START_FIRST     1  /* CONFIG_START_FIRST_START, CONFIGMG.H */
#define WK_CONFIG_STOP_PROBLEM    1  /* CONFIG_STOP_HAS_PROBLEM, CONFIGMG.H */
#define WK_CONFIG_TEST_CAN_STOP   0
#define WK_CONFIG_TEST_CAN_REMOVE 1
#define WK_CONFIG_REMOVE_SHUTDOWN 1
#define WK_CONFIG_REMOVE_REBOOT   2
/* CONFIG_APM's subfunctions on Windows 95 (its DDK's CONFIGMG.H; Windows
 * 98's CONFIGMG sends others with the same numbers), and its veto. */
#define WK_CONFIG_APM_TEST_STANDBY            0UL
#define WK_CONFIG_APM_TEST_SUSPEND            1UL
#define WK_CONFIG_APM_TEST_STANDBY_FAILED     2UL
#define WK_CONFIG_APM_TEST_SUSPEND_FAILED     3UL
#define WK_CONFIG_APM_TEST_STANDBY_SUCCEEDED  4UL
#define WK_CONFIG_APM_TEST_SUSPEND_SUCCEEDED  5UL
#define WK_CONFIG_APM_RESUME_STANDBY          6UL
#define WK_CONFIG_APM_RESUME_SUSPEND          7UL
#define WK_CONFIG_APM_RESUME_CRITICAL         8UL
#define WK_CONFIG_APM_UI_ALLOWED              0x80000000UL
#define WK_CR_APM_VETOED                      0x00000018UL
/* The PCI command register's bits the shutdown's containment changes. */
#define WK_PCI_ENABLE_BUS_MASTER              0x0004
#define WK_PCI_DISABLE_LEVEL_INTERRUPT        0x0400

#define WK_CM_REGISTRY_HARDWARE 0x00000000UL
#define WK_CM_REGISTRY_SOFTWARE 0x00000001UL
#define WK_CM_REGISTER_DEVICE_DRIVER_DISABLEABLE 0x00000001UL
#define WK_CM_REGISTER_DEVICE_DRIVER_REMOVABLE   0x00000002UL
#define WK_CM_REGISTER_ENUMERATOR_SOFTWARE       0x00000000UL
#define WK_CM_CREATE_DEVNODE_NORMAL              0x00000000UL
#define WK_CM_SETUP_DEVNODE_READY                0x00000000UL
#define WK_CM_REENUMERATE_NORMAL                 0x00000000UL
#define WK_CM_GET_ALLOC_LOG_CONF_ALLOC           0x00000000UL

/* Devnode status bits and problems. */
#define WK_DN_DRIVER_LOADED     0x00000002UL
#define WK_DN_STARTED           0x00000008UL
#define WK_DN_HAS_PROBLEM       0x00000400UL
#define WK_DN_DISABLEABLE       0x00002000UL
#define WK_DN_REMOVABLE         0x00004000UL
#define WK_CM_PROB_NONE         0x00000000UL
#define WK_CM_PROB_NOT_CONFIGURED 0x00000001UL /* CM_PROB_NOT_CONFIGURED, CONFIGMG.H */
#define WK_CM_PROB_FAILED_START 0x0000000AUL
#define WK_CM_PROB_VXDLDR       0x00000014UL
#define WK_CM_PROB_DISABLED     0x00000016UL
#define WK_CM_PROB_DEVLOADER_NOT_READY 0x00000017UL
#define WK_CM_PROB_TOO_EARLY    0x0000001AUL
#define WK_CM_SET_DEVNODE_PROBLEM_NORMAL 0x00000000UL
#define WK_CM_SET_DEVNODE_PROBLEM_OVERRIDE 0x00000001UL

/* CMCONFIG, the allocated configuration of a devnode. */
#define WK_MAX_MEM_REGISTERS 9
#define WK_MAX_IO_PORTS      20
#define WK_MAX_IRQS          7
#define WK_MAX_DMA_CHANNELS  7
#pragma pack(push, 1)
typedef struct {
    unsigned short wNumMemWindows;
    unsigned long dMemBase[WK_MAX_MEM_REGISTERS];
    unsigned long dMemLength[WK_MAX_MEM_REGISTERS];
    unsigned short wMemAttrib[WK_MAX_MEM_REGISTERS];
    unsigned short wNumIOPorts;
    unsigned short wIOPortBase[WK_MAX_IO_PORTS];
    unsigned short wIOPortLength[WK_MAX_IO_PORTS];
    unsigned short wNumIRQs;
    unsigned char bIRQRegisters[WK_MAX_IRQS];
    unsigned char bIRQAttrib[WK_MAX_IRQS];
    unsigned short wNumDMAs;
    unsigned char bDMALst[WK_MAX_DMA_CHANNELS];
    unsigned short wDMAAttrib[WK_MAX_DMA_CHANNELS];
    unsigned char bReserved1[3];
} WK_CMCONFIG;
#pragma pack(pop)
#define WK_FIRQD_SHARE 1
#define WK_FIRQD_LEVEL 2
#define WK_FMD_PREF    4

typedef WK_CONFIGRET (__cdecl *WK_CMCONFIGHANDLER)(unsigned long function, unsigned long subFunction,
    WK_DEVNODE devnode, unsigned long refData, unsigned long flags);
typedef WK_CONFIGRET (__cdecl *WK_CMENUMHANDLER)(unsigned long function, unsigned long subFunction,
    WK_DEVNODE child, WK_DEVNODE parent, unsigned long flags);
/* CMAPPYCALLBACKHANDLER (CONFIGMG.H). */
typedef VOID (__cdecl *WK_CMAPPYHANDLER)(unsigned long refData);

/* The CONFIGMG services, by their DDK names without the _CONFIGMG_ part;
 * the arguments in the DDK's order. */
WK_CONFIGRET WK_CDECL WkCmLocateDevNode(WK_DEVNODE *devnode, const char *id, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmGetParent(WK_DEVNODE *parent, WK_DEVNODE devnode, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmGetChild(WK_DEVNODE *child, WK_DEVNODE devnode, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmGetSibling(WK_DEVNODE *sibling, WK_DEVNODE devnode, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmGetDeviceID(WK_DEVNODE devnode, char *buffer, unsigned long length, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmCreateDevNode(WK_DEVNODE *devnode, const char *id, WK_DEVNODE parent, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmRemoveSubTree(WK_DEVNODE devnode, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmQueryRemoveSubTree(WK_DEVNODE devnode, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmCallAtAppyTime(WK_CMAPPYHANDLER handler, unsigned long refData, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmRegisterDeviceDriver(WK_DEVNODE devnode, WK_CMCONFIGHANDLER handler,
    unsigned long refData, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmRegisterEnumerator(WK_DEVNODE devnode, WK_CMENUMHANDLER handler, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmGetAllocLogConf(WK_CMCONFIG *config, WK_DEVNODE devnode, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmReadRegistryValue(WK_DEVNODE devnode, const char *subkey, const char *name,
    unsigned long type, void *buffer, unsigned long *length, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmWriteRegistryValue(WK_DEVNODE devnode, const char *subkey, const char *name,
    unsigned long type, const void *buffer, unsigned long length, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmGetDevNodeKey(WK_DEVNODE devnode, const char *subkey, char *buffer,
    unsigned long length, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmGetDevNodeStatus(unsigned long *status, unsigned long *problem,
    WK_DEVNODE devnode, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmSetDevNodeProblem(WK_DEVNODE devnode, unsigned long problem, unsigned long flags);
unsigned long WK_CDECL WkCmGetVersion(VOID);
WK_CONFIGRET WK_CDECL WkCmGetDriverRef(WK_DEVNODE devnode, unsigned long *refData, unsigned long flags);
WK_CONFIGRET WK_CDECL WkMediaRegisterDriver(WK_DEVNODE devnode, unsigned long refData);
WK_CONFIGRET WK_CDECL WkCmSetupDevNode(WK_DEVNODE devnode, unsigned long flags);
WK_CONFIGRET WK_CDECL WkCmReenumerateDevNode(WK_DEVNODE devnode, unsigned long flags);

/* ------------------------------------------------------------------ */
/* Files and the system                                                */
/* ------------------------------------------------------------------ */

/* IFSMgr's ring-0 file services (R0_OPENCREATFILE, R0_GETFILESIZE,
 * R0_READFILE, R0_CLOSEFILE): a handle, or 0 when the file cannot be
 * opened for reading. */
unsigned long WK_CDECL WkFileOpen(const char *path);
unsigned long WK_CDECL WkFileSize(unsigned long handle);
unsigned long WK_CDECL WkFileRead(unsigned long handle, unsigned long position, void *buffer, unsigned long bytes);
void WK_CDECL WkFileClose(unsigned long handle);

/* The Windows folder (VMM's Get_Config_Directory), ending in a backslash. */
const char *WkWindowsDirectory(void);

/* Whether a VxD of this eight-character device name is loaded (Get_DDB). */
int WkVxdLoaded(const char *name);
/* The loaded VxD's DDB must include this service index. */
BOOLEAN WkVxdHasService(PCSTR paddedName, ULONG index);

/* ------------------------------------------------------------------ */
/* SHELL (vxd_shell.asm; design record 0185, section 4)                 */
/* ------------------------------------------------------------------ */

/* The hook: an answer of 1 lets a broadcast go on. */
typedef ULONG (WK_CDECL *WK_BROADCAST_HOOK)(ULONG message, ULONG wParam, ULONG lParam, ULONG reference);
ULONG WK_CDECL WkShellGetVersion(VOID);
/* Windows 95's only: a handle, or 0 when the hook is refused. */
ULONG_PTR WK_CDECL WkShellHookBroadcast(WK_BROADCAST_HOOK hook, ULONG reference, ULONG order);
VOID WK_CDECL WkShellUnhookBroadcast(ULONG_PTR handle);
/* What SHELL is given, and the routine it goes to (vxd_pnp.c). */
ULONG WK_CDECL WkSehBroadcastThunk(ULONG message, ULONG wParam, ULONG lParam, ULONG reference);
ULONG WK_CDECL WkPnpBroadcast(ULONG message, ULONG wParam, ULONG lParam, ULONG reference);

/* ------------------------------------------------------------------ */
/* VPICD                                                               */
/* ------------------------------------------------------------------ */

#define WK_VPICD_OPT_CAN_SHARE 0x02
#define WK_VPICD_OPT_REF_DATA  0x04

#pragma pack(push, 1)
typedef struct {
    unsigned short VID_IRQ_Number;
    unsigned short VID_Options;
    unsigned long VID_Hw_Int_Proc;
    unsigned long VID_Virt_Int_Proc;
    unsigned long VID_EOI_Proc;
    unsigned long VID_Mask_Change_Proc;
    unsigned long VID_IRET_Proc;
    unsigned long VID_IRET_Time_Out;
    unsigned long VID_Hw_Int_Ref;
} WK_VPICD_DESCRIPTOR;
#pragma pack(pop)

/* An IRQ handle, or 0 when VPICD refused the IRQ. */
unsigned long WK_CDECL WkVpicdVirtualize(WK_VPICD_DESCRIPTOR *descriptor);
void WK_CDECL WkVpicdPhysEoi(unsigned long irq);
void WK_CDECL WkVpicdPhysicallyMask(unsigned long irq);
void WK_CDECL WkVpicdPhysicallyUnmask(unsigned long irq);
void WK_CDECL WkVpicdForceDefaultBehavior(unsigned long irq);
/* The address VPICD calls (VID_Hw_Int_Proc): enters WkIrqDispatch with the
 * reference data and returns carry clear when it claimed the interrupt. */
extern char WkVpicdHardwareThunk[];
int WK_CDECL WkIrqDispatch(unsigned long reference);
/* System_Exit: from here WkIrqDispatch calls no hosted routine and claims
 * nothing (design record 0038, section 3.5). */
VOID WkIrqStop(VOID);

/* ------------------------------------------------------------------ */
/* Stage 2's entry points from the control procedure (vxd.asm)          */
/* ------------------------------------------------------------------ */

int WK_CDECL WkStage2Init(void);                                /* idempotent */
WK_CONFIGRET WK_CDECL WkStage2NewDevnode(WK_DEVNODE devnode, unsigned long loadType);
void WK_CDECL WkStage2InitComplete(void);
void WK_CDECL WkStage2Kernel32Initialized(void);
void WK_CDECL WkStage2Kernel32Shutdown(void);
void WK_CDECL WkStage2Exit(void);

/* The Plug and Play manager's (vxd_pnp.c), called by those. */
void WkPnpInitialize(void);
WK_CONFIGRET WkPnpNewDevnode(WK_DEVNODE devnode, unsigned long loadType);
void WkPnpInitComplete(void);
void WkPnpShutdown(void);
void WkPnpSubmitNative(void);
/* System_Exit, after WkPnpShutdown, interrupts masked and the interrupt gate
 * closed: each root whose own stack did not complete its shutdown with
 * success has bus mastering cleared (design record 0038, section 3.4). */
void WkPnpContain(void);

#endif
