/* HOSTCTL's [Drivers32] commands over a SYSTEM.INI section, WinMM's device
 * counts and the service key's WinMMAuto, all modelled; the functions are
 * hostctl.c's, extracted by hostctl_winmm_test.py.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "hostctl_lib.h"

typedef unsigned DWORD, UINT;
typedef unsigned char BYTE;
typedef long LONG;
typedef int BOOL;
typedef void *HANDLE, *HMODULE, *HKEY;
#define WINAPI
#define MAX_PATH 260
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define REG_DWORD 4
#define KEY_QUERY_VALUE 1
#define KEY_SET_VALUE 2
#define HKEY_LOCAL_MACHINE ((HKEY)1)
#define HOST_KEY "WDMHOST"
#define stricmp strcasecmp

static int checks, failures;
static void check(int ok, const char *name, int line)
{
    ++checks;
    if (ok) return;
    ++failures;
    printf("FAIL %s (line %d)\n", name, line);
}
#define CHECK(ok, name) check((ok) != 0, name, __LINE__)

/* ------------------------------------------------------------- the system */
static struct { char Name[16], Value[64]; } ini[40];
static DWORD version, made;
static int hasMade, locked, asked, changes, askedLate, noMixer;
static const char *refuse;             /* the entry whose write fails */
static int devices[4];                 /* wave out, wave in, midi out, midi in; -1 has no function */
static DWORD error;
static const char *event, *victim;     /* at this read ("<") or write (">") another program changes the victim */
static char printed[4096];

static int capture(const char *format, ...)
{
    size_t at = strlen(printed);
    va_list a;
    va_start(a, format);
    vsnprintf(printed + at, sizeof(printed) - at, format, a);
    va_end(a);
    return 0;
}
static void SetLastError(DWORD e) { error = e; }
static DWORD GetLastError(void) { return error; }
static DWORD GetVersion(void) { return version; }
static const char *entry(const char *name)
{
    unsigned i;
    for (i = 0; i < 40; ++i) if (!strcmp(ini[i].Name, name)) return ini[i].Value;
    return "";
}
static unsigned passed;                /* times that event is let pass first */
static void happen(char kind, const char *name)
{
    unsigned i;
    if (!event || event[0] != kind || strcmp(event + 1, name)) return;
    if (passed) { --passed; return; }
    event = NULL;
    for (i = 0; i < 40 && strcmp(ini[i].Name, victim); ++i) ;
    for (; i == 40; ) for (i = 0; i < 40 && ini[i].Name[0]; ++i) ;
    strcpy(ini[i].Name, victim);
    strcpy(ini[i].Value, "new.dll");
}
static const char *unread;      /* a value that cannot be read */
static DWORD GetPrivateProfileString(const char *section, const char *name, const char *other, char *value, unsigned size, const char *file)
{
    (void)section; (void)other; (void)file;
    if (unread && !strcmp(unread, name)) { value[0] = 0; SetLastError(5); return 0; }
    snprintf(value, size, "%s", entry(name));
    happen('<', name);
    return (DWORD)strlen(value);
}
static BOOL WritePrivateProfileString(const char *section, const char *name, const char *value, const char *file)
{
    unsigned i;
    (void)section; (void)file;
    if (!locked) abort();
    if (refuse && !strcmp(refuse, name)) return 0;
    ++changes;
    for (i = 0; i < 40 && strcmp(ini[i].Name, name); ++i) ;
    for (; i == 40; ) for (i = 0; i < 40 && ini[i].Name[0]; ++i) ;
    if (!value) memset(&ini[i], 0, sizeof(ini[i]));
    else {
        strcpy(ini[i].Name, name);
        strcpy(ini[i].Value, value);
    }
    happen('>', name);
    return 1;
}
static UINT count(int i) { ++asked; if (changes) askedLate = 1; return (UINT)devices[i]; }
static UINT waveOut(void) { return count(0); }
static UINT waveIn(void) { return count(1); }
static UINT midiOut(void) { return count(2); }
static UINT midiIn(void) { return count(3); }
static HMODULE LoadLibrary(const char *name) { (void)name; return devices; }
static int FreeLibrary(HMODULE module) { (void)module; return 1; }
static void *GetProcAddress(HMODULE module, const char *name)
{
    static const char *const names[] = { "waveOutGetNumDevs", "waveInGetNumDevs", "midiOutGetNumDevs", "midiInGetNumDevs" };
    static UINT (*const functions[])(void) = { waveOut, waveIn, midiOut, midiIn };
    int i;
    (void)module;
    if (!strcmp(name, "mixerGetNumDevs")) return noMixer ? NULL : &devices;
    for (i = 0; i < 4 && strcmp(names[i], name); ++i) ;
    return i == 4 || devices[i] < 0 ? NULL : (void *)functions[i];
}
static HANDLE lockDrivers32(void) { if (locked) abort(); locked = 1; return &locked; }
static void unlockDrivers32(HANDLE mutex) { (void)mutex; locked = 0; }
static int placed;
static int placeWaveDll(const char *from, const char *to) { (void)from; (void)to; ++placed; happen('>', "WDMWAVE.DLL"); return 1; }
static DWORD GetModuleFileName(void *module, char *path, DWORD size) { (void)module; (void)size; strcpy(path, "C:\\KIT\\HOSTCTL.EXE"); return 18; }
static DWORD GetSystemDirectory(char *path, DWORD size) { (void)size; strcpy(path, "C:\\SYSTEM32"); return 11; }
static int fail(const char *what) { capture("%s failed\n", what); return 1; }

