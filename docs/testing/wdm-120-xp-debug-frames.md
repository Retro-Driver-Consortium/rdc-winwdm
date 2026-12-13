# XP x86 debugger, frame and software exception routines

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The reference is the XP SP3 x86 kernel, SHA-256
6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf.
Use objdump -p on ntoskrnl.exe to locate the export RVAs and objdump -d
at their image-base-relative addresses. The XP DDK ntddk.h declarations
use the x86 NTAPI convention (ntddk.h, lines 2167-2181 for the frame calls). Microsoft lists both frame routines as
reserved, so the XP image supplies the details of their frame traversal.

- DbgBreakPointWithStatus has export RVA C58Eh. It breaks with the
  supplied ULONG in EAX. The NT 3.1, 3.50 and 3.51 fallback delivers
  that breakpoint and register state to native exception dispatch.
  Debugger presentation on those systems still needs a guest reading.
  [Microsoft debugger contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/breaking-into-the-debugger).
- RtlGetCallersAddress has export RVA 21A0h. The two results come from
  the return slots of successive saved EBP frames beyond the routine's
  own frame. Each optional result receives NULL when its frame is absent
  or out of bounds. Windows 95 uses the full bounds on a WINWDM stack.
  Elsewhere on 95, 98 SE and Me the walk is confined to the current stack
  page. Native VMM and NTKERN stack bounds are missing, so a valid frame
  on another page can be omitted. See design record 0040, section 3.3,
  and design record 0042, section 4.3, under Stacks.
- RtlWalkFrameChain has export RVA 2C709h. Flag 0 walks kernel frames
  through DISPATCH_LEVEL, starts with the return into the immediate
  caller, and counts the final acceptable return even when its saved EBP
  link terminates the walk. Other flags return zero, except XP's flag 1
  path uses the current thread's saved user trap frame and user stack
  limits below DISPATCH_LEVEL. Early NT has no qualified provider for
  that state, so flag 1 returns zero. The NT kernel path reuses the
  host's established KTHREAD bounds. Outside those bounds it uses the
  current stack page, so alternate stacks without known limits can also
  yield a shorter walk. [Microsoft kernel runtime index](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/_kernel/).
- ExRaiseAccessViolation and ExRaiseDatatypeMisalignment have export
  RVAs 170D3Ah and 170D4Fh. They raise STATUS_ACCESS_VIOLATION and
  STATUS_DATATYPE_MISALIGNMENT, respectively, at PASSIVE_LEVEL. NT
  3.1 and 3.50 use native ExRaiseStatus after resolving it by name.
  Windows 95 uses the installed WINWDM software exception dispatcher
  on its existing segment. That dispatcher covers WINWDM's chain.
  Foreign ring-0 SEH chains have no native dispatcher on 95.
  [Microsoft raise contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-exraiseaccessviolation).
  [Microsoft IRQL rule](https://learn.microsoft.com/en-us/windows-hardware/drivers/devtest/wdm-irqlexpassive).

make -C src check runs the x86 frame vectors, the NT raise forwarding
fixture and the VMM dispatcher vectors. The frame vectors check both
outputs, absent or out-of-bounds frames, output count, terminal links,
kernel return addresses and the flag and IRQL gate. The raise vectors
check status and non-return. Guest readings are still owed for debugger
delivery, target stack layouts and structured exception dispatch.
