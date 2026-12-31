"""Run record 0178's host tests against altered copies of the code they guard.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later

Each alteration undoes one part of record 0178: Windows 95's RtlAssert
refusal put back (vmm_95ke_test.py), one part of the converter's Windows 95
route for a 98 WDM audio INF taken out (infconv_test.c), or WDMHOST.SYS's
class-module tables left unread by the catalogue generator (mkdrvnames.py,
then infconv_test.c over the table it writes). The unaltered sources pass;
every alteration must fail.

    python3 -I -B qa/wdmhda_alter.py selftest
"""

import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SRC / "qa"))

LOADER = (
    ("RtlAssert refused again on Windows 95",
     '        "RtlWalkFrameChain", "RtlVolumeDeviceToDosName",',
     '        "RtlAssert", "RtlWalkFrameChain", "RtlVolumeDeviceToDosName",'),
)
AUDIO95 = (
    ("no rate fallback on Windows 95", "createPinFallback(&file, &r, &tries) == &pinFile",
     "    if (pin) return pin;\n    /* The answer", "    return pin;\n    /* The answer"),
    ("the refused format left in the request", "r.Device.Rate == 11025",
     "    if (!pin) r->Device = first;", "    (void)first;"),
    ("a removed device asked again", "pinCreates == 1 && intersections == 1 && r.Device.Rate == 11025",
     "    for (; !pin && !removedStatus(a->Status) && i <", "    for (; !pin && (removedStatus(a->Status) || 1) && i <"),
    ("a pin its MEDIA child dropped asked again", "!pinCreates && !intersections && r.Device.Channels == 2",
     "    return WkPnpMediaPin(r) ? createPin(filter, r, a) : NULL;", "    return createPin(filter, r, a);"),
    ("a pending deletion not taken for a removal", "&agreed, &tries) == WK_AUDIO_STALE && intersections == 1",
     " || status == (NTSTATUS)0xc0000056L;", ";"),
    ("the negotiation goes on after a removal", "== WK_AUDIO_STALE && intersections == 1",
     "        if (removedStatus(a->Status)) {\n            result = WK_AUDIO_STALE;\n            break;",
     "        if (0) {\n            result = WK_AUDIO_STALE;\n            break;"),
    ("a dropped pin asked for a format", "&agreed, &tries) == WK_AUDIO_STALE && intersections == 1",
     "    if (dropped(a)) {\n        a->Status", "    if (dropped(a) && 0) {\n        a->Status"),
    ("a removed device asked for the agreed format", "!pinCreates && intersections == 1",
     "    if (!removedStatus(a->Status)) pin = createListedPin(filter, r, a);",
     "    pin = createListedPin(filter, r, a);"),
    ("a removal the intersection reports ignored", "pinCreates == 1 && intersections == 1 && r.Device.Channels == 2",
     "        if (!validPcm(&want) || !intersect(filter, r->Pin.Pin, &want, &agreed, a)) continue;",
     "        if (!validPcm(&want) || !intersect(filter, r->Pin.Pin, &want, &agreed, &(ATTEMPT){0})) continue;"),
    ("no 16-bit stereo try", "pinRates[1] == 44100 && intersections == 5",
     "        if (i % 3 == 0) want.Channels = 2;", "        (void)0;"),
    ("no 16-bit try in the agreed channels", "pinCreates == 4 && intersections == 3",
     "        if (i % 3 != 2) want.Bits = 16;", "        if (i % 3 == 0) want.Bits = 16;"),
    ("the agreed format asked before 16-bit stereo", "== &pinFile && pinCreates == 1 && intersections == 1",
     "    if (first.Channels != 2 || first.Bits != 16) {\n        want = first;",
     "    if (0) {\n        want = first;"),
    ("a MIDI pin given a PCM fallback", "pinCreates == 1 && !intersections",
     "    if (midiDirection(r->Direction)) return createListedPin(filter, r, a);",
     "    if (0) return createListedPin(filter, r, a);"),
    ("the fallback created without the intersection", "intersections == 5",
     "        if (!validPcm(&want) || !intersect(filter, r->Pin.Pin, &want, &agreed, a)) continue;\n        r->Device = agreed;",
     "        if (!validPcm(&want)) continue;\n        agreed = want;\n        r->Device = agreed;"),
)
CORE = (
    ("the first NTMPDriver write taken", "W9b the loader names the image the last write leaves",
     "(flags & 0x20) ? *slot != NULL : (!(flags & 2) || !*slot)", "(flags & 0x20) ? *slot != NULL : (!*slot)"),
    ("a deletion ignored", "W9b the loader names the image the last write leaves",
     "        if (flags & 4)\n            *slot = NULL;", "        if (flags & 4)\n            (void)0;"),
    ("a key-only row taken for a write", "W9b a key-only row writes no value",
     "        if (flags & (0x10 | 0x2000))\n            continue;", "        if (flags & 0x2000)\n            continue;"),
    ("a key-only-common row taken for a write", "W9b key-only-common and overwrite-only rows",
     "        if (flags & (0x10 | 0x2000))\n            continue;", "        if (flags & 0x10)\n            continue;"),
    ("an overwrite-only row written where none stands", "W9b key-only-common and overwrite-only rows",
     "(flags & 0x20) ? *slot != NULL :", "(flags & 0x20) ? 1 :"),
    ("another vendor's loader replaced", "W9b another vendor's loader kept",
     "    route = data && *data && (!loader || loader_98(in, loader));",
     "    route = data && *data && (!loader || loader_98(in, loader) || 1);"),
    ("a loader name matched in part", "W9b a loader name containing MMDEVLDR is another vendor's",
     '        if (!equal(item, "*ntkern") && !equal(item, "mmdevldr.vxd"))',
     '        if (!strstr(item, "ntkern") && !strstr(item, "MMDEVLDR") && !strstr(item, "mmdevldr"))'),
    ("a loader name without its extension taken for 98's", "W9b a bare mmdevldr is another vendor's loader",
     '        if (!equal(item, "*ntkern") && !equal(item, "mmdevldr.vxd"))',
     '        if (!equal(item, "*ntkern") && !equal(item, "mmdevldr.vxd") && !equal(item, "mmdevldr"))'),
    ("a vendor's loader kept only beside NTMPDriver",
     "W9b a vendor's loader with no NTMPDriver keeps a .Services image unregistered",
     '    if (loader && !route && !loader_98(in, loader) && !equal(loader, "*WDMKIT")) {',
     '    if (data && *data && loader && !route && !equal(loader, "*WDMKIT")) {'),
    ("DelReg consumers not counted", "W9b an AddReg section another device deletes is shared",
     '            if (!equal(l->key, "AddReg") && !equal(l->key, "DelReg") && !equal(l->key, "BitReg"))',
     '            if (!equal(l->key, "AddReg"))'),
    ("NT install sections counted as consumers", "W9b an AddReg section shared only with an NT section is rewritten",
     "        if (nt_decorated(t->name) && !t->used)\n            continue;",
     "        if (nt_decorated(t->name) && !t->used && 0)\n            continue;"),
    ("a .Services image over a vendor's loader", "W9b a vendor's loader beside a .Services image gets no second registration",
     "        note(in->run, 1, \"W9b another loader kept as written: \", loader);\n        s->w9_image = NULL;",
     "        note(in->run, 1, \"W9b another loader kept as written: \", loader);"),
    ("the loader image not in 8.3", "W9b NTMPDriver and the copied file agree in 8.3",
     "    image = short83(in->run, image ? image : data);\n    if (s->w9_image",
     "    image = image ? image : data;\n    if (s->w9_image"),
    ("AlsoInstall's image taken for 95", "W9b an image registered only through AlsoInstall is left as written",
     "    if ((!data || !*data) && also_data && *also_data) {\n        note(",
     "    if ((!data || !*data) && also_data && *also_data && (data = also_data)) {\n        note("),
    ("a .Services image registered beside an AlsoInstall-only image",
     "W9b a .Services image beside an image named only through AlsoInstall gets no registration",
     "    if (s->w9_image && !copied_from(in, s, s->w9_image, LOADER_95))\n        s->w9_image = NULL;",
     "    if (s->w9_image && !copied_from(in, s, s->w9_image, LOADER_95) && 0)\n        s->w9_image = NULL;"),
    ("a service image the section copies itself dropped", "W9b a service image the section copies itself keeps its loader",
     "    if (s->w9_image && !copied_from(in, s, s->w9_image, LOADER_95))", "    if (s->w9_image && in)"),
    ("two drivers of one name not reported", "W16 two drivers of one name are reported",
     "            taken = 1;", "            taken = 0;"),
    ("a name compared with the last driver's alone", "W16 a name an earlier driver has is reported",
     "    for (h = in->hosted; h; h = h->next) {", "    for (h = in->hosted; h; h = NULL) {"),
    ("a copy in an AlsoInstall section missed on NT", "W16 a file only an AlsoInstall section copies is found",
     "        for (t = in->first; t && !source; t = t->next)", "        for (t = NULL; t && !source; t = t->next)"),
    ("another device's copy taken for the source", "W16 a section AlsoInstall does not reach names no source",
     "            if (t->also95_mark == in->also95_pass)", "            if (t->also95_mark == in->also95_pass || 1)"),
    ("a step for a driver nothing copies", "W16 a driver the device's section does not copy gets no step",
     "        one_driver(in, name, image, image);\n        return;", "        source = image;"),
    ("binary data taken for a loader", "W9b binary DevLoader data names no loader",
     "    if (loader && !*loader)\n", "    if (loader && !*loader && 0)\n"),
    ("a percent sign not reported", "W16 a name with a percent sign is reported",
     "    if (command && (strchr(command, '%') || strchr(origin, '%')))", "    if (command && strchr(origin, '%'))"),
    ("a percent sign in the source's folder not reported", "W16 a folder with a percent sign is reported",
     "    if (command && (strchr(command, '%') || strchr(origin, '%')))", "    if (command && strchr(command, '%'))"),
    ("an expandable NTMPDriver kept expandable", "W9b a shortened expandable NTMPDriver becomes a plain string",
     "            if (l->count == 5 && (type & 0xffff0001UL) == 0x00020000UL) {",
     "            if (0) {"),
    ("an image copied only through AlsoInstall registered", "W9b an image copied only through AlsoInstall gets no loader",
     "        if (!image || !copied_from(in, s, image, LOADER_95)) {",
     "        if (!image || (!copied_from(in, s, image, LOADER_95) && 0)) {"),
    ("an image copied to a folder WINWDM.386 does not search registered",
     "W9b an image copied outside the loader's folders gets no loader",
     "    if (!*sub)\n        return id == 11 ||", "    if (1)\n        return 1 ||"),
    ("another spelling of 12 taken for the drivers folder",
     "W9b another spelling of directory 12 is not taken for the drivers folder",
     'equal(value(in, field(d, 0)), "12")', "id == 12"),
    ("an NT section chosen for 95 not counted", "W9b an NT section chosen for 95 shares an AddReg section",
     "        if (nt_decorated(t->name) && !t->used)", "        if (nt_decorated(t->name))"),
    ("binary data taken for an image", "W9b binary NTMPDriver data names no image",
     "        written = valid && l->count >= 5 && string_flags(flags) ?", "        written = valid && l->count >= 5 ?"),
    ("a flags field over 32 bits cut to 32", "W9b a flags field over 32 bits names no image",
     "        if (n > (0xffffffffUL - digit) / base)\n            return 0;\n        n = n * base + digit;",
     "        n = (n * base + digit) & 0xffffffffUL;"),
    ("a flags field that is no number read", "W9b a flags field that is no number names no image",
     "        written = valid && l->count", "        written = (valid || 1) && l->count"),
    ("a binary NTMPDriver row cut", "W9b a binary NTMPDriver row keeps its data",
     "addreg_flags(in, l, &type) && string_flags(type)) {", "addreg_flags(in, l, &type)) {"),
    ("a copy whose source is missing taken", "W9b an image whose source the package lacks gets no loader",
     "                    (path = source_path(in, source)) != NULL && copy_found(in, path, where))\n                    return path;",
     "                    ((path = source_path(in, source)) != NULL || (path = source) != NULL) && copy_found(in, path, where))\n                    return path;"),
    ("a shortened section's qualified entry left", "W19 a shortened section keeps its AlsoInstall entries",
     'return equal(l->key, "Needs") || equal(l->key, "AlsoInstall") ||', 'return equal(l->key, "Needs") ||'),
    ("a path with a blank not quoted", "W16 a path with a blank is quoted",
     "    image = quoted_path(in, image);\n", ""),
    ("an INF name with a blank not quoted", "W16 every name with a blank is quoted",
     "\" /inf \", quoted_path(in, in->inf))", "\" /inf \", in->inf)"),
    ("a cabinet's member given to HOSTCTL alone", "W16 a cabinet's member is named for extraction",
     "    if (in->source_cabinet)", "    if (0)"),
    ("a second driver not reported", "W16 an INF with two drivers says to convert each device alone",
     "    int more = in->hosted != NULL, taken = 0;", "    int more = 0, taken = 0;"),
    ("one file under two service names not reported", "W16 one file under two service names is reported",
     "equal(h->name, basename_of(image)) && equal(h->service, service)", "equal(h->name, basename_of(image))"),
    ("one file under two driver names not reported", "W16 one file under two driver names is two drivers",
     "        else if (equal(h->name, basename_of(image)) && equal(h->service", "        else if (h->name || equal(h->service"),
    ("two compressed sources of one name taken for one driver", "W16 two compressed sources of one name are two drivers",
     "    hosted_step(in, service, source, given);", "    hosted_step(in, service, image, given);"),
    ("a service's compressed file given to HOSTCTL", "W16 a service's compressed file is expanded first",
     "            hosted_file_step(in, service, source, image);", "            hosted_step(in, service, source, image);"),
    ("a second driver nothing copies not reported", "W16 a second driver nothing copies is still a second driver",
     "        one_driver(in, name, image, image);\n", ""),
    ("a service's copy in an AlsoInstall section missed", "W16 a service's file only an AlsoInstall section copies is found",
     "        source = package_source(in, s, value(in, field(binary, 0)));", "        source = NULL;"),
    ("a CopyFiles line Windows 95 does not read counted",
     "W9b a copy on a CopyFiles line Windows 95 does not read gets no loader",
     "        if ((where == LOADER_95 || where == FILTER_9X) && apart && !copy_line_dropped(in, l))",
     "        if ((where == LOADER_95 || where == FILTER_9X) && apart && !copy_line_dropped(in, l) && 0)"),
    ("a dropped CopyFiles line counted as the one read", "W9b a copy after a CopyFiles line the converter drops gets the loader",
     "(where == LOADER_95 || where == FILTER_9X) && apart && !copy_line_dropped(in, l)", "(where == LOADER_95 || where == FILTER_9X) && apart && (!copy_line_dropped(in, l) || 1)"),
    ("a later line of a group with a dropped one read", "W9b the first line the converter keeps is the one Windows 95 reads",
     "        if (apart < 0)\n", "        if (apart < 0 || 1)\n"),
    ("the first copy of a name taken, whatever its folder", "W16 the copy into the drivers' folder is the driver",
     "    for (any = 0; !source", "    for (any = 1, where = NULL; !source"),
    ("the system's folder taken for the drivers'", "W16 a copy into another folder of the system is not the driver",
     "    return equal(nt_folder(in, *sub ?", "    return image_folder_95(in, d) || equal(nt_folder(in, *sub ?"),
    ("a folder's \".\" step kept for 95", "W9b a copy after a CopyFiles line the converter drops gets the loader",
     "plain_folder(in, value(in, field(d, 1)))", "value(in, field(d, 1))"),
    ("a leading \".\" step kept", "W9b a copy after a CopyFiles line the converter drops gets the loader",
     "    while (*folder == '\\\\' || (*folder == '.'", "    while (0 && (*folder == '.'"),
    ("a folder's \".\" step kept", "W16 the copy into the drivers' folder is the driver",
     "folder[1] == '.' && (!folder[2] || folder[2] == '\\\\')", "folder[1] == '.' && 0"),
    ("the drivers' folder known by one spelling", "W16 the copy into the drivers' folder is the driver",
     "        folder = join(&in->mem, \"%12%\", \"\", sub);", "        folder = folder;"),
    ("only blanks quoted", "W16 a sign of the command processor is quoted",
     '            !strchr("._-\\\\:~$", *p))', "            *p == ' ')"),
    ("a compressed file given to HOSTCTL", "W16 a compressed file is expanded first",
     "ends(source, \"_\") ? \"EXPAND \" : \"COPY \"", "\"COPY \""),
    ("the package folder left out of the HOSTCTL step", "W16 the HOSTCTL step names the file's folder in the package",
     "    return path;\n}\n\nstatic int group_names_file", "    return name;\n}\n\nstatic int group_names_file"),
    ("the source looked for under the copy's name", "W9b an image copied under another name from the package gets the loader",
     "                if (!*source)\n                    source = name;", "                source = name;"),
    ("the HOSTCTL step names the copy, not its folder", "W16 the HOSTCTL step names the file's folder in the package",
     "    hosted_step(in, service, source, given);", "    hosted_step(in, service, source, image);"),
    ("the package's own file replaced", "W16 a renamed driver does not replace the package's own file of that name",
     "        if (read_inside(in->run, &in->mem, image, &data, &size) == 1) {",
     "        if (read_inside(in->run, &in->mem, image, &data, &size) == 1 && 0) {"),
    ("the package's own HOSTED folder not looked into", "W16 nor one in the folder HOSTED",
     "                   read_inside(in->run, &in->mem, join(&in->mem, folder, \"/\", image), &data, &size) == 1) {", "                   0) {"),
    ("a file named HOSTED taken for no obstacle", "W16 nor one in the folder HOSTED",
     "            while (read_inside(in->run, &in->mem, folder, &data, &size) == 1 ||", "            while ("),
    ("a renamed file given to HOSTCTL", "W16 a file under another name is copied to the driver's name first",
     "    if (!equal(basename_of(source), image)) {", "    if (ends(source, \"_\")) {"),
    ("no HOSTCTL step for NTMPDriver alone", "W16 an INF with NTMPDriver alone gets the HOSTCTL step",
     "in->run->os > NT4 || s->serviced)", "in->run->os > NT4 || s->serviced || 1)"),
    ("a qualified AlsoInstall section brought on 95 alone", "98 SE brings the section a qualified AlsoInstall entry names",
     "        if (equal(l->key, \"AlsoInstall\") && strchr", "        if (in->run->os == W95 && equal(l->key, \"AlsoInstall\") && strchr"),
    ("a .Services image over the INF's own *WDMKIT", "W9b an INF's own *WDMKIT registration over a .Services image",
     "registration kept: \", s->name);\n        s->w9_image = NULL;", "registration kept: \", s->name);\n        (void)0;"),
    ("AlsoInstall followed one level only", "W9b a 41-section AlsoInstall chain with a cycle",
     "                also->also95_next = next;\n                next = also;", "                (void)0;"),
    ("a qualified local AlsoInstall section not written",
     "an AlsoInstall entry qualified with the INF's own name keeps its section",
     "        if (equal(l->key, \"AlsoInstall\") && strchr(name, '('))", "        if (0)"),
    ("no hosted audio route", "W9b 98 audio INF gets the Windows 95 loader",
     '    route = data && *data && (!loader ||', '    route = 0 && data && *data && (!loader ||'),
    ("loader added beside an INF's own *WDMKIT", "W9b an INF that names its loader keeps it alone",
     '    route = data && *data && (!loader ||', '    route = data && *data && (1 ||'),
    ("the service's image kept over NTMPDriver's", "W9b NTMPDriver's image over the service's",
     "    s->w9_image = image;", "    if (!s->w9_image)\n        s->w9_image = image;"),
    ("NTMPDriver list kept whole", "W9b one image in NTMPDriver",
     "        if (image && !equal(image, data)) {", "        if (image && !equal(image, data) && 0) {"),
    ("98 DevLoader kept", "W9b NTMPDriver's image over the service's",
     '    if (!*subkey && equal(name, "DevLoader")) {', '    if (!*subkey && equal(name, "DevLoader") && 0) {'),
    ("wdmaud.drv keys kept", "W9b 98 WinMM keys dropped",
     "    if (wdmaud_key(subkey)) {", "    if (wdmaud_key(subkey) && 0) {"),
    ("SubClasses kept", "W9b 98 WinMM keys dropped",
     "        if (!s->media95_native) {", "        if (!s->media95_native && 0) {"),
    ("another WinMM driver ignored", "W9b another WinMM driver keeps SubClasses",
     "                reg->media95_native |= native;", "                reg->media95_native |= native & 0;"),
    ("AssociatedFilters kept", "W9b 98 WinMM keys dropped",
     '    if (!*subkey && equal(name, "AssociatedFilters")) {',
     '    if (!*subkey && equal(name, "AssociatedFilters") && 0) {'),
    ("a shared AddReg section rewritten", "W9b shared AddReg section written as it stands",
     "    if (s->reg95_refs > s->media95_users) {",
     "    if (s->reg95_refs > s->media95_users && 0) {"),
    ("AlsoInstall of ks.inf and wdmaudio.inf kept", "W7 ks.inf and wdmaudio.inf AlsoInstall dropped on 95",
     '            if (r->os == W95 && s->media95 && equal(l->key, "AlsoInstall"))',
     '            if (r->os == W95 && s->media95 && equal(l->key, "AlsoInstall") && 0)'),
    ("other AlsoInstall entries dropped too", "W7 another AlsoInstall entry kept on the route",
     '        if (open && (equal(open, "(ks.inf)") || equal(open, "(wdmaudio.inf)")))',
     "        if (open)"),
    ("rewrites applied on 98 SE too", "98 SE keeps the 98 audio route",
     "    int native = 0, route;\n    if (in->run->os != W95)\n        return;",
     "    int native = 0, route;\n    if (InfConvTargets[in->run->os].nt)\n        return;"),
)
GENERATOR = (
    ("WDMHOST's tables left unread", "NT 4.0 PortCls names WDMHOST serves are not missing",
     "    for path, table, mod in HOST_CLASS_TABLES:",
     "    for path, table, mod in ():"),
    ("the KS table's AVStream rows left out", "NT 3.51 AVStream names WDMHOST serves are not missing",
     '        names += re.findall(r"\\bWK_AVS_EXPORT\\(\\s*\\w+\\s*,\\s*\\w+\\s*,\\s*(\\w+)\\s*,", rows_text)',
     "        names += []"),
)


