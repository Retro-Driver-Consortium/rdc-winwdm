<!-- question 509 -->
509. **Common imports at boot** (task 1.5; design record 0041, section 3.1 and record 0042, section 4.11). (a) Exclude four WMI forwarders from the supplement's boot import set and register at `Device_Init` before CONFIGMG; (b) defer registration until the full set binds. **Recommended: (a)** because boot devnodes can need the exports before CONFIGMG initializes. **Decided** under the maintainers' standing instruction: (a); delegated.

<!-- question 510 -->
510. **One import address table per module** (task 1.5; design record 0041, section 3.2 and record 0042, section 4.11). (a) Link the supplement with the generated import libraries alone and alias the C declarations to the same slots; (b) keep the second provider of import-library symbols. **Recommended: (a)** because the loader must bind every slot the initializer and the supplement can call. **Decided** under the maintainers' standing instruction: (a); delegated.

<!-- question 511 -->
511. **XP USBSTOR data import** (task 1.5; design record 0041, section 4.8). (a) Supply the 98-family private application address ceiling as a data cell when the native name is absent; (b) use the XP value on every host; (c) omit the import. **Recommended: (a)** because the ceiling describes the running system and a caller imports the address of the cell. **Decided** under the maintainers' standing instruction: (a); delegated.

<!-- question 554 -->
554. **USBD spelling on the 98 family** (task 1.5; design record 0041, section 4.9). (a) Add the undecorated name beside an installed native provider only if that name is absent, using its decorated address or the opt-in URB builder if neither spelling exists; (b) register the approximation at once without checking the library; (c) change the system file. **Recommended: (a)** because it preserves the system's class library and existing names and keeps the target resident. **Decided** under the maintainers' standing instruction: (a); delegated.

<!-- note to question 470 -->
    The import check now prefers the module-qualified catalogs `ntoskrnl.exp` and `hal.exp` for Windows 98 First Edition, Second Edition and Me. It falls back to `ntkern.exp` when the corresponding catalog is absent. The three `ntoskrnl.exe` imports of `WKWLTEST.SYS` are checked against `w98se/ntoskrnl.exp` and `me/ntoskrnl.exp` on those systems. See design record 0044, section 3.6, and [the catalog record](testing/ndis-51-catalogs.md).

<!-- note to task 1.5-R -->
  Emulator readings on Windows 98 First Edition, Second Edition and Me bound the supplement before CONFIGMG, dereferenced the XP USB storage data import and returned static and lookup WDM levels 1.00, 1.00 and 1.05. One Second Edition emulator reading started XP USBSTOR and verified file read and write through the native storage mapper. First Edition retried in Safe Mode and Me's desktop attach produced no storage child in the device report. XP USBSTOR start and I/O on those two systems, and XP ES1370MP start, playback and capture on all three, remain owed. The six question 502 imports were refused with the supplement active. The object and registry checks remain owed. See `docs/testing/wdm-120-xp-drivers.md`.
