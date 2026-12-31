# The Program Manager wizard's KMDF component on NT 3.1 to 3.51 (design
# record 0101, amendment "the own route on NT 3.1 to 3.51"): runs
# kmdfnt3_wizard_test.c over gui/kmdfnt3.c, then each altered copy of
# gui/kmdfnt3.c, which the case named must refuse, and each altered copy of
# gui/install.c, which install_rollback_test.c's case named must refuse.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile


SRC = Path(__file__).resolve().parents[1]

# (case, original, altered) on gui/kmdfnt3.c.
CORE_ALTERATIONS = (
    ("digests", "    if (memcmp(helper, r->Request->HelperSha, 32) || memcmp(metadata, r->Request->MetadataSha, 32)) {",
     "    if (0 && (memcmp(helper, r->Request->HelperSha, 32) || memcmp(metadata, r->Request->MetadataSha, 32))) {"),
    ("digests", "memcmp(helper, r->Request->HelperSha, 32) || memcmp(metadata",
     "(memcmp(helper, r->Request->HelperSha, 32) & 0) || memcmp(metadata"),
    ("digests", "|| memcmp(metadata, r->Request->MetadataSha, 32)) {",
     "|| (memcmp(metadata, r->Request->MetadataSha, 32) & 0)) {"),
    ("digests", "    if (memcmp(helper, r->Request->HelperSha, 32) || memcmp(metadata, r->Request->MetadataSha, 32)) {",
     "    if (!r->Request->Uninstall && (memcmp(helper, r->Request->HelperSha, 32) || memcmp(metadata, r->Request->MetadataSha, 32))) {"),
    ("digests", "    if (stage(r) || receipt(r, WK_KMDF_RECEIPT_REMOVING) || run(r, WK_KMDF_RUN_REMOVE, &code))",
     "    if (receipt(r, WK_KMDF_RECEIPT_REMOVING) || stage(r) || run(r, WK_KMDF_RUN_REMOVE, &code))"),
    ("upgrade", "        return stop(r, WK_KMDF_FAILED, M_FINISH);", "        return removal(r);"),
    ("upgrade", "    if (code == WK_KMDF_X_DEFERRED || code == WK_KMDF_X_LOCKED) return stop(r, WK_KMDF_RESTART, M_MAINTAIN);",
     "    if (code == WK_KMDF_X_LOCKED) return stop(r, WK_KMDF_RESTART, M_MAINTAIN);"),
    ("upgrade", "return upgrade(r);\n        return WK_KMDF_OK;", "return upgrade(r);\n        return maintain(r);"),
    ("upgrade", "        if (r->Request->Upgrade || found != WK_KMDF_RECEIPT_INSTALLED) return upgrade(r);",
     "        if (r->Request->Upgrade || (found != WK_KMDF_RECEIPT_INSTALLED && found != WK_KMDF_RECEIPT_UPGRADE))\n"
     "            return upgrade(r);"),
    ("upgrade", "        if (r->Request->Upgrade || found != WK_KMDF_RECEIPT_INSTALLED) return upgrade(r);",
     "        if (r->Request->Upgrade || (found != WK_KMDF_RECEIPT_INSTALLED && found != WK_KMDF_RECEIPT_INSTALL))\n"
     "            return upgrade(r);"),
    ("upgrade", "finishes it. Then maintain either way. */\n        return upgrade(r);",
     "finishes it. Then maintain either way. */\n        return install(r, 0);"),
    ("fresh-install", "return guarded(r, refused, code);", "return guarded(r, WK_KMDF_RECEIPT_NONE, code);"),
    ("fresh-install", "code == WK_KMDF_X_USAGE) && receipt(r, refused)", "code == WK_KMDF_X_USAGE) && receipt(r, WK_KMDF_RECEIPT_NONE)"),
    ("upgrade", "(found == WK_KMDF_RECEIPT_WANTED || found == WK_KMDF_RECEIPT_INSTALL) && receipt(",
     "found == WK_KMDF_RECEIPT_WANTED && receipt("),
    ("upgrade", " || found == WK_KMDF_RECEIPT_WANTED || found == WK_KMDF_RECEIPT_INSTALL) {\n",
     " || found == WK_KMDF_RECEIPT_WANTED) {\n"),
    ("upgrade", "(code == WK_KMDF_X_OK || code == WK_KMDF_X_PENDING_UPGRADE || code == WK_KMDF_X_PENDING_UPGRADE_AFTER)", "0"),
    ("removal", "(code == WK_KMDF_X_OK || code == WK_KMDF_X_PENDING_UPGRADE || code == WK_KMDF_X_PENDING_UPGRADE_AFTER)",
     "code == WK_KMDF_X_OK"),
    ("upgrade", "    if (found == WK_KMDF_RECEIPT_NONE) return ops->WriteReceipt(ops->Context, WK_KMDF_RECEIPT_WANTED);\n",
     "    if (found == WK_KMDF_RECEIPT_NONE) return WK_KMDF_OK;\n"),
    ("upgrade", "        if ((found == WK_KMDF_RECEIPT_WANTED || found == WK_KMDF_RECEIPT_INSTALL) && receipt(",
     "        if (found == WK_KMDF_RECEIPT_INSTALL && receipt("),
    ("upgrade", "found == WK_KMDF_RECEIPT_NONE || found == WK_KMDF_RECEIPT_WANTED || found == WK_KMDF_RECEIPT_INSTALL) {",
     "found == WK_KMDF_RECEIPT_NONE || found == WK_KMDF_RECEIPT_INSTALL) {"),
    ("interrupted", "    if (r->Outcome->Receipt != WK_KMDF_RECEIPT_UPGRADE && receipt(r, WK_KMDF_RECEIPT_UPGRADE)) return WK_KMDF_FAIL;",
     "    if (receipt(r, WK_KMDF_RECEIPT_INSTALLED)) return WK_KMDF_FAIL;"),
    ("availability", "    if (hostRefused) return WK_KMDF_PROCESSORS;",
     "    (void)hostRefused;"),
    ("availability", "    return (version & 0x800000ffUL) < 4 ? WK_SETUP_LOG_NT3 : WK_SETUP_LOG;",
     "    return (version & 0x800000ffUL) < 3 ? WK_SETUP_LOG_NT3 : WK_SETUP_LOG;"),
    ("recovery", "    if (run(r, WK_KMDF_RUN_STATUS, &code)) return WK_KMDF_FAIL;\n    switch (code) {",
     "    if (found == WK_KMDF_RECEIPT_INSTALLED) return r->Request->Upgrade ? upgrade(r) : maintain(r);\n"
     "    if (run(r, WK_KMDF_RUN_STATUS, &code)) return WK_KMDF_FAIL;\n    switch (code) {"),
    ("removal", "    if (unchanged(code)) return guarded(r, prior, code);\n    /* Nothing changed.",
     "    if (unchanged(code)) { (void)prior; (void)guarded; if (receipt(r, WK_KMDF_RECEIPT_RESTART)) return WK_KMDF_FAIL;"
     " return stop(r, WK_KMDF_RESTART, M_RESTART); }\n    /* Nothing changed."),
    ("removal", "    if (receipt(r, prior)) return WK_KMDF_FAIL;\n    return stop(r, WK_KMDF_FAILED, unchanged(code));",
     "    (void)prior;\n    return stop(r, WK_KMDF_FAILED, unchanged(code));"),
    ("removal", " : code == WK_KMDF_X_ROUTE_MALFORMED ? M_ROUTE :", " :"),
    ("upgrade", "MALFORMED ? M_ROUTE :", "MALFORMED ? M_DAMAGED :"),
    ("fresh-install", "code == WK_KMDF_X_PROCESSORS ? WkKmdfUnavailableText(WK_KMDF_PROCESSORS) : NULL;", "NULL;"),
    ("upgrade", "return install(r, code == WK_KMDF_X_PENDING_INSTALL);", "return install(r, 0);"),
    ("removal", "        return stop(r, WK_KMDF_FAILED, M_NEWER);", "        return stop(r, WK_KMDF_FAILED, M_REMOVE);"),
    ("removal", "        if (code == WK_KMDF_X_OWNERSHIP) return receipt(r, WK_KMDF_RECEIPT_NONE);\n", ""),
    ("removal", "        if (run(r, WK_KMDF_RUN_STATUS, &code)) return WK_KMDF_FAIL;\n        if (code == WK_KMDF_X_OWNERSHIP) return receipt(",
     "        if (code == WK_KMDF_X_OWNERSHIP) return receipt("),
    ("removal", "    if (code == WK_KMDF_X_OK) return receipt(r, WK_KMDF_RECEIPT_NONE);\n    if (unchanged(code))",
     "    if (code == WK_KMDF_X_OK) return WK_KMDF_OK;\n    if (unchanged(code))"),
    ("fresh-install", "    if ((code == WK_KMDF_X_ROUTE || code == WK_KMDF_X_USAGE) &&", "    if (code == WK_KMDF_X_USAGE &&"),
    ("fresh-install", "    if (unchanged(code)) return guarded(r, refused, code);\n", ""),
    ("recovery", "    case WK_KMDF_X_PENDING_UPGRADE_AFTER:\n", ""),
    ("recovery", "        if (removal(r)) return WK_KMDF_FAIL;\n        return install(r, 0);",
     "        return install(r, 0);"),
    ("adoption", "found != WK_KMDF_RECEIPT_INSTALLED) return upgrade(r);",
     "(found != WK_KMDF_RECEIPT_INSTALLED && found != WK_KMDF_RECEIPT_NONE && found != WK_KMDF_RECEIPT_ADOPT))\n"
     "            return upgrade(r);"),
    ("adoption", "        if ((found == WK_KMDF_RECEIPT_NONE || found == WK_KMDF_RECEIPT_WANTED) && receipt(r, WK_KMDF_RECEIPT_ADOPT))\n"
     "            return WK_KMDF_FAIL;\n",
     "        (void)found;\n"),
    ("trust", "    if (code == WK_KMDF_X_TRUST_NOACL) {", "    if (code == WK_KMDF_X_TRUST_OPEN) {"),
    ("trust", "    } else if (code != WK_KMDF_X_OK) {", "    } else if (code == WK_KMDF_X_TRUST_UNCHECKED) {"),
    ("helpers", "tries < 16 && status == WK_KMDF_NAME_COLLISION", "tries < 16 && status != 0"),
    ("helpers", "tries < 16 && status", "tries < 17 && status"),
    ("helpers", "(version & 0x800000ffUL) < 4 ? \"\\\\DosDevices", "(version & 0x800000ffUL) < 3 ? \"\\\\DosDevices"),
    ("helpers", "        if (i > 3 && windows[i - 1] == '\\\\') return 0;\n", ""),
    ("helpers", "    if (n > cap - fixed) n = cap - fixed;\n", "    if (n > cap - fixed) n = cap - fixed + 1;\n"),
    ("removal-marks", "    return receipt != WK_KMDF_RECEIPT_NONE && receipt != WK_KMDF_RECEIPT_REMOVING &&\n           receipt != WK_KMDF_RECEIPT_RESTART;",
     "    return receipt != WK_KMDF_RECEIPT_NONE && receipt != WK_KMDF_RECEIPT_REMOVING;"),
    ("removal-marks", "    if (found == WK_KMDF_RECEIPT_WANTED) return WK_KMDF_OK;\n", ""),
    ("removal-marks", "    if (found == WK_KMDF_RECEIPT_WANTED) return WK_KMDF_OK;\n    if (!WkKmdfReceiptKeeps(found)) return WK_KMDF_OK;\n    return ops->WriteReceipt(ops->Context, WK_KMDF_RECEIPT_REMOVING)",
     "    if (found == WK_KMDF_RECEIPT_WANTED) return ops->WriteReceipt(ops->Context, WK_KMDF_RECEIPT_NONE);\n    if (!WkKmdfReceiptKeeps(found)) return WK_KMDF_OK;\n    return ops->WriteReceipt(ops->Context, WK_KMDF_RECEIPT_REMOVING)"),
    ("helpers", "    return !(attributes & 0x410UL) && !sizeHigh && sizeLow <= limit;",
     "    return !(attributes & 0x410UL) && !(sizeHigh & 0) && sizeLow <= limit;"),
)

