/* The file dialog's declarations of qa/vendor_fake/windows.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define OFN_HIDEREADONLY 4
#define OFN_NOCHANGEDIR 8
#define OFN_FILEMUSTEXIST 0x1000

typedef struct {
    DWORD lStructSize;
    HWND hwndOwner;
    const char *lpstrFilter;
    char *lpstrFile;
    DWORD nMaxFile;
    const char *lpstrTitle, *lpstrDefExt;
    DWORD Flags;
    const char *lpTemplateName;
} OPENFILENAMEA;

BOOL GetOpenFileNameA(OPENFILENAMEA *dialog);
DWORD CommDlgExtendedError(void);
