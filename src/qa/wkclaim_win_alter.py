#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

"""selftest: planted faults in WKWDFX's own KMDF on NT 3.1 to 4.0 (record
0101, amendment for NT 3.1 to 3.51: "The route WKWDFX writes", "Publication
guard", "Flushes", "Retirement", "Names on the kit's volume"). Each altered copy of qa/wkwdfx/wkclaim_win.c is built
into qa/wkclaim_win_test.c with Open Watcom, as check_wkwdfx_win_compile.py
builds the test, and its NT 3.x part must fail. An altered copy that does
not build fails this check. Skipped where Open Watcom or Windows is absent,
as that check is."""

import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SRC / "qa"))
from check_wkwdfx_win_compile import find  # noqa: E402

ALTERATIONS = (
    # A registration in the SYSTEM hive without the volume's flush after it.
    ("hive-volume-unflushed", "        own_hive_volume();\n    return rc;", "        ;\n    return rc;"),
    ("hive-put-unflushed", "        rc = own_commit_system(key);\n        result =", "        rc = RegFlushKey(key);\n        result ="),
    # A ledger that names no folder, or a newer one, taken for another kit's.
    ("status-unusable-root", " || strlen(r.root) < 3 || r.root[1] != ':') {", ") {"),
    ("status-newer-as-foreign",
     "is\n         * nobody's: Setup lets its own record go only for another kit's. */\n        rc = WKWDFX_STATUS_DAMAGED;",
     "is\n         * nobody's: Setup lets its own record go only for another kit's. */\n        rc = WKWDFX_OWNERSHIP;"),
    # The route made visible before ActiveBuild (the earlier order).
    ("route-before-activebuild",
     "    ordered = OWN_LEGACY() && !r.owner;\n",
     "    ordered = 0;\n"),
    # The guard's refusal reported as exit code 6.
    ("guard-reported-as-6",
     '        printf("%s; nothing was changed. Restart Windows, then retry.\\n", why);\n'
     "        return WKWDFX_GUARD;\n",
     '        printf("%s; nothing was changed. Restart Windows, then retry.\\n", why);\n'
     "        return WKWDFX_LOCKED;\n"),
    # A retry that goes on where status reports damage.
    ("retry-ignores-phase",
     "    if (!OWN_LEGACY() || !s->build[0].id[0])\n        return WKWDFX_OK;\n    fits = own_phase",
     "    if (1 || !OWN_LEGACY() || !s->build[0].id[0])\n        return WKWDFX_OK;\n    fits = own_phase"),
    # Status and the retries taking a registration beside an image not at
    # its final name (registration follows the volume flush).
    ("registration-beside-moved-image",
     "        return f.whole == f.total &&\n",
     "        return 1 &&\n"),
    # A lost move taken for damage before the registration.
    ("lost-move-damaged",
     "            ++f->gone;\n            ++f->lost;\n",
     "            ++f->bad;\n"),
    # A staged name's contents left unchecked.
    ("staged-name-unchecked",
     "                (!(leaving && rc == ERROR_SUCCESS) && !own_image_survivors(b, i, target, names)))\n",
     "                (0 && !own_image_survivors(b, i, target, names)))\n"),
    # The route-yielded row reported as a pending install.
    ("yielded-pending",
     "    case OWN_PHASE_INSTALLED:\n    case OWN_PHASE_YIELDED: return WKWDFX_OK;\n",
     "    case OWN_PHASE_INSTALLED: return WKWDFX_OK;\n"),
    # Claims dropped before the deletions' volume flush.
    ("claims-before-flush",
     "        if (!flush_root && RegDeleteValueA(key, names[i]) != ERROR_SUCCESS)\n",
     "        if (RegDeleteValueA(key, names[i]) != ERROR_SUCCESS)\n"),
    # The build record dropped before the deletions' volume flush.
    ("record-before-flush",
     "    if (OWN_LEGACY() && !own_flush_volume(r.root))\n        goto done;\n",
     ""),
    # The undo of a staged build making a route-wide change without the guard.
    ("unselected-route-change",
     "        if (own_compare(&v) != ERROR_ALREADY_EXISTS && own_compare(&v) != ERROR_FILE_NOT_FOUND)\n            return 1;\n",
     ""),
    # The fresh install's volume flush skipped.
    ("install-volume-unflushed",
     "        if (!own_volume_flush(r.root))\n            goto rollback;\n",
     ""),
    # The upgrade's volume flush skipped.
    ("upgrade-volume-unflushed",
     "        if (!own_volume_flush(r->root))\n            return WKWDFX_WRITE;\n",
     ""),
    # The upgrade's images registered before their volume flush.
    ("upgrade-registration-unflushed",
     "        if (!own_flush_volume(r->root))\n            rc = WKWDFX_WRITE;\n",
     "        if (!r->root[0])\n            rc = WKWDFX_WRITE;\n"),
    # The guard applied to a build no capture could select.
    ("guard-for-unselectable-build",
     "    needed = own_removal_guarded();\n",
     "    needed = own_removal_guarded() || 1;\n"),
    # A stale marker kept by a later run.
    ("stale-marker-kept",
     "    return own_guard_end(own_drop_stale_marker());\n",
     "    return own_guard_end(1);\n"),
    # The earlier order of the guard: no lock while a snapshot exists.
    ("no-lock-with-snapshot",
     "    if (own_guard_owner || !needed || !OWN_LEGACY())\n        return WKWDFX_OK;\n    host = own_guard_take();\n",
     "    if (own_guard_owner || !needed || !OWN_LEGACY() || !own_key_absent(OWN_CONTROL \"\\\\Boot\\\\Ready\"))\n"
     "        return WKWDFX_OK;\n    host = own_guard_take();\n"),
    # A running host without a complete snapshot let through.
    ("running-without-snapshot",
     "        if (host == OWN_HOST_RUNNING && (snapshot < 0 || !complete) &&\n",
     "        if (host == OWN_HOST_RUNNING && snapshot < 0 &&\n"),
    # maintain keeping the earlier build answers 0.
    ("maintain-deferred-as-ok",
     "        rc = WKWDFX_DEFERRED;\n",
     "        rc = WKWDFX_OK;\n"),
    # An ActiveBuild whose flush failed taken as done.
    ("activebuild-unflushed-done",
     "        ok = own_put(&values[n - 1]);\n",
     "        ok = own_put(&values[n - 1]) ? 1 : 0;\n"),
    # Any restart answer reported as exit code 6.
    ("locked-not-captured",
     "    return rc == WKWDFX_LOCKED && OWN_LEGACY() && !own_captured_kept ? WKWDFX_WRITE : rc;\n",
     "    return rc;\n"),
    # A Route write that does not wait for its marker's flush.
    ("marker-unflushed",
     "        if (own_put(&owner) != 1)\n            return WKWDFX_WRITE;\n",
     "        (void)own_put(&owner);\n"),
    # A retry that writes back a revoked marker.
    ("revoked-marker-written-back",
     "    return marker == ERROR_FILE_NOT_FOUND && pending == ERROR_FILE_NOT_FOUND ?\n"
     "           OWN_ROUTE_MARKER_FIRST : OWN_ROUTE_DONE;\n",
     "    return marker == ERROR_FILE_NOT_FOUND ? OWN_ROUTE_MARKER_FIRST : OWN_ROUTE_DONE;\n"),
    # The guard's bootstrap: a running host taken for one that started
    # before the route key without its marker, and with the key there.
    ("bootstrap-without-marker",
     "    return rc == ERROR_SUCCESS && !strcmp(state, OWN_HOST_UNCONFIGURED);\n",
     "    return 1 || (rc == ERROR_SUCCESS && !strcmp(state, OWN_HOST_UNCONFIGURED));\n"),
    ("bootstrap-with-route-key",
     "    if (snapshot || !own_key_absent(OWN_CONTROL))\n        return 0;\n",
     "    if (snapshot)\n        return 0;\n"),
    ("bootstrap-refused",
     "    if (snapshot || !own_key_absent(OWN_CONTROL))\n        return 0;\n",
     "    if (1 || snapshot || !own_key_absent(OWN_CONTROL))\n        return 0;\n"),
    # The fresh install's and maintain's route reads outside the guard.
    ("install-route-unguarded",
     "    rc = own_guard_begin(1);\n    if (rc != WKWDFX_OK)\n        return rc;\n    if (own_host_refused())\n",
     "    rc = own_guard_begin(0);\n    if (rc != WKWDFX_OK)\n        return rc;\n    if (own_host_refused())\n"),
    ("maintain-route-unguarded",
     "    rc = own_guard_begin(needed);\n    if (rc != WKWDFX_OK)\n        return rc;\n    return own_result(own_guard_end(own_maintain(",
     "    rc = own_guard_begin(0);\n    if (rc != WKWDFX_OK)\n        return rc;\n    return own_result(own_guard_end(own_maintain("),
    # A retirement without its record, and one whose record goes before the
    # volume flush after its deletions.
    ("retirement-by-missing-key",
     "           (i || (s->retiring & 1) ||\n"
     "            (!(b->record.new_keys & OWN_RETIRED) && !own_first_gone(s)));\n",
     "           (i || !own_key_absent(b->key) || (0 && own_first_gone(s)));\n"),
    # A first build an earlier release retired: pending for ever, and never
    # retired while the running boot captured Microsoft's route.
    ("earlier-retirement-pending",
     "(!(b->record.new_keys & OWN_RETIRED) && !own_first_gone(s))",
     "(!(b->record.new_keys & OWN_RETIRED) || (0 && !own_first_gone(s)))"),
    ("complete-snapshot-not-quiet",
     "    own_guard_quiet = !snapshot && (host != OWN_HOST_RUNNING || complete || unconfigured);\n",
     "    own_guard_quiet = !snapshot && (host != OWN_HOST_RUNNING || unconfigured);\n"),
    # A malformed PendingRoute behind a running host's missing snapshot
    # answered with a restart, and a recorded decision of no route taken for
    # damage once the pending route is malformed.
    ("malformed-behind-guard",
     "            malformed = own_guard_malformed();\n",
     "            malformed = 0 && own_guard_malformed();\n"),
    ("decided-none-not-yielded",
     "        !(first->new_keys & OWN_NAMED) ||\n        own_text_state(\"Route\"",
     "        !(first->new_keys & OWN_NAMED) || ((first->new_keys & OWN_DECIDED) && !first->set_route) ||\n"
     "        own_text_state(\"Route\""),
    # WDMHOST's refusal of the processors not honoured.
    ("processors-ignored",
     "    if (own_host_refused())\n", "    if (0 && own_host_refused())\n"),
    # The removal's reads in the order a promotion can pass between.
    ("removal-route-before-pending",
     "        if (own_text_state(\"PendingRoute\", id, sizeof(id)) != ERROR_FILE_NOT_FOUND)\n            return 1;\n"
     "        if (own_route_reads)\n            own_route_reads();\n",
     "        if (own_route_reads)\n            own_route_reads();\n"
     "        if (own_text_state(\"PendingRoute\", id, sizeof(id)) != ERROR_FILE_NOT_FOUND)\n            return 1;\n"),
    # A long name's refusal on a volume of 8.3 names taken for a failure, and
    # on any volume for an absence.
    ("short-volume-refused",
     "    return limit && limit <= 12;\n", "    return limit && 0;\n"),
    ("long-volume-absent",
     "    return limit && limit <= 12;\n", "    return 1 || limit;\n"),
    ("retirement-cleared-unflushed",
     "    if ((OWN_LEGACY() && !own_flush_volume(b->record.root)) || !own_flush(OWN_SESSION))\n",
     "    if (!own_flush(OWN_SESSION))\n"),
    # A partial registration taken for damage, and a retry that does not
    # complete it first.
    ("registering-damaged",
     "    if (p.present)\n        return f.whole == f.total &&\n",
     "    if (p.present)\n        return p.present == p.total && f.whole == f.total &&\n"),
    ("registering-not-resumed",
     "            rc = own_resume_install(&r, on_step);\n",
     "            rc = r.owner == 9 ? own_resume_install(&r, on_step) : OWN_NOT_RESUMED;\n"),
    # A malformed PendingRoute taken for one the publisher promotes, and a
    # yielded install whose decision is still unset taken for unfinished.
    ("malformed-route-yielded",
     "    return s->pending > 0 ? 1 : 2;\n",
     "    return 1;\n"),
    ("yielded-undecided",
     "    if (yielded == 1 && progress != OWN_ROUTE_DONE && progress != OWN_ROUTE_DECIDE)\n",
     "    if (yielded == 1 && progress != OWN_ROUTE_DONE)\n"),
    # The long staged names written again, and an earlier release's not read.
    ("long-staged-file",
     "        !WkclaimStagedPath(staged, target, WKCLAIM_STAGED_FILE)) {\n",
     "        !WkclaimStagedPath(staged, target, WKCLAIM_EARLIER_FILE)) {\n"),
    ("earlier-names-unread",
     "#define OWN_IMAGE_NAMES 6\n",
     "#define OWN_IMAGE_NAMES 2\n"),
    ("earlier-stage-taken-over",
     "    if (WkclaimStagedPath(earlier, target, WKCLAIM_EARLIER_FILE) &&\n",
     "    if (!target[0] && WkclaimStagedPath(earlier, target, WKCLAIM_EARLIER_FILE) &&\n"),
    # An x86 sequence whose folder has no 8.3 name.
    ("sequence-unlimited",
     "    if (machine == 0x14c && r.manifest.sequence > WKWDFX_OWN_X86_SEQUENCE_MAX) {\n",
     "    if (machine == 9 && r.manifest.sequence > WKWDFX_OWN_X86_SEQUENCE_MAX) {\n"),
    # A publication cut on FAT between its rename and its claim's last
    # writing left ambiguous for ever.
    ("fat-publication-cut",
     "    if (!own_settle_claims(s, slot))\n",
     "    if (0 && !own_settle_claims(s, slot))\n"),
    # Another's file at a final name taken for damage while the images are
    # placed, once the claims went.
    ("final-occupant-damaged",
     "            int final = leaving ? 0 :", "            int final = leaving == 9 ? 0 :"),
    # Another's file at the final name judged once the staged image is
    # deleted.
    ("final-not-withdrawn",
     "                    if (!put_claim(key, names[i], &record)) {\n",
     "                    if (record.state == 9) {\n"),
    # What is put at a staged name after an undo emptied it taken for the
    # build's; a rename a reset lost left behind; another's folder at the
    # build folder's name failing the undo for ever.
    ("sweep-forgotten",
     "        b->record.new_keys |= OWN_SWEPT;\n        if (b->record.version >= 2) {\n",
     "        b->record.new_keys |= OWN_SWEPT & 0;\n        if (b->record.version >= 2) {\n"),
    ("lost-rename-left",
     "        for (k = claimed && !moved ? 3 : 1;", "        for (k = claimed && moved < 2 ? 3 : 1;"),
    ("others-build-folder-opened",
     "boot, is == OWN_FOLDER_OURS ? NULL : directory, OWN", "boot, is < 9 ? NULL : directory, OWN"),
    ("folder-streams-ignored",
     "        if (plain && !streams)\n", "        if (plain && streams < 9)\n"),
    ("folder-streams-unasked",
     "    return status < 0 ? -1 : is_file ? data[0] != 0 : io.information != 0;\n", "    return status < 0 ? -1 : is_file ? data[0] != 0 : 0;\n"),
    ("detached-occupant-damaged",
     "    int leaving = placing || s->boot_phase || (", "    int leaving = placing || ("),
    ("earlier-fat-folder-forgotten",
     "earlier && WkwdfxPlainDirectory(attrs) &&\n            index_moves(path)) {\n",
     "earlier && WkwdfxPlainDirectory(attrs) &&\n            index_moves(path) == 9) {\n"),
    ("held-earlier-image-damaged",
     "            ++f->held;\n", "            f->held += 0;\n"),
    ("held-by-an-invalid-claim",
     "        } else if (!leaving && own_claim(&b->record, slot, i, target, &claim) && own_final_is",
     "        } else if (!leaving && own_final_is"),
    # An upgrade cut before its commit point waited for though its media are
    # gone; a completed earlier build's staged names swept; a staged claim's
    # place judged before its undo; a lost rename overlooked beside another's
    # file at the final name.
    ("abandoned-upgrade-waits",
     "        if (!b->id[0] || r->owner || s->boot == i + 1 ||\n",
     "        if (!b->id[0] || r->owner != 9 || s->boot == i + 1 ||\n"),
    ("abandoned-beside-own-media",
     "        rc = own_undo_abandoned(&s, r, on_step);\n        if (rc != WKWDFX_OK)\n            return rc;\n        if (!r->owner",
     "        if (!r->owner"),
    ("sweep-by-place-alone",
     "(moved && k < 3 && !WkwdfxEqual(path, claim.staged))", "(moved && k < 3 && !WkwdfxEqual(path, path))"),
    ("sweep-volume-unread",
     "                    read = !moves; /* a volume that cannot be read tells nothing */\n                    whole = 0;\n",
     "                    whole = moves < 0;\n"),
    ("sweep-image-unread",
     "        if (final < 0) {\n", "        moved = !final || final < 0;\n        if (final == -9) {\n"),
    ("captured-image-missing",
     "            (!OWN_LEGACY() &&\n             !own_verified(", "            (\n             !own_verified("),
    ("retirement-reselected",
     "        if (((s.retiring | s.retired) & (1u << slot)) || !own", "        if (!own"),
    ("others-folder-judged",
     "        } else if (others) {\n", "        } else if (others == 9) {\n"),
    ("earlier-placing-occupant",
     "? !!(b->record.new_keys & OWN_FILLING) : own_key_absent(b->key);", "? !!(b->record.new_keys & OWN_FILLING) : 0;"),
    ("placing-occupant-damaged",
     "    int leaving = placing || s->boot_phase || (", "    int leaving = (placing & 2) || s->boot_phase || ("),
    ("completed-earlier-swept",
     "        registered.present == registered.total) {\n",
     "        registered.present == registered.total + 9) {\n"),
    ("staged-occupant-damaged",
     "                (!(leaving && rc == ERROR_SUCCESS) && !own", "                (!(leaving && rc == 9) && !own"),
    ("lost-rename-final-occupied",
     "        moved = !final;\n", "        moved = !final && own_file_absent(target);\n"),
    # A later link at a staged name removed with a completed build's image; a
    # file put at an image's name during a removal taken for damage; a
    # retirement's end forgotten when its record of retirement went.
    ("staged-name-after-placing",
     "            if (record.state != WKCLAIM_PUBLISHED || !(keep & KEEP_STAGED_NAMES))\n",
     "            if (record.state != 9)\n"),
    ("removal-occupant-damaged",
     "        } else if (!leaving && (!own_file_absent(target) ||", "        } else if ((!own_file_absent(target) ||"),
    ("retirement-end-forgotten",
     "            s->retired |= 1u << i;\n", "            s->retired |= 0u << i;\n"),
    # A malformed pending route beside a marker whose route was not written.
    ("malformed-beside-marker",
     "        (s->pending > 0 &&\n", "        (s->pending != 9 &&\n"),
    # Another's file at the final name claimed beside the staged image; a
    # build folder's name searched for images before the folder is made; a
    # refused route found out after the undo.
    ("final-claimed-beside-staged",
     "            own_file_absent(claim.staged) && index_moves(target) > 0 &&\n",
     "            index_moves(target) > 0 &&\n"),
    ("images-before-folder",
     "        } else if (!b->record.made_build && (b->record.new_keys & OWN_SHORT)) {\n",
     "        } else if (!b->record.made_build && b->record.new_keys == OWN_SHORT) {\n"),
    ("route-refused-after-undo",
     "            if (previous.new_keys & OWN_ORDERED) {\n",
     "            if (previous.version == 99) {\n"),
    # A folder made without its intent in the journal; the intent not
    # honoured by the undo; another's folder with something in it taken for
    # a failed undo, for ever.
    ("folder-intent-unwritten",
     "    record->new_keys |= making;\n",
     "    record->new_keys |= 0 & making;\n"),
    ("folder-intent-unread",
     "        return !(r->new_keys & making) || own_drop_unclaimed_at(target, 1);\n",
     "        return 1 || !(r->new_keys & making) || own_drop_unclaimed_at(target, 1);\n"),
    ("others-folder-in-the-way",
     "        return !(r->new_keys & making) || own_drop_unclaimed_at(target, 1);\n",
     "        return !(r->new_keys & making) || own_drop_unclaimed_at(target, 0);\n"),
    # A staged file left by an interrupted staging kept by the undo.
    ("unclaimed-staged-file-kept",
     "    if (!own_drop_unclaimed_files(b, slot, s->kmdf) ||\n",
     "    if ((0 && !own_drop_unclaimed_files(b, slot, s->kmdf)) ||\n"),
)


