/* Win32 registry and SYSTEM file operations shared by HOSTCTL and WKN6A32.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

static int diskMakeTemp(void *context, const char *folder, char *out)
{
    (void)context;
    return GetTempFileName(folder, "STR", 0, out) != 0;     /* creates the file, so the name is ours alone */
}

static int diskMoveNew(void *context, const char *from, const char *to)
{
    (void)context;
    return MoveFile(from, to) != 0;         /* no MOVEFILE_REPLACE_EXISTING: it fails when TO exists */
}

static int diskRemove(void *context, const char *path)
{
    (void)context;
    return DeleteFile(path) != 0;
}

static int adoptionQueryValue(HKEY key, const char *name, HcValue *v, unsigned char **largeData)
{
    DWORD size = sizeof(v->data), type = 0;
    LONG r;
    v->largeData = NULL;
    v->size = 0;
    if (!key) return 0;
    r = RegQueryValueEx(key, name, NULL, &type, v->data, &size);
    /* Even a malformed override must be saved exactly until rollback is
     * no longer possible. Its registry type and size are unrestricted. */
    if (r == ERROR_MORE_DATA && largeData) {
        unsigned char *data;
        r = RegQueryValueEx(key, name, NULL, &type, NULL, &size);
        if (r != ERROR_SUCCESS) return r == ERROR_FILE_NOT_FOUND ? 0 : -1;
        data = (unsigned char *)malloc(size ? size : 1);
        if (!data) return -1;
        r = RegQueryValueEx(key, name, NULL, &type, data, &size);
        if (r == ERROR_SUCCESS) {
            free(*largeData);
            v->largeData = *largeData = data;
        } else free(data);
    }
    if (r == ERROR_FILE_NOT_FOUND) return 0;
    if (r != ERROR_SUCCESS) return -1;
    v->type = type; v->size = size;
    return 1;
}

static int adoptionSetValue(HKEY key, const char *name, const HcValue *v)
{
    LONG r;
    if (v->present && !v->largeData && v->size > sizeof(v->data)) return 0;
    r = v->present ? RegSetValueEx(key, name, 0, v->type,
                                       v->largeData ? v->largeData : v->data, v->size)
                        : RegDeleteValue(key, name);
    return r == ERROR_SUCCESS || (!v->present && r == ERROR_FILE_NOT_FOUND);
}

/* Read a whole adoption input from a handle just opened by the caller. */
static unsigned char *readWholeHandle(HANDLE file, unsigned long *length)
{
    DWORD size, high = 0, got = 0;
    unsigned char *data;

    size = GetFileSize(file, &high);
    if (high || size > HC_ADOPTION_FILE_CAP) return NULL;
    data = (unsigned char *)malloc(size ? size : 1);
    if (data && (!ReadFile(file, data, size, &got, NULL) || got != size)) {
        free(data);
        return NULL;
    }
    if (data) *length = size;
    return data;
}

/* The caller frees the buffer and closes any returned handle. */
static unsigned char *readWholeFileHeld(const char *path, unsigned long *length, int *absent,
                                        HANDLE *held)
{
    HANDLE file = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    unsigned char *data;
    if (absent) *absent = 0;
    if (file == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        if (absent) *absent = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
        return NULL;
    }
    data = readWholeHandle(file, length);
    if (data && held) *held = file;
    else CloseHandle(file);
    return data;
}

static unsigned char *readWholeFile(const char *path, unsigned long *length, int *absent)
{
    return readWholeFileHeld(path, length, absent, NULL);
}

typedef struct {
    HKEY key;
    unsigned char *reportData;
    HANDLE images[3]; /* installed image, supplied image, borrowed companion */
    unsigned imageCount;
} NetAdoptionKeys;

static unsigned char *netReadHeld(NetAdoptionKeys *keys, const char *path,
                                   unsigned long *length, int *absent)
{
    unsigned char *data;
    if (absent) *absent = 0;
    if (keys->imageCount == sizeof(keys->images) / sizeof(keys->images[0])) return NULL;
    data = readWholeFileHeld(path, length, absent, &keys->images[keys->imageCount]);
    if (data) ++keys->imageCount;
    return data;
}

#ifndef WK_N6_NETDI_DLL
static unsigned char *netAdoptionReadFile(void *context, const char *path, unsigned long *length)
{
    return netReadHeld(context, path, length, NULL);
}
#endif

static int netShortCompanion(const char *path, char *leaf, unsigned capacity)
{
    WIN32_FIND_DATAA file;
    HANDLE search;
    const char *name;
    size_t length;
    /* HOSTCTL also loads on NT 3.1. FindFirstFileA supplies the DOS leaf
     * without adding a dependency on GetShortPathNameA. */
    search = FindFirstFileA(path, &file);
    if (search == INVALID_HANDLE_VALUE) return 0;
    FindClose(search);
    name = file.cAlternateFileName[0] ? file.cAlternateFileName : file.cFileName;
    length = strlen(name);
    if (length >= capacity) return 0;
    memcpy(leaf, name, length + 1);
    return (int)length;
}

typedef struct {
    NetAdoptionKeys keys;
    char system[MAX_PATH];
    const HcN6Scheme *scheme;
} Ndis6NetKeys;

/* The callback's Enum identity is package state under Ndi (each scheme's
 * Ndi\ name). The other values keep their types and contents on the Net key. */
static int ndis6NetValue(HKEY key, const char *name, HcValue *value, const HcValue *write)
{
    HKEY ndi;
    LONG rc;
    int result;
    if (strncmp(name, "Ndi\\", 4))
        return write ? adoptionSetValue(key, name, write) : adoptionQueryValue(key, name, value, NULL);
    rc = RegOpenKeyEx(key, "Ndi", 0, write ? KEY_SET_VALUE : KEY_QUERY_VALUE, &ndi);
    if (rc == ERROR_FILE_NOT_FOUND) return write ? !write->present : 0;
    if (rc != ERROR_SUCCESS) return write ? 0 : -1;
    result = write ? adoptionSetValue(ndi, name + 4, write) :
        adoptionQueryValue(ndi, name + 4, value, NULL);
    RegCloseKey(ndi);
    return result;
}