static LONG RegOpenKeyEx(HKEY root, const char *path, DWORD zero, DWORD access, HKEY *key) { (void)root; (void)path; (void)zero; (void)access; *key = &made; return 0; }
static LONG RegCloseKey(HKEY key) { (void)key; return 0; }
static LONG RegQueryValueEx(HKEY key, const char *name, void *zero, DWORD *type, BYTE *data, DWORD *bytes)
{
    (void)key; (void)name; (void)zero;
    if (!hasMade) return ERROR_FILE_NOT_FOUND;
    *type = REG_DWORD;
    *bytes = 4;
    memcpy(data, &made, 4);
    return 0;
}
static LONG RegSetValueEx(HKEY key, const char *name, DWORD zero, DWORD type, const BYTE *data, DWORD bytes)
{
    (void)key; (void)name; (void)zero; (void)type;
    memcpy(&made, data, bytes);
    hasMade = 1;
    return 0;
}
static LONG RegDeleteValue(HKEY key, const char *name) { (void)key; (void)name; if (!hasMade) return ERROR_FILE_NOT_FOUND; hasMade = 0; return 0; }

#define printf capture
#include "hostctl_midi_profile.h"
static int commits, unheld, unsaved;      /* unheld: the last one outside lockDrivers32 */
static int WkCommitSystemHive(void) { ++commits; unheld = !locked; return unsaved; }      /* winmmKeep: before and after its write */
#include "hostctl_winmm_under_test.h"
#undef printf

/* --------------------------------------------------------------- the tests */
#define OURS "wdmwave.dll"
static void put(const char *name, const char *value) { locked = 1; WritePrivateProfileString("", name, value, ""); locked = 0; changes = 0; }
static void fresh(DWORD release, const char *wave, const char *midi)
{
    memset(ini, 0, sizeof(ini));
    memset(devices, 0, sizeof(devices));
    printed[0] = 0;
    version = release;
    made = 0;
    hasMade = asked = askedLate = placed = noMixer = 0;
    refuse = event = unread = NULL;
    if (wave) put("wave", wave);
    if (midi) put("midi", midi);
    changes = 0;
}
static void meanwhile(const char *at, const char *name) { event = at; victim = name; }
static int is(const char *name, const char *value) { return !strcmp(entry(name), value); }
#define NT310 0x0a03
#define NT400 0x0004

