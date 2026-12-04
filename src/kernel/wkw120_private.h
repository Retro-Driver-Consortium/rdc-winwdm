/* WKW120 object-type imports shared by the supplement and private KS.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WKW120_PRIVATE_H
#define WK_WKW120_PRIVATE_H

BOOLEAN WkW120UsesNtTypeImports(void);

/* VXDLDR puts the type pointer itself in the DATA IAT slot (record 0041,
 * section 4.2, question 502 x2/x3). The Windows 2000 slot holds a cell address. */
#define W120_TYPE_IMPORT(slot) (WkW120UsesNtTypeImports() ? *(slot) : (POBJECT_TYPE)(slot))

#if defined(WK_AVS_NATIVE) || defined(WK_AVS_NATIVE_TEST)
#define AVS_TYPE_IMPORT(slot) W120_TYPE_IMPORT(slot)
#else
#define AVS_TYPE_IMPORT(slot) (*(slot))
#endif

#endif