static int ndis6NetRead(void *context, const char *name, HcValue *value)
{
    Ndis6NetKeys *net = context;
    return ndis6NetValue(net->keys.key, name, value, NULL);
}

static int ndis6NetWrite(void *context, const char *name, const HcValue *value)
{
    Ndis6NetKeys *net = context;
    return ndis6NetValue(net->keys.key, name, NULL, value);
}

static int ndis6NetFlush(void *context)
{
    Ndis6NetKeys *net = (Ndis6NetKeys *)context;
    return RegFlushKey(net->keys.key) == ERROR_SUCCESS;
}

static int ndis6NetExists(void *context, const char *path)
{
    DWORD error;
    (void)context;
    if (GetFileAttributes(path) != 0xffffffffUL) return 1;
    error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 0 : -1;
}

static unsigned char *ndis6NetReadFile(void *context, const char *path, unsigned long *size,
                                      int *absent, int held)
{
    Ndis6NetKeys *net = (Ndis6NetKeys *)context;
    return held ? netReadHeld(&net->keys, path, size, absent) : readWholeFile(path, size, absent);
}

static int ndis6NetStage(void *context, char *temp, const unsigned char *data, unsigned long size)
{
    Ndis6NetKeys *net = (Ndis6NetKeys *)context;
    DWORD written = 0;
    HANDLE file;
    int ok = 0;
    if (!data || !size || size > HC_ADOPTION_FILE_CAP ||
        !diskMakeTemp(context, net->system, temp)) {
        *temp = 0;
        return 0;
    }
    file = CreateFile(temp, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        ok = WriteFile(file, data, (DWORD)size, &written, NULL) && written == size &&
            FlushFileBuffers(file);
        CloseHandle(file);
    }
    return ok;
}

static int ndis6NetPlace(void *context, const char *temp, const char *path)
{
    return strlen(path) < MAX_PATH && diskMoveNew(context, temp, path);
}

/* PATH holds exactly DATA, read under a handle that shares nothing: no
 * other open can write, rename or delete the file meanwhile. */
static int ndis6NetSameHeld(const char *path, const unsigned char *data, unsigned long size)
{
    HANDLE file = CreateFile(path, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    unsigned long length = 0;
    unsigned char *bytes;
    int same;
    if (file == INVALID_HANDLE_VALUE) return 0;
    bytes = readWholeHandle(file, &length);
    same = bytes && length == size && !memcmp(bytes, data, size);
    free(bytes);
    CloseHandle(file);
    return same;
}

/* 9x renames no open file, so the exclusive compare cannot span the
 * rename. The second compare, at a fresh name nothing else uses, proves
 * that the file set aside is the one verified; a file swapped in between
 * goes back under PATH. */
/* A plain file: a read-only one would make the later DeleteFile of
 * rollback or release fail for good. */
static int ndis6NetPlain(const char *path)
{
    DWORD attributes = GetFileAttributes(path);
    return attributes != 0xffffffffUL &&
        !(attributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY));
}

static int ndis6NetRetire(void *context, const char *path, const unsigned char *data,
                          unsigned long size, char *staged)
{
    Ndis6NetKeys *net = (Ndis6NetKeys *)context;
    *staged = 0;
    if (!data || strlen(path) >= MAX_PATH || !ndis6NetPlain(path) ||
        !ndis6NetSameHeld(path, data, size)) return 0;
    if (!diskMakeTemp(context, net->system, staged)) {
        *staged = 0;
        return 0;
    }
    /* GetTempFileName made the name; free it for the no-replace move. */
    if (!DeleteFile(staged) || !diskMoveNew(context, path, staged)) {
        *staged = 0;
        return 0;
    }
    if (ndis6NetPlain(staged) && ndis6NetSameHeld(staged, data, size)) return 1;
    if (diskMoveNew(context, staged, path)) {
        *staged = 0;
        return 0;
    }
    return -1;
}

static int ndis6NetGuid(char *text, unsigned capacity)
{
    typedef HRESULT (WINAPI *CreateGuid)(GUID *);
    HMODULE ole;
    CreateGuid create;
    GUID guid;
    int result;
    if (capacity < HC_N6_GUID_CAP) return 0;
    ole = LoadLibraryA("OLE32.DLL");
    if (!ole) return 0;
    create = (CreateGuid)GetProcAddress(ole, "CoCreateGuid");
    result = create && create(&guid) == 0;
    FreeLibrary(ole);
    if (result)
        sprintf(text, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
            (unsigned long)guid.Data1, (unsigned)guid.Data2, (unsigned)guid.Data3,
            (unsigned)guid.Data4[0], (unsigned)guid.Data4[1], (unsigned)guid.Data4[2],
            (unsigned)guid.Data4[3], (unsigned)guid.Data4[4], (unsigned)guid.Data4[5],
            (unsigned)guid.Data4[6], (unsigned)guid.Data4[7]);
    return result;
}

