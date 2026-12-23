/* HOSTCTL early (qa/hostctl_early.h) over a small registry with the Win32
 * calls' types, sizes and error codes: what is written, the exit codes and
 * the failures. The rules themselves are held by hostearly_test.c. */
#include <stdio.h>
#include <string.h>
#include <strings.h>

/* Windows' long has 32 bits. */
#define long int
#pragma GCC diagnostic ignored "-Wformat"
typedef unsigned long DWORD;
typedef long LONG;
typedef unsigned char BYTE;
typedef unsigned short WCHAR;
typedef struct Node *HKEY;
typedef void *HANDLE;
#define HKEY_LOCAL_MACHINE ((HKEY)0)
#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_DWORD 4
#define REG_MULTI_SZ 7
#define KEY_QUERY_VALUE 1
#define KEY_SET_VALUE 2
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define ERROR_INVALID_DATA 13
#define ERROR_MORE_DATA 234
#define ERROR_NO_MORE_ITEMS 259
#define WAIT_OBJECT_0 0
#define WAIT_ABANDONED 128
#define WAIT_TIMEOUT 258
#define WAIT_FAILED 0xFFFFFFFFul
#define FALSE 0
#define MAX_PATH 260
#define GENERIC_READ 0x80000000u
#define FILE_SHARE_READ 1
#define OPEN_EXISTING 3
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#define HOST_KEY "System\\CurrentControlSet\\Services\\WDMHOST"

typedef struct { char name[64]; DWORD type, bytes; BYTE data[512]; } Entry;
typedef struct Node { char path[128]; int exists, count; Entry entry[16]; } Node;
static Node keys[3] = { { .path = HOST_KEY }, { .path = HOST_KEY "\\EarlyStart" },
    { .path = "System\\CurrentControlSet\\Control\\ServiceGroupOrder" } };
static DWORD lastError, version, waited;
static int denied, flushFails, flushes, opened, locks;      /* denied: every write is refused */
static char said[4096];
static unsigned char image[20000];                          /* WDMHOST.SYS */
static const char *imageFile = "WDMHOST.SYS";               /* or Setup's second copy of it */
static DWORD imageBytes, imageAt, imageFails, files;

static void SetLastError(DWORD error) { lastError = error; }
static DWORD GetLastError(void) { return lastError; }
static DWORD GetVersion(void) { return version; }
static HANDLE CreateMutex(void *security, int owned, const char *name)
{ (void)security; (void)owned; (void)name; ++locks; return &locks; }
static DWORD WaitForSingleObject(HANDLE h, DWORD ms) { (void)h; (void)ms; return waited; }
static int ReleaseMutex(HANDLE h) { (void)h; return 1; }
static int CloseHandle(HANDLE h) { (void)h; --locks; return 1; }

static DWORD GetSystemDirectory(char *path, DWORD capacity)
{ (void)capacity; strcpy(path, "C:\\WINNT\\system32"); return (DWORD)strlen(path); }
static HANDLE CreateFile(const char *path, DWORD access, DWORD share, void *security, DWORD how, DWORD flags, HANDLE like)
{
    (void)access; (void)share; (void)security; (void)how; (void)flags; (void)like;
    if (strncmp(path, "C:\\WINNT\\system32\\drivers\\", 26) || strcmp(path + 26, imageFile) || !imageBytes) {
        lastError = ERROR_FILE_NOT_FOUND;
        return INVALID_HANDLE_VALUE;
    }
    ++files;
    ++locks;                                                /* CloseHandle counts both */
    imageAt = 0;
    return &image;
}
static int ReadFile(HANDLE file, void *data, DWORD bytes, DWORD *got, void *overlapped)
{
    (void)file; (void)overlapped;
    if (imageFails) { lastError = ERROR_ACCESS_DENIED; return 0; }
    *got = bytes < imageBytes - imageAt ? bytes : imageBytes - imageAt;
    memcpy(data, image + imageAt, *got);
    imageAt += *got;
    return 1;
}

static LONG RegOpenKeyEx(HKEY root, const char *path, DWORD options, DWORD access, HKEY *key)
{
    unsigned i;
    (void)root; (void)options;
    for (i = 0; i < 3; ++i) if (!strcasecmp(keys[i].path, path) && keys[i].exists) {
        if (denied && access & KEY_SET_VALUE) return ERROR_ACCESS_DENIED;
        *key = &keys[i];
        ++opened;
        return ERROR_SUCCESS;
    }
    return ERROR_FILE_NOT_FOUND;
}

static LONG RegCreateKey(HKEY root, const char *path, HKEY *key)
{
    unsigned i;
    if (denied) return ERROR_ACCESS_DENIED;
    for (i = 0; i < 3; ++i) if (!strcasecmp(keys[i].path, path)) keys[i].exists = 1;
    return RegOpenKeyEx(root, path, 0, KEY_SET_VALUE, key);
}

