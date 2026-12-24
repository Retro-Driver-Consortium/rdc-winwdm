# 0203 - WDMWAVE.DLL: the host started by a program of its own

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"), an independent review of the record with its code agreeing.

Amends record [0049](0049-hosted-winmm-wave-and-midi.md) (`startHost`) and record [0181](0181-software-mixer-and-volume-control.md) (its note that `startHost` waits within the loader's lock).

## 1. What was wrong

With the host on demand start (after `HOSTCTL early off`, or a host that an earlier setup left so), `WDMWAVE.DLL` started the service on a thread of its own and waited five seconds for it. WinMM calls the driver within the loader's lock. No new thread of the process begins there, and the thread could not have loaded NT 3.1's transport to the Service Control Manager. So the wait ran out, the program was told there was no device, and the host started only after the call had returned.

Read on NT 3.1 under QEMU with the 1.7 kit after `early off` and a restart: the first program's count of wave outputs took 10 seconds (the wave and the MIDI lists waiting in turn) and was 0, for a program that links `WINMM.DLL` and for one that loads it. The next program found the device. NT 3.51 and 4.0 showed no wait in the same readings.

## 2. The change

`startHost` runs `net start WDMHOST` with `NET.EXE` of the system folder, in a hidden console of its own and in the system folder, and waits up to ten seconds for that program to end. After a wait that ran out the process does not ask again, so that the wave and MIDI lists of one initialization do not wait twice. The other program has its own loader's lock, so the start goes on while the caller waits, and the devices are there when they are counted. No thread is made for it, and `WDMWAVE.DLL` no longer imports the service functions.

Unchanged: nothing is started when the host runs; `winlogon.exe`, `csrss.exe`, `services.exe` and `screg.exe` never ask; a user without the right to start services gets no devices.

A process that the Service Control Manager is starting, and that loads WinMM while it starts, cannot have the service started: the wait runs out, as before.

## 3. Test

`src/qa/wavemix_nt_test.c`, `hostStart`: with the host stopped, the first count of devices starts `NET.EXE` hidden, makes no thread and finds the devices; with the host running nothing is started. It fails with the earlier code. Guest readings: [hosted sound readings for 1.8](../testing/hosted-sound-1.8.md).
