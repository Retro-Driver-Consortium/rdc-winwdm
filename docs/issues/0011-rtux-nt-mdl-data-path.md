# 0011 - Windows 98 SE and Me RTUX USB data path

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open. Single QEMU readings on UHCI with the RTL8153 model and
the Windows XP RTUX USB miniport under WKN51R native adoption. The
readings used the native buffer path. The current WKN51R can translate
NT-form buffers under [0129](../design/0129-wkn51r-mdl-buffers.md).
The translated RTUX USB data path on these systems remains unread; removed with networking in v1.4 (record 0172).

- On 98 SE, fix 1 restored 500 ms PHYSTATUS polling. The capture contains
  two all-zero transmitted frames and no bulk IN was observed. The final
  images registered the layer and returned zero from image entry, with
  the polling check passing and DHCP, ping and TFTP failing.
- On Me, the final images returned zero from image entry, then Me
  displayed page fault `0E:0028:C1523912` during cold attach. The faulting
  module is unknown and the guest stalled before a traffic reading.
  The fault address has page offset 0x912. In the vendor image the `rep
  movsd` of the inline buffer copy is at RVA 0x912 (image base 0x10000),
  on the path that takes offset +0x0C of the buffer descriptor for a
  mapped address when byte +6 has bit 0 or bit 2 set; a native
  descriptor holds its length there. The stub did not log the image's
  mapped base and no fault frame was kept, so the match is an inference
  and the fault is not located; a reading that logs the mapped base
  settles it. Before the periodic timer change the medium stayed
  disconnected on Me and no frame was sent, so this path was not
  reached; with the change an adopted `rtux86xp.sys` can show this fault
  on Me once the link comes up. Until this issue is closed the image
  should not be adopted on 98 SE or Me.
- The miniport uses the NT MDL layout for native NDIS buffers. Static
  analysis found inline TX accesses and an RX length store beyond the
  native descriptor. USB use of the hosted route in
  [0113](../design/0113-nt-only-ndis-miniports-on-98.md) needs a separate
  design. The 98 SE RX arm and dispatch path remain untraced.

[Job IDs, image hashes and observations](../testing/rtux-xp-gaps.md#rtl8153-follow-up-readings)