UNINSTALL_KMDF = ("    if ((GetVersion() & 0xffUL)<4) {\n        BOOL restart;\n"
                  "        i=WkKmdfApply(w,0,0,FALSE,&restart);\n        settleSystemHive();\n"
                  "        if (i!=WK_KMDF_DONE) return FALSE;\n    }\n")
UNINSTALL_EARLY = ("    /* Before the kit is removed: a WDMHOST made by HOSTCTL stays with its\n"
                   "     * drivers, and its start goes back to what it was before this kit set\n"
                   "     * it. A kit whose HOSTCTL is gone can still be removed; the start then\n"
                   "     * stays as it is. */\n"
                   "    if (own || !cngAbsent(to)) {\n        i=hostTool(dir,\"early restore\");\n        settleSystemHive();\n"
                   "        if (i!=0 && i!=3) return error(w,\"Could not put back how the driver host starts. "
                   "Run Uninstall again to retry.\");\n"
                   "        /* The sound driver entries that HOSTCTL made by itself. */\n"
                   "        i=hostTool(dir,\"winmm remove\");\n        settleSystemHive();\n"
                   "        if (i!=0) return error(w,\"Could not put back the sound driver entries. "
                   "Run Uninstall again to retry.\");\n"
                   "        /* As Explorer Setup's uninstaller removes a host of its own. */\n"
                   "        if (own) {\n"
                   "            static const char *const steps[]={\"midi remove\",\"wave remove\",\"host unregister\"};\n"
                   "            unsigned step;\n"
                   "            for (step=0;step<sizeof(steps)/sizeof(*steps);++step) {\n"
                   "                i=hostTool(dir,steps[step]);\n"
                   "                settleSystemHive();\n"
                   "                if (i!=0) return error(w,\"Uninstall could not remove the driver host. Run Uninstall again to retry.\");\n"
                   "            }\n"
                   "            if (!setHostOwned(FALSE))\n"
                   "                return error(w,\"Uninstall could not remove the driver host. Run Uninstall again to retry.\");\n"
                   "        }\n"
                   "    }\n")
