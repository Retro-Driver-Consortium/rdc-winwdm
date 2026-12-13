/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
/* The imports of WKTHWAIT.SYS (qa/wkthwait.c), one per line; the build group
 * wkthwait of installer/build_msvc.py reads the names from here. The first
 * nine are the names of design record 0137's group, in the order the probe
 * prints them. WKTHWAIN.SYS is the same image without ZwWaitForSingleObject. */
WK_IMPORT(PsCreateSystemThread)
WK_IMPORT(PsTerminateSystemThread)
WK_IMPORT(ObReferenceObjectByHandle)
WK_IMPORT(ObfReferenceObject)
WK_IMPORT(ObfDereferenceObject)
WK_IMPORT(ZwClose)
WK_IMPORT(KeWaitForSingleObject)
WK_IMPORT(KeWaitForMultipleObjects)
#ifndef WK_THWAIT_NO_ZW
WK_IMPORT(ZwWaitForSingleObject)
#endif
WK_IMPORT(KeInitializeEvent)
WK_IMPORT(KeSetEvent)
WK_IMPORT(KeDelayExecutionThread)
WK_IMPORT(KeGetCurrentThread)
