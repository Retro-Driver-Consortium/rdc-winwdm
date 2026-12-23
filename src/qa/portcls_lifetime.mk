# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
.PHONY: portcls-lifetime-check portcls-review-check
portcls-lifetime-check: portcls-review-check
	python3 qa/portcls_lifetime_test.py

define PORTCLS_REVIEW_SCRIPT
import subprocess
import sys
import tempfile
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, "qa")
import portcls_lifetime_test as test

root = Path.cwd().parent
revision = sys.argv[1]
if revision:
    source = subprocess.check_output(
        ["git", "show", revision + ":src/host/pcport.c"], cwd=root, text=True
    )
else:
    source = Path("host/pcport.c").read_text(encoding="ascii")

names = ["rtPinCreate"] + (["pinCreate"] if "static NTSTATUS pinCreate(" in source else [])
names += ["PcPinCreate", "PcObjectCleanup"]
if "static void finishStreamIrp(" in source:
    names.append("finishStreamIrp")
names += ["PcFinishStreamIrps"]
if "static void revokePackets(" in source:
    names.append("revokePackets")
names += ["cancelPackets", "cancelIrpPackets", "cancelStream", "pciGetMapping", "pciReleaseMapping", "userRange"]
if "static NTSTATUS mapStreamBuffer(" in source:
    names.append("mapStreamBuffer")
if "static void submitStream(" in source:
    names.append("submitStream")
names.append("streamIo")
header = "".join(test.function(source, name) for name in names)
header += test.function(source, "portInit")
header += test.function(source, "PcPinByteRate").replace("PcPinByteRate(", "readPinRate(", 1)
start = source.index("        case KSPROPERTY_CONNECTION_STATE:", source.index("static NTSTATUS pinProperty("))
end = source.index("        case KSPROPERTY_CONNECTION_ALLOCATORFRAMING:", start)
header += "static NTSTATUS testPinProperty(PC_PIN *pin, PC_REQUEST *r, unsigned id, BOOLEAN get) {\n"
header += "    BOOLEAN put = !get;\n    switch(id) {\n" + source[start:end]
header += "    default: break;\n    }\n    return STATUS_UNSUCCESSFUL;\n}\n"
regressions = ["cancel-handoff", "cleanup-write", "instance-reservation", "cyclic-channel"]
if "static void finishStreamIrp(" in source and revision:
    contract_baseline = True
else:
    contract_baseline = False
contracts = ["wavepci-service-events", "wavepci-init-group-unwind", "wavepci-revoke-admission", "wavepci-revoke-concurrent-release", "wavepci-revoke-late-release",
             "stream-probe-failure", "stream-map-failure", "pin-state-range", "pin-format-timer"]
controls = ["cancel-only", "completion-only", "pin-allocation-failure", "format-allocation-failure",
            "rt-buffer-failure", "rt-buffer-empty"]
run = subprocess.run

def compile_review(cmd, **kwargs):
    if cmd[0] == "cc":
        flags = ["-DPORTCLS_REVIEW"]
        if "mapStreamBuffer" in names:
            flags.append("-DPORTCLS_CONTRACTS")
        cmd = cmd[:1] + flags + ["-no-pie"] + cmd[1:]
    return run(cmd, **kwargs)

for library in (False, True):
    target = "Windows 95 PORTCLS" if library else "WDMHOST"
    with tempfile.TemporaryDirectory() as directory:
        temp = Path(directory)
        (temp / "portcls_review_source.h").write_text(header, encoding="ascii")
        with patch.object(test.subprocess, "run", side_effect=compile_review):
            binary = test.build(root, temp, revision, library)
        for case in regressions + contracts + controls:
            result = run([str(binary), case], cwd=temp, capture_output=True, text=True)
            if revision and (case in contracts or (case in regressions and not contract_baseline)):
                if not test.failed_assertion(result, "portcls_lifetime_test.c"):
                    raise SystemExit(case + " did not fail an assertion: " + result.stderr)
                print(target, case, "baseline failed as expected")
            elif result.returncode:
                raise SystemExit(case + " failed: " + result.stderr)
            else:
                print(target, case, "passed")
endef

portcls-review-check: export PORTCLS_REVIEW_SCRIPT := $(PORTCLS_REVIEW_SCRIPT)
portcls-review-check:
	python3 -B -c "$$PORTCLS_REVIEW_SCRIPT" "$(PORTCLS_REVIEW_REVISION)"

# The software mixer over the port's stream path and its audio requests
# (design record 0181), with planted faults.
CHECK_SELFTESTS += qa/pcmix_test.py

check: portcls-lifetime-check

.PHONY: portcls-contract-check
portcls-contract-check:
	python3 -B qa/portcls_contract_test.py
check: portcls-contract-check