UNINSTALL_DRIVER = ("    if (!driverChange(driver,FALSE)) return error(w,\"Could not unregister the driver. "
                    "Close RDC WinWDM Info and retry.\");\n")
KMDF_APPLY = "    result=WkKmdfApply(w,choice,upgrade,silentInstall,&restart);\n"
KMDF_READY = "    if (!kmdfReady(dir,source,leaf,versionPath)) {\n"
# The volume check and its refusal, then the helper's step.
KMDF_READY_BLOCK = (KMDF_READY + "        installExitCode=1;\n        return error(w,\"Setup could not confirm the kit's "
                    "files on the disk, so the KMDF framework was not changed. Run Setup again to retry.\");\n"
                    "    }\n" + KMDF_APPLY)

# (install_rollback_test case, build, original, altered) on gui/install.c;
# build "win32" is install_rollback_test, "maint" install_maintenance_test.
INSTALL_ALTERATIONS = (
    ("a restart is noted, and told to a starter", "maint",
     "    if (kmdfRestart) noteRestart();\n", ""),
    ("a restart is noted, and told to a starter", "maint",
     "approximateBefore!=approximateAfter) levelsChanged=TRUE;", "approximateBefore!=approximateAfter) levelsChanged=FALSE;"),
    ("a restart is noted, and told to a starter", "maint",
     "    return redistRun && restartNoted ? 10 : 0;", "    return restartNoted ? 10 : 0;"),
    ("a restart is noted, and told to a starter", "maint",
     "    installExitCode=redistRun ? 5 : 2;", "    installExitCode=2;"),
    ("a restart is noted, and told to a starter", "maint",
     "NULL,REG_OPTION_VOLATILE,", "NULL,0,"),
    ("a restart is noted, and told to a starter", "maint",
     "if (upgrade || driverChanged || hostChanged || audioRestart || levelsChanged) noteRestart();",
     "if (upgrade || driverChanged || hostChanged || levelsChanged) noteRestart();"),
    ("NT 3.x Uninstall removes the KMDF framework first", "win32",
     UNINSTALL_KMDF + UNINSTALL_EARLY + "#endif\n" + UNINSTALL_DRIVER,
     UNINSTALL_EARLY + "#endif\n" + UNINSTALL_DRIVER + "#ifdef _WIN32\n" + UNINSTALL_KMDF + "#endif\n"),
    ("NT 3.x Uninstall removes the KMDF framework first", "win32",
     UNINSTALL_KMDF + UNINSTALL_EARLY, UNINSTALL_EARLY + UNINSTALL_KMDF),
    ("NT 3.x Uninstall removes the KMDF framework first", "win32",
     "        if (i!=WK_KMDF_DONE) return FALSE;",
     "        (void)WkKmdfApply(w,0,0,FALSE,&restart);"),
    ("upgrade marks the KMDF framework before the version", "maint",
     "if (!kmdfMark() || !commitKitVersion(versionPath))", "if (!commitKitVersion(versionPath) || !kmdfMark())"),
    ("upgrade marks the KMDF framework before the version", "maint",
     "    return WkKmdfMark()==WK_KMDF_OK;", "    return WkKmdfAvailable()!=WK_KMDF_OFFERED || WkKmdfMark()==WK_KMDF_OK;"),
    ("upgrade marks the KMDF framework before the version", "maint",
     "    if (!kmdfKept()) return WkKmdfMarkRemoving()==WK_KMDF_OK;\n", "    if (!kmdfKept()) return TRUE;\n"),
    ("upgrade marks the KMDF framework before the version", "maint",
     "kmdfChoice<0 ? WkKmdfReceiptKeeps(WkKmdfReceipt())", "kmdfChoice<0 ? WkKmdfReceipt()!=WK_KMDF_RECEIPT_NONE"),
    ("NT 3.x KMDF step after the volume flush", "maint",
     KMDF_READY, "    if (0 && !kmdfReady(dir,source,leaf,versionPath)) {\n"),
    ("NT 3.x KMDF step after the volume flush", "maint",
     "WkKmdfMark()==WK_KMDF_OK ? WkKmdf", "WkKmdfMark()!=9 ? WkKmdf"),
    ("NT 3.x KMDF step after the volume flush", "maint",
     "    if (choice && WkKmdfReceipt()==WK_KMDF_RECEIPT_NONE && WkKmdfMark()!=WK_KMDF_OK) {",
     "    if (choice && WkKmdfReceipt()==WK_KMDF_RECEIPT_NONE && WkKmdfMark()==9) {"),
    ("NT 3.x KMDF step after the volume flush", "maint",
     "    if (choice && WkKmdfReceipt()==WK_KMDF_RECEIPT_NONE && WkKmdfMark()!=WK_KMDF_OK) {", "    if (choice==9) {"),
    ("NT 3.x KMDF step after the volume flush", "maint",
     "    if (!kmdfMark()) goto failed;\n#endif\n    f=fopen(manifest,\"wb\");\n",
     "#endif\n    f=fopen(manifest,\"wb\");\n    if (f && !kmdfMark()) goto failed;\n"),
    ("NT 3.x KMDF step after the volume flush", "maint", "    if (!kmdfMark()) goto failed;\n", "    (void)kmdfMark();\n"),
    ("NT 3.x KMDF step after the volume flush", "maint", KMDF_READY_BLOCK, KMDF_APPLY + KMDF_READY_BLOCK[:-len(KMDF_APPLY)]),
    ("NT 3.x KMDF step after the volume flush", "maint",
     "    ok=flushHandle(h,volume);", "    ok=TRUE;"),
    ("NT 3.x KMDF step after the volume flush", "maint",
     "    if (!flushPath(versionPath,FALSE)) return FALSE;\n    if (dir[1]!=':')",
     "    (void)versionPath;\n    if (dir[1]!=':')"),
)

