"""Check step 12 endpoint, DMA address and callback-order assertions.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import subprocess
import tempfile

from wdxp_step1_alter import CC, FLAGS, SRC, check
from wdxp_step12_manifest import HAL, compare, providers


def endpoint(directory, altered):
    # Use the guest's assertion with a recorded-form range fixture. The
    # native implementation itself is read by WWXPRNG in the guest.
    probe = (SRC / "qa/wwxprng.c").read_text(encoding="ascii")
    assertion = probe[probe.index("static BOOLEAN atRange"):probe.index("static BOOLEAN acceptOwner")]
    fixture = directory / "endpoint.c"
    end = "LAST_BYTE - 1" if altered else "LAST_BYTE"
    fixture.write_text("""
#include <assert.h>
#include <stdint.h>
typedef int BOOLEAN;
typedef uint64_t ULONGLONG;
typedef void *PVOID;
typedef struct { ULONGLONG Start, End; PVOID Owner; } RTL_RANGE, *PRTL_RANGE;
#define LAST_BYTE UINT64_MAX
""" + assertion + f"""
int main(void)
{{
    int owner;
    RTL_RANGE range = {{LAST_BYTE, {end}, &owner}};
    PRTL_RANGE actual = &range;
    assert(atRange(actual, LAST_BYTE, LAST_BYTE, &owner));
    assert(!atRange(actual, LAST_BYTE, LAST_BYTE, &range));
    assert(!atRange(0, LAST_BYTE, LAST_BYTE, &owner));
    return 0;
}}
""", encoding="ascii")
    executable = directory / "endpoint"
    subprocess.run([*CC, *FLAGS, str(fixture), "-o", str(executable)], cwd=directory, check=True)
    result = subprocess.run([str(executable)], cwd=directory, capture_output=True, text=True, timeout=10)
    if altered:
        assert result.returncode and "atRange(actual, LAST_BYTE, LAST_BYTE, &owner)" in result.stderr
    else:
        result.check_returncode()


def retained_default():
    _, original, previous = providers()
    pair = HAL, "IoMapTransfer"
    states = previous[pair]
    altered = previous | {pair: ("opt-in-partial", *states[1:])}
    try:
        compare({}, (original, previous, altered))
    except AssertionError as error:
        assert error.args == (("95 retail", pair),)
    else:
        raise AssertionError("the retained DMA binding was gated by default")


def selftest():
    retained_default()
    include = "-I" + str(SRC / "include")
    dma = ["-DWK_HOST_TEST", include, "-I" + str(SRC / "qa/vmm_mem_host")]
    dma_helpers = ("kernel/vxd_mem.c", "kernel/vxd_vdmad.c", "kernel/vxd_crashdma.c",
                   "kernel/wdxpcache.c", "kernel/wdxppool.c")
    obj = ["-DWK_HOST_TEST", include, "-I" + str(SRC / "qa/vmm_sched_host")]
    append = """        record->Entry.Flink = &bugCheckRecords;
        record->Entry.Blink = bugCheckRecords.Blink;
        bugCheckRecords.Blink->Flink = &record->Entry;
        bugCheckRecords.Blink = &record->Entry;"""
    prepend = """        record->Entry.Blink = &bugCheckRecords;
        record->Entry.Flink = bugCheckRecords.Flink;
        bugCheckRecords.Flink->Blink = &record->Entry;
        bugCheckRecords.Flink = &record->Entry;"""
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        endpoint(directory, altered=False)
        endpoint(directory, altered=True)
        check(directory, "DMA control", "vxd_dma.c", None, None, "vmm_dma_test.c",
              dma, helpers=dma_helpers)
        check(directory, "DMA address", "vxd_dma.c", "    result.LowPart = address;",
              "    result.LowPart = address ^ 1;", "vmm_dma_test.c", dma,
              helpers=dma_helpers, failure="address.LowPart ==")
        check(directory, "crash dispatch control", "vxd_obj.c", None, None, "vmm_obj_test.c", obj, helpers=("host/hmathc.c",))
        check(directory, "reversed crash dispatch", "vxd_obj.c", append, prepend, "vmm_obj_test.c",
              obj, helpers=("host/hmathc.c",), failure="crashOrder[1] == 2")


if __name__ == "__main__":
    selftest()
    print("wdxp_step12_alter: endpoint, DMA address, callback order and default loss caught")
