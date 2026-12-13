#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Altered copies of src/kernel/stream.c, each shown to fail the host test of
its WDM side (src/qa/stream_kern_test.c; design record 0033, section 8).

Each copy changes one rule of the file in a copy outside the tree and builds
the test against it (the test includes the image's source named by -DSTREAM_C);
the unaltered file is built first and must pass. A copy the test does not fail
is a survivor, and the run fails. Run it where the test builds, a Linux build
host with GCC:

    python3 src/qa/stream_kern_alter.py [--cc gcc] [name ...]

With names, only those copies are run.
"""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)

# (name, what it alters, [(text of stream.c, its replacement)]); each text occurs once.
COPIES = [
    ("teardown-not-waited", "a close or the removal does not wait for the teardown mutex",
     [("static VOID teardownEnter(STRM_DEV *d) { KeWaitForSingleObject(&d->Teardown, Executive, KernelMode, FALSE, NULL); }",
       "static VOID teardownEnter(STRM_DEV *d) { (void)d; }")]),
    ("teardown-not-released", "the teardown mutex is never let go",
     [("static VOID teardownLeave(STRM_DEV *d) { KeSetEvent(&d->Teardown, IO_NO_INCREMENT, FALSE); }",
       "static VOID teardownLeave(STRM_DEV *d) { (void)d; }")]),
    ("completion-inline", "a read's IRP completed where its notification answered it, not by the device's thread",
     [("""    KeAcquireSpinLock(&d->StateLock, &old);
    InsertTailList(&d->Deferred, &r->DeferLink);
    --d->CompletePending;
    /* Signalled under the lock: once it is let go the thread may complete
     * this request, end and free the device. */
    KeSetEvent(&d->CompleteEvent, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&d->StateLock, old);
""", """    KeAcquireSpinLock(&d->StateLock, &old);
    --d->CompletePending;
    KeReleaseSpinLock(&d->StateLock, old);
    IoCompleteRequest(r->Irp, IO_NO_INCREMENT);
    reqRelease(r);
""")]),
    ("completion-not-signalled", "a listed IRP's thread is not signalled",
     [("""    KeSetEvent(&d->CompleteEvent, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&d->StateLock, old);
}""", """    KeReleaseSpinLock(&d->StateLock, old);
}""")]),
    ("signal-after-unlock", "the thread signalled after the lock is let go, when it may have ended and freed the device",
     [("""    KeSetEvent(&d->CompleteEvent, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&d->StateLock, old);
}""", """    KeReleaseSpinLock(&d->StateLock, old);
    KeSetEvent(&d->CompleteEvent, IO_NO_INCREMENT, FALSE);
}""")]),
    ("thread-ends-with-reads-to-come", "the thread ends once asked, though a read sent is still to be listed",
     [("exit = d->CompleteExit && !d->CompletePending;", "exit = d->CompleteExit;")]),
    ("thread-not-stopped-at-removal", "removal does not ask the thread to end",
     [("""        IoDeleteDevice(fdo);
        stopCompleteThread(d);""", """        IoDeleteDevice(fdo);
        (void)0;""")]),
    ("thread-keeps-no-reference", "the device's reference for its thread is not taken",
     [("""    HANDLE thread;
    devRef(d);