HOST_OTHERS = "other programs' files in the HOST folder"
INSTALL_ALTERATIONS += (
    (HOST_OTHERS, "maint", "        if (!cngAbsent(path) && readHostReceipt(target,next,id)!=1) return FALSE;", "        if (!cngAbsent(path) && readHostReceipt(target,next,id)<0) return FALSE;"),
    (HOST_OTHERS, "maint", "    return cngAbsent(path) || (hostIdentity(path,id) && hostRecorded(target,id)==1);",
     "    return cngAbsent(path) || readHostReceipt(target,TRUE,id)>0;"),
    (HOST_OTHERS, "maint", "        case 1: if (remove(path)) return FALSE; break;\n        case 0: *left=TRUE; break;",
     "        case 1: case 0: if (remove(path)) return FALSE; break;"),
    (HOST_OTHERS, "maint", "            switch (hostRecorded(target,id)) {", "            switch (next ? hostRecorded(target,id) : 1) {"),
    ("a file of the HOST folder fails or is cut", "maint", "placeHostSide(stage,NULL,wanted,next)", "writeHostReceipt(next,wanted)"),
    ("a file of the HOST folder fails or is cut", "maint", "    wsprintf(stage,\"%s\\\\HOSTCTL.N16\",dir);", "    (void)dir;\n    wsprintf(stage,\"%s2\",staged);"),
)

