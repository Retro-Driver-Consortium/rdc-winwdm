/* Named kernel import slots for the hosted registry conversion probe.
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define IMPORT(name) extern PVOID _imp__##name;
IMPORT(DbgPrint)
IMPORT(IoCreateDevice)
IMPORT(IoDeleteDevice)
IMPORT(IofCompleteRequest)
#undef IMPORT
