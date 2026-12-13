"""Check C library calls in the Win32 sources inventoried from build_w32.py.

The supplicant programs (WKWPASVC, WKWPA and RDCWPA3) and their separate
library are outside this audit, as are the Win32 GUI editions delegated to
build_gui.py (NT3 SETUP, INFO, UNINST and NTSVC, and QAINFO).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import re
import sys
from functools import lru_cache
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

# Standard functions declared by string.h, stdlib.h, ctype.h and stdio.h.
STANDARD = frozenset("""
    memccpy memchr memcmp memcpy memmove memset memset_explicit
    strcat strchr strcmp strcoll strcpy strcspn strdup strerror strlen
    strncat strncmp strncpy strndup strpbrk strrchr strspn strstr strtok strxfrm

    _Exit abort abs aligned_alloc at_quick_exit atexit atof atoi atol atoll
    bsearch calloc div exit free getenv labs ldiv llabs lldiv malloc
    mblen mbstowcs mbtowc qsort quick_exit rand realloc srand strfromd strfromf
    strfroml strtod strtof strtol strtold strtoll strtoul strtoull system
    wcstombs wctomb

    isalnum isalpha isblank iscntrl isdigit isgraph islower isprint ispunct
    isspace isupper isxdigit tolower toupper

    clearerr fclose feof ferror fflush fgetc fgetpos fgets fopen fprintf fputc
    fputs fread freopen fscanf fseek fsetpos ftell fwrite getc getchar gets
    perror putc putchar puts remove rename rewind scanf setbuf setvbuf snprintf
    sprintf sscanf tmpfile tmpnam ungetc vfprintf vfscanf vprintf vscanf
    vsnprintf vsprintf vsscanf
""".split())

# Additional names from Windows CRT headers and their compatibility aliases.
CRT_EXTENSIONS = frozenset("""
    stricmp strnicmp _stricmp _strnicmp strcmpi _strcmpi memicmp _memicmp
    _strdup strlwr strupr strrev _strlwr _strupr _strrev
    itoa ltoa ultoa _itoa _ltoa _ultoa _snprintf _vsnprintf
    fdopen _fdopen open _open read _read write _write close _close lseek _lseek
    access _access mkdir _mkdir rmdir _rmdir chdir _chdir getcwd _getcwd
    unlink _unlink stat _stat fstat _fstat
    _dos_getfileattr _dos_findfirst _dos_findnext _dos_findclose