SYSTEM_OTHERS = "other programs' files under Setup's names in DRIVERS"
SYSTEM_FAULTS = "a file for the system's folder fails or is cut"
INSTALL_ALTERATIONS += (
    # Any file under one of the three names taken for the kit's.
    (SYSTEM_OTHERS, "maint", "    if (cngIdentity(f,id) && systemFileKnown(file,id))\n", "    if (cngIdentity(f,id) && (systemFileKnown(file,id) || *id))\n"),
    # The names not looked at before the first change.
    (SYSTEM_OTHERS, "maint", "                } else if (!systemNameUsable(target,i)) return FALSE;", "                }"),
    (SYSTEM_OTHERS, "maint", " || !systemNameUsable(side,0) ||", " ||"),
    # Another's file in the way of a driver that is current.
    (SYSTEM_OTHERS, "maint", "    if (sameImage(target,source)) return systemCopy(stage,file,TRUE)!=COPY_HELD;", "    if (sameImage(target,source)) return removeStage(stage);"),
    (SYSTEM_OTHERS, "maint", "(same ? systemCopy(stage,0,TRUE)!=COPY_HELD :", "(same ? removeStage(stage) :"),
    # A part of a file as proof that the driver was lost.
    (SYSTEM_OTHERS, "maint", "    if (systemCopy(path,file,FALSE)==COPY_OURS) return TRUE;", "    if (!cngAbsent(path)) return TRUE;"),
    # Uninstall by name, without the release of 1.7, and without this kit's receipts.
    (SYSTEM_OTHERS, "maint", "systemCopy(stage,i,TRUE)==COPY_HELD) return FALSE;", "!removeStage(stage)) return FALSE;"),
    (SYSTEM_OTHERS, "maint", "        if (!strcmp(id,systemFiles[file].released[i])) return TRUE;", "        if (i != 1 && !strcmp(id,systemFiles[file].released[i])) return TRUE;"),
    (SYSTEM_OTHERS, "maint", "        if (readHostReceipt(to,FALSE,systemBundled[i])!=1) systemBundled[i][0]=0;", "        systemBundled[i][0]=0;"),
    (SYSTEM_OTHERS, "maint", "    removeHostSide();\n    return TRUE;", "    if (0) removeHostSide();\n    return TRUE;"),
    # Made under its name in the system's folder.
    (SYSTEM_FAULTS, "maint", "!placeHostSide(made,source,systemBundled[file],stage)", "!copy(source,stage)"),
    (SYSTEM_FAULTS, "maint", "!placeHostSide(made,source,systemBundled[0],side)", "!copy(source,side)"),
    # The kit folder's way, which writes under the stage's name and deletes it on a failure.
    (SYSTEM_FAULTS, "maint", "    if (!flushPath(stage,FALSE) || !sameImage(stage,source) || !moveStage(stage,target)) {\n        WK_TRACE(\"upgrade replacement failed\",target,GetLastError());\n        return FALSE;",
     "    if (!refreshStagedFile(source,target,stage,changed)) {\n        return FALSE;"),
    # The stage of a lost driver deleted before the driver is back.
    (SYSTEM_FAULTS, "maint", "    if (cngAbsent(target) && systemCopy(stage,file,FALSE)==COPY_OURS) {", "    if (0) {"),
)

