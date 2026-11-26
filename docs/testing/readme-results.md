# Test results moved from README.md

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The guest and host results the imported `README.md` stated, moved here at the maintainers' answer to roadmap question 14 (maintainers: "Accept all (Recommended)"), so that `README.md` says what the software does (`AGENTS.md`, "Commits and tracked text"). Each piece is the README's own text, word for word, under the README section it came from; only its links into `src/` are rewritten to be relative to this folder. Every reading is on QEMU, as `src/qa/RESULTS.md` says; none was taken again for this record.

## From the section "PCI test device"

The path through the PC's ISA port space on a uniprocessor x86 PC whose NT HAL has no PCI bus handler was exercised on Microsoft NT 3.1.

## From the opening paragraphs

The original WDMHDA 0.26 audio driver failed to load on Microsoft NT 3.1, 3.50, 3.51 and 4.0 with WINWDM installed. It requires PortCls, the general WDM DMA adapter interface and other kernel services. [Guest loader results](../../src/qa/evidence/wdmhda-native-load.txt) - [Binary import audit](../../src/qa/evidence/wdmhda-imports.txt)

Microsoft's unchanged `ICHAUD.SYS` 4.90.2509.1 also failed its native load test on NT 3.1, 3.50, 3.51 and 4.0 with WINWDM 6.0 installed. QEMU exposed the Intel AC'97 controller listed in its INF. NT 4.0 supplied all 19 imported kernel and HAL names. The driver also imports eleven PortCls services. [AC'97 driver identity, loader results and imported services](../../src/qa/evidence/ich-audio-nt.txt)

On Windows 98 First Edition, Microsoft's original USB host and hub drivers used the built-in NTKERN to enumerate two external hubs while WINWDM was active. The original FE USB audio driver played 48,000 stereo frames through the stock FE streaming stack. A separate Windows 98 Second Edition reference played through the original Intel AC'97 driver and the SE class stack. Both QEMU recordings contained the requested tones on the correct channels. On NT 4.0 with WINWDM's optional PortCls provider, the loader stopped at the missing `PcRegisterSubdevice` import. [First Edition USB transfers](../../src/qa/evidence/win98fe-usb-native.txt) - [First Edition USB audio](../../src/qa/evidence/win98fe-usb-audio.txt) - [Second Edition AC'97 audio](../../src/qa/evidence/win98se-ichaud-native.txt) - [NT loader result](../../src/qa/evidence/nt4-portcls-ichaud.png)

All six selectable targets passed live PCI I/O in eleven Microsoft guest configurations. Each of the 66 installed kernel images matched its selected distribution image. The matrix covers Windows 3.0, 3.1, standard 3.11, Windows for Workgroups 3.11, Windows 95 retail and OSR2, Windows 98 First Edition, and NT 3.1, 3.50, 3.51 and 4.0. The First Edition kernel and USER32 both identified build 4.10.1998. [Guest results](../../src/qa/RESULTS.md) - [Windows 98 FE disk identity and six targets](../../src/qa/evidence/win98fe-targets.txt) - [NT 3.50 installation](../../src/qa/evidence/nt350-media.txt)

## From Install

All six target selections passed on each system.

## From Loading a SYS on native NT

Retry, conflicting filenames, third-party service ownership, failed starts and cleanup after restart were tested on NT 3.1, 3.50, 3.51 and 4.0.

[Native driver management](../../src/qa/evidence/native-driver-manager.txt)

On NT 3.50, 3.51 and 4.0, the original Microsoft `HIDPARSE.SYS` from Windows 98 FE decoded three QEMU USB keyboard reports. NT 3.1 rejected the same image with error 193. Windows 98 FE also delivered live USB keyboard input to Notepad through its own HID stack. [Original driver identity, captured keys and per-guest results](../../src/qa/evidence/vendor-hid-input.txt)

## From Native NT SCSI miniports

The same compiled test miniport reached its adapter search callback on NT 3.1, 3.50, 3.51 and 4.0. A PCI registration for the emulated NCR 53C810 retained its hardware IDs and reached the callback on 3.50, 3.51 and 4.0. NT 3.1 rejected that registration before searching for an adapter.

[Native SCSI registration results](../../src/qa/evidence/scsi-registration.txt)

## From Native NT common-buffer DMA

The same SYS used QEMU's EDU PCI bus master to write 4,096 bytes to device memory and read them back into a separate destination on NT 3.1, 3.50, 3.51 and 4.0. Every byte matched.

- [Guest measurements](../../src/qa/evidence/nt-edu-dma.txt)

## From Native NT line interrupts

In QEMU, the same SYS connected and disconnected twice on NT 3.1, 3.50, 3.51 and 4.0. Each interrupt raised by the EDU device reached the handler and was acknowledged. The NT 3.51 HAL reported its own PCI interrupt number, 0x14, for the firmware line numbered 10. This test used the vector supplied by each guest HAL.

- [Interrupt measurements](../../src/qa/evidence/nt-edu-interrupt.txt)

## From PortCls on native NT

