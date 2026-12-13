# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later

from lifecycle import final_shutdown_evidence, halt_returned, replacement_stack

hwid = r"USB\VID_0E8D&PID_7612"
node = hwid + r"\000000000-0000:00:05.0-1"
prefix = "WINWDM PnP: " + node + ": "
start = "wkndis: adapter ready, number 2\n" + prefix + "START_DEVICE 00000000\n"
running = start + prefix + "system power S0 00000000\n"
init = "w95gate initialize 1234 00060014\n"
halt = "w95gate halt 1234 3\n"
assert replacement_stack(running, hwid, 1, False) == (node, "2", None)
assert replacement_stack(init + running, hwid, 1, True) == (node, "2", "1234")
assert replacement_stack(running, hwid, 1, True) is None
assert replacement_stack(running, hwid, 2, False) is None
assert replacement_stack(start, hwid, 1, False) is None
assert replacement_stack(running + prefix + "request 9 start withdrawn\n", hwid, 1, False) is None
assert replacement_stack(running + prefix + "REMOVE_DEVICE 00000000\n", hwid, 1, False) is None
assert replacement_stack(init + running + halt, hwid, 1, True) is None
assert halt_returned(halt, "1234") and not halt_returned(halt, "123")
begun = "WINWDM PnP: shutdown begun: 2 started stack(s)\n"
ended = "WINWDM PnP: shutdown pass ended: 2 stack(s) told, 0 passed over\n"
power = prefix + "system power shutdown 00000000\n"
enter = "w95gate shutdown-enter 1234\n"
returned = "w95gate shutdown-return 1234\n"
assert all(final_shutdown_evidence(begun + power + ended, node, None, False).values())
assert all(final_shutdown_evidence(halt + begun + enter + returned + power + ended, node, "1234", False).values())
assert not final_shutdown_evidence(begun + returned + enter + power + ended, node, "1234", True)["shutdown_callback"]
assert not final_shutdown_evidence(begun + enter + power + ended + returned, node, "1234", True)["shutdown_callback"]
assert not final_shutdown_evidence(begun + enter + returned + power + ended + halt, node, "1234", True)["shutdown_no_halt"]
assert not final_shutdown_evidence(begun + power + ended, node + "1", None, True)["replacement_shutdown"]
assert not final_shutdown_evidence(begun + power, node, None, True)["shutdown_power_pass"]
assert not final_shutdown_evidence(power + begun + ended, node, None, True)["replacement_shutdown"]
print("Windows 95 lifecycle fixtures passed")
