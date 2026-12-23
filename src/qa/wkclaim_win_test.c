/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* Exercise the Win32 journal codec and file holds without touching HKLM. */
#include <windows.h>
#include <string.h>
#include <setjmp.h>

static DWORD test_version = 0x0105;
#define GetVersion() test_version

/* Registry calls in the included implementation operate on this fixture.
 * File claims still use the native file APIs in the scratch directory. */
typedef struct {
    char name[32];
    DWORD type, size;
    BYTE data[1024];
} TestValue;

typedef struct {
    char path[MAX_PATH];
    TestValue values[20];
} TestKey;

static TestKey registry[48], durable[2][48], before[48];
static unsigned flush_count, fail_flush_at, fail_flush_more; /* and as many after it */
static int scm_marked, owner_marked;
static int durable_scm_marked, durable_owner_marked;
static int refuse_service_write_open;
/* The publication guard's seam: whether the SCM lock is held, whether
 * WDMHOST runs, and each deletion made without the lock while the guard is
 * owed (NT 3.x with no snapshot). */
static int guard_locked, guard_host = 1, guard_owed, guard_violations, guard_takes;
/* The order of the writes the NT 3.x install makes (record 0101, amendment
 * for NT 3.1 to 3.51, "The route WKWDFX writes"): the route values,
 * ActiveBuild, KitRoot, the journal record and the volume flushes, each
 * named once it is written; and the flushes of one key made to fail. */
static char write_log[2048];
static const char *fail_flush_path;
static unsigned fail_flush_left;
/* Route-wide writes (Route, PendingRoute, RouteSetBy, ActiveBuild) made
 * without the service database lock while watched. */
static int route_watch, route_violations;

static int route_wide(const char *path, const char *name)
{
    return !strcmp(path, "SYSTEM\\CurrentControlSet\\Control\\WkWdf") &&
           (!strcmp(name, "Route") || !strcmp(name, "PendingRoute") || !strcmp(name, "RouteSetBy") ||
            !strcmp(name, "ActiveBuild"));
}

static void log_write(const char *what)
{
    if (strlen(write_log) + strlen(what) + 2 < sizeof(write_log)) {
        strcat(write_log, what);
        strcat(write_log, ";");
    }
}
static const char *system_fixture, *fail_key, *fail_value;
static PSID fixture_owner;
static ACL fixture_acl;

static TestKey *find_key(const char *path, int create)
{
    TestKey *empty = NULL;
    unsigned i;
    char parent[MAX_PATH], *cut;

    for (i = 0; i < sizeof(registry) / sizeof(registry[0]); ++i)
        if (!registry[i].path[0]) {
            if (!empty)
                empty = &registry[i];
        } else if (!strcmp(registry[i].path, path)) {
            return &registry[i];
        }
    if (!create || !empty || strlen(path) >= sizeof(parent))
        return NULL;
    strcpy(empty->path, path);
    strcpy(parent, path);
    cut = strrchr(parent, '\\');
    if (cut) {
        *cut = '\0';
        if (!find_key(parent, 1)) {
            empty->path[0] = '\0';
            return NULL;
        }
    }
    return empty;
}

static TestValue *find_value(TestKey *key, const char *name, int create)
{
    TestValue *empty = NULL;
    unsigned i;

    for (i = 0; i < sizeof(key->values) / sizeof(key->values[0]); ++i)
        if (!key->values[i].name[0]) {
            if (!empty)
                empty = &key->values[i];
        } else if (!strcmp(key->values[i].name, name)) {
            return &key->values[i];
        }
    if (!create || !empty || strlen(name) >= sizeof(empty->name))
        return NULL;
    strcpy(empty->name, name);
    return empty;
}

static LONG test_open(const char *path, HKEY *key, int create)
{
    *key = (HKEY)find_key(path, create);
    return *key ? ERROR_SUCCESS : ERROR_FILE_NOT_FOUND;
}

static LONG test_query(HKEY handle, const char *name, DWORD *type, BYTE *data, DWORD *size)
{
    TestValue *v = find_value((TestKey *)handle, name, 0);
    LONG rc = ERROR_SUCCESS;

    if (!v)
        return ERROR_FILE_NOT_FOUND;
    if (type)
        *type = v->type;
    if (data && *size < v->size)
        rc = ERROR_MORE_DATA;
    if (data && rc == ERROR_SUCCESS)
        memcpy(data, v->data, v->size);
    *size = v->size;
    return rc;
}

/* What adds to the SYSTEM hive, flushed, waits for the volume's flush: a
 * power cut before it leaves NT 3.x and 4.0 a hive its loader refuses. */
static int hive_added, hive_unsettled;
static unsigned hive_violations, hive_volumes;
static void mock_hive_volume(void)
{
    hive_unsettled = 0;
    ++hive_volumes;
}

static LONG test_set(HKEY handle, const char *name, DWORD type, const BYTE *data, DWORD size)
{
    TestKey *key = (TestKey *)handle;
    TestValue *v;

    if (fail_key && !strcmp(fail_key, key->path) && !strcmp(fail_value, name))
        return ERROR_ACCESS_DENIED;
    v = find_value(key, name, 1);
    if (!v || size > sizeof(v->data))
        return ERROR_NOT_ENOUGH_MEMORY;
    if (route_watch && !guard_locked && route_wide(key->path, name))
        ++route_violations;
    if ((!strcmp(key->path, "SYSTEM\\CurrentControlSet\\Control\\WkWdf") &&
         (!strcmp(name, "Route") || !strcmp(name, "RouteSetBy") || !strcmp(name, "ActiveBuild") ||
          !strcmp(name, "KitRoot"))) || !strcmp(name, "Prepared"))
        log_write(strcmp(name, "Prepared") ? name : "journal");
    if (!strncmp(key->path, "SYSTEM", 6)) {
        hive_violations += hive_unsettled;
        hive_added = 1;
    }
    v->type = type;
    v->size = size;
    memcpy(v->data, data, size);
    return ERROR_SUCCESS;
}

static LONG test_enum(HKEY handle, DWORD index, char *name, DWORD *size)
{
    TestKey *key = (TestKey *)handle;
    unsigned i;

    for (i = 0; i < sizeof(key->values) / sizeof(key->values[0]); ++i)
        if (key->values[i].name[0] && index-- == 0) {
            if (*size <= strlen(key->values[i].name))
                return ERROR_MORE_DATA;
            strcpy(name, key->values[i].name);
            *size = strlen(name);
            return ERROR_SUCCESS;
        }
    return ERROR_NO_MORE_ITEMS;
}

static const char *test_child(const char *parent, const char *path)
{
    size_t len = strlen(parent);

    if (!strncmp(parent, path, len) && path[len] == '\\' && !strchr(path + len + 1, '\\'))
        return path + len + 1;
    return NULL;
}

static LONG WINAPI test_enum_key(HKEY handle, DWORD index, LPSTR name, LPDWORD size,
                                 LPDWORD reserved, LPSTR class_name, LPDWORD class_size,
                                 PFILETIME last_write)
{
    TestKey *key = (TestKey *)handle;
    unsigned i;

    if (reserved || class_name || class_size || last_write)
        return ERROR_INVALID_PARAMETER;
    for (i = 0; i < sizeof(registry) / sizeof(registry[0]); ++i) {
        const char *child = test_child(key->path, registry[i].path);

        if (child && index-- == 0) {
            if (*size <= strlen(child))
                return ERROR_MORE_DATA;
            strcpy(name, child);
            *size = strlen(name);
            return ERROR_SUCCESS;
        }
    }
    return ERROR_NO_MORE_ITEMS;
}

static LONG test_info(HKEY handle, DWORD *children, DWORD *values)
{
    TestKey *key = (TestKey *)handle;
    unsigned i;

    if (children) {
        *children = 0;
        for (i = 0; i < sizeof(registry) / sizeof(registry[0]); ++i)
            if (test_child(key->path, registry[i].path))
                ++*children;
    }
    if (values) {
        *values = 0;
        for (i = 0; i < sizeof(key->values) / sizeof(key->values[0]); ++i)
            if (key->values[i].name[0])
                ++*values;
    }
    return ERROR_SUCCESS;
}

static LONG test_query_info(HKEY handle, char *class_name, DWORD *class_size, DWORD *reserved,
                            DWORD *children, DWORD *subkey_size, DWORD *class_max,
                            DWORD *values, DWORD *name_size, DWORD *data_size,
                            DWORD *security_size, FILETIME *written)
{
    /* Model the required output pointers on NT 3.1 and 3.50. */
    if (!class_name || !class_size || !*class_size || reserved || !children ||
        !subkey_size || !class_max || !values || !name_size || !data_size ||
        !security_size || !written)
        return ERROR_INVALID_PARAMETER;
    if (!handle)
        return ERROR_INVALID_HANDLE;
    return test_info(handle, children, values);
}

static LONG test_delete_value(HKEY handle, const char *name)
{
    TestKey *key = (TestKey *)handle;
    TestValue *v = find_value(key, name, 0);

    if (fail_key && !strcmp(fail_key, key->path) && !strcmp(fail_value, name))
        return ERROR_ACCESS_DENIED;
    if (!v)
        return ERROR_FILE_NOT_FOUND;
    if (route_watch && !guard_locked && route_wide(key->path, name))
        ++route_violations;
    if (guard_owed && !guard_locked && !strncmp(key->path, "SYSTEM", 6))
        ++guard_violations;
    memset(v, 0, sizeof(*v));
    return ERROR_SUCCESS;
}

static LONG test_delete_key(const char *path)
{
    TestKey *key = find_key(path, 0);
    DWORD children;

    if (!key)
        return ERROR_FILE_NOT_FOUND;
    test_info((HKEY)key, &children, NULL);
    if (children)
        return ERROR_ACCESS_DENIED;
    memset(key, 0, sizeof(*key));
    return ERROR_SUCCESS;
}

static UINT test_system_directory(char *path, UINT size)
{
    if (!system_fixture)
        return GetSystemDirectoryA(path, size);
    if (size > strlen(system_fixture))
        strcpy(path, system_fixture);
    return strlen(system_fixture);
}

static unsigned test_hive(const TestKey *key)
{
    return !strncmp(key->path, "SYSTEM", sizeof("SYSTEM") - 1);
}

static LONG test_flush(HKEY key)
{
    unsigned hive = test_hive((TestKey *)key);

    if (++flush_count == fail_flush_at) {
        if (fail_flush_more) {
            --fail_flush_more;
            ++fail_flush_at;
        }
        return ERROR_WRITE_FAULT;
    }
    if (fail_flush_left && fail_flush_path && !strcmp(((TestKey *)key)->path, fail_flush_path)) {
        --fail_flush_left;
        return ERROR_WRITE_FAULT;
    }
    memcpy(durable[hive], registry, sizeof(registry));
    if (hive) {
        hive_unsettled |= hive_added;
        hive_added = 0;
        durable_scm_marked = scm_marked;
        durable_owner_marked = owner_marked;
    }
    return ERROR_SUCCESS;
}

static void power_loss(void)
{
    unsigned hive, i, n = 0;

    memset(registry, 0, sizeof(registry));
    for (hive = 0; hive < 2; ++hive)
        for (i = 0; i < sizeof(registry) / sizeof(registry[0]); ++i) {
            TestKey *key = &durable[hive][i];

            if (key->path[0] && test_hive(key) == hive)
                registry[n++] = *key;
        }
}

static LONG test_open_access(const char *path, DWORD access, HKEY *key)
{
    if (refuse_service_write_open && (access & KEY_SET_VALUE) &&
        !strcmp(path, "SYSTEM\\CurrentControlSet\\Services\\WkWdfBoot"))
        return ERROR_ACCESS_DENIED;
    return test_open(path, key, 0);
}

#define RegOpenKeyExA(h, p, r, a, k) ((void)(h), test_open_access(p, a, k))
#define RegCreateKeyExA(h, p, r, c, o, a, s, k, d) ((void)(h), (void)(s), (void)(d), test_open(p, k, 1))
#define RegQueryValueExA(h, n, r, t, b, s) test_query(h, n, t, b, s)
#define RegSetValueExA(h, n, r, t, b, s) test_set(h, n, t, b, s)
#define RegEnumValueA(h, i, n, s, r, t, b, z) test_enum(h, i, n, s)
#define RegQueryInfoKeyA test_query_info
#define RegDeleteValueA test_delete_value
#define RegDeleteKeyA(h, p) ((void)(h), test_delete_key(p))
#define RegCloseKey(h) ((void)(h))
#define RegFlushKey test_flush
#define GetSystemDirectoryA test_system_directory

/* A volume of 8.3 names (NT 3.1's FAT) below the fixture's kit86: it
 * refuses a longer name as invalid, whatever is asked of it. */
static int short_volume;
static unsigned short_refused;

static int short_refuses(const char *path)
{
    const char *name = short_volume ? strstr(path, "\\kit86\\") : NULL;
    unsigned base = 0, extension = 0, dots = 0;

    if (!name)
        return 0;
    for (name += 7; ; ++name) {
        if (!*name || *name == '\\') {
            if (base > 8 || extension > 3 || dots > 1)
                break;
            if (!*name)
                return 0;
            base = extension = dots = 0;
        } else if (*name == '.') {
            ++dots;
        } else if (dots) {
            ++extension;
        } else {
            ++base;
        }
    }
    ++short_refused;
    SetLastError(ERROR_INVALID_NAME);
    return 1;
}

static DWORD test_attributes(const char *path)
{
    return short_refuses(path) ? INVALID_FILE_ATTRIBUTES : GetFileAttributesA(path);
}

/* The handles the implementation holds, which a reset in the middle of a
 * step has to close as the end of the process would. */
static HANDLE held[64];

static void hold_handle(HANDLE file)
{
    unsigned i;

    for (i = 0; i < sizeof(held) / sizeof(held[0]); ++i)
        if (held[i] == file)
            return;
    for (i = 0; i < sizeof(held) / sizeof(held[0]); ++i)
        if (!held[i]) {
            held[i] = file;
            return;
        }
}

static BOOL test_close(HANDLE file)
{
    unsigned i;

    for (i = 0; i < sizeof(held) / sizeof(held[0]); ++i)
        if (held[i] == file)
            held[i] = NULL;
    return CloseHandle(file);
}

static void close_held(void)
{
    unsigned i;

    for (i = 0; i < sizeof(held) / sizeof(held[0]); ++i)
        if (held[i]) {
            CloseHandle(held[i]);
            held[i] = NULL;
        }
}

static HANDLE test_file(const char *path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa,
                        DWORD how, DWORD flags, HANDLE like)
{
    HANDLE file = short_refuses(path) ? INVALID_HANDLE_VALUE :
                  CreateFileA(path, access, share, sa, how, flags, like);

    if (file != INVALID_HANDLE_VALUE)
        hold_handle(file);
    return file;
}

/* FAT's file index: the place of the directory entry, so of the folder it is
 * in and its name there; a rename changes it, and one taken back restores
 * it. The folder keeps its own place in the volume (its real index here). */
static int fat_volume;
typedef DWORD (WINAPI *FinalPathFn)(HANDLE, LPSTR, DWORD, DWORD);

static BOOL test_information(HANDLE file, BY_HANDLE_FILE_INFORMATION *info)
{
    FinalPathFn final = (FinalPathFn)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"),
                                                    "GetFinalPathNameByHandleA");
    BY_HANDLE_FILE_INFORMATION parent;
    char path[MAX_PATH + 8], *name;
    DWORD size, hash;
    HANDLE folder;

    if (!GetFileInformationByHandle(file, info))
        return FALSE;
    hold_handle(file); /* a folder made with NtCreateFile */
    if (!fat_volume)
        return TRUE;
    size = final ? final(file, path, sizeof(path), 0) : 0;
    if (!size || size >= sizeof(path) || !(name = strrchr(path, '\\')))
        return FALSE;
    if (!strstr(path, "\\kit86\\"))
        return TRUE;
    *name++ = '\0';
    folder = CreateFileA(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (folder == INVALID_HANDLE_VALUE)
        return FALSE;
    if (!GetFileInformationByHandle(folder, &parent)) {
        CloseHandle(folder);
        return FALSE;
    }
    CloseHandle(folder);
    for (hash = 5381; *name; ++name)
        hash = hash * 33 + (*name & 0xdf);
    info->nFileIndexHigh = parent.nFileIndexLow;
    info->nFileIndexLow = hash;
    return TRUE;
}

#define GetFileAttributesA test_attributes
#define CreateFileA test_file
#define GetFileInformationByHandle test_information
#define CloseHandle test_close
#include "wkwdfx/wkclaim_win.c"
#undef GetFileAttributesA
#undef CreateFileA
#undef GetFileInformationByHandle
#undef CloseHandle

#define CHECK(test) do { if (!(test)) { \
    printf("wkclaim_win_test:%d: %s\n", __LINE__, #test); return 0; \
} } while (0)

/* The rename's NtSetInformationFile: each call's buffer, length, class and
 * alignment kept; the statuses returned in turn. */
static unsigned char fake_rename_info[2][24 + 2 * (WKCLAIM_PATH + 8)];
static ULONG fake_rename_length[2], fake_rename_class[2];
static ULONG_PTR fake_rename_address[2];
static LONG fake_rename_status[2];
static unsigned fake_rename_calls;

static LONG WINAPI fake_rename(HANDLE file, IoStatus *io, void *info, ULONG length, int kind)
{
    unsigned n = fake_rename_calls++;

    (void)file;
    (void)io;
    if (n >= 2 || length > sizeof(fake_rename_info[0]))
        return (LONG)0xC0000001UL;
    memcpy(fake_rename_info[n], info, length);
    fake_rename_length[n] = length;
    fake_rename_class[n] = (ULONG)kind;
    fake_rename_address[n] = (ULONG_PTR)info;
    return fake_rename_status[n];
}

static int fake_rename_run(LONG first, unsigned calls, int ok)
{
    fake_rename_calls = 0;
    fake_rename_status[0] = first;
    fake_rename_status[1] = 0;
    return rename_open(INVALID_HANDLE_VALUE, "C:\\K") == ok && fake_rename_calls == calls;
}

static unsigned scm_stops, scm_deletes;
static int scm_present, scm_running, scm_can_stop, scm_fail_flush;
static unsigned owner_deletes, owner_queries;
static int owner_present, owner_held;

static SC_HANDLE WINAPI mock_manager(LPCSTR machine, LPCSTR database, DWORD access)
{
    if (machine || database || access != SC_MANAGER_CONNECT)
        return NULL;
    return (SC_HANDLE)&scm_present;
}

static SC_HANDLE WINAPI mock_open(SC_HANDLE manager, LPCSTR name, DWORD access)
{
    if (manager == (SC_HANDLE)&scm_present && !strcmp(name, OWN_OWNER_NAME) &&
        (access == DELETE || access == SERVICE_QUERY_STATUS)) {
        if (access == SERVICE_QUERY_STATUS)
            ++owner_queries;
        if (owner_present && !owner_marked)
            return (SC_HANDLE)&owner_present;
        SetLastError(owner_marked ? ERROR_SERVICE_MARKED_FOR_DELETE : ERROR_SERVICE_DOES_NOT_EXIST);
        return NULL;
    }
    if (manager != (SC_HANDLE)&scm_present || strcmp(name, OWN_BOOT_NAME) ||
        (access != (SERVICE_STOP | DELETE) && access != DELETE && access != SERVICE_QUERY_STATUS)) {
        SetLastError(ERROR_ACCESS_DENIED);
        return NULL;
    }
    if (!scm_present || scm_marked) {
        SetLastError(scm_marked ? ERROR_SERVICE_MARKED_FOR_DELETE : ERROR_SERVICE_DOES_NOT_EXIST);
        return NULL;
    }
    return (SC_HANDLE)&scm_running;
}

static BOOL WINAPI mock_stop(SC_HANDLE service, DWORD control, LPSERVICE_STATUS status)
{
    if (service == (SC_HANDLE)&owner_present) {
        ++scm_stops;
        SetLastError(ERROR_INVALID_SERVICE_CONTROL);
        return FALSE;
    }
    if (service != (SC_HANDLE)&scm_running || control != SERVICE_CONTROL_STOP || !status)
        return FALSE;
    {
        OwnValue v[OWN_PUBLISHER_VALUES];
        own_publisher_values(v, SERVICE_DISABLED);
        if (own_compare(&v[OWN_PUBLISHER_VALUES - 1]) != ERROR_SUCCESS) {
            SetLastError(ERROR_ACCESS_DENIED);
            return FALSE;
        }
    }
    ++scm_stops;
    if (!scm_running) {
        SetLastError(ERROR_SERVICE_NOT_ACTIVE);
        return FALSE;
    }
    if (!scm_can_stop) {
        SetLastError(ERROR_INVALID_SERVICE_CONTROL);
        return FALSE;
    }
    scm_running = 0;
    return TRUE;
}

static BOOL WINAPI mock_delete(SC_HANDLE service)
{
    if (service == (SC_HANDLE)&owner_present) {
        TestKey *boot = find_key(OWN_CONTROL "\\Boot", 0);

        if (scm_running && boot && find_value(boot, "ActiveBuild", 0)) {
            OwnValue start;

            own_value(&start, OWN_OWNER, "Start", REG_DWORD, SERVICE_DISABLED, NULL);
            if (!scm_marked || own_compare(&start) != ERROR_SUCCESS) {
                SetLastError(ERROR_ACCESS_DENIED);
                return FALSE;
            }
        }
        ++owner_deletes;
        owner_marked = 1;
        return TRUE;
    }
    if (service != (SC_HANDLE)&scm_running)
        return FALSE;
    ++scm_deletes;
    scm_marked = 1;
    return TRUE;
}

static BOOL WINAPI mock_close(SC_HANDLE handle)
{
    if (handle == (SC_HANDLE)&owner_present && owner_marked && !owner_held) {
        if (test_delete_key(OWN_OWNER) != ERROR_SUCCESS)
            return FALSE;
        owner_present = owner_marked = 0;
    }
    if (handle == (SC_HANDLE)&scm_running && scm_marked && !scm_running) {
        scm_present = scm_marked = 0;
        if (test_delete_key(OWN_BOOT) != ERROR_SUCCESS)
            return FALSE;
        if (scm_fail_flush)
            fail_flush_at = flush_count + 1;
        else
            memcpy(durable[1], registry, sizeof(registry));
        return TRUE;
    }
    return TRUE;
}

typedef char RecordLayout[offsetof(OwnRecord, owner_dir_id) == sizeof(OwnRecordV1) + 36 ? 1 : -1];

static int key_info(void)
{
    HKEY key;
    DWORD children = 9, values = 9, entry = 1;

    CHECK(test_open("KeyInfo", &key, 1) == ERROR_SUCCESS);
    CHECK(find_key("KeyInfo\\Child", 1));
    CHECK(test_set(key, "Value", REG_DWORD, (const BYTE *)&entry, sizeof(entry)) ==
          ERROR_SUCCESS);
    CHECK(own_key_info(NULL, &children, &values) == ERROR_INVALID_HANDLE);
    CHECK(children == 9 && values == 9);
    CHECK(own_key_info(key, &children, NULL) == ERROR_SUCCESS && children == 1);
    CHECK(own_key_info(key, NULL, &values) == ERROR_SUCCESS && values == 1);
    CHECK(test_delete_key("KeyInfo\\Child") == ERROR_SUCCESS);
    CHECK(test_delete_key("KeyInfo") == ERROR_SUCCESS);
    return 1;
}

static int journal_records(void)
{
    OwnRecord r;
    OwnRecordV1 old = {0};
    OwnValue values[OWN_REG_MAX];
    const char *keys[OWN_KEY_COUNT];
    unsigned n, build, i, boot_values = 0;

    old.version = 1;
    old.count = 3;
    old.owner = 1;
    old.manifest.sizes[WKWDFX_OWN_OWNER] = 33;
    old.manifest.sha256[WKWDFX_OWN_OWNER][0] = 0x57;
    old.build_id.index_low = 42;
    old.new_keys = 1UL << 3;
    strcpy(old.root, "C:\\Kit");
    memset(&r, 0xA5, sizeof(r));
    memcpy(&r, &old, sizeof(old));
    CHECK(own_record_decode(&r, sizeof(old)) == ERROR_SUCCESS);
    CHECK(r.version == 1 && r.count == 3 && r.owner == 1 && r.manifest.sizes[WKWDFX_OWN_OWNER] == 33);
    CHECK(r.manifest.sha256[WKWDFX_OWN_OWNER][0] == 0x57 && !r.manifest.sizes[WKWDFX_OWN_PUBLISHER] && !r.manifest.sha256[WKWDFX_OWN_PUBLISHER][0]);
    CHECK(r.build_id.index_low == 42 && r.new_keys == old.new_keys && !strcmp(r.root, old.root));
    CHECK(own_record_decode(&r, sizeof(r)) == ERROR_INVALID_DATA);

    r.version = OWN_RECORD_VERSION;
    r.count = 4;
    r.manifest.sizes[WKWDFX_OWN_PUBLISHER] = 44;
    CHECK(own_record_decode(&r, sizeof(r)) == ERROR_SUCCESS);
    CHECK(own_record_decode(&r, sizeof(old)) == ERROR_INVALID_DATA);
    r.version = 2;
    r.manifest.machine = 0x14c;
    r.made_owner_dir = 1;
    CHECK(own_record_decode(&r, offsetof(OwnRecord, owner_dir_id) + 4) == ERROR_INVALID_DATA);
    CHECK(own_record_decode(&r, offsetof(OwnRecord, owner_dir_id)) == ERROR_SUCCESS);
    CHECK(!r.made_owner_dir && !r.extra_sizes[0]);
    r.owner = 2;
    r.count = 6;
    CHECK(own_record_decode(&r, offsetof(OwnRecord, owner_dir_id)) == ERROR_INVALID_DATA);
    r.owner = 1;
    r.count = WKWDFX_OWN_FILES;
    for (r.set_route = 0; r.set_route <= OWN_ROUTE_SET_MICROSOFT; ++r.set_route) {
        n = own_values(&r, values, "build", r.root, "owner", "x86-1", SERVICE_BOOT_START, SERVICE_DEMAND_START);
        build = own_build_count(&r);
        CHECK(n == 30 + !!r.set_route && n <= OWN_REG_MAX && build == 15);
        CHECK(!strcmp(values[build - 1].name, "BootSha256"));
        CHECK(!strcmp(values[n - 1].name, "ActiveBuild"));
        if (r.set_route)
            CHECK(!strcmp(values[n - 2].name, "Route") &&
                  !strcmp(values[n - 2].data, r.set_route == OWN_ROUTE_SET_OWN ? "own" : "microsoft"));
    }
    /* NT 3.1 to 4.0: RouteSetBy goes with a Route the install writes. */
    test_version = 0x3303;
    for (r.set_route = 0; r.set_route <= OWN_ROUTE_SET_MICROSOFT; ++r.set_route) {
        n = own_values(&r, values, "build", r.root, "owner", "x86-1", SERVICE_BOOT_START, SERVICE_DEMAND_START);
        CHECK(n == 30 + 2 * !!r.set_route && n <= OWN_REG_MAX && OWN_ROUTE_VALUES(&r) == 2 * !!r.set_route);
        if (r.set_route)
            CHECK(!strcmp(values[n - 3].name, OWN_ROUTE_SET_BY) && !strcmp(values[n - 3].data, "wkwdfx"));
    }
    test_version = 0x0105;
    r.set_route = OWN_ROUTE_SET_MICROSOFT;
    CHECK(own_record_decode(&r, offsetof(OwnRecord, owner_dir_id)) == ERROR_SUCCESS);
    r.set_route = OWN_ROUTE_SET_MICROSOFT + 1;
    CHECK(own_record_decode(&r, offsetof(OwnRecord, owner_dir_id)) == ERROR_INVALID_DATA);
    r.set_route = 0;
    for (i = build; i < n; ++i) {
        if (strcmp(values[i].key, OWN_BOOT))
            continue;
        ++boot_values;
        if (!strcmp(values[i].name, "ImagePath"))
            CHECK(values[i].type == REG_SZ && !strcmp(values[i].data, OWN_BOOT_IMAGE));
    }
    own_keys("build", keys);
    CHECK(boot_values == 5 && !strcmp(keys[9], OWN_BOOT));
    return 1;
}

