"""check-kits.py - every script that takes a kit from the environment also looks
in the repository's tools folder when the variable is not set.

The kits, and where each is looked for (src/installer/kits.py):

    WK_MSVC6     tools/MSVC600 or tools/msvc6
    WK_W2KDDK    tools/ntddk
    WK_NT4DDK    tools/nt4ddk (the NT 4.0 DDK's ddk folder)
    WK_NASM      tools/nasm/nasm.exe
    WK_JWLINK    tools/jwlink/jwlink.exe
    WATCOM       tools/watcom

An option on the command line and a variable that is set win; as everywhere in
this repository's scripts, a variable set to nothing counts as not set. This
check parses every Python file under src and scripts and fails each read of one
of these variables from os.environ that is not the first operand of an "or"
whose other operand is a call of tools_kit or tools_file:

    os.environ.get('VAR') or tools_kit([...], 'probe')

A read by index, a read with a default value and a read with no fallback fail;
a fallback written in a string, a docstring or a comment is no code and is not
counted; every read is judged on its own. Its cases, among them fixture trees
of scripts and a copy of the helper, run before anything is read; --self-test
runs them alone.

    python3 -I -B scripts/check-kits.py [--self-test] [--root DIR]

Exit 0 when every read is covered; 1 otherwise.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import ast
import importlib.util
import os
import shutil
import sys
import tempfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HELPER = 'src/installer/kits.py'
VARS = ['WK_MSVC6', 'WK_W2KDDK', 'WK_NT4DDK', 'WK_NASM', 'WK_JWLINK', 'WATCOM']


def is_environ(node):
    """os.environ (or environ)"""
    return ((isinstance(node, ast.Attribute) and node.attr == 'environ') or
            (isinstance(node, ast.Name) and node.id == 'environ'))


def str_value(node):
    """The text of a string literal node, else None (ast.Str is gone from newer Pythons)."""
    kind = node.__class__.__name__
    v = getattr(node, 'value', None) if kind == 'Constant' else getattr(node, 's', None) if kind == 'Str' else None
    return v if isinstance(v, str) else None


def kit_read(node):
    """(var, covered_form) when node reads one of VARS from the environment:
    covered_form is True for os.environ.get('VAR') with no default, the only
    form a fallback may follow."""
    if isinstance(node, ast.Call) and isinstance(node.func, ast.Attribute) and node.func.attr == 'get' \
            and is_environ(node.func.value) and node.args and str_value(node.args[0]) in VARS:
        return str_value(node.args[0]), len(node.args) == 1 and not node.keywords
    if isinstance(node, ast.Subscript) and is_environ(node.value) and isinstance(node.ctx, ast.Load):
        sl = node.slice
        if sl.__class__.__name__ == 'Index':
            sl = sl.value
        if str_value(sl) in VARS:
            return str_value(sl), False
    return None


def is_tools_call(node):
    return isinstance(node, ast.Call) and isinstance(node.func, ast.Name) \
        and node.func.id in ('tools_kit', 'tools_file')


def check_source(text):
    """(reads, missing): the kit reads in Text (a str, or a file's bytes, which ast
    reads under Python's own encoding rules) and the variables read with no fallback."""
    tree = ast.parse(text)
    covered = set()
    for node in ast.walk(tree):
        if isinstance(node, ast.BoolOp) and isinstance(node.op, ast.Or) and len(node.values) >= 2:
            r = kit_read(node.values[0])
            if r and r[1] and is_tools_call(node.values[1]):
                covered.add(id(node.values[0]))
    reads = []
    missing = []
    for node in ast.walk(tree):
        r = kit_read(node)
        if r:
            reads.append(r[0])
            if id(node) not in covered:
                missing.append(r[0])
    return reads, missing


def scan(root):
    """(bad, n, lines) for the tree at root: the helper, then every Python file under src and scripts."""
    bad = 0
    n = 0
    lines = []
    helper = os.path.join(root, *HELPER.split('/'))
    if not os.path.isfile(helper):
        lines.append('check-kits.py: %s is missing' % HELPER)
        bad += 1
    else:
        problem = helper_problem(helper)
        if problem:
            lines.append('check-kits.py: %s: %s' % (HELPER, problem))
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
                    text = f.read()
                try:
                    reads, missing = check_source(text)
                except SyntaxError as e:
                    lines.append('check-kits.py: %s: not parsed (%s)' % (rel, e))
                    bad += 1
                    continue
                if reads:
                    n += 1
                for v in missing:
                    lines.append('check-kits.py: %s: a read of %s with no tools folder fallback' % (rel, v))
                    bad += 1
    return bad, n, lines


def helper_problem(path):
    """Why the helper at path does not do what the scripts rely on, or None: it
    is loaded and called on a fixture tools folder (the helper looks beside its own tree)."""
    tmp = tempfile.mkdtemp()
    try:
        inst = os.path.join(tmp, 'src', 'installer')
        os.makedirs(inst)
        shutil.copy(path, os.path.join(inst, 'kits.py'))
        for rel in ('tools/B/x/probe.txt', 'tools/A/x/probe.txt', 'tools/nasm/nasm.exe', 'tools/E/empty.txt'):
            os.makedirs(os.path.dirname(os.path.join(tmp, *rel.split('/'))), exist_ok=True)
            with open(os.path.join(tmp, *rel.split('/')), 'wb') as f:
                f.write(b'x')
        spec = importlib.util.spec_from_file_location('kits_fixture', os.path.join(inst, 'kits.py'))
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        want = os.path.join(tmp, 'tools', 'B')
        if mod.tools_kit(['B', 'A'], 'x/probe.txt') != want:
            return 'tools_kit does not return the first folder that holds the probe'
        if mod.tools_kit(['nope', 'A'], 'x/probe.txt') != os.path.join(tmp, 'tools', 'A'):
            return 'tools_kit does not pass over a folder that is not there'
        if mod.tools_kit(['E'], 'x/probe.txt') is not None:
            return 'tools_kit takes a folder that lacks the probe'
        if mod.tools_file('nasm/nasm.exe') != os.path.join(tmp, 'tools', 'nasm', 'nasm.exe'):
            return 'tools_file does not return a file that is there'
        if mod.tools_file('nasm/missing.exe') is not None:
            return 'tools_file returns a file that is not there'
        return None
    except Exception as e:
        return 'does not run (%s)' % e
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def self_test():
    fails = []

    def expect(name, got, want):
        if got != want:
            fails.append('%s: got %r, wanted %r' % (name, got, want))

    for v in VARS:
        others = ''.join("d%d = os.environ.get('%s') or tools_kit(['x'], 'p')\n" % (i, o)
                         for i, o in enumerate(VARS) if o != v)
        expect(v + ' covered by tools_kit',
               check_source("d = os.environ.get('%s') or tools_kit(['x'], 'p')" % v)[1], [])
        expect(v + ' covered by tools_file',
               check_source("d = os.environ.get('%s') or tools_file('x/y')" % v)[1], [])
        expect(v + ' covered with other operands',
               check_source("d = os.environ.get('%s') or tools_file('x/y') or sys.exit('no')" % v)[1], [])
        expect(v + ' read with .get and no fallback', check_source(others + "d = os.environ.get('%s')" % v)[1], [v])
        expect(v + ' read by index', check_source(others + "d = os.environ['%s']" % v)[1], [v])
        expect(v + ' read with a default value',
               check_source(others + "d = os.environ.get('%s', '')" % v)[1], [v])
        expect(v + ' a covered read does not hide a bare one',
               check_source("a = os.environ.get('%s') or tools_kit(['x'], 'p')\nb = os.environ.get('%s')" % (v, v))[1], [v])
        expect(v + ' the fallback is not the first operand',
               check_source("d = tools_kit(['x'], 'p') or os.environ.get('%s')" % v)[1], [v])
        expect(v + ' the other operand is no tools call',
               check_source("d = os.environ.get('%s') or other('x')" % v)[1], [v])
        expect(v + ' a fallback in a string',
               check_source("d = os.environ.get('%s')\ns = \"os.environ.get('%s') or tools_kit(1, 2)\"" % (v, v))[1], [v])
        expect(v + ' a fallback in a docstring',
               check_source('"""os.environ.get(\'%s\') or tools_kit(1, 2)"""\nd = os.environ.get(\'%s\')' % (v, v))[1], [v])
        expect(v + ' a fallback in a comment',
               check_source("d = os.environ.get('%s')  # or tools_kit(1, 2)" % v)[1], [v])
        expect(v + ' a comment line is no read', check_source("# d = os.environ.get('%s')" % v)[1], [])
        expect(v + ' a string naming it is no read', check_source("s = 'the variable %s'" % v)[1], [])
        expect(v + ' double quotes', check_source('d = os.environ.get("%s")' % v)[1], [v])
    expect('a fallback behind another operand is unreachable',
           check_source("d = os.environ.get('WATCOM') or '/x' or tools_kit(['w'], 'p')")[1], ['WATCOM'])
    expect('a byte order mark is read',
           check_source(b"\xef\xbb\xbfd = os.environ.get('WATCOM')")[1], ['WATCOM'])
    expect('a non-ASCII name is read', check_source(b"\xc3\xa9 = os.environ.get('WATCOM')")[1], ['WATCOM'])
    expect('an encoding line is honoured',
           check_source(b"# -*- coding: latin-1 -*-\n\xe9 = os.environ.get('WATCOM')")[1], ['WATCOM'])
    expect('a write is no read', check_source("os.environ['WATCOM'] = 'x'")[1], [])
    expect('another variable is no kit', check_source("d = os.environ.get('HOME')")[1], [])
    expect('no kit read here', check_source('x = 1')[1], [])

    # the scanner over a fixture tree: a helper and one script in each folder, each covered or not
    covered = "import os\nd = os.environ.get('WATCOM') or tools_kit(['watcom'], 'h/stdio.h')\n"
    bare = "import os\nd = os.environ.get('WK_NASM')\n"
    here = os.path.join(REPO, *HELPER.split('/'))
    for top, sub in (('src', 'installer'), ('src', 'qa'), ('scripts', '.')):
        tmp = tempfile.mkdtemp()
        try:
            os.makedirs(os.path.join(tmp, 'src', 'installer'))
            os.makedirs(os.path.join(tmp, 'scripts'))
            if os.path.isfile(here):
                shutil.copy(here, os.path.join(tmp, 'src', 'installer', 'kits.py'))
            os.makedirs(os.path.join(tmp, top, sub), exist_ok=True)
            target = os.path.join(tmp, top, sub, 'one.py')
            with open(target, 'w') as f:
                f.write(covered)
            bad, n, lines = scan(tmp)
            expect('scan of a covered script in %s/%s' % (top, sub), (bad, n), (0, 1))
            with open(target, 'w') as f:
                f.write(bare)
            bad, n, lines = scan(tmp)
            expect('scan of an uncovered script in %s/%s' % (top, sub), (bad, n), (1, 1))
            expect('its diagnostic in %s/%s' % (top, sub), len(lines) == 1 and 'WK_NASM' in lines[0], True)
            os.remove(os.path.join(tmp, 'src', 'installer', 'kits.py'))
            bad, n, lines = scan(tmp)
            expect('scan with the helper missing in %s/%s' % (top, sub), bad >= 1, True)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    # files in encodings Python reads, through the scanner: each read is found, whatever the encoding
    samples = {
        'bom.py': b"\xef\xbb\xbfd = os.environ.get('WATCOM')\n",
        'ident.py': b"\xc3\xa9 = os.environ.get('WATCOM')\n",
        'latin.py': b"# -*- coding: latin-1 -*-\n\xe9 = os.environ.get('WATCOM')\n",
    }
    tmp = tempfile.mkdtemp()
    try:
        os.makedirs(os.path.join(tmp, 'src', 'installer'))
        os.makedirs(os.path.join(tmp, 'scripts'))
        if os.path.isfile(here):
            shutil.copy(here, os.path.join(tmp, 'src', 'installer', 'kits.py'))
        for name in sorted(samples):
            with open(os.path.join(tmp, 'scripts', name), 'wb') as f:
                f.write(samples[name])
        bad, n, lines = scan(tmp)
        expect('scan of files with a BOM, a UTF-8 name and a latin-1 line', (bad, n), (3, 3))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    # helper mutations: a helper that finds nothing, and one that ignores the probe, are refused
    tmp = tempfile.mkdtemp()
    try:
        bad_helpers = {
            'a helper that returns nothing':
                "def tools_kit(names, probe):\n    return None\n\ndef tools_file(rel):\n    return None\n",
            'a helper that ignores the probe':
                "import os\nTOOLS = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), 'tools')\n"
                "def tools_kit(names, probe):\n    return os.path.join(TOOLS, names[0])\n"
                "def tools_file(rel):\n    return os.path.join(TOOLS, rel)\n",
        }
        for name, body in sorted(bad_helpers.items()):
            p = os.path.join(tmp, 'h.py')
            with open(p, 'w') as f:
                f.write(body)
            expect(name, helper_problem(p) is not None, True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if os.path.isfile(here):
        expect('the real helper', helper_problem(here), None)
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
    bad, n, lines = scan(root)
    for l in lines:
        print(l)
    if bad:
        return 1
    print('check-kits.py: %d scripts read the kits, each read with its tools folder fallback' % n)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
