"""check-kits.py - every script that takes a kit from the environment also looks
in the repository's tools folder when the variable is not set.

The kits, and where each is looked for (src/installer/kits.py):

    WK_MSVC6     tools/MSVC600 or tools/msvc6
    WK_W2KDDK    tools/ntddk
    WK_NT4DDK    tools/nt4ddk (the NT 4.0 DDK's ddk folder)
    WK_NASM      tools/nasm/nasm.exe
    WK_JWLINK    tools/jwlink/jwlink.exe
    WATCOM       tools/watcom

An option on the command line and a variable that is set win. This check reads
every Python file under src and scripts, comment lines left out, and fails one
that reads a variable with os.environ and has no fallback in its code: the
read must be written  os.environ.get('VAR') or tools_kit(...)  or
os.environ.get('VAR') or tools_file(...)  (a docstring's words are no read).
With --self-test it runs only its cases, which every other run also runs first.

    python3 -I -B scripts/check-kits.py [--self-test] [--root DIR]

Exit 0 when every script is covered; 1 otherwise.

Copyright (c) 2026 Retro Driver Consortium.
"""
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HELPER = 'src/installer/kits.py'
VARS = ['WK_MSVC6', 'WK_W2KDDK', 'WK_NT4DDK', 'WK_NASM', 'WK_JWLINK', 'WATCOM']


def read_re(var):
    return r"environ(?:\.get\(|\[)\s*['\"]" + var + r"['\"]"


def fallback_re(var):
    return r"environ\.get\(\s*['\"]" + var + r"['\"]\)\s*or\s+tools_(?:kit|file)\("


def code_of(text):
    """Text without its comment lines: a comment is no fallback."""
    lines = text.replace('\r\n', '\n').split('\n')
    return '\n'.join(l for l in lines if not re.match(r'^\s*#', l))


def get_reads(text):
    code = code_of(text)
    return [v for v in VARS if re.search(read_re(v), code)]


def get_missing(text):
    """The variables Text reads from the environment with no fallback."""
    code = code_of(text)
    return [v for v in VARS if re.search(read_re(v), code) and not re.search(fallback_re(v), code)]


def self_test():
    fails = []

    def expect(name, got, want):
        if got != want:
            fails.append('%s: got %r, wanted %r' % (name, got, want))

    for v in VARS:
        covered = "d = os.environ.get('%s') or tools_kit(['x'], 'p')" % v
        covered_file = "d = os.environ.get('%s') or tools_file('x/y')" % v
        bare_get = "d = os.environ.get('%s')" % v
        bare_idx = "d = os.environ['%s']" % v
        other = "".join("d = os.environ.get('%s') or tools_kit(['x'], 'p')\n" % o for o in VARS if o != v)
        expect(v + ' covered by tools_kit', get_missing(covered), [])
        expect(v + ' covered by tools_file', get_missing(covered_file), [])
        expect(v + ' read with .get and no fallback', get_missing(other + bare_get), [v])
        expect(v + ' read by index', get_missing(other + bare_idx), [v])
        expect(v + ' read with a default value, no fallback',
               get_missing(other + "d = os.environ.get('%s', '')" % v), [v])
        expect(v + ' fallback only in a comment', get_missing(other + bare_get + "\n# " + covered), [v])
        expect(v + ' a comment line is no read', get_missing('# ' + bare_get), [])
        expect(v + ' a docstring naming it is no read', get_missing('"""the variable %s names it"""' % v), [])
        expect(v + ' double quotes', get_missing(bare_get.replace("'", '"')), [v])
    expect('no kit read here', get_missing('nothing'), [])
    return fails


def main(argv):
    root = REPO
    only_self = False
    args = list(argv)
    while args:
        a = args.pop(0)
        if a == '--self-test':
            only_self = True
        elif a == '--root' and args:
            root = args.pop(0)
        else:
            print('check-kits.py: unknown argument %s' % a)
            return 2
    fails = self_test()
    for f in fails:
        print('check-kits.py: self-test: ' + f)
    if fails:
        return 1
    if only_self:
        print('check-kits.py: self-test passed')
        return 0
    bad = 0
    n = 0
    helper = os.path.join(root, *HELPER.split('/'))
    if not os.path.isfile(helper):
        print('check-kits.py: %s is missing' % HELPER)
        bad += 1
    else:
        with open(helper, 'rb') as f:
            t = f.read().decode('ascii', 'replace')
        if 'def tools_kit' not in t or 'def tools_file' not in t or "'tools'" not in t:
            print('check-kits.py: %s does not look in the tools folder' % HELPER)
            bad += 1
    for top in ('src', 'scripts'):
        for d, dirs, names in os.walk(os.path.join(root, top)):
            dirs[:] = [x for x in dirs if x not in ('build', '__pycache__')]
            for name in sorted(names):
                if not name.endswith('.py'):
                    continue
                path = os.path.join(d, name)
                rel = os.path.relpath(path, root).replace(os.sep, '/')
                if rel in ('scripts/check-kits.py', HELPER):
                    continue
                with open(path, 'rb') as f:
                    text = f.read().decode('ascii', 'replace')
                if get_reads(text):
                    n += 1
                miss = get_missing(text)
                if miss:
                    print('check-kits.py: %s: no tools folder fallback for %s' % (rel, ', '.join(miss)))
                    bad += 1
    if bad:
        return 1
    print('check-kits.py: %d scripts read the kits, each with its tools folder fallback' % n)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