static int make_claim(const char *path, WkclaimRecord *claim)
{
    static const unsigned char data[] = "service fixture";
    HANDLE file;
    DWORD written, attrs;
    int ok;

    memset(claim, 0, sizeof(*claim));
    claim->state = WKCLAIM_PUBLISHED;
    file = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_NEW,
                       FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return 0;
    ok = WriteFile(file, data, sizeof(data), &written, NULL) && written == sizeof(data) &&
         examine_handle(file, &claim->id, &attrs);
    CloseHandle(file);
    WkSha256(data, sizeof(data), claim->digest);
    return ok;
}

static int arm_holds(const char *root)
{
    OwnState s = {0};
    WkclaimRecord other;
    OwnFileHold hold = {0};
    char replacement[WKCLAIM_PATH], retired[WKCLAIM_PATH];
    const char *fixed;

    strcpy(s.owner, "\\??\\");
    CHECK(WkwdfxPath(s.owner + 4, root, OWN_OWNER_FILE));
    fixed = own_fixed(&s, 0);
    CHECK(WkwdfxPath(s.publisher, root, OWN_BOOT_FILE));
    CHECK(WkwdfxPath(replacement, root, "replacement.sys"));
    CHECK(WkwdfxPath(retired, root, "retired.sys"));
    CHECK(make_claim(fixed, &s.service_claim[0]));
    CHECK(make_claim(s.publisher, &s.service_claim[1]));
    /* Both files have already moved on this simulated retry. No registry
     * call or reboot rename is needed to recheck their receipts. */
    CHECK(own_arm_services(&s, 1, 3, NULL) == WKWDFX_OK);
    CHECK(own_hold_claim(&s.service_claim[0], fixed, &hold));
    CHECK(!MoveFileA(fixed, retired));
    own_release_file(&hold);
    CHECK(MoveFileA(fixed, retired));
    CHECK(make_claim(replacement, &other));
    CHECK(MoveFileA(replacement, fixed));
    CHECK(own_arm_services(&s, 1, 3, NULL) == WKWDFX_OWNERSHIP);
    CHECK(MoveFileA(fixed, replacement));
    CHECK(MoveFileA(retired, fixed));
    CHECK(MoveFileA(s.publisher, retired));
    CHECK(MoveFileA(replacement, s.publisher));
    CHECK(own_arm_services(&s, 1, 3, NULL) == WKWDFX_OWNERSHIP);
    CHECK(DeleteFileA(fixed) && DeleteFileA(s.publisher) && DeleteFileA(retired));
    return 1;
}

static LONG WINAPI test_key_security(HKEY key, SECURITY_INFORMATION info,
                                     PSECURITY_DESCRIPTOR sd, LPDWORD size)
{
    (void)key;
    (void)info;
    if (!sd || *size < sizeof(SECURITY_DESCRIPTOR)) {
        *size = sizeof(SECURITY_DESCRIPTOR);
        return ERROR_INSUFFICIENT_BUFFER;
    }
    return InitializeSecurityDescriptor(sd, SECURITY_DESCRIPTOR_REVISION) &&
           SetSecurityDescriptorOwner(sd, fixture_owner, FALSE) &&
           SetSecurityDescriptorDacl(sd, TRUE, &fixture_acl, FALSE)
           ? ERROR_SUCCESS : ERROR_INVALID_SECURITY_DESCR;
}

static int put_file_claim(OwnRecord *r, HKEY key, unsigned i, const char *file)
{
    WkclaimRecord claim;

    CHECK(make_claim(file, &claim));
    strcpy(claim.target, file);
    CHECK(strlen(file) + sizeof(".KMDFNEW") <= sizeof(claim.staged));
    sprintf(claim.staged, "%s.KMDFNEW", file);
    memcpy(r->manifest.sha256[i], claim.digest, sizeof(claim.digest));
    r->manifest.sizes[i] = claim.id.size_low;
    CHECK(put_claim(key, own_files[i], &claim));
    return 1;
}

static int directory_identity(const char *path, WkclaimIdentity *id)
{
    HANDLE file = CreateFileA(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
                              NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    DWORD attrs;
    int ok;

    if (file == INVALID_HANDLE_VALUE)
        return 0;
    ok = examine_handle(file, id, &attrs) && WkwdfxPlainDirectory(attrs);
    CloseHandle(file);
    return ok;
}

static int unchanged_removal(const char *root, int expected,
                             char files[WKWDFX_OWN_FILES][WKCLAIM_PATH])
{
    unsigned i, count = flush_count;

    memcpy(before, registry, sizeof(before));
    CHECK(WkclaimWinRemoveOwn(root, NULL) == expected);
    CHECK(!memcmp(before, registry, sizeof(before)) && flush_count == count);
    for (i = 0; i < WKWDFX_OWN_FILES; ++i)
        CHECK(!own_file_absent(files[i]));
    return 1;
}

static int orphaned_publisher(const char *root)
{
    HKEY key;
    const DWORD retired = WKCLAIM_BOOT_RETIRED;
    OwnValue v;

    memset(registry, 0, sizeof(registry));
    CHECK(find_key(OWN_SESSION, 1));
    CHECK(own_journal(0, 0, 1, &key) == WKWDFX_OK);
    CHECK(test_set(key, OWN_BOOT_PHASE, REG_DWORD, (const BYTE *)&retired,
                   sizeof(retired)) == ERROR_SUCCESS);
    own_value(&v, OWN_BOOT, "ImagePath", REG_SZ, 0, "foreign.sys");
    CHECK(own_put(&v) == 1);
    memcpy(before, registry, sizeof(before));
    CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_OWNERSHIP);
    CHECK(!memcmp(before, registry, sizeof(before)));
    CHECK(test_delete_key(OWN_BOOT) == ERROR_SUCCESS);
    CHECK(WkclaimWinMaintainOwn(root, NULL) == WKWDFX_OK);
    CHECK(own_key_absent(OWN_JOURNAL));
    own_value(&v, OWN_JOURNAL, "Unrecognized", REG_DWORD, 1, NULL);
    CHECK(own_put(&v) == 1);
    CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_WRITE);
    CHECK(own_compare(&v) == ERROR_SUCCESS);
    return 1;
}

/* Leave the durable state written by older x86 helpers before restart. */
static int detach_old_x86(const char *root)
{
    OwnState s;
    OwnValue pending, route;

    if (own_read_state(root, &s, 1) != WKWDFX_OK || !s.boot)
        return WKWDFX_OWNERSHIP;
    own_value(&pending, OWN_CONTROL, "PendingRoute", REG_SZ, 0, "own");
    own_value(&route, OWN_CONTROL, "Route", REG_SZ, 0, "own");
    return own_retire_publisher(&s, WKCLAIM_BOOT_DISABLE, SERVICE_BOOT_START, &pending, &route,
                                0, NULL);
}

typedef struct {
    unsigned at, count;
    int lose_power, retry_running;
} RemovalFlushFailure;

static int remove_first_pass(const char *kit, RemovalFlushFailure *failure)
{
    int rc;

    /* Seed both hives and hold the owner entry so either service's deletion
     * mark can survive a failed flush in memory or be lost with power. */
    CHECK(own_flush(own_journal_root()) && own_flush(OWN_SESSION));
    flush_count = 0;
    fail_flush_at = failure->at;
    rc = WkclaimWinRemoveOwn(kit, NULL);
    fail_flush_at = 0;
    if (failure->at) {
        CHECK(rc == WKWDFX_WRITE && flush_count == failure->at);
        if (failure->lose_power) {
            power_loss();
            scm_marked = durable_scm_marked;
            owner_marked = durable_owner_marked;
        }
        if (failure->retry_running)
            rc = WkclaimWinRemoveOwn(kit, NULL);
    } else {
        failure->count = flush_count;
    }
    if (!failure->at || failure->retry_running) {
        CHECK(rc == WKWDFX_LOCKED);
        CHECK(scm_marked && owner_marked && !scm_stops);
    }
    return 1;
}

static int remove_own_boot(const char *root, unsigned detach_failure, unsigned retire_failure,
                           int restore_durable, unsigned *detach_flushes, unsigned *retire_flushes,
                           RemovalFlushFailure *first_pass)
{
    OwnRecord r = {0};
    WkclaimRecord other;
    OwnValue v[OWN_REG_MAX], publisher[OWN_PUBLISHER_VALUES], capture, start, path, pending, foreign;
    OwnValue microsoft;
    char kmdf[WKCLAIM_PATH], folder[WKCLAIM_PATH], buildkey[WKCLAIM_PATH];
    char ntroot[WKCLAIM_PATH], owner[WKCLAIM_PATH], id[WKWDFX_OWN_ID_SIZE];
    char drivers[WKCLAIM_PATH], saved[WKCLAIM_PATH], files[WKWDFX_OWN_FILES][WKCLAIM_PATH];
    const char *keys[OWN_KEY_COUNT];
    HKEY journal_key, files_key, boot_key;
    HANDLE loaded;
    enum WkclaimBootPhase phase;
    unsigned i, n;
    char installed_image[WKCLAIM_PATH];
    int scm_case = !detach_failure && !retire_failure && restore_durable ?
        restore_durable : 0;
    int extra = !scm_case && !detach_failure && !retire_failure && !detach_flushes && !retire_flushes;

    memset(registry, 0, sizeof(registry));
    memset(durable, 0, sizeof(durable));
    system_fixture = root;
    CHECK(WkwdfxPath(drivers, root, "Drivers"));
    CHECK(CreateDirectoryA(drivers, NULL));
    r.version = OWN_RECORD_VERSION;
    r.count = WKWDFX_OWN_FILES;
    r.owner = r.set_route = r.made_kmdf = r.made_build = 1;
    r.new_keys = (1UL << OWN_KEY_COUNT) - 1;
    r.manifest.machine = 0x14c;
    r.manifest.sequence = 1;
    strcpy(r.root, root);
    CHECK(own_plan(&r, kmdf, folder, buildkey, ntroot, owner, id));
    CHECK(CreateDirectoryA(kmdf, NULL) && directory_identity(kmdf, &r.kmdf_id));
    CHECK(CreateDirectoryA(folder, NULL) && directory_identity(folder, &r.build_id));
    CHECK(own_journal(0, 0, 1, &journal_key) == WKWDFX_OK);
    CHECK(own_journal(0, 1, 1, &files_key) == WKWDFX_OK);
    CHECK(WkwdfxPath(files[0], folder, own_files[0]));
    CHECK(WkwdfxPath(files[1], folder, own_files[1]));
    strcpy(files[2], owner + 4);
    CHECK(own_boot_path(files[3]));
    for (i = 0; i < WKWDFX_OWN_FILES; ++i)
        CHECK(put_file_claim(&r, files_key, i, files[i]));
    CHECK(own_record_put(journal_key, &r));
    n = own_values(&r, v, buildkey, ntroot, owner, id, SERVICE_BOOT_START, SERVICE_DEMAND_START);
    for (i = 0; i < n; ++i)
        CHECK(own_put(&v[i]) == 1);
    CHECK(find_key(OWN_SESSION, 1));
    own_value(&capture, OWN_CONTROL "\\Boot", "ActiveBuild", REG_SZ, 0, id);
    own_value(&pending, OWN_CONTROL, "PendingRoute", REG_SZ, 0, "own");
    CHECK(own_put(&capture) == 1 && own_put(&pending) == 1);
    own_value(&foreign, capture.key, "Route", REG_SZ, 0, "own");
    CHECK(own_put(&foreign) == 1);
    CHECK(test_open(OWN_BOOT, &boot_key, 0) == ERROR_SUCCESS);
    own_value(&start, OWN_BOOT, "Start", REG_DWORD, SERVICE_BOOT_START, NULL);
    own_value(&path, OWN_BOOT, "ImagePath", REG_SZ, 0, "foreign.sys");
    CHECK(own_read_string(OWN_BOOT, path.name, installed_image, sizeof(installed_image)) ==
          ERROR_SUCCESS && !strcmp(installed_image, OWN_BOOT_IMAGE));
    if (restore_durable == 1)
        CHECK(test_set(boot_key, path.name, REG_SZ, OWN_BOOT_LEGACY_IMAGE,
                       sizeof(OWN_BOOT_LEGACY_IMAGE)) == ERROR_SUCCESS);

    if (first_pass) {
        scm_present = scm_running = owner_present = owner_held = 1;
        scm_can_stop = 0;
        scm_stops = scm_deletes = owner_deletes = 0;
        scm_marked = owner_marked = 0;
        CHECK(remove_first_pass(root, first_pass));
        if (!first_pass->at) {
            CHECK(scm_marked && owner_marked && durable_scm_marked && durable_owner_marked);
            CHECK(scm_deletes == 1 && owner_deletes == 1 && !scm_stops);
            power_loss();
            start.number = SERVICE_DISABLED;
            CHECK(own_compare(&start) == ERROR_SUCCESS);
            own_value(&start, OWN_OWNER, "Start", REG_DWORD, SERVICE_DISABLED, NULL);
            CHECK(own_compare(&start) == ERROR_SUCCESS);
            CHECK(!own_key_absent(OWN_SERVICE) && !own_key_absent(OWN_JOURNAL));
            for (i = 0; i < WKWDFX_OWN_FILES; ++i)
                CHECK(!own_file_absent(files[i]));
            CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_LOCKED);
            CHECK(scm_deletes == 1 && owner_deletes == 1);
        }

        CHECK(test_delete_key(capture.key) == ERROR_SUCCESS);
        scm_running = owner_held = 0;
        CHECK(mock_close((SC_HANDLE)&scm_running) && mock_close((SC_HANDLE)&owner_present));
        if (owner_present) {
            /* A flush failure before the owner mark leaves its SCM entry
             * after restart. Hold it open during the next removal pass. */
            owner_held = 1;
            CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_LOCKED);
            CHECK(owner_marked && durable_owner_marked);
            owner_held = 0;
            CHECK(mock_close((SC_HANDLE)&owner_present));
        }
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_OK);
        CHECK(own_key_absent(OWN_BOOT) && own_key_absent(OWN_OWNER) &&
              own_key_absent(OWN_SERVICE) && own_key_absent(OWN_JOURNAL));
        for (i = 0; i < WKWDFX_OWN_FILES; ++i)
            CHECK(own_file_absent(files[i]));
        CHECK(own_file_absent(kmdf) && RemoveDirectoryA(drivers));
        return 1;
    }

    if (extra) {
        CHECK(test_set(boot_key, path.name, path.type, path.data, path.bytes) == ERROR_SUCCESS);
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        CHECK(test_delete_value(boot_key, start.name) == ERROR_SUCCESS);
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        CHECK(test_set(boot_key, start.name, start.type, start.data, start.bytes) == ERROR_SUCCESS);
        CHECK(test_delete_value(boot_key, path.name) == ERROR_SUCCESS);
        own_publisher_values(publisher, SERVICE_BOOT_START);
        CHECK(own_put(&publisher[2]) == 1);

        own_value(&foreign, OWN_CONTROL, "PendingRoute", REG_SZ, 0, "invalid");
        CHECK(test_set((HKEY)find_key(OWN_CONTROL, 0), foreign.name, foreign.type,
                       foreign.data, foreign.bytes) == ERROR_SUCCESS);
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        CHECK(test_set((HKEY)find_key(OWN_CONTROL, 0), pending.name, pending.type,
                       pending.data, pending.bytes) == ERROR_SUCCESS);
        own_value(&foreign, OWN_CONTROL, "Route", REG_SZ, 0, "invalid");
        CHECK(test_set((HKEY)find_key(OWN_CONTROL, 0), foreign.name, foreign.type,
                       foreign.data, foreign.bytes) == ERROR_SUCCESS);
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        CHECK(test_set((HKEY)find_key(OWN_CONTROL, 0), v[n - 2].name, v[n - 2].type,
                       v[n - 2].data, v[n - 2].bytes) == ERROR_SUCCESS);

        own_value(&foreign, OWN_OWNER, "ImagePath", REG_SZ, 0, "foreign.sys");
        CHECK(test_set((HKEY)find_key(OWN_OWNER, 0), foreign.name, foreign.type,
                       foreign.data, foreign.bytes) == ERROR_SUCCESS);
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        CHECK(test_set((HKEY)find_key(OWN_OWNER, 0), foreign.name, REG_SZ,
                       (const BYTE *)owner, strlen(owner) + 1) == ERROR_SUCCESS);

        own_value(&foreign, capture.key, "Route", REG_SZ, 0, "off");
        CHECK(test_set((HKEY)find_key(capture.key, 0), foreign.name, foreign.type,
                       foreign.data, foreign.bytes) == ERROR_SUCCESS);
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        CHECK(test_set((HKEY)find_key(capture.key, 0), foreign.name, REG_SZ,
                       (const BYTE *)"own", sizeof("own")) == ERROR_SUCCESS);

        own_value(&foreign, buildkey, v[0].name, REG_DWORD, 999, NULL);
        CHECK(test_set((HKEY)find_key(buildkey, 0), foreign.name, foreign.type,
                       foreign.data, foreign.bytes) == ERROR_SUCCESS);
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        CHECK(test_set((HKEY)find_key(buildkey, 0), v[0].name, v[0].type,
                       v[0].data, v[0].bytes) == ERROR_SUCCESS);

        refuse_service_write_open = 1;
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        refuse_service_write_open = 0;
        CHECK(own_boot_phase(journal_key, &phase) == ERROR_SUCCESS && !phase);

        own_value(&foreign, OWN_JOURNAL, "Unrecognized", REG_DWORD, 1, NULL);
        CHECK(own_put(&foreign) == 1);
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        CHECK(test_delete_value(journal_key, foreign.name) == ERROR_SUCCESS);
        own_value(&foreign, OWN_JOURNAL, OWN_BOOT_PHASE, REG_DWORD, 999, NULL);
        CHECK(own_put(&foreign) == 1);
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        CHECK(test_delete_value(journal_key, foreign.name) == ERROR_SUCCESS);
        CHECK(own_claim(&r, 0, 0, files[0], &other));
        other.digest[0] ^= 1;
        CHECK(put_claim(files_key, own_files[0], &other));
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        other.digest[0] ^= 1;
        CHECK(put_claim(files_key, own_files[0], &other));
        CHECK(WkwdfxPath(saved, root, "owner.saved"));
        CHECK(MoveFileA(files[2], saved) && make_claim(files[2], &other));
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        CHECK(DeleteFileA(files[2]) && MoveFileA(saved, files[2]));
        CHECK(MoveFileA(files[3], saved) && make_claim(files[3], &other));
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        CHECK(DeleteFileA(files[3]) && MoveFileA(saved, files[3]));
    }

    own_value(&microsoft, OWN_CONTROL, "Route", REG_SZ, 0, "microsoft");
    if (extra)
        CHECK(test_set((HKEY)find_key(OWN_CONTROL, 0), microsoft.name, microsoft.type,
                       microsoft.data, microsoft.bytes) == ERROR_SUCCESS);
    CHECK(own_flush(OWN_SESSION) && own_flush(OWN_JOURNAL));
    flush_count = 0;
    fail_flush_at = detach_failure;
    if (detach_failure) {
        CHECK(detach_old_x86(root) == WKWDFX_WRITE);
        CHECK(flush_count == detach_failure);
        fail_flush_at = 0;
        if (restore_durable)
            power_loss();
        CHECK(own_compare(&start) == ERROR_SUCCESS && own_compare(&capture) == ERROR_SUCCESS);
        for (i = 0; i < WKWDFX_OWN_FILES; ++i)
            CHECK(!own_file_absent(files[i]));
    }
    CHECK(detach_old_x86(root) == WKWDFX_LOCKED);
    if (detach_flushes)
        *detach_flushes = flush_count;

    /* Inspect the flushed state and retry without discarding the running
     * capture. Only the next boot may release any of these files. */
    power_loss();
    CHECK(test_open(OWN_JOURNAL, &journal_key, 0) == ERROR_SUCCESS);
    CHECK(test_open(OWN_BOOT, &boot_key, 0) == ERROR_SUCCESS);
    CHECK(own_boot_phase(journal_key, &phase) == ERROR_SUCCESS && phase == WKCLAIM_BOOT_DETACHING);
    CHECK(own_compare(&start) == ERROR_SUCCESS && own_compare(&capture) == ERROR_SUCCESS);
    CHECK(own_compare(&pending) == ERROR_FILE_NOT_FOUND);
    CHECK(own_compare(extra ? &microsoft : &v[n - 2]) ==
          (extra ? ERROR_SUCCESS : ERROR_FILE_NOT_FOUND));
    CHECK(own_compare(&v[n - 1]) == ERROR_FILE_NOT_FOUND);
    memcpy(before, registry, sizeof(before));
    CHECK(detach_old_x86(root) == WKWDFX_LOCKED);
    CHECK(!memcmp(before, registry, sizeof(before)));
    for (i = 0; i < WKWDFX_OWN_FILES; ++i) {
        CHECK(own_claim(&r, 0, i, files[i], &other));
        CHECK(own_claim_matches(&other, files[i]));
    }

    /* Boot 2 publishes off or Microsoft, with no ActiveBuild. The volatile
     * Ready key stays available to clients for the lifetime of this boot. */
    CHECK(test_delete_key(capture.key) == ERROR_SUCCESS);
    CHECK(find_key(OWN_CONTROL "\\Boot\\Ready", 1));
    own_value(&capture, OWN_CONTROL "\\Boot", "Route", REG_SZ, 0, extra ? "microsoft" : "off");
    CHECK(own_put(&capture) == 1);
    if (extra) {
        CHECK(test_set((HKEY)find_key(buildkey, 0), v[0].name, REG_DWORD,
                       (BYTE *)&start.number, sizeof(start.number)) == ERROR_SUCCESS);
        memcpy(before, registry, sizeof(before));
        CHECK(own_remove_first(root, SERVICE_BOOT_START, SERVICE_DEMAND_START, 0, NULL) == WKWDFX_OWNERSHIP);
        CHECK(!memcmp(before, registry, sizeof(before)) && !own_file_absent(files[0]));
        CHECK(test_set((HKEY)find_key(buildkey, 0), v[0].name, v[0].type,
                       v[0].data, v[0].bytes) == ERROR_SUCCESS);
        /* A rollback with no publisher Start still checks both fixed files. */
        CHECK(test_delete_value(boot_key, start.name) == ERROR_SUCCESS);
        CHECK(test_delete_value(journal_key, OWN_BOOT_PHASE) == ERROR_SUCCESS);
        CHECK(WkwdfxPath(saved, root, "owner.saved"));
        CHECK(MoveFileA(files[2], saved) && make_claim(files[2], &other));
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        CHECK(DeleteFileA(files[2]) && MoveFileA(saved, files[2]));
        CHECK(own_put(&start) == 1);
        fail_key = OWN_BOOT;
        fail_value = "Start";
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_WRITE);
        fail_key = NULL;
        CHECK(own_boot_phase(journal_key, &phase) == ERROR_SUCCESS && phase == WKCLAIM_BOOT_RETIRING);
        CHECK(own_compare(&start) == ERROR_SUCCESS && own_compare(&v[n - 1]) == ERROR_FILE_NOT_FOUND);

        loaded = CreateFileA(files[3], GENERIC_READ, FILE_SHARE_READ, NULL,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        CHECK(loaded != INVALID_HANDLE_VALUE);
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_LOCKED);
        CloseHandle(loaded);
        CHECK(own_boot_phase(journal_key, &phase) == ERROR_SUCCESS && phase == WKCLAIM_BOOT_RETIRED);
        start.number = SERVICE_DISABLED;
        CHECK(own_compare(&start) == ERROR_SUCCESS && own_compare(&v[n - 1]) == ERROR_FILE_NOT_FOUND);
        CHECK(test_set(boot_key, start.name, start.type, publisher[4].data, start.bytes) == ERROR_SUCCESS);
        CHECK(unchanged_removal(root, WKWDFX_OWNERSHIP, files));
        CHECK(test_set(boot_key, start.name, start.type, start.data, start.bytes) == ERROR_SUCCESS);

        /* Break cleanup after the file and Start are gone. Verify that the
         * remaining claimed values are still checked on the next attempt. */
        fail_key = OWN_BOOT;
        fail_value = "Group";
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_WRITE);
        fail_key = NULL;
        CHECK(own_file_absent(files[3]) && own_compare(&start) == ERROR_FILE_NOT_FOUND);
        CHECK(test_set(boot_key, path.name, path.type, path.data, path.bytes) == ERROR_SUCCESS);
        memcpy(before, registry, sizeof(before));
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_OWNERSHIP);
        CHECK(!memcmp(before, registry, sizeof(before)));
        CHECK(test_set(boot_key, start.name, start.type, start.data, start.bytes) == ERROR_SUCCESS);
        memcpy(before, registry, sizeof(before));
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_OWNERSHIP);
        CHECK(!memcmp(before, registry, sizeof(before)));
        CHECK(test_delete_value(boot_key, path.name) == ERROR_SUCCESS);
        own_value(&foreign, OWN_CONTROL, "Unclaimed", REG_DWORD, 1, NULL);
        CHECK(own_put(&foreign) == 1);

        /* A registry-only owner claim cannot clear the journal while its
         * service key still holds a value outside the claim. */
        own_value(&path, OWN_OWNER, "Unclaimed", REG_DWORD, 1, NULL);
        CHECK(own_put(&path) == 1);
        CHECK(!owner_present && !owner_marked);
        owner_queries = 0;
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_OWNERSHIP);
        CHECK(owner_queries == 1 && own_compare(&path) == ERROR_SUCCESS);
        CHECK(own_record_get(journal_key, &r) == ERROR_SUCCESS);
        CHECK(test_delete_value((HKEY)find_key(OWN_OWNER, 0), path.name) == ERROR_SUCCESS);
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_OK);
        CHECK(own_key_absent(OWN_OWNER) && own_key_absent(OWN_JOURNAL));
    }
    if (scm_case == 1) {
        scm_present = scm_running = owner_present = owner_held = 1;
        scm_can_stop = 0;
        owner_deletes = 0;
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_LOCKED);
        CHECK(scm_marked && scm_stops == 1 && scm_deletes == 1 && owner_deletes == 1);
        CHECK(owner_marked && durable_scm_marked && durable_owner_marked);
        CHECK(!own_key_absent(OWN_SERVICE) && !own_key_absent(OWN_JOURNAL));
        CHECK(!own_file_absent(files[3]) && !own_key_absent(OWN_BOOT));
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_LOCKED);
        CHECK(scm_stops == 1 && scm_deletes == 1 && owner_deletes == 1);
        /* SCM completes both marks on restart before the next retry. */
        scm_running = owner_held = 0;
        CHECK(mock_close((SC_HANDLE)&scm_running) && mock_close((SC_HANDLE)&owner_present));
        CHECK(own_key_absent(OWN_BOOT) && !own_file_absent(files[WKWDFX_OWN_PUBLISHER]));
        CHECK(own_key_absent(OWN_OWNER) && !own_file_absent(files[WKWDFX_OWN_OWNER]));
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_OK);
    } else if (scm_case == 2) {
        scm_present = scm_running = scm_can_stop = owner_present = 1;
        scm_stops = scm_deletes = owner_deletes = owner_queries = 0;
        own_value(&foreign, OWN_OWNER, "DisplayName", REG_SZ, 0, OWN_OWNER_NAME);
        CHECK(own_put(&foreign) == 1);
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_OK);
        CHECK(scm_stops == 1 && scm_deletes == 1 && own_key_absent(OWN_BOOT));
        CHECK(owner_deletes == 1 && owner_queries == 1 && !owner_present &&
              own_key_absent(OWN_OWNER) && own_file_absent(files[WKWDFX_OWN_OWNER]));
        CHECK(own_key_absent(OWN_JOURNAL));
    } else if (scm_case == 3) {
        scm_present = scm_running = scm_can_stop = scm_fail_flush = 1;
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_WRITE);
        scm_fail_flush = fail_flush_at = 0;
        CHECK(scm_stops == 1 && scm_deletes == 1 && own_key_absent(OWN_BOOT));
        CHECK(test_open(OWN_JOURNAL, &journal_key, 0) == ERROR_SUCCESS);
        CHECK(own_boot_phase(journal_key, &phase) == ERROR_SUCCESS && phase == WKCLAIM_BOOT_RETIRED);
        for (i = 0; i < WKWDFX_OWN_FILES; ++i)
            CHECK(!own_file_absent(files[i]));
    } else if (scm_case == 4) {
        OwnValue owner_values[OWN_OWNER_VALUES];

        owner_deletes = owner_queries = 0;
        CHECK(!owner_present && !owner_marked);
        loaded = CreateFileA(files[WKWDFX_OWN_OWNER], GENERIC_READ, FILE_SHARE_READ,
                             NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        CHECK(loaded != INVALID_HANDLE_VALUE);
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_LOCKED);
        CHECK(!owner_deletes && own_key_absent(OWN_OWNER));
        CHECK(own_record_get(journal_key, &r) == ERROR_SUCCESS);
        /* The deleted publisher's image is settled before the owner's. */
        for (i = 0; i < WKWDFX_OWN_FILES; ++i)
            CHECK(i == WKWDFX_OWN_PUBLISHER || !own_file_absent(files[i]));

        /* Restart releases the file and registers the claimed service in SCM. */
        CloseHandle(loaded);
        own_owner_values(owner_values, owner, SERVICE_DEMAND_START);
        for (i = 0; i < OWN_OWNER_VALUES; ++i)
            CHECK(own_put(&owner_values[i]) == 1);
        owner_present = 1;
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_OK);
        CHECK(owner_deletes == 1 && owner_queries == 1 && !owner_present &&
              own_key_absent(OWN_OWNER) && own_key_absent(OWN_JOURNAL));
    } else if (scm_case == 5) {
        HKEY owner_key;
        DWORD children, values;

        owner_deletes = owner_queries = 0;
        CHECK(!owner_present && !owner_marked);
        CHECK(find_key(OWN_OWNER "\\Enum", 1));
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_LOCKED);
        CHECK(!owner_deletes && owner_queries == 1);
        CHECK(test_open(OWN_OWNER, &owner_key, 0) == ERROR_SUCCESS);
        CHECK(test_info(owner_key, &children, &values) == ERROR_SUCCESS &&
              children == 1 && !values);
        CHECK(own_record_get(journal_key, &r) == ERROR_SUCCESS);
        for (i = 0; i < WKWDFX_OWN_FILES; ++i)
            CHECK(!own_file_absent(files[i]));

        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_LOCKED);
        CHECK(owner_queries == 2);
        CHECK(test_delete_key(OWN_OWNER "\\Enum") == ERROR_SUCCESS);
        CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_OK);
        CHECK(!owner_deletes && own_key_absent(OWN_OWNER) && own_key_absent(OWN_JOURNAL));
    }
    scm_stops = scm_deletes = 0;
    flush_count = 0;
    fail_flush_at = retire_failure;
    if (retire_failure) {
        CHECK(WkclaimWinMaintainOwn(root, NULL) == WKWDFX_WRITE);
        CHECK(flush_count == retire_failure);
        fail_flush_at = 0;
        if (restore_durable)
            power_loss();
        /* A still-configured own route requires a boot-start publisher.
         * After disabling it, neither the configured nor the pending route
         * may select the pair, including after loss of unflushed writes. */
        if (own_compare(&pending) == ERROR_SUCCESS || own_compare(&v[n - 2]) == ERROR_SUCCESS ||
            own_compare(&v[n - 1]) == ERROR_SUCCESS) {
            start.number = SERVICE_BOOT_START;
            CHECK(own_compare(&start) == ERROR_SUCCESS);
            for (i = 0; i < WKWDFX_OWN_FILES; ++i)
                CHECK(!own_file_absent(files[i]));
        }
        phase = WKCLAIM_BOOT_UNRECORDED;
        if (test_open(OWN_JOURNAL, &journal_key, 0) == ERROR_SUCCESS)
            CHECK(own_boot_phase(journal_key, &phase) == ERROR_SUCCESS);
        CHECK(WkclaimWinMaintainOwn(root, NULL) == WKWDFX_OK);
        if (phase)
            CHECK(own_key_absent(OWN_JOURNAL));
    }
    CHECK(WkclaimWinMaintainOwn(root, NULL) == WKWDFX_OK);
    if (retire_flushes)
        *retire_flushes = flush_count;
    if (restore_durable)
        power_loss();
    for (i = 0; i < WKWDFX_OWN_FILES; ++i)
        CHECK(own_file_absent(files[i]));
    own_keys(buildkey, keys);
    for (i = 0; i < OWN_KEY_COUNT; ++i) {
        if (strcmp(keys[i], OWN_CONTROL))
            CHECK(own_key_absent(keys[i]));
        else {
            DWORD children, values;
            HKEY control;

            CHECK(test_open(keys[i], &control, 0) == ERROR_SUCCESS);
            CHECK(test_info(control, &children, &values) == ERROR_SUCCESS);
            CHECK(children == 1 && values == (DWORD)(2 * extra));
            CHECK(own_compare(&capture) == ERROR_SUCCESS);
            if (extra) {
                CHECK(own_compare(&foreign) == ERROR_SUCCESS);
                CHECK(own_compare(&microsoft) == ERROR_SUCCESS);
            }
        }
    }
    CHECK(own_key_absent(OWN_JOURNAL) && own_key_absent(OWN_JOURNAL "\\OwnFiles"));
    CHECK(own_file_absent(kmdf) && own_file_absent(folder));
    CHECK(RemoveDirectoryA(drivers));
    CHECK(WkclaimWinRemoveOwn(root, NULL) == WKWDFX_OK);
    return 1;
}