""".split())
CRT_NAMES = STANDARD | CRT_EXTENSIONS

TOKEN = re.compile(r'''(?P<comment>/\*.*?\*/|//[^\n]*)|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*' ''',
                   re.DOTALL | re.VERBOSE)
INCLUDE = re.compile(r'^\s*#\s*include\s*"([^"\n]+)"', re.M)
NAME = r'\b(' + '|'.join(sorted(CRT_NAMES)) + r')\s*\('
CALL = re.compile(r'(?:(?P<member>[.]|->)\s*)?' + NAME)
# Match the declaration forms used here. A declaration without a body
# does not supply a symbol.
DECL = re.compile(r'^([ \t]*[A-Za-z_]\w*[\w* \t]*?[ \t*])' + NAME + r'[^();{}]*\)\s*([;{])', re.M)
MACRO = re.compile(r'^\s*#\s*define[ \t]+(\w+)(?:\([^\n]*?\))?[ \t]+([^\s].*)', re.M)

# These call sites use local function pointers loaded by GetProcAddress.
WIN32_API_CALLS = {
    ROOT / 'qa/hostctl_collect_win.c': (
        'system(&info);',  # GetNativeSystemInfo or GetSystemInfo
        'read(label, WM_GETTEXT, sizeof(value), (LPARAM)value,',  # SendMessageTimeoutA
    ),
    ROOT / 'qa/avstream_client.c': (
        'open(path, NULL, INF_STYLE_WIN4, NULL);',  # SetupOpenInfFileA
        'close(inf);',  # SetupCloseInfFile
    ),
}


def blank(match):
    return re.sub(r'[^\n]', ' ', match[0])


@lru_cache(maxsize=None)
def read_c(path):
    source = path.read_text(encoding='ascii')
    # Keep physical line numbers for diagnostics after joining C splices.
    source = re.sub(r'((?:[^\n]*\\\n)+)([^\n]*)',
                    lambda m: m[1].replace('\\\n', '') + m[2] + '\n' * m[1].count('\n'),
                    source)
    includes = INCLUDE.findall(TOKEN.sub(lambda m: blank(m) if m['comment'] else m[0], source))
    return includes, TOKEN.sub(blank, source)


def sources(path, dirs, seen):
    if path in seen:
        return
    seen.add(path)
    includes, code = read_c(path)
    yield path, code
    for name in includes:
        for directory in (path.parent, *dirs):
            header = (directory / name).resolve()
            if header.is_relative_to(ROOT) and header.is_file():
                yield from sources(header, dirs, seen)
                break
        else:
            raise ValueError(f'{path.relative_to(ROOT)}: missing quoted include "{name}"')


def declarations(code):
    return {m.start(2): m for m in DECL.finditer(code)
            if m[1].split()[0] not in ('return', 'else', 'case')}


def unsupported(path, code, supplied):
    declared = declarations(code)
    for call in CALL.finditer(code):
        name, start = call[2], call.start(2)
        if call['member'] or name in supplied or start in declared:
            continue
        if code.startswith(WIN32_API_CALLS.get(path, ()), start):
            continue
        yield name, code.count('\n', 0, start) + 1


def inventory(build):
    programs = {name: [(path, flags)] for name, path, _, flags, _, _ in build.PROGRAMS}
    if not programs or len(programs) != len(build.PROGRAMS):
        raise ValueError('PROGRAMS is empty or contains duplicate program names')
    programs['HOSTCTL'].extend((path, flags) for _, path, flags in build.HOSTCTL_COLLECTOR)
    for name in ('HOSTCTL', 'WKWDFX'):
        programs[name].extend((f'qa/wkwdfx/{stem}.c', []) for stem in build.WKWDFX_C
                              if name == 'WKWDFX' or 'wkclaim' not in stem)
    programs['WKWDFX'].append(('ndis/wkn6carrier.c', []))
    for name in ('INFCONV', 'INFCONVC'):
        programs[name].extend((f'qa/infconv/{stem}.c', []) for stem in build.INFCONV_C)
    media = {stem: (f'qa/{stem}.c', []) for stem in build.MEDIA_C}
    for name in ('STRMTEST', 'AVSTEST'):
        programs[name].extend([('qa/gate_video_client.c', []), media['camera_sample']])
    programs['WAVETEST'].extend(media[stem] for stem in ('wave_soak', 'soak_analysis'))
    programs['KE2CALL'] = [build.KE2CALL_C]
    programs['WKN6A32'] = [build.WKN6A32_C]
    programs['WPADET'] = [(f'wpa/{stem}.c', []) for stem in build.WPADET_C]
    programs['WDMWAVE'] = [('mmdrv/wdmwave.c', []), ('mmdrv/wavepcm.c', [])]
    return programs


def definitions(unit, external=False):
    return {m[2] for code in unit.values() for m in declarations(code).values()
            if m[3] == '{' and (not external or 'static' not in m[1].split())}


def translation_unit(path, flags):
    dirs = [ROOT / 'rt'] + [ROOT / flag[3:] for flag in flags if flag.startswith('-i=')]
    return dict(sources((ROOT / path).resolve(), dirs, set()))


def audit(build):
    runtime = set()
    for stem in build.RT32_C:
        runtime.update(definitions(translation_unit(f'rt/{stem}.c', []), external=True))
    wkrt = ROOT / 'rt/wkrt.h'
    aliases = {name for name, _ in MACRO.findall(read_c(wkrt)[1])} & CRT_NAMES
    errors = 0
    for name, files in inventory(build).items():
        units = [translation_unit(path, flags) for path, flags in files]
        # The Win32 import libraries used here supply no names in CRT_NAMES.
        linked = runtime.union(*(definitions(unit, external=True) for unit in units))
        reported = set()
        for unit in units:
            supplied = linked | definitions(unit)
            if wkrt in unit:
                supplied |= aliases
            for path, code in unit.items():
                for call, line in unsupported(path, code, supplied):
                    if (path, line, call) not in reported:
                        print(f'{path.relative_to(ROOT)}:{line}: {name}: {call} has no Win32 runtime provider',
                              file=sys.stderr)
                        reported.add((path, line, call))
        errors += len(reported)
    return errors


def selftest():
    sample = r"""
/* abort(); */ // exit(1);
void f(void) {
    puts("strncpy(a, b, 3)");
    int ch = '"';
    strpbrk
        (a, b);
    io->system(a);
    stricmp(a, b);
    open(a, 0);
    return 0;
}
extern int isalpha(int);
extern int open(const char *path, int flags, ...);
int puts(const char *text) { return 0; }
int stricmp(const char *a, const char *b) { return 0; }
"""
    code = TOKEN.sub(blank, sample)
    supplied = definitions({None: code})
    if (supplied != {'puts', 'stricmp'}
            or list(unsupported(None, code, supplied)) != [('strpbrk', 6), ('open', 10)]):
        raise ValueError('scanner self-test missed a call or reported a non-call')


if __name__ == '__main__':
    if sys.argv[1:] != ['selftest']:
        sys.exit('usage: python3 qa/rt_calls_test.py selftest')
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(ROOT / 'installer'))
    import build_w32
    try:
        selftest()
        if audit(build_w32):
            sys.exit(1)
    except (OSError, ValueError, KeyError) as error:
        sys.exit(f'rt_calls_test: {error}')
    print('rt_calls_test: Win32 C library calls have providers')