def run(args, cwd, env):
    done = subprocess.run(args, cwd=cwd, env=env, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, universal_newlines=True,
                          creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    return done.returncode, done.stdout


def build(compiler, env, tree, out):
    """Build the test from tree into out; the output on a failure."""
    linker = os.path.join(os.path.dirname(compiler), "wlink.exe")
    for source, extra in ((tree / "qa" / "wkclaim_win_test.c", []),
                          (tree / "qa" / "wkwdfx" / "wkclaim.c", ["-zl", "-s", "-os"]),
                          (tree / "qa" / "wkwdfx" / "wkwdfx_core.c", ["-zl", "-s", "-os"]),
                          (SRC / "rt" / "rtsha256.c", []),
                          (SRC / "kernel" / "wkcarrier.c", [])):
        code, text = run([compiler, "-zq", "-bt=nt", "-3r", "-wx", "-we"] + extra +
                         ["-i=" + str(SRC / "rt"), "-fo=" + str(out / (source.stem + ".obj")),
                          str(source)], out, env)
        if code:
            return text
    (out / "t.lnk").write_text("option quiet\nsystem nt\nname wkclaim_win_test.exe\n"
                               "file wkclaim_win_test.obj,wkclaim.obj,wkwdfx_core.obj,"
                               "rtsha256.obj,wkcarrier.obj\nlibrary advapi32\n", encoding="ascii")
    code, text = run([linker, "@t.lnk"], out, env)
    return text if code else None


def main(argv):
    if argv[1:2] != ["selftest"]:
        print("usage: wkclaim_win_alter.py selftest [CASE...]", file=sys.stderr)
        return 2
    chosen = [a for a in ALTERATIONS if len(argv) == 2 or a[0] in argv[2:]]
    compiler, watcom = find()
    if not compiler or os.name != "nt":
        print("wkclaim_win_alter: Open Watcom or Windows not found, skipped")
        return 0
    env = dict(os.environ, WATCOM=watcom,
               INCLUDE=os.pathsep.join([os.path.join(watcom, "h", "nt"), os.path.join(watcom, "h")]),
               PATH=os.pathsep.join((os.path.dirname(compiler), os.environ["PATH"])))
    source = (SRC / "qa" / "wkwdfx" / "wkclaim_win.c").read_text(encoding="ascii")
    with tempfile.TemporaryDirectory() as folder:
        tree = Path(folder) / "src"
        shutil.copytree(SRC / "qa" / "wkwdfx", tree / "qa" / "wkwdfx")
        shutil.copy(SRC / "qa" / "wkclaim_win_test.c", tree / "qa")
        shutil.copytree(SRC / "include", tree / "include")
        (tree / "kernel").mkdir()
        shutil.copy(SRC / "kernel" / "wkcarrier.h", tree / "kernel")
        caught = 0
        survived = []
        for case, original, altered in chosen:
            text = source.replace("\r\n", "\n")
            if text.count(original) != 1:
                print("wkclaim_win_alter: expected one alteration site for " + case)
                return 1
            (tree / "qa" / "wkwdfx" / "wkclaim_win.c").write_text(
                text.replace(original, altered, 1).replace("\n", "\r\n"), encoding="ascii", newline="")
            out = Path(folder) / case
            out.mkdir()
            failure = build(compiler, env, tree, out)
            if failure is not None:
                print(failure)
                print("wkclaim_win_alter: the altered copy " + case + " does not build")
                survived.append(case)
                continue
            scratch = out / "scratch"
            scratch.mkdir()
            code, text = run([str(out / "wkclaim_win_test.exe"), str(scratch), "nt3"], out, env)
            if code == 0:
                print("wkclaim_win_alter: the altered copy " + case + " survived")
                survived.append(case)
                continue
            caught += 1
        print("wkclaim_win_alter: %d altered copies caught" % caught)
        if survived:
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