static unsigned machine_fixture = 0x14c;
static unsigned mock_machine(void)
{
    return machine_fixture;
}

static unsigned carrier_deletes, refreshes, armed;
static int fail_library_queue, fail_refresh;
static char carrier_queue[2][WKCLAIM_PATH], arm_from[2][WKCLAIM_PATH], arm_to[2][WKCLAIM_PATH];

static int mock_delay_delete(const char *path)
{
    if (carrier_deletes == 2 || (fail_library_queue && strstr(path, "WkWdf01000")))
        return 0;
    strcpy(carrier_queue[carrier_deletes++], path);
    return 1;
}

static int mock_arm(const char *from, const char *to)
{
    if (armed == 2)
        return 0;
    strcpy(arm_from[armed], from);
    strcpy(arm_to[armed++], to);
    return 1;
}

static int mock_refresh(const OwnRecord *record, const char *folder)
{
    char path[WKCLAIM_PATH];
    unsigned i;
    LONG active = own_read_string(OWN_CONTROL, "ActiveBuild", path, sizeof(path));

    if (record->manifest.machine != 0x8664 ||
        (active == ERROR_FILE_NOT_FOUND && !own_key_absent(OWN_BOOT)) ||
        (active == ERROR_SUCCESS &&
         WkwdfxEqual(path, folder + strlen(folder) - strlen("amd64-2"))))
        return WKWDFX_WRITE;
    for (i = WKWDFX_OWN_FILES; i < own_total(record); ++i)
        if (!WkwdfxPath(path, folder, own_files[i]) || own_file_absent(path))
            return WKWDFX_WRITE;
    if (fail_refresh)
        return WKWDFX_LOCKED;
    ++refreshes;
    return WKWDFX_OK;
}

static void fixture32(unsigned char *p, DWORD value)
{
    unsigned i;

    for (i = 0; i < 4; ++i)
        p[i] = (unsigned char)(value >> (8 * i));
}

static void amd64_image(unsigned char *image, unsigned size, unsigned tag)
{
    unsigned char *opt = image + 0x58, *section = opt + 0xf0;

    memset(image, 0, size);
    image[0] = 'M'; image[1] = 'Z';
    fixture32(image + 60, 0x40);
    fixture32(image + 0x40, 0x4550);
    fixture32(image + 0x44, 0x00018664);
    fixture32(image + 0x54, 0x000200f0);
    fixture32(opt, 0x20b);
    fixture32(opt + 16, 0x1000);
    fixture32(opt + 32, 0x1000);
    fixture32(opt + 36, 0x200);
    fixture32(opt + 56, 0x2000);
    fixture32(opt + 60, 0x200);
    fixture32(opt + 68, 1);
    fixture32(opt + 108, 16);
    memcpy(section, ".text", 5);
    fixture32(section + 8, 0x200);
    fixture32(section + 12, 0x1000);
    fixture32(section + 16, 0x200);
    fixture32(section + 20, 0x200);
    fixture32(section + 36, 0x60000020);
    image[0x200] = (unsigned char)tag;
    strcpy((char *)image + 0x220, "WKS600: load refused module=");
}

static int write_fixture(const char *path, const void *data, DWORD size)
{
    HANDLE file = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD out;
    int ok;

    if (file == INVALID_HANDLE_VALUE)
        return 0;
    ok = WriteFile(file, data, size, &out, NULL) && out == size;
    CloseHandle(file);
    return ok;
}

static int amd64_source(const char *source, unsigned sequence)
{
    unsigned char image[0x400], manifest[WKWDFX_OWN_AMD64_MANIFEST_SIZE] = {0};
    char path[WKCLAIM_PATH];
    unsigned i;

    memcpy(manifest, "WKOWN002", 8);
    fixture32(manifest + 8, 0x8664);
    fixture32(manifest + 12, sequence);
    fixture32(manifest + 16, 1);
    fixture32(manifest + 20, 2);
    for (i = 0; i < WKWDFX_OWN_FILES + OWN_AMD64_EXTRAS; ++i) {
        if (i == WKWDFX_OWN_FILES)
            continue;
        amd64_image(image, sizeof(image), sequence + i);
        if (i == WKWDFX_OWN_OWNER) {
            memcpy(image + 0x240, "WKWFOWN1", 8);
            fixture32(image + 0x248, 0x8664);
            fixture32(image + 0x24c, 1);
            fixture32(image + 0x250, 2);
        }
        CHECK(WkwdfxPath(path, source, own_files[i]) && write_fixture(path, image, sizeof(image)));
        {
            unsigned slot = i < WKWDFX_OWN_FILES ? i : i - 1;

            fixture32(manifest + 24 + 36 * slot, sizeof(image));
            WkSha256(image, sizeof(image), manifest + 28 + 36 * slot);
        }
    }
    CHECK(WkwdfxPath(path, source, "OWN.MET") && write_fixture(path, manifest, sizeof(manifest)));
    return 1;
}

static int amd64_carriers(void)
{
    unsigned char driver[0x400], carrier[0x1000];
    WKN6_CARRIER plan;
    char ldr[WKCLAIM_PATH], library[WKCLAIM_PATH], foreign[WKCLAIM_PATH];
    OwnValue value;
    static const char key[] = "SYSTEM\\CurrentControlSet\\Services\\WkWdfLdr_wkc";

    amd64_image(driver, sizeof(driver), 1);
    CHECK(WkN6CarrierPlan(driver, sizeof(driver), &plan) == WKN6C_OK);
    CHECK(WkN6CarrierWrite(driver, sizeof(driver), &plan, carrier, sizeof(carrier)) == WKN6C_OK);
    CHECK(own_driver_path(ldr, "WkWdfLdr_wkc.sys") && write_fixture(ldr, carrier, plan.FileSize));
    CHECK(own_driver_path(library, "WkWdf01000_wkc.sys") && write_fixture(library, carrier, plan.FileSize));
    CHECK(own_driver_path(foreign, "WdfLdr_wkc.sys") && write_fixture(foreign, driver, sizeof(driver)));
    own_value(&value, key, "Type", REG_DWORD, SERVICE_KERNEL_DRIVER, NULL);
    CHECK(own_put(&value) == 1);
    own_value(&value, key, "WkN6Carrier", REG_DWORD, 0x31524143UL, NULL);
    CHECK(own_put(&value) == 1);
    own_value(&value, key, "WkCarService", REG_SZ, 0, "WkWdfLdr");
    CHECK(own_put(&value) == 1);
    own_value(&value, key, "ImagePath", REG_EXPAND_SZ, 0,
              "\\SystemRoot\\System32\\Drivers\\WkWdfLdr_wkc.sys");
    CHECK(own_put(&value) == 1);
    own_delay_delete = mock_delay_delete;
    CHECK(own_remove_carriers(1) == WKWDFX_LOCKED && carrier_deletes == 2);
    CHECK(WkwdfxEqual(carrier_queue[0], ldr) && WkwdfxEqual(carrier_queue[1], library));
    CHECK(!own_file_absent(ldr) && !own_file_absent(library) && !own_file_absent(foreign));

    carrier_deletes = 0;
    fail_library_queue = 1;
    CHECK(own_remove_carriers(1) == WKWDFX_WRITE && carrier_deletes == 1);
    fail_library_queue = 0;
    CHECK(DeleteFileA(ldr));
    CHECK(own_carrier("WkWdfLdr", 0) == WKWDFX_LOCKED && !own_key_absent(key));
    CHECK(write_fixture(ldr, carrier, plan.FileSize));

    /* After shutdown the carrier keys have gone. Only the exact own names
     * with carrier trailers can be removed. */
    CHECK(test_delete_key(key) == ERROR_SUCCESS);
    CHECK(own_remove_carriers(0) == WKWDFX_OK && own_file_absent(ldr) && own_file_absent(library));
    CHECK(!own_file_absent(foreign) && DeleteFileA(foreign));
    CHECK(write_fixture(ldr, driver, sizeof(driver)));
    CHECK(own_remove_carriers(0) == WKWDFX_OWNERSHIP && !own_file_absent(ldr));
    CHECK(DeleteFileA(ldr));
    own_delay_delete = own_queue_delete;
    return 1;
}

static int amd64_refresh(const char *source)
{
    unsigned char image[0x400];
    char target[WKCLAIM_PATH], shipped[WKCLAIM_PATH], prior[32], next[32];
    WkwdfxBlob old, updated;
    unsigned char digest[32];
    HKEY parameters;
    static const char key[] = "Fixture\\Parameters";
    static const char receipt[] = "WkW120StubCopyId";

    CHECK(own_stub_kind("W6L00001.SYS") == 1 && own_stub_kind("W6U00002.SYS") == 2);
    CHECK(!own_stub_kind("WDFLDR.SYS") && !own_stub_kind("W6L.0001.SYS"));
    CHECK(own_driver_path(target, "W6U00002.SYS"));
    CHECK(CreateDirectoryA(target, NULL));
    CHECK(own_stub_input(target, &old) == -2 && RemoveDirectoryA(target));
    CHECK(WkwdfxPath(shipped, source, "WKS600U.SYS") && own_stub_input(shipped, &updated) == 1);
    own_stub_id(updated, next);
    WkSha256(updated.data, updated.size, digest);
    free((void *)updated.data);
    amd64_image(image, sizeof(image), 0x50);
    old.data = image;
    old.size = sizeof(image);
    own_stub_id(old, prior);
    CHECK(write_fixture(target, image, sizeof(image)));
    CHECK(test_open(key, &parameters, 1) == ERROR_SUCCESS);
    CHECK(test_set(parameters, receipt, REG_SZ, (const BYTE *)next, (DWORD)strlen(next) + 1) == ERROR_SUCCESS);
    CHECK(own_refresh_stub(target, shipped, digest, parameters, next, 0) == WKWDFX_OWNERSHIP);
    CHECK(test_set(parameters, receipt, REG_SZ, (const BYTE *)prior, (DWORD)strlen(prior) + 1) == ERROR_SUCCESS);
    CHECK(own_refresh_stub(target, shipped, digest, parameters, prior, 0) == WKWDFX_OK);
    CHECK(own_stub_receipt(parameters, receipt, prior));
    CHECK(own_refresh_stub(target, shipped, digest, parameters, prior, 1) == WKWDFX_OK);
    CHECK(own_stub_receipt(parameters, receipt, next));
    CHECK(DeleteFileA(target) && test_delete_key(key) == ERROR_SUCCESS);
    return 1;
}

static int amd64_service_paths(void)
{
    static const char service[] = "SYSTEM\\CurrentControlSet\\Services\\StubFixture";
    OwnRecord record = {0};
    OwnValue value;
    char params[WKCLAIM_PATH];

    own_value(&value, service, "ImagePath", REG_DWORD, 0, NULL);
    CHECK(own_put(&value) == 1);
    CHECK(own_service_stub(&record, "", "StubFixture", 0) == WKWDFX_OK);
    CHECK(WkwdfxPath(params, service, "Parameters"));
    own_value(&value, params, "WkW120StubCopy", REG_SZ, 0, "W6U00002.SYS");
    CHECK(own_put(&value) == 1);
    CHECK(own_service_stub(&record, "", "StubFixture", 0) == WKWDFX_OWNERSHIP);
    return 1;
}

enum Amd64Owner {
    AMD64_OWNER_PRESENT, AMD64_OWNER_HELD, AMD64_OWNER_REGISTRY_ONLY,
    AMD64_OWNER_PUBLISHER_MARKED
};

static int amd64_remove(const char *kit, enum Amd64Owner owner_case, OwnState *state,
                        const char *owner_image)
{
    OwnRecord record;
    OwnValue v;
    HKEY owner_key, journal_key;
    enum WkclaimBootPhase phase;

    CHECK(test_open(OWN_OWNER, &owner_key, 0) == ERROR_SUCCESS);
    CHECK(test_open(own_journal_root(), &journal_key, 0) == ERROR_SUCCESS);
    if (owner_case == AMD64_OWNER_HELD) {
        own_value(&v, OWN_OWNER, "ImagePath", REG_SZ, 0, "foreign.sys");
        CHECK(test_set(owner_key, v.name, v.type, v.data, v.bytes) == ERROR_SUCCESS);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OWNERSHIP);
        CHECK(!scm_deletes && !owner_deletes);
        own_value(&v, OWN_OWNER, "ImagePath", REG_SZ, 0, state->owner);
        CHECK(test_set(owner_key, v.name, v.type, v.data, v.bytes) == ERROR_SUCCESS);
        /* Interrupt after detachment, before disabling the publisher. */
        fail_key = OWN_BOOT;
        fail_value = "Start";
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE);
        fail_key = NULL;
        CHECK(own_boot_phase(journal_key, &phase) == ERROR_SUCCESS && phase == WKCLAIM_BOOT_RETIRING);
        own_value(&v, OWN_BOOT, "Start", REG_DWORD, SERVICE_BOOT_START, NULL);
        CHECK(own_compare(&v) == ERROR_SUCCESS);
        CHECK(!scm_marked && !owner_marked && !scm_deletes && !scm_stops && !owner_deletes);
    }
    if (owner_case == AMD64_OWNER_HELD || owner_case == AMD64_OWNER_PUBLISHER_MARKED) {
        /* Interrupt between the durable publisher retirement and the owner's disable. */
        fail_key = OWN_OWNER;
        fail_value = "Start";
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE);
        fail_key = NULL;
        CHECK(own_boot_phase(journal_key, &phase) == ERROR_SUCCESS && phase == WKCLAIM_BOOT_RETIRED);
        CHECK(scm_marked && scm_deletes == 1 && !scm_stops && !owner_marked && !owner_deletes);
        own_value(&v, OWN_OWNER, "Start", REG_DWORD, SERVICE_DEMAND_START, NULL);
        CHECK(own_compare(&v) == ERROR_SUCCESS);
    }
    if (owner_case == AMD64_OWNER_HELD) {
        /* A live owner still needs every claimed service value. */
        CHECK(test_delete_value(owner_key, "Start") == ERROR_SUCCESS);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OWNERSHIP);
        CHECK(!owner_deletes && !own_file_absent(owner_image));
        own_value(&v, OWN_OWNER, "Start", REG_DWORD, SERVICE_DEMAND_START, NULL);
        CHECK(own_put(&v) == 1);
    } else if (owner_case == AMD64_OWNER_REGISTRY_ONLY) {
        CHECK(find_key(OWN_OWNER "\\Enum", 1));
    }

    if (owner_case != AMD64_OWNER_PUBLISHER_MARKED) {
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_LOCKED);
        CHECK(scm_marked && scm_deletes == 1 && !scm_stops);
        CHECK(owner_deletes == (owner_case == AMD64_OWNER_REGISTRY_ONLY ? 0 : 1));
        CHECK(own_boot_phase(journal_key, &phase) == ERROR_SUCCESS && phase == WKCLAIM_BOOT_RETIRED);
        own_value(&v, OWN_BOOT, "Start", REG_DWORD, SERVICE_DISABLED, NULL);
        CHECK(own_compare(&v) == ERROR_SUCCESS);
        if (owner_case != AMD64_OWNER_PRESENT) {
            own_value(&v, OWN_OWNER, "Start", REG_DWORD, SERVICE_DISABLED, NULL);
            CHECK(own_compare(&v) == ERROR_SUCCESS);
        }
        CHECK(own_read_state(kit, state, 1) == WKWDFX_OK && state->boot && !state->active);
        CHECK(!own_file_absent(state->publisher) && !own_file_absent(owner_image));
        if (owner_case == AMD64_OWNER_HELD) {
            CHECK(owner_marked);
            CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_LOCKED);
            CHECK(scm_deletes == 1 && !scm_stops && owner_deletes == 1);
            CHECK(own_record_get(journal_key, &record) == ERROR_SUCCESS);
        }
    }

    /* One restart clears the capture, drops the volatile Enum subkey and
     * lets SCM complete the marks. Both files are still under receipts. */
    CHECK(test_delete_key(OWN_CONTROL "\\Boot") == ERROR_SUCCESS);
    scm_running = owner_held = 0;
    CHECK(mock_close((SC_HANDLE)&scm_running));
    CHECK(own_key_absent(OWN_BOOT) && !own_file_absent(state->publisher));
    if (owner_case == AMD64_OWNER_REGISTRY_ONLY) {
        CHECK(test_delete_key(OWN_OWNER "\\Enum") == ERROR_SUCCESS);
    } else if (owner_case == AMD64_OWNER_PUBLISHER_MARKED) {
        CHECK(owner_present && !owner_marked && own_compare(&v) == ERROR_SUCCESS);
    } else {
        CHECK(mock_close((SC_HANDLE)&owner_present));
        CHECK(own_key_absent(OWN_OWNER) && !own_file_absent(owner_image));
        /* An open can still report a deletion mark after the key is gone. */
        owner_marked = owner_case == AMD64_OWNER_HELD;
    }
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK);
    owner_marked = 0;
    CHECK(owner_deletes == (owner_case == AMD64_OWNER_REGISTRY_ONLY ? 0 : 1) && scm_deletes == 1 &&
          !scm_stops && !owner_present);
    return 1;
}

