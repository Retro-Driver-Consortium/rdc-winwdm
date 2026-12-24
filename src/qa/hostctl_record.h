/* HOSTCTL install NAME SYSFILE /record and HOSTCTL remove NAME /files: a
 * driver put in, and taken out again, for a program that shows the result
 * (design record 0197, sections 3 and 4). NT 3.1 to 4.0.
 *
 * The driver is turned on last and turned off first: WDMHOST.SYS loads no
 * driver whose Start is 4, and Start is one value. No file is ever replaced.
 * What was placed is recorded, before it is, under Software\WdmKit\Installed,
 * outside the control sets; a record whose driver is off or gone is an
 * unfinished one, and both commands go on from every such state.
 *
 * The calls named rec...Disk, recCommit, recHost... are the includer's: the
 * host test (hostctl_record_test.py) brings a disk and a registry that it
 * stops at every write.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define REC_KEY "Software\\WdmKit\\Installed"
/* Volatile: the names taken out since the start of Windows. */
#define REC_AWAY "Software\\WdmKit\\InstalledAway"
#define REC_SERVICES "System\\CurrentControlSet\\Services"
#define REC_FILES 40
#define REC_NAME 64
#define REC_HASH 65

typedef struct { char Name[REC_NAME], Hash[REC_HASH]; unsigned long Size; int Ours; } RECFILE;
typedef struct { char Title[128]; RECFILE File[REC_FILES]; int Count; } RECORD;
/* A file of the plan, in the order of the record's. */
typedef struct { char From[HC_PATH_CAP]; } RECSOURCE;

/* What is told: one word each, so that Info has the sentences. */
typedef struct {
    const char *Outcome;    /* done, refused (nothing changed), undone, unfinished, unknown */
    const char *Reason;     /* why it is not done */
    const char *State;      /* restart, running, nodevice, notstarted */
    const char *Sound;      /* connected, left, failed; NULL for another driver */
    char Name[MAX_PATH];    /* the file the reason is about */
    unsigned long Error;
    char Kept[REC_FILES * (REC_NAME + 1)], Left[REC_FILES * (REC_NAME + 1)], Missing[2600], Elsewhere[4096];   /* names, each with a line end */
} RECRESULT;

static int recCommit(void);                                         /* 1: both hives are on the disk */
static int recHashDisk(const char *path, unsigned long *size, char *hash);     /* 1 read, 0 absent, -1 */
static int recPlaceDisk(const char *drivers, const char *from, const char *to); /* 1 whole in place, 0 a file is there, -1 */
static int recDeleteDisk(const char *path, const char *hash);       /* 1 gone, 0 another content by now, -1 */
static int recNamesDisk(const char *path, char *whole, char *alias);     /* the long and the short name, "" for none, MAX_PATH each; 0 not known */
static int recFlushDisk(const char *drivers);                       /* 1: the folder's volume is on the disk */
static const char *recHostLook(const char *drivers, int *there);    /* NULL, or the reason to refuse */
static int recHostMake(const char *drivers);    /* 1: the service, its image and Setup's settings are there, also after a cut */
static int recStreamDisk(const char *driverFile);                   /* 1: STREAM.SYS is there or not needed */

static void recSay(RECRESULT *q, const char *outcome, const char *reason, const char *name, unsigned long error)
{
    q->Outcome = outcome;
    q->Reason = reason;
    q->Error = error;
    q->Name[0] = 0;
    if (name && strlen(name) < sizeof(q->Name)) strcpy(q->Name, name);
}

static void recList(char *list, size_t capacity, const char *name)
{
    size_t used = strlen(list);
    if (used + strlen(name) + 2 > capacity) return;
    strcpy(list + used, name);
    strcat(list, "\n");
}

static int recValid(const char *name)
{
    size_t i, n = strlen(name);
    if (!n || n > 200) return 0;
    for (i = 0; i < n; ++i) if ((unsigned char)name[i] < ' ' || strchr("\\/\"", name[i])) return 0;
    return 1;
}

static LONG recSetText(HKEY key, const char *name, const char *text)
{
    return RegSetValueEx(key, name, 0, REG_SZ, (const BYTE *)text, (DWORD)strlen(text) + 1);
}

