"""Every registry commit of a program that runs on NT 3.1 to 4.0 is followed by
the flush of Windows' volume (include/wkhiveflush.h): a plain RegFlushKey
anywhere else in the sources is refused.

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import re
import sys

SRC = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CALL = re.compile(r'\bRegFlushKey\s*\(|::RegFlushKey\b|"RegFlushKey"')
# Folders that hold no program run on NT 3.1 to 4.0: build output, the
# Windows 9x VxDs' kernel code and the framework drivers.
SKIPPED = {'build', 'kernel', 'kmdf', '__pycache__', 'install_host', 'vendor_fake'}
# The files that may name it, and how often.
ALLOWED = {
    'include/wkhiveflush.h': 2,             # the one commit, and both hives'
    'qa/wkwdfx/wkclaim_win.c': 1,           # own_commit_system: the same, with the tests' hook
    'gui/install.c': 3,                     # settleSystemHive, and two writes it follows
    'gui/kmdfnt3w.c': 1,                    # looked up by name, WkFlushHiveVolume after it
    'installer/desktop.nsi': 1,             # the FlushSetupKey macro, which flushes the volume
    'installer/setup_kmdf98.nsh': 1,        # Windows 98 and Me
    'installer/setup_wks600.nsh': 1,        # Windows 2000 and later
    'qa/guest_check.c': 1,                  # a test program
    'qa/level_registry.c': 1,               # a test program
}
# What must stand beside an allowed call for it to stay allowed.
BESIDE = {
    'gui/kmdfnt3w.c': 'WkFlushHiveVolume();',
    'installer/desktop.nsi': '!insertmacro FlushHiveVolume',
    'gui/install.c': 'RegCloseKey(key);\n    settleSystemHive();',
    # HOSTCTL's level, boot, install and others name no flush: one at exit.
    'qa/hostctl.c': '    int result = command(argc, argv);\n',
    'gui/service.c': 'WkCommitSystemHive();\n            ok=StartServiceA(',
}


def sources():
    for folder, folders, files in os.walk(SRC):
        folders[:] = [f for f in folders if f not in SKIPPED]
        for name in files:
            path = os.path.relpath(os.path.join(folder, name), SRC).replace('\\', '/')
            if not name.endswith(('.c', '.h', '.cpp', '.nsi', '.nsh')):
                continue
            if path.startswith('qa/') and re.search(r'_(test|fake)\b|_test_|_fake', name):
                continue
            with open(os.path.join(SRC, path), encoding='latin-1') as f:
                yield path, f.read().replace('\r\n', '\n')


def faults(files):
    found = []
    for path, text in files:
        count = len(CALL.findall(text))
        if count != ALLOWED.get(path, 0):
            found.append('%s: RegFlushKey named %d times, %d allowed: use WkRegFlushKey (include/wkhiveflush.h)'
                         % (path, count, ALLOWED.get(path, 0)))
        if path == 'qa/hostctl.c' and '    WkCommitSystemHive();\n    return result;\n' not in text:
            found.append('qa/hostctl.c: the commit at the end of main is gone')
        if path in BESIDE and BESIDE[path] not in text:
            found.append('%s: the volume flush beside its RegFlushKey is gone' % path)
    return found


def main():
    files = list(sources())
    found = faults(files)
    for line in found:
        print(line)
    # The check refuses a plain call added anywhere, and a flush taken away.
    planted = [('qa/hostctl.c', 'x = RegFlushKey(key);'), ('gui/new.c', 'RegFlushKey (k);'),
               ('installer/new.nsh', "System::Call 'advapi32::RegFlushKey(i r3) i .r2'")]
    for path, text in planted:
        if not faults([(path, text)]):
            found.append('the check accepts a plain call in ' + path)
    text = dict(files)['qa/hostctl.c']
    if not faults([('qa/hostctl.c', text.replace('    WkCommitSystemHive();\n', ''))]):
        found.append('the check accepts HOSTCTL without its commit at the end')
    for path, beside in BESIDE.items():
        text = dict(files)[path]
        if not faults([(path, text.replace(beside, ''))]):
            found.append('the check accepts %s without its volume flush' % path)
    if found:
        print('hive_flush_source_test: FAILED')
        return 1
    print('hive_flush_source_test: OK, %d sources, %d altered copies refused'
          % (len(files), len(planted) + len(BESIDE) + 1))
    return 0


if __name__ == '__main__':
    sys.exit(main())