def changed(source, old, new):
    old = old.replace("\n", "\r\n") if "\r\n" in source else old
    new = new.replace("\n", "\r\n") if "\r\n" in source else new
    assert source.count(old) == 1, old
    return source.replace(old, new)


def tree(root):
    """A copy of the converter's sources at their relative paths."""
    for rel in ("qa/infconv/infconv_core.c", "qa/infconv/infconv_core.h", "qa/infconv/drvnames.h",
                "qa/infconv_test.c", "qa/hostctl_inf.h", "qa/hostctl_noclobber.h", "include/rdckver.h", "rt/wkrt.h", "rt/rtsha256.h", "rt/rtsha256.c"):
        (root / rel).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(SRC / rel, root / rel)


def converter(root):
    cc = shlex.split(os.environ.get("CC", "cc"))
    binary = root / "infconv_test"
    build = subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-O2",
                                 str(root / "qa/infconv_test.c"), str(root / "qa/infconv/infconv_core.c"),
                                 str(root / "rt/rtsha256.c"), "-o", str(binary)],
                           text=True, capture_output=True)
    if build.returncode:
        raise AssertionError("does not compile: " + build.stderr)
    run = subprocess.run([str(binary)], text=True, capture_output=True, timeout=600)
    return run.returncode, run.stderr


