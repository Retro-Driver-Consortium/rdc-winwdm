/*
 * The device tree of the Windows 3.x platform (design record 0009, sections
 * 3.3 and 3.5): the PCI functions the settings name, walked at Init_Complete,
 * their images read at once before any start, given to the Plug and Play
 * manager as CONFIGMG gives a devnode on Windows 95.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_TREE31_H
#define WINWDM_VXD_TREE31_H

#include "vxd_tree.h"

/* The tree's WK_TREE (vxd_tree.h), which WkTree31Start makes the tree in use. */
extern const WK_TREE WkTree31;

/* Reads a whole file: *bytes from the pool (the caller frees them) and
 * *size, or FALSE with nothing allocated. On VMM 3.x: WkPlat31ReadFile. */
typedef BOOLEAN (*WK_TREE31_READ)(PCSTR path, PUCHAR *bytes, PULONG size);

/* Init_Complete on VMM 3.x (record 0009, section 3.5): the walk, every image
 * the nodes and the Preload keys name read through read, then each node
 * given to WkPnpNewDevnode and started. No file is read after it returns. */
VOID WkTree31Start(WK_TREE31_READ read);

/* The images read, for vxd_file.c's WkImageFile* on VMM 3.x: a path of
 * <Windows folder>SYSTEM\<file> opens the bytes read for that file; any
 * other path, or a file not read, opens nothing. The close frees them. */
ULONG WkTree31ImageOpen(PCSTR path);
ULONG WkTree31ImageSize(ULONG handle);
ULONG WkTree31ImageRead(ULONG handle, ULONG position, PVOID buffer, ULONG bytes);
VOID WkTree31ImageClose(ULONG handle);

/* System_Exit: the nodes and any image bytes not yet taken freed. */
VOID WkTree31Reset(VOID);

#endif