static LONG RegCloseKey(HKEY key) { (void)key; --opened; return ERROR_SUCCESS; }
static LONG RegFlushKey(HKEY key) { (void)key; ++flushes; return flushFails ? 1016 : ERROR_SUCCESS; }

static Entry *find(Node *key, const char *name)
{
    int i;
    for (i = 0; i < key->count; ++i) if (!strcasecmp(key->entry[i].name, name)) return &key->entry[i];
    return NULL;
}

static LONG RegQueryValueEx(HKEY key, const char *name, void *reserved, DWORD *type, BYTE *data, DWORD *bytes)
{
    Entry *e = find(key, name);
    DWORD room = *bytes;
    (void)reserved;
    if (!e) return ERROR_FILE_NOT_FOUND;
    *type = e->type;
    *bytes = e->bytes;
    if (room < e->bytes) return ERROR_MORE_DATA;
    memcpy(data, e->data, e->bytes);
    return ERROR_SUCCESS;
}

/* The registry holds Unicode; a byte of an entry is one of its letters. */
static LONG RegQueryValueExW(HKEY key, const WCHAR *name, void *reserved, DWORD *type, BYTE *data, DWORD *bytes)
{
    char narrow[64];
    WCHAR *wide = (WCHAR *)data;
    Entry *e;
    DWORD i, room = *bytes;
    (void)reserved;
    for (i = 0; name[i]; ++i) narrow[i] = (char)name[i];
    narrow[i] = 0;
    if (!(e = find(key, narrow))) return ERROR_FILE_NOT_FOUND;
    *type = e->type;
    *bytes = e->bytes * 2;
    if (room < *bytes) return ERROR_MORE_DATA;
    for (i = 0; i < e->bytes; ++i) wide[i] = e->data[i];
    return ERROR_SUCCESS;
}

static LONG RegSetValueEx(HKEY key, const char *name, DWORD reserved, DWORD type, const BYTE *data, DWORD bytes)
{
    Entry *e = find(key, name);
    (void)reserved;
    if (!e) { e = &key->entry[key->count++]; strcpy(e->name, name); }
    e->type = type;
    e->bytes = bytes;
    memcpy(e->data, data, bytes);
    return ERROR_SUCCESS;
}

static LONG RegDeleteValue(HKEY key, const char *name)
{
    Entry *e = find(key, name);
    if (!e) return ERROR_FILE_NOT_FOUND;
    *e = key->entry[--key->count];
    return ERROR_SUCCESS;
}

#define stricmp strcasecmp
static int HcHostDriversApply(DWORD v) { return (v & 0xff) < 5; }
#define printf(...) snprintf(said + strlen(said), sizeof(said) - strlen(said), __VA_ARGS__)
#include "hostctl_early.h"
#undef printf

static int checks, failures;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

static void set(int key, const char *name, DWORD type, const void *data, DWORD bytes)
{ RegSetValueEx(&keys[key], name, 0, type, data, bytes); }
static void number(const char *name, DWORD value) { set(0, name, REG_DWORD, &value, 4); }

static void fresh(DWORD start)
{
    static const char list[] = "Base\0Pointer Port\0Keyboard Port\0Pointer Class\0Keyboard Class\0";
    int i;
    for (i = 0; i < 3; ++i) keys[i].exists = keys[i].count = 0;
    keys[0].exists = keys[2].exists = 1;
    version = 0x05650004;
    denied = flushFails = flushes = 0;
    waited = WAIT_OBJECT_0;
    number("Start", start);
    number("Type", 1);
    set(2, "List", REG_MULTI_SZ, list, sizeof(list));
}

/* The host's text at AT; none when AT is too far. */
static void hostImage(DWORD at)
{
    static const char text[] = "waits until Windows has given the drive letters";
    memset(image, 'w', sizeof(image));
    imageBytes = sizeof(image);
    imageFails = 0;
    if (at + sizeof(text) <= sizeof(image)) memcpy(image + at, text, sizeof(text) - 1);
}

static int early(const char *what)
{
    char *argv[4] = { "HOSTCTL", "early", (char *)what, NULL };
    int result;
    said[0] = 0;
    lastError = 0;
    result = earlyCommand(what ? 3 : 2, argv);
    CHECK(!opened && !locks);       /* every key and file opened is closed */
    return result;
}

static int is(int key, const char *name, DWORD type, const void *data, DWORD bytes)
{
    Entry *e = find(&keys[key], name);
    return e && e->type == type && e->bytes == bytes && !memcmp(e->data, data, bytes);
}
static int isNumber(int key, const char *name, DWORD value) { return is(key, name, REG_DWORD, &value, 4); }
static int isEarly(void) { return isNumber(0, "Start", 1) && is(0, "Group", REG_SZ, "Keyboard Port", 14) && !find(&keys[0], "Tag"); }