static int amd64_remove_flush(const char *kit, RemovalFlushFailure *failure)
{
    int rc;

    CHECK(remove_first_pass(kit, failure));
    CHECK(test_delete_key(OWN_CONTROL "\\Boot") == ERROR_SUCCESS);
    scm_running = owner_held = 0;
    CHECK(mock_close((SC_HANDLE)&scm_running));
    CHECK(mock_close((SC_HANDLE)&owner_present));
    rc = WkclaimWinRemoveOwn(kit, NULL);
    if (rc != WKWDFX_OK)
        printf("amd64 removal after restart returned %d, expected %d\n", rc, WKWDFX_OK);
    CHECK(rc == WKWDFX_OK);
    CHECK(!scm_present && !owner_present);
    return 1;
}

static int amd64_install(const char *scratch, enum Amd64Owner owner_case,
                         RemovalFlushFailure *failure)
{
    char source[WKCLAIM_PATH], kit[WKCLAIM_PATH], drivers[WKCLAIM_PATH], path[WKCLAIM_PATH];
    char active[WKCLAIM_PATH], owner_image[WKCLAIM_PATH];
    OwnState state;
    OwnValue v;
    unsigned i;

    armed = refreshes = carrier_deletes = 0;
    memset(registry, 0, sizeof(registry));
    CHECK(find_key(OWN_SESSION, 1));
    machine_fixture = 0x8664;
    test_version = 6;
    system_fixture = scratch;
    own_refresh_images = mock_refresh;
    own_arm_image = mock_arm;
    CHECK(WkwdfxPath(kit, scratch, "kit64") && CreateDirectoryA(kit, NULL));
    CHECK(WkwdfxPath(source, scratch, "stage64") && CreateDirectoryA(source, NULL));
    CHECK(WkwdfxPath(drivers, scratch, "Drivers") && CreateDirectoryA(drivers, NULL));
    CHECK(amd64_source(source, 1));
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_SOURCE);
    CHECK(own_key_absent(own_journal_root()) && !refreshes);
    test_version = 0x205;
    CHECK(own_boot_path(path));
    CHECK(WkwdfxPath(path, source, "WKS600L.SYS"));
    {
        unsigned char stale[0x400];

        amd64_image(stale, sizeof(stale), 9);
        CHECK(write_fixture(path, stale, sizeof(stale)));
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_SOURCE);
        CHECK(own_key_absent(own_journal_root()));
        CHECK(amd64_source(source, 1));
    }
    fail_refresh = 1;
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_LOCKED);
    CHECK(own_key_absent(OWN_BOOT) && own_key_absent(own_journal_root()));
    fail_refresh = 0;
    /* Outside NT 3.1 to 4.0 a legacy registration does not change the
     * route write: Route absent is written own (record 0101, amendment for
     * NT 3.1 to 3.51, "The route WKWDFX writes"). */
    {
        TestKey *mapping = find_key(WK_WDF_LEGACY_MAPPING_A, 1);

        CHECK(mapping && test_set((HKEY)mapping, "Service", REG_SZ, (const BYTE *)"Wdf01000",
                                  sizeof("Wdf01000")) == ERROR_SUCCESS);
        CHECK(find_key(WK_WDF_LEGACY_SERVICE_A, 1));
    }
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    {
        char route[16];

        CHECK(own_read_string(OWN_CONTROL, "Route", route, sizeof(route)) == ERROR_SUCCESS &&
              !strcmp(route, "own"));
    }
    CHECK(own_read_state(kit, &state, 1) == WKWDFX_OK && state.active == 1 && refreshes == 1);
    CHECK(!strcmp(state.build[0].id, "amd64-1"));
    CHECK(WkwdfxPath(owner_image, kit, "KMDF\\amd64\\WKWDFH.SYS") &&
          !own_file_absent(owner_image));
    own_value(&v, OWN_OWNER, "Start", REG_DWORD, SERVICE_DEMAND_START, NULL);
    CHECK(own_compare(&v) == ERROR_SUCCESS);
    own_value(&v, OWN_BOOT, "ImagePath", REG_SZ, 0, "System32\\drivers\\WKWDFB.SYS");
    CHECK(own_compare(&v) == ERROR_SUCCESS);
    own_value(&v, OWN_BOOT, "Start", REG_DWORD, SERVICE_BOOT_START, NULL);
    CHECK(own_compare(&v) == ERROR_SUCCESS);
    CHECK(amd64_refresh(source));

    own_value(&v, OWN_BOOT, "ImagePath", REG_SZ, 0, OWN_BOOT_LEGACY_IMAGE);
    CHECK(test_set((HKEY)find_key(OWN_BOOT, 0), v.name, REG_EXPAND_SZ, v.data, v.bytes) == ERROR_SUCCESS);
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OWNERSHIP);
    CHECK(test_set((HKEY)find_key(OWN_BOOT, 0), v.name, REG_SZ, v.data, v.bytes) == ERROR_SUCCESS);
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && !armed && refreshes == 1);

    CHECK(amd64_source(source, 2));
    fail_refresh = 1;
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_LOCKED && !armed);
    CHECK(own_read_string(OWN_CONTROL, "ActiveBuild", active, sizeof(active)) == ERROR_SUCCESS);
    CHECK(!strcmp(active, "amd64-1"));
    fail_refresh = 0;
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && armed == 2 && refreshes == 2);
    CHECK(own_read_string(OWN_CONTROL, "ActiveBuild", active, sizeof(active)) == ERROR_SUCCESS);
    CHECK(!strcmp(active, "amd64-2"));
    CHECK(WkwdfxPath(path, kit, "KMDF\\amd64-1\\WDFLDR.SYS") && !own_file_absent(path));
    for (i = 0; i < armed; ++i)
        CHECK(MoveFileExA(arm_from[i], arm_to[i], MOVEFILE_REPLACE_EXISTING));
    own_value(&v, OWN_CONTROL "\\Boot", "ActiveBuild", REG_SZ, 0, active);
    CHECK(own_put(&v) == 1);
    own_value(&v, OWN_CONTROL "\\Boot", "Route", REG_SZ, 0, "own");
    CHECK(own_put(&v) == 1);
    CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK);
    CHECK(WkwdfxPath(path, kit, "KMDF\\amd64-1\\WDFLDR.SYS") && own_file_absent(path));
    CHECK(amd64_carriers());

    owner_present = owner_case != AMD64_OWNER_REGISTRY_ONLY;
    owner_held = failure != NULL || owner_case == AMD64_OWNER_HELD;
    owner_deletes = owner_queries = scm_stops = scm_deletes = 0;
    scm_marked = owner_marked = 0;
    scm_present = scm_running = 1;
    scm_can_stop = 0;
    if (failure) {
        CHECK(amd64_remove_flush(kit, failure));
    } else {
        CHECK(amd64_remove(kit, owner_case, &state, owner_image));
    }
    CHECK(own_key_absent(OWN_SERVICE));
    CHECK(own_file_absent(state.publisher) && own_file_absent(owner_image));
    CHECK(WkwdfxPath(path, kit, "KMDF") && own_file_absent(path));
    CHECK(own_key_absent(OWN_OWNER) && own_key_absent(OWN_BOOT) && own_key_absent(own_journal_root()));
    for (i = 0; i < WKWDFX_OWN_FILES + OWN_AMD64_EXTRAS; ++i)
        CHECK(WkwdfxPath(path, source, own_files[i]) && DeleteFileA(path));
    CHECK(RemoveDirectoryA(source) && RemoveDirectoryA(kit) && RemoveDirectoryA(drivers));
    return 1;
}

/* Record 0101, amendment for NT 3.1 to 3.51: the hosted x86 pair on NT 3.x,
 * its kit volume, the route a fresh install writes and its order, the
 * publication guard, the flush rules, the phase classifier that status and
 * every retry share, the marker cases, rollback, removal and status. */
static int mock_guard_take(void)
{
    ++guard_takes;
    if (guard_host != OWN_HOST_UNLOCKED)
        guard_locked = 1;
    return guard_host;
}

static void mock_guard_drop(void)
{
    guard_locked = 0;
}

/* Deletions the volume has not flushed: each file or folder is moved to a
 * grave by its handle, which keeps its identity, and a power loss before
 * the volume flush moves it back; the flush deletes it. */
static struct { char from[WKCLAIM_PATH], grave[WKCLAIM_PATH]; } graves[64];
static unsigned grave_count, grave_number, graves_restored;
static const char *grave_root;

static LONG WINAPI grave_delete(HANDLE file, IoStatus *io, void *info, ULONG length, int kind)
{
    FinalPathFn final = (FinalPathFn)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"),
                                                    "GetFinalPathNameByHandleA");
    char path[WKCLAIM_PATH + 8];
    DWORD size;

    (void)io; (void)info; (void)length; (void)kind;
    size = final ? final(file, path, sizeof(path), 0) : 0;
    if (size < 5 || size >= sizeof(path) || grave_count == sizeof(graves) / sizeof(graves[0]))
        return (LONG)0xC0000001UL;
    strcpy(graves[grave_count].from, path + 4); /* \\?\ */
    sprintf(graves[grave_count].grave, "%s\\grave%u", grave_root, ++grave_number);
    if (!rename_open(file, graves[grave_count].grave))
        return (LONG)0xC0000101UL;
    ++grave_count;
    return 0;
}

static void graves_flushed(void)
{
    while (grave_count) {
        --grave_count;
        if (!DeleteFileA(graves[grave_count].grave))
            (void)RemoveDirectoryA(graves[grave_count].grave);
    }
}

/* The last deleted first: a folder before the files that were in it. */
static void graves_reset(void)
{
    while (grave_count) {
        --grave_count;
        graves_restored += MoveFileA(graves[grave_count].grave, graves[grave_count].from) != 0;
    }
}

static int fail_volume, volume_skip;
static unsigned volume_flushes;
static int mock_volume_flush(const char *root)
{
    (void)root;
    if (volume_skip) {
        --volume_skip;
    } else if (fail_volume) {
        --fail_volume;
        return 0;
    }
    ++volume_flushes;
    log_write("volume");
    graves_flushed();
    return 1;
}

static void x86_image(unsigned char *image, unsigned size, unsigned tag)
{
    unsigned char *opt = image + 0x58, *section = opt + 0xe0;

    memset(image, 0, size);
    image[0] = 'M'; image[1] = 'Z';
    fixture32(image + 60, 0x40);
    fixture32(image + 0x40, 0x4550);
    fixture32(image + 0x44, 0x0001014c);
    fixture32(image + 0x54, 0x010200e0);
    fixture32(opt, 0x10b);
    fixture32(opt + 16, 0x1000);
    fixture32(opt + 28, 0x10000);
    fixture32(opt + 32, 0x1000);
    fixture32(opt + 36, 0x200);
    fixture32(opt + 56, 0x2000);
    fixture32(opt + 60, 0x200);
    fixture32(opt + 68, 1);
    fixture32(opt + 92, 16);
    memcpy(section, ".text", 5);
    fixture32(section + 8, 0x200);
    fixture32(section + 12, 0x1000);
    fixture32(section + 16, 0x200);
    fixture32(section + 20, 0x200);
    fixture32(section + 36, 0x60000020);
    image[0x200] = (unsigned char)tag;
}

static unsigned source_salt; /* another package of the same number */

static int x86_source(const char *source, unsigned sequence)
{
    unsigned char image[0x400], manifest[WKWDFX_OWN_MANIFEST_SIZE] = {0};
    char path[WKCLAIM_PATH];
    unsigned i;

    memcpy(manifest, "WKOWN002", 8);
    fixture32(manifest + 8, 0x14c);
    fixture32(manifest + 12, sequence);
    for (i = 0; i < WKWDFX_FILE_COUNT; ++i) {
        x86_image(image, sizeof(image), sequence + i + source_salt);
        CHECK(WkwdfxPath(path, source, own_files[i]) && write_fixture(path, image, sizeof(image)));
        fixture32(manifest + 24 + 36 * i, sizeof(image));
        WkSha256(image, sizeof(image), manifest + 28 + 36 * i);
    }
    CHECK(WkwdfxPath(path, source, "OWN.MET") && write_fixture(path, manifest, sizeof(manifest)));
    return 1;
}

/* NULL: Route absent. */
static int value_is(const char *name, const char *expected)
{
    char text[64];
    LONG rc = own_read_string(OWN_CONTROL, name, text, sizeof(text));

    if (!expected)
        return rc == ERROR_FILE_NOT_FOUND;
    return rc == ERROR_SUCCESS && !strcmp(text, expected);
}

static int route_is(const char *expected)
{
    return value_is("Route", expected);
}

static int marker_is(int present)
{
    return value_is(OWN_ROUTE_SET_BY, present ? "wkwdfx" : NULL);
}

static void put_text(const char *key, const char *name, const char *text)
{
    TestKey *k = find_key(key, 1);

    if (k)
        test_set((HKEY)k, name, REG_SZ, (const BYTE *)text, (DWORD)strlen(text) + 1);
}

static void drop_value(const char *key, const char *name)
{
    TestKey *k = find_key(key, 0);

    if (k)
        (void)test_delete_value((HKEY)k, name);
}

/* WDMHOST's snapshot of this boot, and the restart that ends it. */
static void snapshot_put(const char *route, const char *build, int ready)
{
    if (route)
        put_text(OWN_CONTROL "\\Boot", "Route", route);
    if (build)
        put_text(OWN_CONTROL "\\Boot", "ActiveBuild", build);
    if (ready)
        find_key(OWN_CONTROL "\\Boot\\Ready", 1);
}

static void restart(void)
{
    (void)test_delete_key(OWN_CONTROL "\\Boot\\Ready");
    (void)test_delete_key(OWN_CONTROL "\\Boot");
    /* WDMHOST's volatile key goes with the boot. */
    drop_value(OWN_HOST_MARKER, "State");
    (void)test_delete_key(OWN_HOST_MARKER);
    guard_host = OWN_HOST_STOPPED;
}

/* A start of WDMHOST: the Service Control Manager refuses it while its
 * database is locked; otherwise the host runs and its publisher captures
 * the route (wkwdfboot.c: Route, ActiveBuild for the own route, Ready). */
static unsigned starts_refused, starts_made;

static void service_start(void)
{
    char route[16], id[WKWDFX_OWN_ID_SIZE];

    if (guard_locked) {
        ++starts_refused;
        return;
    }
    ++starts_made;
    guard_host = OWN_HOST_RUNNING;
    if (own_read_string(OWN_CONTROL, "Route", route, sizeof(route)) != ERROR_SUCCESS)
        strcpy(route, "off");
    snapshot_put(route, !strcmp(route, "own") &&
                 own_read_string(OWN_CONTROL, "ActiveBuild", id, sizeof(id)) == ERROR_SUCCESS ? id : NULL, 1);
}

static void x86_reset(void)
{
    memset(registry, 0, sizeof(registry));
    memset(durable, 0, sizeof(durable));
    fail_key = fail_value = NULL;
    fail_flush_at = 0;
    fail_flush_path = NULL;
    fail_flush_left = 0;
    fail_volume = volume_skip = 0;
    write_log[0] = '\0';
    hive_added = hive_unsettled = 0;
    hive_violations = hive_volumes = 0;
    guard_host = OWN_HOST_STOPPED;
    guard_locked = 0;
    find_key(OWN_SESSION, 1);
    memcpy(durable[0], registry, sizeof(registry));
    memcpy(durable[1], registry, sizeof(registry));
}

enum { LEGACY_NONE, LEGACY_MICROSOFT, LEGACY_LONG, LEGACY_NO_SERVICE, LEGACY_OTHER };

static void x86_legacy(int kind)
{
    if (kind == LEGACY_NONE)
        return;
    put_text(WK_WDF_LEGACY_MAPPING_A, "Service",
             kind == LEGACY_LONG ? "Wdf01000x" : kind == LEGACY_OTHER ? "Wdf0100" : "Wdf01000");
    if (kind != LEGACY_NO_SERVICE)
        find_key(WK_WDF_LEGACY_SERVICE_A, 1);
}

static int x86_nothing_written(const char *kit)
{
    char path[WKCLAIM_PATH];

    CHECK(own_key_absent(own_journal_root()) && own_key_absent(OWN_BUILDS));
    CHECK(own_key_absent(OWN_SERVICE));
    CHECK(value_is("ActiveBuild", NULL) && value_is("KitRoot", NULL));
    CHECK(WkwdfxPath(path, kit, "KMDF") && own_file_absent(path));
    return 1;
}

static int kit_file(const char *kit, const char *name, int present)
{
    char path[WKCLAIM_PATH];

    CHECK(WkwdfxPath(path, kit, name));
    return present ? !own_file_absent(path) : own_file_absent(path);
}

static int phase_is(const char *kit, enum OwnPhase expected)
{
    OwnState s;
    enum OwnPhase phase;

    CHECK(own_read_state(kit, &s, 1) == WKWDFX_OK);
    (void)own_phase(&s, &phase, 0);
    if (phase != expected)
        printf("phase %s, expected %s\n", own_phase_names[phase], own_phase_names[expected]);
    return phase == expected;
}

static int ends_with(const char *text, const char *tail)
{
    size_t a = strlen(text), b = strlen(tail);

    return a >= b && !strcmp(text + a - b, tail);
}

static TestKey saved_view[48];

static void view_keep(void)
{
    memcpy(saved_view, registry, sizeof(saved_view));
}

static int view_kept(void)
{
    return !memcmp(saved_view, registry, sizeof(saved_view));
}

/* Install, check, remove; Route is expected after the install and after
 * the removal. */
static int x86_round(const char *source, const char *kit, int legacy, const char *before,
                     const char *installed, DWORD set_route, const char *removed)
{
    HKEY key;
    OwnRecord r;
    unsigned flushes;

    x86_reset();
    x86_legacy(legacy);
    if (before)
        put_text(OWN_CONTROL, "Route", before);
    hive_added = hive_unsettled = 0;
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_ABSENT);
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    CHECK(hive_volumes && !hive_violations && !hive_added && !hive_unsettled);
    CHECK(route_is(installed));
    CHECK(own_journal(0, 0, 0, &key) == WKWDFX_OK && key);
    CHECK(own_record_get(key, &r) == ERROR_SUCCESS && r.set_route == set_route);
    CHECK((r.new_keys & OWN_FLAGS) == OWN_FLAGS);
    CHECK(marker_is(set_route != 0));
    view_keep();
    flushes = flush_count;
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    CHECK(view_kept() && flushes == flush_count);
    /* Both Setups let their record go when the removal and the status name
     * another owner: another folder's ledger does, a newer one or one that
     * names no folder does not. */
    {
        BYTE raw[sizeof(OwnRecord) + 1];
        DWORD type, size = sizeof(raw);

        memset(raw, 0, sizeof(raw));
        CHECK(RegQueryValueExA(key, OWN_RECORD_NAME, NULL, &type, raw, &size) == ERROR_SUCCESS);
        CHECK(RegSetValueExA(key, OWN_RECORD_NAME, 0, REG_BINARY, raw, size + 1) == ERROR_SUCCESS);
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_DAMAGED && WkclaimWinRemoveOwn(kit, NULL) != WKWDFX_OK);
        raw[offsetof(OwnRecord, root)] ^= 1;
        CHECK(RegSetValueExA(key, OWN_RECORD_NAME, 0, REG_BINARY, raw, size) == ERROR_SUCCESS);
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OWNERSHIP && WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OWNERSHIP);
        raw[offsetof(OwnRecord, root)] = 0;
        CHECK(RegSetValueExA(key, OWN_RECORD_NAME, 0, REG_BINARY, raw, size) == ERROR_SUCCESS);
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_DAMAGED && WkclaimWinRemoveOwn(kit, NULL) != WKWDFX_OK);
        memcpy(registry, saved_view, sizeof(saved_view));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    }
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK);
    CHECK(route_is(removed));
    CHECK(x86_nothing_written(kit) && marker_is(0));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_ABSENT);
    return 1;
}

/* A reset at a step: the run stops there and only what was flushed
 * survives. Other steps can arm a fault or start WDMHOST. */
static jmp_buf reset_jump;
static unsigned long reset_at, arm_at, start_at, arm_offset = 1;
static const char *arm_path;

static void reset_step(unsigned long step)
{
    if (step == arm_at) {
        if (arm_path) {
            fail_flush_path = arm_path;
            fail_flush_left = 1;
        } else {
            fail_flush_at = flush_count + arm_offset;
        }
    }
    if (step == start_at)
        service_start();
    if (step == reset_at) {
        close_held();
        longjmp(reset_jump, 1);
    }
}

static int install_reset(const char *source, const char *kit, unsigned long step)
{
    reset_at = step;
    if (!setjmp(reset_jump))
        CHECK(WkclaimWinInstallOwn(source, kit, reset_step) < 0); /* never: the step resets */
    reset_at = 0;
    /* The reset ended the process that held the guard. */
    own_guard_owner = own_guard_depth = 0;
    own_guard_quiet = guard_locked = 0;
    power_loss();
    return 1;
}

/* The order (record 0101, "The route WKWDFX writes"): the build complete
 * and flushed, the volume, the journal naming the build, ActiveBuild, the
 * journal with the route decided, RouteSetBy, Route. */
static int x86_order(const char *source, const char *kit)
{
    static const DWORD systems[] = { 0x0A03, 0x3203, 0x3303, 0x0004 };
    unsigned i;

    for (i = 0; i < sizeof(systems) / sizeof(systems[0]); ++i) {
        test_version = systems[i];
        x86_reset();
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        /* The images' volume before the registration, which ends with
         * KitRoot; the selectable flag before ActiveBuild. */
        CHECK(ends_with(write_log, "volume;journal;KitRoot;journal;ActiveBuild;journal;RouteSetBy;Route;"));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
        /* An explicit Microsoft selection is kept: no route write at all. */
        x86_reset();
        put_text(OWN_CONTROL, "Route", "microsoft");
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        CHECK(ends_with(write_log, "volume;journal;KitRoot;journal;ActiveBuild;journal;"));
        CHECK(!strstr(write_log, "RouteSetBy") && route_is("microsoft"));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    }
    test_version = 0x0A03;
    /* The volume flush failing: no ActiveBuild, and the attempt undone. */
    x86_reset();
    fail_volume = 1;
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_WRITE);
    fail_volume = 0;
    CHECK(!strstr(write_log, "ActiveBuild") && x86_nothing_written(kit) && route_is(NULL));
    printf("wkclaim_win: NT 3.x install order: the images, the volume, the registration, the selectable flag, ActiveBuild, the journal, RouteSetBy, Route\n");
    return 1;
}

/* Status and retry for each row of the fresh install's phase table, the
 * reset after each step (each after its flush): status names the pending
 * install, the removal undoes it, the install finishes it; a host started
 * before the route key existed and running without a snapshot does not
 * stop the undo of a build no capture could select. */
static int x86_resets(const char *source, const char *kit)
{
    static const struct {
        unsigned long step;
        enum OwnPhase phase;
    } steps[] = {
        { 129, OWN_PHASE_STAGING }, { 130, OWN_PHASE_STAGING }, { 131, OWN_PHASE_NAMED },
        { STEP_VOLUME, OWN_PHASE_NAMED }, { 140, OWN_PHASE_REGISTERING },
        { 148, OWN_PHASE_REGISTERING }, { 152, OWN_PHASE_REGISTERING }, { 153, OWN_PHASE_REGISTERED },
        { STEP_NAMED, OWN_PHASE_REGISTERED }, { STEP_ACTIVE, OWN_PHASE_REGISTERED },
        { STEP_DECIDED, OWN_PHASE_REGISTERED }, { STEP_MARKER, OWN_PHASE_REGISTERED },
        { STEP_ROUTE, OWN_PHASE_INSTALLED }
    };
    unsigned i, mode, takes;
    int rc;

    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i)
        for (mode = 0; mode < 3; ++mode) {
            x86_reset();
            CHECK(install_reset(source, kit, steps[i].step));
            CHECK(phase_is(kit, steps[i].phase));
            rc = WkclaimWinStatusOwn(kit);
            CHECK(rc == (steps[i].phase == OWN_PHASE_INSTALLED ? WKWDFX_OK : WKWDFX_STATUS_PENDING_INSTALL));
            if (mode == 1) {
                /* Keep: install again finishes it. Registering or
                 * registered, before ActiveBuild: the retry rewrites the
                 * whole registration first (KitRoot, the last value, among
                 * it), with no new volume flush and no undo; earlier, it
                 * undoes the attempt and starts afresh. */
                write_log[0] = '\0';
                CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
                CHECK(route_is("own") && marker_is(1) && WkclaimWinStatusOwn(kit) == WKWDFX_OK);
                if (steps[i].phase == OWN_PHASE_REGISTERING)
                    CHECK(!strcmp(write_log, "KitRoot;journal;ActiveBuild;journal;RouteSetBy;Route;"));
                else if (steps[i].step == 153)
                    CHECK(!strcmp(write_log, "journal;ActiveBuild;journal;RouteSetBy;Route;"));
                else if (steps[i].step < 140)
                    CHECK(strstr(write_log, "volume;journal;KitRoot;") != NULL);
            }
            if (mode == 2) {
                /* WDMHOST running without a snapshot: a build that was
                 * never selectable is undone with no route-wide write. */
                guard_host = OWN_HOST_RUNNING;
                takes = guard_takes;
                view_keep();
                route_watch = 1;
                route_violations = 0;
                rc = WkclaimWinRemoveOwn(kit, NULL);
                route_watch = 0;
                CHECK(!route_violations);
                if (steps[i].step < STEP_NAMED) {
                    CHECK(rc == WKWDFX_OK && guard_takes == takes);
                } else {
                    CHECK(rc == WKWDFX_GUARD && view_kept() && guard_takes == takes + 1);
                    guard_host = OWN_HOST_STOPPED;
                }
            }
            CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK);
            CHECK(x86_nothing_written(kit) && route_is(NULL) && marker_is(0));
            if (mode == 0) {
                /* The next install starts afresh from what the undo left. */
                CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && route_is("own"));
                CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
            }
        }
    printf("wkclaim_win: NT 3.x fresh install: status and retry at %u steps of the phase table passed\n",
           (unsigned)(sizeof(steps) / sizeof(steps[0])));
    return 1;
}

