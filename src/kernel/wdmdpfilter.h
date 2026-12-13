/* XP debug-print filter IDs and level interpretation.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDMDPFILTER_H
#define WK_WDMDPFILTER_H

/* XP DDK 5.1.2600.1106, inc/ddk/wxp/ntddk.h, DPFLTR_TYPE. */
enum {
    WK_DP_SYSTEM = 0,
    WK_DP_SMSS = 1,
    WK_DP_SETUP = 2,
    WK_DP_NTFS = 3,
    WK_DP_FSTUB = 4,
    WK_DP_CRASHDUMP = 5,
    WK_DP_CDAUDIO = 6,
    WK_DP_CDROM = 7,
    WK_DP_CLASSPNP = 8,
    WK_DP_DISK = 9,
    WK_DP_REDBOOK = 10,
    WK_DP_STORPROP = 11,
    WK_DP_SCSIPORT = 12,
    WK_DP_SCSIMINIPORT = 13,
    WK_DP_CONFIG = 14,
    WK_DP_I8042PRT = 15,
    WK_DP_SERMOUSE = 16,
    WK_DP_LSERMOUS = 17,
    WK_DP_KBDHID = 18,
    WK_DP_MOUHID = 19,
    WK_DP_KBDCLASS = 20,
    WK_DP_MOUCLASS = 21,
    WK_DP_TWOTRACK = 22,
    WK_DP_WMILIB = 23,
    WK_DP_ACPI = 24,
    WK_DP_AMLI = 25,
    WK_DP_HALIA64 = 26,
    WK_DP_VIDEO = 27,
    WK_DP_SVCHOST = 28,
    WK_DP_VIDEOPRT = 29,
    WK_DP_TCPIP = 30,
    WK_DP_DMSYNTH = 31,
    WK_DP_NTOSPNP = 32,
    WK_DP_FASTFAT = 33,
    WK_DP_SAMSS = 34,
    WK_DP_PNPMGR = 35,
    WK_DP_NETAPI = 36,
    WK_DP_SCSERVER = 37,
    WK_DP_SCCLIENT = 38,
    WK_DP_SERIAL = 39,
    WK_DP_SERENUM = 40,
    WK_DP_UHCD = 41,
    WK_DP_BOOTOK = 42,
    WK_DP_BOOTVRFY = 43,
    WK_DP_RPCPROXY = 44,
    WK_DP_AUTOCHK = 45,
    WK_DP_DCOMSS = 46,
    WK_DP_UNIMODEM = 47,
    WK_DP_SIS = 48,
    WK_DP_FLTMGR = 49,
    WK_DP_WMICORE = 50,
    WK_DP_BURNENG = 51,
    WK_DP_IMAPI = 52,
    WK_DP_SXS = 53,
    WK_DP_FUSION = 54,
    WK_DP_IDLETASK = 55,
    WK_DP_SOFTPCI = 56,
    WK_DP_TAPE = 57,
    WK_DP_MCHGR = 58,
    WK_DP_IDEP = 59,
    WK_DP_PCIIDE = 60,
    WK_DP_FLOPPY = 61,
    WK_DP_FDC = 62,
    WK_DP_TERMSRV = 63,
    WK_DP_W32TIME = 64,
    WK_DP_PREFETCHER = 65,
    WK_DP_RSFILTER = 66,
    WK_DP_FCPORT = 67,
    WK_DP_PCI = 68,
    WK_DP_DMIO = 69,
    WK_DP_DMCONFIG = 70,
    WK_DP_DMADMIN = 71,
    WK_DP_WSOCKTRANSPORT = 72,
    WK_DP_VSS = 73,
    WK_DP_PNPMEM = 74,
    WK_DP_PROCESSOR = 75,
    WK_DP_DMSERVER = 76,
    WK_DP_SR = 77,
    WK_DP_INFINIBAND = 78,
    WK_DP_IHVDRIVER = 79,
    WK_DP_IHVVIDEO = 80,
    WK_DP_IHVAUDIO = 81,
    WK_DP_IHVNETWORK = 82,
    WK_DP_IHVSTREAMING = 83,
    WK_DP_IHVBUS = 84,
    WK_DP_HPS = 85,
    WK_DP_RTLTHREADPOOL = 86,
    WK_DP_LDR = 87,
    WK_DP_TCPIP6 = 88,
    WK_DP_ISAPNP = 89,
    WK_DP_SHPC = 90,
    WK_DP_STORPORT = 91,
    WK_DP_STORMINIPORT = 92,
    WK_DP_PRINTSPOOLER = 93,
    WK_DP_END = 95
};
#define WK_DP_WIN2000 ((ULONG)0xffffffffUL)
#ifndef STATUS_INVALID_PARAMETER_1
#define STATUS_INVALID_PARAMETER_1 ((NTSTATUS)0xc00000efL)
#endif