static int ndis6NetSystem(DWORD version)
{
    HKEY key;
    HcValue value;
    int result;
    /* Setup's VersionNumber convention also handles WinVer reporting Me
     * as Windows 98 (installer/setup_system.nsh). */
    if ((version & 0x800000ffUL) != 0x80000004UL) return 0;
    if (RegOpenKey(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows\\CurrentVersion", &key) == ERROR_SUCCESS) {
        memset(&value, 0, sizeof(value));
        result = adoptionQueryValue(key, "VersionNumber", &value, NULL);
        RegCloseKey(key);
        value.present = result == 1;
        if (value.type == REG_SZ && hcString(&value))
            return HcNdis6NetSystem(version, (const char *)value.data);
    }
    return HcNdis6NetSystem(version, NULL);
}

/* The Enum path and the selected INF come from the callback's DEVICE_INFO.
 * The transaction rechecks the link after taking the common mutex. */
#define N6_NET_MUTEX "WINWDM-NDIS51-Transaction"
#define N6_NET_CLASS "System\\CurrentControlSet\\Services\\Class\\Net"
#define N6_RUN_SERVICES_ONCE "Software\\Microsoft\\Windows\\CurrentVersion\\RunServicesOnce"

static int ndis6EnumPath(const char *identity)
{
    const char *p, *part;
    unsigned parts = 0;
    if (!identity || strlen(identity) >= HC_N6_IDENTITY_CAP || strnicmp(identity, "Enum\\", 5)) return 0;
    for (p = part = identity + 5; ; ++p) {
        if (*p == '\\' || !*p) {
            if (p == part || (p - part == 1 && *part == '.') ||
                (p - part == 2 && part[0] == '.' && part[1] == '.')) return 0;
            ++parts;
            if (!*p) break;
            part = p + 1;
        } else if ((unsigned char)*p < 32 || *p == '/') return 0;
    }
    return parts >= 3;
}

/* Return 1 for this exact link, 0 for a vanished/rebound Enum instance,
 * and -1 for an unreadable link. */
static int ndis6EnumLink(const char *identity, const char *instance)
{
    HKEY key;
    LONG rc;
    HcValue driver;
    char expected[] = "Net\\0000";
    if (!hcN6Instance(instance) || !ndis6EnumPath(identity)) return -1;
    rc = RegOpenKey(HKEY_LOCAL_MACHINE, identity, &key);
    if (rc != ERROR_SUCCESS) return rc == ERROR_FILE_NOT_FOUND ? 0 : -1;
    driver.present = adoptionQueryValue(key, "Driver", &driver, NULL);
    RegCloseKey(key);
    if (driver.present <= 0) return driver.present;
    if (driver.type != REG_SZ || !hcString(&driver)) return -1;
    memcpy(expected + 4, instance, 4);
    return hcSame(expected, (const char *)driver.data);
}

/* Only the selected Enum instance may name this Net number. A second
 * link makes an apparently valid software key ambiguous. */
static int ndis6EnumOther(HKEY key, char *path, unsigned length, const char *expected,
                          const char *skip, unsigned depth)
{
    HcValue driver;
    HKEY child;
    LONG rc;
    DWORD index;
    char name[256];
    if (depth > 8) return -1;
    driver.present = adoptionQueryValue(key, "Driver", &driver, NULL);
    if (driver.present < 0) return -1;
    if (driver.present && driver.type == REG_SZ && hcString(&driver) &&
        hcSame((const char *)driver.data, expected) && (!skip || !hcSame(path, skip))) return 1;
    for (index = 0; ; ++index) {
        size_t count;
        int other;
        rc = RegEnumKey(key, index, name, sizeof(name));
        if (rc == ERROR_NO_MORE_ITEMS) return 0;
        if (rc != ERROR_SUCCESS) return -1;
        count = strlen(name);
        if (length + count + 2 > 256 || RegOpenKey(key, name, &child) != ERROR_SUCCESS) return -1;
        path[length] = '\\';
        memcpy(path + length + 1, name, count + 1);
        other = ndis6EnumOther(child, path, length + (unsigned)count + 1, expected, skip, depth + 1);
        path[length] = 0;
        RegCloseKey(child);
        if (other) return other;
    }
}

static int ndis6EnumReferences(const char *instance, const char *skip)
{
    HKEY root;
    char path[256] = "Enum", expected[] = "Net\\0000";
    int result;
    LONG rc;
    if (!hcN6Instance(instance)) return -1;
    rc = RegOpenKey(HKEY_LOCAL_MACHINE, path, &root);
    if (rc != ERROR_SUCCESS) return rc == ERROR_FILE_NOT_FOUND ? 0 : -1;
    memcpy(expected + 4, instance, 4);
    result = ndis6EnumOther(root, path, 4, expected, skip, 0);
    RegCloseKey(root);
    return result;
}

static const HcN6Scheme *ndis6Scheme(const Ndis6NetKeys *net)
{
    return net->scheme ? net->scheme : &hcN6Schemes[HC_N6_SCHEME_NDIS6];
}

/* 1 present, 0 absent, -1 unreadable, whatever its type or size. */
static int ndis6Present(HKEY key, const char *name)
{
    DWORD size;
    LONG rc = RegQueryValueEx(key, name, NULL, NULL, NULL, &size);
    return rc == ERROR_SUCCESS ? 1 : rc == ERROR_FILE_NOT_FOUND ? 0 : -1;
}

/* The scheme an instance's records belong to (record 0148, section 3.3):
 * the one whose cleanup record or intent is present, the NDIS 6 one when
 * neither is; -1 when both are, or a value cannot be read. */
static int ndis6SchemeOf(HKEY key)
{
    int i, kind = HC_N6_SCHEME_NDIS6, seen = 0;
    for (i = 0; i < HC_N6_SCHEMES; ++i) {
        int intent = ndis6Present(key, hcN6Schemes[i].intent);
        int record = ndis6Present(key, hcN6Schemes[i].values[HC_N6_CLEANUP]);
        if (intent < 0 || record < 0) return -1;
        if (intent || record) {
            if (seen++) return -1;
            kind = i;
        }
    }
    return kind;
}

static int ndis6NetIntent(void *context, int mode, unsigned char *bytes, unsigned *size)
{
    Ndis6NetKeys *net = context;
    HKEY key = net->keys.key;
    const char *name = ndis6Scheme(net)->intent;
    LONG error;
    if (!key) return -1;
    if (mode == HC_N6_INTENT_WRITE)
        return RegSetValueEx(key, name, 0, REG_BINARY, bytes, *size) == ERROR_SUCCESS ? 1 : -1;
    if (mode == HC_N6_INTENT_CLEAR) {
        error = RegDeleteValue(key, name);
        return error == ERROR_SUCCESS || error == ERROR_FILE_NOT_FOUND ? 1 : -1;
    }
    {
        DWORD count = *size, type;
        error = RegQueryValueEx(key, name, NULL, &type, bytes, &count);
        if (error == ERROR_FILE_NOT_FOUND) return 0;
        if (error != ERROR_SUCCESS || type != REG_BINARY || count < 8 || count > *size) return -1;
        if (bytes[7]) {
            char instance[5];
            if (!memchr(bytes + 7, 0, count - 7)) return -1;
            memcpy(instance, bytes + 2, 4);
            instance[4] = 0;
            if (ndis6EnumLink((const char *)bytes + 7, instance) != 1) return -1;
        }
        *size = count;
        return 1;
    }
}

static int ndis6PendingRead(HKEY key, const char *instance, HcValue *record,
                            char *identity, unsigned capacity)
{
    unsigned char data[HC_N6_PENDING_CAP];
    DWORD type, size = sizeof(data);
    LONG rc = RegQueryValueEx(key, instance, NULL, &type, data, &size);
    if (rc == ERROR_FILE_NOT_FOUND) return 0;
    if (rc != ERROR_SUCCESS || type != REG_BINARY || size > sizeof(data) ||
        !hcN6PendingDecode(data, size, record, identity, capacity)) return -1;
    return ndis6EnumPath((const char *)data) ? 1 : -1;
}

static int ndis6PendingIn(const HcN6Scheme *k, const char *instance)
{
    HKEY key;
    LONG rc;
    HcValue record;
    rc = RegOpenKey(HKEY_LOCAL_MACHINE, k->pending, &key);
    if (rc != ERROR_SUCCESS) return rc == ERROR_FILE_NOT_FOUND ? 0 : -1;
    rc = ndis6PendingRead(key, instance, &record, NULL, 0);
    RegCloseKey(key);
    return (int)rc;
}

/* A pending removal of either scheme holds the Net number. */
static int ndis6Pending(void *context, const char *instance)
{
    int i, result = 0;
    (void)context;
    for (i = 0; i < HC_N6_SCHEMES; ++i) {
        int pending = ndis6PendingIn(&hcN6Schemes[i], instance);
        if (pending < 0) return -1;
        if (pending) result = 1;
    }
    return result;
}

static int ndis6ReadNet(HKEY key, const HcN6Scheme *k, HcValue *v)
{
    unsigned i;
    for (i = 0; i < HC_N6_VALUES; ++i) {
        v[i].present = ndis6NetValue(key, k->values[i], &v[i], NULL);
        if (v[i].present < 0) return 0;
    }
    return 1;
}

static int ndis6Unmanaged(const HcValue *v)
{
    const char *driver = hcNetImage(&v[HC_N6_DRIVER]);
    const char *vxds = hcNetImage(&v[HC_N6_VXDS]);
    unsigned i;
    for (i = HC_N6_SAVED_DRIVER; i < HC_N6_VALUES; ++i)
        if (i != HC_N6_GUID && v[i].present) return 0;
    return (!v[HC_N6_DRIVER].present || (driver && !hcN6PrivateLeaf(driver))) &&
        (!v[HC_N6_VXDS].present || (vxds && !hcN6PrivateLeaf(vxds)));
}

/* The system is Me: the NDIS 5 companion keeps Me's native providers.
 * Setup's VersionNumber convention, then GetVersion's minor version. */
static int ndis6NetMe(void)
{
    HKEY key;
    HcValue value;
    if (RegOpenKey(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows\\CurrentVersion", &key) == ERROR_SUCCESS) {
        memset(&value, 0, sizeof(value));
        value.present = adoptionQueryValue(key, "VersionNumber", &value, NULL) == 1;
        RegCloseKey(key);
        if (value.present && value.type == REG_SZ && hcString(&value))
            return !strncmp((const char *)value.data, "4.90.", 5);
    }
    return ((GetVersion() >> 8) & 0xff) == 90;
}

#ifdef WK_N6_NETDI_DLL
/* Native removal after a failed fresh install must leave recovery state
 * reachable and must never retire an adapter that already has an owner
 * under either scheme. */
static int ndis6CanUndoNative(const char *target, const char *identity)
{
    char path[512];
    HKEY key;
    HcValue *values;
    int result, i;
    if (!HcNdis51VersionKey(path, target, 1) || ndis6EnumLink(identity, target) != 1 ||
        ndis6EnumReferences(target, identity) != 0 || ndis6Pending(NULL, target) != 0 ||
        RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return 0;
    values = hcN6AllocValues(HC_N6_VALUES);
    result = values != NULL;
    for (i = 0; result && i < HC_N6_SCHEMES; ++i)
        result = ndis6Present(key, hcN6Schemes[i].intent) == 0 &&
            ndis6ReadNet(key, &hcN6Schemes[i], values) && ndis6Unmanaged(values);
    free(values);
    RegCloseKey(key);
    return result;
}
#endif

static int ndis6OtherIntent(HKEY key, const HcN6Scheme *k, const char *instance,
                            const HcValue *record, int owner)
{
    DWORD type, size = 0, capacity;
    LONG rc = RegQueryValueEx(key, k->intent, NULL, &type, NULL, &size);
    unsigned char *buf;
    HcValue *values;
    const char *staged[HC_N6_FILES];
    int result = -1;
    if (rc == ERROR_FILE_NOT_FOUND) return 0;
    if (rc != ERROR_SUCCESS || type != REG_BINARY || size < 8 || size > HC_N6_INTENT_CAP) return -1;
    if (owner) return 1;
    capacity = size;
    buf = malloc(capacity);
    values = hcN6AllocValues(2 * HC_N6_VALUES);
    if (buf && values && RegQueryValueEx(key, k->intent, NULL, &type, buf, &size) == ERROR_SUCCESS &&
        type == REG_BINARY && size <= capacity && hcN6IntentDecode(buf, size, instance, NULL, values, staged))
        result = hcN6SameCompanion(&values[HC_N6_VALUES + HC_N6_CLEANUP], record);
    free(values);
    free(buf);
    return result;
}

/* Every other Net instance is read under both schemes, so that neither
 * scheme reuses or deletes a companion the other references. */
static int ndis6NetOwners(void *context, const char *instance, const HcValue *record, const char *dos, int sharing)
{
    Ndis6NetKeys *net = context;
    HKEY root, key;
    HcValue *v;
    LONG rc;
    DWORD i, capacity;
    char name[256], path[512], paths[HC_N6_FILES][HC_PATH_CAP], stub[13];
    HcN6NetOps files;
    int found = 0, state, journal, s;
    const char *leaf;
    if (!hcN6ValidRecord(record) || !hcN6Instance(instance)) return -1;
    leaf = (const char *)record->data + HC_N6_FILE_LEAF;
    memset(&files, 0, sizeof(files));
    files.context = net;
    files.readFile = ndis6NetReadFile;
    v = hcN6AllocValues(HC_N6_VALUES);
    if (!v) return -1;
    rc = RegOpenKey(HKEY_LOCAL_MACHINE, N6_NET_CLASS, &root);
    if (rc != ERROR_SUCCESS && rc != ERROR_FILE_NOT_FOUND) goto error;
    if (rc == ERROR_SUCCESS) {
        for (i = 0; ; ++i) {
            rc = RegEnumKey(root, i, name, sizeof(name));
            if (rc == ERROR_NO_MORE_ITEMS) break;
            if (rc != ERROR_SUCCESS) goto close_error;
            if (!strcmp(name, instance)) continue;
            if (!HcNdis51VersionKey(path, name, 1)) continue;
            if (RegOpenKey(root, name, &key) != ERROR_SUCCESS) goto close_error;
            for (s = 0; s < HC_N6_SCHEMES; ++s) {
                const HcN6Scheme *k = &hcN6Schemes[s];
                state = ndis6ReadNet(key, k, v) ? hcN6Owner(k, v, name, record, dos, sharing) : -1;
                journal = state < 0 ? -1 : ndis6OtherIntent(key, k, name, record, state);
                if (journal || state < 0) break;
                if (!state) continue;
                if (v[HC_N6_DEVICE].present &&
                    (!ndis6EnumPath((const char *)v[HC_N6_DEVICE].data) ||
                     (sharing && ndis6EnumLink((const char *)v[HC_N6_DEVICE].data, name) != 1))) {
                    state = -1;
                    break;
                }
                if (v[HC_N6_IMAGE].present) {
                    hcN6Stub(stub, k, name);
                    if (!hcN6Paths(net->system, leaf, stub, paths) ||
                        hcN6CheckOwned(&files, paths[HC_N6_STUB_FILE], &v[HC_N6_CLEANUP],
                                       HC_N6_STUB_FILE) != 1) {
                        state = -1;
                        break;
                    }
                }
                found = 1;
            }
            RegCloseKey(key);
            if (s < HC_N6_SCHEMES) goto close_error;
        }
        RegCloseKey(root);
    }
    for (s = 0; s < HC_N6_SCHEMES; ++s) {
        rc = RegOpenKey(HKEY_LOCAL_MACHINE, hcN6Schemes[s].pending, &root);
        if (rc == ERROR_FILE_NOT_FOUND) continue;
        if (rc != ERROR_SUCCESS) goto error;
        for (i = 0; ; ++i) {
            HcValue pending;
            capacity = sizeof(name);
            rc = RegEnumValue(root, i, name, &capacity, NULL, NULL, NULL, NULL);
            if (rc == ERROR_NO_MORE_ITEMS) break;
            if (rc == ERROR_MORE_DATA) continue;
            if (rc != ERROR_SUCCESS) goto close_error;
            if (!hcN6Instance(name)) continue;
            if (!strcmp(name, instance)) continue;
            if (ndis6PendingRead(root, name, &pending, NULL, 0) != 1) goto close_error;
            state = hcN6PendingOwner(&pending, record, sharing);
            if (state < 0) goto close_error;
            if (state) found = 1;
        }
        RegCloseKey(root);
    }
    free(v);
    return found;
close_error:
    RegCloseKey(root);
error:
    free(v);
    return -1;
}

/* Every Net class key, this one and unmanaged ones included: a file one
 * of them names through hcN6FileValues is not a leftover. */
static int ndis6NetNamed(void *context, const char *const *leaves, unsigned count)
{
    HKEY root, key;
    HcValue *value;
    DWORD i;
    LONG rc;
    char name[256];
    int result = 0, j;
    (void)context;
    rc = RegOpenKey(HKEY_LOCAL_MACHINE, N6_NET_CLASS, &root);
    if (rc != ERROR_SUCCESS) return rc == ERROR_FILE_NOT_FOUND ? 0 : -1;
    value = hcN6AllocValues(1);
    if (!value) result = -1;
    for (i = 0; !result; ++i) {
        rc = RegEnumKey(root, i, name, sizeof(name));
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS || RegOpenKey(root, name, &key) != ERROR_SUCCESS) {
            result = -1;
            break;
        }
        for (j = 0; !result && hcN6FileValues[j]; ++j) {
            value->present = adoptionQueryValue(key, hcN6FileValues[j], value, NULL);
            result = value->present < 0 ? -1 :
                hcN6ValueNames(hcN6FileValues[j], value, leaves, count);
        }
        RegCloseKey(key);
    }
    free(value);
    RegCloseKey(root);
    return result;
}

static const HcN6NetOps ndis6NetOperations = { NULL, ndis6NetRead, ndis6NetWrite,
    ndis6NetFlush, ndis6NetExists, ndis6NetReadFile, ndis6NetStage, ndis6NetPlace, diskRemove,
    netShortCompanion, ndis6NetGuid, ndis6NetIntent, ndis6NetOwners, NULL, ndis6Pending, NULL, 0, NULL,
    ndis6NetRetire, ndis6NetNamed };

static int ndis6NetPaths(Ndis6NetKeys *net, const char *target, char *path)
{
    UINT length;
    memset(net, 0, sizeof(*net));
    length = GetSystemDirectory(net->system, sizeof(net->system));
    return length && length < sizeof(net->system) && hcN6Instance(target) &&
        HcNdis51VersionKey(path, target, 1);
}

static void ndis6NetClose(Ndis6NetKeys *net)
{
    while (net->keys.imageCount) CloseHandle(net->keys.images[--net->keys.imageCount]);
    if (net->keys.key) RegCloseKey(net->keys.key);
}

static int ndis6String(HKEY key, const char *name, HcValue *value)
{
    value->present = adoptionQueryValue(key, name, value, NULL);
    return value->present == 1 && value->type == REG_SZ && hcString(value);
}

/* The hook's INF and section are the selected driver node, not a search
 * through other Net keys or driver descriptions. Metadata stays in Ndi:
 * exactly one of the schemes' package values names the image's SHA-256. */
static int ndis6SameFile(void *context, const char *a, const char *b)
{
    unsigned long sizeA = 0, sizeB = 0;
    unsigned char *dataA, *dataB;
    int same;
    (void)context;
    dataA = readWholeFile(a, &sizeA, NULL);
    dataB = dataA ? readWholeFile(b, &sizeB, NULL) : NULL;
    same = dataA && dataB && sizeA == sizeB && !memcmp(dataA, dataB, sizeA);
    free(dataA);
    free(dataB);
    return same;
}

/* hcN6InfMatches: 98 SE's InfPath names the INF\OTHER copy of a package
 * selected from another folder. The Windows folder is SYSTEM's parent
 * (the DLL's import list holds GetSystemDirectory only). */
static int ndis6InfMatches(const char *inf, const char *infPath)
{
    char windows[MAX_PATH];
    UINT length = GetSystemDirectory(windows, sizeof(windows));
    char *leaf;
    if (!length || length >= sizeof(windows)) windows[0] = 0;
    leaf = (char *)hcPathLeaf(windows);
    /* Keep the root's slash for C:\SYSTEM; a bare root gives no parent. */
    if (leaf == windows || !*leaf) windows[0] = 0;
    else if (leaf - windows >= 2 && leaf[-2] != ':') leaf[-1] = 0;
    else *leaf = 0;
    return hcN6InfMatches(inf, infPath, windows, ndis6SameFile, NULL);
}

static int ndis6Package(HKEY key, const char *inf, const char *section, HcValue *digest,
                        HcValue *vendor, int *kind)
{
    HKEY ndi;
    HcValue value;
    const char *const *names;
    int ok, i, found = 0;
    if (!inf || !section || !ndis6String(key, "InfPath", &value) ||
        !ndis6InfMatches(inf, (const char *)value.data) ||
        !ndis6String(key, "InfSection", &value) || !hcSame((const char *)value.data, section) ||
        RegOpenKey(key, "Ndi", &ndi) != ERROR_SUCCESS) return 0;
    ok = ndis6String(ndi, "NdiInstaller", &value) &&
        hcSame((const char *)value.data, "WKN6ADPT.DLL,WkN6AdoptNdi");
    for (i = 0; ok && i < HC_N6_SCHEMES; ++i) {
        int present = ndis6Present(ndi, hcN6Schemes[i].package);
        if (present < 0 || (present && found++)) ok = 0;
        else if (present) {
            *kind = i;
            ok = ndis6String(ndi, hcN6Schemes[i].package, digest) && digest->size == 65;
        }
    }
    RegCloseKey(ndi);
    if (!ok || !found) return 0;
    names = hcN6Schemes[*kind].values;
    if (ndis6String(key, names[HC_N6_IMAGE], vendor) && hcNetImage(vendor)) return 1;
    if (ndis6String(key, names[HC_N6_DRIVER], vendor) && hcNetImage(vendor) &&
        !hcN6PrivateLeaf((const char *)vendor->data)) return 1;
    return ndis6String(key, names[HC_N6_VXDS], vendor) && hcNetImage(vendor) != NULL;
}

/* Both callers already hold WINWDM-NDIS51-Transaction. A manual adoption
 * (SOURCE) is the NDIS 6 scheme's; a release takes the instance's scheme. */
static int ndis6Net(const char *target, const char *source, const char *identity,
                    const char *inf, const char *section)
{
    Ndis6NetKeys net;
    HcN6NetOps ops = ndis6NetOperations;
    char path[512], package[HC_PATH_CAP];
    const char *why = "cannot complete the Route B transaction";
    int result, kind = HC_N6_SCHEME_NDIS6;
    ops.context = &net;
    ops.identity = identity;
    if (!ndis6NetPaths(&net, target, path)) return 2;
    if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_READ | KEY_WRITE, &net.keys.key) != ERROR_SUCCESS) return 1;
    if (identity) {
        HcValue digest, vendor;
        why = "cannot verify the Net device's installed INF and binding";
        result = 0;
        if (ndis6EnumLink(identity, target) == 1 && ndis6EnumReferences(target, identity) == 0 &&
            ndis6Package(net.keys.key, inf, section, &digest, &vendor, &kind)) {
            ops.scheme = net.scheme = &hcN6Schemes[kind];
            ops.me = ndis6NetMe();
            if (hcN6PackageImage(inf, (const char *)vendor.data, package)) ops.package = package;
            result = HcNdis6NetAdopt(&ops, net.system, target, (const char *)vendor.data,
                                    (const char *)digest.data, &why);
        }
    } else {
        if (!source) kind = ndis6SchemeOf(net.keys.key);
        why = "the Net instance carries records of both schemes or cannot be read";
        result = 0;
        if (kind >= 0) {
            ops.scheme = net.scheme = &hcN6Schemes[kind];
            result = HcNdis6Net(&ops, net.system, target, source, &why);
        }
    }
    ndis6NetClose(&net);
    if (!identity) printf("ndis6 %s: %s\n", target, why);
    return result == 1 ? 0 : result < 0 ? 4 : 1;
}

