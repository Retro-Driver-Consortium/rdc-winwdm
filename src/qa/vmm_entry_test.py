"""Hold the driver-entry inventory of record 0040, section 3.3.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]

# These are the VMM's entries into stage 2, including the entries that only
# queue work. A new control message or native callback needs a new reading
# of its route before the stack names may remain exact.
CONTROL = {"23h": ".ioctl", "21h": ".destroy_thread", "4": ".sys_vm_terminate", "5": ".shutdown", "17h": ".reboot",
           "22h": ".devnode", "2": ".complete", "31h": ".kernel32", "32h": ".kernel32_shutdown",
           "1": ".ok"}
NATIVE = {"WkPlatOnEvent", "WkPlatOnTimeOut", "WkPlatOnTick",
          "WkPlatFileWorkerLoop", "WkPlatHangThreadLoop", "WkIrqDispatch", "WkSehFaultCore",
          "WkSehFaultObserve", "WkSehFaultChained"}

# Indirect invocations in the stage-2 files. These include synchronizers,
# registry callbacks, completion, cancel and bugcheck routines: they inherit
# the caller's stack; the sole hardware entry is WkIrqDispatch. Calls in the
# portable libraries likewise inherit their backend caller's stack.
CALLS = {
    "vxd_plat.c": set(),
    # routine: WINWDM's own registry reads on the worker (WkFileOwnNative).
    "vxd_file.c": {"Closed", "NativeRoutine", "routine"},
    "vxd_fault.c": {"Read"},
    "vxd_reg.c": {"QueryRoutine", "Routine"},
    "vxd_resassign.c": {"callout"},
    "vxd_range.c": {"Routine"},
    "vxd_loader.c": {"Lookup"},
    "vxd_tree31.c": {"Enumerator", "Handler"},
    "vxd_hio.c": {"dispatch", "routine", "Completion", "LateDone"},
    "vxd_irq.c": {"Routine", "routine"},
    "vxd_obj.c": {"Function", "CallbackRoutine", "Remove"},
    "vxd_pnp.c": {"addDevice", "Callback"},
    "vxd_sched.c": {"DeferredRoutine", "Routine", "routine", "Action", "action", "WorkerRoutine", "Callout"},
    "vxd_wdm.c": {"DriverStartIo", "Routine", "cancel"},
    "vxd_worker.c": {"routine"},
    "wdm600.c": {"Legacy", "Extended"},
}

# Each invocation belongs to an audited containing routine. Moving a
# callback into another entry therefore fails even if its member name is
# already known. "inherited" includes calls made by drivers themselves.
ROUTES = {
    "vxd_plat.c": set(),
    "vxd_file.c": {"WkFileOwnNative", "removeFile", "serve", "serveNative"},
    "vxd_fault.c": {"next"},
    "vxd_reg.c": {"handUnexpanded", "queryAll", "regNotify"},
    "vxd_resassign.c": {"callBus"},
    "vxd_range.c": {"excused"},
    "vxd_loader.c": {"WkLoaderLookup"},
    "vxd_tree31.c": {"reenumerateDevNode", "give"},
    "vxd_hio.c": {"WvIofCallDriver", "WvIofCompleteRequest", "ioCancelIrp", "powerDone", "timedLate"},
    "vxd_irq.c": {"dispatchLine", "keSynchronizeExecution"},
    "vxd_obj.c": {"finishObjectDelete", "exNotifyCallback", "bugCheckCallbacks"},
    "vxd_pnp.c": {"addImage", "asyncChange"},
    "vxd_sched.c": {"runDpcs", "threadEntry", "workThread", "ioWorkItemRun", "legacyWorkItemRun", "gatewayEntry", "WkSchedEntryProcess", "expandedEntry", "Wk600ExpandStack"},
    "vxd_wdm.c": {"ioStartPacket", "startNextNow", "timerTick"},
    "vxd_worker.c": {"IoCancelIrp"},
    "wdm600.c": {"Wk600RunWorkItem"},
}

# The shared code a stage-2 file includes is read as part of it: the registry
# query walk and callbacks are compiled into vxd_reg.c, the device queue into
# vxd_wdm.c.
INCLUDED = {"vxd_reg.c": ("wdmregcb.h", "wdmregwrap.h", "wdmregrtl.h"),
            "vxd_resassign.c": ("wdxpbusquery.h", "wdxpcmbus.h"),
            "vxd_wdm.c": ("devqueue.c",)}


def body(text, name):
    match = re.search(r"\b" + name + r"\([^;{}]*\)\s*\{", text)
    assert match, name + " has no body"
    start = match.end()
    depth = 1
    for pos in range(start, len(text)):
        depth += (text[pos] == "{") - (text[pos] == "}")
        if not depth:
            return text[start:pos]
    raise AssertionError(name + " has no closing brace")


def check(src=SRC):
    kernel = src / "kernel"
    asm = (kernel / "vxd.asm").read_text()
    controls = asm.split("control_body:", 1)[1].split("pushad", 1)[0]
    found = dict(re.findall(r"cmp eax, (\w+)[^\n]*\n\s+j\w+ (\.\w+)", controls))
    assert found == CONTROL, ("unlisted control entry", found)
    plat_asm = (kernel / "vxd_plat.asm").read_text()
    # The #DB hook calls an assembly thunk to query the VMM on its current stack.
    debugger_call = "call _WkVmmDebuggerPresent"
    fault_hook = plat_asm.split("%macro FAULT_HOOK", 1)[1].split("%endmacro", 1)[0]
    assert plat_asm.count(debugger_call) == 1 and debugger_call in fault_hook
    assert "_WkVmmDebuggerPresent:" in plat_asm
    native = set(re.findall(r"\bcall _(Wk\w+)", plat_asm.replace(debugger_call, "")))
    assert native == NATIVE, ("unlisted native entry", native ^ NATIVE)
    assert "push edi\n    call _WkVxdDestroyThread" in asm
    assert "VMMINT 00010108h" in plat_asm

    plat = (kernel / "vxd_plat.c").read_text()
    assert "WkSchedReapProcesses(WkPlatProcessEnding);\n    WkSchedDestroyThread(thread);" in plat
    sched = (kernel / "vxd_sched.c").read_text()
    pnp = (kernel / "vxd_pnp.c").read_text()
    # SHELL's hook (record 0185, section 4.3) only queues: no driver's routine
    # runs on the stack it is called on.
    shell_asm = (kernel / "vxd_shell.asm").read_text()
    assert set(re.findall(r"\bcall _(Wk\w+)", shell_asm)) == {"WkPnpBroadcast"}, "unlisted native entry"
    broadcast = body(pnp, "WkPnpBroadcast")
    assert "linkRequest(&profileRequest);" in broadcast and "WvKeSetEvent(&requestEvent" in broadcast
    assert "WkNotify" not in broadcast and "WkSchedPass" not in broadcast and "WvKeWait" not in broadcast
    files = (kernel / "vxd_file.c").read_text()
    assert "WkPlatFileWorkerStart(serve)" in body(files, "WkFileKernel32")
    worker = body(plat, "WkPlatFileWorkerLoop")
    assert "fileServe();" in worker
    # The worker's own registry reads are seen by a blocked caller (record 0021, 3.5).
    assert "WkFileOwnNative(WkVxd95RefreshTimeBias);" in worker and "WkFileOwnNative(refreshBiasIfDue);" in worker
    for entry, dispatch in (("WkStage2NewDevnode", "WkPnpNewDevnode"),
                            ("WkStage2InitComplete", "WkPnpInitComplete")):
        control = body(plat, entry)
        assert control.index("WkStage2Init()") < control.index(dispatch)
    loader = (kernel / "vxd_loader.c").read_text()
    lookup = body(loader, "WkLoaderLookup")
    assert re.search(r"WkLoaderLookupWdm\(stage2Exports, Wk600Exports, halModule,\s*"
                     r"optedIn, WkPlat31WdmLevel\(\), name\)", lookup)
    bindings = body((kernel / "vxd_lookup.c").read_text(), "WkLoaderLookupWdm")
    tier600 = "WkLoaderLookup600(tier600, halModule, level, name)"
    base = "WkLoaderLookupTables(base, optedIn, name)"
    assert bindings.index('lookupSame(name, "KeAreApcsDisabled")') < bindings.index(tier600)
    assert bindings.index(tier600) < bindings.index(base) < bindings.rindex(tier600)
    assert "((DLL_INITIALIZE)routine)(&libraryRegistryPath)" in body(loader, "libInitialize")
    assert "WkSchedEntryProcess(gatewayControl, p, process)" in body(plat, "WkStage2Control")
    assert "WkGateControl" in body(plat, "gatewayControl")
    on_event = body(plat, "WkPlatOnEvent")
    assert on_event.index("WkSchedPassFromEvent();") < on_event.index("WkPnpSubmitNative();")
    assert "!WkSchedInPass()" in on_event
    assert "WkTree->CallAtAppyTime(WkBiasAppyThunk, 0, 0)" in on_event
    assert plat.count("->CallAtAppyTime(") == 1
    assert "CMTHUNK _WkBiasAppyThunk, _WkBiasAppyRefresh, 1" in plat_asm
    assert "refreshBiasIfDue();" in body(plat, "WkBiasAppyRefresh")
    assert "WkSchedPass()" in body(sched, "waitOutsideThread")
    # Every hosted switch goes through the one that looks for an open
    # floating-point pair (record 0184).
    switches = {path.name: len(re.findall(r"\bWkPlatSwitch\s*\(", path.read_text())) for path in sorted(kernel.glob("*.[chi]*"))}
    assert {name: n for name, n in switches.items() if n} == {"vxd_host.h": 1, "vxd_plat.c": 1, "vxd_sched.c": 1}, switches
    assert "WkPlatSwitch(from, to)" in body(sched, "schedSwitch")
    assert "schedSwitch(passCaller, passContext)" in body(sched, "WkSchedPass")
    expanded = body(sched, "expandedEntry")
    assert expanded.index("entry->Callout(entry->Argument)") < expanded.index("schedSwitch(entry->Context, entry->Caller)")
    assert "WkPlatNewContext(WK_THREAD_STACK, passEntry)" in body(sched, "WkSchedInitialize")
    assert "#define WK_THREAD_STACK (16 * 1024)" in sched
    # Ordinary deletion inherits the caller's stack. Deferred deletion
    # goes through the system work queue on a WINWDM thread.
    objects = (kernel / "vxd_obj.c").read_text()
    assert "dereference(object, TRUE)" in body(objects, "WkVxdDereferenceObjectDeferDelete")
    drop = body(objects, "dereference")
    # The final drop arms the item under the reference lock and marks the
    # delete pending; a drop while it is pending leaves it to the worker.
    arm = drop.split("if (!left && !pending && defer) {", 1)[1].split("}", 1)[0]
    assert "header->DeletePending = 1;" in arm
    assert "header->DeferredDelete.WorkerRoutine = deferredObjectDelete;" in arm
    assert "header->DeferredDelete.Parameter = body;" in arm
    assert drop.index("pending = header->DeletePending;") < drop.index("if (!left && !pending && defer) {") < \
        drop.rindex("WkPlatRestore(token);") < drop.index("if (left || pending) return left;")
    deferred = drop.split("    if (defer) {", 1)[1].split("}", 1)[0]
    assert "WvExQueueWorkItem(&header->DeferredDelete, DelayedWorkQueue);" in deferred
    assert "finishObjectDelete(" not in deferred and "return 0;" in deferred
    worker = body(objects, "deferredObjectDelete")
    assert "if (left) header->DeletePending = 0;" in worker and "if (!left) finishObjectDelete(body);" in worker
    assert "workQueue" in body(sched, "WvExQueueWorkItem")
    worker = body(sched, "workThread")
    assert worker.index("listRemoveHead(&workQueue)") < worker.index("item->WorkerRoutine(item->Parameter)")
    assert "newThread(workThread, NULL)" in body(sched, "WkSchedInitialize")
    assert "WkPlatNewContext(WK_THREAD_STACK, threadEntry)" in body(sched, "newThread")
    run = body(sched, "passBody")
    assert run.index("current = thread;") < run.index("WkIrql = PASSIVE_LEVEL;") < run.index(
        "schedSwitch(passContext, thread->Context)")
    assert "WkSchedCreateThread" in body(pnp, "WkPnpInitialize")
    assert "beginShutdown();" in body(pnp, "WkPnpShutdown")
    assert "WkSchedShutdown(pnpThreadObject);" in body(pnp, "shutdownAll")
    pm = asm.split(".test_audio:", 1)[1].split(".control:", 1)[0]
    assert re.search(r"test dword \[ebp\+2ch\], 20000h[^\n]*\n\s+jnz \.audio_denied", pm)
    assert re.search(r"cmp ebx, edx\n\s+jne \.audio_denied", pm)
    assert pm.index("jnz .audio_denied") < pm.index("VMMINT 00010003h")
    assert pm.index("jne .audio_denied") < pm.index("word [ebp+3ch]") < pm.index("call _WkAudioPm")
    retire = body(pnp, "retireNodeAudio")
    assert retire.index("node->AudioRemoving = TRUE") < retire.index("WkAudioRemove(node->Pdo)")
    remove = body(pnp, "removeStack")
    assert remove.index("removeStack(child, told, native)") < remove.index("retireNodeAudio(node);")
    branches = remove.split("retireNodeAudio(node);")
    assert len(branches) == 2 and "IRP_MN_REMOVE_DEVICE" not in branches[0]
    assert "IRP_MN_REMOVE_DEVICE" in branches[1]
    assert remove.rindex("retireNodeAudio(node);") < remove.index("nodeInterfacesGone(node)")
    assert "node->RemoveOwed || node->AudioRemoving" in body(pnp, "WkPnpAudioFilter")
    host = (src / "host/hmain.c").read_text()
    early = body(host, "shutdownEarly")
    assert early.index("WhShutdownEvents();") < early.index("WhShutdownNonStorage();") < early.index("saveLog();")
    bus = (src / "host/hbus.c").read_text()
    walk = body(bus, "WhShutdownNonStorage")
    assert "WhShutdownOrder(&treeOps, &shutdownOps, allNodes, &count);" in walk
    assert re.search(r"shutdownOps\s*=\s*\{\s*shutdownNext, shutdownStorage, shutdownProtected, shutdownPower\s*\}", bus)
    assert bus.count("WhSendPowerTimed(") == body(bus, "shutdownPower").count("WhSendPowerTimed(") == 1
    dispatch = body(host, "controlDispatch").split("IRP_MJ_SHUTDOWN", 1)[1]
    gate = "if (hostNewOwner == KeGetCurrentThread() || WhPnpHeldByMe())"
    assert (dispatch.index(gate) < dispatch.index("status = STATUS_INVALID_DEVICE_STATE;")
            < dispatch.index("else if (WhClaimShutdownNotice(&shutdownClaimed))")
            < dispatch.index("BOOLEAN join = (BOOLEAN)!WhHostOutside();")
            < dispatch.index("WhConvertedKeysClose();")
            < dispatch.index("if (KeGetCurrentIrql() <= APC_LEVEL) WhShutdownEvents();")
            < dispatch.index("early = runShutdownInSystem(join);"))
    shutdown = body(host, "runShutdownInSystem")
    assert "runInSystem(shutdownEarly, NULL, 120, FALSE)" in shutdown
    assert shutdown.index("KeSetEvent(&systemShutdownCall.Start") < shutdown.index(
        "join ? systemWait(&systemShutdownCall.Done, &bound) : STATUS_SUCCESS")
    assert "ExQueueWorkItem(&shutdownWork, CriticalWorkQueue);" in shutdown
    assert "WhHostOutside" not in walk
    assert walk.index("pnpLockWait(&wait)") < walk.index("WhShutdownOrder(")
    resolver = (src / "host/hexport.c").read_text()
    assert "resolveImport(module, name, FALSE, FALSE)" in body(resolver, "WhResolveImport")
    assert "WhRuntimeAvailable()" in body(resolver, "resolveImport")

    # Detect new indirect driver invocations, including a new member name.
    # Platform/tree operations have their own interfaces and do not invoke
    # drivers; the stage-1 test fixture is separate from hosted WDM drivers.
    # vxd_resassign.c's callout is the bus-description callback: it inherits
    # its caller's WDM context, and the CONFIGMG walk itself cannot invoke it.
    bare = {"dispatch", "routine", "addDevice", "cancel", "action", "callout", "callback"}
    for name, expected in CALLS.items():
        text = (kernel / name).read_text()
        for header in INCLUDED.get(name, ()):
            assert '#include "%s"' % header in text, (name, "no longer includes", header)
            text += "\n" + (kernel / header).read_text()
        text = re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)
        # The portable work-item callback is copied into a local union.
        member_call = r"(?:->|\bcall\.)(\w+)\s*\("
        members = set(re.findall(member_call, text))
        # The tree and queue implementation interfaces are backend calls.
        members -= {"GetDevNodeKey", "GetDeviceID", "GetParent", "GetChild", "GetSibling",
                    "GetAllocLogConf", "ReadRegistryValue", "WriteRegistryValue",
                    "RegisterDeviceDriver", "RegisterEnumerator", "ReenumerateDevNode",
                    "CreateDevNode", "SetupDevNode", "GetDevNodeStatus", "RemoveSubTree",
                    "QueryRemoveSubTree", "CallAtAppyTime", "LocateDevNode", "GetVersion", "GetDriverRef",
                    "SetDevNodeProblem", "Allocate", "Free", "Lock", "Unlock",
                    "Reference", "Dereference", "Now", "Signal", "Wait", "Ended", "Log"}
        if name == "vxd_resassign.c":
            members -= {"Locate", "Id", "Child", "Sibling", "Parent"}
        calls = {n for n in bare if re.search(r"(?<![\w*])\b" + n + r"\s*\(", text)}
        assert members | calls == expected, (name, "unlisted indirect call", (members | calls) ^ expected)

        routes = set()
        for match in re.finditer(r"^\w[\w\s*]*?\b(\w+)\([^;{}]*\)\s*\{", text, re.M):
            routine = match.group(1)
            code = body(text, routine)
            invoked = set(re.findall(member_call, code))
            invoked |= {n for n in bare if re.search(r"(?<![\w*])\b" + n + r"\s*\(", code)}
            if invoked & expected:
                routes.add(routine)
        assert routes == ROUTES[name], (name, "unlisted callback route", routes ^ ROUTES[name])
    for path in kernel.glob("vxd_*.c"):
        if path.name in CALLS or path.name == "vxd_io.c":
            continue
        code = re.sub(r"/\*.*?\*/|//[^\n]*", "", path.read_text(), flags=re.S)
        assert not re.search(r"->\w+\s*\(", code), (path.name, "unlisted callback file")
    # DriverEntry and its reinitializations share the entry scope.
    assert "WkXpRunDriverEntry((PDRIVER_INITIALIZE)entry," in body(pnp, "loadImage")
    assert "loadImage(" in body(pnp, "loadStackImage") and "assembleStack(" in body(pnp, "startNode")
    assembly = body(pnp, "assembleStack")
    assert assembly.rindex("loadFilters(") < assembly.index("WkXpBeforeStartFor(") < assembly.index("addImage(")
    startup = body(pnp, "startHostedStack")
    assert startup.index("WkXpBeginStartup()") < startup.index("startNode(") < startup.index("WkXpEndStartupFor(")
    assert body(pnp, "serveKind").count("startHostedStack(") == 2


if __name__ == "__main__":
    assert sys.argv[1:] == ["selftest"]
    check()
    print("vmm_entry_test passed: gateway, pass, ISR and queued control entries")