/* 1 read whole, 0 absent, -1 not a string that fits, or unreadable. */
static int recText(HKEY key, const char *name, char *out, DWORD capacity)
{
    DWORD type = 0, bytes = capacity;
    LONG result = RegQueryValueEx(key, name, NULL, &type, (BYTE *)out, &bytes);
    if (result == ERROR_FILE_NOT_FOUND) return 0;
    if (result != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || !bytes || bytes > capacity || out[bytes - 1])
        return -1;
    return 1;
}

static const char *recLeaf(const char *path)
{
    const char *slash = strrchr(path, '\\'), *other = strrchr(path, '/');
    if (other > slash) slash = other;
    return slash ? slash + 1 : path;
}

/* ------------------------------------------------------------ the record */

/* "1 SIZE HASH": 1 for a file that install placed, 0 for one there before. */
static int recParse(const char *text, RECFILE *file)
{
    char *end;
    int i;
    if ((text[0] != '0' && text[0] != '1') || text[1] != ' ') return 0;
    file->Ours = text[0] == '1';
    file->Size = strtoul(text + 2, &end, 10);
    if (end == text + 2 || *end != ' ' || strlen(end + 1) != REC_HASH - 1) return 0;
    for (i = 0; i < REC_HASH - 1; ++i) if (!strchr("0123456789abcdef", end[1 + i])) return 0;
    strcpy(file->Hash, end + 1);
    return 1;
}

/* 1 read, 0 none, -1 one that cannot be read. */
static int recRead(const char *name, RECORD *r)
{
    char path[sizeof(REC_KEY) + 256], text[120];
    HKEY key, files;
    LONG result;
    DWORD i, chars, type;
    int found = 1;
    memset(r, 0, sizeof(*r));
    sprintf(path, "%s\\%s", REC_KEY, name);
    result = RegOpenKey(HKEY_LOCAL_MACHINE, path, &key);
    if (result != ERROR_SUCCESS) return result == ERROR_FILE_NOT_FOUND ? 0 : -1;
    if (recText(key, "Title", r->Title, sizeof(r->Title)) < 0) r->Title[0] = 0;
    result = RegOpenKey(key, "Files", &files);
    if (result == ERROR_SUCCESS) {
        for (i = 0; found == 1; ++i) {
            static RECFILE extra;               /* one past the last: only to see the end */
            RECFILE *file = r->Count == REC_FILES ? &extra : &r->File[r->Count];
            chars = sizeof(file->Name);
            result = RegEnumValue(files, i, file->Name, &chars, NULL, &type, NULL, NULL);
            if (result == ERROR_NO_MORE_ITEMS) break;
            if (file == &extra) { found = -1; break; }
            if (result != ERROR_SUCCESS || recText(files, file->Name, text, sizeof(text)) != 1 || !recParse(text, file)) found = -1;
            else ++r->Count;
        }
        RegCloseKey(files);
    } else if (result != ERROR_FILE_NOT_FOUND) found = -1;
    RegCloseKey(key);
    return found;
}

static const RECFILE *recFind(const RECORD *r, const char *name)
{
    int i;
    for (i = 0; i < r->Count; ++i) if (hcSame(r->File[i].Name, name)) return &r->File[i];
    return NULL;
}

/* Written over an earlier one: a file only that one names stays named, since
 * it can be on the disk. */
static LONG recWrite(const char *name, const RECORD *r)
{
    char path[sizeof(REC_KEY) + 256], text[120];
    HKEY key, files;
    LONG result;
    int i;
    sprintf(path, "%s\\%s", REC_KEY, name);
    result = RegCreateKey(HKEY_LOCAL_MACHINE, path, &key);
    if (result != ERROR_SUCCESS) return result;
    result = recSetText(key, "Title", r->Title);
    if (result == ERROR_SUCCESS) result = RegCreateKey(key, "Files", &files);
    if (result == ERROR_SUCCESS) {
        for (i = 0; i < r->Count && result == ERROR_SUCCESS; ++i) {
            sprintf(text, "%d %lu %s", r->File[i].Ours, r->File[i].Size, r->File[i].Hash);
            result = recSetText(files, r->File[i].Name, text);
        }
        RegCloseKey(files);
    }
    RegCloseKey(key);
    return result;
}

