/* Registry path and value names for the boot-time debug print filter.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_DEBUGFILTER_H
#define WINWDM_DEBUGFILTER_H

#define WK_DEBUG_FILTER_KEY "System\\CurrentControlSet\\Control\\Session Manager\\Debug Print Filter"
#define WK_DEBUG_FILTER_GLOBAL "WIN2000"

/* Component indexes from DPFLTR_TYPE, and the boot-time masks documented
 * in Reading and Filtering Debugging Messages and KB 314743. */
#ifdef WK_DEBUG_FILTER_NAMES
static const char *const WkDebugComponents[] = {
    "SYSTEM", "SMSS", "SETUP", "NTFS", "FSTUB", "CRASHDUMP",
    "CDAUDIO", "CDROM", "CLASSPNP", "DISK", "REDBOOK", "STORPROP",
    "SCSIPORT", "SCSIMINIPORT", "CONFIG", "I8042PRT", "SERMOUSE", "LSERMOUS",
    "KBDHID", "MOUHID", "KBDCLASS", "MOUCLASS", "TWOTRACK", "WMILIB",
    "ACPI", "AMLI", "HALIA64", "VIDEO", "SVCHOST", "VIDEOPRT",
    "TCPIP", "DMSYNTH", "NTOSPNP", "FASTFAT", "SAMSS", "PNPMGR",
    "NETAPI", "SCSERVER", "SCCLIENT", "SERIAL", "SERENUM", "UHCD",
    "RPCPROXY", "AUTOCHK", "DCOMSS", "UNIMODEM", "SIS", "FLTMGR",
    "WMICORE", "BURNENG", "IMAPI", "SXS", "FUSION", "IDLETASK",
    "SOFTPCI", "TAPE", "MCHGR", "IDEP", "PCIIDE", "FLOPPY",
    "FDC", "TERMSRV", "W32TIME", "PREFETCHER", "RSFILTER", "FCPORT",
    "PCI", "DMIO", "DMCONFIG", "DMADMIN", "WSOCKTRANSPORT", "VSS",
    "PNPMEM", "PROCESSOR", "DMSERVER", "SR", "INFINIBAND", "IHVDRIVER",
    "IHVVIDEO", "IHVAUDIO", "IHVNETWORK", "IHVSTREAMING", "IHVBUS", "HPS",
    "RTLTHREADPOOL", "LDR", "TCPIP6", "ISAPNP", "SHPC", "STORPORT",
    "STORMINIPORT", "PRINTSPOOLER", "VSSDYNDISK", "VERIFIER", "VDS", "VDSBAS",
    "VDSDYN", "VDSDYNDR", "VDSLDR", "VDSUTIL", "DFRGIFC", "DEFAULT",
};
#endif
#endif
