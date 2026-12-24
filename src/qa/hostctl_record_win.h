/* hostctl_record.h over Windows: its disk, the driver host, the locks and
 * the two commands (design record 0197). Included by hostctl.c alone.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

static int recCommit(void) { return WkCommitSystemHive() == ERROR_SUCCESS; }

/* 1 the whole file read. */
static int recHashOpen(HANDLE file, unsigned long *size, char *hash)
{
    static const char digits[] = "0123456789abcdef";
    static BYTE data[16384];
    unsigned char digest[32];
    WK_SHA256 sum;
    DWORD got = 0;
    int i, read = 1;
    *size = 0;
    WkSha256Start(&sum);
    while ((read = ReadFile(file, data, sizeof(data), &got, NULL) != 0) != 0 && got) {
        WkSha256Add(&sum, data, got);
        *size += got;
    }
    if (!read) return 0;
    WkSha256End(&sum, digest);
    for (i = 0; i < 32; ++i) {
        hash[2 * i] = digits[digest[i] >> 4];
        hash[2 * i + 1] = digits[digest[i] & 15];
    }
    hash[64] = 0;
    return 1;
}

static int recHashDisk(const char *path, unsigned long *size, char *hash)
{
    HANDLE file = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD error;
    int read;
    if (file == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 0 : -1;
    }
    read = recHashOpen(file, size, hash);
    CloseHandle(file);
    return read ? 1 : -1;
}

static const HcFiles recDisk = {NULL, dataMakeTemp, diskExists, dataCopyWhole, dataMoveNew, diskWritable, diskRemove};

static int recPlaceDisk(const char *drivers, const char *from, const char *to)
{
    char stray[HC_PATH_CAP];
    int placed;
    dataError = 0;
    placed = HcPlaceFile(&recDisk, drivers, from, to, stray);
    SetLastError(dataError);
    return placed == HC_PLACED ? 1 : placed == HC_PRESENT ? 0 : -1;
}

/* The file is read and deleted through one handle, which lets nobody put
 * another under the name in between. This is what DeleteFile does with a
 * handle of its own. Install places no read-only file, so one that is read-only
 * was changed since: it is left as it is, attributes too, and told. */
