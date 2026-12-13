"""Copy the KMDF library's bind code out of the imported framework source for a
host test (design record 0101, section 11, step 1: host tests of the bind
checks compiled from the library's own sources).

Writes <out>.h (the bind structures and constants) and <out>.cpp (the bind
routines), each piece taken unchanged from src/kmdf/upstream with a #line
directive naming its file and line, so a compiler message points at
Microsoft's file. What is copied:

- fxldr.h: WDF_VERSION, WDF_BIND_INFO, WDF_LIBRARY_INFO, CLIENT_INFO and the
  four WDF_LIBRARY_* name macros;
- the released table sizes of wdf10.h to wdf115.h, the 1.17 headers'
  WdfFunctionTableNumEntries, fxdynamics.h's WDFVERSION and fxverifier.h's
  two option masks and the two option tests;
- version.cpp: EVTLOG_MESSAGE_SIZE, RAW_DATA_SIZE and the four WDF_LIBRARY
  callbacks (including the minor check);
- fxlibrarycommon.cpp: IsClientInfoValid, FxLibraryCommonRegisterClient (the
  count switch and the table copy) and GetEnhancedVerifierOptions (the
  CLIENT_INFO's registry path read);
- the library's version, __WDF_MAJOR/MINOR_VERSION and __WDF_BUILD_NUMBER, as
  src/installer/build_kmdf.py defines them for the image.

The stand-ins for everything else are in qa/kmdf_bind_host.h; the cases are
in qa/kmdf_bind_test.cpp. A piece that cannot be found fails the run.

Usage: python3 kmdf_bind_extract.py <out-base>   (run from src/)

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
FRAMEWORK = os.path.join(SRC, 'kmdf', 'upstream', 'src', 'framework')
PUBLICINC = os.path.join(SRC, 'kmdf', 'upstream', 'src', 'publicinc', 'wdf', 'kmdf', '1.17')
FXLDR = os.path.join(FRAMEWORK, 'shared', 'inc', 'private', 'common', 'fxldr.h')
FXVERIFIER = os.path.join(FRAMEWORK, 'shared', 'inc', 'private', 'common', 'fxverifier.h')
PRIVATE = os.path.join(FRAMEWORK, 'kmdf', 'inc', 'private')
VERSION_CPP = os.path.join(FRAMEWORK, 'kmdf', 'src', 'dynamic', 'version', 'version.cpp')
COMMON_CPP = os.path.join(FRAMEWORK, 'kmdf', 'src', 'librarycommon', 'fxlibrarycommon.cpp')
BUILD_KMDF = os.path.join(SRC, 'installer', 'build_kmdf.py')
UPSTREAM_LICENSE = os.path.join(SRC, 'kmdf', 'upstream', 'LICENSE')
RELEASED = ('wdf10.h', 'wdf11.h', 'wdf15.h', 'wdf19.h', 'wdf111.h', 'wdf113.h', 'wdf115.h')


class ExtractError(Exception):
    pass


def read_lines(path):
    with open(path, 'r', encoding='ascii', newline='') as handle:
        return handle.read().replace('\r\n', '\n').split('\n')


def rel(path):
    return os.path.relpath(path, SRC).replace(os.sep, '/')


def piece(path, first, last, lines):
    """Lines first..last (0-based, inclusive) with a #line directive."""
    return '#line %d "%s"\n%s\n' % (first + 1, rel(path), '\n'.join(lines[first:last + 1]))


def block_end(lines, first):
    """Index of the line closing the first brace at or after line first,
    skipping comments, strings and character literals."""
    depth = 0
    seen = False
    in_block = False
    for index in range(first, len(lines)):
        text = lines[index]
        i = 0
        while i < len(text):
            pair = text[i:i + 2]
            if in_block:
                if pair == '*/':
                    in_block = False
                    i += 2
                    continue
                i += 1
                continue
            if pair == '//':
                break
            if pair == '/*':
                in_block = True
                i += 2
                continue
            ch = text[i]
            if ch in '"\'':
                i += 1
                while i < len(text) and text[i] != ch:
                    i += 2 if text[i] == '\\' else 1
                i += 1
                continue
            if ch == '{':
                depth += 1
                seen = True
            elif ch == '}':
                depth -= 1
                if seen and depth == 0:
                    return index
            i += 1
    raise ExtractError('no closing brace after line %d' % (first + 1))


