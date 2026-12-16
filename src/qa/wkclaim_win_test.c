/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* Exercise the Win32 journal codec and file holds without touching HKLM. */
#include <windows.h>
#include <string.h>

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
static unsigned flush_count, fail_flush_at;
static int scm_marked, owner_marked;
static int durable_scm_marked, durable_owner_marked;
static int refuse_service_write_open;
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

static LONG test_set(HKEY handle, const char *name, DWORD type, const BYTE *data, DWORD size)
{
    TestKey *key = (TestKey *)handle;
    TestValue *v;

    if (fail_key && !strcmp(fail_key, key->path) && !strcmp(fail_value, name))
        return ERROR_ACCESS_DENIED;
    v = find_value(key, name, 1);
    if (!v || size > sizeof(v->data))
        return ERROR_NOT_ENOUGH_MEMORY;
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

    if (++flush_count == fail_flush_at)
        return ERROR_WRITE_FAULT;
    memcpy(durable[hive], registry, sizeof(registry));
    if (hive) {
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
#include "wkwdfx/wkclaim_win.c"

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
    for (r.set_route = 0; r.set_route <= 1; ++r.set_route) {
        n = own_values(&r, values, "build", r.root, "owner", "x86-1", SERVICE_BOOT_START, SERVICE_DEMAND_START);
        build = own_build_count(&r);
        CHECK(n == 30 + r.set_route && n <= OWN_REG_MAX && build == 15);
        CHECK(!strcmp(values[build - 1].name, "BootSha256"));
        CHECK(!strcmp(values[n - 1].name, "ActiveBuild"));
    }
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

    if (own_read_state(root, &s) != WKWDFX_OK || !s.boot)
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
        CHECK(own_remove_first(root, SERVICE_BOOT_START, SERVICE_DEMAND_START, NULL) == WKWDFX_OWNERSHIP);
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
        CHECK(own_read_state(kit, state) == WKWDFX_OK && state->boot && !state->active);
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
    CHECK(WkclaimWinInstallOwn(source, kit, NULL) == WKWDFX_OK);
    CHECK(own_read_state(kit, &state) == WKWDFX_OK && state.active == 1 && refreshes == 1);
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

    if (argc != 2 || !key_info() || !journal_records() || !rename_layouts() || !arm_holds(argv[1]))
        return 1;
    if (!trusted_open(&fixture)) {
        trusted_close(&fixture);
        return 1;
    }
    fixture_owner = fixture.admins;
    sec.key_sec = test_key_security;
    ok = InitializeAcl(&fixture_acl, sizeof(fixture_acl), ACL_REVISION) &&
         remove_own_boot(argv[1], 0, 0, 0, NULL, NULL, &x86);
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