/* The marker cases ("The route WKWDFX writes"). */
static int x86_markers(const char *source, const char *kit)
{
    unsigned legacy;

    for (legacy = 0; legacy < 2; ++legacy) {
        const char *written = legacy ? "microsoft" : "own";

        /* The journal says WKWDFX is writing; no RouteSetBy, Route or
         * PendingRoute: its own cut write. The retry finishes it marker
         * first; a rollback drops it. */
        x86_reset();
        x86_legacy(legacy ? LEGACY_MICROSOFT : LEGACY_NONE);
        CHECK(install_reset(source, kit, STEP_DECIDED));
        CHECK(marker_is(0) && route_is(NULL));
        write_log[0] = '\0';
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        CHECK(!strcmp(write_log, "RouteSetBy;Route;") && route_is(written) && marker_is(1));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
        x86_reset();
        x86_legacy(legacy ? LEGACY_MICROSOFT : LEGACY_NONE);
        CHECK(install_reset(source, kit, STEP_DECIDED));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
        CHECK(route_is(NULL) && marker_is(0));

        /* RouteSetBy, Route absent, a PendingRoute: the user's selection
         * stays and RouteSetBy goes. */
        x86_reset();
        x86_legacy(legacy ? LEGACY_MICROSOFT : LEGACY_NONE);
        CHECK(install_reset(source, kit, STEP_MARKER));
        put_text(OWN_CONTROL, "PendingRoute", legacy ? "own" : "microsoft");
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_INSTALL);
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        CHECK(marker_is(0) && route_is(NULL) && value_is("PendingRoute", legacy ? "own" : "microsoft"));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK && phase_is(kit, OWN_PHASE_YIELDED));
        drop_value(OWN_CONTROL, "PendingRoute");

        /* A promotion cut after it deleted RouteSetBy and before it wrote
         * Route: WKWDFX owns nothing and writes neither back; the next
         * boot's publisher finishes the promotion. */
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK);
        x86_reset();
        x86_legacy(legacy ? LEGACY_MICROSOFT : LEGACY_NONE);
        CHECK(install_reset(source, kit, STEP_MARKER));
        drop_value(OWN_CONTROL, OWN_ROUTE_SET_BY);
        put_text(OWN_CONTROL, "PendingRoute", "microsoft");
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        CHECK(marker_is(0) && route_is(NULL) && value_is("PendingRoute", "microsoft"));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
        CHECK(marker_is(0) && value_is("PendingRoute", "microsoft"));
    }

    /* A marker left without its route and without a journal is stale:
     * status reads it as it is, any other run deletes it; with its route
     * it stays. */
    x86_reset();
    put_text(OWN_CONTROL, OWN_ROUTE_SET_BY, "wkwdfx");
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_ABSENT && marker_is(1));
    CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK && marker_is(0));
    put_text(OWN_CONTROL, OWN_ROUTE_SET_BY, "wkwdfx");
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && marker_is(0));
    put_text(OWN_CONTROL, OWN_ROUTE_SET_BY, "wkwdfx");
    write_log[0] = '\0';
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    CHECK(!strncmp(write_log, "journal;", 8) && marker_is(1) && route_is("own"));
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit) && marker_is(0));
    put_text(OWN_CONTROL, "Route", "microsoft");
    put_text(OWN_CONTROL, OWN_ROUTE_SET_BY, "wkwdfx");
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && marker_is(1));
    printf("wkclaim_win: NT 3.x route marker cases passed\n");
    return 1;
}

/* "Flushes": a step counts done only after its key's flush succeeded. */
static int x86_flushes(const char *source, const char *kit)
{
    unsigned reset;

    /* ActiveBuild written, its flush failed: the build and the journal
     * stay; a retry at once finishes the install, and so does one after a
     * reset that lost the write. */
    for (reset = 0; reset < 2; ++reset) {
        x86_reset();
        arm_at = STEP_NAMED;
        arm_path = NULL;
        CHECK(WkclaimWinInstallOwn(source, kit, reset_step) == WKWDFX_WRITE);
        arm_at = 0;
        CHECK(value_is("ActiveBuild", "x86-1") && route_is(NULL) && marker_is(0));
        CHECK(kit_file(kit, "KMDF\\x86-1\\WDF01000.SYS", 1) && !own_key_absent(own_journal_root()));
        if (reset) {
            power_loss();
            CHECK(value_is("ActiveBuild", NULL));
        }
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_INSTALL);
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && route_is("own"));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    }
    /* RouteSetBy written, its flush failed (the route decided, the control
     * key flushed first): no Route follows; the retry finishes it. */
    for (reset = 0; reset < 2; ++reset) {
        x86_reset();
        arm_at = STEP_DECIDED;
        arm_offset = 2;
        arm_path = NULL;
        CHECK(WkclaimWinInstallOwn(source, kit, reset_step) == WKWDFX_WRITE);
        arm_at = 0;
        arm_offset = 1;
        CHECK(route_is(NULL) && marker_is(1));
        if (reset) {
            power_loss();
            CHECK(marker_is(0));
        }
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_INSTALL);
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && route_is("own") && marker_is(1));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    }
    /* A removal whose detach flush fails deletes no build. */
    for (reset = 0; reset < 2; ++reset) {
        x86_reset();
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        arm_at = STEP_DETACHING;
        arm_path = OWN_CONTROL;
        CHECK(WkclaimWinRemoveOwn(kit, reset_step) == WKWDFX_WRITE);
        arm_at = 0;
        CHECK(kit_file(kit, "KMDF\\x86-1\\WDF01000.SYS", 1) && kit_file(kit, "KMDF\\x86-1\\WDFLDR.SYS", 1));
        if (reset)
            power_loss();
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    }
    printf("wkclaim_win: NT 3.x flush rules: ActiveBuild and detach flush failures passed\n");
    return 1;
}

/* "Publication guard": the SCM lock, then WDMHOST's state, then the
 * snapshot. */
static int x86_guard(const char *source, const char *kit)
{
    char path[WKCLAIM_PATH];
    unsigned takes;

    guard_owed = 1;
    guard_violations = 0;
    /* Running without a snapshot: its own code, nothing changed, never 6. */
    x86_reset();
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    guard_host = OWN_HOST_RUNNING;
    view_keep();
    takes = guard_takes;
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_GUARD && view_kept() && guard_takes == takes + 1);
    CHECK(!guard_locked && WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    /* Running, an incomplete or unreadable snapshot: the same. */
    snapshot_put("own", "x86-1", 0);
    view_keep();
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_GUARD && view_kept());
    restart();
    guard_host = OWN_HOST_STOPPED;
    snapshot_put(NULL, NULL, 0);
    {
        DWORD number = 1;
        test_set((HKEY)find_key(OWN_CONTROL "\\Boot", 1), "ActiveBuild", REG_DWORD,
                 (const BYTE *)&number, sizeof(number));
    }
    view_keep();
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_GUARD && view_kept());
    restart();
    /* Neither running nor stopped, or the database not locked. */
    guard_host = OWN_HOST_OTHER;
    view_keep();
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_GUARD && view_kept());
    guard_host = OWN_HOST_UNLOCKED;
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_GUARD && view_kept());
    /* maintain reads the route only under the guard, so it refuses too. */
    view_keep();
    CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_GUARD && view_kept());
    guard_host = OWN_HOST_STOPPED;
    CHECK(!guard_violations);

    /* Running with a complete snapshot naming the build: the detach is
     * complete and flushed, the build stays until a restart (6). */
    guard_host = OWN_HOST_RUNNING;
    snapshot_put("own", "x86-1", 1);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_LOCKED && !guard_violations);
    CHECK(route_is(NULL) && value_is("ActiveBuild", NULL));
    CHECK(kit_file(kit, "KMDF\\x86-1\\WDF01000.SYS", 1));
    power_loss();
    CHECK(route_is(NULL) && value_is("ActiveBuild", NULL));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
    restart();
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));

    /* Stopped, a snapshot a start published before failing: its build is
     * kept as well. */
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    snapshot_put("own", "x86-1", 1);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_LOCKED && kit_file(kit, "KMDF\\x86-1\\WDFLDR.SYS", 1));
    restart();
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    /* The running boot captured a build with an image missing: the selection
     * goes all the same, the rest after the restart. */
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1\\WDFLDR.SYS") && DeleteFileA(path));
    snapshot_put("own", "x86-1", 1);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_LOCKED && kit_file(kit, "KMDF\\x86-1\\WDF01000.SYS", 1));
    CHECK(route_is(NULL) && value_is("ActiveBuild", NULL));
    restart();
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    /* A start cut after its Route and before its build: no build named. */
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    snapshot_put("own", NULL, 0);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    restart();
    /* Running with a complete snapshot of Microsoft's route. */
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    guard_host = OWN_HOST_RUNNING;
    snapshot_put("microsoft", NULL, 1);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    restart();
    /* WDMHOST not registered (a wizard installation before the user
     * registered it). */
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    guard_host = OWN_HOST_ABSENT;
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    guard_host = OWN_HOST_STOPPED;
    /* A service start attempted between the guard's check and the build's
     * retirement is refused while the lock is held. */
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    starts_refused = starts_made = 0;
    start_at = STEP_DETACHED;
    CHECK(WkclaimWinRemoveOwn(kit, reset_step) == WKWDFX_OK);
    start_at = 0;
    CHECK(starts_refused == 1 && !starts_made && x86_nothing_written(kit) && !guard_locked);
    CHECK(!guard_violations);
    guard_owed = 0;
    /* Exit code 6 keeps its one meaning: a restart answer other than a
     * flushed detach keeping a captured build (here a rename queued into
     * the kit's KMDF folder) is a failure that keeps the journal. */
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    {
        char queued[WKCLAIM_PATH + 32];
        size_t length;

        sprintf(queued, "\\??\\%s\\KMDF\\x86-1\\WDFLDR.SYS", kit);
        length = strlen(queued);
        queued[length + 1] = queued[length + 2] = '\0';
        test_set((HKEY)find_key(OWN_SESSION, 1), "PendingFileRenameOperations", REG_MULTI_SZ,
                 (const BYTE *)queued, (DWORD)length + 3);
    }
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE && kit_file(kit, "KMDF\\x86-1\\WDFLDR.SYS", 1));
    drop_value(OWN_SESSION, "PendingFileRenameOperations");
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    printf("wkclaim_win: NT 3.x publication guard: lock, host state and snapshot passed\n");
    return 1;
}

/* An upgrade over x86-1: status and retry after each step, with each
 * caller of "Recovery by operation"; maintain's restart answer. */
static int x86_upgrade(const char *source, const char *kit)
{
    static const struct {
        unsigned long step;
        int status;
    } steps[] = {
        { 150, WKWDFX_STATUS_PENDING_UPGRADE }, { 130, WKWDFX_STATUS_PENDING_UPGRADE },
        { 131, WKWDFX_STATUS_PENDING_UPGRADE }, { STEP_STAGED_VOLUME, WKWDFX_STATUS_PENDING_UPGRADE },
        { 160, WKWDFX_STATUS_PENDING_UPGRADE },
        { 168, WKWDFX_STATUS_PENDING_UPGRADE }, { STEP_UPGRADE_VOLUME, WKWDFX_STATUS_PENDING_UPGRADE },
        { 174, WKWDFX_STATUS_PENDING_UPGRADE }, { 176, WKWDFX_STATUS_PENDING_UPGRADE_AFTER }
    };
    unsigned i, keep;

    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i)
        for (keep = 0; keep < 2; ++keep) {
            x86_reset();
            CHECK(x86_source(source, 1));
            CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
            CHECK(x86_source(source, 2));
            CHECK(install_reset(source, kit, steps[i].step));
            CHECK(WkclaimWinStatusOwn(kit) == steps[i].status);
            if (keep) {
                CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
                CHECK(value_is("ActiveBuild", "x86-2"));
                /* No capture holds a build while WDMHOST is stopped with no
                 * snapshot: maintain retires the earlier one. */
                CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK);
                CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK && kit_file(kit, "KMDF\\x86-1", 0));
            }
            CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
            CHECK(route_is(NULL));
        }
    /* The new build selected while the running boot holds the earlier one:
     * maintain keeps it and says so with its own code. */
    x86_reset();
    CHECK(x86_source(source, 1));
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    CHECK(x86_source(source, 2));
    write_log[0] = '\0';
    i = volume_flushes;
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    /* The new build's volume flushed before its registration and again
     * before its ActiveBuild. */
    CHECK(ends_with(write_log, "volume;ActiveBuild;") && volume_flushes == i + 2);
    guard_host = OWN_HOST_RUNNING;
    snapshot_put("own", "x86-1", 1);
    CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_DEFERRED);
    CHECK(kit_file(kit, "KMDF\\x86-1\\WDF01000.SYS", 1));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_UPGRADE_AFTER);
    /* Running without a snapshot: the guard refuses. */
    restart();
    guard_host = OWN_HOST_RUNNING;
    CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_GUARD);
    /* After the restart that captured the new build. */
    snapshot_put("own", "x86-2", 1);
    CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK);
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK && kit_file(kit, "KMDF\\x86-1", 0));
    CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK);
    restart();
    /* An upgrade whose ActiveBuild did not reach the registry is on the
     * earlier side. */
    fail_key = OWN_CONTROL;
    fail_value = "ActiveBuild";
    CHECK(x86_source(source, 3));
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_WRITE);
    fail_key = fail_value = NULL;
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_UPGRADE && value_is("ActiveBuild", "x86-2"));
    /* A removal that finds the side unflushed keeps both builds. */
    fail_flush_path = OWN_CONTROL;
    fail_flush_left = 1;
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE);
    CHECK(kit_file(kit, "KMDF\\x86-2\\WDF01000.SYS", 1) && kit_file(kit, "KMDF\\x86-3\\WDF01000.SYS", 1));
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    CHECK(x86_source(source, 1));
    printf("wkclaim_win: NT 3.x upgrade: status and retry at %u steps, maintain's restart answer passed\n",
           (unsigned)(sizeof(steps) / sizeof(steps[0])));
    return 1;
}

/* A removal reset at its detach, after it, and after its first build:
 * status names the removal; Remove runs again; Keep runs it again, then a
 * fresh install. */
static int x86_removal_phases(const char *source, const char *kit)
{
    static const unsigned long steps[] = { STEP_DETACHING, STEP_DETACHED, STEP_RETIRED };
    unsigned i, keep;

    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i)
        for (keep = 0; keep < 2; ++keep) {
            x86_reset();
            CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
            reset_at = steps[i];
            if (!setjmp(reset_jump))
                CHECK(WkclaimWinRemoveOwn(kit, reset_step) < 0);
            reset_at = 0;
            guard_locked = 0; /* the reset ended the process that held the lock */
            power_loss();
            CHECK(phase_is(kit, i ? OWN_PHASE_DETACHED : OWN_PHASE_DETACHING));
            CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
            CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
            if (keep) {
                CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && route_is("own"));
                CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
            }
        }
    own_guard_owner = own_guard_depth = 0;
    printf("wkclaim_win: NT 3.x removal: status and retry at its detach and retirement passed\n");
    return 1;
}

/* Staging survivors at the names the journal reserved: a folder made
 * before its claim, a staged file filled before its claim; and a
 * survivor no phase allows, which status and every retry call damaged. */
/* The journal as an earlier release left it: a record without this one's
 * flags, so that its slot is read at the long staged names too. */
static void earlier_journal(void)
{
    char path[WKCLAIM_PATH];
    unsigned slot;
    HKEY key;
    OwnRecord r;

    for (slot = 0; slot < OWN_SLOTS; ++slot)
        if (own_journal_path(path, slot, 0) && (key = (HKEY)find_key(path, 0)) != NULL &&
            own_record_get(key, &r) == ERROR_SUCCESS) {
            r.new_keys &= ~OWN_STAGING_FLAGS;
            (void)own_record_put(key, &r);
        }
}

/* And a claim of it with the staged name that release recorded. */
static int earlier_claim(const char *name, const char *target)
{
    unsigned char data[WKCLAIM_SIZE];
    DWORD type, size = sizeof(data);
    WkclaimRecord claim;
    HKEY key;

    CHECK(own_journal(0, 1, 0, &key) == WKWDFX_OK && key);
    CHECK(RegQueryValueExA(key, name, NULL, &type, data, &size) == ERROR_SUCCESS && WkclaimDecode(&claim, data, size));
    CHECK(WkclaimStagedPath(claim.staged, target, WKCLAIM_EARLIER_FILE) && put_claim(key, name, &claim));
    return 1;
}

/* And its first image staged as that release did, its claim with it. */
static int earlier_staged(unsigned upgrade, const char *target, char *staged)
{
    char now[WKCLAIM_PATH];
    unsigned char data[WKCLAIM_SIZE];
    DWORD type, size = sizeof(data), attrs;
    WkclaimRecord claim;
    HANDLE file;
    HKEY key;
    int ok;

    earlier_journal();
    CHECK(WkclaimStagedPath(now, target, WKCLAIM_STAGED_FILE));
    CHECK(WkclaimStagedPath(staged, target, WKCLAIM_EARLIER_FILE) && MoveFileA(now, staged));
    CHECK(own_journal(upgrade ? OWN_SLOTS - 1 : 0, 1, 0, &key) == WKWDFX_OK && key);
    CHECK(RegQueryValueExA(key, "WDFLDR.SYS", NULL, &type, data, &size) == ERROR_SUCCESS &&
          WkclaimDecode(&claim, data, size) && claim.state == WKCLAIM_STAGED);
    strcpy(claim.staged, staged);
    CHECK(examine(staged, GENERIC_READ, &file, &claim.id, &attrs) == WKCLAIM_OPENED);
    ok = put_claim(key, "WDFLDR.SYS", &claim);
    CHECK(CloseHandle(file) && ok);
    return 1;
}

static int x86_staging(const char *source, const char *kit)
{
    char path[WKCLAIM_PATH];
    unsigned form;

    /* This release's 8.3 forms and the long ones an earlier release left. */
    for (form = 0; form < 2; ++form) {
        x86_reset();
        CHECK(install_reset(source, kit, form ? 129 : STEP_DIR_INTENT));
        if (form)
            earlier_journal();
        CHECK(WkwdfxPath(path, kit, form ? "KMDF.WKNEW" : "KMDF") && CreateDirectoryA(path, NULL));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_INSTALL);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit) && own_file_absent(path));

        x86_reset();
        CHECK(install_reset(source, kit, 130));
        if (form)
            earlier_journal();
        CHECK(WkwdfxPath(path, kit, form ? "KMDF\\x86-1\\WDF01000.SYS.KMDFNEW" : "KMDF\\x86-1\\WDF01000.KNW") &&
              write_fixture(path, "MZ", 2));
        CHECK(phase_is(kit, OWN_PHASE_STAGING));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_INSTALL);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit) && own_file_absent(path));
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    }

    /* Something else at a name the journal reserves: damaged. */
    for (form = 0; form < 2; ++form) {
        unsigned char foreign[0x500];

        x86_reset();
        CHECK(install_reset(source, kit, 130));
        if (form)
            earlier_journal();
        memset(foreign, 0x5a, sizeof(foreign));
        CHECK(WkwdfxPath(path, kit, form ? "KMDF\\x86-1\\WDF01000.SYS.KMDFNEW" : "KMDF\\x86-1\\WDF01000.KNW") &&
              write_fixture(path, foreign, sizeof(foreign)));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_DAMAGED);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_STATUS_DAMAGED);
        CHECK(DeleteFileA(path));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    }

    /* A registration value while staging: damaged for status and retry
     * alike, nothing changed. */
    x86_reset();
    CHECK(install_reset(source, kit, 130));
    {
        DWORD sequence = 1;
        test_set((HKEY)find_key(OWN_BUILDS "\\x86-1", 1), "BuildSequence", REG_DWORD,
                 (const BYTE *)&sequence, sizeof(sequence));
    }
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_DAMAGED);
    view_keep();
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_STATUS_DAMAGED && view_kept());
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_STATUS_DAMAGED && view_kept());
    CHECK(kit_file(kit, "KMDF\\x86-1\\WDFLDR.SYS", 1));
    drop_value(OWN_BUILDS "\\x86-1", "BuildSequence");
    (void)test_delete_key(OWN_BUILDS "\\x86-1");
    (void)test_delete_key(OWN_BUILDS);
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_INSTALL);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    printf("wkclaim_win: NT 3.x staging survivors and a damaged staging passed\n");
    return 1;
}

/* A promotion the publisher would make if it could run now: RouteSetBy
 * deleted and flushed, the pending route promoted, PendingRoute deleted. */
static unsigned promotions;

static void promote_if_unlocked(void)
{
    char pending[16];

    if (guard_locked) {
        ++starts_refused;
        return;
    }
    if (own_read_string(OWN_CONTROL, "PendingRoute", pending, sizeof(pending)) != ERROR_SUCCESS)
        return;
    ++promotions;
    drop_value(OWN_CONTROL, OWN_ROUTE_SET_BY);
    put_text(OWN_CONTROL, "Route", pending);
    drop_value(OWN_CONTROL, "PendingRoute");
}

static int claim_kept(const char *name)
{
    HKEY key;
    DWORD type, size = 0;
    LONG rc;

    CHECK(own_journal(0, 1, 0, &key) == WKWDFX_OK && key);
    rc = RegQueryValueExA(key, name, NULL, &type, NULL, &size);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

/* "Flushes" and "Publication guard": moves a reset lost, claims kept until
 * the deletions' volume flush, a staged build's rollback with no
 * route-wide write, and a promotion between a retry's route reads. */
static int x86_moves(const char *source, const char *kit)
{
    char from[WKCLAIM_PATH], to[WKCLAIM_PATH];
    unsigned keep, same;

    /* At this release's 8.3 staged names (form 0), and at the long ones an
     * earlier release used (form 1), which every reader still checks. */
    for (keep = 0; keep < 4; ++keep) {
        unsigned form = keep >> 1;

        /* One image's rename lost: back at its staged name. */
        x86_reset();
        CHECK(install_reset(source, kit, 131));
        if (form)
            earlier_journal();
        CHECK(WkwdfxPath(from, kit, "KMDF\\x86-1\\WDF01000.SYS"));
        CHECK(WkclaimStagedPath(to, from, form ? WKCLAIM_EARLIER_FILE : WKCLAIM_STAGED_FILE));
        CHECK(!form || earlier_claim("WDF01000.SYS", from));
        CHECK(MoveFileA(from, to));
        CHECK(phase_is(kit, OWN_PHASE_NAMED) && WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_INSTALL);
        if (keep & 1)
            CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && route_is("own"));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit) && own_file_absent(to));
        /* An earlier release's build folder's rename lost, its images inside
         * it. On FAT its journal has not the index the folder then has. */
        if (!form || fat_volume)
            continue;
        x86_reset();
        CHECK(install_reset(source, kit, 131));
        earlier_journal();
        CHECK(WkwdfxPath(from, kit, "KMDF\\x86-1"));
        CHECK(WkclaimStagedPath(to, from, WKCLAIM_EARLIER_FOLDER));
        CHECK(MoveFileA(from, to));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_INSTALL);
        if (keep & 1)
            CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && route_is("own"));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit) && own_file_absent(to));
    }
    /* With registration a move is durable: one lost there is damage, for
     * status and the retry alike. */
    x86_reset();
    CHECK(install_reset(source, kit, 140));
    CHECK(WkwdfxPath(from, kit, "KMDF\\x86-1\\WDFLDR.SYS"));
    CHECK(WkclaimStagedPath(to, from, WKCLAIM_STAGED_FILE));
    CHECK(MoveFileA(from, to));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_DAMAGED);
    view_keep();
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_STATUS_DAMAGED && view_kept());
    CHECK(MoveFileA(to, from));
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));

    /* A rollback and a removal keep the claims until the deletions' volume
     * is flushed. */
    x86_reset();
    CHECK(install_reset(source, kit, 153));
    fail_volume = 1;
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE);
    CHECK(claim_kept("WDFLDR.SYS") && claim_kept("WDF01000.SYS"));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    x86_reset();
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    fail_volume = 1;
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE);
    CHECK(claim_kept("WDFLDR.SYS") && !own_key_absent(own_journal_root()));
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    /* The build record and its folder claim, too: the claims' flush made,
     * the one after the folders' deletion failed. */
    x86_reset();
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    volume_skip = 1;
    fail_volume = 1;
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE);
    fail_volume = volume_skip = 0;
    {
        HKEY key;
        OwnRecord r;

        CHECK(own_journal(0, 0, 0, &key) == WKWDFX_OK && key && own_record_get(key, &r) == ERROR_SUCCESS);
    }
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));

    /* Direct Uninstall of a staged build with WDMHOST running without a
     * snapshot: Microsoft's selection from before stays, nothing route-wide
     * is written, no lock is needed. */
    x86_reset();
    put_text(OWN_CONTROL, "Route", "microsoft");
    CHECK(install_reset(source, kit, 152));
    guard_host = OWN_HOST_RUNNING;
    route_watch = 1;
    route_violations = 0;
    {
        unsigned takes = guard_takes;

        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && guard_takes == takes);
    }
    route_watch = 0;
    CHECK(!route_violations && route_is("microsoft") && x86_nothing_written(kit));
    /* An own Route someone set by hand: deleting it is route-wide, so the
     * undo waits for the guard. */
    x86_reset();
    CHECK(install_reset(source, kit, 152));
    put_text(OWN_CONTROL, "Route", "own");
    guard_host = OWN_HOST_RUNNING;
    view_keep();
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_GUARD && view_kept());
    guard_host = OWN_HOST_STOPPED;
    route_watch = 1;
    route_violations = 0;
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && route_is(NULL) && x86_nothing_written(kit));
    route_watch = 0;
    CHECK(!route_violations);

    /* A promotion attempted between a retry's route reads, to another value
     * and to the same one: the guard holds it off, and the retry gives way
     * to the pending selection. */
    for (same = 0; same < 2; ++same) {
        x86_reset();
        CHECK(install_reset(source, kit, STEP_MARKER));
        put_text(OWN_CONTROL, "PendingRoute", same ? "own" : "microsoft");
        starts_refused = promotions = 0;
        own_route_reads = promote_if_unlocked;
        route_watch = 1;
        route_violations = 0;
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        own_route_reads = NULL;
        route_watch = 0;
        CHECK(!promotions && starts_refused && !route_violations);
        CHECK(route_is(NULL) && marker_is(0) && value_is("PendingRoute", same ? "own" : "microsoft"));
        CHECK(phase_is(kit, OWN_PHASE_YIELDED) && WkclaimWinStatusOwn(kit) == WKWDFX_OK);
        drop_value(OWN_CONTROL, "PendingRoute");
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    }
    printf("wkclaim_win: NT 3.x lost moves, claims kept to the volume flush, the unselected rollback and the promotion seam passed\n");
    return 1;
}

