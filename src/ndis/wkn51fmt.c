/* _vsnwprintf for the NDIS 5.1 loader stubs (design record 0044, sections
 * 3.2.1 and 3.4): Windows 98 Second Edition, Me and 2000 export no
 * ntoskrnl.exe!_vsnwprintf, which an XP miniport may import. The stubs
 * answer it after the system's own names, with the shared formatter that
 * kernel/wdmrtl.c gives every other WINWDM image (kernel/wdmfmt.h, in its
 * Windows XP mode and with no code page converter, as wdmrtl.c's
 * stand-alone form): the count is in characters, a text that fills the
 * buffer exactly is not terminated, and a text that does not fit answers -1
 * with the buffer filled, as Windows XP's kernel answers.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include "../kernel/wkcc.h"
#include "../kernel/wdmfmt.h"
#include "wkn51fmt.h"

int WK_CDECL Wk51Vsnwprintf(unsigned short *out, WK51_SIZE count, const unsigned short *f, va_list args)
{
    WK_FMT_OUTPUT o = { 0, 0, 0, 0, WK_FMT_XP, 0, 0 };
    WK_FMT_FORMAT g = { 0, 0 };
    if (!out) return -1;
    o.Wide = out;
    o.Size = count;
    g.Wide = f;
    wkFmtFormat(&o, g, args);
    return wkFmtFinish(&o);
}