def function(path, name):
    """The definition of name: the lines from its return type to its body's
    closing brace. A declaration (ending in ';' before any '{') is passed over."""
    lines = read_lines(path)
    pattern = re.compile(r'^%s\($' % re.escape(name))
    for index, text in enumerate(lines):
        if not pattern.match(text):
            continue
        body = None
        for probe in range(index, len(lines)):
            stripped = lines[probe].strip()
            if stripped.startswith('{'):
                body = probe
                break
            if stripped.endswith(';'):
                break
        if body is None:
            continue
        start = index
        while start > 0:
            above = lines[start - 1].strip()
            if not above or above.endswith((';', '}', '*/')) or above.startswith(('//', '#')):
                break
            start -= 1
        return piece(path, start, block_end(lines, body), lines)
    raise ExtractError('%s: no definition of %s' % (rel(path), name))


def typedef_struct(path, tag):
    """typedef struct <tag> { ... } names;"""
    lines = read_lines(path)
    for index, text in enumerate(lines):
        if text.strip() == 'typedef struct %s {' % tag:
            end = block_end(lines, index)
            if not lines[end].rstrip().endswith(';'):
                raise ExtractError('%s: %s does not end on its closing line' % (rel(path), tag))
            return piece(path, index, end, lines)
    raise ExtractError('%s: no typedef struct %s' % (rel(path), tag))


def line_matching(path, regex):
    lines = read_lines(path)
    pattern = re.compile(regex)
    for index, text in enumerate(lines):
        if pattern.search(text):
            return piece(path, index, index, lines)
    raise ExtractError('%s: no line matching %s' % (rel(path), regex))


def enumerators(path, names):
    """The lines 'Name = value,' of an enumeration, emitted as an anonymous enum."""
    out = []
    for name in names:
        out.append(line_matching(path, r'^\s*%s\s*=\s*\w+,?\s*$' % re.escape(name)))
    return 'enum {\n%s};\n' % ''.join(out)


def library_version():
    text = open(BUILD_KMDF, 'r', encoding='ascii').read()
    values = {}
    for key in ('__WDF_MAJOR_VERSION', '__WDF_MINOR_VERSION', '__WDF_BUILD_NUMBER'):
        found = re.search(r"'%s=(\d+)'" % key, text)
        if not found:
            raise ExtractError('%s: no %s define' % (rel(BUILD_KMDF), key))
        values[key] = int(found.group(1))
    return values


def notice():
    """The upstream copyright and MIT notice, as a C comment: the generated
    files hold Microsoft's code, so they carry its notice with them."""
    text = open(UPSTREAM_LICENSE, 'r', encoding='ascii').read().replace('\r\n', '\n')
    if '*/' in text:
        raise ExtractError('%s: cannot be put in a C comment' % rel(UPSTREAM_LICENSE))
    lines = ['/* Generated by qa/kmdf_bind_extract.py from src/kmdf/upstream; not tracked.\n',
             ' * The code below is copied from Windows Driver Frameworks (src/kmdf/upstream)\n',
             ' * under the following notice (also licenses/Windows-Driver-Frameworks.txt):\n',
             ' *\n']
    lines += [(' * ' + line).rstrip() + '\n' for line in text.strip('\n').split('\n')]
    lines.append(' */\n')
    return ''.join(lines)