/* "Publication guard", its bootstrap: a host running without a snapshot
 * because it started before the route key existed, which it says in its
 * own volatile key. */
static int x86_bootstrap(const char *source, const char *kit)
{
    unsigned takes;

    /* A first install with WDMHOST running and no route key proceeds with
     * the host's marker, under the lock. */
    x86_reset();
    guard_host = OWN_HOST_RUNNING;
    put_text(OWN_HOST_MARKER, "State", OWN_HOST_UNCONFIGURED);
    takes = guard_takes;
    route_watch = 1;
    route_violations = 0;
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && guard_takes == takes + 1);
    route_watch = 0;
    CHECK(!route_violations && !guard_locked && route_is("own") && marker_is(1));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    /* The marker, the route key now there: the same host refuses. */
    view_keep();
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_GUARD && view_kept());
    restart();
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    /* Without the marker: refused, nothing written. */
    x86_reset();
    guard_host = OWN_HOST_RUNNING;
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_GUARD);
    CHECK(x86_nothing_written(kit) && own_key_absent(OWN_CONTROL) && !guard_locked);
    /* The marker with the route key present (a selection made before):
     * refused, the selection as it was. */
    x86_reset();
    guard_host = OWN_HOST_RUNNING;
    put_text(OWN_HOST_MARKER, "State", OWN_HOST_UNCONFIGURED);
    put_text(OWN_CONTROL, "Route", "microsoft");
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_GUARD);
    CHECK(x86_nothing_written(kit) && route_is("microsoft"));
    /* Another State is no marker. */
    x86_reset();
    guard_host = OWN_HOST_RUNNING;
    put_text(OWN_HOST_MARKER, "State", "published");
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_GUARD && x86_nothing_written(kit));
    restart();

    /* The fresh install reads the route under the guard: a promotion tried
     * between its reads of Route and PendingRoute is held off, and the
     * pending change refuses the install with nothing written. */
    x86_reset();
    put_text(OWN_CONTROL, "PendingRoute", "microsoft");
    starts_refused = promotions = 0;
    own_route_reads = promote_if_unlocked;
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_ROUTE);
    own_route_reads = NULL;
    CHECK(!promotions && starts_refused == 1 && route_is(NULL) && value_is("PendingRoute", "microsoft"));
    CHECK(x86_nothing_written(kit));
    printf("wkclaim_win: NT 3.x guard bootstrap (marker, route key) and the fresh install's guarded route reads passed\n");
    return 1;
}

/* 8.3 names: the folder, made at its own name, and the staged files. */
static const char *names_kit;
static unsigned names_seen, names_bad;

static void names_step(unsigned long step)
{
    char path[WKCLAIM_PATH];

    if (step == STEP_DIR_MADE && !names_seen) {
        /* The first folder made, KMDF. */
        if (!WkwdfxPath(path, names_kit, "KMDF") || own_file_absent(path))
            ++names_bad;
        if (!WkwdfxPath(path, names_kit, "KMDF.WKNEW") || !own_file_absent(path))
            ++names_bad;
        ++names_seen;
    } else if (step == STEP_CLAIMED && names_seen == 1) {
        /* The first image, WDFLDR.SYS, filled at WDFLDR.KNW. */
        if (!WkwdfxPath(path, names_kit, "KMDF\\x86-1\\WDFLDR.KNW") || own_file_absent(path))
            ++names_bad;
        if (!WkwdfxPath(path, names_kit, "KMDF\\x86-1\\WDFLDR.SYS.KMDFNEW") || !own_file_absent(path))
            ++names_bad;
        ++names_seen;
    }
}

static int x86_names(const char *source, const char *kit)
{
    char path[WKCLAIM_PATH];
    HKEY key;
    unsigned char data[WKCLAIM_SIZE];
    DWORD type, size = sizeof(data);
    WkclaimRecord claim;

    x86_reset();
    names_kit = kit;
    names_seen = names_bad = 0;
    CHECK(WkclaimWinInstallOwn(source, kit, names_step) == WKWDFX_OK);
    CHECK(names_seen == 2 && !names_bad);
    /* The claims record the 8.3 staged names. */
    CHECK(own_journal(0, 1, 0, &key) == WKWDFX_OK && key);
    CHECK(RegQueryValueExA(key, "WDF01000.SYS", NULL, &type, data, &size) == ERROR_SUCCESS &&
          WkclaimDecode(&claim, data, size));
    CHECK(ends_with(claim.staged, "\\KMDF\\x86-1\\WDF01000.KNW"));
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    /* A file an earlier release left at its long staged name, unclaimed, is
     * never taken over by a publication. */
    x86_reset();
    CHECK(WkwdfxPath(path, kit, "KMDF-NOTICE.TXT.KMDFNEW") && write_fixture(path, "x", 1));
    CHECK(WkwdfxPath(path, source, "OWN.MET"));
    {
        char target[WKCLAIM_PATH], earlier[WKCLAIM_PATH];

        CHECK(WkwdfxPath(target, kit, "KMDF-NOTICE.TXT") && WkwdfxPath(earlier, kit, "KMDF-NOTICE.TXT.KMDFNEW"));
        CHECK(WkclaimWinPlace("KMDF-NOTICE.TXT", path, target, kit, NULL) == WKWDFX_WRITE);
        CHECK(own_file_absent(target) && kit_file(kit, "KMDF-NOTICE.KNW", 0));
        CHECK(own_key_absent(claim_path) && DeleteFileA(earlier));
    }
    printf("wkclaim_win: NT 3.x 8.3 staged names written and recorded, an earlier long one never taken over\n");
    return 1;
}

/* "Records, upgrade and recovery": the route yielded to the user's
 * PendingRoute, with the route decision journalled or still unset; a
 * malformed PendingRoute there is its own status, and nothing is written. */
static int x86_yielded(const char *source, const char *kit)
{
    static const char *const malformed[] = { "bogus", "microsoftx", "off", "" };
    unsigned decided, i;

    for (decided = 0; decided < 2; ++decided) {
        /* Valid: installed, with the user's pending route. */
        x86_reset();
        CHECK(install_reset(source, kit, decided ? STEP_MARKER : STEP_ACTIVE));
        if (decided)
            drop_value(OWN_CONTROL, OWN_ROUTE_SET_BY); /* the retry gave way, its marker deleted */
        put_text(OWN_CONTROL, "PendingRoute", "microsoft");
        CHECK(phase_is(kit, OWN_PHASE_YIELDED) && WkclaimWinStatusOwn(kit) == WKWDFX_OK);
        route_watch = 1;
        route_violations = 0;
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        route_watch = 0;
        CHECK(!route_violations && route_is(NULL) && marker_is(0) && value_is("PendingRoute", "microsoft"));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
        CHECK(value_is("PendingRoute", "microsoft"));
        /* Malformed: its own status; install, maintain and remove write
         * nothing; HOSTCTL's repair makes it installed. */
        for (i = 0; i < sizeof(malformed) / sizeof(malformed[0]) + 1; ++i) {
            x86_reset();
            CHECK(install_reset(source, kit, decided ? STEP_MARKER : STEP_ACTIVE));
            if (decided)
                drop_value(OWN_CONTROL, OWN_ROUTE_SET_BY);
            if (i < sizeof(malformed) / sizeof(malformed[0])) {
                put_text(OWN_CONTROL, "PendingRoute", malformed[i]);
            } else {
                DWORD number = 1;
                test_set((HKEY)find_key(OWN_CONTROL, 0), "PendingRoute", REG_DWORD,
                         (const BYTE *)&number, sizeof(number));
            }
            CHECK(phase_is(kit, OWN_PHASE_MALFORMED));
            CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_ROUTE_MALFORMED);
            view_keep();
            CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_STATUS_ROUTE_MALFORMED && view_kept());
            CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_STATUS_ROUTE_MALFORMED && view_kept());
            CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_STATUS_ROUTE_MALFORMED && view_kept());
            put_text(OWN_CONTROL, "PendingRoute", "own");
            CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
            CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
        }
    }
    /* A malformed PendingRoute anywhere else is damage, as before. */
    x86_reset();
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    put_text(OWN_CONTROL, "PendingRoute", "bogus");
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_DAMAGED);
    drop_value(OWN_CONTROL, "PendingRoute");
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    /* The marker written, its Route not, and then a malformed one: the same
     * status, nothing written; repaired, the install gives way to it. */
    x86_reset();
    CHECK(install_reset(source, kit, STEP_MARKER) && marker_is(OWN_ROUTE_SET_OWN));
    put_text(OWN_CONTROL, "PendingRoute", "microsoftx");
    CHECK(phase_is(kit, OWN_PHASE_MALFORMED) && WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_ROUTE_MALFORMED);
    view_keep();
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_STATUS_ROUTE_MALFORMED && view_kept());
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_STATUS_ROUTE_MALFORMED && view_kept());
    put_text(OWN_CONTROL, "PendingRoute", "microsoft");
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && marker_is(0) && route_is(NULL));
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    printf("wkclaim_win: NT 3.x route yielded, valid and malformed, the decision set and unset passed\n");
    return 1;
}

static int maintain_reset(const char *kit, unsigned long step)
{
    reset_at = step;
    if (!setjmp(reset_jump))
        CHECK(WkclaimWinMaintainOwn(kit, reset_step) < 0); /* never: the step resets */
    reset_at = 0;
    own_guard_owner = own_guard_depth = 0;
    own_guard_quiet = guard_locked = 0;
    power_loss();
    graves_reset();
    return 1;
}

/* A removal cut at the nth retirement whose folder is deleted and whose
 * final volume flush has not run. */
static unsigned retire_at;

static void retire_step(unsigned long step)
{
    if (step == STEP_RETIRE_DELETED && !--retire_at)
        longjmp(reset_jump, 1);
}

static int remove_reset(const char *kit, unsigned at)
{
    retire_at = at;
    if (!setjmp(reset_jump))
        CHECK(WkclaimWinRemoveOwn(kit, retire_step) < 0); /* never: the step resets */
    own_guard_owner = own_guard_depth = 0;
    own_guard_quiet = guard_locked = 0;
    power_loss();
    graves_reset();
    return 1;
}

/* A route decision the retry itself recorded: none, the user's pending
 * route having come first. */
static int x86_yielded_retry(const char *source, const char *kit)
{
    HKEY key;
    OwnRecord r;

    x86_reset();
    CHECK(install_reset(source, kit, STEP_ACTIVE));
    put_text(OWN_CONTROL, "PendingRoute", "microsoft");
    CHECK(own_journal(0, 0, 0, &key) == WKWDFX_OK && key && own_record_get(key, &r) == ERROR_SUCCESS);
    r.new_keys |= OWN_DECIDED;
    r.set_route = 0;
    CHECK(own_record_put(key, &r));
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    CHECK(own_record_get(key, &r) == ERROR_SUCCESS && (r.new_keys & OWN_DECIDED) && !r.set_route);
    CHECK(phase_is(kit, OWN_PHASE_YIELDED) && WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    put_text(OWN_CONTROL, "PendingRoute", "microsoftx");
    CHECK(phase_is(kit, OWN_PHASE_MALFORMED));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_ROUTE_MALFORMED);
    /* Windows started with it: the publisher failed, no snapshot. The
     * repair is named, not a restart that would end the same way. */
    guard_host = OWN_HOST_RUNNING;
    view_keep();
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_STATUS_ROUTE_MALFORMED && view_kept());
    CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_STATUS_ROUTE_MALFORMED && view_kept());
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_STATUS_ROUTE_MALFORMED && view_kept());
    CHECK(!guard_locked);
    put_text(OWN_CONTROL, "PendingRoute", "microsoft");
    view_keep();
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_GUARD && view_kept());
    restart();
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    printf("wkclaim_win: NT 3.x route given way by a recorded decision, then malformed, and the running host's repair passed\n");
    return 1;
}

/* WDMHOST's published refusal of the processors: no install, a removal. */
static int x86_refused(const char *source, const char *kit)
{
    x86_reset();
    put_text(OWN_CONTROL "\\Host", "State", "refused processors");
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_PROCESSORS && x86_nothing_written(kit));
    CHECK(route_is(NULL) && !guard_locked);
    put_text(OWN_CONTROL "\\Host", "State", "own");
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    put_text(OWN_CONTROL "\\Host", "State", "refused processors");
    view_keep();
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_PROCESSORS && view_kept());
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    /* The removal's choice of the guard: a promotion tried between its
     * reads finds the pending route seen first, so the guard is taken and
     * holds the promotion off. */
    x86_reset();
    CHECK(install_reset(source, kit, 153));
    put_text(OWN_CONTROL, "PendingRoute", "microsoft");
    promotions = 0;
    guard_takes = 0;
    own_route_reads = promote_if_unlocked;
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK);
    own_route_reads = NULL;
    CHECK(!promotions && guard_takes == 1 && x86_nothing_written(kit));
    CHECK(route_is(NULL) && value_is("PendingRoute", "microsoft"));
    printf("wkclaim_win: NT 3.x published refusal of the processors and the removal's guarded choice passed\n");
    return 1;
}

/* NT 3.1's FAT: every operation, with each lookup of an earlier release's
 * long name refused as invalid; a volume that takes long names, or that
 * cannot be read, makes the same answer a failure. */
static DWORD short_limit;

static DWORD test_limit(const char *root)
{
    return root[0] && root[1] == ':' && !strcmp(root + 2, "\\") ? short_limit : 0;
}

static int x86_short_volume(const char *source, const char *kit)
{
    static const unsigned long steps[] = { 129, 130, 131, 148, STEP_ACTIVE };
    unsigned i;

    short_volume = 1;
    short_refused = 0;
    short_limit = 12;
    name_limit = test_limit;
    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        x86_reset();
        CHECK(install_reset(source, kit, steps[i]));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_INSTALL);
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && WkclaimWinStatusOwn(kit) == WKWDFX_OK);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
        x86_reset();
        CHECK(install_reset(source, kit, steps[i]));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    }
    x86_reset();
    CHECK(x86_source(source, 1) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    CHECK(x86_source(source, 2) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK && WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    CHECK(x86_source(source, 1) && short_refused);
    for (short_limit = 0; short_limit < 256; short_limit += 255) {
        x86_reset();
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) != WKWDFX_OK);
        CHECK(value_is("ActiveBuild", NULL));
        short_volume = 0;
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
        short_volume = 1;
    }
    /* An 8.3 name's error is never taken for its absence. */
    short_limit = 12;
    CHECK(!absent_at("C:\\WINWDM\\KMDF.KNW", ERROR_INVALID_NAME));
    CHECK(absent_at("C:\\WINWDM\\KMDF.WKNEW", ERROR_INVALID_NAME));
    CHECK(!absent_at("C:\\WINWDM\\KMDF.WKNEW", ERROR_ACCESS_DENIED));
    short_volume = 0;
    name_limit = volume_name_limit;
    printf("wkclaim_win: NT 3.1 volume of 8.3 names: install, resets, upgrade, retirement and removal passed\n");
    return 1;
}

/* A first build an earlier release retired: its record holds neither a
 * record of retirement nor the flag. Nothing left of it: installed, and a
 * guarded run records the flag. Its folder brought back by a reset:
 * retired again, under a boot that captured Microsoft's route too. */
static int x86_earlier_retired(const char *source, const char *kit)
{
    char folder[WKCLAIM_PATH];
    OwnRecord r;
    HKEY key;
    HANDLE handle;
    DWORD attrs;
    unsigned back;

    CHECK(WkwdfxPath(folder, kit, "KMDF\\x86-1"));
    for (back = 0; back < 2; ++back) {
        x86_reset();
        CHECK(x86_source(source, 1) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        CHECK(x86_source(source, 2) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK);
        CHECK(own_journal(0, 0, 0, &key) == WKWDFX_OK && key && own_record_get(key, &r) == ERROR_SUCCESS);
        CHECK(r.new_keys & OWN_RETIRED);
        r.new_keys &= ~OWN_RETIRED;
        earlier_journal();
        if (back) {
            /* The folder the record claims, there again. */
            CHECK(CreateDirectoryA(folder, NULL));
            handle = CreateFileA(folder, FILE_READ_ATTRIBUTES, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                                 FILE_FLAG_BACKUP_SEMANTICS, NULL);
            CHECK(handle != INVALID_HANDLE_VALUE);
            CHECK(examine_handle(handle, &r.build_id, &attrs) && CloseHandle(handle));
        }
        CHECK(own_record_put(key, &r));
        CHECK(WkclaimWinStatusOwn(kit) == (back ? WKWDFX_STATUS_PENDING_UPGRADE_AFTER : WKWDFX_OK));
        guard_host = OWN_HOST_RUNNING;
        snapshot_put("microsoft", NULL, 1);
        CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK && WkclaimWinStatusOwn(kit) == WKWDFX_OK);
        CHECK(kit_file(kit, "KMDF\\x86-1", 0));
        CHECK(own_record_get(key, &r) == ERROR_SUCCESS && (r.new_keys & OWN_RETIRED));
        restart();
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    }
    CHECK(x86_source(source, 1));
    printf("wkclaim_win: NT 3.x first build retired by an earlier release: recorded, or retired again passed\n");
    return 1;
}

/* "Records, upgrade and recovery": a retirement's record stands from
 * before its first deletion to after its final flushes, for the first
 * build (whose record stays) and for an upgrade's; status and maintain
 * follow it, never the registration key that goes first. */
static int x86_retirement(const char *source, const char *kit);

/* Resets at each folder and each image of a staging, on a volume whose file
 * indexes follow the names (FAT) and on one where they stay: the folder
 * about to be made, made without its identity recorded, and there when its
 * making is lost; the image renamed without its claim's last writing, the
 * rename kept or lost. */
static unsigned cut_at, cut_seen;
static unsigned long cut_step;

static void nth_step(unsigned long step)
{
    if (step == cut_step && ++cut_seen == cut_at) {
        close_held();
        longjmp(reset_jump, 1);
    }
}

static int nth_reset(const char *source, const char *kit, unsigned long step, unsigned at)
{
    cut_step = step;
    cut_at = at;
    cut_seen = 0;
    if (!setjmp(reset_jump))
        CHECK(WkclaimWinInstallOwn(source, kit, nth_step) < 0); /* never: the step resets */
    own_guard_owner = own_guard_depth = 0;
    own_guard_quiet = guard_locked = 0;
    power_loss();
    return 1;
}

static int finish_or_undo(const char *source, const char *kit, unsigned keep, unsigned upgrade)
{
    CHECK(WkclaimWinStatusOwn(kit) == (upgrade ? WKWDFX_STATUS_PENDING_UPGRADE : WKWDFX_STATUS_PENDING_INSTALL));
    if (keep) {
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK && WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    }
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    return 1;
}

static int x86_cuts(const char *source, const char *kit)
{
    static const char *const names[] = { "KMDF", "KMDF\\x86-1", "KMDF\\x86-2" };
    char path[WKCLAIM_PATH], staged[WKCLAIM_PATH];
    unsigned folder, lost, keep, image, upgrade;

    for (folder = 0; folder < 3; ++folder)
        for (lost = 0; lost < 3; ++lost)
            for (keep = 0; keep < 2; ++keep) {
                upgrade = folder == 2;
                x86_reset();
                CHECK(x86_source(source, 1));
                if (upgrade)
                    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && x86_source(source, 2));
                CHECK(nth_reset(source, kit, lost == 2 ? STEP_DIR_INTENT : STEP_DIR_MADE, folder == 1 ? 2 : 1));
                CHECK(WkwdfxPath(path, kit, names[folder]) && kit_file(kit, names[folder], lost != 2));
                if (lost == 1)
                    CHECK(RemoveDirectoryA(path));
                CHECK(finish_or_undo(source, kit, keep, upgrade));
            }
    for (upgrade = 0; upgrade < 2; ++upgrade)
        for (image = 1; image <= WKWDFX_FILE_COUNT; ++image)
            for (lost = 0; lost < 2; ++lost)
                for (keep = 0; keep < 2; ++keep) {
                    WIN32_FIND_DATAA found;
                    HANDLE find;
                    unsigned seen = 0;

                    x86_reset();
                    CHECK(x86_source(source, 1));
                    if (upgrade)
                        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && x86_source(source, 2));
                    CHECK(nth_reset(source, kit, STEP_MOVED, image));
                    /* The build folder holds the images renamed so far. */
                    CHECK(WkwdfxPath(path, kit, upgrade ? "KMDF\\x86-2\\*.*" : "KMDF\\x86-1\\*.*"));
                    find = FindFirstFileA(path, &found);
                    CHECK(find != INVALID_HANDLE_VALUE);
                    do
                        seen += !(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
                    while (FindNextFileA(find, &found));
                    CHECK(FindClose(find) && seen && seen <= image);
                    if (lost && WkwdfxPath(path, kit, upgrade ? "KMDF\\x86-2\\WDFLDR.SYS" :
                                                               "KMDF\\x86-1\\WDFLDR.SYS"))
                        CHECK(WkclaimStagedPath(staged, path, WKCLAIM_STAGED_FILE) && MoveFileA(path, staged));
                    CHECK(finish_or_undo(source, kit, keep, upgrade));
                }
    CHECK(x86_source(source, 1));
    return 1;
}

static int index_unknown;

static int test_index_moves(const char *path)
{
    (void)path;
    return index_unknown ? -1 : fat_volume;
}

/* Another's file at an image's final name, made while the image was still
 * at its staged one: with other bytes (0), a copy of the image (1) or a hard
 * link to it (2). The undo deletes the image and leaves the other file, also
 * when it is cut after its claims went (cut 1), while the other file is held
 * open (2), when it is cut after the image's deletion and before its claim's
 * (3), and once the image itself was held open, readable (4) or not (5). earlier: the journal of
 * an earlier release. */
static int x86_collision_with(const char *source, const char *kit, int same, int cut, int earlier)
{
    typedef BOOL (WINAPI *LinkFn)(LPCSTR, LPCSTR, LPSECURITY_ATTRIBUTES);
    LinkFn link = (LinkFn)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "CreateHardLinkA");
    char path[WKCLAIM_PATH], staged[WKCLAIM_PATH], folder[WKCLAIM_PATH];
    HANDLE user = INVALID_HANDLE_VALUE;

    x86_reset();
    CHECK(x86_source(source, 1) && nth_reset(source, kit, STEP_CLAIMED, 1));
    CHECK(WkwdfxPath(folder, kit, "KMDF\\x86-1") && WkwdfxPath(path, folder, "WDFLDR.SYS"));
    CHECK(earlier ? earlier_staged(0, path, staged) : WkclaimStagedPath(staged, path, WKCLAIM_STAGED_FILE));
    CHECK(!own_file_absent(staged));
    CHECK(same == 2 ? link && link(path, staged, NULL) : same ? CopyFileA(staged, path, TRUE) :
          write_fixture(path, "other", 5));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_INSTALL);
    if (cut == 2 || cut >= 4) {
        user = CreateFileA(cut == 2 ? path : staged, GENERIC_READ, cut == 5 ? 0 : FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        CHECK(user != INVALID_HANDLE_VALUE);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == (cut == 2 ? WKWDFX_OK : WKWDFX_WRITE));
        CHECK(!own_file_absent(path) && CloseHandle(user));
    } else if (cut == 3) {
        volume_skip = 1; /* the sweep's */
        fail_volume = 1;
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE);
        fail_volume = volume_skip = 0;
        CHECK(claim_kept("WDFLDR.SYS") && own_file_absent(staged) && !own_file_absent(path));
        power_loss();
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
    } else if (cut) {
        CHECK(remove_reset(kit, 1) && own_file_absent(staged) && !own_file_absent(path));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
    }
    CHECK(cut == 2 || WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK);
    CHECK(own_key_absent(own_journal_root()));
    CHECK(own_file_absent(staged) && !own_file_absent(path) && DeleteFileA(path));
    CHECK(RemoveDirectoryA(folder) && WkwdfxPath(folder, kit, "KMDF") && RemoveDirectoryA(folder));
    return 1;
}