static int recDeleteDisk(const char *path, const char *hash)
{
    typedef LONG (WINAPI *SET)(HANDLE, void *, void *, ULONG, ULONG);
    SET set = (SET)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtSetInformationFile");
    HANDLE file = CreateFile(path, GENERIC_READ | DELETE, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ULONG status[2];
    BYTE gone = 1;
    unsigned long size;
    char now[REC_HASH];
    int result = -1;
    if (file == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? 1 : -1;
    if (set && recHashOpen(file, &size, now)) {
        if (strcmp(now, hash)) result = 0;
        else if (set(file, status, &gone, sizeof(gone), 13) >= 0) result = 1;      /* FileDispositionInformation */
    }
    CloseHandle(file);
    return result;
}

static int recNamesDisk(const char *path, char *whole, char *alias)
{
    WIN32_FIND_DATA found;
    HANDLE h = FindFirstFile(path, &found);
    *whole = *alias = 0;
    if (h == INVALID_HANDLE_VALUE) return 0;
    FindClose(h);
    strcpy(whole, found.cFileName);
    strcpy(alias, found.cAlternateFileName);
    return 1;
}

static int recFlushDisk(const char *drivers)
{
    char volume[] = "\\\\.\\X:";
    HANDLE h;
    BOOL flushed;
    volume[4] = drivers[0];
    h = CreateFile(volume, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    flushed = FlushFileBuffers(h);
    CloseHandle(h);
    return flushed != 0;
}

static int recStreamDisk(const char *driverFile)
{
    char drivers[MAX_PATH], here[MAX_PATH], stray[HC_PATH_CAP];
    int result;
    result = fileImportScan(driverFile, "stream.sys");
    if (result != 1) return !result;                    /* one that cannot be read may need it */
    if (!driversFolder(drivers) || !GetModuleFileName(NULL, here, MAX_PATH) || !strrchr(here, '\\')) return 0;
    *strrchr(here, '\\') = 0;
    dataError = 0;
    result = HcPlaceLibrary(&recDisk, drivers, here, HC_STREAM_NAME, stray);
    SetLastError(dataError);
    return result == HC_PLACED || result == HC_PRESENT;
}

/* The kit's own host with a service that is not turned off, or none at all. */
static const char *recHostLook(const char *drivers, int *there)
{
    char here[MAX_PATH], kit[HC_PATH_CAP], image[HC_PATH_CAP];
    void *scm;
    unsigned long start;
    int service, held;
    *there = 0;
    if (!hostOpen(NULL, &scm)) return GetLastError() == ERROR_ACCESS_DENIED ? "rights" : "write";
    service = hostPresent(NULL, scm);
    hostClose(NULL, scm);
    if (service < 0) return "write";
    if (!service) return NULL;
    *there = 1;
    held = earlyHeld();
    if (earlyNumber(NULL, WK_EARLY_SERVICE, "Start", &start) == WK_EARLY_FOUND && start == 4) return "hostoff";
    if (held) return held == 1 ? "usb" : "write";
    if (!GetModuleFileName(NULL, here, MAX_PATH) || !strrchr(here, '\\')) return "write";
    *strrchr(here, '\\') = 0;
    /* The service may name another file than the one that lies there. */
    if (earlyHost(NULL) != 1) return "hostother";
    if (!hcJoin(kit, here, HC_HOST_NAME) || !hcJoin(image, drivers, HC_HOST_NAME) || !sameDiskFile(kit, image)) return "hostother";
    return NULL;
}

/* The service as HOSTCTL host register makes it. Each step keeps what is
 * there, so that a run after a cut goes through all of them again. */
static int recHostMake(const char *drivers)
{
    char here[MAX_PATH];
    int result, changed = 0;
    WK_EARLY_RESULT early;
    if (!GetModuleFileName(NULL, here, MAX_PATH) || !strrchr(here, '\\')) return 0;
    *strrchr(here, '\\') = 0;
    result = HcHostRegister(&hostOps, drivers, here);
    if (result == HC_HOST_FAILED || !applySetupLevels(drivers) || !applySetupAudio()) return 0;
    early = WkEarlyOn(&earlyOps, 1, &changed);
    earlySay(early, changed);
    /* With NO_ORDER its driver would run now and not after the restart. */
    return early != WK_EARLY_FAILED && early != WK_EARLY_NO_ORDER;
}

/* The sound programs' DLL is refreshed by Setup. One that differs and that
 * programs use is left: putting another in its place is not one step. So is
 * one that is not of RDC WinWDM. */
static int recWaveKit(void)
{
    char here[MAX_PATH], kit[HC_PATH_CAP], system[MAX_PATH], there[HC_PATH_CAP];
    if (!GetModuleFileName(NULL, here, MAX_PATH) || !strrchr(here, '\\') || !GetSystemDirectory(system, MAX_PATH)) return 0;
    *strrchr(here, '\\') = 0;
    if (!hcJoin(kit, here, "WDMWAVE.DLL") || !hcJoin(there, system, "WDMWAVE.DLL")) return 0;
    if (GetFileAttributes(there) == 0xFFFFFFFF) return GetLastError() == ERROR_FILE_NOT_FOUND;
    return sameDiskFile(kit, there) ||
           (ourWave(there) && !winmmThere(NULL, HC_WINMM_WAVE) && !winmmThere(NULL, HC_WINMM_MIDI));
}

/* A driver that was just put in: a host that runs reads its list only when
 * it starts, and since it starts with Windows that is the usual case. */
static void recStart(const char *name, RECRESULT *q)
{
    char path[sizeof(HOST_KEY) + 256];
    HANDLE host = openHost(GENERIC_READ);
    HKEY key;
    DWORD type, value = 1, bytes = sizeof(value);
    if (host != INVALID_HANDLE_VALUE) {
        CloseHandle(host);
        q->State = "restart";
        return;
    }
    if (startHost()) {
        q->State = "notstarted";
        q->Error = GetLastError();
        return;
    }
    q->State = "notstarted";
    sprintf(path, HOST_KEY "\\Drivers\\%s", name);
    if (RegOpenKey(HKEY_LOCAL_MACHINE, path, &key) != ERROR_SUCCESS) return;
    if (RegQueryValueEx(key, "HostStatus", NULL, &type, (BYTE *)&value, &bytes) == ERROR_SUCCESS && type == REG_DWORD) {
        if (!value) q->State = "running";
        else if (value == 0xC000000EUL) q->State = "nodevice";     /* STATUS_NO_SUCH_DEVICE */
        else q->Error = value;
    }
    RegCloseKey(key);
}

/* NAME.SY_ beside the file that is asked for: Windows' own LZ32 unpacks it
 * there. The folder is the prepared one, never the vendor's. */
static void recUnpack(const char *full)
{
    INT (WINAPI *init)(INT);
    LONG (WINAPI *copy)(INT, INT);
    void (WINAPI *lzClose)(INT);
    char packed[MAX_PATH], folder[MAX_PATH], target[HC_PATH_CAP];      /* whole first, in a new file with a name of its own */
    HMODULE lz;
    HANDLE in, out;
    INT from;
    LONG done = -1;
    size_t n = strlen(full);
    if (!n || n >= sizeof(packed) || !strrchr(full, '\\') || diskExists(NULL, full)) return;
    strcpy(packed, full);
    strcpy(folder, full);
    *strrchr(folder, '\\') = 0;
    packed[n - 1] = '_';
    if (!diskExists(NULL, packed) || (lz = LoadLibrary("LZ32.DLL")) == NULL) return;
    init = (INT (WINAPI *)(INT))GetProcAddress(lz, "LZInit");
    copy = (LONG (WINAPI *)(INT, INT))GetProcAddress(lz, "LZCopy");
    lzClose = (void (WINAPI *)(INT))GetProcAddress(lz, "LZClose");
    in = CreateFile(packed, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (init && copy && lzClose && in != INVALID_HANDLE_VALUE && diskMakeTemp(NULL, folder, target)) {
        out = CreateFile(target, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (out != INVALID_HANDLE_VALUE) {
            /* The handle itself when the file is not packed; LZClose closes it too. */
            from = init((INT)in);
            if (from >= 0) {
                done = copy(from, (INT)out);
                lzClose(from);
                in = INVALID_HANDLE_VALUE;
            }
            CloseHandle(out);
        }
        if (done < 0 || !MoveFile(target, full)) DeleteFile(target);
    }
    if (in != INVALID_HANDLE_VALUE) CloseHandle(in);
    FreeLibrary(lz);
}

/* The answer, in memory first: it goes to the screen and to the caller's
 * file, whose handle is never let go. The lists' limits keep it within. */
static char recAnswer[16384];

static void recAdd(const char *format, const char *text)
{
    size_t used = strlen(recAnswer);
    if (used + strlen(format) + strlen(text) < sizeof(recAnswer)) sprintf(recAnswer + used, format, text);
}

static void recLines(const char *word, const char *list)
{
    char line[300];
    const char *end;
    for (; *list; list = end + 1) {
        end = strchr(list, '\n');
        if (!end) return;
        if (end - list >= (int)sizeof(line)) continue;
        memcpy(line, list, end - list);
        line[end - list] = 0;
        recAdd(word, line);
    }
}

static void recTell(const RECRESULT *q)
{
    char other[MAX_PATH];
    recAnswer[0] = 0;
    recAdd("outcome=%s\n", q->Outcome ? q->Outcome : "unfinished");
    if (q->Reason) recAdd("reason=%s\n", q->Reason);
    if (q->Name[0]) recAdd("name=%s\n", q->Name);
    if (q->Error) { sprintf(other, "%lu", q->Error); recAdd("error=%s\n", other); }
    if (q->State) recAdd("state=%s\n", q->State);
    if (q->Sound) {
        recAdd("sound=%s\n", q->Sound);
        if (!strcmp(q->Sound, "left")) {
            GetPrivateProfileString("Drivers32", "wave", "", other, sizeof(other), "system.ini");
            recAdd("other=%s\n", other);
        }
    }
    recLines("kept=%s\n", q->Kept);
    recLines("left=%s\n", q->Left);
    recLines("missing=%s\n", q->Missing);
    recLines("elsewhere=%s\n", q->Elsewhere);
}

/* HOSTCTL install NAME SYSFILE /inf INF ... /record [/title TEXT] [/result FILE]
 * HOSTCTL remove NAME /files [/foreign] [/result FILE]    /foreign: one without a record, and only that
 * Exit 0 done, 3 done but no sound for Windows programs, 2 nothing was
 * changed, 1 anything else. The locks are held until the last commit. */
static int recCommand(int argc, char **argv)
{
    static RECRESULT q;
    static char multi[32768], drivers[MAX_PATH], full[MAX_PATH];
    static INFHELD held;
    const char *title = argv[2], *file = NULL;
    char *line[64], *base = NULL;
    HANDLE kit = NULL, start = NULL, names = NULL;
    HANDLE told = INVALID_HANDLE_VALUE;
    IDLIST ids;
    unsigned long quirks = 0;
    int i, n = 0, isInstall = !stricmp(argv[1], "install"), holding = 0, foreign = 0;
    DWORD length, got;
    int lost = 0;       /* the caller has no answer: never "done" */

    memset(&q, 0, sizeof(q));
    for (i = 0; i < argc && n < (int)(sizeof(line) / sizeof(line[0])); ++i) {
        if (i > 2 && i + 1 < argc && !stricmp(argv[i], "/title")) title = argv[++i];
        else if (i > 2 && i + 1 < argc && !stricmp(argv[i], "/result")) file = argv[++i];
        else if (i > 2 && (!stricmp(argv[i], "/record") || !stricmp(argv[i], "/files"))) continue;
        else if (i > 2 && !isInstall && !stricmp(argv[i], "/foreign")) foreign = 1;
        else line[n++] = argv[i];
    }
    if (i < argc || !recValid(argv[2]) || (isInstall ? n < 4 : n != 3)) {
        recSay(&q, "refused", "words", NULL, 0);
        goto tell;
    }
    /* A new file, made before anything is changed: never one that is there. */
    if (file) {
        told = CreateFile(file, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (told == INVALID_HANDLE_VALUE) { file = NULL; recSay(&q, "refused", "words", NULL, GetLastError()); goto tell; }
    }
    if (!HcHostDriversApply(GetVersion())) { recSay(&q, "refused", "system", NULL, 0); goto tell; }
    /* Setup and Uninstall look for this name; held by nobody else, it keeps
     * them out until the end of this process. */
    SetLastError(0);
    kit = CreateMutex(NULL, FALSE, "WINWDM-Kit-Setup");
    if (!kit || GetLastError() == ERROR_ALREADY_EXISTS) { recSay(&q, "refused", "setup", NULL, 0); goto tell; }
    if ((start = earlyLock()) == NULL || (names = templatesLock(argv[1])) == NULL) {
        recSay(&q, "refused", "busy", NULL, 0);
        goto tell;
    }
    if (!driversFolder(drivers)) { recSay(&q, "refused", "write", NULL, GetLastError()); goto tell; }
    if (!isInstall) recRemove(argv[2], drivers, foreign, &q);
    else {
        length = GetFullPathName(line[3], MAX_PATH, full, &base);
        if (!length || length >= MAX_PATH || !base || !*base) { recSay(&q, "refused", "missing", line[3], 0); goto tell; }
        recUnpack(full);
        multi[0] = multi[1] = 0;
        ids.multi = multi;
        ids.used = 0;
        ids.capacity = sizeof(multi);
        if (infHoldArgs(n, line, HOST_KEY "\\Drivers\\", &held, &ids, &quirks)) {
            recSay(&q, "refused", "inf", NULL, 0);
            goto tell;
        }
        holding = 1;
        if (!held.noWinmm && infHeldMedia(&held) && !recWaveKit()) { recSay(&q, "refused", "hostother", NULL, 0); goto tell; }
        waveKeep = 1;           /* and once more under the lock on the entries */
        recInstall(argv[2], title, full, drivers, &held, &ids, quirks, &q);
        if (!strcmp(q.Outcome, "done")) recStart(argv[2], &q);
    }
tell:
    if (holding) infRelease(&held);
    recTell(&q);
    printf("%s", recAnswer);
    if (told != INVALID_HANDLE_VALUE) {
        length = (DWORD)strlen(recAnswer);
        i = WriteFile(told, recAnswer, length, &got, NULL) && got == length;
        if (!CloseHandle(told)) i = 0;
        if (!i) lost = 1;
    }
    if (names) templatesUnlock(names);
    if (start) earlyUnlock(start);
    if (kit) CloseHandle(kit);
    if (lost) return 1;
    if (!strcmp(q.Outcome, "refused")) return 2;
    if (strcmp(q.Outcome, "done")) return 1;
    return q.Sound && strcmp(q.Sound, "connected") ? HC_INSTALL_NO_SOUND : 0;
}

/* Not between the sound entries and the last write of a /record. */
static int winmmRemoveLocked(void)
{
    HANDLE names;
    int result;
    if (!HcHostDriversApply(GetVersion())) return winmmRemove();
    names = templatesLock("winmm");
    if (!names) return 2;
    result = winmmRemove();
    templatesUnlock(names);
    return result;
}

static int recAsked(int argc, char **argv)
{
    int i;
    if (argc < 4 || (stricmp(argv[1], "install") && stricmp(argv[1], "remove"))) return 0;
    for (i = 3; i < argc; ++i)
        if (!stricmp(argv[i], stricmp(argv[1], "install") ? "/files" : "/record")) return 1;
    return 0;
}

/* HOSTCTL winmm take WAVE: the user said that the new sound driver is to have NT
 * 3.1's one wave entry. It is the automatic step's from then on, so that
 * the last driver's removal puts the other one back. */
static int winmmTake(const char *wanted)
{
    if (!recWaveKit()) return 1;
    waveKeep = winmmForce = 1;
    winmmWanted = wanted;
    return winmmAuto();
}
