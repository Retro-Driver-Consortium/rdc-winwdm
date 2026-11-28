# 0056. Publish hosted children after driver registration

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: proposed.
Roadmap: none in WINWDM. The storage guest reading is task 5.3-R in
rdc-usb-function-drivers.

## 1. Evidence

CONFIGMG can call the configuration handler supplied to
CM_Register_Device_Driver before that service returns. CONFIG_START queues
WDM startup, which queues BusRelations. The relations worker previously used
the presence of a native handle as sufficient permission to register an
enumerator and request reenumeration on that handle.

In the Windows 95 OSR2 emulator trace, the hub's driver registration returned
before its enumerator was registered, and CONFIGMG called that enumerator.
The storage function's START_DEVICE and BusRelations ran through the handler
supplied during driver registration, but no registration return was logged.
CONFIGMG accepted the storage reenumeration request without delivering
CONFIG_ENUMERATE in that trace. A separate fault control delivered it before
registration returned, so the trace leaves CONFIGMG's internal reason for
omitting delivery open.

The Windows 95 DDK (WIN95_DDK) file `DOCS/PROGUIDE/PNP.DOC`, SHA-256
`5f350a4e3bb2777155745f188fc006a0bc72d6805ea592c708fe41634a039157`,
describes asynchronous delivery and deferred handle validation in the
CONFIGMG_Reenumerate_DevNode entry. A successful return records submission.

## 2. Publication gate

Allow WDM startup and BusRelations to proceed during driver registration.
Keep any early child publication pending until CM_Register_Device_Driver
returns success for that node. Wake the worker on success. With CONFIGMG,
the worker submits this deferred request through the native appy slot from
record 0004, section 3.9.1. The in-process tree uses inline enumeration.
When the driver was already registered and there is no native work pending,
BusRelations can request publication directly.

Recheck the parent's registration, state, handle and device ID before
queued appy work runs. Cancel publication-only work when no publishable child
remains. Preserve native removal and its reenumeration ahead of addition
work. A stop defers publication until restart, and removal discards it.
The enumerator callback still owns native child creation. An accepted
request is not repeated to poll for delivery.

## 3. Readings

Exercise reentrant CONFIG_START and a completed BusRelations before
registration returns, successful and failed registration, one publication
after success, a stopped or removed parent, a vanished child and descendant
removal debt while publication is queued. Read the OSR2 stick leg with the
default IDE CD-ROM and the shipping shim. Require the disk devnode, IOS
attachment, drive letter, read and write compares, and pull and replug.