def generated(root, generator):
    """drvnames.h as GENERATOR (the generator's text) writes it."""
    script = root / "src/installer/mkdrvnames.py"
    real = SRC.parent
    script.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(SRC / "installer/wkw120list.py", script.parent / "wkw120list.py")
    script.write_text(generator.replace('ROOT = Path(__file__).resolve().parents[2]',
                                        'ROOT = Path(%r)' % str(real)), encoding="ascii")
    subprocess.run([sys.executable, "-I", "-B", str(script), str(root / "qa/infconv/drvnames.h")],
                   check=True, capture_output=True)


def expect(label, check, code, errors):
    """The alteration fails, and in the check that guards what it undid."""
    if not code:
        raise AssertionError(label + ": infconv_test passed")
    if check + " (line " not in errors:
        raise AssertionError("%s: failed elsewhere, not in %r: %s" % (label, check, errors[-2000:]))


def audio95(root, audio):
    """winmm95_ks_test over an altered vxd_audio.c: (exit code, stderr)."""
    cc = shlex.split(os.environ.get("CC", "cc"))
    (root / "kernel").mkdir(exist_ok=True)
    (root / "qa").mkdir(exist_ok=True)
    (root / "kernel/vxd_audio.c").write_text(audio, encoding="ascii")
    shutil.copyfile(SRC / "qa/winmm95_ks_test.c", root / "qa/winmm95_ks_test.c")
    binary = root / "winmm95_ks_test"
    build = subprocess.run(cc + ["-I" + str(SRC / "include"), "-I" + str(SRC / "qa/vmm_pnplife_host"),
                                 "-I" + str(SRC / "kernel"), "-I" + str(SRC / "qa"), "-fshort-wchar", "-std=c99",
                                 "-Wall", "-Wextra", "-Werror", "-O2", str(root / "qa/winmm95_ks_test.c"),
                                 "-o", str(binary)], text=True, capture_output=True)
    if build.returncode:
        raise AssertionError("winmm95_ks_test does not compile: " + build.stderr)
    run = subprocess.run([str(binary)], text=True, capture_output=True, timeout=120)
    return run.returncode, run.stderr