#ifdef WK_N6_NETDI_DLL
static int ndis6PendingSchedule(const char *system, const HcN6Scheme *k, const char *instance)
{
    HKEY key;
    LONG rc;
    HcValue prior;
    char value[24], command[MAX_PATH + 48], exe[HC_PATH_CAP];
    if (!hcN6Instance(instance) || !hcJoin(exe, system, "WKN51\\HOSTCTL.EXE") ||
        strlen(exe) + sizeof("\"\" ndis6 settle-removed 0000") > MAX_PATH ||
        GetFileAttributes(exe) == 0xffffffffUL) return 0;
    sprintf(command, "\"%s\" ndis6 settle-removed %s", exe, instance);
    sprintf(value, "%s%s", k->removal, instance);
    rc = RegCreateKey(HKEY_LOCAL_MACHINE, N6_RUN_SERVICES_ONCE, &key);
    if (rc != ERROR_SUCCESS) return 0;
    prior.present = adoptionQueryValue(key, value, &prior, NULL);
    if (!prior.present)
        rc = RegSetValueEx(key, value, 0, REG_SZ, (const BYTE *)command, (DWORD)strlen(command) + 1);
    else if (prior.present < 0 || prior.type != REG_SZ || !hcString(&prior) ||
        !hcSame((const char *)prior.data, command)) rc = ERROR_INVALID_DATA;
    if (rc == ERROR_SUCCESS) rc = RegFlushKey(key);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

/* -1 refuses removal, 0 has nothing to capture, 1 saved a pending record. */
static int ndis6CaptureRemoval(const char *target, const char *identity)
{
    Ndis6NetKeys net;
    HcValue *v, saved;
    HKEY key;
    char path[512], old[HC_N6_IDENTITY_CAP], stub[13], paths[HC_N6_FILES][HC_PATH_CAP], dos[13];
    unsigned char data[HC_N6_PENDING_CAP];
    unsigned length;
    int result = -1, prior, kind, i;
    const HcN6Scheme *k;
    if (!ndis6NetPaths(&net, target, path) || ndis6EnumLink(identity, target) != 1 ||
        ndis6EnumReferences(target, identity) != 0 || RegOpenKey(HKEY_LOCAL_MACHINE, path, &net.keys.key) != ERROR_SUCCESS) return -1;
    v = hcN6AllocValues(HC_N6_VALUES);
    if (!v) goto done;
    kind = ndis6SchemeOf(net.keys.key);
    if (kind < 0) goto done;
    k = net.scheme = &hcN6Schemes[kind];
    if (ndis6Present(net.keys.key, k->intent) != 0 || !ndis6ReadNet(net.keys.key, k, v)) goto done;
    if (!v[HC_N6_CLEANUP].present) {
        /* Nothing of either scheme is recorded: the native removal goes on. */
        for (i = 0; i < HC_N6_SCHEMES; ++i)
            if (!ndis6ReadNet(net.keys.key, &hcN6Schemes[i], v) || !ndis6Unmanaged(v)) goto done;
        result = 0;
        goto done;
    }
    if (!hcN6ValidRecord(&v[HC_N6_CLEANUP]) ||
        (v[HC_N6_DEVICE].present && !hcN6SameDevice(&v[HC_N6_DEVICE], identity))) goto done;
    hcN6Stub(stub, k, target);
    if (!hcN6Paths(net.system, (const char *)v[HC_N6_CLEANUP].data + HC_N6_FILE_LEAF, stub, paths) ||
        !hcN6DosName(&ndis6NetOperations, paths[HC_N6_COMPANION_FILE], dos, sizeof(dos)) ||
        !v[HC_N6_IMAGE].present || hcN6Owner(k, v, target, &v[HC_N6_CLEANUP], dos, 0) != 1)
        goto done;
    length = (unsigned)strlen(identity) + 1;
    if (length > HC_N6_IDENTITY_CAP || v[HC_N6_CLEANUP].size > sizeof(data) - length) goto done;
    if (RegCreateKey(HKEY_LOCAL_MACHINE, k->pending, &key) != ERROR_SUCCESS) goto done;
    prior = ndis6PendingRead(key, target, &saved, old, sizeof(old));
    if (prior == 1 && (!hcSame(old, identity) || !hcN6Equal(&saved, &v[HC_N6_CLEANUP]))) prior = -1;
    if (prior >= 0 && ndis6PendingSchedule(net.system, k, target)) {
        memcpy(data, identity, length);
        memcpy(data + length, v[HC_N6_CLEANUP].data, v[HC_N6_CLEANUP].size);
        if (RegSetValueEx(key, target, 0, REG_BINARY, data,
            length + v[HC_N6_CLEANUP].size) == ERROR_SUCCESS && RegFlushKey(key) == ERROR_SUCCESS)
            result = 1;
    }
    RegCloseKey(key);
done:
    free(v);
    ndis6NetClose(&net);
    return result;
}

#endif

/* A failed default removal may leave the original adapter in service.
 * Cancel only if the exact routed binding survived. 1: no capture of K
 * is left. */
static int ndis6CancelIn(const HcN6Scheme *k, HKEY net, const char *target, const char *identity,
                         HcValue *v)
{
    HcValue saved;
    HKEY key;
    char old[HC_N6_IDENTITY_CAP];
    int result = 0, prior;
    LONG rc = RegOpenKeyEx(HKEY_LOCAL_MACHINE, k->pending, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &key);
    if (rc == ERROR_FILE_NOT_FOUND) return 1;
    if (rc != ERROR_SUCCESS) return 0;
    prior = ndis6PendingRead(key, target, &saved, old, sizeof(old));
    if (!prior) result = 1;
    if (prior == 1 && hcSame(old, identity) && ndis6ReadNet(net, k, v) &&
        v[HC_N6_IMAGE].present &&
        (!v[HC_N6_DEVICE].present || hcN6SameDevice(&v[HC_N6_DEVICE], identity)) &&
        hcN6Owner(k, v, target, &saved, NULL, 0) == 1 &&
        hcN6Equal(&saved, &v[HC_N6_CLEANUP]))
        result = RegDeleteValue(key, target) == ERROR_SUCCESS && RegFlushKey(key) == ERROR_SUCCESS;
    RegCloseKey(key);
    return result;
}

static int ndis6CancelRemoval(const char *target, const char *identity)
{
    Ndis6NetKeys net;
    HcValue *v;
    char path[512];
    int result = 0, i;
    if (!ndis6NetPaths(&net, target, path) || ndis6EnumLink(identity, target) != 1 ||
        RegOpenKey(HKEY_LOCAL_MACHINE, path, &net.keys.key) != ERROR_SUCCESS) return 0;
    v = hcN6AllocValues(HC_N6_VALUES);
    if (v) {
        result = 1;
        for (i = 0; i < HC_N6_SCHEMES; ++i)
            if (!ndis6CancelIn(&hcN6Schemes[i], net.keys.key, target, identity, v)) result = 0;
    }
    free(v);
    ndis6NetClose(&net);
    return result;
}

#ifndef WK_N6_NETDI_DLL
/* RunServicesOnce reaches this after restart. A reused class key stays
 * untouched. An exact old record can be released if nothing in Enum links
 * to it, even when native removal left the software key behind. */
static int ndis6SettleIn(const HcN6Scheme *k, const char *target)
{
    Ndis6NetKeys net;
    HcN6NetOps ops = ndis6NetOperations;
    HKEY key;
    HcValue record, *current = NULL;
    char path[512], identity[HC_N6_IDENTITY_CAP], stub[13], paths[HC_N6_FILES][HC_PATH_CAP];
    const char *leaf;
    LONG rc;
    int prior, result = 4;
    const char *why;
    if (!ndis6NetPaths(&net, target, path)) return 2;
    net.scheme = ops.scheme = k;
    rc = RegOpenKeyEx(HKEY_LOCAL_MACHINE, k->pending, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &key);
    if (rc != ERROR_SUCCESS) return rc == ERROR_FILE_NOT_FOUND ? 0 : 4;
    prior = ndis6PendingRead(key, target, &record, identity, sizeof(identity));
    if (!prior) { result = 0; goto done; }
    if (prior < 0) goto done;
    hcN6Stub(stub, k, target);
    ops.context = &net;
    ops.identity = identity;
    rc = RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_READ | KEY_WRITE, &net.keys.key);
    if (rc == ERROR_SUCCESS) {
        int link = ndis6EnumLink(identity, target);
        if (ndis6Present(net.keys.key, k->intent) != 0) goto done;
        if (link == 1) {
            /* Power may have failed after capture but before native removal. */
            if (ndis6CancelRemoval(target, identity)) result = 0;
            goto done;
        }
        if (link < 0 || ndis6EnumReferences(target, NULL) != 0) goto done;
        current = hcN6AllocValues(2 * HC_N6_VALUES);
        if (!current || !ndis6ReadNet(net.keys.key, k, current)) goto done;
        if (current[HC_N6_CLEANUP].present) {
            const HcValue *live = &current[HC_N6_CLEANUP];
            if (!hcN6ValidRecord(live) || live->size != record.size ||
                memcmp(live->data + 1, record.data + 1, record.size - 1) ||
                hcN6Release(&ops, net.system, target, stub, current, current + HC_N6_VALUES, &why) != 1)
                goto done;
            goto clear;
        }
        if (!ndis6Unmanaged(current)) goto done;
    } else if (rc != ERROR_FILE_NOT_FOUND || ndis6EnumReferences(target, NULL) != 0) goto done;
    leaf = (const char *)record.data + HC_N6_FILE_LEAF;
    if (hcN6PrivateLeaf(leaf) || !hcN6Paths(net.system, leaf, stub, paths)) goto done;
    if (!hcN6RemoveFiles(&ops, paths, &record, target, 0)) goto done;
clear:
    if (RegDeleteValue(key, target) == ERROR_SUCCESS && RegFlushKey(key) == ERROR_SUCCESS)
        result = 0;
done:
    free(current);
    if (result) printf("ndis6 %s: pending removal retained; check device and files\n", target);
    RegCloseKey(key);
    ndis6NetClose(&net);
    return result;
}

