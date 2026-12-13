"""Generate the installer policy includes from levels.json.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent

# Flip a gate's state in levels.json from greyed to offered after its
# provider and installer work and any readings required for availability
# under gate_requirements. Update the reason, then rerun this script.
# Rows: native WDM/NDIS, WDM/NDIS defaults, WDM/NDIS states in label order.
# O = offered, A = approximate, G = greyed. W/F/N/X/Y refer to the availability gates.
# H follows the NDIS51 gate but adds the 98 SE/Me HOSTCTL adoption instructions.
# X is the NDIS 6.20 choice where the NDIS 6 layer has its route (record 0117).
GATES = {"W": ("WDM98", "A"), "F": ("NDIS98FE", "O"),
         "N": ("NDIS51", "O"), "H": ("NDIS51", "O"), "X": ("NDIS620", "O"),
         "Y": ("WDM600", "A")}
NOTICE = ("Copyright (c) 2026 Retro Driver Consortium.",
          "SPDX-License-Identifier: GPL-2.0-or-later",
          "Generated from levels.json by gen_levels.py.")


def label(data, kind, value, native=False):
    if not value:
        return f"{kind.upper()} none"
    name = data.get("native_labels", {}).get(kind, {}).get(value) if native else None
    return f"{kind.upper()} {value} ({name or data[kind][value]})"


def number(value, kind="wdm"):
    major, minor = value.split(".")
    if kind == "ndis":
        # The NDIS version word: 5.1 is 0x501, 6.20 is 0x614 (wkvercap.h).
        return "0x%x" % (int(major) << 8 | int(minor))
    return "0x" + major + minor.zfill(2)


def policy(data, row):
    wnative, nnative, wdefault, ndefault, wstates, nstates = row
    native = (f'This system: {label(data, "wdm", wnative, native=True)}, '
              f'{label(data, "ndis", nnative, native=True)}')
    states = []
    reasons = {}
    for kind, codes in (("Wdm", wstates), ("Ndis", nstates)):
        state = ""
        for code in codes:
            if code in GATES:
                gate, offered = GATES[code]
                status, reason = data["gates"][gate]
                assert status in ("greyed", "offered")
                if status == "greyed":
                    reasons[gate if code in ("X", "Y") else kind] = reason
                elif code == "H":
                    reasons[kind] = data["ndis51_9x_setup_reason"]
                code = offered if status == "offered" else "G"
            state += code
        states.append(state)
    return (native, wnative, nnative, wdefault, ndefault, *states,
            reasons.get("Wdm", ""), reasons.get("Ndis", ""),
            reasons.get("WDM600", ""), reasons.get("NDIS620", ""))


def render(data):
    wdm = list(data["wdm"])
    ndis = [value for value in data["ndis"] if value[0] in "56"]
    c = ["/*", *(" * " + line for line in NOTICE), " */"]
    nsis = ["; " + line for line in NOTICE]
    nsis += ["!macro LoadLevelPolicy"]
    names = ("NativeText", "NativeWdm", "NativeNdis", "DefaultWdm", "DefaultNdis",
             "WdmStates", "NdisStates", "WdmReason", "NdisReason",
             "Wdm600Reason", "Ndis620Reason")
    for i, (system, row) in enumerate(data["systems"].items()):
        values = policy(data, row)
        nsis.append('  ${' + ("If" if i == 0 else "ElseIf") + f'}} $LevelSystem == "{system}"')
        nsis.extend(f'    StrCpy ${name} "{value}"' for name, value in zip(names, values))
        c.append(f'#define WK_NATIVE_{system} "{values[0]}"')
        c.append(f'#define WK_WDM_STATES_{system} "{values[5]}"')
        c.append(f'#define WK_NDIS_STATES_{system} "{values[6]}"')
        for kind, value in zip(("WDM", "NDIS"), values[3:5]):
            c.append(f'#define WK_DEFAULT_{kind}_{system} {number(value, kind.lower()) if value else 0}')
    nsis += ["  ${EndIf}", "!macroend"]
    for kind, options in (("Wdm", wdm), ("Ndis", ndis)):
        c.append(f"static const WK_SETUP_LEVEL setup{kind}[] = {{")
        nsis.append(f"!macro {kind}Levels action")
        for i, value in enumerate(options):
            name = label(data, kind.lower(), value)
            c.append(f'    {{{number(value, kind.lower())}, "{value}", "{name}"}},')
            nsis.append(f'  !insertmacro ${{action}} {kind} {i} "{value}" {number(value, kind.lower())} "{name}"')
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