OBJECT = (
    ("RtlAssert stamps the ring at interrupt time", "assertion failed at line 43",
     "    if (WkIrql > DISPATCH_LEVEL) WkPlatDebugPort(text);\n    else WkPlatDebugPair(NULL, text);",
     "    WkPlatDebugPair(NULL, text);"),
    ("RtlAssert leaves the ring at DPC level", "assertion failed at line 44",
     "    if (WkIrql > DISPATCH_LEVEL) WkPlatDebugPort(text);", "    if (WkIrql >= DISPATCH_LEVEL) WkPlatDebugPort(text);"),
)
PRIVACY = ("qa/wklog_privacy_test.c", "qa/vmm_sched_model.c", "kernel/wklog.c", "kernel/vxd_pnp.c",
           "kernel/vxd_cm95.c", "kernel/vxd_seh.c", "kernel/wdmnotify.c", "kernel/vxd_pnpid.c",
           "kernel/vxd_hio.c", "kernel/vxd_sched.c", "host/hmathc.c")


def privacy(root, objects):
    """wklog_privacy_test (the port-mirroring form) over an altered vxd_obj.c."""
    cc = shlex.split(os.environ.get("CC", "cc"))
    (root / "vxd_obj.c").write_text(objects, encoding="ascii")
    binary = root / "wklog_privacy_test"
    build = subprocess.run(cc + ["-DWK_HOST_TEST", "-I" + str(SRC / "kernel"), "-I" + str(SRC / "include"),
                                 "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-DWK_VMM_LOG_HOST_TEST", "-DWK_VMM_HANG_HOST_TEST",
                                 "-DWK_QA_LOG_PORT", "-I" + str(SRC / "qa/vmm_pnplife_host")] +
                           [str(SRC / f) for f in PRIVACY] + [str(root / "vxd_obj.c"), "-o", str(binary)],
                           text=True, capture_output=True, cwd=str(SRC))
    if build.returncode:
        raise AssertionError("wklog_privacy_test does not compile: " + build.stderr)
    run = subprocess.run([str(binary)], text=True, capture_output=True, timeout=300, cwd=str(SRC))
    return run.returncode, run.stdout + run.stderr


