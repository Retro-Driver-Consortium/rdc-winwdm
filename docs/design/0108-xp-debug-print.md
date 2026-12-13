# 0108 - XP diagnostic formatting and startup filter masks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed after independent design review under the maintainers' blanket decision.

The XP contracts of records 0004, 0041, 0042 and 0063 apply to the
driver-visible diagnostic formatter on every backend. Share the parser
between the runtime and debugger wrappers. Keep the host's own log
formatting and the existing output sinks. Count buffer capacities in
destination units and retain the debugger's 512-byte output ceiling.
Test narrow, wide, bounded and debugger entry points against XP SP3 x86
ntoskrnl.exe, version 5.1.2600.5512, SHA-256
6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf.
Use the XP DDK 5.1.2600.1106 declarations for the public contracts.

The debugger entry at 0x427f84 bypasses its query when the component is
0xffffffff. The query at 0x420e4d still selects only the WIN2000 mask for
that ID and returns STATUS_INVALID_PARAMETER_1 for an ID outside XP
SP3's 95 slots. Ordinary queries combine the global and component masks. The earlier
ID 95 reading emitted despite the query's invalid-ID status. See the
default-mask print behavior and owed comparison below. The 98-family
supplement publishes the missing prefixed print,
query and setter alongside its existing debugger names. Its default
diagnostic replacements follow the level entry and the class and private
aliases. The host binder and its routine lookup use the portable runtime
on each pre-2000 NT host. Existing native bindings on the 2000 stub keep
their provider.
The setter at 0x585dec changes a mask in memory.

At backend startup read the system's Debug Print Filter key under
Control\Session Manager. XP's control vector at 0x5d48d8 through 0x5d5030
lists WIN2000 and the 94 component names in order. The last component
slot (94) has no startup value, and the vector contains no DEFAULT
entry. Its mask destinations have null length and type pointers. The
boot walker at 0x5d1de6, 0x5d56fb and 0x5d1e48 copies up to four bytes,
preserving any remaining bytes and accepting the type as supplied. Keep
the initial global value of one and component values of zero when no
bytes are read. Apply the same rules on the NT host, Windows 95 and the
98-family supplement using each registry provider. Setters never write
the key.

Host tests seed present, absent, short, long and differently typed
values, verify the three print entry points' bypass with WIN2000 clear,
and verify the query still reads WIN2000. Guest readings exercise the
real boot registry and each backend's debugger sink.

## Default-mask print results

A native XP SP3 x86 reading with default masks and no attached kernel
debugger returned 1, 0 and 1 for WWXPDBR's three calls on component 77
at levels 0, 1 and 33, respectively. An ordinary extended print returns
one when its filter passes and zero when filtered. The 98-family
supplement returns one on a pass even when no sink is installed.
Levels below 32 select a bit and higher levels supply the mask.
An ordinary component outside the table prints whatever the masks
hold, as the emulated ID 95 reading shows, and returns one. Named
components combine their masks with WIN2000 as before. The public
query still reports an invalid ID for out-of-table ordinary components.
The unconditional 0xffffffff print takes XP's ordinary print path after
the bypass and returns one when it prints; the emulator's zero was its
own debugger-success return. A native reading is owed. The 2000 adoption
fallback uses its existing fixed error-bit filter and returns one on
emission. Each implementation keeps its own output sink.

Host cases check both output and return values for the three probe
levels, mask boundaries, the available named and global masks, and
the supplement's filter results without a sink. Owed readings include
the updated WWXPDBG on each legacy provider, with the fixed error-bit
fallback on 2000 adoption read separately. Read native XP ID 95 output
and return values with default and overridden WIN2000 masks, the native
0xffffffff return, and returns with named masks or a kernel debugger
attached. Read plain DbgPrint's native return without a debugger as
well. Read the ordinary prefixed variant and the 98-family path without
a supplement sink.
