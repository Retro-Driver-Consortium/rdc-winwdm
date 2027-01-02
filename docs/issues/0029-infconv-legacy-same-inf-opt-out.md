# 0029 - INF Converter: pre-Vista conversion drops a same-INF PciASPMOptOut Need

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in 1.11.0.0, held by host tests: a Need that the same INF has as a section stays, and its registry data with it. Without such a section nothing has changed.

## On what

A synthetic driver package with `Include=machine.inf` and `Needs=PciASPMOptOut` in its install section and a same-INF `[PciASPMOptOut]` section with an `AddReg` directive. The host fixtures use a synthetic NDIS 6 miniport image to exercise the 9x binding.

## What was seen

For pre-Vista targets v1.4 drops the opt-out Need. With that Need alone it also drops `Include=machine.inf`. The local registry entries become unreachable from the install section. Ordinary XP conversion omits the registry data, while XP route C can still write the now-unreferenced section and its data.

When the same list also names the external `VWiFiBus.CopyFiles` Need and includes `netvwifibus.inf`, the NDIS 6 binding on Windows 95, 98 SE and Me can refuse conversion with "NDIS 6 cannot resolve one service image and loader destination". The retained `machine.inf` Include leaves the binding uncertain about what the install section adds.

## Cause

Up to 1.10 the v1.4 opt-out rewrite treated the Need as a system registration even when a local section has the same name. Section 6.1 of [design record 0111](../design/0111-inf-converter.md) has the rule as it is now. The inbox opt-in change is covered by [issue 0028](0028-infconv-aspm-opt-in-machine-inf-needs.md).

## What stays

A package can also bring a `machine.inf` of its own that has the section. For Windows before Vista both directives are still dropped then, as in 1.10: the file is copied, and its settings are not applied. A host case holds this.