def selftest():
    import vmm_95ke_test
    loader = (SRC / "kernel/vxd_loader.c").read_text(encoding="ascii")
    core = (SRC / "qa/infconv/infconv_core.c").read_text(encoding="ascii")
    generator = (SRC / "installer/mkdrvnames.py").read_text(encoding="ascii")
    caught = 0
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        vmm_95ke_test.selftest()
        for label, old, new in LOADER:
            altered = root / "vxd_loader.c"
            altered.write_text(changed(loader, old, new), encoding="ascii")
            try:
                vmm_95ke_test.selftest(altered)
            except subprocess.CalledProcessError as error:
                stderr = error.stderr.decode("ascii", "replace") if isinstance(error.stderr, bytes) else str(error.stderr)
                if 'lookup(version, "RtlAssert") == (PVOID)fpStub' not in stderr:
                    raise AssertionError(label + ": the fixture failed elsewhere: " + stderr[-2000:])
                caught += 1
                continue
            raise AssertionError(label + ": the 95 loader fixture passed")
        objects = (SRC / "kernel/vxd_obj.c").read_text(encoding="ascii")
        altered = root / "vxd_obj_table.c"
        altered.write_text(changed(objects, '    { "RtlAssert", (PVOID)rtlAssert },\n', ""), encoding="ascii")
        try:
            vmm_95ke_test.selftest(object_path=altered)
        except AssertionError as error:
            if "WkObjectExports does not serve RtlAssert" not in str(error):
                raise
            caught += 1
        else:
            raise AssertionError("RtlAssert left out of the object table: the 95 loader fixture passed")
        audio = (SRC / "kernel/vxd_audio.c").read_text(encoding="ascii")
        work = root / "audio95"
        work.mkdir()
        code, errors = audio95(work, audio)
        if code:
            raise AssertionError("control: winmm95_ks_test failed on the unaltered sources: " + errors)
        for label, check, old, new in AUDIO95:
            code, errors = audio95(work, changed(audio, old, new))
            if not code or check not in errors:
                raise AssertionError("%s: exit %d, not failed in %r: %s" % (label, code, check, errors[-2000:]))
            caught += 1
        objects = (SRC / "kernel/vxd_obj.c").read_text(encoding="ascii")
        work = root / "privacy"
        work.mkdir()
        code, output = privacy(work, objects)
        if code:
            raise AssertionError("control: wklog_privacy_test failed on the unaltered sources: " + output[-2000:])
        for label, check, old, new in OBJECT:
            code, output = privacy(work, changed(objects, old, new))
            if not code or check not in output:
                raise AssertionError("%s: exit %d, not failed in %r: %s" % (label, code, check, output[-2000:]))
            caught += 1
        for label, check, old, new in CORE:
            changed(core, old, new)     # Every one still names its line.
        tree(root)
        code, errors = converter(root)
        if code:
            raise AssertionError("control: infconv_test failed on the unaltered sources: " + errors)
        generated(root, generator)
        if (root / "qa/infconv/drvnames.h").read_bytes() != (SRC / "qa/infconv/drvnames.h").read_bytes():
            raise AssertionError("control: the generator does not write the committed drvnames.h")
        for label, check, old, new in CORE:
            (root / "qa/infconv/infconv_core.c").write_text(changed(core, old, new), encoding="ascii")
            expect(label, check, *converter(root))
            caught += 1
        (root / "qa/infconv/infconv_core.c").write_text(core, encoding="ascii")
        for label, check, old, new in GENERATOR:
            generated(root, changed(generator, old, new))
            expect(label, check, *converter(root))
            caught += 1
    print("wdmhda_alter: controls passed, %d alterations rejected" % caught)


if __name__ == "__main__":
    if sys.argv[1:] != ["selftest"]:
        raise SystemExit(__doc__)
    selftest()