int main(void)
{
    static const char *const all[] = { "on", "off", "auto", "restore" };
    HANDLE lock;
    char longGroup[300];
    int i;

    fresh(3);                       /* the installed host: the text anywhere, none, not readable */
    for (i = 0; i < (int)sizeof(image) - 48; i += i > 3900 && i < 4300 ? 1 : 97) {
        hostImage(i);
        CHECK(earlyHost(NULL) == 1);
    }
    hostImage(sizeof(image));
    CHECK(early("on") == 2 && strstr(said, "not this kit's") && early("auto") == 2 && strstr(said, "not this kit's") &&
          isNumber(0, "Start", 3) && !keys[1].exists);
    imageFails = 1;
    CHECK(early("on") == 1 && strstr(said, "error 5") && early("auto") == 1);
    imageBytes = 0;
    CHECK(early("on") == 1 && strstr(said, "error 2") && early("off") == 0);
    hostImage(5000);
    fresh(3);                       /* the service's image: the kit's place in either form, or another file */
    set(0, "ImagePath", REG_EXPAND_SZ, "\\SystemRoot\\system32\\DRIVERS\\WDMHOST.SYS", 41);
    CHECK(earlyHost(NULL) == 1);
    set(0, "ImagePath", REG_SZ, "System32\\drivers\\WDMHOST.SYS", 29);
    CHECK(earlyHost(NULL) == 1);
    set(0, "ImagePath", REG_EXPAND_SZ, "\\??\\C:\\WINNT\\System32\\drivers\\WDMHOST.SYS", 42);
    CHECK(earlyHost(NULL) == 1);
    set(0, "ImagePath", REG_SZ, "c:\\winnt\\System32\\drivers\\WDMHOST.SYS", 38);
    CHECK(earlyHost(NULL) == 1);
    set(0, "ImagePath", REG_EXPAND_SZ, "\\??\\C:\\OLD\\WDMHOST.SYS", 23);
    CHECK(!earlyHost(NULL) && early("on") == 2 && isNumber(0, "Start", 3));
    set(0, "ImagePath", REG_SZ, "System32\\drivers\\\xd7" "DMHOST.SYS", 29);   /* a letter the ANSI call could fold */
    CHECK(!earlyHost(NULL));
    set(0, "ImagePath", REG_DWORD, "\0\0\0", 4);
    CHECK(!earlyHost(NULL));
    fresh(3);                       /* a cut upgrade left the service on Setup's second copy: that file is read */
    set(0, "ImagePath", REG_EXPAND_SZ, "\\SystemRoot\\System32\\drivers\\RDCWDMH.SYS", 41);
    CHECK(earlyHost(NULL) == -1);
    imageFile = "RDCWDMH.SYS";
    CHECK(earlyHost(NULL) == 1);
    set(0, "ImagePath", REG_SZ, "\\??\\C:\\WINNT\\System32\\drivers\\rdcwdmh.sys", 42);
    CHECK(earlyHost(NULL) == 1 && early("on") == 0 && isEarly());
    fresh(3);
    set(0, "ImagePath", REG_EXPAND_SZ, "\\SystemRoot\\System32\\drivers\\RDCWDMH.SYS", 41);
    hostImage(sizeof(image));
    CHECK(!earlyHost(NULL) && early("auto") == 2);
    hostImage(5000);
    imageFile = "WDMHOST.SYS";
    fresh(3);
    CHECK(early(NULL) == 0 && strstr(said, "is off."));
    CHECK(early("auto") == 0 && strstr(said, "now start with Windows") && flushes && isEarly());
    CHECK(keys[1].exists && isNumber(1, "PreviousStart", 3) && !find(&keys[1], "PreviousGroup") &&
          isNumber(1, "State", 2));
    CHECK(early("auto") == 0 && !said[0]);
    CHECK(early("on") == 0 && strstr(said, "is on.") && !strstr(said, "Restart"));
    CHECK(early(NULL) == 0 && strstr(said, "is on."));
    CHECK(early("off") == 0 && strstr(said, "Restart Windows") && isNumber(0, "Start", 3) && !find(&keys[0], "Group") &&
          keys[0].count == 2 && isNumber(1, "UserOff", 1) && keys[1].count == 1);
    CHECK(early(NULL) == 0 && strstr(said, "Setup leaves it off"));
    CHECK(early("auto") == 0 && strstr(said, "stays off") && isNumber(0, "Start", 3));
    CHECK(early("on") == 0 && strstr(said, "Restart Windows") && isEarly());
    CHECK(early("restore") == 0 && isNumber(0, "Start", 3) && keys[0].count == 2 && !keys[1].count);
    said[0] = 0;
    earlyAutomatic();
    CHECK(isEarly() && strstr(said, "now start with Windows"));

    fresh(3);                       /* earlier group and tag: theirs to the kit, their exact bytes back */
    set(0, "Group", REG_SZ, "Extended Base", 14);
    number("Tag", 7);
    CHECK(early("auto") == 0 && strstr(said, "keeps the start settings") && isNumber(0, "Start", 3) && !keys[1].count);
    CHECK(early("on") == 0 && isEarly() && early("off") == 0);
    CHECK(is(0, "Group", REG_SZ, "Extended Base", 14) && isNumber(0, "Tag", 7) && keys[0].count == 4);

    fresh(0);                       /* the PC starts from USB */
    for (i = 0; i < 4; ++i) CHECK(early(all[i]) == 3);
    CHECK(early(NULL) == 3 && strstr(said, "USB boot"));
    CHECK(earlyHeld() == 1 && keys[0].count == 2 && !keys[1].exists && !flushes);
    fresh(3);
    CHECK(earlyHeld() == 0);
    set(0, "Start", REG_SZ, "0", 2);
    CHECK(earlyHeld() == -1 && early("on") == 1 && strstr(said, "error 13"));
    keys[0].exists = 0;
    CHECK(earlyHeld() == 0 && early("on") == 2 && strstr(said, "no WDMHOST"));
    CHECK(early("auto") == 0 && early("restore") == 0 && !keys[1].exists);

    fresh(4);
    CHECK(early("on") == 2 && strstr(said, "disabled") && early("auto") == 0 && isNumber(0, "Start", 4));
    fresh(3);
    CHECK(early("maybe") == 2 && !keys[1].exists);
    version = 0x0A280105;
    for (i = 0; i < 4; ++i) CHECK(early(all[i]) == 2 && isNumber(0, "Start", 3) && !keys[1].exists);
    fresh(3);
    set(2, "List", REG_MULTI_SZ, "Base\0Pointer Class\0", 20);
    CHECK(early("on") == 2 && strstr(said, "ServiceGroupOrder") && early("auto") == 2 && !keys[1].exists);
    set(2, "List", REG_SZ, "Base", 5);
    CHECK(early("on") == 1 && strstr(said, "error 13") && !keys[1].exists);

    fresh(3);                       /* refused writes and a failed flush: exit 1 with their error */
    denied = 1;
    CHECK(early("on") == 1 && strstr(said, "error 5") && early("auto") == 1 && strstr(said, "could not be set") &&
          isNumber(0, "Start", 3));
    denied = 0;
    flushFails = 1;
    CHECK(early("on") == 1 && strstr(said, "error 1016"));
    flushFails = 0;
    i = 1;                          /* stopped before its end: said, and not called on or off */
    set(1, "State", REG_DWORD, &i, 4);
    CHECK(early(NULL) == 1 && strstr(said, "did not finish") && !strstr(said, "is o"));
    set(1, "PreviousGroup", REG_DWORD, &i, 4);
    CHECK(early("off") == 1 && strstr(said, "error 13"));
    RegDeleteValue(&keys[1], "PreviousGroup");
    CHECK(early("on") == 0);
    denied = 1;
    CHECK(early("off") == 1 && strstr(said, "error 5") && early("restore") == 1 && isEarly());

    memset(longGroup, 'g', sizeof(longGroup));
    longGroup[sizeof(longGroup) - 1] = 0;
    for (i = 0; i < 4; ++i) {       /* a Group that could not be put back is not taken over */
        fresh(3);
        if (i == 0) set(0, "Group", REG_SZ, longGroup, sizeof(longGroup));
        else if (i == 1) set(0, "Group", REG_EXPAND_SZ, "Base", 5);
        else if (i == 2) set(0, "Group", REG_SZ, "B\xe4se", 5);
        else set(0, "Group", REG_SZ, "Base", 4);        /* no zero at its end */
        CHECK(early("on") == 2 && strstr(said, "could not be put back") && isNumber(0, "Start", 3) && !keys[1].count);
    }

    lock = earlyLock();
    CHECK(lock && locks == 1);
    earlyUnlock(lock);
    waited = WAIT_TIMEOUT;
    CHECK(!earlyLock() && !locks);
    fresh(1);                       /* the very values set by hand: off says that they stay */
    set(0, "Group", REG_SZ, "Keyboard Port", 14);
    CHECK(early("auto") == 0 && !said[0] && early("off") == 0 && strstr(said, "kept; early start is on") && isEarly());
    printf("hostearly_win_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
