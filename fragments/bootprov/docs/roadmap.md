<!-- note to task 4.6 -->
  The host at the system's start, for rdc-usb-windows's NT driver disk (its task 19.5, its design record 0068): design record 0035 (proposed; questions 378 to 382): `WhReadFile` takes an image no file gives from a boot provider by its base name (`src/include/wk_boot.h`), an internal request hosts the `Drivers` keys not yet hosted, a bounded wait (`BootQuietMs`, `BootWaitMs`) ends the start and the request, and the host may be a boot start service. Built for the build host's test only (`hpure_test`); not read in a guest.
<!-- question 378 -->
378. **Where the host takes an image no file gives** (task 4.6; design record 0035, section 2). (a) From a provider device it asks by base name, only where the file does not open; (b) from boot-loaded modules found through the kernel's module list. **Recommended: (a)**: documented calls only; nothing changes where files open. **Decided** under the maintainers' standing instruction: (a); delegated.
<!-- question 379 -->
379. **Who may ask the host to host the new keys** (task 4.6; design record 0035, section 3). (a) A kernel driver, by an internal device control; (b) also a program, through `HOSTCTL`. **Recommended: (a)**: the case is a boot provider's, and a program has `HOSTCTL restart` already. **Decided** under the maintainers' standing instruction: (a); delegated.
<!-- question 380 -->
380. **The wait's values** (task 4.6; design record 0035, section 4). (a) `BootQuietMs` and `BootWaitMs` in the host's key, absent meaning no wait; (b) fixed in the code. **Recommended: (a)**: the installer of the boot case writes them, and every other system is unchanged. **Decided** under the maintainers' standing instruction: (a); delegated.
<!-- question 381 -->
381. **A failed load at the start tried again by the request** (task 4.6; design record 0035, section 3). (a) Yes, a driver not loaded is tried again; (b) only keys made after the start. **Recommended: (a)**: at a boot start a driver's file never opens. **Decided** under the maintainers' standing instruction: (a); delegated.
<!-- question 382 -->
382. **The names of the start's protocol** (task 4.6; design record 0035, section 7): `\Device\WdmHostImages`, `WK_BOOT_IOCTL_IMAGE`, `WK_BOOT_IOCTL_HOST`, `WK_BOOT_IMAGE`, `wk_boot.h`, `BootQuietMs`, `BootWaitMs`. Drafts, for the maintainers' wording.