""", """    HANDLE thread;
""")]),
    ("thread-drops-no-reference", "the thread does not drop its reference when it ends",
     [("""    devRelease(d);
    PsTerminateSystemThread(STATUS_SUCCESS);""", """    PsTerminateSystemThread(STATUS_SUCCESS);""")]),
    ("thread-failure-releases", "a failed thread creation drops the reference a thread already made still holds",
     [("""        stopCompleteThread(d);
        return FALSE;""", """        stopCompleteThread(d);
        devRelease(d);
        return FALSE;""")]),
    ("attach-failure-leaves-thread", "a failed attach does not tell the thread to end",
     [("if (!d->Lower) { stopCompleteThread(d); devRelease(d);", "if (!d->Lower) { devRelease(d);")]),
    ("two-shares", "a read's IRP has two shares, not three (no dispatch's)",
     [("r->IrpRefs = 3;", "r->IrpRefs = 2;")]),
    ("cancel-routine-not-taken-off", "a completion does not take its cancel routine off",
     [("if (!r->CancelRoutineGone && IoSetCancelRoutine(r->Irp, NULL)) InterlockedDecrement(&r->IrpRefs);", "(void)0;")]),
    ("cancel-before-ignored", "a cancel that came before the cancel routine was set is not seen",
     [("if (irp->Cancel && IoSetCancelRoutine(irp, NULL)) {", "if (0 && irp->Cancel && IoSetCancelRoutine(irp, NULL)) {")]),
    ("cancel-lock-kept", "the cancel routine does not let go of the cancel lock",
     [("    IoReleaseCancelSpinLock(irp->CancelIrql);\n", "")]),
    ("admission-checked-first", "a create or control checks the device is not gone before it is counted in",
     [("""    InterlockedIncrement(&x->Active);
    if (!x->Gone) return TRUE;
    InterlockedDecrement(&x->Active);
    return FALSE;""", """    if (x->Gone) return FALSE;
    InterlockedIncrement(&x->Active);
    return TRUE;""")]),
    ("removal-no-rundown", "removal does not wait for the creates and controls in progress",
     [("while (d->FdoExt->Active) pPause(d);", "(void)0;")]),
    ("rearm-into-queued-dpc", "a timer set again while the DPC of its earlier expiry is still queued is set at once",
     [("    if (p->TimerInFlight) {\n        p->TimerDeferred = TRUE;", "    if (0) {\n        p->TimerDeferred = TRUE;")]),
    ("fired-timer-counted-out", "a cancel of a fired timer whose DPC is still to run answers that its routine will not come",
     [("    p->TimerInFlight = TRUE;\n    return FALSE;", "    p->TimerInFlight = TRUE;\n    return TRUE;")]),
    ("tick-dpc-taken-back", "the tick's stop counts out a fired tick on KeRemoveQueueDpc's TRUE",
     [("if (KeCancelTimer(&d->Tick)) --d->TickOutstanding;", "if (KeCancelTimer(&d->Tick) || KeRemoveQueueDpc(&d->TickDpc)) --d->TickOutstanding;")]),
    ("filter-finished-with-pins", "a filter's instance closed at its own close, with pins still open on it",
     [("done = f->Closed && !f->Pins && !f->Finishing;", "done = f->Closed && !f->Finishing;")]),
    ("filter-not-finished-by-pin", "the last pin's close does not finish a filter closed before it",
     [("    if (f) filterFinish(f);\n", "")]),
    ("instance-closed-twice", "removal's close of a filter's instance is sent again at the filter's close",
     [("if (f->InstanceOpen && !f->Dead) {", "if (f->InstanceOpen) {")]),
    ("pin-closed-twice", "a pin closed by removal is closed again at its handle's close",
     [("if (!pin->Dead) closeStream(pin);", "closeStream(pin);")]),
    ("cleanup-keeps-held-reads", "a pin's cleanup does not ask the minidriver for the reads it holds",
     [("""        WksCancelHeld(&d->Core, pin->Stream);
        if (pin->LastState""", """        if (pin->LastState""")]),
    ("close-not-waiting-for-reads", "a pin's close does not wait for its reads to come back",
     [("while (WksStreamRequests(pin->Stream)) pPause(d);", "(void)0;")]),
    ("surprise-keeps-queued", "a surprise removal leaves the SRBs queued in the class",
     [("WksFailQueued(&d->Core, NULL, STATUS_DEVICE_REMOVED);", "(void)0;")]),
    ("caller-chain-not-restored", "the caller's MDL chain is not put back before completion",
     [("if (r->CallerMdlTaken) { irp->MdlAddress = r->CallerMdl; r->CallerMdlTaken = FALSE; }", "r->CallerMdlTaken = FALSE;")]),
    ("mapped-address-not-restored", "an MDL unmapped with the class's MappedSystemVa, not the kernel's",
     [("    b->Mdl->MappedSystemVa = b->KernelVa;\n", "")]),
    ("direction-not-checked", "a read on a stream that takes data, and a write on one that gives it, are sent",
     [("if ((write && info->DataFlow != KSPIN_DATAFLOW_IN) || (!write && info->DataFlow != KSPIN_DATAFLOW_OUT))", "if (0)")]),
    ("instances-off-by-one", "one pin more than a stream's instances may be opened",
     [("if (d->PinOpen[connect->PinId] >= info->NumberOfPossibleInstances) status = STATUS_TOO_MANY_NODES;",
       "if (d->PinOpen[connect->PinId] > info->NumberOfPossibleInstances) status = STATUS_TOO_MANY_NODES;")]),
    ("registration-null-receive", "a registration with no receive routine is accepted",
     [("    if (!data->HwReceivePacket) return STATUS_INVALID_PARAMETER;\n", "")]),
    ("create-touches-record-first", "a create takes a reference to the device record before it is counted in",
     [("""    if (!enterActive(x)) return complete(irp, STATUS_DEVICE_REMOVED, 0);
    d = x->Dev;""", """    d = x->Dev;
    devRef(d);
    devRelease(d);
    if (!enterActive(x)) return complete(irp, STATUS_DEVICE_REMOVED, 0);""")]),
    ("power-waited-in-dispatch", "a device power request carried out in its dispatch, at the IRQL it came at",
     [("""        IoMarkIrpPending(irp);
        KeAcquireSpinLock(&d->StateLock, &old);
        ++d->PowerPending;
        InsertTailList(&d->PowerList, &irp->Tail.Overlay.ListEntry);
        /* Signalled under the lock, as finishIrp signals (section 3.11). */
        KeSetEvent(&d->CompleteEvent, IO_NO_INCREMENT, FALSE);
        KeReleaseSpinLock(&d->StateLock, old);
        leavePower(x);""", """        (void)old;
        IoMarkIrpPending(irp);
        powerJob(d, irp);
        leavePower(x);""")]),
    ("removal-ignores-power", "removal does not wait for the power requests listed for the device's thread",
     [("        while (d->FdoExt->Active) pPause(d);\n        powerRundown(d);\n", "        while (d->FdoExt->Active) pPause(d);\n")]),
    ("power-gate-open", "a power dispatch is admitted though the removal has closed the gate",
     [("    if (!x->PowerClosed) return TRUE;\n    InterlockedDecrement(&x->PowerActive);\n    return FALSE;",
       "    return TRUE;")]),
    ("power-dispatch-not-waited", "removal does not wait for the power dispatches admitted",
     [("    while (d->FdoExt->PowerActive) pPause(d);\n", "")]),
    ("system-control-not-admitted", "a system control passed down with no admission, the record read at once",
     [("""    if (!enterPower(x)) return complete(irp, STATUS_DELETE_PENDING, 0);
    status = passDown(x->Dev, irp);
    leavePower(x);
    return status;""", """    (void)status;
    return passDown(x->Dev, irp);""")]),
    ("format-unlocked", "a pin's data format got and set with no lock between them",
     [("static VOID formatEnter(STRM_PIN *pin) { KeWaitForSingleObject(&pin->FormatLock, Executive, KernelMode, FALSE, NULL); }",
       "static VOID formatEnter(STRM_PIN *pin) { (void)pin; }"),
      ("static VOID formatLeave(STRM_PIN *pin) { KeSetEvent(&pin->FormatLock, IO_NO_INCREMENT, FALSE); }",
       "static VOID formatLeave(STRM_PIN *pin) { (void)pin; }")]),
    ("format-copy-after-srb", "a pin's data format sent to the minidriver before the copy to cache is allocated, a failed allocation answering success",
     [("""            if (NT_SUCCESS(status)) {
                PKSDATAFORMAT copy = alloc(((PKSDATAFORMAT)r->Output)->FormatSize);
                if (!copy) status = STATUS_INSUFFICIENT_RESOURCES;
                else {
                    RtlCopyMemory(copy, r->Output, ((PKSDATAFORMAT)r->Output)->FormatSize);
                    status = controlSrb(pin, WKS_SRB_SET_DATA_FORMAT, 0, r->Output, NULL);
                    if (NT_SUCCESS(status)) {
                        release(pin->Format);
                        pin->Format = copy;
                    } else release(copy);
                }
            }""", """            if (NT_SUCCESS(status)) status = controlSrb(pin, WKS_SRB_SET_DATA_FORMAT, 0, r->Output, NULL);
            if (NT_SUCCESS(status)) {
                PKSDATAFORMAT copy = alloc(((PKSDATAFORMAT)r->Output)->FormatSize);
                if (copy) {
                    RtlCopyMemory(copy, r->Output, ((PKSDATAFORMAT)r->Output)->FormatSize);
                    release(pin->Format);
                    pin->Format = copy;
                }
            }""")]),
    ("power-skip-after-pending", "a power request marked pending passed down by skipping its stack location",
     [("""static VOID passPending(STRM_DEV *d, PIRP irp)
{
    IoCopyCurrentIrpStackLocationToNext(irp);""", """static VOID passPending(STRM_DEV *d, PIRP irp)
{
    IoSkipCurrentIrpStackLocation(irp);""")]),
    ("power-down-order", "a power-down told to the power manager before the minidriver",
     [("""    status = changePower(d, state.DeviceState);
    if (status == STATUS_IO_DEVICE_ERROR) {
        PoStartNextPowerIrp(irp);
        (void)complete(irp, status, 0);
        return;
    }
    PoSetPowerState(d->Fdo, DevicePowerState, state);""", """    PoSetPowerState(d->Fdo, DevicePowerState, state);
    status = changePower(d, state.DeviceState);
    if (status == STATUS_IO_DEVICE_ERROR) {
        PoStartNextPowerIrp(irp);
        (void)complete(irp, status, 0);
        return;
    }""")]),
    ("power-up-failure-told", "a power-up the driver below failed is told to the minidriver and the power manager",
     [("        if (NT_SUCCESS(irp->IoStatus.Status)) {\n            changePower(", "        if (1) {\n            changePower(")]),
    ("power-flag-not-copied", "the FDO does not take DO_POWER_PAGABLE from the device below",
     [("    fdo->Flags |= d->Lower->Flags & DO_POWER_PAGABLE;\n", "")]),
    ("open-refused-not-closed", "a stream the minidriver opened and the class refuses is not closed again",
     [("if (opened) (void)deviceSrb(d, WKS_SRB_CLOSE_STREAM", "if (0) (void)deviceSrb(d, WKS_SRB_CLOSE_STREAM")]),
    ("open-failure-closed", "a stream whose open the minidriver failed is closed when it set its routines",
     [("if (opened) (void)deviceSrb(d, WKS_SRB_CLOSE_STREAM",
       "if (opened || pin->Stream->Object.ReceiveDataPacket) (void)deviceSrb(d, WKS_SRB_CLOSE_STREAM")]),
    ("priority-single-slot", "a second pending priority request refused",
     [("""    if (inIrqCallback(d)) irqAction(d, IRQ_PRIORITY, cb, NULL, NULL, priority, routine, context);""",
       """    if (cb->PriorityScheduled) return;
    if (inIrqCallback(d)) irqAction(d, IRQ_PRIORITY, cb, NULL, NULL, priority, routine, context);""")]),
    ("priority-not-interrupt-synchronized", "High and LowToHigh bypass the connected interrupt when class synchronization is off",
     [("        d->Core.InvokePriority = synchronizedCallback;",
       "        d->Core.InvokePriority = d->Core.Sync ? synchronizedCallback : NULL;")]),
    ("unknown-stream-not-sent", "unknown pin controls refused by the class",
     [("""    default:
        return unknownControl(d, object, irp);""", """    default:
        if (*(ULONG *)object == OBJ_PIN) {
            leaveActive(d->FdoExt);
            return complete(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
        }
        return unknownControl(d, object, irp);""")]),
    ("unknown-device-not-sent", "unknown filter controls refused by the class",
     [("""    default:
        return unknownControl(d, object, irp);""", """    default:
        if (*(ULONG *)object == OBJ_FILTER) {
            leaveActive(d->FdoExt);
            return complete(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
        }
        return unknownControl(d, object, irp);""")]),
    ("unknown-pnp-not-sent", "unknown PnP passed down with no device SRB",
     [("if (r) {\n            r->Core.Srb.Irp = irp;",
       "if (r) { reqRelease(r); }\n        if (0) {\n            r->Core.Srb.Irp = irp;")]),
    ("format-get-cache-only", "a data format get always answered from the cache",
     [("                status = getDataFormat(pin, r);", "                status = STATUS_NOT_IMPLEMENTED;")]),
    ("power-veto-ignored", "STATUS_IO_DEVICE_ERROR still lets power-down reach the power manager and lower driver",
     [("    if (status == STATUS_IO_DEVICE_ERROR) {", "    if (0) {")]),
]


# The case of the test that must fail each copy on its own (the whole test must fail it too).
CATCH = {
    "teardown-not-waited": "teardown",
    "teardown-not-released": "teardown",
    "completion-inline": "teardownHook",
    "completion-not-signalled": "completionThread",
    "signal-after-unlock": "sweeps",
    "thread-ends-with-reads-to-come": "completionThread",
    "thread-not-stopped-at-removal": "addDevice",
    "thread-keeps-no-reference": "addDevice",
    "thread-drops-no-reference": "addDevice",
    "thread-failure-releases": "addDeviceThreadFails",
    "attach-failure-leaves-thread": "addDeviceThreadFails",
    "two-shares": "shares",
    "cancel-routine-not-taken-off": "shares",
    "cancel-before-ignored": "shares",
    "cancel-lock-kept": "shares",
    "admission-checked-first": "lateCreate",
    "removal-no-rundown": "admission",
    "rearm-into-queued-dpc": "staleTimer",
    "fired-timer-counted-out": "staleTimer",
    "tick-dpc-taken-back": "tickRace",
    "filter-finished-with-pins": "filterAndPins",
    "filter-not-finished-by-pin": "filterAndPins",
    "instance-closed-twice": "teardown",
    "pin-closed-twice": "teardown",
    "cleanup-keeps-held-reads": "readsPending",
    "close-not-waiting-for-reads": "readsPending",
    "surprise-keeps-queued": "admission",
    "caller-chain-not-restored": "dataPath",
    "mapped-address-not-restored": "dataPath",
    "direction-not-checked": "dataPath",
    "instances-off-by-one": "filterAndPins",
    "registration-null-receive": "registration",
    "create-touches-record-first": "createVsRemoval",
    "power-waited-in-dispatch": "power",
    "removal-ignores-power": "powerVsRemoval",
    "power-gate-open": "powerVsRemoval",
    "power-dispatch-not-waited": "powerDispatchVsRemoval",
    "system-control-not-admitted": "powerDispatchVsRemoval",
    "format-unlocked": "formatRace",
    "format-copy-after-srb": "formatAllocFails",
    "power-skip-after-pending": "power",
    "power-down-order": "power",
    "power-up-failure-told": "lowerDriver",
    "power-flag-not-copied": "power",
    "open-refused-not-closed": "filterAndPins",
    "open-failure-closed": "filterAndPins",
    "priority-single-slot": "priorityFifo",
    "priority-not-interrupt-synchronized": "unsynchronizedHardware",
    "unknown-stream-not-sent": "unknownControls",
    "unknown-device-not-sent": "unknownControls",
    "unknown-pnp-not-sent": "unknownPnp",
    "format-get-cache-only": "formatGet",
    "power-veto-ignored": "powerVeto",
}


# Altered copies of src/kernel/stream_core.c, each built into the core's own test (src/qa/stream_test.c), which has no
# cases by name: the whole test must fail it.
CORE_COPIES = [
    ("core-count-out-while-busy", "a stream's request counted out when it is given back, though a time-out or cancel routine still runs with it",
     [("""    if (r->Busy) { r->DonePending = TRUE; return; }
    handBack(r);""", """    if (r->Stream && r->Stream->Requests) --r->Stream->Requests;
    if (r->Busy) { r->DonePending = TRUE; return; }
    listTail(&r->Device->Done, &r->Link);""")]),
]


def build(cc, source, out):
    cmd = cc + ["-DSTREAM_C=\"%s\"" % source, "-Iqa/stream_kern_host", "-Ikernel", "-std=c11", "-fshort-wchar", "-w", "-O1",
                "qa/stream_kern_test.c", "qa/stream_kern.c", "kernel/stream_core.c", "-o", out]
    return subprocess.run(cmd, cwd=SRC, capture_output=True, text=True)


def build_core(cc, core, out):
    cmd = cc + ["-DWK_HOST_TEST", "-Iqa/stream_host", "-Ikernel", "-std=c11", "-w", "-O1", "qa/stream_test.c", core, "-o", out]
    return subprocess.run(cmd, cwd=SRC, capture_output=True, text=True)


def run(binary, case=None):
    try:
        r = subprocess.run([binary] + ([case] if case else []), capture_output=True, text=True, timeout=300)
    except subprocess.TimeoutExpired:
        return 124, "timeout"
    lines = [l for l in r.stdout.splitlines() if l.startswith("FAIL")]
    return r.returncode, (lines[0] if lines else (r.stdout.strip().splitlines() or [""])[-1])


def main(argv):
    sys.stdout.reconfigure(line_buffering=True)
    cc = ["gcc"]
    names = []
    i = 1
    while i < len(argv):
        if argv[i] == "--cc":
            cc = argv[i + 1].split()
            i += 2
        else:
            names.append(argv[i])
            i += 1
    original = open(os.path.join(SRC, "kernel", "stream.c"), encoding="ascii", newline=None).read()
    survivors = 0
    with tempfile.TemporaryDirectory() as tmp:
        out = os.path.join(tmp, "control")
        r = build(cc, os.path.join(SRC, "kernel", "stream.c"), out)
        if r.returncode:
            print("the unaltered file does not build:\n" + r.stderr)
            return 2
        code, line = run(out)
        print("unaltered: %s" % ("passes" if code == 0 else "FAILS: " + line))
        if code:
            return 2
        for name, what, edits in COPIES:
            if names and name not in names:
                continue
            text = original
            for old, new in edits:
                if text.count(old) != 1:
                    print("%s: the text to alter occurs %d times: %r" % (name, text.count(old), old[:60]))
                    return 2
                text = text.replace(old, new)
            source = os.path.join(tmp, name + ".c")
            with open(source, "w", encoding="ascii", newline="\n") as f:
                f.write(text)
            r = build(cc, source, os.path.join(tmp, name))
            if r.returncode:
                print("%s: does not build:\n%s" % (name, r.stderr[:2000]))
                return 2
            binary = os.path.join(tmp, name)
            code, line = run(binary)
            ccode, cline = run(binary, CATCH[name])
            if code == 0 or ccode == 0:
                survivors += 1
                print("%-34s SURVIVED  (%s)%s" % (name, what, "" if code == 0 else ", but not its case " + CATCH[name]))
            else:
                print("%-34s fails     %-18s %s" % (name, CATCH[name], cline[:80]))
        core_copies = [copy for copy in CORE_COPIES if not names or copy[0] in names]
        if core_copies:
            core_path = os.path.join(SRC, "kernel", "stream_core.c")
            with open(core_path, encoding="ascii") as source:
                core = source.read()
            out = os.path.join(tmp, "core-control")
            r = build_core(cc, core_path, out)
            code, line = (2, r.stderr) if r.returncode else run(out)
            if code:
                print("the unaltered core does not pass its test: " + line[:2000])
                return 2
        for name, what, edits in core_copies:
            text = core
            for old, new in edits:
                if text.count(old) != 1:
                    print("%s: the text to alter occurs %d times: %r" % (name, text.count(old), old[:60]))
                    return 2
                text = text.replace(old, new)
            source = os.path.join(tmp, name + "-core.c")
            with open(source, "w", encoding="ascii", newline="\n") as f:
                f.write(text)
            r = build_core(cc, source, os.path.join(tmp, name))
            if r.returncode:
                print("%s: does not build:\n%s" % (name, r.stderr[:2000]))
                return 2
            code, line = run(os.path.join(tmp, name))
            if code == 0:
                survivors += 1
                print("%-34s SURVIVED  (%s)" % (name, what))
            else:
                print("%-34s fails     %-18s %s" % (name, "stream_test", line[:80]))
    total = len([c for c in COPIES + CORE_COPIES if not names or c[0] in names])
    print("%d altered copies, %d survived" % (total, survivors))
    return 1 if survivors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