FIRST_CUTS = "a first installation cut at every step"
FIRST_OTHERS = "a WINWDM folder of someone else"
INSTALL_ALTERATIONS += (
    # No mark before the first file, and one that may not reach the disk (issue 0039).
    (FIRST_CUTS, "maint", "    if (!markUnfinished(dir)) goto failed;\n", "    if (0 && !markUnfinished(dir)) goto failed;\n"),
    (FIRST_CUTS, "maint", "    return ok && flushPath(path,FALSE);\n}\n\n/* The files of that", "    return ok;\n}\n\n/* The files of that"),
    # KIT.ID, KIT.VER and an option's marker used before they are on the disk.
    (FIRST_CUTS, "maint", "    if (!flushPath(manifest,FALSE)) goto failed;\n", ""),
    (FIRST_CUTS, "maint", "    } else ok=flushHandle(file,path); ", "    } "),
    (FIRST_CUTS, "maint", "!ok || !flushPath(version,FALSE)) return FALSE;", "!ok) return FALSE;"),
    # A KIT.ID, a KIT.VER or an option's marker that a cut left in part.
    (FIRST_CUTS, "maint", "newMarkWhole(dir) && tornText(manifest,marker,sizeof(marker)-1) ? WK_KIT_ABSENT", "0 ? WK_KIT_ABSENT"),
    (FIRST_CUTS, "maint", "prefix=newMarkWhole(dir) && tornText(path,kitStamp,sizeof(kitStamp)-1);", "prefix=FALSE;"),
    (FIRST_CUTS, "maint", "cngAbsent(path) || owned(path) || !tornText(path,marker,sizeof(marker)-1)", "cngAbsent(path) || !cngAbsent(path)"),
    # Someone else's folder taken by the mark's name, or by a part of the mark beside other files.
    (FIRST_OTHERS, "maint", "    if (newMarkWhole(dir)) return TRUE;\n    wsprintf(path,\"%s\\\\KIT.NEW\",dir);\n    return tornText", "    wsprintf(path,\"%s\\\\KIT.NEW\",dir);\n    if (!cngAbsent(path)) return TRUE;\n    return tornText"),
    (FIRST_OTHERS, "maint", "tornText(path,newMark,sizeof(newMark)-1) && emptyFolder(dir,\"KIT.NEW\");", "tornText(path,newMark,sizeof(newMark)-1);"),
    (FIRST_OTHERS, "maint", "newMarkWhole(dir) && tornText(manifest,marker,sizeof(marker)-1) ? WK_KIT_ABSENT", "newMarkWhole(dir) ? WK_KIT_ABSENT"),
    # A rollback that drops the mark although a file of the kit is left.
    (FIRST_OTHERS, "maint", "cngAbsent(versionPath) && emptyFolder(dir,\"KIT.NEW\")) removeStage(to);", "cngAbsent(versionPath)) removeStage(to);"),
)

