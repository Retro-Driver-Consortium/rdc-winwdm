# NDIS 6 PCI miniports on route C: readings (record 0118, task 6.26-R)

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The subject is QEMU's `e1000` (8086:100E) with Windows 7 x86's own driver `E1G60I32.SYS` 8.4.1.1 (SHA-256 `677f7b32c7a45c26f2f0db67ffb526e9742e4b3a8beaea7b814cbca2f56d6d5a`), hosted on Windows XP SP3 x86 by `WKN6.SYS` (route C) over XP's own NDIS 5.1. The vendor file stays outside the repository. Every reading is an emulator reading, on QEMU with WHPX, single; the rig's QEMU line gives the guest two processors (`-smp 2`).

## The package and the guest

| File | SHA-256 |
|---|---|
| `E1G60I32.SYS` | `677f7b32c7a45c26f2f0db67ffb526e9742e4b3a8beaea7b814cbca2f56d6d5a` |
| `WdfCoInstaller01009.dll` (the KMDF 1.9 coinstaller; `WKN6.SYS` imports `WDFLDR.SYS`) | `7a6bf1f950684381205c717a51af2d9c81b203cb1f3db0006a4602e2df675c77` |
| `e1g60xp.inf` (Windows 7's `nete1g32.inf` cut to `PCI\VEN_8086&DEV_100E`, service binary `WKN6.SYS`, `Parameters\WkNdis6Image` = `E1G60I32.sys`) | `23d69248f0092b50c398899da048e2826a24de688ded3f795b701d269a88aabd` |
| guest base (XP SP3 x86, q35) | `64ada103fcdc03215e38f7a6fb407536a9c92280d20468cda0af0a12ffabd5f0` |
| `qemu-system-x86_64.exe` | `00ace5be5e357c1a50ca5c8008dc990ae7b3610f900ca279b90712518ae57776` |

Each reading installs the package, then checks DHCP, pings of 32 bytes (8), 1400 bytes (20) and 8000 bytes (4) through XP's TCP/IP, disables and enables the device, and checks DHCP and pings again; the debug console (port 0xE9) carries the loader's and the hardware code's lines.

## Readings

| Leg | `WKN6.SYS` (source) | What was read |
|---|---|---|
| b2 | `adbe7bfec35d3e5b06e99b4161b6a2b4d503d2764c4adc1948bfeaf5516ca608` (b14beb64) | Bug check 0x7E (0xC0000005) at image offset 0x8D81, inside the inline CPUID of the processor topology read at the loader's start: the WDK 7.1 optimizer kept a pointer in EDX across CPUID. Debug console: `WKN6: entry` only. Fixed by the compiler intrinsic (record 0118, section 3). |
| b4 | `5b54074723987fd5f2e99be447c48603d6657e3c97f2ae3ab9703735a1bc8176` | Not a reading of the driver: the guest's own Found New Hardware wizard for its VGA controller hid the install's signing dialog and the install never ran (debug console empty). |
| b5 | `6d38d113d0f78ff1a41d1050ead048f17cec01fe1bb31d5101135da9f717474f` (75dce53f) | Install exit 0; the device started, problem 0, service `E1G60`; DHCP passed at the first try; pings 8/8, 20/20 at 1400 bytes, 4/4 at 8000 bytes; disable and enable exit 0; DHCP passed again; pings 8/8. Debug console: `WKN6: entry`, `WKN6: image read status=00000000`, `WKN6: image DriverEntry status=00000000`, `wkndis6: PCI adapter, 5 descriptors, bus interface kept` at the first start and again at the enable; no refusal line and no failed `MiniportInitializeEx`. |
| f1 | `5ebadfefe5531033781c3dd1ee57e173e24cfe5b1a72fe1d19b66b0e6c38ca3c` (fea30920) | As b5: install exit 0, DHCP at the first try, pings 8/8, 20/20 at 1400 bytes, 4/4 at 8000 bytes, disable and enable exit 0, DHCP again, pings 8/8; the same debug console lines. |
| f2 | `aabc05c16312241fd0b3a7dae43d8dd4d0aca59ae74e8b542d6d7b82c868732f` (88aa432d) | As b5, every step passing (8000-byte pings 4/4); the same debug console lines. |
| g6 | `4043774643cd5f4de0216097b601d05203b5894b9eb9ac2dc841281fbff4a55a` (9528a35f) | As b5, every step passing (DHCP at the first try, pings at 32 and 1400 bytes, disable and enable exit 0, DHCP and pings again); log SHA-256 `d8326d869f5a78917c5dc1b1e0807cd8be2597a75ebe24d28373a05d5ebabb44`. The image takes no queued DPC back (record 0118, "Interrupt rundown" and "Miniport timers"); the races that change needs more than one processor at the wrong instant, so the change itself is read on the host (record 0118, section 5) and this leg shows the rundown on a running system. |

Owed: Windows 2000 and XP x64 (the x64 loader still refuses vendor images, record 0089); Windows 7's Intel 4965 driver `netw5v32.sys` on the `iwl4965` model, which needs the Native 802.11 face of records 0115 and 0122.