static int x86_collision(const char *source, const char *kit)
{
    int same, cut, earlier;

    /* A hard link held open keeps the staged name's deletion off too, and
     * FAT has none. */
    for (earlier = 0; earlier < 2; ++earlier)
        for (same = 0; same < (fat_volume ? 2 : 3); ++same)
            for (cut = 0; cut < 6; ++cut)
                CHECK((same == 2 && cut == 2) || x86_collision_with(source, kit, same, cut, earlier));
    return 1;
}

/* The same undo with each of its registry flushes failing, alone and with
 * the next one, then a retry cut before its final flushes, then a last one:
 * never damage, the other file never touched. */
static int x86_collision_flushes(const char *source, const char *kit, int same, int upgrade, int earlier, int more)
{
    typedef BOOL (WINAPI *LinkFn)(LPCSTR, LPCSTR, LPSECURITY_ATTRIBUTES);
    LinkFn link = (LinkFn)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "CreateHardLinkA");
    char path[WKCLAIM_PATH], staged[WKCLAIM_PATH], folder[WKCLAIM_PATH];
    unsigned at, reached = 1;
    int rc;

    for (at = 1; reached; ++at) {
        x86_reset();
        CHECK(x86_source(source, 1));
        if (upgrade)
            CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && x86_source(source, 2));
        CHECK(nth_reset(source, kit, STEP_CLAIMED, 1));
        CHECK(WkwdfxPath(folder, kit, upgrade ? "KMDF\\x86-2" : "KMDF\\x86-1"));
        CHECK(WkwdfxPath(path, folder, "WDFLDR.SYS"));
        CHECK(earlier ? earlier_staged(upgrade, path, staged) :
              WkclaimStagedPath(staged, path, WKCLAIM_STAGED_FILE));
        CHECK(same == 2 ? link && link(path, staged, NULL) : same ? CopyFileA(staged, path, TRUE) :
              write_fixture(path, "other", 5));
        flush_count = 0;
        fail_flush_at = at;
        fail_flush_more = more;
        rc = WkclaimWinRemoveOwn(kit, NULL);
        reached = flush_count >= at;
        fail_flush_at = fail_flush_more = 0;
        CHECK(reached || rc == WKWDFX_OK);
        retire_at = 1;
        if (!setjmp(reset_jump))
            (void)WkclaimWinRemoveOwn(kit, retire_step);
        retire_at = 0;
        own_guard_owner = own_guard_depth = 0;
        own_guard_quiet = guard_locked = 0;
        power_loss();
        rc = WkclaimWinStatusOwn(kit);
        CHECK(rc != WKWDFX_STATUS_DAMAGED && rc != WKWDFX_OWNERSHIP);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && own_key_absent(own_journal_root()));
        CHECK(own_file_absent(staged) && !own_file_absent(path) && DeleteFileA(path));
        CHECK(RemoveDirectoryA(folder) && WkwdfxPath(folder, kit, "KMDF") && RemoveDirectoryA(folder));
    }
    CHECK(at > 6 && x86_source(source, 1));
    return 1;
}

static int remove_cut(const char *kit, unsigned long step)
{
    reset_at = step;
    if (!setjmp(reset_jump))
        CHECK(WkclaimWinRemoveOwn(kit, reset_step) < 0); /* never: the step resets */
    reset_at = 0;
    own_guard_owner = own_guard_depth = 0;
    own_guard_quiet = guard_locked = 0;
    power_loss();
    return 1;
}

/* The end of a removal that left another's things below the build folder. */
static int others_left(const char *kit, const char *one, int folders, const char *two)
{
    char path[WKCLAIM_PATH];

    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && own_key_absent(own_journal_root()));
    CHECK(folders ? RemoveDirectoryA(one) : DeleteFileA(one));
    CHECK(!two || own_file_absent(two));
    CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1") && RemoveDirectoryA(path));
    CHECK(WkwdfxPath(path, kit, "KMDF") && RemoveDirectoryA(path));
    return 1;
}

/* A completed build: a link made later at a staged name is not removed
 * with the image; a file put at an image's name while its removal waits
 * for the volume's flush is no damage. */
static int x86_occupants(const char *source, const char *kit, int earlier)
{
    typedef BOOL (WINAPI *LinkFn)(LPCSTR, LPCSTR, LPSECURITY_ATTRIBUTES);
    LinkFn link = (LinkFn)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "CreateHardLinkA");
    char path[WKCLAIM_PATH], staged[WKCLAIM_PATH], folder[WKCLAIM_PATH];
    unsigned char other[0x500];
    HANDLE user;
    unsigned i;

    memset(other, 0x5a, sizeof(other));
    x86_reset();
    CHECK(x86_source(source, 1) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    CHECK(WkwdfxPath(folder, kit, "KMDF\\x86-1") && WkwdfxPath(path, folder, "WDFLDR.SYS"));
    if (earlier)
        earlier_journal();
    CHECK(!earlier || earlier_claim("WDFLDR.SYS", path));
    CHECK(WkclaimStagedPath(staged, path, earlier ? WKCLAIM_EARLIER_FILE : WKCLAIM_STAGED_FILE));
    CHECK(link && link(staged, path, NULL));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    volume_skip = earlier;
    fail_volume = 1;
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE);
    fail_volume = volume_skip = 0;
    CHECK(own_file_absent(path) && !own_file_absent(staged) && write_fixture(path, "other", 5));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && own_key_absent(own_journal_root()));
    CHECK(DeleteFileA(path) && DeleteFileA(staged) && RemoveDirectoryA(folder));
    CHECK(WkwdfxPath(folder, kit, "KMDF") && RemoveDirectoryA(folder));
    /* At a staged name an undo emptied: a shorter file, or a folder. */
    for (i = 0; i < 2; ++i) {
        x86_reset();
        CHECK(nth_reset(source, kit, STEP_CLAIMED, 1));
        CHECK(WkwdfxPath(folder, kit, "KMDF\\x86-1") && WkwdfxPath(path, folder, "WDFLDR.SYS"));
        CHECK(earlier ? earlier_staged(0, path, staged) : WkclaimStagedPath(staged, path, WKCLAIM_STAGED_FILE));
        volume_skip = 1;
        fail_volume = 1;
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE && own_file_absent(staged));
        fail_volume = volume_skip = 0;
        CHECK(i ? CreateDirectoryA(staged, NULL) : write_fixture(staged, "MZ", 2));
        CHECK(remove_reset(kit, 1));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && own_key_absent(own_journal_root()));
        CHECK((i ? RemoveDirectoryA(staged) : DeleteFileA(staged)) && RemoveDirectoryA(folder));
        CHECK(WkwdfxPath(folder, kit, "KMDF") && RemoveDirectoryA(folder));
    }
    /* Another's folder at an earlier release's staged name of the build's. */
    if (!fat_volume) {
        x86_reset();
        CHECK(install_reset(source, kit, 131));
        earlier_journal();
        CHECK(remove_cut(kit, STEP_RETIRE_RECORDED));
        CHECK(WkwdfxPath(folder, kit, "KMDF\\x86-1.WKNEW") && CreateDirectoryA(folder, NULL));
        CHECK(WkwdfxPath(path, folder, "WDF01000.SYS") && write_fixture(path, other, sizeof(other)));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && own_key_absent(own_journal_root()));
        CHECK(DeleteFileA(path) && RemoveDirectoryA(folder) && kit_file(kit, "KMDF\\x86-1", 0));
        CHECK(WkwdfxPath(folder, kit, "KMDF") && RemoveDirectoryA(folder));
    }
    /* The same once a retirement is recorded and nothing swept yet: a
     * folder in the staged image's place; a link at a staged name of a
     * completed build whose image was unlinked. */
    for (i = 0; i < 2; ++i) {
        x86_reset();
        if (i) {
            CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
            if (earlier)
                earlier_journal();
        } else {
            CHECK(nth_reset(source, kit, STEP_CLAIMED, 1));
        }
        CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1\\WDFLDR.SYS"));
        CHECK(earlier && !i ? earlier_staged(0, path, staged) :
              WkclaimStagedPath(staged, path, earlier ? WKCLAIM_EARLIER_FILE : WKCLAIM_STAGED_FILE));
        CHECK(!earlier || !i || earlier_claim("WDFLDR.SYS", path));
        CHECK(remove_cut(kit, STEP_RETIRE_RECORDED));
        CHECK(i ? link(staged, path, NULL) && DeleteFileA(path) : DeleteFileA(staged) && CreateDirectoryA(staged, NULL));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
        CHECK(others_left(kit, staged, !i, i ? path : NULL));
    }
    /* A published image back at its staged name, its rename lost, and
     * another's file at its final one. */
    for (i = 0; i < 2; ++i) {
        x86_reset();
        CHECK(install_reset(source, kit, 131));
        CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1\\WDFLDR.SYS"));
        CHECK(WkclaimStagedPath(staged, path, WKCLAIM_STAGED_FILE) && MoveFileA(path, staged));
        CHECK(!i || remove_cut(kit, STEP_RETIRE_RECORDED));
        CHECK(write_fixture(path, "other", 5));
        CHECK(WkclaimWinStatusOwn(kit) == (i ? WKWDFX_STATUS_PENDING_REMOVAL : WKWDFX_STATUS_PENDING_INSTALL));
        CHECK(others_left(kit, path, 0, staged));
    }
    /* An earlier release's image back at the staged name its claim has, and a
     * copy of it at this release's. */
    x86_reset();
    CHECK(install_reset(source, kit, 131));
    earlier_journal();
    CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1\\WDFLDR.SYS") && earlier_claim("WDFLDR.SYS", path));
    CHECK(WkclaimStagedPath(staged, path, WKCLAIM_STAGED_FILE) && CopyFileA(path, staged, TRUE));
    CHECK(WkclaimStagedPath(folder, path, WKCLAIM_EARLIER_FILE) && MoveFileA(path, folder));
    CHECK(others_left(kit, staged, 0, folder));
    /* And another's file at its final name. */
    x86_reset();
    CHECK(install_reset(source, kit, 131));
    earlier_journal();
    CHECK(earlier_claim("WDFLDR.SYS", path) && MoveFileA(path, folder) && write_fixture(path, "other", 5));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_INSTALL);
    CHECK(others_left(kit, path, 0, folder));
    /* The same with a removal cut after its detach, no retirement recorded:
     * another folder in the build folder's place, a file of it held. */
    if (!fat_volume) {
        x86_reset();
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        if (earlier)
            earlier_journal();
        CHECK(remove_cut(kit, STEP_DETACHED) && WkwdfxPath(folder, kit, "KMDF\\x86-1"));
        CHECK(WkwdfxPath(staged, kit, "aside") && MoveFileA(folder, staged) && CreateDirectoryA(folder, NULL));
        CHECK(WkwdfxPath(path, folder, "WDFLDR.SYS") && write_fixture(path, "other", 5));
        user = CreateFileA(path, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        CHECK(user != INVALID_HANDLE_VALUE && WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && CloseHandle(user));
        CHECK(own_key_absent(own_journal_root()) && DeleteFileA(path) && RemoveDirectoryA(folder));
        CHECK(WkwdfxPath(folder, kit, "KMDF") && RemoveDirectoryA(folder));
        CHECK(WkwdfxPath(path, staged, "WDFLDR.SYS") && DeleteFileA(path));
        CHECK(WkwdfxPath(path, staged, "WDF01000.SYS") && DeleteFileA(path) && RemoveDirectoryA(staged));
        CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1\\WDFLDR.SYS"));
        CHECK(WkclaimStagedPath(staged, path, WKCLAIM_STAGED_FILE));
    }
    /* A copy of a published image at its staged name: never taken for it
     * while the image cannot be read, off FAT nor while the volume cannot. */
    x86_reset();
    CHECK(install_reset(source, kit, 131));
    CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1\\WDFLDR.SYS") && WkclaimStagedPath(staged, path, WKCLAIM_STAGED_FILE));
    CHECK(remove_cut(kit, STEP_RETIRE_RECORDED) && CopyFileA(path, staged, TRUE));
    user = CreateFileA(path, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(user != INVALID_HANDLE_VALUE && WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE);
    CHECK(CloseHandle(user) && !own_file_absent(staged));
    CHECK(others_left(kit, staged, 0, path));
    if (!fat_volume)
        for (i = 0; i < 2; ++i) {
            x86_reset();
            CHECK(install_reset(source, kit, 131) && remove_cut(kit, STEP_RETIRE_RECORDED));
            CHECK(CopyFileA(path, staged, TRUE) && DeleteFileA(path));
            index_unknown = i;
            CHECK(!i || (WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE && !own_file_absent(staged)));
            index_unknown = 0;
            CHECK(others_left(kit, staged, 0, path));
        }
    /* Another's folder in the build folder's place, a file in it shorter
     * than an image, or longer. */
    for (i = 0; i < 2 && !fat_volume; ++i) {
        HKEY key;

        x86_reset();
        CHECK(nth_reset(source, kit, STEP_CLAIMED, 1)); /* and as before its claim */
        CHECK(own_journal(0, 1, 0, &key) == WKWDFX_OK && key);
        CHECK(test_delete_value(key, "WDFLDR.SYS") == ERROR_SUCCESS && test_flush(key) == ERROR_SUCCESS);
        CHECK(WkwdfxPath(staged, kit, "KMDF\\x86-1\\WDFLDR.KNW") && DeleteFileA(staged));
        CHECK(remove_cut(kit, STEP_RETIRE_RECORDED));
        CHECK(WkwdfxPath(folder, kit, "KMDF\\x86-1") && WkwdfxPath(path, kit, "aside") && MoveFileA(folder, path));
        CHECK(CreateDirectoryA(folder, NULL) && WkwdfxPath(staged, folder, "WDFLDR.KNW") &&
              write_fixture(staged, other, i ? sizeof(other) : 2));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && own_key_absent(own_journal_root()));
        CHECK(DeleteFileA(staged) && RemoveDirectoryA(folder) && RemoveDirectoryA(path));
        CHECK(WkwdfxPath(folder, kit, "KMDF") && RemoveDirectoryA(folder));
    }
    /* The same with the images claimed, one of the other folder's held open:
     * nothing in it is opened. */
    if (!fat_volume) {
        char aside[WKCLAIM_PATH];

        x86_reset();
        CHECK(install_reset(source, kit, 131));
        if (earlier)
            earlier_journal();
        CHECK(remove_cut(kit, STEP_RETIRE_RECORDED));
        CHECK(WkwdfxPath(folder, kit, "KMDF\\x86-1") && WkwdfxPath(aside, kit, "aside"));
        CHECK(MoveFileA(folder, aside) && CreateDirectoryA(folder, NULL));
        CHECK(WkwdfxPath(path, folder, "WDFLDR.SYS") && write_fixture(path, "other", 5));
        user = CreateFileA(path, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        CHECK(user != INVALID_HANDLE_VALUE && WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK);
        CHECK(CloseHandle(user) && own_key_absent(own_journal_root()) && DeleteFileA(path));
        CHECK(RemoveDirectoryA(folder) && WkwdfxPath(folder, kit, "KMDF") && RemoveDirectoryA(folder));
        CHECK(WkwdfxPath(path, aside, "WDFLDR.SYS") && DeleteFileA(path));
        CHECK(WkwdfxPath(path, aside, "WDF01000.SYS") && DeleteFileA(path) && RemoveDirectoryA(aside));
    }
    /* An earlier release's build folder on FAT, its rename made and its new
     * index not recorded: named, and the journal kept until it is gone. */
    if (fat_volume && earlier) {
        OwnRecord r;
        HKEY key;

        x86_reset();
        CHECK(install_reset(source, kit, 131));
        earlier_journal();
        CHECK(own_journal(0, 0, 0, &key) == WKWDFX_OK && key && own_record_get(key, &r) == ERROR_SUCCESS);
        ++r.build_id.index_low;
        CHECK(own_record_put(key, &r) && WkclaimWinRemoveOwn(kit, NULL) != WKWDFX_OK);
        CHECK(!own_key_absent(own_journal_root()) && kit_file(kit, "KMDF\\x86-1", 1));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) != WKWDFX_OK && WkwdfxPath(folder, kit, "KMDF\\x86-1"));
        CHECK(WkwdfxPath(path, folder, "WDFLDR.SYS") && (own_file_absent(path) || DeleteFileA(path)));
        CHECK(WkwdfxPath(path, folder, "WDF01000.SYS") && (own_file_absent(path) || DeleteFileA(path)));
        CHECK(RemoveDirectoryA(folder) && WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    }
    /* Another's folder at the build folder's name, once that is deleted. */
    x86_reset();
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    if (earlier)
        earlier_journal();
    CHECK(remove_reset(kit, 1) && WkwdfxPath(folder, kit, "KMDF\\x86-1") && own_file_absent(folder));
    CHECK(WkwdfxPath(path, kit, "spare") && CreateDirectoryA(path, NULL) && CreateDirectoryA(folder, NULL));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && own_key_absent(own_journal_root()));
    CHECK(RemoveDirectoryA(path));
    /* FAT cannot tell it from the deleted one: empty, it goes as that. */
    if (fat_volume)
        return x86_nothing_written(kit);
    CHECK(RemoveDirectoryA(folder));
    CHECK(WkwdfxPath(folder, kit, "KMDF") && RemoveDirectoryA(folder));
    return 1;
}

/* An upgrade cut before its ActiveBuild, then Setup from newer media, and
 * from media with another package of the same number: the unfinished one is
 * undone, the media's installed. */
static int x86_three_builds(const char *source, const char *kit)
{
    static const unsigned long steps[] = { STEP_CLAIMED, STEP_STAGED_VOLUME, STEP_UPGRADE_VOLUME };
    static const char *const active[] = { "x86-3", "x86-2", "x86-1" };
    unsigned i, media;

    /* media: build 3's, another build 2's, the active build's own. */
    for (media = 0; media < 3; ++media)
        for (i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
            x86_reset();
            CHECK(x86_source(source, 1) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
            CHECK(x86_source(source, 2) && nth_reset(source, kit, steps[i], 1));
            CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_UPGRADE);
            source_salt = media == 1 ? 0x40 : 0;
            CHECK(x86_source(source, 3 - media) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
            source_salt = 0;
            CHECK(value_is("ActiveBuild", active[media]) && kit_file(kit, "KMDF\\x86-2", media == 1));
            CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK && WkclaimWinStatusOwn(kit) == WKWDFX_OK);
            CHECK(kit_file(kit, "KMDF\\x86-1", media == 2));
            CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
        }
    /* The earlier build's image held open: its retirement fails and is still
     * what is pending. */
    {
        char path[WKCLAIM_PATH];
        HANDLE user;

        x86_reset();
        CHECK(x86_source(source, 1) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        CHECK(x86_source(source, 2) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1\\WDFLDR.SYS"));
        user = CreateFileA(path, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        CHECK(user != INVALID_HANDLE_VALUE && WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_UPGRADE_AFTER);
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_WRITE);
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_UPGRADE_AFTER && CloseHandle(user));
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK);
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK && kit_file(kit, "KMDF\\x86-1", 0));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    }
    /* The same image under a claim of other bytes: damage, held or not. */
    {
        char path[WKCLAIM_PATH];
        unsigned char data[WKCLAIM_SIZE];
        DWORD type, size = sizeof(data);
        WkclaimRecord claim;
        HANDLE user;
        HKEY key;

        x86_reset();
        CHECK(x86_source(source, 1) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        CHECK(x86_source(source, 2) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1\\WDFLDR.SYS") && own_journal(0, 1, 0, &key) == WKWDFX_OK && key);
        CHECK(RegQueryValueExA(key, "WDFLDR.SYS", NULL, &type, data, &size) == ERROR_SUCCESS &&
              WkclaimDecode(&claim, data, size));
        claim.digest[0] ^= 1;
        CHECK(put_claim(key, "WDFLDR.SYS", &claim));
        user = CreateFileA(path, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        CHECK(user != INVALID_HANDLE_VALUE && WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_DAMAGED && CloseHandle(user));
        claim.digest[0] ^= 1;
        CHECK(put_claim(key, "WDFLDR.SYS", &claim) && WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK);
        CHECK(x86_nothing_written(kit));
    }
    /* A completed upgrade's retirement, each of its registry flushes failing
     * in turn, and another's folder and file at its names once they are gone. */
    {
        char folder[WKCLAIM_PATH], path[WKCLAIM_PATH];
        unsigned at, reached = 1, placed = 0;

        CHECK(WkwdfxPath(folder, kit, "KMDF\\x86-2") && WkwdfxPath(path, folder, "WDFLDR.SYS"));
        for (at = 1; reached; ++at) {
            int other;

            x86_reset();
            CHECK(x86_source(source, 1) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
            CHECK(x86_source(source, 2) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
            CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK);
            CHECK(x86_source(source, 3) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
            flush_count = 0;
            fail_flush_at = at;
            (void)WkclaimWinMaintainOwn(kit, NULL);
            reached = flush_count >= at;
            fail_flush_at = 0;
            own_guard_owner = own_guard_depth = 0;
            own_guard_quiet = guard_locked = 0;
            power_loss();
            other = own_file_absent(folder);
            if (other)
                CHECK(CreateDirectoryA(folder, NULL) && write_fixture(path, "other", 5) && ++placed);
            CHECK(WkclaimWinStatusOwn(kit) != WKWDFX_STATUS_DAMAGED);
            CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK && WkclaimWinStatusOwn(kit) == WKWDFX_OK);
            CHECK(!other || (DeleteFileA(path) && RemoveDirectoryA(folder)));
            CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
        }
        CHECK(placed > 1);
    }
    /* The undo of a whole unselected build begun by the active build's media
     * and cut, then that build's media: retired, then installed anew. */
    x86_reset();
    CHECK(x86_source(source, 1) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    CHECK(x86_source(source, 2) && nth_reset(source, kit, STEP_UPGRADE_VOLUME, 1));
    CHECK(x86_source(source, 1) && nth_reset(source, kit, STEP_RETIRE_RECORDED, 1));
    CHECK(x86_source(source, 2) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    CHECK(value_is("ActiveBuild", "x86-2"));
    {
        OwnState s;

        CHECK(own_read_state(kit, &s, 1) == WKWDFX_OK && !s.retiring && !s.retired);
    }
    CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK);
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK && kit_file(kit, "KMDF\\x86-1", 0));
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    CHECK(x86_source(source, 1));
    return 1;
}

static int x86_fat(const char *source, const char *kit)
{
    int same, upgrade, earlier, more;

    index_moves = test_index_moves;
    CHECK(x86_collision(source, kit) && x86_occupants(source, kit, 0) && x86_occupants(source, kit, 1));
    CHECK(x86_three_builds(source, kit));
    for (same = 0; same < 3; ++same)
        for (upgrade = 0; upgrade < 2; ++upgrade)
            for (earlier = 0; earlier < 2; ++earlier)
                for (more = 0; more < 2; ++more)
                    CHECK(x86_collision_flushes(source, kit, same, upgrade, earlier, more));
    CHECK(x86_cuts(source, kit));
    fat_volume = 1;
    CHECK(x86_cuts(source, kit) && x86_collision(source, kit));
    CHECK(x86_occupants(source, kit, 0) && x86_occupants(source, kit, 1));
    /* The other rows with FAT's indexes. */
    CHECK(x86_staging(source, kit) && x86_moves(source, kit) && x86_retirement(source, kit));
    fat_volume = 0;
    index_moves = volume_is_fat;
    printf("wkclaim_win: NT 3.x resets at each folder and image of a staging, with FAT's file indexes and without, passed\n");
    return 1;
}

/* Things of others at the names a staging uses. A folder made at the
 * reserved name while the journal said this install was about to make it:
 * with something in it, it stays and is in no undo's way. A file at a
 * staged name beside a completed build, and a folder at an earlier
 * release's long name, are never this install's. */
static int no_streams_answer(HANDLE file, const char *path, int is_file)
{
    (void)file;
    (void)path;
    (void)is_file;
    return -1;
}

static int x86_foreign_names(const char *source, const char *kit)
{
    static const char *const names[] = { "KMDF", "KMDF\\x86-1", "KMDF\\x86-2" };
    char path[WKCLAIM_PATH], file[WKCLAIM_PATH], kmdf[WKCLAIM_PATH];
    unsigned char other[0x500]; /* longer than an image: no part of one */
    unsigned i;

    memset(other, 0x5a, sizeof(other));
    CHECK(WkwdfxPath(kmdf, kit, "KMDF"));
    for (i = 0; i < 3; ++i) {
        x86_reset();
        CHECK(x86_source(source, 1));
        if (i == 2)
            CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && x86_source(source, 2));
        CHECK(nth_reset(source, kit, STEP_DIR_INTENT, i == 1 ? 2 : 1));
        CHECK(WkwdfxPath(path, kit, names[i]) && CreateDirectoryA(path, NULL));
        /* A staged name of the build's own images is no less another's there. */
        CHECK(WkwdfxPath(file, path, i == 1 ? "WDFLDR.KNW" : "other.txt") && write_fixture(file, other, sizeof(other)));
        CHECK(WkclaimWinStatusOwn(kit) == (i == 2 ? WKWDFX_STATUS_PENDING_UPGRADE :
                                           WKWDFX_STATUS_PENDING_INSTALL));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && own_key_absent(own_journal_root()));
        CHECK(!own_file_absent(file) && DeleteFileA(file) && RemoveDirectoryA(path));
        if (i)
            CHECK(RemoveDirectoryA(kmdf));
        CHECK(x86_nothing_written(kit));
    }
    /* An empty folder there with a named stream, or on a volume that does
     * not say: left, and in the second case waited for. */
    for (i = 0; i < 2; ++i) {
        HANDLE stream;

        x86_reset();
        CHECK(x86_source(source, 1) && nth_reset(source, kit, STEP_DIR_INTENT, 2));
        CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1") && CreateDirectoryA(path, NULL));
        CHECK(strlen(path) + sizeof(":other") <= sizeof(file));
        sprintf(file, "%s:other", path);
        stream = CreateFileA(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        CHECK(stream != INVALID_HANDLE_VALUE && CloseHandle(stream));
        if (i) {
            own_streams = no_streams_answer;
            CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE && !own_key_absent(own_journal_root()));
            own_streams = named_streams;
        }
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && own_key_absent(own_journal_root()));
        CHECK(RemoveDirectoryA(path) && RemoveDirectoryA(kmdf) && x86_nothing_written(kit));
    }
    /* A named stream on the installed build's folder, and on a copy of an
     * image at its staged name before its claim: both kept. */
    {
        HANDLE stream;
        HKEY key;

        x86_reset();
        CHECK(x86_source(source, 1) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1") && sprintf(file, "%s:other", path) > 0);
        stream = CreateFileA(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        CHECK(stream != INVALID_HANDLE_VALUE && CloseHandle(stream));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && own_key_absent(own_journal_root()));
        CHECK(RemoveDirectoryA(path) && RemoveDirectoryA(kmdf) && x86_nothing_written(kit));
        for (i = 0; i < 2; ++i) {
            char image[WKCLAIM_PATH];

            x86_reset();
            CHECK(nth_reset(source, kit, STEP_CLAIMED, 1) && own_journal(0, 1, 0, &key) == WKWDFX_OK && key);
            CHECK(test_delete_value(key, "WDFLDR.SYS") == ERROR_SUCCESS && test_flush(key) == ERROR_SUCCESS);
            CHECK(WkwdfxPath(image, path, "WDFLDR.KNW") && sprintf(file, "%s:other", image) > 0);
            if (i) {
                stream = CreateFileA(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
                CHECK(stream != INVALID_HANDLE_VALUE && CloseHandle(stream));
            }
            CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && own_key_absent(own_journal_root()));
            CHECK(i ? DeleteFileA(image) && RemoveDirectoryA(path) && RemoveDirectoryA(kmdf) : own_file_absent(image));
            CHECK(x86_nothing_written(kit));
        }
    }
    /* A file, not a folder, at the reserved name. */
    x86_reset();
    CHECK(x86_source(source, 1) && nth_reset(source, kit, STEP_DIR_INTENT, 2));
    CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1") && write_fixture(path, "other", 5));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_INSTALL);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && own_key_absent(own_journal_root()));
    CHECK(!own_file_absent(path) && DeleteFileA(path) && RemoveDirectoryA(kmdf));
    /* A route a new install refuses, set beside an interrupted staging:
     * refused with nothing undone. */
    x86_reset();
    CHECK(install_reset(source, kit, 131));
    put_text(OWN_CONTROL, "Route", "off");
    view_keep();
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_ROUTE && view_kept());
    CHECK(kit_file(kit, "KMDF\\x86-1\\WDFLDR.SYS", 1) && WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK);
    CHECK(x86_nothing_written(kit));
    x86_reset();
    CHECK(x86_source(source, 1) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1"));
    CHECK(WkwdfxPath(file, path, "WDFLDR.KNW") && write_fixture(file, "MZ", 2));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && own_key_absent(own_journal_root()));
    CHECK(!own_file_absent(file) && DeleteFileA(file) && RemoveDirectoryA(path) && RemoveDirectoryA(kmdf));
    x86_reset();
    CHECK(CreateDirectoryA(kmdf, NULL));
    CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1.WKNEW") && CreateDirectoryA(path, NULL));
    CHECK(WkwdfxPath(file, path, "WDF01000.SYS") && write_fixture(file, "other", 5));
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && kit_file(kit, "KMDF\\x86-1", 0));
    CHECK(own_key_absent(own_journal_root()) && !own_file_absent(file));
    CHECK(DeleteFileA(file) && RemoveDirectoryA(path) && RemoveDirectoryA(kmdf));
    printf("wkclaim_win: NT 3.x things of others at the names a staging uses, left alone, passed\n");
    return 1;
}

