; The end of WINWDM's code (design record 0007, section 4, step 7): this
; object is linked last (kernel/vxd.lnk), so that its .text, which holds
; only this label, follows every other object's; kernel/vxd.asm's
; _WkCodeStart is the start.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text align=4
global _WkCodeEnd
_WkCodeEnd:
