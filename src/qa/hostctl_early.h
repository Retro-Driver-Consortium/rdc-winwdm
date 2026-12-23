/* HOSTCTL's registry for the early-start rules (include/wkhostearly.h,
 * design record 0190). Included by hostctl.c alone. */
#include "../include/wkhostearly.h"
#include "../include/wkhostwait.h"
#include "../include/wkhiveflush.h"

#define EARLY_ORDER_KEY "System\\CurrentControlSet\\Control\\ServiceGroupOrder"
static const char *const earlyPath[2] = { HOST_KEY, HOST_KEY "\\" WK_EARLY_KEY };

static int earlyState(LONG result)
{
    SetLastError(result);
    return result == ERROR_SUCCESS ? WK_EARLY_FOUND : result == ERROR_MORE_DATA ? WK_EARLY_OTHER :
        result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND ? WK_EARLY_ABSENT : WK_EARLY_BAD;
}

/* A value there that this code cannot take over. */
static int earlyOther(void)
{
    SetLastError(ERROR_INVALID_DATA);
    return WK_EARLY_OTHER;
}

/* A value of any type into DATA. */
static int earlyQuery(const char *path, const char *name, DWORD *type, void *data, DWORD *bytes)
{
    HKEY key;
    LONG result = RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &key);
    if (result == ERROR_SUCCESS) {
        result = RegQueryValueEx(key, name, NULL, type, (BYTE *)data, bytes);
        RegCloseKey(key);
    }
    return earlyState(result);
}

static int earlyNumber(void *context, int key, const char *name, unsigned long *value)
{
    DWORD type = 0, bytes = sizeof(*value);
    int state = earlyQuery(earlyPath[key], name, &type, value, &bytes);
    (void)context;
    return state == WK_EARLY_FOUND && (type != REG_DWORD || bytes != sizeof(*value)) ? earlyOther() : state;
}

/* Read as Unicode: the ANSI call turns a letter it does not have into
 * another one, and what goes back has to be what was there. */
static int earlyWide(const char *path, const char *name, int expand, char *value, unsigned capacity)
{
    WCHAR wide[WK_EARLY_TEXT], wideName[32];
    DWORD type = 0, bytes = sizeof(wide), chars, i;
    HKEY key;
    LONG result;
    for (i = 0; name[i] && i < 31; ++i) wideName[i] = (WCHAR)name[i];
    wideName[i] = 0;
    result = RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &key);
    if (result == ERROR_SUCCESS) {
        result = RegQueryValueExW(key, wideName, NULL, &type, (BYTE *)wide, &bytes);
        RegCloseKey(key);
    }
    if (result != ERROR_SUCCESS) return earlyState(result);
    chars = bytes / sizeof(WCHAR);
    if ((type != REG_SZ && !(expand && type == REG_EXPAND_SZ)) || bytes % sizeof(WCHAR) || !chars || chars > capacity || wide[chars - 1]) return earlyOther();
    for (i = 0; i + 1 < chars; ++i) {
        if (wide[i] < ' ' || wide[i] > '~') return earlyOther();
        value[i] = (char)wide[i];
    }
    value[i] = 0;
    return WK_EARLY_FOUND;
}

static int earlyText(void *context, int which, const char *name, char *value, unsigned capacity)
{
    (void)context;
    return earlyWide(earlyPath[which], name, 0, value, capacity);
}

/* The record's key is made when first written, the service's never. */
static int earlyWrite(int which, const char *name, DWORD type, const void *data, DWORD bytes)
{
    HKEY key;
    LONG result = which == WK_EARLY_RECORD ? RegCreateKey(HKEY_LOCAL_MACHINE, earlyPath[which], &key) :
        RegOpenKeyEx(HKEY_LOCAL_MACHINE, earlyPath[which], 0, KEY_SET_VALUE, &key);
    if (result == ERROR_SUCCESS) {
        result = RegSetValueEx(key, name, 0, type, (const BYTE *)data, bytes);
        RegCloseKey(key);
    }
    SetLastError(result);
    return result == ERROR_SUCCESS;
}

static int earlySetNumber(void *context, int key, const char *name, unsigned long value)
{
    (void)context;
    return earlyWrite(key, name, REG_DWORD, &value, sizeof(value));
}

static int earlySetText(void *context, int key, const char *name, const char *value)
{
    (void)context;
    return earlyWrite(key, name, REG_SZ, value, (DWORD)strlen(value) + 1);
}

static int earlyRemove(void *context, int which, const char *name)
{
    HKEY key;
    LONG result = RegOpenKeyEx(HKEY_LOCAL_MACHINE, earlyPath[which], 0, KEY_SET_VALUE, &key);
    (void)context;
    if (result == ERROR_SUCCESS) {
        result = RegDeleteValue(key, name);
        RegCloseKey(key);
    }
    SetLastError(result);
    return result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND;
}

static int earlyFlush(void *context)
{
    HKEY key;
    LONG result = RegOpenKeyEx(HKEY_LOCAL_MACHINE, HOST_KEY, 0, KEY_QUERY_VALUE, &key);
    (void)context;
    if (result == ERROR_SUCCESS) {
        result = WkRegFlushKey(key);
        RegCloseKey(key);
    }
    SetLastError(result);
    return result == ERROR_SUCCESS;
}

static int earlyOrder(void *context, char *list, unsigned capacity)
{
    DWORD type = 0, bytes = capacity - 2;
    (void)context;
    if (earlyQuery(EARLY_ORDER_KEY, "List", &type, list, &bytes) != WK_EARLY_FOUND) return 0;
    if (type != REG_MULTI_SZ) { earlyOther(); return 0; }
    list[bytes] = list[bytes + 1] = 0;
    return 1;
}

/* Setup's second copy of WDMHOST.SYS, in the same folder. */
#define HC_HOST_SIDE "RDCWDMH.SYS"

/* 1 when the service's host knows what has to wait, 0 when it is an earlier
 * one or another file than the kit's, -1 when it cannot be read. */
static int earlyHost(void *context)
{
    /* The second is the copy a Setup that was cut left the service on, while
     * it replaced the file of a host with Start 0 (record 0177, section 6.3). */
    static const char *const kits[] = { "\\SystemRoot\\System32\\drivers\\WDMHOST.SYS",
        "\\SystemRoot\\System32\\drivers\\" HC_HOST_SIDE };
    char image[WK_EARLY_TEXT];
    int state;
    static const char text[] = WK_EARLY_WAITS;
    static BYTE data[4096 + sizeof(text)];
    char path[MAX_PATH];
    DWORD got, folder, kept = 0, i, all = sizeof(text) - 1;
    int found = 0;
    HANDLE file;
    (void)context;
    /* No ImagePath: NT loads the file of the service's name from there. */
    state = earlyWide(HOST_KEY, "ImagePath", 1, image, sizeof(image));
    if (state == WK_EARLY_OTHER) return 0;
    if (state == WK_EARLY_BAD) return -1;
    if (state == WK_EARLY_ABSENT) strcpy(image, kits[0]);
    got = GetSystemDirectory(path, MAX_PATH - 24);
    if (!got || got >= MAX_PATH - 24) return -1;        /* or the size it needs */
    folder = got;
    for (i = 0; i < 2; ++i) {
        strcpy(path + folder, kits[i] + 20);            /* from \drivers on */
        if (!stricmp(image, kits[i]) || !stricmp(image, kits[i] + 12) || !stricmp(image, path) ||
            (!strncmp(image, "\\??\\", 4) && !stricmp(image + 4, path))) break;
    }
    if (i == 2) return 0;
    file = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return -1;
    for (;;) {
        if (!ReadFile(file, data + kept, 4096, &got, NULL)) { found = -1; break; }
        if (!got) break;
        got += kept;
        for (i = 0; !found && i + all <= got; ++i) if (!memcmp(data + i, text, all)) found = 1;
        if (found) break;
        kept = got < all - 1 ? got : all - 1;
        memmove(data, data + got - kept, kept);
    }
    i = GetLastError();
    CloseHandle(file);
    SetLastError(i);
    return found;
}

static const WK_EARLY_OPS earlyOps = {
    NULL, earlyNumber, earlyText, earlySetNumber, earlySetText, earlyRemove,
    earlyFlush, earlyOrder, earlyHost
};

#define EARLY_UNFINISHED_TEXT "An earlier change of early start did not finish. Run HOSTCTL early on or HOSTCTL " \
    "early off to finish it.\n"
#define EARLY_HELD_TEXT "Windows starts from a USB disk through WDMHOST (Start 0), so its start settings were left " \
    "as they are.\nTurn USB boot off first.\n"

/* One change of the host's start at a time. A Setup that turns USB boot on
 * or off holds the same mutex around its reads and writes (record 0190). */
#define EARLY_MUTEX "RDC-WDMHOST-Start"
static HANDLE earlyLock(void)
{
    HANDLE lock = CreateMutex(NULL, FALSE, EARLY_MUTEX);
    DWORD wait = lock ? WaitForSingleObject(lock, 60000) : WAIT_FAILED;
    if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) return lock;
    if (lock) CloseHandle(lock);
    printf("Another program is changing how WDMHOST starts; nothing was changed.\n");
    return NULL;
}

static void earlyUnlock(HANDLE lock)
{
    ReleaseMutex(lock);
    CloseHandle(lock);
}

#define EARLY_OLD_TEXT "The WDMHOST.SYS that the service loads is not this kit's, so early start was not set. " \
    "Run this kit's Setup.\n"

/* 1 while the PC starts from USB, 0 when not or with no host service, -1
 * when that cannot be read. */
static int earlyHeld(void)
{
    unsigned long start;
    WK_EARLY_RESULT result = WkEarlyStart(&earlyOps, &start);
    return result == WK_EARLY_HELD ? 1 : result == WK_EARLY_DONE || result == WK_EARLY_NO_HOST ? 0 : -1;
}

