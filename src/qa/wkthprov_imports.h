/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* Both the IAT reader and the build group use these module and name pairs. */
WK_PROV(ntoskrnl, PsCreateSystemThread)
WK_PROV(ntoskrnl, PsTerminateSystemThread)
WK_PROV(ntoskrnl, ObReferenceObjectByHandle)
WK_PROV(ntoskrnl, ObReferenceObjectByPointer)
WK_PROV(ntoskrnl, ObfReferenceObject)
WK_PROV(ntoskrnl, ObfDereferenceObject)
WK_PROV(ntoskrnl, ZwClose)
WK_PROV(ntoskrnl, KeWaitForSingleObject)
WK_PROV(ntoskrnl, KeWaitForMultipleObjects)
WK_PROV(ntoskrnl, ZwWaitForSingleObject)
WK_PROV(ntoskrnl, KeGetCurrentThread)
WK_PROV(ntoskrnl, KeInitializeEvent)
WK_PROV(ntoskrnl, KeSetEvent)
WK_PROV(ntoskrnl, IoGetCurrentProcess)
WK_PROV(hal, KeGetCurrentIrql)
WK_PROV(ntoskrnl, ExAllocatePoolWithTag)
WK_PROV(ntoskrnl, ExFreePool)
