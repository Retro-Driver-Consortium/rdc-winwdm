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
CONTROL = {"23h": ".ioctl", "21h": ".destroy_thread", "5": ".shutdown",
           "22h": ".devnode", "2": ".complete", "31h": ".kernel32",
           "1": ".ok"}
NATIVE = {"WkPlatOnEvent", "WkPlatOnTimeOut", "WkPlatOnTick",
          "WkPlatFileWorkerLoop", "WkIrqDispatch", "WkSehFaultCore"}

# Indirect invocations in the stage-2 files. These include synchronizers,
# registry callbacks, completion, cancel and bugcheck routines: they inherit
# the caller's stack; the sole hardware entry is WkIrqDispatch. Calls in the
# portable libraries likewise inherit their backend caller's stack.
CALLS = {
    "vxd_file.c": {"Closed", "NativeRoutine"},
    "vxd_reg.c": {"QueryRoutine", "Routine"},
    "vxd_loader.c": {"Lookup"},
    "vxd_tree31.c": {"Enumerator", "Handler"},
    "vxd_hio.c": {"dispatch", "routine", "Completion", "LateDone"},
    "vxd_irq.c": {"Routine", "routine"},
    "vxd_obj.c": {"Function", "CallbackRoutine", "Remove"},
    "vxd_pnp.c": {"addDevice", "Callback"},
    "vxd_sched.c": {"DeferredRoutine", "Routine", "Action", "action", "WorkerRoutine"},
    "vxd_wdm.c": {"DriverStartIo", "Routine", "cancel"},
    "vxd_worker.c": {"routine"},
}

# Each invocation belongs to an audited containing routine. Moving a
# callback into another entry therefore fails even if its member name is
# already known. "inherited" includes calls made by drivers themselves.
ROUTES = {
    "vxd_file.c": {"removeFile", "serve"},
    "vxd_reg.c": {"hand", "queryAll", "regNotify"},
    "vxd_loader.c": {"WkLoaderLookup"},
    "vxd_tree31.c": {"reenumerateDevNode", "give"},
    "vxd_hio.c": {"WvIofCallDriver", "WvIofCompleteRequest", "ioCancelIrp", "powerDone", "timedLate"},
    "vxd_irq.c": {"WkIrqDispatch", "keSynchronizeExecution"},
    "vxd_obj.c": {"WkObjectDereference", "exNotifyCallback", "bugCheckCallbacks"},
    "vxd_pnp.c": {"addImage", "asyncChange"},
    "vxd_sched.c": {"runDpcs", "threadEntry", "workThread", "ioWorkItemRun", "gatewayEntry", "WkSchedEntry"},
    "vxd_wdm.c": {"ioStartPacket", "startNextNow", "timerTick"},
    "vxd_worker.c": {"IoCancelIrp"},
}

# The shared code a stage-2 file includes is read as part of it: the registry
# query walk and callbacks are compiled into vxd_reg.c, the device queue into
# vxd_wdm.c.
INCLUDED = {"vxd_reg.c": ("wdmregcb.h", "wdmregwrap.h", "wdmregrtl.h"),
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
    native = set(re.findall(r"\bcall _(Wk\w+)", plat_asm))
    assert native == NATIVE, ("unlisted native entry", native ^ NATIVE)
    assert "push edi\n    call _WkSchedDestroyThread" in asm
    assert "VMMINT 00010108h" in plat_asm

    plat = (kernel / "vxd_plat.c").read_text()
    sched = (kernel / "vxd_sched.c").read_text()
    pnp = (kernel / "vxd_pnp.c").read_text()
    files = (kernel / "vxd_file.c").read_text()
    assert "WkPlatFileWorkerStart(serve)" in body(files, "WkFileKernel32")
    assert "fileServe();" in body(plat, "WkPlatFileWorkerLoop")
    for entry, dispatch in (("WkStage2NewDevnode", "WkPnpNewDevnode"),
                            ("WkStage2InitComplete", "WkPnpInitComplete")):
        control = body(plat, entry)
        assert control.index("WkPlat31PublishCaps();") < control.index(dispatch)
    loader = body((kernel / "vxd_loader.c").read_text(), "libInitialize")
    assert "WkLibInitialize(library, (DLL_INITIALIZE)routine, &libraryRegistryPath, WkLibExport)" in loader
    assert "WkSchedEntry(gatewayControl, p)" in body(plat, "WkStage2Control")
    assert "WkGateControl" in body(plat, "gatewayControl")
    on_event = body(plat, "WkPlatOnEvent")
    assert on_event.index("WkSchedPass();") < on_event.index("WkPnpSubmitNative();")
    assert "WkSchedPass()" in body(sched, "waitOutsideThread")
    assert "WkPlatSwitch(passCaller, passContext)" in body(sched, "WkSchedPass")
    assert "WkPlatNewContext(WK_THREAD_STACK, passEntry)" in body(sched, "WkSchedInitialize")
    assert "#define WK_THREAD_STACK (16 * 1024)" in sched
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
    remove = body(pnp, "removeNode")
    assert remove.index("removeNode(child, surprise)") < remove.index("retireNodeAudio(node);")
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
    assert re.search(r"WhClaimShutdownNotice\(&shutdownClaimed\)\s*&&\s*inSystem\(shutdownEarly,", dispatch)
    assert "WhRuntimeAvailable()" in body((src / "host/hexport.c").read_text(), "WhResolveImport")

    # Detect new indirect driver invocations, including a new member name.
    # Platform/tree operations have their own interfaces and do not invoke
    # drivers; the stage-1 test fixture is separate from hosted WDM drivers.
    bare = {"dispatch", "routine", "addDevice", "cancel", "action"}
    for name, expected in CALLS.items():
        text = (kernel / name).read_text()
        for header in INCLUDED.get(name, ()):
            assert '#include "%s"' % header in text, (name, "no longer includes", header)
            text += "\n" + (kernel / header).read_text()
        text = re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)
        members = set(re.findall(r"->(\w+)\s*\(", text))
        # The tree and queue implementation interfaces are backend calls.
        members -= {"GetDevNodeKey", "GetDeviceID", "GetParent", "GetChild", "GetSibling",
                    "GetAllocLogConf", "ReadRegistryValue", "WriteRegistryValue",
                    "RegisterDeviceDriver", "RegisterEnumerator", "ReenumerateDevNode",
                    "CreateDevNode", "SetupDevNode", "GetDevNodeStatus", "RemoveSubTree",
                    "QueryRemoveSubTree", "CallAtAppyTime", "LocateDevNode", "GetVersion", "GetDriverRef",
                    "SetDevNodeProblem", "Allocate", "Free", "Lock", "Unlock",
                    "Reference", "Dereference", "Now", "Signal", "Wait", "Ended", "Log"}
        calls = {n for n in bare if re.search(r"(?<![\w*])\b" + n + r"\s*\(", text)}
        assert members | calls == expected, (name, "unlisted indirect call", (members | calls) ^ expected)

        routes = set()
        for match in re.finditer(r"^\w[\w\s*]*?\b(\w+)\([^;{}]*\)\s*\{", text, re.M):
            routine = match.group(1)
            code = body(text, routine)
            invoked = set(re.findall(r"->(\w+)\s*\(", code))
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
    assert assembly.rindex("loadFilters(") < assembly.index("WkXpFlushReinitFor(drivers, stack.Count);") < assembly.index("addImage(")


if __name__ == "__main__":
    assert sys.argv[1:] == ["selftest"]
    check()
    print("vmm_entry_test passed: gateway, pass, ISR and queued control entries")
