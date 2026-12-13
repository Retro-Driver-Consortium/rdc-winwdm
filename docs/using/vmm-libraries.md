# Libraries for drivers hosted by WINWDM.386 on Windows 95

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Wording approval is recorded in roadmap question 566. Where `WINWDM.386` looks for a library that a hosted WDM driver imports (a module other than `ntoskrnl.exe` and `hal.dll`, such as an export driver), for an installer that installs one, as rdc-usb-windows' installer would install the HID class stand-in. The design is design record 0020.

## The folder

`WINWDM.386` loads a library only from its own folder, never from `SYSTEM32\DRIVERS` or `SYSTEM`, but `USBD.SYS` (below):

- the folder of the file named by the string value `StaticVxD` of `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\VxD\WDMKIT`, which RDC WinWDM's installer writes as the folder it installed to followed by `WINWDM.386`; the value is taken only when it is plain ASCII and names a drive and a folder (as `C:\WINDOWS\WINWDM\WINWDM.386`);
- else `<the Windows folder>\WINWDM\`, which is also the folder RDC WinWDM's installer installs to.

`USBD.SYS` is looked for in `<the Windows folder>\SYSTEM32\DRIVERS\`, then `<the Windows folder>\SYSTEM\`, then RDC WinWDM's own folder, and the first found is used (design record 0024): the system's own copy where it has one, as the Windows 95 USB supplement installs it, or the one an installer put in `SYSTEM32\DRIVERS`. A copy found there that cannot be read whole or loaded is not passed over for the next folder's. Its imports of `NTPNP.SYS`, which the supplement's copy makes, are answered by `WINWDM.386` itself. In the experimental Windows 3.1 and Windows for Workgroups 3.11 host planned for release 2, a file is found only where it was read when Windows started: `USBD.SYS` in `SYSTEM`, named by a `Preload` line (`win3x-driver-host.md`).

`WINWDM.386` only reads that value; an installer of a library reads it the same way to find the folder, and copies the library there under the name its importers use (`HIDCLASS.SYS`, for example). A library's name is a file name only: no path, drive or wild card.

## What happens to a library

- It is loaded when stage 2 starts the first driver that imports it, and stays loaded until Windows shuts down. Its `DllInitialize`, where it has one, is called once, with the registry path `System\CurrentControlSet\Services\WinWdm`.
- A library that cannot be loaded (not found, not a valid image, using structured exceptions, importing a name that cannot be linked, a failed or forwarded `DllInitialize`) is not tried again until Windows restarts; stage 2 does not start a driver that imports it. The reason is written to the debug output as a line starting `WINWDM loader: library`.
- The first stage's test loads (`LOADTEST.EXE`) use a library only once stage 2 has loaded it.