def emit(base):
    header = [notice(),
              '#ifndef RDC_KMDF_BIND_LIB_H\n#define RDC_KMDF_BIND_LIB_H\n',
              '#include "kmdf_bind_host.h"\n']
    for key, value in sorted(library_version().items()):
        header.append('#define %s %d\n' % (key, value))
    for name in RELEASED:
        path = os.path.join(PRIVATE, name)
        version = re.match(r'wdf(\d)(\d+)\.h$', name)
        header.append(enumerators(path, ['WdfFunctionTableNumEntries_V%s_%s' % version.groups()]))
    header.append(enumerators(os.path.join(PUBLICINC, 'wdffuncenum.h'), ['WdfFunctionTableNumEntries']))
    header.append('typedef struct { WDFFUNC Entry[WdfFunctionTableNumEntries]; } WDFFUNCTIONS;\n')
    header.append(typedef_struct(os.path.join(PRIVATE, 'fxdynamics.h'), '_WDFVERSION'))
    for macro in ('WDF_LIBRARY_COMMISSION', 'WDF_LIBRARY_DECOMMISSION',
                  'WDF_LIBRARY_REGISTER_CLIENT', 'WDF_LIBRARY_UNREGISTER_CLIENT'):
        header.append(line_matching(FXLDR, r'^#define %s\s' % macro))
    for tag in ('_WDF_VERSION', '_WDF_BIND_INFO', '_WDF_LIBRARY_INFO', '_CLIENT_INFO'):
        header.append(typedef_struct(FXLDR, tag))
    header.append(line_matching(os.path.join(PRIVATE, 'fxlibrarycommon.h'),
                                r'^#define WDF_ENHANCED_VERIFIER_OPTIONS_VALUE_NAME\s'))
    header.append(enumerators(FXVERIFIER, ['FxEnhancedVerifierFunctionTableHookMask',
                                           'FxEnhancedVerifierPerformanceAnalysisMask']))
    header.append(function(FXVERIFIER, 'IsFxVerifierFunctionTableHooking'))
    header.append(function(FXVERIFIER, 'IsFxPerformanceAnalysis'))
    header.append(line_matching(VERSION_CPP, r'^#define EVTLOG_MESSAGE_SIZE\s'))
    header.append(line_matching(VERSION_CPP, r'^#define RAW_DATA_SIZE\s'))
    header.append('extern WDFVERSION WdfVersion, VfWdfVersion;\n'
                  'extern "C" WDF_LIBRARY_INFO WdfLibraryInfo;\n'
                  'BOOLEAN IsClientInfoValid(PCLIENT_INFO ClientInfo);\n'
                  'VOID GetEnhancedVerifierOptions(PCLIENT_INFO ClientInfo, PULONG Options);\n'
                  'NTSTATUS FxLibraryCommonRegisterClient(PWDF_BIND_INFO Info,\n'
                  '    PWDF_DRIVER_GLOBALS *WdfDriverGlobals, PCLIENT_INFO ClientInfo);\n'
                  'extern "C" NTSTATUS WDF_LIBRARY_COMMISSION(void);\n'
                  'extern "C" NTSTATUS WDF_LIBRARY_DECOMMISSION(void);\n'
                  'extern "C" NTSTATUS WDF_LIBRARY_UNREGISTER_CLIENT(PWDF_BIND_INFO Info,\n'
                  '    PWDF_DRIVER_GLOBALS WdfDriverGlobals);\n'
                  'extern "C" NTSTATUS WDF_LIBRARY_REGISTER_CLIENT(PWDF_BIND_INFO Info,\n'
                  '    PWDF_DRIVER_GLOBALS *WdfDriverGlobals, PVOID *Context);\n'
                  '#endif\n')

    source = [notice(),
              '#include "kmdf_bind_lib.h"\n',
              function(COMMON_CPP, 'IsClientInfoValid'),
              function(COMMON_CPP, 'FxLibraryCommonRegisterClient'),
              function(COMMON_CPP, 'GetEnhancedVerifierOptions'),
              function(COMMON_CPP, 'FxLibraryCommonCommission'),
              function(COMMON_CPP, 'FxLibraryCommonDecommission'),
              function(COMMON_CPP, 'FxLibraryCommonUnregisterClient'),
              function(VERSION_CPP, 'WDF_LIBRARY_COMMISSION'),
              function(VERSION_CPP, 'WDF_LIBRARY_DECOMMISSION'),
              function(VERSION_CPP, 'WDF_LIBRARY_REGISTER_CLIENT'),
              function(VERSION_CPP, 'WDF_LIBRARY_UNREGISTER_CLIENT')]

    for suffix, parts in (('.h', header), ('.cpp', source)):
        with open(base + suffix, 'w', encoding='ascii', newline='\n') as handle:
            handle.write(''.join(parts))


def main(argv):
    if len(argv) != 2:
        print('usage: kmdf_bind_extract.py <out-base>', file=sys.stderr)
        return 2
    try:
        emit(argv[1])
    except ExtractError as error:
        print('kmdf_bind_extract: %s' % error, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