INSTALL_ALTERATIONS += tuple(
    # A step that adds to the SYSTEM hive without the flush after it.
    ("NT 3.x Uninstall removes the KMDF framework first" if kind == "win32" else "NT 3.x KMDF step after the volume flush",
     kind, before + "settleSystemHive();\n", before + ";\n") for kind, before in (
        ("maint", "    BOOL ok=WkService(driver,install);\n    "),
        ("maint", "    kmdfDone=kmdfStep(w,dir,source,leaf,versionPath,upgrade);\n    "),
        ("maint", "    i=hostTool(dir,\"early auto\");\n    "),
        ("win32", "        i=WkKmdfApply(w,0,0,FALSE,&restart);\n        "),
        ("win32", "        i=hostTool(dir,\"early restore\");\n        "),
        ("win32", "        i=hostTool(dir,\"winmm remove\");\n        ")))

INSTALL_FLAGS = {
    "win32": ["-DWK_INSTALL_TEST_WIN32", "-DWK_INSTALL_TRACE"],
    "maint": ["-DWK_INSTALL_TEST_WIN32", "-DWK_INSTALL_TRACE", "-DWK_INSTALL_MAINT_TEST"],
}


def read(name):
    return (SRC / name).read_text(encoding="ascii").replace("\r\n", "\n")


