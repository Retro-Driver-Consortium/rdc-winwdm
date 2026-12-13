/* PR98IMG.SYS, the probe image of reading R1 (design record 0113, sections
 * 3.3 and 7). Test code only. The stub probe binds it with pebind.c, its
 * ndis.sys names answered by PR98LIB.SYS, and calls its entry with the
 * stub's driver object. The mode the library holds selects the entry's end:
 * 1 fails before a wrapper is registered, 2 fails after, 3 succeeds.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
typedef long NTSTATUS;
void __stdcall NdisInitializeWrapper(void **handle, void *driver, void *path, void *unused);
unsigned long __stdcall Pr98Mode(void);

NTSTATUS __stdcall DriverEntry(void *driver, void *path)
{
    void *wrapper = 0;
    unsigned long mode = Pr98Mode();
    if (mode == 1) return (NTSTATUS)0xC0000001L;    /* STATUS_UNSUCCESSFUL */
    NdisInitializeWrapper(&wrapper, driver, path, 0);
    if (!wrapper) return (NTSTATUS)0xC0000001L;
    if (mode == 2) return (NTSTATUS)0xC00000BBL;    /* STATUS_NOT_SUPPORTED */
    return 0;
}
