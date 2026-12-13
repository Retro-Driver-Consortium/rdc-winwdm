# XP debug print and run-time format readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## Formatter

The reference was XP SP3 x86 ntoskrnl.exe 5.1.2600.5512, SHA-256
6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf.
The ABI declarations are in XP DDK 5.1.2600.1106
`inc/ddk/wxp/ntddk.h` (debugger and registry routines) and
`inc/ddk/wdm/wxp/wdm.h`. The baseline shared parser came from
commit `8c020677751e`.

Run the image under Unicorn in x86 mode with the kernel image, a reset
scratch stack, both directions of the Windows-1252 NLS tables and the
input buffers mapped. Use x86 stack arguments, including a separate
va_list for the v exports. Capture the debugger bytes and length at its
`int 2dh`, using the debugger-success return to finish the call.
The entry points were `_snprintf` at 0x435a1a, `_vsnprintf` at 0x427f03,
`sprintf` at 0x42fad5, `_snwprintf` at 0x42b819, `swprintf` at 0x419970,
and `DbgPrint` at 0x428079. The matching `vsprintf` and `_vsnwprintf`
readings were included. Debug print calls the same narrow bounded
formatter from 0x428001.

The emulator made 2,708 calls across 454 input fixtures. These group into
1,679 distinct fixture/entry rows held in `src/qa/wdmfmt_xp_rows.inc`.
Run `make build/wdmfmt_xp_test`, then `build/wdmfmt_xp_test` from `src`.
The test checks the return, all output bytes or UTF-16 code units, and
the first byte past the output. Exact-fit buffers have no terminator.
Debug rows record status zero and include their full counted output.

[Comparison table](xp-debug-print-formats.csv) gives the format, input
words or fixture names, XP return/output, the pre-change output from
each shared parser mode, and the new driver output. An equals sign means
the same return and bytes as XP for that cell. The table lists every
fixture/entry pair where an old mode differed. It includes comparisons
with modes outside their production call path to show the parser
differences. The internal host log keeps its original grammar. Internal
`%G` takes a GUID pointer so those rows have no internal-parser output
for the XP floating-point arguments. The debugger columns exercise a
512-byte sink. The unbounded runtime cases use a 900-unit scratch cap,
above the greatest emitted length in the table.

| Format or condition | XP observation |
|---|---|
| `e E f g G` | Consume two argument words. The cleared scratch stack yields no text. An uncleared narrow temporary can expose stale bytes. The shared formatter deliberately emits no stale bytes. |
| `a A`, other unknown letters | Emit the conversion character without consuming a word. |
| `B F N` | Emit nothing and consume no argument. |
| `ll`, `L`, `I32` | Integers consume one word. `I64` consumes two. Bare `I` extends only `d i u o x X`. |
| `hp`, `I64p` | Hexadecimal pointer text has at least eight digits on x86. `h` truncates to 16 bits and `I64` consumes two words. |
| Digits after a star width | Continue the decimal width. `%*5d` with width argument 6 uses width 65. |
| `Z`, `wZ`, `lZ` | Ignore precision. Only `w` selects a Unicode counted input. Wide output stops at a NUL during ANSI-to-wide conversion of a counted input. |
| Both `h` and `l` on text | Narrow output gives precedence to the wide modifier. Wide output gives precedence to `h`. |
| `%.550d` | Integer precision caps at 512 digits. |
| `n`, trailing percent | `n` is literal and consumes no argument. A trailing percent or unfinished conversion emits nothing. |

The original narrow/wide portable runtime modes failed the XP readings
for the legacy length, float, padding and counted-string differences.
The original host and Windows 95 debugger mode also failed the unknown
letter rows. The existing WKW120 XP mode still failed rows such as
`%B`, `%hp`, `%I64p`, `%*5d`, and precision on `%Z`.
The three backend fixtures exercise the entry points themselves with
conversion and filter cases.

## Filter state and startup