An independent SYS selected a real QEMU PCI interrupt from a sublist, synchronized callbacks at the hardware interrupt level, and verified Normal, All and Repeat dispatch on the four native NT releases. [Native audio class results](../../src/qa/evidence/nt-portcls-interrupt.txt)

## From Kernel Streaming on native NT

[Native NT 3.1, 3.50, 3.51 and 4.0 results](../../src/qa/evidence/nt-ks-properties.txt)

On all four NT releases an independent client rejected an unsupported sample rate, negotiated stereo 16-bit PCM at 48,000 Hz, and verified wildcard, size-query and short-buffer behavior.

[Format negotiation results](../../src/qa/evidence/nt-ks-properties.txt)

On NT 3.1, 3.50, 3.51 and 4.0, two independent pin handles exchanged 512 PCM bytes through a software loopback filter using the standard KS write and read controls. The test filter supplies the kernel-mode packet transport. [Native pin creation and packet verification](../../src/qa/evidence/nt-ks-properties.txt)

The original First Edition KS module exports 101 names. Its PortCls module imports 29, of which the current KS provider supplies four.

[First Edition class comparison](../../src/qa/evidence/win98fe-class-coverage.txt)

## From Native USB descriptor helpers

Its build and export names have been checked. Live hardware transfers through this module are unverified.

## From WDM driver host on native NT

(QEMU-tested on NT 3.1 and 4.0; NT 3.50 and 3.51 were not run)

In QEMU the unchanged Microsoft `ICHAUD.SYS` 4.90.2509.1 started on the emulated Intel AC'97 controller on NT 4.0 and NT 3.1 and played three seconds of 997/1511 Hz stereo through its WavePci port without a gap. [Logs, file hashes and recordings](../../src/qa/evidence/host-ichaud-nt.txt)

The unchanged Microsoft `ES1370MP.SYS` also started on NT 4.0 and played through its WaveCyclic port with `IoGetDmaAdapter` buffers. It selects the DAC1 rate with byte writes to the control register, which QEMU's ES1370 model drops (every rate played at 5512 Hz). With the per-driver `PortQuirks` value 2 (`HOSTCTL install ... /quirks 2`) the host writes such bytes as read-modify-write DWORDs, and 11,025, 22,050 and 44,100 Hz streams played at the right pitch and speed; QEMU's ES1370 output still has occasional 10 ms dropouts. Real hardware needs no quirk. `PortQuirks` value 1 logs a driver's port writes. [ES1370 evidence](../../src/qa/evidence/host-es1370-nt4.txt) - [WDM page classification](../../src/qa/evidence/wdm-classification.csv)

## From WinMM programs: WDMWAVE.DLL

On NT 3.1 four demand-start runs passed without a stop, and with `HOSTCTL boot` (system start) the host started with the kernel and NT 3.1's logon sound played through `ICHAUD.SYS`.

[NT 3.1 start-up evidence](../../src/qa/evidence/host-nt31-start.txt)

Sound Recorder, `sndPlaySound` and the NT 4.0 logon and logoff sounds played through the unchanged `ICHAUD.SYS`; waveIn recorded at 11,025 to 48,000 Hz. Over ES1370MP.SYS's WaveCyclic port the driver played 48,000, 44,100, 22,050 (8-bit mono) and 11,025 Hz (mono) streams at the right pitch with headers returned in time, and recorded at 11,025 to 44,100 Hz, in QEMU runs with `-icount` (without it, the loaded test machine stalled the guest for seconds while QEMU's ES1370 kept consuming in real time, which garbled WinMM and HOSTCTL alike).

[WaveCyclic evidence](../../src/qa/evidence/host-winmm-wavecyclic.txt) [WinMM, capture, KS event and AddReg evidence](../../src/qa/evidence/host-winmm-nt.txt)

## From USB drivers through WINUSB

In QEMU on NT 4.0 the test driver `WKUSBT.SYS` (`src/qa/usb_test_drv.c`, an ordinary WDM USB function driver that imports `USBD.SYS`) passed all 14 checks on a `usb-bulkperf` device behind xHCI: descriptors, configuration, vendor request, bulk OUT and IN (buffer and MDL), interrupt IN, four transfers in flight, the device's own byte counters, `GET_STATUS`, `IoCancelIrp`, `RESET_PIPE`. On a `usb-audio` device it selected the streaming alternate setting and sent 125 isochronous URBs of 16 packets: no packet error, and QEMU's audio output had the 1 kHz tone for 1.98 s at 82 dB SNR without a gap. [USB bridge evidence](../../src/qa/evidence/host-usb-urb.txt) - [isochronous](../../src/qa/evidence/host-usb-iso.txt) - [first stage](../../src/qa/evidence/host-usb-bridge.txt)

## From WDM driver images on Windows 95 and 98 (first stage)

In QEMU, the test driver `WKLOADT.SYS` (built as an ordinary NT driver) loaded, answered its control request and unloaded on Windows 95 and Windows 98; `ICHAUD.SYS` linked except for its eleven PortCls imports, so it is not started.

[Loader evidence](../../src/qa/evidence/vmm-pe-loader.txt)
