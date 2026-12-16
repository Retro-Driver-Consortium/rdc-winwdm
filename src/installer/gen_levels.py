"""Generate the installer policy includes from levels.json.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent

# Flip a gate in levels.json after the work and readings in
# gate_requirements. Update the reason, then rerun this script.
# Rows: native WDM, default WDM, WDM states in label order.
# O = offered, A = approximate, G = greyed. W/Y are availability gates.
GATES = {"W": "WDM98", "Y": "WDM600"}
NOTICE = ("Copyright (c) 2026 Retro Driver Consortium.",
          "SPDX-License-Identifier: GPL-2.0-or-later",
          "Generated from levels.json by gen_levels.py.")


def label(data, value, native=False):
    if not value:
        return "WDM none"
    name = data.get("native_labels", {}).get("wdm", {}).get(value) if native else None
    return f"WDM {value} ({name or data['wdm'][value]})"


def number(value):
    major, minor = value.split(".")
    return "0x" + major + minor.zfill(2)


def policy(data, row):
    native, default, codes = row
    states = ""
    reasons = {}
    for code in codes:
        if code in GATES:
            gate = GATES[code]
            status, reason = data["gates"][gate]
            assert status in ("greyed", "offered")
            if status == "greyed":
                reasons[gate] = reason
            code = "A" if status == "offered" else "G"
        states += code
    return (f"This system: {label(data, native, native=True)}", native, default,
            states, reasons.get("WDM98", ""), reasons.get("WDM600", ""))


def render(data):
    c = ["/*", *(" * " + line for line in NOTICE), " */"]
    nsis = ["; " + line for line in NOTICE]
    nsis += ["!macro LoadLevelPolicy"]
    names = ("NativeText", "NativeWdm", "DefaultWdm", "WdmStates", "WdmReason",
             "Wdm600Reason")
    for i, (system, row) in enumerate(data["systems"].items()):
        values = policy(data, row)
        nsis.append('  ${' + ("If" if i == 0 else "ElseIf") + f'}} $LevelSystem == "{system}"')
        nsis.extend(f'    StrCpy ${name} "{value}"' for name, value in zip(names, values))
        native, _, default, states, _, _ = values
        c.append(f'#define WK_NATIVE_{system} "{native}"')
        c.append(f'#define WK_WDM_STATES_{system} "{states}"')
        c.append(f'#define WK_DEFAULT_WDM_{system} {number(default) if default else 0}')
    nsis += ["  ${EndIf}", "!macroend"]
    c.append("static const WK_SETUP_LEVEL setupWdm[] = {")
    nsis.append("!macro WdmLevels action")
    for i, value in enumerate(data["wdm"]):
        name = label(data, value)
        c.append(f'    {{{number(value)}, "{value}", "{name}"}},')
        nsis.append(f'  !insertmacro ${{action}} Wdm {i} "{value}" {number(value)} "{name}"')
    c.append("};")
    nsis.append("!macroend")
    return {
        HERE / "../gui/setup_level_data.h": c,
        HERE / "setup_level_data.nsh": nsis,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    data = json.loads((HERE / "levels.json").read_text(encoding="ascii"))
    for path, lines in render(data).items():
        text = "\n".join(lines) + "\n"
        if args.check:
            if path.read_text(encoding="ascii") != text:
                parser.exit(1, f"{path.name} differs from levels.json. Run gen_levels.py.\n")
        else:
            path.write_bytes(text.replace("\n", "\r\n").encode("ascii"))


if __name__ == "__main__":
    main()
