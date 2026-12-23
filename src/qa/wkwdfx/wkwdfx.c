/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"
#include "wkwdfx_win.h"

typedef BOOL (WINAPI *OwnWowQuery)(HANDLE, PBOOL);
typedef BOOL (WINAPI *OwnWowDisable)(PVOID *);
typedef BOOL (WINAPI *OwnWowRevert)(PVOID);

static int own_native_files(OwnWowRevert *revert, PVOID *previous)
{
    HMODULE kernel = GetModuleHandleA("KERNEL32.DLL");
    OwnWowQuery query = (OwnWowQuery)GetProcAddress(kernel, "IsWow64Process");
    BOOL wow = FALSE;

    *revert = NULL;
    if (query && !query(GetCurrentProcess(), &wow))
        return 0;
    if (wow) {
        OwnWowDisable disable = (OwnWowDisable)GetProcAddress(kernel, "Wow64DisableWow64FsRedirection");

        *revert = (OwnWowRevert)GetProcAddress(kernel, "Wow64RevertWow64FsRedirection");
        if (disable && *revert && disable(previous))
            return 1;
        *revert = NULL;
        return 0;
    }
    return 1;
}

static void release_file(void *context, WkwdfxBlob blob)
{
    (void)context;
    free((void *)blob.data);
}

#ifdef WKWDFX_TEST_STOP
static unsigned long test_stop_number(void)
{
    char value[10];
    DWORD i, size = GetEnvironmentVariableA("WKWDFX_STOP", value, sizeof(value));
    unsigned long number = 0;

    if (!size || size >= sizeof(value))
        return 0;
    for (i = 0; i < size; ++i) {
        if (value[i] < '0' || value[i] > '9')
            return 0;
        number = number * 10 + (unsigned long)(value[i] - '0');
    }
    return number;
}

static unsigned long stop, pause_step;
static char pause_dir[200];

static void test_stop(unsigned long step)
{
    if (step == stop) {
        printf("WKWDFX: test stop at step %lu\n", step);
        fflush(stdout);
        ExitProcess(9);
    }
    /* A pause: tell the test through a file, then wait for its go file. */
    if (step == pause_step && pause_dir[0]) {
        char path[220];
        HANDLE file;
        int i;

        sprintf(path, "%s\\PAUSED", pause_dir);
        file = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
        sprintf(path, "%s\\GO", pause_dir);
        for (i = 0; i < 600 && GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES; ++i)
            Sleep(50);
        pause_step = 0;
    }
}

static unsigned long env_number(const char *name)
{
    char value[10];
    DWORD i, size = GetEnvironmentVariableA(name, value, sizeof(value));
    unsigned long number = 0;

    if (!size || size >= sizeof(value))
        return 0;
    for (i = 0; i < size; ++i) {
        if (value[i] < '0' || value[i] > '9')
            return 0;
        number = number * 10 + (unsigned long)(value[i] - '0');
    }
    return number;
}

/* The test build keeps its claims under HKEY_CURRENT_USER, in the key the
 * test names, and can act as if the drive kept no access rights. */
static char test_key[200];

static void test_configure(void)
{
    DWORD size = GetEnvironmentVariableA("WKWDFX_TEST_KEY", test_key, sizeof(test_key));

    if (!size || size >= sizeof(test_key))
        strcpy(test_key, "Software\\RDC-Test\\KmdfSetupClaims");
    WkclaimWinConfigure(HKEY_CURRENT_USER, test_key, env_number("WKWDFX_TEST_NOACL") == 1);
    WkclaimWinFaults(env_number("WKWDFX_FAIL_CLAIM") == 1, env_number("WKWDFX_FAIL_DISCARD") == 1);
    pause_step = env_number("WKWDFX_PAUSE");
    size = GetEnvironmentVariableA("WKWDFX_PAUSE_DIR", pause_dir, sizeof(pause_dir));
    if (!size || size >= sizeof(pause_dir))
        pause_dir[0] = '\0';
}
#endif