/* REC_KEY's Host: the driver host's service is being made. A run that finds
 * it goes through all of that again, whoever's driver it is for. */
static int recHostHalf(void)
{
    char text[8];
    HKEY key;
    int half;
    LONG result = RegOpenKey(HKEY_LOCAL_MACHINE, REC_KEY, &key);
    if (result != ERROR_SUCCESS) return result != ERROR_FILE_NOT_FOUND;
    half = recText(key, "Host", text, sizeof(text)) != 0;
    RegCloseKey(key);
    return half;
}

static LONG recSetHalf(int half)
{
    HKEY key;
    LONG result = RegCreateKey(HKEY_LOCAL_MACHINE, REC_KEY, &key);
    if (result != ERROR_SUCCESS) return result;
    result = half ? recSetText(key, "Host", "1") : RegDeleteValue(key, "Host");
    RegCloseKey(key);
    return result == ERROR_SUCCESS || (!half && result == ERROR_FILE_NOT_FOUND) ? ERROR_SUCCESS : result;
}

static LONG recForget(const char *name)
{
    char path[sizeof(REC_KEY) + 256];
    sprintf(path, "%s\\%s", REC_KEY, name);
    return removeInfKey(HKEY_LOCAL_MACHINE, path);
}

/* The names taken out since the start of Windows: the running host may still
 * have such a driver, and the last good control set names its files. */
static int recAway(const char *name)
{
    HKEY key;
    char text[8];
    LONG result = RegOpenKey(HKEY_LOCAL_MACHINE, REC_AWAY, &key);
    int away;
    if (result != ERROR_SUCCESS) return result == ERROR_FILE_NOT_FOUND ? 0 : -1;
    away = recText(key, name, text, sizeof(text));
    RegCloseKey(key);
    return away != 0;
}

static LONG recSetAway(const char *name, const RECORD *r)
{
    HKEY key;
    DWORD made;
    int i;
    LONG result = RegCreateKeyEx(HKEY_LOCAL_MACHINE, REC_AWAY, 0, NULL, REG_OPTION_VOLATILE, KEY_SET_VALUE, NULL, &key, &made);
    if (result != ERROR_SUCCESS) return result;
    result = recSetText(key, name, "1");
    for (i = 0; i < r->Count && result == ERROR_SUCCESS; ++i)
        if (r->File[i].Ours) result = recSetText(key, r->File[i].Name, "1");
    RegCloseKey(key);
    return result;
}

/* --------------------------------------------------------- the driver's key */

enum { REC_DRIVER_NONE, REC_DRIVER_OFF, REC_DRIVER_ON };

/* As the host takes it (hostDriver): on without a Start, off without an
 * ImagePath. LEAF is the image's file name. -1 when it cannot be read. */
static int recDriver(const char *name, char *leaf, DWORD capacity)
{
    char path[sizeof(HOST_KEY) + 256], image[MAX_PATH];
    HKEY key;
    DWORD type = 0, start = 3, bytes = sizeof(start);
    LONG result;
    int state = REC_DRIVER_ON, there;
    *leaf = 0;
    sprintf(path, HOST_KEY "\\Drivers\\%s", name);
    result = RegOpenKey(HKEY_LOCAL_MACHINE, path, &key);
    if (result != ERROR_SUCCESS) return result == ERROR_FILE_NOT_FOUND ? REC_DRIVER_NONE : -1;
    there = recText(key, "ImagePath", image, sizeof(image));
    if (there < 0) state = -1;
    else if (!there) state = REC_DRIVER_OFF;
    else if (strlen(recLeaf(image)) >= capacity) state = -1;
    else strcpy(leaf, recLeaf(image));
    result = RegQueryValueEx(key, "Start", NULL, &type, (BYTE *)&start, &bytes);
    if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) state = -1;
    else if (result == ERROR_SUCCESS && start == 4 && state == REC_DRIVER_ON) state = REC_DRIVER_OFF;
    RegCloseKey(key);
    return state;
}

