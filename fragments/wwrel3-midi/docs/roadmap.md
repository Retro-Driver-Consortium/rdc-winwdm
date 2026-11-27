<!-- note to task 5.3-R -->
- [ ] 5.4 WinMM wave and MIDI over hosted KS filters on NT 3.1 to 4.0 and Windows 95 (rdc-usb-function-drivers record 0050, step 8). See [design record 0049](design/0049-hosted-winmm-wave-and-midi.md).
  - [x] NT implementation and host checks (record 0049, section 4 step 1). See [Hosted NT WinMM MIDI host checks](testing/hosted-nt-midi.md).
- [ ] 5.4-R Run the NT and Windows 95 emulator readings listed in record 0049, section 4. Gate NT 3.1 primary-slot takeover on its guest reading and Windows 95 enablement on safe Win16 and Win32 client-exit cleanup. Verify Windows 95 device IDs, shared driver lifetime and removal across restart. The Windows 95 legs remain owed for release 1 and depend on task 5.1-R and the live hosted wave and MIDI filters for the Windows 95 legs of rdc-usb-function-drivers task 7.12-R.

<!-- question 552 -->
552. **NT WinMM image and registration** (task 5.4; record 0049). (a) Extend WDMWAVE.DLL with independent wave and MIDI registrations; (b) ship a sibling DLL. **Recommended: (a)**, since it reuses discovery and pin opening. **Decided** under the maintainers' standing instruction: (a); delegated, advised by the drafting agent.

<!-- question 553 -->
553. **Windows 95 WinMM transport** (task 5.4; record 0049). (a) Win16 multimedia driver over the protected-mode API; (b) Win32 helper and thunk through DeviceIoControl. **Recommended: (a)**, since it uses the direct route from the Win16 multimedia driver to the loaded VxD. **Decided** under the maintainers' standing instruction: (a); delegated, advised by the drafting agent.