static int usage(void)
{
    printf("Usage: WKWDFX install SOURCE DESTDIR [/FORCE]\n"
           "       WKWDFX install SOURCE DESTDIR /VERSION=1.9 /SOURCE=coinstaller [/OWNER=ID]\n"
           "       WKWDFX install SOURCE DESTDIR /VERSION=1.11 /SOURCE=folder [/OWNER=ID]\n"
           "       WKWDFX /SETUP install SOURCE KITDIR /SOURCE=own [/LOG=FILE]\n"
           "       WKWDFX /SETUP remove /SOURCE=own /DEST=KITDIR [/LOG=FILE]\n"
           "       WKWDFX /SETUP maintain /SOURCE=own /DEST=KITDIR [/LOG=FILE]\n"
           "       WKWDFX /SETUP status /SOURCE=own /DEST=KITDIR [/LOG=FILE]\n"
           "       WKWDFX /SETUP retire9x /DEST=KITDIR\\WKWDF /LOG=FILE\n"
           "       WKWDFX verify DESTDIR\n"
           "       WKWDFX remove [/OWNER=ID /DEST=DESTDIR]\n"
           "       WKWDFX [/SETUP] place NAME SOURCE TARGET /ROOT=KITDIR [/LOG=FILE]\n"
           "       WKWDFX [/SETUP] cleanup /ROOT=KITDIR [/LOG=FILE]\n"
           "       WKWDFX trust PATH...\n"
           "Exit code %d: the recorded installation has a different owner or destination.\n"
           "Exit code %d: a claimed Setup file is in use; its claim is kept.\n"
           "Exit codes %d and %d: the kit's drive keeps no access rights, or somebody other\n"
           "than an administrator may change the kit; %d: trust could not read the volume,\n"
           "an owner, an identity or the rights.\n"
           "Exit code %d: a file replaced with /FORCE has changed since; it is kept for a check by hand.\n"
           "Exit code %d: retire9x is done, but files or settings were kept; the report names them.\n"
           "Exit code %d: retire9x is done, but the folder could not be listed.\n"
           "Windows 95, 98 and Me: install is refused; retire9x, remove and verify remain.\n"
           "Exit code %d: the KMDF route cannot be read, is neither own nor microsoft, is\n"
           "own with no own build installed, or a route change is pending; the proposed build was not selected. What a retry did\n"
           "before that (an interrupted install undone, or its registration completed) is\n"
           "reported by itself.\n"
           "status changes nothing (/LOG writes its report). Exit code 0: installed and checked; %d: absent;\n"
           "%d: an install is unfinished; %d and %d: an upgrade, before and after its commit\n"
           "point; %d: a removal; %d: another owner or kit folder; %d: damaged. remove\n"
           "first undoes or finishes an unfinished install or upgrade; a retry of an\n"
           "unfinished operation that does not fit its phase also ends with %d.\n"
           "On Windows NT 3.1 to 4.0: exit code %d from remove means its detach is complete\n"
           "and flushed and a build the running boot captured stays until a restart;\n"
           "%d: WDMHOST runs without a complete, readable KMDF snapshot (or is neither\n"
           "running nor stopped), nothing was changed; %d from maintain: the new build is\n"
           "selected and the earlier one stays until Windows restarts.\n"
           "Exit code %d from status and every retry: the install gave way to a pending\n"
           "KMDF route that is malformed; HOSTCTL kmdf route repairs it, nothing was written.\n"
           "Exit code %d from install: WDMHOST refused the framework on this computer's\n"
           "processors at this start; nothing was written.\n",
           WKWDFX_OWNERSHIP, WKWDFX_LOCKED, WKWDFX_TRUST_NOACL, WKWDFX_TRUST_OPEN,
           WKWDFX_TRUST_UNCHECKED, WKWDFX_RECOVER, WKWDFX_RETAINED, WKWDFX_UNLISTED, WKWDFX_ROUTE, WKWDFX_STATUS_ABSENT, WKWDFX_STATUS_PENDING_INSTALL,
           WKWDFX_STATUS_PENDING_UPGRADE, WKWDFX_STATUS_PENDING_UPGRADE_AFTER,
           WKWDFX_STATUS_PENDING_REMOVAL,
           WKWDFX_OWNERSHIP, WKWDFX_STATUS_DAMAGED, WKWDFX_STATUS_DAMAGED,
           WKWDFX_LOCKED, WKWDFX_GUARD, WKWDFX_DEFERRED, WKWDFX_STATUS_ROUTE_MALFORMED,
           WKWDFX_PROCESSORS);
    return WKWDFX_USAGE;
}