static LONG recTurn(const char *name, DWORD start)
{
    char path[sizeof(HOST_KEY) + 256];
    HKEY key;
    LONG result;
    sprintf(path, HOST_KEY "\\Drivers\\%s", name);
    result = RegOpenKey(HKEY_LOCAL_MACHINE, path, &key);
    if (result != ERROR_SUCCESS) return start == 4 && result == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : result;
    result = RegSetValueEx(key, "Start", 0, REG_DWORD, (BYTE *)&start, sizeof(start));
    if (result == ERROR_SUCCESS && start == 4) {
        /* Its part in the sound connection goes with it (winmmMarked). */
        result = RegDeleteValue(key, WINMM_MARK);
        if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return result;
}

/* The value of a driver's key that says that REC_KEY's record is about it.
 * A record can outlast its key, which HOSTCTL remove deletes alone. */
#define REC_MARK "Record"         /* REG_SZ "1" */

/* 1 when KEY has nothing but what an install that was cut before its mark
 * leaves, Start and the host's answer to a key with no driver: nobody's
 * settings. 0, or -1 when it cannot be read. */
static int recBare(HKEY key)
{
    char name[32];
    DWORD i, length, type;
    LONG result = RegEnumKey(key, 0, name, sizeof(name));
    if (result == ERROR_SUCCESS || result == ERROR_MORE_DATA) return 0;
    if (result != ERROR_NO_MORE_ITEMS) return -1;
    for (i = 0; ; ++i) {
        length = sizeof(name);
        result = RegEnumValue(key, i, name, &length, NULL, &type, NULL, NULL);
        if (result == ERROR_NO_MORE_ITEMS) return 1;
        if (result == ERROR_MORE_DATA) return 0;
        if (result != ERROR_SUCCESS) return -1;
        if (!hcSame(name, "Start") && !hcSame(name, "HostStatus") && !hcSame(name, "HostDevices")) return 0;
    }
}

/* 1 when a record of NAME is about the key that is there, on or off; 0, or
 * -1 when it cannot be read. */
static int recMarked(const char *name)
{
    char path[sizeof(HOST_KEY) + 256], text[8];
    HKEY key;
    DWORD type = 0, bytes = sizeof(text);
    LONG result;
    int marked;
    sprintf(path, HOST_KEY "\\Drivers\\%s", name);
    if (RegOpenKey(HKEY_LOCAL_MACHINE, path, &key) != ERROR_SUCCESS) return -1;
    result = RegQueryValueEx(key, REC_MARK, NULL, &type, (BYTE *)text, &bytes);
    if (result == ERROR_FILE_NOT_FOUND) marked = recBare(key);
    else if (result == ERROR_MORE_DATA) marked = 0;
    else if (result != ERROR_SUCCESS) marked = -1;
    else marked = type == REG_SZ && bytes == 2 && text[0] == '1' && !text[1];
    RegCloseKey(key);
    return marked;
}

/* The key with its settings, off from its first value on. */
static LONG recWriteDriver(const char *name, const char *base, const INFHELD *held, const IDLIST *ids,
                           unsigned long quirks, int *sound)
{
    char path[sizeof(HOST_KEY) + 256], image[MAX_PATH];
    HKEY key;
    DWORD off = 4;
    LONG result;
    sprintf(path, HOST_KEY "\\Drivers\\%s", name);
    sprintf(image, "\\SystemRoot\\System32\\drivers\\%s", base);
    result = RegCreateKey(HKEY_LOCAL_MACHINE, path, &key);
    if (result != ERROR_SUCCESS) return result;
    result = RegSetValueEx(key, "Start", 0, REG_DWORD, (BYTE *)&off, sizeof(off));
    if (result == ERROR_SUCCESS) result = recSetText(key, REC_MARK, "1");
    if (result == ERROR_SUCCESS) result = recSetText(key, "ImagePath", image);
    if (result == ERROR_SUCCESS) {
        if (ids->used) result = RegSetValueEx(key, "HardwareIds", 0, REG_MULTI_SZ, (BYTE *)ids->multi, ids->used + 1);
        else if ((result = RegDeleteValue(key, "HardwareIds")) == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
    }
    if (result == ERROR_SUCCESS) {
        if (quirks) result = RegSetValueEx(key, "PortQuirks", 0, REG_DWORD, (BYTE *)&quirks, 4);
        else if ((result = RegDeleteValue(key, "PortQuirks")) == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    if (result != ERROR_SUCCESS) return result;
    if (infImportHeld(held, &infRegistry, NULL) || !winmmMark(path, held, sound)) return ERROR_WRITE_FAULT;
    return ERROR_SUCCESS;
}

/* Whether something else names FILE: a service, a driver of the host or
 * another record. What cannot be read counts as a use. */
static int recUsedIn(const char *list, const char *file, const char *except, int records)
{
    HKEY key, one, files;
    char name[256], image[MAX_PATH];
    LONG result = RegOpenKey(HKEY_LOCAL_MACHINE, list, &key);
    DWORD i;
    int used = 0, there;
    if (result != ERROR_SUCCESS) return result != ERROR_FILE_NOT_FOUND;
    for (i = 0; !used && (result = RegEnumKey(key, i, name, sizeof(name))) == ERROR_SUCCESS; ++i) {
        if (except && hcSame(name, except)) continue;
        if (RegOpenKey(key, name, &one) != ERROR_SUCCESS) { used = 1; break; }
        if (records) {
            result = RegOpenKey(one, "Files", &files);
            if (result == ERROR_SUCCESS) {
                used = recText(files, file, image, sizeof(image)) != 0;
                RegCloseKey(files);
            } else used = result != ERROR_FILE_NOT_FOUND;
        } else {
            there = recText(one, "ImagePath", image, sizeof(image));
            /* A driver service with no path has the file of its own name. */
            if (!there) sprintf(image, "%.250s.sys", name);
            used = there < 0 || hcSame(recLeaf(image), file);
        }
        RegCloseKey(one);
    }
    RegCloseKey(key);
    return used || result != ERROR_NO_MORE_ITEMS;
}

static int recUsedName(const char *file, const char *name)
{
    return recUsedIn(REC_SERVICES, file, NULL, 0) || recUsedIn(HOST_KEY "\\Drivers", file, name, 0) ||
           recUsedIn(REC_KEY, file, name, 1);
}

/* PATH is the file FILE; another can name it by its long or its short name. */
static int recUsed(const char *path, const char *file, const char *name)
{
    char whole[MAX_PATH], alias[MAX_PATH];
    if (!recNamesDisk(path, whole, alias)) return 1;
    return recUsedName(file, name) || (*whole && !hcSame(whole, file) && recUsedName(whole, name)) ||
           (*alias && !hcSame(alias, file) && recUsedName(alias, name));
}

/* ------------------------------------------------------------- uninstall */

/* Everything that belongs to NAME, off already or not, from any state. 1
 * when it is gone and that is on the disk. The record goes last. */
static int recTake(const char *name, const RECORD *r, const char *drivers, RECRESULT *q)
{
    char path[HC_PATH_CAP > sizeof(HOST_KEY) + 256 ? HC_PATH_CAP : sizeof(HOST_KEY) + 256], hash[REC_HASH];
    unsigned long size;
    LONG result = recTurn(name, 4);
    int i;
    if (result != ERROR_SUCCESS || !recCommit()) {
        recSay(q, "unfinished", "write", NULL, result);
        return 0;
    }
    if (!winmmMarked() && !winmmRelease()) {
        recSay(q, "unfinished", "sound", NULL, 0);
        return 0;
    }
    sprintf(path, HOST_KEY "\\Drivers\\%s", name);
    result = removeInfKey(HKEY_LOCAL_MACHINE, path);
    if (result != ERROR_SUCCESS || !recCommit()) {
        recSay(q, "unfinished", "write", NULL, result);
        return 0;
    }
    for (i = 0; i < r->Count; ++i) {
        const RECFILE *file = &r->File[i];
        if (!hcJoin(path, drivers, file->Name)) continue;
        if (!file->Ours) { recList(q->Kept, sizeof(q->Kept), file->Name); continue; }
        switch (recHashDisk(path, &size, hash)) {
        case 0: continue;
        case 1:
            if (size == file->Size && !strcmp(hash, file->Hash) && !recUsed(path, file->Name, name)) break;
            recList(q->Kept, sizeof(q->Kept), file->Name);      /* changed since, or something else uses it */
            continue;
        default: recList(q->Left, sizeof(q->Left), file->Name); continue;
        }
        switch (recDeleteDisk(path, file->Hash)) {
        case 0: recList(q->Kept, sizeof(q->Kept), file->Name); break;
        case 1: break;
        default: recList(q->Left, sizeof(q->Left), file->Name);
        }
    }
    if (r->Count && !recFlushDisk(drivers)) { recSay(q, "unfinished", "write", NULL, 0); return 0; }
    if (q->Left[0]) { recSay(q, "unfinished", "left", NULL, 0); return 0; }    /* the record stays for the next try */
    result = recForget(name);
    if (result != ERROR_SUCCESS || !recCommit()) {
        recSay(q, "unfinished", "write", NULL, result);
        return 0;
    }
    return 1;
}

/* HOSTCTL remove NAME /files, the locks held. A driver without a record (by
 * hand, or another program's) loses its key and its sound entries; its
 * files stay. FOREIGN says which of the two the person was asked about. */
static void recRemove(const char *name, const char *drivers, int foreign, RECRESULT *q)
{
    static RECORD r;
    char leaf[MAX_PATH];
    const char *why;
    int there, state = recDriver(name, leaf, sizeof(leaf)), found = recRead(name, &r);
    int theirs;
    LONG result;
    if (state < 0 || found < 0) { recSay(q, "refused", "write", NULL, 0); return; }
    if (!state && !found) { recSay(q, "refused", "none", name, 0); return; }
    why = recHostLook(drivers, &there);
    if (why && strcmp(why, "hostoff") && strcmp(why, "hostother")) { recSay(q, "refused", why, NULL, 0); return; }
    theirs = state && !found;
    if (state && found) {
        int marked = recMarked(name);
        if (marked < 0) { recSay(q, "refused", "write", NULL, 0); return; }
        theirs = !marked;
    }
    if (foreign != theirs) {
        recSay(q, "refused", "none", name, 0);          /* the one that was asked about is not there any more */
        return;
    }
    if (theirs) {
        /* An old record of ours under its name goes first, and is off the
         * disk too: a second try would take its files for this one's. */
        result = recForget(name);
        if (result != ERROR_SUCCESS || !recCommit()) { recSay(q, "refused", "write", NULL, result); return; }
        memset(&r, 0, sizeof(r));
    }
    if (state == REC_DRIVER_ON) {
        /* First, so that no driver is off whose names are free again. */
        result = recSetAway(name, &r);
        if (result == ERROR_SUCCESS) result = recTurn(name, 4);
        if (result != ERROR_SUCCESS && recDriver(name, leaf, sizeof(leaf)) == REC_DRIVER_ON) {
            recSay(q, "refused", "write", NULL, result);
            return;
        }
    }
    if (!recTake(name, &r, drivers, q)) return;
    recSay(q, "done", NULL, NULL, 0);
    /* An earlier try can have turned it off, and it runs until the restart. */
    if (state == REC_DRIVER_ON || recAway(name) == 1) q->State = "restart";
}

/* --------------------------------------------------------------- install */

typedef struct { RECORD *Record; RECSOURCE *Source; const char *Inf; RECRESULT *Result; const char *Bad; } RECPLAN;

/* A file of the plan with what is known of its source. */
static void recPlanFile(RECPLAN *p, const char *from, const char *name)
{
    RECFILE *file = &p->Record->File[p->Record->Count];
    if (p->Bad || recFind(p->Record, name)) return;
    if (p->Record->Count == REC_FILES || strlen(name) >= REC_NAME) { p->Bad = "files"; return; }
    strcpy(file->Name, name);
    strcpy(p->Source[p->Record->Count].From, from);
    if (recHashDisk(from, &file->Size, file->Hash) != 1) {
        recSay(p->Result, "refused", "missing", name, 0);
        p->Bad = "missing";
        return;
    }
    ++p->Record->Count;
}

/* A data file of the INF. One that the package lacks, or that the INF sends
 * elsewhere, stops nothing, as with HOSTCTL install; it is named. */
static void recPlanData(const char *dest, const char *source, int result, int dirid, int subdir, void *context)
{
    RECPLAN *p = context;
    char from[HC_PATH_CAP], hash[REC_HASH];
    unsigned long size;
    (void)dirid;
    (void)subdir;
    if (result == INF_DATA_COPY && hcSibling(from, p->Inf, source) && recHashDisk(from, &size, hash) == 1)
        recPlanFile(p, from, dest);
    else if (result == INF_DATA_ELSEWHERE) recList(p->Result->Elsewhere, sizeof(p->Result->Elsewhere), dest);
    else recList(p->Result->Missing, sizeof(p->Result->Missing), dest);
}

/* The files as they will be after the install: each free name is ours, a
 * file with the same content is used as it is, and any other refuses. */
static int recPlanDisk(const char *drivers, RECORD *now, const RECORD *before, int known, RECRESULT *q)
{
    char path[HC_PATH_CAP], hash[REC_HASH];
    unsigned long size;
    int i;
    for (i = 0; i < now->Count; ++i) {
        RECFILE *file = &now->File[i];
        const RECFILE *old = recFind(before, file->Name);
        if (recAway(file->Name)) { recSay(q, "refused", "restart", file->Name, 0); return 0; }
        if (!hcJoin(path, drivers, file->Name)) { recSay(q, "refused", "files", file->Name, 0); return 0; }
        switch (recHashDisk(path, &size, hash)) {
        case 0: file->Ours = 1; break;
        case 1:
            if (size != file->Size || strcmp(hash, file->Hash)) {
                recSay(q, "refused", known ? "version" : "file", file->Name, 0);
                return 0;
            }
            file->Ours = old && old->Ours && old->Size == size && !strcmp(old->Hash, hash);
            break;
        default: recSay(q, "refused", "file", file->Name, 0); return 0;
        }
    }
    return 1;
}

/* 1 when the driver is in place and on, and that is on the disk. *ON tells
 * that Start may say so while the disk does not. */
static int recPut(const char *name, const char *base, const char *drivers, RECORD *now, const RECORD *before, const RECSOURCE *source,
                  const INFHELD *held, const IDLIST *ids, unsigned long quirks, int makeHost, int *on, int *reached, RECRESULT *q)
{
    char path[HC_PATH_CAP], hash[REC_HASH];
    unsigned long size;
    LONG result;
    int i, sound = 0;
    *on = *reached = 0;
    result = recWrite(name, now);
    if (result != ERROR_SUCCESS || !recCommit()) goto unwritten;
    if (makeHost) {
        result = recSetHalf(1);
        if (result != ERROR_SUCCESS || !recCommit()) goto unwritten;
        if (!recHostMake(drivers)) { recSay(q, "unfinished", "host", NULL, GetLastError()); return 0; }
        /* Its settings are on the disk before the mark goes. */
        if (!recCommit() || (result = recSetHalf(0)) != ERROR_SUCCESS) goto unwritten;
    }
    for (i = 0; i < now->Count; ++i) {
        RECFILE *file = &now->File[i];
        int placed = 1;
        *reached = i + 1;
        if (!hcJoin(path, drivers, file->Name)) { recSay(q, "unfinished", "files", file->Name, 0); return 0; }
        if (recHashDisk(path, &size, hash) == 0) placed = recPlaceDisk(drivers, source[i].From, path);
        else placed = !file->Ours || recFind(before, file->Name) ? 1 : 0;
        if (placed < 0) {
            recSay(q, "unfinished", "copy", file->Name, GetLastError());
            return 0;
        }
        if (!placed) {                          /* another program was first: it is not ours to delete */
            file->Ours = 0;
            result = recWrite(name, now);
            if (result != ERROR_SUCCESS || !recCommit()) goto unwritten;
        }
        /* Another program can have put its own there meanwhile. */
        if (recHashDisk(path, &size, hash) != 1 || size != file->Size || strcmp(hash, file->Hash)) {
            recSay(q, "unfinished", "file", file->Name, 0);
            return 0;
        }
    }
    if (!recStreamDisk(source[0].From)) { recSay(q, "unfinished", "copy", HC_STREAM_NAME, GetLastError()); return 0; }
    if (!recFlushDisk(drivers)) { result = 0; goto unwritten; }
    result = recWriteDriver(name, base, held, ids, quirks, &sound);
    if (result != ERROR_SUCCESS || !recCommit()) goto unwritten;
    if (sound) {
        q->Sound = !winmmRegister() ? "connected" : winmmLeft ? "left" : "failed";
        if (!recCommit()) { result = 0; goto unwritten; }
    } else if (!winmmMarked() && !winmmRelease()) {
        recSay(q, "unfinished", "sound", NULL, 0);
        return 0;
    }
    *on = 1;
    result = recTurn(name, 3);
    if (result == ERROR_SUCCESS && recCommit()) return 1;
unwritten:
    recSay(q, "unfinished", "write", NULL, result);
    return 0;
}

/* HOSTCTL install NAME SYSFILE /inf INF /record, the locks held. FULL is the
 * driver's file, whole path. */
static void recInstall(const char *name, const char *title, const char *full, const char *drivers, const INFHELD *held,
                       const IDLIST *ids, unsigned long quirks, RECRESULT *q)
{
    static RECORD now, before;
    static RECSOURCE source[REC_FILES];
    const char *base = recLeaf(full), *why;
    char leaf[MAX_PATH];
    const char *reason;
    RECPLAN plan;
    int i, on, reached, there, state, found, marked;
    unsigned long error;
    char about[MAX_PATH];

    memset(&now, 0, sizeof(now));
    for (i = 0; title[i] && i < (int)sizeof(now.Title) - 1; ++i) now.Title[i] = title[i];
    state = recDriver(name, leaf, sizeof(leaf));
    found = recRead(name, &before);
    marked = state > 0 && found > 0 ? recMarked(name) : 0;
    if (state < 0 || found < 0 || marked < 0) { recSay(q, "refused", "write", NULL, 0); return; }
    if (*leaf && !hcSame(leaf, base)) { recSay(q, "refused", "version", leaf, 0); return; }
    if (recAway(name)) { recSay(q, "refused", "restart", name, 0); return; }
    why = recHostLook(drivers, &there);
    if (why) { recSay(q, "refused", why, NULL, 0); return; }
    plan.Record = &now;
    plan.Source = source;
    plan.Result = q;
    plan.Bad = NULL;
    recPlanFile(&plan, full, base);
    for (i = 0; i < held->count && !plan.Bad; ++i) {
        plan.Inf = held->inf[i].path;
        infDataFiles(&held->inf[i].doc, recPlanData, &plan);
    }
    if (plan.Bad) {
        if (!q->Outcome) recSay(q, "refused", plan.Bad, NULL, 0);
        return;
    }
    if (!recPlanDisk(drivers, &now, &before, state || found, q)) return;
    /* A driver that works is not touched: a failure could not put it back.
     * Nor is another program's that is off: undoing would delete its key. */
    if (state == REC_DRIVER_ON || (state && !marked)) { recSay(q, "refused", "installed", name, 0); return; }

    for (i = on = 0; i < before.Count; ++i) on += !recFind(&now, before.File[i].Name);
    if (now.Count + on > REC_FILES) { recSay(q, "refused", "files", NULL, 0); return; }     /* the record holds both */

    if (recPut(name, base, drivers, &now, &before, source, held, ids, quirks, !there || recHostHalf(), &on, &reached, q)) {
        recSay(q, "done", NULL, NULL, 0);
        return;
    }
    reason = q->Reason;
    strcpy(about, q->Name);
    error = q->Error;
    if ((recTurn(name, 4) != ERROR_SUCCESS || !recCommit()) && on) {
        recSay(q, "unknown", "write", NULL, error);
        return;
    }
    /* The record names each file before it is placed; one that this run never
     * came to is ours only if it was before. */
    for (i = reached; i < now.Count; ++i) {
        const RECFILE *old = recFind(&before, now.File[i].Name);
        /* With its size and hash: what this run brought was not placed. */
        if (old) now.File[i] = *old;
        else now.File[i].Ours = 0;
    }
    /* Also what only the record of an earlier try names. NOW knows better
     * whose the others are: a correction of the record can have failed. */
    for (i = 0; i < before.Count; ++i)
        if (!recFind(&now, before.File[i].Name)) now.File[now.Count++] = before.File[i];
    if (!recTake(name, &now, drivers, q)) return;
    q->Kept[0] = q->Left[0] = 0;
    recSay(q, "undone", reason, about, error);
}