static __inline ULONG levelMask(ULONG level)
{
    return level < 32 ? 1UL << level : level;
}

/* XP SP3's print path (test at 0x44f7d6) emits on any nonzero query
 * result, so an ID outside the table prints whatever the masks hold,
 * although the public query reports STATUS_INVALID_PARAMETER_1. */
static __inline int wkDpPrintEnabled(const volatile ULONG *masks, ULONG global,
                                     ULONG component, ULONG level)
{
    if (component >= WK_DP_END) return 1;
    return ((global | masks[component]) & levelMask(level)) != 0;
}

static __inline NTSTATUS wkDpQuery(const volatile ULONG *masks, ULONG global,
                                  ULONG component, ULONG level)
{
    if (component == WK_DP_WIN2000) return (global & levelMask(level)) != 0;
    if (component >= WK_DP_END) return STATUS_INVALID_PARAMETER_1;
    return wkDpPrintEnabled(masks, global, component, level);
}

static __inline void wkDpReadMasks(volatile ULONG *masks, volatile ULONG *global,
                                   void (*read)(void *, const char *, volatile ULONG *),
                                   void *key)
{
    /* XP SP3 x86 CmControlVector, 0x5d48d8 through 0x5d5030. */
    static const char *const names[] = {
        "SYSTEM",
        "SMSS",
        "SETUP",
        "NTFS",
        "FSTUB",
        "CRASHDUMP",
        "CDAUDIO",
        "CDROM",
        "CLASSPNP",
        "DISK",
        "REDBOOK",
        "STORPROP",
        "SCSIPORT",
        "SCSIMINIPORT",
        "CONFIG",
        "I8042PRT",
        "SERMOUSE",
        "LSERMOUS",
        "KBDHID",
        "MOUHID",
        "KBDCLASS",
        "MOUCLASS",
        "TWOTRACK",
        "WMILIB",
        "ACPI",
        "AMLI",
        "HALIA64",
        "VIDEO",
        "SVCHOST",
        "VIDEOPRT",
        "TCPIP",
        "DMSYNTH",
        "NTOSPNP",
        "FASTFAT",
        "SAMSS",
        "PNPMGR",
        "NETAPI",
        "SCSERVER",
        "SCCLIENT",
        "SERIAL",
        "SERENUM",
        "UHCD",
        "BOOTOK",
        "BOOTVRFY",
        "RPCPROXY",
        "AUTOCHK",
        "DCOMSS",
        "UNIMODEM",
        "SIS",
        "FLTMGR",
        "WMICORE",
        "BURNENG",
        "IMAPI",
        "SXS",
        "FUSION",
        "IDLETASK",
        "SOFTPCI",
        "TAPE",
        "MCHGR",
        "IDEP",
        "PCIIDE",
        "FLOPPY",
        "FDC",
        "TERMSRV",
        "W32TIME",
        "PREFETCHER",
        "RSFILTER",
        "FCPORT",
        "PCI",
        "DMIO",
        "DMCONFIG",
        "DMADMIN",
        "WSOCKTRANSPORT",
        "VSS",
        "PNPMEM",
        "PROCESSOR",
        "DMSERVER",
        "SR",
        "INFINIBAND",
        "IHVDRIVER",
        "IHVVIDEO",
        "IHVAUDIO",
        "IHVNETWORK",
        "IHVSTREAMING",
        "IHVBUS",
        "HPS",
        "RTLTHREADPOOL",
        "LDR",
        "TCPIP6",
        "ISAPNP",
        "SHPC",
        "STORPORT",
        "STORMINIPORT",
        "PRINTSPOOLER",
    };
    unsigned i;
    read(key, "WIN2000", global);
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        read(key, names[i], &masks[i]);
}

static __inline void wkDpCopyValue(volatile ULONG *mask, const unsigned char *data,
                                   ULONG length)
{
    ULONG i, value = *mask;
    /* XP's boot walker copies at most four bytes, regardless of type. */
    for (i = 0; i < length && i < 4; ++i)
        value = (value & ~(0xffUL << (8 * i))) | ((ULONG)data[i] << (8 * i));
    *mask = value;
}

#define WK_DP_KEY "System\\CurrentControlSet\\Control\\Session Manager\\Debug Print Filter"

#endif