static int x86_retirement(const char *source, const char *kit)
{
    static const unsigned long steps[] = {
        STEP_RETIRE_RECORDED, STEP_RETIRE_UNREGISTERED, STEP_RETIRE_DELETED, STEP_RETIRE_FLUSHED
    };
    unsigned i, upgrade;
    char gone[16];

    delete_set = grave_delete;
    grave_root = kit;
    for (upgrade = 0; upgrade < 2; ++upgrade)
        for (i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
            x86_reset();
            graves_restored = 0;
            CHECK(x86_source(source, 1) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
            CHECK(x86_source(source, 2) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
            if (upgrade) {
                /* x86-1 retires; x86-3 goes beside x86-2, the upgrade's build. */
                CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK && WkclaimWinStatusOwn(kit) == WKWDFX_OK);
                CHECK(x86_source(source, 3) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
            }
            strcpy(gone, upgrade ? "KMDF\\x86-2" : "KMDF\\x86-1");
            CHECK(maintain_reset(kit, steps[i]));
            /* The folder's deletion, not yet flushed, is lost with the reset. */
            CHECK(graves_restored == (steps[i] == STEP_RETIRE_DELETED));
            CHECK(kit_file(kit, gone, steps[i] != STEP_RETIRE_FLUSHED));
            CHECK(phase_is(kit, OWN_PHASE_UPGRADE_AFTER));
            CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_UPGRADE_AFTER);
            CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK);
            CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK && kit_file(kit, gone, 0));
            CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
        }
    /* The files' deletions lost too: the reset comes at the flush that
     * would have made them durable, their claims still there. */
    for (upgrade = 0; upgrade < 2; ++upgrade) {
        x86_reset();
        CHECK(x86_source(source, 1) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        CHECK(x86_source(source, 2) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        if (upgrade) {
            CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK);
            CHECK(x86_source(source, 3) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
        }
        strcpy(gone, upgrade ? "KMDF\\x86-2" : "KMDF\\x86-1");
        graves_restored = 0;
        fail_volume = 1;
        CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_WRITE);
        fail_volume = 0;
        power_loss();
        graves_reset();
        CHECK(graves_restored == WKWDFX_FILE_COUNT && kit_file(kit, gone, 1));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_UPGRADE_AFTER);
        CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK);
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK && kit_file(kit, gone, 0));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    }
    /* An unclaimed part of an image and its folder, both deleted and both
     * back: the undo of a staging cut in its first fill, for the first
     * build and for an upgrade's. */
    for (upgrade = 0; upgrade < 2; ++upgrade) {
        char part[WKCLAIM_PATH];

        x86_reset();
        CHECK(x86_source(source, 1));
        if (upgrade)
            CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && x86_source(source, 2));
        CHECK(install_reset(source, kit, upgrade ? 151 : 130));
        CHECK(WkwdfxPath(part, kit, upgrade ? "KMDF\\x86-2\\WDF01000.KNW" : "KMDF\\x86-1\\WDF01000.KNW"));
        CHECK(write_fixture(part, "MZ", 2));
        /* The part's deletion lost at the flush that settles it, then the
         * folder's at the last one, the part's kept. */
        graves_restored = 0;
        volume_skip = upgrade; /* the complete build's own retirement first */
        fail_volume = 1;
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE);
        fail_volume = volume_skip = 0;
        power_loss();
        graves_reset();
        CHECK(graves_restored >= 1 && !own_file_absent(part));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
        graves_restored = 0;
        CHECK(remove_reset(kit, upgrade ? 2 : 1));
        CHECK(graves_restored == 1 && own_file_absent(part));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    }
    delete_set = NULL;
    /* The first build's retirement does not return before the volume
     * flush after its deletions: that flush failing keeps the record. */
    x86_reset();
    CHECK(x86_source(source, 1) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    CHECK(x86_source(source, 2) && WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    volume_skip = 1;
    fail_volume = 1;
    CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_WRITE);
    volume_skip = fail_volume = 0;
    CHECK(kit_file(kit, "KMDF\\x86-1", 0));
    power_loss();
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_UPGRADE_AFTER);
    CHECK(WkclaimWinMaintainOwn(kit, NULL) == WKWDFX_OK && WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    CHECK(x86_source(source, 1));
    printf("wkclaim_win: NT 3.x retirement record: resets after each step for the first build and an upgrade's passed\n");
    return 1;
}

static int x86_install(const char *scratch)
{
    char source[WKCLAIM_PATH], kit[WKCLAIM_PATH], other[WKCLAIM_PATH], path[WKCLAIM_PATH];
    static const char *const refused[] = { "off", "own", "invalid", "a value longer than this" };
    unsigned char image[0x400];
    unsigned i;

    machine_fixture = 0x14c;
    test_version = 0x0A03;          /* NT 3.1 */
    own_guard_take = mock_guard_take;
    own_guard_drop = mock_guard_drop;
    own_volume_flush = mock_volume_flush;
    own_hive_volume = mock_hive_volume;
    guard_owed = 0;
    guard_violations = 0;
    system_fixture = scratch;
    CHECK(WkwdfxPath(kit, scratch, "kit86") && CreateDirectoryA(kit, NULL));
    CHECK(WkwdfxPath(other, scratch, "other86"));
    CHECK(WkwdfxPath(source, scratch, "stage86") && CreateDirectoryA(source, NULL));
    CHECK(x86_source(source, 1));

    /* An x86 build sequence keeps its folder's name 8.3: x86-9999 is the
     * last, and a manifest above it is refused before anything is written. */
    x86_reset();
    CHECK(x86_source(source, 10000));
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_SOURCE);
    CHECK(x86_nothing_written(kit) && own_key_absent(OWN_CONTROL));
    CHECK(x86_source(source, 9999));
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && value_is("ActiveBuild", "x86-9999"));
    CHECK(kit_file(kit, "KMDF\\x86-9999\\WDF01000.SYS", 1));
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
    CHECK(x86_source(source, 1));

    /* A selection this install cannot keep, and a pending change, refuse it
     * with nothing written. */
    for (i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i) {
        x86_reset();
        put_text(OWN_CONTROL, "Route", refused[i]);
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_ROUTE);
        CHECK(x86_nothing_written(kit) && route_is(refused[i]));
    }
    x86_reset();
    put_text(OWN_CONTROL, "PendingRoute", "microsoft");
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_ROUTE);
    CHECK(x86_nothing_written(kit) && route_is(NULL));
    x86_reset();
    put_text(OWN_CONTROL, "Route", "microsoft");
    put_text(OWN_CONTROL, "PendingRoute", "own");
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_ROUTE);
    CHECK(x86_nothing_written(kit) && route_is("microsoft"));

    /* The route written, journalled and removed; a selection that was there
     * before kept; the legacy question asked with the shared predicate. */
    CHECK(x86_round(source, kit, LEGACY_NONE, NULL, "own", OWN_ROUTE_SET_OWN, NULL));
    CHECK(x86_round(source, kit, LEGACY_MICROSOFT, NULL, "microsoft", OWN_ROUTE_SET_MICROSOFT, NULL));
    CHECK(x86_round(source, kit, LEGACY_LONG, NULL, "own", OWN_ROUTE_SET_OWN, NULL));
    CHECK(x86_round(source, kit, LEGACY_OTHER, NULL, "own", OWN_ROUTE_SET_OWN, NULL));
    CHECK(x86_round(source, kit, LEGACY_NO_SERVICE, NULL, "own", OWN_ROUTE_SET_OWN, NULL));
    CHECK(x86_round(source, kit, LEGACY_NONE, "microsoft", "microsoft", 0, "microsoft"));
    CHECK(x86_round(source, kit, LEGACY_MICROSOFT, "Microsoft", "Microsoft", 0, "Microsoft"));
    test_version = 0x0004;          /* NT 4.0: the same publisher, the same write */
    CHECK(x86_round(source, kit, LEGACY_MICROSOFT, NULL, "microsoft", OWN_ROUTE_SET_MICROSOFT, NULL));
    test_version = 0x0A03;

    /* A journalled Microsoft route the route command changed to own goes
     * with the build it selects, as any own selection does. */
    x86_reset();
    x86_legacy(LEGACY_MICROSOFT);
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && route_is("microsoft"));
    put_text(OWN_CONTROL, "Route", "own");
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && route_is(NULL));
    CHECK(x86_nothing_written(kit));

    /* A promotion revoked the ownership (the boot publisher deletes
     * RouteSetBy first): the same value is now the user's and stays. */
    x86_reset();
    x86_legacy(LEGACY_MICROSOFT);
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && route_is("microsoft"));
    CHECK(test_delete_value((HKEY)find_key(OWN_CONTROL, 0), OWN_ROUTE_SET_BY) == ERROR_SUCCESS);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && route_is("microsoft"));
    CHECK(x86_nothing_written(kit));

    /* Removal of the own build takes an own selection the user made, and a
     * pending own switch, with it (no RouteSetBy); a Microsoft one before
     * the install is kept, as above. */
    x86_reset();
    put_text(OWN_CONTROL, "Route", "microsoft");
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && route_is("microsoft"));
    put_text(OWN_CONTROL, "Route", "own");
    put_text(OWN_CONTROL, "PendingRoute", "own");
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && route_is(NULL));
    CHECK(value_is("PendingRoute", NULL));
    CHECK(x86_nothing_written(kit));

    /* The write's cut: RouteSetBy flushed, the Route write failed. ActiveBuild
     * is visible, so the build and the journal stay: the retry finishes it
     * and a removal deletes RouteSetBy with the rest. */
    for (i = 0; i < 2; ++i) {
        x86_reset();
        x86_legacy(i ? LEGACY_MICROSOFT : LEGACY_NONE);
        fail_key = OWN_CONTROL;
        fail_value = "Route";
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_WRITE);
        fail_key = fail_value = NULL;
        CHECK(route_is(NULL) && marker_is(1) && value_is("ActiveBuild", "x86-1"));
        CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_INSTALL);
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && route_is(i ? "microsoft" : "own"));
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit) && route_is(NULL));
        x86_reset();
        x86_legacy(i ? LEGACY_MICROSOFT : LEGACY_NONE);
        fail_key = OWN_CONTROL;
        fail_value = "Route";
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_WRITE);
        fail_key = fail_value = NULL;
        CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && x86_nothing_written(kit));
        CHECK(route_is(NULL) && marker_is(0));
    }

    CHECK(x86_order(source, kit));
    CHECK(x86_resets(source, kit));
    CHECK(x86_markers(source, kit));
    CHECK(x86_flushes(source, kit));
    CHECK(x86_guard(source, kit));
    CHECK(x86_staging(source, kit));
    CHECK(x86_removal_phases(source, kit));
    CHECK(x86_upgrade(source, kit));
    CHECK(x86_moves(source, kit));
    CHECK(x86_bootstrap(source, kit));
    CHECK(x86_names(source, kit));
    CHECK(x86_yielded(source, kit));
    CHECK(x86_yielded_retry(source, kit));
    CHECK(x86_refused(source, kit));
    CHECK(x86_short_volume(source, kit));
    CHECK(x86_retirement(source, kit));
    CHECK(x86_earlier_retired(source, kit));
    CHECK(x86_foreign_names(source, kit));
    CHECK(x86_fat(source, kit));

    /* Detach drops the own selection before ActiveBuild: a failed delete of
     * Route leaves ActiveBuild, and the retry finishes. */
    x86_reset();
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK && route_is("own"));
    fail_key = OWN_CONTROL;
    fail_value = "Route";
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE);
    fail_key = fail_value = NULL;
    CHECK(value_is("ActiveBuild", "x86-1"));
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK && route_is(NULL) && x86_nothing_written(kit));

    /* A failed ActiveBuild write undoes the attempt: the route was not yet
     * written, and a selection that was there before stays. */
    for (i = 0; i < 2; ++i) {
        x86_reset();
        x86_legacy(LEGACY_MICROSOFT);
        if (i)
            put_text(OWN_CONTROL, "Route", "microsoft");
        fail_key = OWN_CONTROL;
        fail_value = "ActiveBuild";
        CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_WRITE);
        fail_key = fail_value = NULL;
        CHECK(x86_nothing_written(kit) && own_key_absent(own_journal_root()));
        CHECK(route_is(i ? "microsoft" : NULL) && marker_is(0));
    }

    /* Status in each state. */
    x86_reset();
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    CHECK(WkclaimWinStatusOwn(other) == WKWDFX_OWNERSHIP);
    CHECK(WkwdfxPath(path, kit, "KMDF\\x86-1\\WDF01000.SYS"));
    x86_image(image, sizeof(image), 0x77);
    CHECK(write_fixture(path, image, sizeof(image)));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_DAMAGED);
    x86_image(image, sizeof(image), 2);
    CHECK(write_fixture(path, image, sizeof(image)));
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    put_text(OWN_SERVICE, "Start", "foreign");
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_DAMAGED);
    {
        DWORD start = 3;
        test_set((HKEY)find_key(OWN_SERVICE, 0), "Start", REG_DWORD, (const BYTE *)&start,
                 sizeof(start));
    }
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    /* The route command's change is no damage. */
    put_text(OWN_CONTROL, "Route", "microsoft");
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    put_text(OWN_CONTROL, "Route", "own");
    /* An install interrupted before its ActiveBuild. */
    CHECK(test_delete_value((HKEY)find_key(OWN_CONTROL, 0), "ActiveBuild") == ERROR_SUCCESS);
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_INSTALL);
    put_text(OWN_CONTROL, "ActiveBuild", "x86-1");
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OK);
    /* A removal interrupted after its detach is a pending removal, not an
     * install, and its retry finishes. */
    fail_key = OWN_SERVICE;
    fail_value = "Type";
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_WRITE);
    fail_key = fail_value = NULL;
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_PENDING_REMOVAL);
    CHECK(WkclaimWinRemoveOwn(kit, NULL) == WKWDFX_OK);
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_STATUS_ABSENT && x86_nothing_written(kit));

    /* An installation no ledger records belongs to another owner. */
    find_key(OWN_BUILDS, 1);
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OWNERSHIP);
    CHECK(test_delete_key(OWN_BUILDS) == ERROR_SUCCESS);
    put_text(OWN_CONTROL, "ActiveBuild", "x86-1");
    CHECK(WkclaimWinStatusOwn(kit) == WKWDFX_OWNERSHIP);

    CHECK(!guard_locked);
    own_volume_flush = own_volume_flush_native;
    own_hive_volume = own_hive_volume_native;
    for (i = 0; i < WKWDFX_FILE_COUNT; ++i)
        CHECK(WkwdfxPath(path, source, own_files[i]) && DeleteFileA(path));
    CHECK(WkwdfxPath(path, source, "OWN.MET") && DeleteFileA(path));
    CHECK(RemoveDirectoryA(source) && RemoveDirectoryA(kit));
    x86_reset();
    printf("wkclaim_win: NT 3.x x86 own install: sequence limit, route write, rollback, removal and status passed\n");
    return 1;
}

/* trust's result contract: a volume it cannot read is unchecked, never
 * taken for one without access rights. */
static int trust_codes(const char *scratch)
{
    char missing[] = "?:\\KIT", *paths[1];
    int rc;

    for (missing[0] = 'Z'; missing[0] > 'D'; --missing[0]) {
        char root[4] = "?:\\";

        root[0] = missing[0];
        if (GetDriveTypeA(root) == DRIVE_NO_ROOT_DIR)
            break;
    }
    if (missing[0] > 'D') {
        paths[0] = missing;
        CHECK(WkclaimWinTrust(1, paths, NULL) == WKWDFX_TRUST_UNCHECKED);
    }
    paths[0] = (char *)scratch;
    rc = WkclaimWinTrust(1, paths, NULL);
    CHECK(rc == WKWDFX_OK || rc == WKWDFX_TRUST_OPEN);
    printf("wkclaim_win: trust codes for an unreadable volume and the scratch folder passed\n");
    return 1;
}

/* The rename's one call: the 32-bit layout, the buffer the structure's size
 * (16) plus the name, its tail zero, as XP x64 and Server 2003 x64 require of
 * a 32-bit process (record 0101); a refusal fails it, with no second call. */
static int rename_layouts(void)
{
    static const WCHAR name[] = L"\\??\\C:\\K";
    const ULONG bytes = sizeof(name) - sizeof(WCHAR);
    unsigned char expected[16 + sizeof(name) - sizeof(WCHAR)];

    rename_set = fake_rename;
    CHECK(fake_rename_run(0, 1, 1));
    CHECK(fake_rename_class[0] == FILE_RENAME_CLASS && fake_rename_length[0] == 16 + bytes);
    memset(expected, 0, sizeof(expected));
    memcpy(expected + 8, &bytes, 4);
    memcpy(expected + 12, name, bytes);
    CHECK(!memcmp(fake_rename_info[0], expected, sizeof(expected)));
    CHECK(fake_rename_run((LONG)0xC000000DUL, 1, 0));
    CHECK(fake_rename_run((LONG)0xC0000022UL, 1, 0));
    rename_set = NULL;
    return 1;
}

int main(int argc, char **argv)
{
    Trusted fixture;
    int ok;
    unsigned i, detach_flushes = 0, retire_flushes = 0;
    RemovalFlushFailure x86 = {0}, amd64 = {0};
    own_machine = mock_machine;
    publisher_scm.manager = mock_manager;
    publisher_scm.open = mock_open;
    publisher_scm.control = mock_stop;
    publisher_scm.remove = mock_delete;
    publisher_scm.close = mock_close;
    publisher_scm.enumerate = test_enum_key;

    if ((argc != 2 && argc != 3) || !key_info() || !journal_records() || !rename_layouts() ||
        !arm_holds(argv[1]))
        return 1;
    if (argc == 3 && strcmp(argv[2], "nt3"))
        return 1;
    if (!trusted_open(&fixture)) {
        trusted_close(&fixture);
        return 1;
    }
    fixture_owner = fixture.admins;
    sec.key_sec = test_key_security;
    ok = InitializeAcl(&fixture_acl, sizeof(fixture_acl), ACL_REVISION);
    /* "nt3": the NT 3.x part alone (the altered copies run it). */
    if (argc == 3) {
        ok = ok && x86_install(argv[1]);
        trusted_close(&fixture);
        return ok ? 0 : 1;
    }
    ok = ok && remove_own_boot(argv[1], 0, 0, 0, NULL, NULL, &x86);
    for (x86.at = 1; ok && x86.at <= x86.count; ++x86.at) {
        for (i = 0; ok && i < 4; ++i) {
            x86.lose_power = (i & 1) != 0;
            x86.retry_running = (i & 2) != 0;
            ok = remove_own_boot(argv[1], 0, 0, 0, NULL, NULL, &x86);
            if (!ok)
                printf("x86 removal flush %u: power loss %d, retry before restart %d\n",
                       x86.at, x86.lose_power, x86.retry_running);
        }
    }
    if (ok)
        ok = remove_own_boot(argv[1], 0, 0, 0, NULL, NULL, NULL) &&
             orphaned_publisher(argv[1]) &&
             remove_own_boot(argv[1], 0, 0, 1, NULL, NULL, NULL) &&
             remove_own_boot(argv[1], 0, 0, 2, NULL, NULL, NULL) &&
             remove_own_boot(argv[1], 0, 0, 3, NULL, NULL, NULL) &&
             remove_own_boot(argv[1], 0, 0, 4, NULL, NULL, NULL) &&
             remove_own_boot(argv[1], 0, 0, 5, NULL, NULL, NULL) &&
             remove_own_boot(argv[1], 0, 0, 0, &detach_flushes, &retire_flushes, NULL);
    for (i = 1; ok && i <= detach_flushes; ++i)
        ok = remove_own_boot(argv[1], i, 0, 0, NULL, NULL, NULL) &&
             remove_own_boot(argv[1], i, 0, 1, NULL, NULL, NULL);
    for (i = 1; ok && i <= retire_flushes; ++i)
        ok = remove_own_boot(argv[1], 0, i, 0, NULL, NULL, NULL) &&
             remove_own_boot(argv[1], 0, i, 1, NULL, NULL, NULL);
    if (ok)
        ok = x86_install(argv[1]) && trust_codes(argv[1]);
    if (ok)
        ok = amd64_service_paths() && amd64_install(argv[1], AMD64_OWNER_PRESENT, NULL) &&
             amd64_install(argv[1], AMD64_OWNER_HELD, NULL) &&
             amd64_install(argv[1], AMD64_OWNER_REGISTRY_ONLY, NULL) &&
             amd64_install(argv[1], AMD64_OWNER_PUBLISHER_MARKED, NULL) &&
             amd64_install(argv[1], AMD64_OWNER_PRESENT, &amd64);
    for (amd64.at = 1; ok && amd64.at <= amd64.count; ++amd64.at) {
        for (i = 0; ok && i < 4; ++i) {
            amd64.lose_power = (i & 1) != 0;
            amd64.retry_running = (i & 2) != 0;
            ok = amd64_install(argv[1], AMD64_OWNER_PRESENT, &amd64);
            if (!ok)
                printf("amd64 removal flush %u: power loss %d, retry before restart %d\n",
                       amd64.at, amd64.lose_power, amd64.retry_running);
        }
    }
    trusted_close(&fixture);
    if (!ok)
        return 1;
    printf("wkclaim_win: x86 and amd64 removal after one restart passed; amd64 install, refresh, upgrade and retirement passed; retries at %u legacy detach, %u retirement, %u x86 and %u amd64 first-pass flushes passed\n",
           detach_flushes, retire_flushes, x86.count, amd64.count);
    return 0;
}