int main(void)
{
    static const char *const others[] = { "sndblst.dll", "mmdrv.dll.old", "xmmdrv.dll" };
    int i;
    /* The system's own driver with no device: taken, and put back. */
    for (i = 0; i < 2; ++i) {
        fresh(NT310, i ? "MMDRV.DLL" : "mmdrv.dll", "mmdrv.dll");
        CHECK(winmmRegister() == 0 && is("wave", OURS) && is("midi", OURS), "both entries taken");
        CHECK(!askedLate && asked == 4, "counts come first");
        CHECK(is("wdmwave.prev", i ? "MMDRV.DLL" : "mmdrv.dll") && is("wdmmidi.prev", "mmdrv.dll") && made == 7, "both are recorded");
        CHECK(winmmRegister() == 0 && is("wdmwave.prev", i ? "MMDRV.DLL" : "mmdrv.dll") && made == 7, "again changes nothing");
        CHECK(winmmRemove() == 0 && is("wave", i ? "MMDRV.DLL" : "mmdrv.dll"), "wave put back");
        CHECK(is("midi", "mmdrv.dll") && !hasMade && is("wdmwave.prev", "") && is("wdmmidi.prev", "") && is("mixer", ""), "all put back");
        CHECK(winmmRemove() == 0 && is("wave", i ? "MMDRV.DLL" : "mmdrv.dll"), "nothing left to take back");
    }
    /* A device of any kind, out or in, and a count that cannot be read. */
    for (i = 0; i < 4; ++i) {
        const char *const kind = i < 2 ? "wave" : "midi", *const other = i < 2 ? "midi" : "wave";
        fresh(NT310, "mmdrv.dll", "mmdrv.dll");
        devices[i] = 1;
        CHECK(winmmRegister() == (i < 2 ? HC_INSTALL_NO_SOUND : 0), "the exit code");
        CHECK(is(kind, "mmdrv.dll") && is(other, OURS), i & 1 ? "one input is a device" : "one output is a device");
        CHECK(strstr(printed, i < 2 ? "Another sound driver (mmdrv.dll)" : "no free [Drivers32] MIDI entry") != NULL, "it is told");
        fresh(NT310, "mmdrv.dll", "mmdrv.dll");
        devices[i] = -1;
        winmmRegister();
        CHECK(is(kind, "mmdrv.dll") && is(other, OURS), "a count not read");
    }
    /* Any other driver, whether it has a device now or not. */
    for (i = 0; i < 3; ++i) {
        fresh(NT310, others[i], others[i]);
        CHECK(winmmRegister() == HC_INSTALL_NO_SOUND && is("wave", others[i]) && is("midi", others[i]) && !hasMade, "another driver is left");
        CHECK(!asked && strstr(printed, others[i]) && is("wdmwave.prev", ""), "and not asked");
    }
    /* Empty entries; and one that another program changed since. */
    fresh(NT310, NULL, NULL);
    put("wdmwave.prev", "stale.dll");
    CHECK(winmmRegister() == 0 && is("wave", OURS) && is("midi", OURS) && winmmRemove() == 0 && is("wave", "") && is("midi", ""), "empty entries");
    fresh(NT310, "mmdrv.dll", "mmdrv.dll");
    winmmRegister();
    put("wave", "new.dll");
    put("midi", "new.dll");
    CHECK(winmmRemove() == 0 && is("wave", "new.dll") && is("midi", "new.dll") && is("wdmwave.prev", "") && is("wdmmidi.prev", ""), "a later change stays");
    /* Another program's installer, which takes no mutex, sets an entry after
     * WinMM was asked, or between the old value's copy and the write. */
    for (i = 0; i < 2; ++i) {
        const char *const was = i ? "mmdrv.dll" : NULL;
        fresh(NT310, was, was);
        meanwhile(">WDMWAVE.DLL", "wave");
        CHECK(winmmRegister() == HC_INSTALL_NO_SOUND && is("wave", "new.dll") && is("wdmwave.prev", "") && is("midi", OURS) && made == 2 &&
              strstr(printed, "Another sound driver (new.dll)"), "wave changed after the counts");
        CHECK(winmmRemove() == 0 && is("wave", "new.dll") && is("midi", was ? was : ""), "and stays");
        fresh(NT310, was, was);
        meanwhile(">wdmwave.prev", "wave");
        CHECK(winmmRegister() == HC_INSTALL_NO_SOUND && is("wave", "new.dll") && is("wdmwave.prev", "") && made == 2 && !event,
              "wave changed before the write");
        fresh(NT310, was, was);
        meanwhile(">wdmwave.prev", "midi");
        CHECK(winmmRegister() == 0 && is("wave", OURS) && is("midi", "new.dll") && is("wdmmidi.prev", "") && is("wdmmidi.slot", "") && made == 5,
              "midi changed after the counts");
        fresh(NT310, was, was);
        meanwhile(">wdmmidi.slot", "midi");
        CHECK(winmmRegister() == 0 && is("midi", "new.dll") && is("wdmmidi.prev", "") && is("wdmmidi.slot", "") && made == 5,
              "midi changed before the write");
        fresh(NT310, was, was);
        winmmRegister();
        meanwhile("<wdmwave.prev", "wave");
        CHECK(winmmRemove() == 0 && !event && is("wave", "new.dll") && is("wdmwave.prev", ""), "changed during the removal");
        fresh(NT310, was, was);
        winmmRegister();
        meanwhile("<wdmmidi.prev", "midi");
        CHECK(winmmRemove() == 0 && !event && is("midi", "new.dll") && is("wdmmidi.prev", ""), "changed during the removal");
    }
    fresh(NT310, "sndblst.dll", NULL);
    meanwhile(">wdmwave.prev", "wave");
    CHECK(waveDriver("install", NULL) == 1 && is("wave", "new.dll") && is("wdmwave.prev", "") && strstr(printed, "run this command again"),
          "a user's command loses no driver");
    fresh(NT400, NULL, NULL);
    meanwhile(">WDMWAVE.DLL", "wave");
    CHECK(winmmRegister() == 0 && is("wave", "new.dll") && is("wave1", OURS) && made == 7, "NT 4.0 takes the next free entry");
    /* HOSTCTL host unregister, whose service has the record. */
    fresh(NT310, "mmdrv.dll", "mmdrv.dll");
    winmmRegister();
    CHECK(hostSound(NULL) == 1 && is("wave", "mmdrv.dll") && is("midi", "mmdrv.dll") && !hasMade, "host unregister puts both back");
    fresh(NT310, "mmdrv.dll", "mmdrv.dll");
    winmmRegister();
    refuse = "wave";
    CHECK(hostSound(NULL) == 0 && hasMade && (made & 1) && strstr(printed, "HOSTCTL wave remove"), "or says that it cannot");
    /* The old value cannot be kept: the entry is left. */
    fresh(NT310, "mmdrv.dll", "mmdrv.dll");
    refuse = "wdmwave.prev";
    CHECK(winmmRegister() == HC_INSTALL_NO_SOUND && is("wave", "mmdrv.dll") && made == 2, "no old value, no change");
    /* The user's commands are as they were: wave takes any driver's entry
     * and gives it back, MIDI none; and what they made is the user's. */
    fresh(NT310, "sndblst.dll", "mmdrv.dll");
    CHECK(waveDriver("install", NULL) == 0 && is("wave", OURS) && is("wdmwave.prev", "sndblst.dll") && !asked, "wave install takes it");
    CHECK(midiDriver(0) == 1 && is("midi", "mmdrv.dll"), "midi install leaves it");
    CHECK(winmmRemove() == 0 && is("wave", OURS) && waveDriver("remove", NULL) == 0 && is("wave", "sndblst.dll"), "the user's stays");
    fresh(NT310, "mmdrv.dll", "mmdrv.dll");
    winmmRegister();
    CHECK(waveDriver("install", "/setup") == 0 && made == 7 && waveDriver("install", NULL) == 0 && made == 2, "a user's command claims it");
    CHECK(winmmRemove() == 0 && is("wave", OURS) && is("midi", "mmdrv.dll"), "only the rest is taken back");
    CHECK(waveDriver("remove", NULL) == 0 && is("wave", "mmdrv.dll"), "wave remove puts the old one back");
    /* Ours when it is looked at, another's before it is refreshed. */
    fresh(NT310, OURS, "mmdrv.dll");
    meanwhile("<wave", "wave");
    passed = 1;
    CHECK(winmmRegister() == HC_INSTALL_NO_SOUND && !event && is("wave", "new.dll"), "a refresh takes no new driver's entry");
    /* Later systems load more entries: the first free one, and no count. */
    fresh(NT400, "mmdrv.dll", "mmdrv.dll");
    CHECK(winmmRegister() == 0 && is("wave", "mmdrv.dll") && is("wave1", OURS) && is("midi1", OURS), "NT 4.0 uses a free entry");
    CHECK(!asked, "NT 4.0 asks nothing");
    CHECK(winmmRemove() == 0 && is("wave", "mmdrv.dll") && is("wave1", "") && is("midi1", ""), "NT 4.0 gives it back");
    fresh(NT400, NULL, NULL);
    put("wdmwave.prev", "sndblst.dll");
    CHECK(winmmRegister() == 0 && is("wave", OURS) && winmmRemove() == 0 && is("wave", ""), "an earlier Windows' driver does not come back");
    /* winmm take: the other driver's entry, on the disk before the lock goes. */
    fresh(NT310, "sndblst.dll", "mmdrv.dll");
    winmmForce = 1;
    winmmWanted = "mmdrv.dll";
    CHECK(winmmRegister() == HC_INSTALL_NO_SOUND && is("wave", "sndblst.dll"), "take leaves a driver nobody was asked about");
    fresh(NT310, "sndblst.dll", "mmdrv.dll");
    winmmWanted = "sndblst.dll";
    CHECK(winmmRegister() == 0 && is("wave", OURS) && !unheld, "take has the entry, saved under the lock");
    commits = 0;
    CHECK(winmmRegister() == 0 && commits, "take saves when nothing changes");
    unsaved = 5;
    CHECK(winmmRegister() == HC_INSTALL_NO_SOUND, "take that cannot save says so");
    unsaved = winmmForce = 0;
    /* A value that cannot be read is not an empty one. */
    fresh(NT310, "mmdrv.dll", "mmdrv.dll");
    winmmRegister();
    unread = "wdmwave.prev";
    CHECK(winmmRemove() == 1 && is("wave", OURS) && is("wdmwave.prev", "mmdrv.dll") && hasMade, "an old value not read keeps the entry");
    unread = NULL;
    CHECK(winmmRemove() == 0 && is("wave", "mmdrv.dll"), "and it comes back once it is");
    fresh(NT400, "sndblst.dll", NULL);
    unread = "wave";
    CHECK(waveDriver("install", NULL) == 1 && is("wave1", ""), "an entry not read is not a free one");
    printf("%s: hostctl_winmm_test: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
