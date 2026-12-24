"""Builds qa/vendor_commit_test.c over gui/vendor.c and runs it; with the
argument selftest also copies with a commit or the flush before the hive taken
away, or the last commit before the handles close, each of which must fail.

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import shutil
import subprocess
import sys
import tempfile

SRC = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
COPIED = ('gui/vendor.c', 'gui/kit.h', 'include/wkhiveflush.h', 'include/protocol.h', 'include/wdm_target.h', 'include/wkdrvset.h',
          'qa/vendor_commit_test.c', 'qa/vendor_fake/windows.h', 'qa/vendor_fake/winsvc.h',
          'qa/vendor_fake/commdlg.h', 'qa/vendor_fake/winioctl.h')
# (file, text, what it becomes)
PLANTED = (
    ('gui/vendor.c', '        error = WkCommitSystemHive();       /* before its driver starts', '        /* before its driver starts'),
    ('gui/vendor.c', '    attrs = WkCommitSystemHive();\n', '    attrs = 0;\n'),
    ('gui/vendor.c', '    if (service) CloseServiceHandle(service);\n',
     '    WkCommitSystemHive();\n    if (service) CloseServiceHandle(service);\n'),
    ('include/wkhiveflush.h', '    WkFlushHiveVolume();\n    for (i = 0; i < 2; ++i) {', '    for (i = 0; i < 2; ++i) {'),
    ('gui/vendor.c', '        if (error) {\n            DeleteService(service);\n', '        if (0) {\n            DeleteService(service);\n'),
)


def attempt(planted):
    """Returns the test's exit code, or raises when it does not build."""
    with tempfile.TemporaryDirectory() as tree:
        for path in COPIED:
            target = os.path.join(tree, path)
            os.makedirs(os.path.dirname(target), exist_ok=True)
            shutil.copyfile(os.path.join(SRC, path), target)
        if planted:
            path, old, new = planted
            with open(os.path.join(tree, path), encoding='ascii', newline='') as f:
                text = f.read().replace('\r\n', '\n')
            if text.count(old) != 1:
                raise SystemExit('vendor_commit_test: not found once in %s: %r' % (path, old))
            with open(os.path.join(tree, path), 'w', encoding='ascii', newline='') as f:
                f.write(text.replace(old, new))
        program = os.path.join(tree, 'vendor_commit_test')
        subprocess.run(os.environ.get('CC', 'cc').split() +
                       ['-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unknown-pragmas', '-O1', '-D_WIN32',
                        '-I', os.path.join(tree, 'qa/vendor_fake'), '-I', os.path.join(tree, 'include'),
                        '-I', os.path.join(tree, 'gui'), os.path.join(tree, 'qa/vendor_commit_test.c'),
                        '-o', program], check=True)
        done = subprocess.run([program], stdout=subprocess.PIPE, universal_newlines=True)
        if not planted:
            sys.stdout.write(done.stdout)
        return done.returncode


def main():
    if attempt(None):
        print('vendor_commit_test: FAILED')
        return 1
    if sys.argv[1:] == ['selftest']:
        for planted in PLANTED:
            if attempt(planted) == 0:
                print('vendor_commit_test: FAILED, passes without %r in %s' % (planted[1], planted[0]))
                return 1
        print('vendor_commit_test: %d altered copies refused' % len(PLANTED))
    return 0


if __name__ == '__main__':
    sys.exit(main())
