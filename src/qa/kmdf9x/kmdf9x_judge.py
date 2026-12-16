"""Judge for the KMDF-on-9x reading (design record 0084): reads the debug console of the reading start, the
configuration manager walk (WWCMST.EXE output) and the staging step's files. Pure functions, no guest.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import re

DN_STARTED = 0x00000008
PNP_SUMMARY = "KMDFT PNP SUMMARY pass="
NODE = r"ROOT\*WWKMDF\0000"


def devnode(cmst, node=NODE):
    """(status, problem) of the client's devnode in the last walk, or None."""
    found = None
    for line in cmst.splitlines():
        m = re.match(r"CONFIGMG devnode (\S+) result (\d+) status ([0-9a-fA-F]+) problem (\d+)", line.strip())
        if m and m[1].upper() == node.upper() and int(m[2]) == 0:
            found = (int(m[3], 16), int(m[4]))
    return found


def has_e9_pnp_summary(client):
    """The E9 build carries a separate string from the DbgPrint format."""
    return PNP_SUMMARY.encode("ascii") + b"\0" in client


def judge(system, debug, cmst, layfiles, kmdf_dir, *, require_pnp_summary=False):
    """Checks as (name, ok, text). ok None is informational. layfiles: the text WKWDFX wrote when it laid the
    files plus its exit marker lines; kmdf_dir: the directory listing of the WKWDF folder after the lay."""
    lines = [l.strip() for l in debug.splitlines()]
    out = []

    def has(s):
        return any(s in l for l in lines)

    laid = ("wdfldr.sys" in kmdf_dir.lower() and "wdf01000.sys" in kmdf_dir.lower())
    out.append(("files_laid", laid, "WKWDFX laid wdfldr.sys and wdf01000.sys into WKWDF"))
    out.append(("extractor_exit_0", "errorlevel-after-install-9" in layfiles and "nonzero" not in layfiles.split(),
                "WKWDFX install exited 0"))
    # wdfldr.sys's DbgPrint of an absent optional value under the client's service key (STATUS_OBJECT_NAME_NOT_FOUND)
    # is its normal path on NT as well; the bind's own status line decides.
    fail = [l for l in lines if re.search(r"WKW120: KMDF|KMDF publication|WDFLDR|wdf01000", l, re.I) and
            re.search(r"fail|refus|not found|cannot|unresolved|bad|unsupported|unavailable|invalid mapped image|status 0x0*[1-9a-f][0-9a-f]*\b|\s-?[1-9]\d*\s*$", l, re.I) and
            not re.search(r"FxLdrQueryData - ERROR: ZwQueryValueKey failed with status 0xc0000034\b", l, re.I)]
    out.append(("no_kmdf_failure_line", not fail, "no WKW120 KMDF failure line on the debug console" + ("" if not fail else ": " + "; ".join(fail[:4]))))
    if system != "95osr2":
        out.append(("device_init", has("WKW120: Device_Init"), "WKW120.VXD ran its Device_Init"))
    # The bind is checked independently of the test device start.
    bind = has("WdfVersionBind - Returning with Status 0x0")
    registered = any(re.search(r"LibraryRegisterClient: exit: status 0\b", l) for l in lines)
    bind_text, registered_text = ("the client's WdfVersionBind returned 0 (wdfldr's own trace)",
                                  "wdf01000.sys registered the client")
    if system != "95osr2":
        # On 98 and Me NTKERN's DbgPrint does not reach the debug console, so wdfldr's and wdf01000's own lines may be
        # absent; WKW120.VXD logs the results of the calls it forwards (record 0084, section 6). wdf01000's
        # WdfRegisterLibrary returning 0 and the client's bind returning 0 together stand for the client's
        # registration: wdfldr's bind fails when the library refuses the client.
        wkw_bind = any(re.fullmatch(r"WKW120: KMDF WdfVersionBind returned 0", l) for l in lines)
        wkw_lib = any(re.fullmatch(r"WKW120: KMDF WdfRegisterLibrary returned 0", l) for l in lines)
        if not bind and wkw_bind:
            bind, bind_text = True, "the client's WdfVersionBind returned 0 (WKW120.VXD's line)"
        if not registered and wkw_bind and wkw_lib:
            registered, registered_text = True, ("wdf01000.sys registered with wdfldr and the client's bind returned 0 "
                                                 "(WKW120.VXD's lines)")
    out.append(("kmdf_bind", bind, bind_text))
    out.append(("library_registered", registered, registered_text))
    if require_pnp_summary:
        summaries = [line for line in lines if line.startswith(PNP_SUMMARY)]
        success = bool(summaries) and all(
            re.fullmatch(r"KMDFT PNP SUMMARY pass=[1-9][0-9]* fail=0", line) for line in summaries
        )
        out.append(("pnp_summary", success, "; ".join(summaries) or "no KMDFT PNP SUMMARY on the debug console"))
    dn = devnode(cmst)
    if dn is None:
        out.append(("info_client_devnode", None, "the client devnode %s was not in the walk (no CFGMGR32 on 95)" % NODE))
    else:
        status, problem = dn
        out.append(("info_client_devnode", None, "client devnode status %08x problem %d, started %s" %
                    (status, problem, "yes" if problem == 0 and status & DN_STARTED else "no")))
    unresolved = [l for l in lines if re.search(r"(unresolved|missing|refused|cannot resolve|not found)", l, re.I) and "WKW120: KMDF" not in l]
    out.append(("info_loader_lines", None, "loader lines naming a missing import or file: %s" % ("; ".join(unresolved[:6]) or "none")))
    return out
