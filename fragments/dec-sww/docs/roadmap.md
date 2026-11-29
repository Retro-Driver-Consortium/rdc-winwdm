<!-- question 574 -->
574. **RDC USB release 1 and WINWDM.** Which systems and repositories ship in release 1? **Answered** (maintainers). RDC USB release 1 covers Windows 98 First Edition, Windows 98 Second Edition, Windows Me, Windows 2000, Windows XP, and the x64 targets already in scope, including Windows XP x64 and Windows Server 2003 x64. It ships rdc-usb-core, rdc-usb-windows and rdc-usb-function-drivers. Windows 95 retail and OSR2, Windows NT 3.1, 3.50, 3.51 and 4.0, and all WINWDM-based support come in a later release. Windows 98 First Edition USB support uses native WDM. Its NDIS 5 support comes with WINWDM in a later release. The later release includes the whole of rdc-winwdm: WINWDM.386, WDMHOST, the stream class, the NDIS host, WPA and the WDM 1.20 supplements. Work already done is kept. This supersedes question 573 and the earlier release 1 assignments for WINWDM.

<!-- note to question 573 -->
    Superseded by question 574. The answer above records the earlier decision. See the [later-release coverage list](testing/untested-later-release.md#windows-95-later-release) for the remaining Windows 95 work.

<!-- end of list in section ## Decided -->
- **RDC USB release 1 and WINWDM** (maintainers; question 574). Release 1 covers Windows 98 First Edition and later systems already in scope. All WINWDM tasks, readings and phase exits move to a later release. The earlier WINWDM release assignments, including question 573 and the earlier guest-reading decision, are kept as history.

<!-- question 575 -->
575. **Booting Windows 98 First Edition from USB.** Does release 1 include booting Windows 98 First Edition from a USB disk? **Answered** (maintainers). Booting Windows 98 First Edition from a USB disk moves to release 2. Native Windows 98 First Edition USB support stays in release 1. The Windows 98 Second Edition and Me USB-boot handoff remains open.

<!-- question 576 -->
576. **Camera work in questions 322 to 324.** When does the camera work covered by those questions belong? **Answered** (maintainers: "#20 camera Q322-324 release 2"). Release 2 covers the USBCAMD library, Win32 access to hosted stream minidrivers on Windows 95, and a capture driver for programs over the stream filters. The existing qualification conditions still apply.

<!-- note to question 322 -->
    Question 576 places the USBCAMD work in release 2.

<!-- note to question 323 -->
    Question 576 places Win32 access to hosted stream minidrivers in release 2. The enablement checks still apply.

<!-- note to question 324 -->
    Question 576 places the capture driver in release 2.

<!-- question 577 -->
577. **Windows 3.x walk-through items 17 and 21.** Where do these items belong? **Answered** (maintainers: "#21 and #17 stay with Windows 3.x"). Both items stay with the later Windows 3.x work. The item titles and task references remain to be identified.

<!-- question 578 -->
578. **Full NDIS.VXD table lookup.** Keep the existing WINWDM NDIS work and schedule the full lookup? **Answered** (maintainers: "#23 keep, release-2 task to do the full NDIS.VXD table lookup"). Keep the existing work and add release 2 task 6.12 for the full lookup.

<!-- question 579 -->
579. **Walk-through item 24.** In which release do its two parts belong? **Answered** (maintainers: "#24 both parts release 2"). Both parts move to release 2. Their titles and task references remain to be identified.