XP SP3's `DbgPrintEx` (0x467cd5) and `vDbgPrintEx` (0x467cff)
call `vDbgPrintExWithPrefix` (0x427f84). Its compare at 0x427fb2
skips the filter for 0xffffffff. Its test at 0x44f7d6 emits on any
nonzero filter result. `DbgQueryDebugFilterState` at 0x420e4d answers
0xffffffff using the global mask at 0x476070. The table at 0x476078
contains 95 mask pointers. It returns 0xc00000ef for other out-of-range
IDs. XP's setter implementation at 0x585dec updates the selected DWORD
in memory after its privilege check. For kernel callers XP grants that
check.

With the global mask set to zero, the emulator captured the text from
each of the three print variants for 0xffffffff. Status zero in those
rows is the emulator's debugger-success return. The query returned zero with the mask clear and one when bit zero was
restored. Component 79 with level 0 and the cleared masks produced no
text. ID 95's query returned 0xc00000ef and the print still emitted.

In the separate WWXPDBR native XP SP3 x86 reading with default masks
and no attached kernel debugger, DbgPrintEx at level 0 and vDbgPrintEx
at levels 1 and 33 returned 1, 0 and 1 on component 77. WWXPDBG now
checks those values. The ordinary out-of-range print fallback follows
the ID 95 emulator reading and emits regardless of the masks. A native
re-read of ID 95, including its return value, is owed with default and
overridden WIN2000 masks. Native return readings are also owed for
0xffffffff and plain DbgPrint without an attached debugger, alongside
the debugger-attached and named-mask cases in record 0108.

The boot walker starts at 0x5d1e92. The vector's path pointer is
0x437108 (`Session Manager\Debug Print Filter`). The first row is
0x5d48d8, name pointer 0x4370f8 (`WIN2000`), destination 0x476070.
The 94 named component rows run from `SYSTEM` at 0x5d48ec through
`PRINTSPOOLER` at 0x5d5030. For ID N the vector address is
`0x5d48ec + 0x14 * N`, and the destination is
`0x47c558 + 4 * N`. For example, `IHVDRIVER` is at 0x5d4f18 and
writes 0x47c694. Slot 94 has a mask at 0x47c6d0 and no vector row.
The next vector row at 0x5d5044 is for WMI. No entry names `DEFAULT`.

The vector entries have zero length and type pointers. The boot
walker defaults capacity to four at 0x5d1de6, uses the smaller of the
value length and that capacity at 0x5d56fb, and copies raw bytes at
0x5d1e48. Zero-length data leaves the old bytes alone. XP accepts a
different value type, takes the low four bytes of a long value and
preserves the tail of the destination for a short value. A missing key
or value leaves the initial mask alone.

The registry host models seed a normal value, an absent value, an
oversized REG_BINARY and a short REG_DWORD. The Windows 95 test also
sets `DEFAULT` and verifies the unnamed slot remains zero. The NT host
and Windows 95 debugger tests clear WIN2000 and exercise unconditional
print. The 98-family test does the same with all three forms, then calls
initialize again after changing a mask to verify startup does not reread
the registry.

## Guest readings owed

- NT 3.1 through 4.0. Start WDMHOST with only selected masks set.
  Check the E9 sink and log ring with a hosted driver, the three
  extended forms with the global bit clear, and both import and runtime
  bindings of the narrow and wide formatters. Change a bit in memory
  and verify a fresh load reads the original registry value.
- Windows 95 retail and OSR2. Use a boot registry key and exercise
  WINWDM's debug port with a hosted driver. Check component filtering
  and the unconditional ID with WIN2000 zero. Read narrow/wide
  conversion with IFSMgr initialized, and confirm absent values keep
  their defaults.
- Windows 98 FE, SE and Me. Confirm the WKW120 detector and replacement
  tables register before the probe driver's imports resolve. Check
  static and runtime addresses, forced output via the VMM debugger,
  each formatter's exact-fit and overflow behavior, and the filter
  values loaded at startup. Out_Debug_String emits each non-NUL text
  span of counted output. Embedded NUL bytes are not emitted by that
  sink.

The cross-width NLS checks model a single-byte Windows-1252 code page.
ANSI input conversion presently processes one byte at a time. DBCS
lead/trail pairs have not been read end to end.