/* What one of the kit's own calls says: host register, install, early auto. */
static void earlySay(WK_EARLY_RESULT result, int changed)
{
    if (result == WK_EARLY_DONE && changed)
        printf("WDMHOST and its drivers now start with Windows, before the keyboard and pointer class drivers "
               "(HOSTCTL early off undoes it).\n");
    else if (result == WK_EARLY_KEPT)
        printf("WDMHOST keeps the start settings chosen for it (HOSTCTL early on changes them).\n");
    else if (result == WK_EARLY_USER_OFF) printf("Early start was turned off with HOSTCTL early off and stays off.\n");
    else if (result == WK_EARLY_HELD) printf(EARLY_HELD_TEXT);
    else if (result == WK_EARLY_OLD_HOST) printf(EARLY_OLD_TEXT);
    else if (result == WK_EARLY_FAILED || result == WK_EARLY_NO_ORDER)
        printf("Early start could not be set. Run HOSTCTL early on.\n");
}

/* For a command that made the service or puts a driver in it, with the lock
 * held. Its own work stands whatever this answers. */
static void earlyAutomatic(void)
{
    int changed = 0;
    WK_EARLY_RESULT result = WkEarlyOn(&earlyOps, 1, &changed);
    earlySay(result, changed);
}

/* HOSTCTL early [on|off]: exit 0 as asked, 1 failed (run it again), 2
 * refused, 3 left alone because the PC starts from USB. The kit's Setup and
 * Uninstall use early auto and early restore, with the same exits; what the
 * user chose and no service at all are 0 for them. */
static int earlyCommand(int argc, char **argv)
{
    static const char *const words[] = { "on", "off", "auto", "restore" };
    enum { ON, OFF, AUTOMATIC, RESTORE, SHOW };
    unsigned long start;
    WK_EARLY_RESULT result;
    unsigned long off;
    int what = SHOW, changed = 0;
    if (argc > 2) for (what = ON; what < SHOW && stricmp(argv[2], words[what]); ++what) ;
    if (argc > 3 || (argc > 2 && what == SHOW)) {
        printf("usage: HOSTCTL early [on|off]\n");
        return 2;
    }
    if (!HcHostDriversApply(GetVersion())) {
        printf("early: the WDM driver host runs on NT 3.1 to 4.0 only; nothing was changed.\n");
        return 2;
    }
    if (what == SHOW) {
        result = WkEarlyStart(&earlyOps, &start);
        if (result == WK_EARLY_DONE) {
            int unfinished = WkEarlyUnfinished(&earlyOps);
            if (unfinished > 0) {
                printf(EARLY_UNFINISHED_TEXT);
                return 1;
            }
            changed = unfinished < 0 ? -1 : WkEarlyApplied(&earlyOps);
            if (changed >= 0 && WkEarlyRecord(&earlyOps, "UserOff", &off)) {
                printf("Early start is %s.%s\n", changed ? "on" : "off",
                       !changed && off ? " Setup leaves it off (HOSTCTL early on turns it on)." : "");
                return 0;
            }
            result = WK_EARLY_FAILED;
        }
    } else if (what == ON || what == AUTOMATIC) result = WkEarlyOn(&earlyOps, what == AUTOMATIC, &changed);
    else result = WkEarlyOff(&earlyOps, what == OFF, &changed);
    if (what == AUTOMATIC || what == RESTORE) {
        if (what == AUTOMATIC) earlySay(result, changed);
        return result == WK_EARLY_FAILED ? 1 : result == WK_EARLY_NO_ORDER || result == WK_EARLY_OLD_HOST ? 2 : result == WK_EARLY_HELD ? 3 : 0;
    }
    switch (result) {
    case WK_EARLY_DONE:
        printf("Early start is %s.%s\n", what == ON ? "on" : "off", changed ? " Restart Windows." : "");
        return 0;
    case WK_EARLY_KEPT:
        if (what == ON) {
            printf("early: WDMHOST's Group or Tag has a value that could not be put back later; nothing was changed.\n");
            return 2;
        }
        printf("A start setting of WDMHOST that somebody else chose was kept; early start is %s.\n",
               WkEarlyApplied(&earlyOps) == 1 ? "on" : "off");
        return 0;
    case WK_EARLY_HELD: printf(EARLY_HELD_TEXT); return 3;
    case WK_EARLY_NO_HOST: printf("early: there is no WDMHOST service with a Start value.\n"); return 2;
    case WK_EARLY_DISABLED: printf("early: the WDMHOST service is disabled (Start 4); nothing was changed.\n"); return 2;
    case WK_EARLY_OLD_HOST: printf(EARLY_OLD_TEXT); return 2;
    case WK_EARLY_NO_ORDER:
        printf("early: this system's ServiceGroupOrder does not list \"" WK_EARLY_GROUP "\" before the keyboard and "
               "pointer classes; nothing was changed.\n");
        return 2;
    default: break;
    }
    printf("early: the registry could not be read or written, error %lu. Run the command again.\n", GetLastError());
    return 1;
}