/* With /SETUP first (DESKTOP Setup's runs only), a source or report named
 * by its name alone is in the helper's own folder (Setup's private folder),
 * not the current folder (the Windows folder). Otherwise, and for a name
 * with a path, the name is taken as it is (the current folder, as always). */
static int setup_names;

static int own_folder_name(char *out, size_t size, const char *name)
{
    DWORD length;
    char *cut;

    if (!setup_names || strchr(name, '\\') || strchr(name, '/') || strchr(name, ':')) {
        if (strlen(name) >= size)
            return 0;
        strcpy(out, name);
        return 1;
    }
    length = GetModuleFileNameA(NULL, out, (DWORD)size);
    if (!length || length >= size || !(cut = strrchr(out, '\\')) ||
        (size_t)(cut - out) + 1 + strlen(name) >= size)
        return 0;
    strcpy(cut + 1, name);
    return 1;
}

int main(int argc, char **argv)
{
    static char report[WKWDFX_PATH], source_path[WKWDFX_PATH];
    const WkwdfxIO io = {NULL, NULL, release_file, NULL};
    WkwdfxPair pair;
    const char *source = NULL, *target = NULL, *owner = "";
    const char *version = NULL, *source_kind = NULL;
    enum WkwdfxSourceKind kind = WKWDFX_PACKAGE;
    int install = 0, force = 0, remove_pair = 0, rc, folder, i;
    DWORD attrs;
    WkwdfxWinStep on_step = NULL;
    HANDLE mutex;
    int claims = 0, has_log;

#ifdef WKWDFX_TEST_STOP
    test_configure();
#endif
    if (argc > 1 && WkwdfxEqual(argv[1], "/SETUP")) {
        setup_names = 1;
        ++argv;
        --argc;
    }
    /* retire9x (record 0180, section 3.1): its report is required. */
    if (setup_names && argc >= 2 && WkwdfxEqual(argv[1], "retire9x")) {
        if (argc != 4 || strnicmp(argv[2], "/DEST=", 6) || !argv[2][6] ||
            strnicmp(argv[3], "/LOG=", 5) || !argv[3][5])
            return usage();
        claims = 6;
    } else if (setup_names && argc >= 4) {
        if (argc >= 5 && WkwdfxEqual(argv[1], "install") && WkwdfxEqual(argv[4], "/SOURCE=own"))
            claims = 3;
        else if ((WkwdfxEqual(argv[1], "remove") || WkwdfxEqual(argv[1], "maintain") ||
                  WkwdfxEqual(argv[1], "status")) &&
                 WkwdfxEqual(argv[2], "/SOURCE=own") &&
                 !strnicmp(argv[3], "/DEST=", 6) && argv[3][6])
            claims = WkwdfxEqual(argv[1], "remove") ? 4 : WkwdfxEqual(argv[1], "maintain") ? 5 : 7;
    }
    has_log = argc > 2 && (claims || WkwdfxEqual(argv[1], "place") ||
                         WkwdfxEqual(argv[1], "cleanup")) &&
              !strnicmp(argv[argc - 1], "/LOG=", 5);
    if ((claims == 3 && argc - has_log != 5) || ((claims == 4 || claims == 5 || claims == 7) && argc - has_log != 4))
        return usage();
    /* /LOG=FILE as the last argument of a Setup command: the report goes to
     * that file, which Setup reads whole (no pipe and no launcher between).
     * The file must be new (Setup names a fresh one for every run), so that
     * no earlier report is taken for this one. */
    if (has_log) {
        HANDLE log = INVALID_HANDLE_VALUE;

        if (own_folder_name(report, sizeof(report), argv[argc - 1] + 5))
            log = CreateFileA(report, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, NULL);
        if (log == INVALID_HANDLE_VALUE)
            return WKWDFX_REPORT;
        if (!SetStdHandle(STD_OUTPUT_HANDLE, log)) {
            CloseHandle(log);
            return WKWDFX_REPORT;
        }
        --argc;
#ifdef WKWDFX_TEST_STOP
        /* The host test's report larger than Setup reads. */
        if (env_number("WKWDFX_TEST_BIGREPORT") == 1) {
            for (i = 0; i < 300; ++i)
                printf("WKWDFX: test filler line %03d of a report larger than Setup reads "
                       "....................\n", i);
        }
#endif
    }
    /* DESKTOP Setup's file claims (design record 0100, section 3). */
    if (argc == 6 && WkwdfxEqual(argv[1], "place") && !strnicmp(argv[5], "/ROOT=", 6))
        claims = 1;
    else if (argc == 3 && WkwdfxEqual(argv[1], "cleanup") && !strnicmp(argv[2], "/ROOT=", 6))
        claims = 2;
    else if (argc >= 3 && WkwdfxEqual(argv[1], "trust")) {
#ifdef WKWDFX_TEST_STOP
        on_step = test_stop;
#endif
        return WkclaimWinTrust(argc - 2, argv + 2, on_step);
    }
    if (claims) {
        OwnWowRevert revert = NULL;
        PVOID previous = NULL;

#ifdef WKWDFX_TEST_STOP
        stop = test_stop_number();
        on_step = test_stop;
#endif
        if (claims == 6 && WkwdfxLaysPair(GetVersion())) {
            printf("WKWDFX retire9x is for Windows 95, 98 and Me only.\n");
            fflush(stdout);
            return WKWDFX_USAGE;
        }
        mutex = WkwdfxWinLock();
        if (!mutex)
            return WKWDFX_WRITE;
        /* Every DLL the own commands use is loaded before WOW64 file system
         * redirection is turned off: with it off, the system folder holds the
         * native (64-bit) DLLs. Inside, only file and registry calls follow. */
        if (claims >= 3 && claims != 6)
            WkclaimWinPrepare();
        if (claims == 6)
            rc = WkwdfxWinRetire9x(argv[2] + 6, on_step);
        else if (claims >= 3 && !own_native_files(&revert, &previous))
            rc = WKWDFX_WRITE;
        else if (claims == 1 && !own_folder_name(source_path, sizeof(source_path), argv[3]))
            rc = WKWDFX_USAGE;
        else if (claims == 1)
            rc = WkclaimWinPlace(argv[2], source_path, argv[4], argv[5] + 6, on_step);
        else if (claims == 2)
            rc = WkclaimWinCleanup(argv[2] + 6, on_step);
        else if (claims == 3) {
            char *name = NULL;

            if (own_folder_name(source_path, sizeof(source_path), "OWN.MET"))
                name = strrchr(source_path, '\\');
            if (name)
                *name = '\0';
            rc = name && WkwdfxEqual(source_path, argv[2])
                 ? WkclaimWinInstallOwn(source_path, argv[3], on_step) : WKWDFX_SOURCE;
        } else if (claims == 5)
            rc = WkclaimWinMaintainOwn(argv[3] + 6, on_step);
        else if (claims == 7)
            rc = WkclaimWinStatusOwn(argv[3] + 6);
        else
            rc = WkclaimWinRemoveOwn(argv[3] + 6, on_step);
        if (revert && !revert(previous))
            rc = WKWDFX_WRITE;
        if (claims == 3 && rc == WKWDFX_SOURCE)
            printf("The own KMDF payload could not be verified for this system.\n");
        if (claims >= 3 && claims <= 5 && rc == WKWDFX_OWNERSHIP)
            printf("The own KMDF destination or registration conflicts with an existing record.\n");
        ReleaseMutex(mutex);
        CloseHandle(mutex);
        fflush(stdout);
        return rc;
    }

    if (argc == 3 && WkwdfxEqual(argv[1], "verify")) {
        source = argv[2];
    } else if (argc >= 2 && WkwdfxEqual(argv[1], "remove")) {
        remove_pair = 1;
        for (i = 2; i < argc; ++i) {
            if (!*owner && !strnicmp(argv[i], "/OWNER=", 7) && argv[i][7])
                owner = argv[i] + 7;
            else if (!target && !strnicmp(argv[i], "/DEST=", 6) && argv[i][6])
                target = argv[i] + 6;
            else
                return usage();
        }
        if ((*owner != '\0') != (target != NULL))
            return usage();
    } else if (argc >= 4 && WkwdfxEqual(argv[1], "install")) {
        /* Record 0180: Microsoft's pair is not laid on Windows 95, 98 and Me;
         * refused in every form before the source is read or anything written. */
        if (!WkwdfxLaysPair(GetVersion())) {
            printf("%s\n", WKWDFX_9X_REFUSAL);
            return WKWDFX_USAGE;
        }
        install = 1;
        force = WkwdfxEqual(argv[2], "/FORCE");
        i = force ? 3 : 2;
        if (argc - i < 2)
            return usage();
        source = argv[i++];
        target = argv[i++];
        for (; i < argc; ++i) {
            if (!force && WkwdfxEqual(argv[i], "/FORCE"))
                force = 1;
            else if (!version && !strnicmp(argv[i], "/VERSION=", 9))
                version = argv[i] + 9;
            else if (!source_kind && !strnicmp(argv[i], "/SOURCE=", 8))
                source_kind = argv[i] + 8;
            else if (!*owner && !strnicmp(argv[i], "/OWNER=", 7) && argv[i][7])
                owner = argv[i] + 7;
            else
                return usage();
        }
        if (version || source_kind || *owner) {
            if (!version || !source_kind)
                return usage();
            if (WkwdfxEqual(version, "1.9") && WkwdfxEqual(source_kind, "coinstaller"))
                kind = WKWDFX_COINSTALLER;
            else if (WkwdfxEqual(version, "1.11") && WkwdfxEqual(source_kind, "folder"))
                kind = WKWDFX_FOLDER_111;
            else
                return usage();
        }
    } else {
        return usage();
    }

#ifdef WKWDFX_TEST_STOP
    stop = test_stop_number();
    on_step = test_stop;
#endif
    mutex = WkwdfxWinLock();
    if (!mutex)
        return WKWDFX_WRITE;

    if (remove_pair) {
        rc = WkwdfxWinRemove(owner, target, on_step);
    } else {
        attrs = GetFileAttributesA(source);
        if (attrs == INVALID_FILE_ATTRIBUTES && strlen(source) + 14 < WKWDFX_PATH) {
            /* A network share root names no attributes of its own: take it
             * for a folder when the loader is there. */
            char probe[WKWDFX_PATH];

            strcpy(probe, source);
            if (probe[0] && probe[strlen(probe) - 1] == '\\')
                probe[strlen(probe) - 1] = '\0';
            strcat(probe, "\\wdfldr.sys");
            if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES)
                attrs = FILE_ATTRIBUTE_DIRECTORY;
        }
        folder = WkwdfxPlainDirectory(attrs);
        if (!version)
            kind = !install || folder ? WKWDFX_FOLDER : WKWDFX_PACKAGE;
        printf("Reading %s.\n", source);
        if (WkwdfxReparseSource(attrs) || (version && folder != (kind == WKWDFX_FOLDER_111)))
            rc = WKWDFX_SOURCE;
        else
            rc = WkwdfxWinReadPair(source, kind, &pair);
        if (rc == WKWDFX_OK) {
            printf("Verified KMDF %u.%u.%u.%u.\n", pair.version.major,
                   pair.version.minor, pair.version.build, pair.version.revision);
            if (install)
                rc = WkwdfxWinInstall(target, &pair, force, owner, on_step);
            WkwdfxFreePair(&io, &pair);
        }
    }
    if (rc == WKWDFX_SOURCE)
        printf("Could not read the framework files or their cabinet. "
               "Unpack wdfldr.sys and wdf01000.sys yourself and use the folder form.\n");
    if (rc == WKWDFX_VERIFY)
        printf("Expected two native x86 PE32 drivers with matching file versions%s%s.\n",
               version ? " for KMDF " : "", version ? version : "");
    if (rc == WKWDFX_REPAIR)
        printf("The NT KMDF registration has no protected ownership record. "
               "Remove the foreign registration through its owning product, or have an administrator "
               "resolve an orphaned registration. Use WKWDFX install to repair a matching registration.\n");
    if (rc == WKWDFX_WRITE)
        printf("Could not complete the KMDF disk or registry changes.\n");
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return rc;
}