/* Each scheme's pending record of the Net number (record 0148). */
static int ndis6SettleRemoved(const char *target)
{
    int i, result = 0;
    for (i = 0; i < HC_N6_SCHEMES; ++i) {
        int settled = ndis6SettleIn(&hcN6Schemes[i], target);
        if (settled > result) result = settled;
    }
    return result;
}

/* Release first settles a pending removal of the instance, as the restart
 * would: a failed boot finisher is not scheduled again, and the pending
 * value alone would refuse the release. A class key still managed after
 * the settle (the adapter was not removed after all) is then released. */
static int ndis6Release(const char *target)
{
    char path[512];
    HKEY key;
    int result = ndis6Pending(NULL, target);
    if (result < 0) {
        printf("ndis6 %s: cannot read pending Net removal\n", target);
        return 4;
    }
    if (!result) return ndis6Net(target, NULL, NULL, NULL, NULL);
    result = ndis6SettleRemoved(target);
    if (result) return result;
    if (HcNdis51VersionKey(path, target, 1) &&
        RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key) == ERROR_SUCCESS) {
        HcValue *values = hcN6AllocValues(HC_N6_VALUES);
        int managed = !values, i;
        /* Managed under any scheme, as ndis6CanUndoNative reads it (record 0148). */
        for (i = 0; !managed && i < HC_N6_SCHEMES; ++i)
            managed = !ndis6ReadNet(key, &hcN6Schemes[i], values) || !ndis6Unmanaged(values);
        free(values);
        RegCloseKey(key);
        if (managed) return ndis6Net(target, NULL, NULL, NULL, NULL);
    }
    printf("ndis6 %s: pending removal settled\n", target);
    return 0;
}
#endif