def main():
    cc = shlex.split(os.environ.get("CC", "cc"))
    flags = ["-std=c89", "-Wall", "-Wextra", "-Werror", "-Wdeclaration-after-statement", "-O2"]
    core = read("gui/kmdfnt3.c")
    build = SRC / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build) as folder:
        path = Path(folder)
        binary = path / "kmdfnt3_wizard_test"
        altered = path / "kmdfnt3.c"

        def compile_core(source):
            altered.write_text(source, encoding="ascii")
            return subprocess.run(cc + flags + ["-I", str(SRC / "gui"), str(SRC / "qa/kmdfnt3_wizard_test.c"),
                                                str(altered), "-o", str(binary)],
                                  capture_output=True, text=True).returncode == 0

        if not compile_core(core):
            raise SystemExit("kmdfnt3_wizard_test does not build")
        subprocess.run([str(binary)], check=True)
        for case, original, change in CORE_ALTERATIONS:
            if core.count(original) != 1:
                raise SystemExit("expected one alteration site for " + case + ": " + original[:60])
            # An altered copy that does not build is refused by the suite.
            if not compile_core(core.replace(original, change, 1)):
                raise SystemExit("altered copy does not build: " + case + ": " + change[:60])
            result = subprocess.run([str(binary), case], capture_output=True, text=True)
            if result.returncode != 1 or not result.stdout.startswith(case + ":"):
                raise SystemExit("altered copy survived " + case + ": " + change[:60])

        # install.c's altered copies, in a copy of the files its test reads.
        tree = path / "tree"
        for name in ("gui", "include", "rt", "qa/install_host"):
            shutil.copytree(SRC / name, tree / name)
        shutil.copy(SRC / "qa/install_rollback_test.c", tree / "qa")
        # As mk/gui.mk makes build/install_maintenance_levels.h.
        levels = subprocess.run([sys.executable, "-B", str(SRC / "qa/setup_level_policy_test.py"),
                                 "--maintenance-source"], capture_output=True, text=True, check=True)
        (tree / "install_maintenance_levels.h").write_text(levels.stdout, encoding="ascii")
        install = read("gui/install.c")
        target = tree / "gui/install.c"
        test = path / "install_test"
        version = re.search(r'^!define KIT_VERSION "([0-9.]+)"', read("installer/kit_version.nsh"), re.M).group(1)
        install_cc = cc + ["-DWK_KIT_VERSION=" + version, "-fno-builtin", "-I", str(tree / "rt"), "-I", str(tree), "-std=c11",
                           "-Wall", "-Wextra", "-Werror", "-O2"]

        def run_install(source, kind):
            target.write_text(source, encoding="ascii")
            built = subprocess.run(install_cc + INSTALL_FLAGS[kind] + [
                str(tree / "qa/install_rollback_test.c"), str(tree / "rt/rtsha256.c"), "-o", str(test)],
                capture_output=True, text=True)
            if built.returncode:
                return None
            return subprocess.run([str(test)], capture_output=True, text=True)

        for kind in INSTALL_FLAGS:
            result = run_install(install, kind)
            if result is None or result.returncode:
                raise SystemExit("install test (" + kind + ") fails over gui/install.c")
        for case, kind, original, change in INSTALL_ALTERATIONS:
            if install.count(original) != 1:
                raise SystemExit("expected one alteration site in install.c for " + case)
            result = run_install(install.replace(original, change, 1), kind)
            if result is None:
                raise SystemExit("altered install.c does not build: " + case + ": " + change[:60])
            line = [l for l in result.stdout.splitlines() if l.startswith(case)]
            if result.returncode == 0 or not line or not line[0].endswith("FAIL"):
                raise SystemExit("altered install.c survived " + case + ": " + change[:60])
    print("kmdfnt3_wizard_test: %d altered core copies and %d altered install.c copies refused"
          % (len(CORE_ALTERATIONS), len(INSTALL_ALTERATIONS)))


if __name__ == "__main__":
    main()
