/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#ifdef __WATCOMC__
typedef struct _FDIDECRYPT *PFDIDECRYPT;
#endif
#include <fdi.h>
#include <limits.h>
#include "wkrt.h"
#include "wkwdfx_win.h"
#include "rtsha256.h"
#include "../../include/wkwdfx_ledger.h"
#include "../../include/wkwdfroute.h"
#include "../../include/wkhiveflush.h"
#include "wkcab.h"

#ifndef FILE_ATTRIBUTE_REPARSE_POINT
/* Older SDK headers may omit this Win32 file attribute. */
#define FILE_ATTRIBUTE_REPARSE_POINT WKWDFX_ATTR_REPARSE_POINT
#endif

typedef HFDI (DIAMONDAPI *CabCreate)(PFNALLOC, PFNFREE, PFNOPEN, PFNREAD,
                                     PFNWRITE, PFNCLOSE, PFNSEEK, int, PERF);
typedef BOOL (DIAMONDAPI *CabCopy)(HFDI, char *, char *, int, PFNFDINOTIFY,
                                   PFNFDIDECRYPT, void *);
typedef BOOL (DIAMONDAPI *CabDestroy)(HFDI);

typedef struct {
    HMODULE module;
    CabCreate create;
    CabCopy copy;
    CabDestroy destroy;
} Cabinet;

typedef struct {
    WkwdfxMember visit;
    void *arg;
    const char *member;
    unsigned char *data;
    size_t size, used;
    int complete, duplicate_stop;
} CabOutput;

/* FDI's I/O callbacks carry no user pointer. FDICopy runs synchronously,
 * one cabinet at a time. Each input handle has its own cursor. */
#define CAB_OUTPUT_HANDLE 2
static WkwdfxBlob cab_input;
static CabOutput *cab_output;
static char cab_name[] = "input.cab";

static FNALLOC(cab_alloc)
{
    return malloc(cb);
}

static FNFREE(cab_free)
{
    free(memory);
}

static FNOPEN(cab_open)
{
    WkwdfxCabInput *input;

    (void)oflag;
    (void)pmode;
    if (!WkwdfxEqual(pszFile, cab_name))
        return -1;
    input = WkwdfxCabOpen(cab_input);
    return input ? (INT_PTR)input : -1;
}

static FNCLOSE(cab_close)
{
    if (hf != CAB_OUTPUT_HANDLE)
        free((WkwdfxCabInput *)hf);
    return 0;
}

static FNREAD(cab_read)
{
    if (hf == CAB_OUTPUT_HANDLE)
        return (UINT)-1;
    return WkwdfxCabRead((WkwdfxCabInput *)hf, pv, cb);
}

static FNWRITE(cab_write)
{
    if (hf != CAB_OUTPUT_HANDLE || !cab_output->data || cb > cab_output->size - cab_output->used)
        return (UINT)-1;
    memcpy(cab_output->data + cab_output->used, pv, cb);
    cab_output->used += cb;
    return cb;
}

static FNSEEK(cab_seek)
{
    if (hf == CAB_OUTPUT_HANDLE)
        return -1;
    return WkwdfxCabSeek((WkwdfxCabInput *)hf, dist, seektype);
}

static FNFDINOTIFY(cab_notify)
{
    CabOutput *out = pfdin->pv;

    switch (fdint) {
    case fdintCOPY_FILE:
        if (out->visit) {
            out->visit(out->arg, pfdin->psz1);
            return 0;
        }
        if (!WkwdfxEqual(pfdin->psz1, out->member))
            return 0;
        if (out->data) {
            out->duplicate_stop = out->complete;
            return -1;
        }
        if (pfdin->cb < 0 || (unsigned long)pfdin->cb > WkwdfxInputLimit(out->member))
            return -1;
        out->size = (size_t)pfdin->cb;
        out->data = malloc(out->size ? out->size : 1);
        return out->data ? CAB_OUTPUT_HANDLE : -1;
    case fdintCLOSE_FILE_INFO:
        out->complete = pfdin->hf == CAB_OUTPUT_HANDLE && out->used == out->size;
        return out->complete;
    case fdintNEXT_CABINET:
    case fdintPARTIAL_FILE:
        return -1;
    default:
        return 0;
    }
}

static int load_cabinet(Cabinet *cab)
{
    char system[WKWDFX_PATH], path[WKWDFX_PATH];
    UINT len;

    if (cab->module)
        return cab->create && cab->copy && cab->destroy;
    len = GetSystemDirectoryA(system, sizeof(system));
    if (!len || len >= sizeof(system) || !WkwdfxPath(path, system, "cabinet.dll"))
        return 0;
    cab->module = LoadLibraryA(path);
    if (!cab->module)
        return 0;
    cab->create = (CabCreate)GetProcAddress(cab->module, "FDICreate");
    cab->copy = (CabCopy)GetProcAddress(cab->module, "FDICopy");
    cab->destroy = (CabDestroy)GetProcAddress(cab->module, "FDIDestroy");
    return cab->create && cab->copy && cab->destroy;
}

static void release_file(void *context, WkwdfxBlob blob);

static int cabinet(void *context, WkwdfxBlob blob, WkwdfxMember visit,
                   void *arg, const char *member, WkwdfxBlob *result)
{
    Cabinet *cab = context;
    CabOutput out;
    WkwdfxBlob extracted;
    HFDI fdi;
    ERF error;
    char directory[] = "";
    BOOL copied, destroyed;
    int user_abort, ok;

    if (result) memset(result, 0, sizeof(*result));
    if (blob.size > LONG_MAX)
        return 0;
    /* Without the system's cabinet.dll (Windows NT 3.1 to 4.0) the project's
     * own reader opens the cabinet (design record 0100, section 4). */
    if (!load_cabinet(cab))
        return WkCabReadLimit(blob, visit, arg, member,
                              member ? WkwdfxInputLimit(member) : 0, result);
    memset(&error, 0, sizeof(error));
    fdi = cab->create(cab_alloc, cab_free, cab_open, cab_read, cab_write,
                      cab_close, cab_seek, cpuUNKNOWN, &error);
    if (!fdi)
        return 0;
    memset(&out, 0, sizeof(out));
    out.visit = visit;
    out.arg = arg;
    out.member = member;
    cab_input = blob;
    cab_output = &out;
    copied = cab->copy(fdi, cab_name, directory, 0, cab_notify, NULL, &out);
    user_abort = error.fError && error.erfOper == FDIERROR_USER_ABORT;
    destroyed = cab->destroy(fdi);
    ok = WkwdfxCabinetResult(copied, destroyed, out.duplicate_stop, user_abort, out.complete);
    cab_output = NULL;
    memset(&cab_input, 0, sizeof(cab_input));
    extracted.data = out.data;
    extracted.size = out.size;
    return WkwdfxCabinetFinish(ok, out.complete, visit != NULL, extracted, result, release_file, NULL);
}

static int read_handle(HANDLE file, unsigned long limit, WkwdfxBlob *out)
{
    DWORD high, size, got;
    unsigned char *data;

    size = GetFileSize(file, &high);
    if (size > limit || high)
        return 0;
    data = malloc(size ? size : 1);
    if (!data)
        return 0;
    if (size && (!ReadFile(file, data, size, &got, NULL) || got != size)) {
        free(data);
        return 0;
    }
    out->data = data;
    out->size = size;
    return 1;
}

/* Set when a file call fails by a sharing violation (retire9x, record 0180:
 * a file in use stops the run with exit 6, its records kept). */
static int sharing_seen;

static void check_sharing(void)
{
    DWORD error = GetLastError();

    if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION)
        sharing_seen = 1;
}

static int read_file(const char *path, unsigned long limit, WkwdfxBlob *out)
{
    HANDLE file;
    int ok;

    file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        check_sharing();
        return 0;
    }
    ok = read_handle(file, limit, out);
    if (!ok)
        check_sharing();
    CloseHandle(file);
    return ok;
}

static int read_input(void *context, const char *path, WkwdfxBlob *out)
{
    (void)context;
    return read_file(path, WkwdfxInputLimit(path), out);
}

static void release_file(void *context, WkwdfxBlob blob)
{
    (void)context;
    free((void *)blob.data);
}


int WkwdfxWinReadPair(const char *source, enum WkwdfxSourceKind kind, WkwdfxPair *pair)
{
    Cabinet cab;
    WkwdfxIO io = {NULL, read_input, release_file, cabinet};
    int rc;

    memset(&cab, 0, sizeof(cab));
    io.context = &cab;
    rc = WkwdfxReadPair(&io, source, kind, pair);
    if (cab.module) FreeLibrary(cab.module);
    return rc;
}

static int missing(DWORD error)
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

static int put_file(HANDLE file, WkwdfxBlob blob)
{
    DWORD written;

    return WriteFile(file, blob.data, (DWORD)blob.size, &written, NULL) &&
           written == blob.size;
}

/* Resolve existing path components to their on-disk spelling, including
 * short aliases. Refuse reparse points before using a destination path. */
static int local_directory(char *out, const char *name)
{
    char full[WKWDFX_PATH];
    size_t used = 3;
    char *p, *next;
    DWORD len;
    HANDLE find;
    WIN32_FIND_DATAA data;

    len = GetFullPathNameA(name, sizeof(full), full, NULL);
    if (len < 3 || len >= sizeof(full) || full[1] != ':' || full[2] != '\\')
        return 0;
    memcpy(out, full, used);
    out[used] = '\0';
    for (p = full + used; *p; p = next) {
        next = strchr(p, '\\');
        if (next)
            *next++ = '\0';
        else
            next = p + strlen(p);
        len = (DWORD)strlen(p);
        if (!len || p[len - 1] == ' ' || p[len - 1] == '.' ||
            strchr(p, ':') || strchr(p, '*') || strchr(p, '?') ||
            strchr(p, '"') || strchr(p, '<') || strchr(p, '>') || strchr(p, '|') ||
            len >= WKWDFX_PATH - used)
            return 0;
        strcpy(out + used, p);
        find = FindFirstFileA(out, &data);
        if (find == INVALID_HANDLE_VALUE) {
            if (!missing(GetLastError()))
                return 0;
        } else {
            FindClose(find);
            if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
                (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
                strlen(data.cFileName) >= WKWDFX_PATH - used)
                return 0;
            strcpy(out + used, data.cFileName);
        }
        used += strlen(out + used);
        if (*next) {
            if (used + 1 >= WKWDFX_PATH)
                return 0;
            out[used++] = '\\';
        }
    }
    return 1;
}

static int under(const char *path, const char *root)
{
    size_t len = strlen(root);
    return !strnicmp(path, root, len) && (!path[len] || path[len] == '\\');
}

static int destination(const char *name, char *dir, int extraction)
{
    char win[WKWDFX_PATH], system[WKWDFX_PATH], root[WKWDFX_PATH];
    UINT len;

    if (!local_directory(dir, name))
        return 0;
    /* HOSTCTL accepts explicit local destinations and defaults to Drivers. */
    if (extraction)
        return 1;
    if (!dir[3])
        return 0;
    len = GetSystemDirectoryA(system, sizeof(system));
    if (!len || len >= sizeof(system) || !local_directory(root, system) || under(dir, root))
        return 0;
    len = GetWindowsDirectoryA(system, sizeof(system));
    return len && len < sizeof(system) && local_directory(win, system) &&
           !WkwdfxEqual(dir, win) &&
           WkwdfxPath(root, win, "SYSTEM") && !under(dir, root) &&
           WkwdfxPath(root, win, "SYSTEM32") && !under(dir, root);
}

typedef WkwdfxRegValue RegValue;

static LONG query(const WkwdfxReg *entry, RegValue *value, unsigned char **large)
{
    HKEY key;
    LONG rc;

    memset(value, 0, sizeof(*value));
    if (!entry->key)
        return ERROR_SUCCESS;
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, entry->key, 0, KEY_QUERY_VALUE, &key);
    if (missing(rc))
        return ERROR_SUCCESS;
    if (rc != ERROR_SUCCESS)
        return rc;
    value->size = sizeof(value->data);
    rc = RegQueryValueExA(key, entry->name, NULL, &value->type, value->data, &value->size);
    if (rc == ERROR_MORE_DATA && large) {
        *large = malloc(value->size);
        if (*large) {
            rc = RegQueryValueExA(key, entry->name, NULL, &value->type, *large, &value->size);
            if (rc == ERROR_SUCCESS) {
                if (value->size > sizeof(value->data))
                    value->large_data = *large;
                else
                    memcpy(value->data, *large, value->size);
            }
        } else {
            rc = ERROR_NOT_ENOUGH_MEMORY;
        }
    }
    RegCloseKey(key);
    value->present = rc == ERROR_SUCCESS;
    if (!value->present)
        value->type = value->size = 0;
    return missing(rc) ? ERROR_SUCCESS : rc;
}

#define DIR_MARKER WKWDFX_DIR_MARKER
static int nt_registry(void)
{
    return !(GetVersion() & 0x80000000UL);
}

static const char *pending_key(void)
{
    return nt_registry() ? WKWDFX_NT_KEY : WKWDFX_PENDING_KEY;
}

#define backupNames WkwdfxBackupNames

static int write_blob(const char *path, WkwdfxBlob blob)
{
    HANDLE file = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    int ok;

    if (file == INVALID_HANDLE_VALUE) {
        check_sharing();
        return 0;
    }
    ok = put_file(file, blob) && FlushFileBuffers(file);
    if (!CloseHandle(file))
        ok = 0;
    return ok;
}

static int regular_file(const char *path)
{
    DWORD attrs = GetFileAttributesA(path);

    if (attrs == INVALID_FILE_ATTRIBUTES)
        return missing(GetLastError()) ? 0 : -1;
    return attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT) ? -1 : 1;
}

static LONG set_value(const WkwdfxReg *entry, const RegValue *value)
{
    HKEY key;
    LONG rc;

    if (!entry->key)
        return value->present ? ERROR_INVALID_DATA : ERROR_SUCCESS;
    if (value->present) {
        rc = RegCreateKeyExA(HKEY_LOCAL_MACHINE, entry->key, 0, NULL,
                             REG_OPTION_NON_VOLATILE, KEY_SET_VALUE | KEY_QUERY_VALUE, NULL, &key, NULL);
        if (rc == ERROR_SUCCESS) {
            rc = RegSetValueExA(key, entry->name, 0, value->type, WkwdfxRegBytes(value), value->size);
            if (rc == ERROR_SUCCESS)
                rc = WkRegFlushKey(key);
            RegCloseKey(key);
        }
    } else {
        rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, entry->key, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, &key);
        if (rc == ERROR_SUCCESS) {
            rc = RegDeleteValueA(key, entry->name);
            if (rc == ERROR_SUCCESS || missing(rc))
                rc = WkRegFlushKey(key);
            RegCloseKey(key);
        }
        if (missing(rc))
            rc = ERROR_SUCCESS;
    }
    return rc;
}

/* The Win32 side of the pending-record install (design record 0095). */
typedef BOOL (WINAPI *MoveFileExFn)(LPCSTR, LPCSTR, DWORD);

typedef struct {
    MoveFileExFn move_ex;
    WkwdfxWinStep on_step;
    unsigned long step;
    WkwdfxReg entries[WKWDFX_REG_COUNT];
    unsigned char *large;
    char image[WKWDFX_PATH];
    /* retire9x: a cleared record whose flush failed counts as cleared; the
     * snapshots and the pending record keep their large data to the end. */
    int retire;
    unsigned char *snap[WKWDFX_REG_COUNT], *pending_data;
} InstallContext;

static int io_digest(void *context, const char *path, unsigned char *digest)
{
    WkwdfxBlob blob;
    int state = regular_file(path);

    (void)context;
    if (state <= 0)
        return state;
    if (!read_file(path, WKWDFX_MAX_IMAGE_SIZE, &blob))
        return -1;
    WkSha256(blob.data, blob.size, digest);
    release_file(NULL, blob);
    return 1;
}

static int io_move(void *context, const char *from, const char *to)
{
    MoveFileExFn move_ex = ((InstallContext *)context)->move_ex;
    DWORD error;

    if (move_ex) {
        if (move_ex(from, to, MOVEFILE_WRITE_THROUGH))
            return 1;
        error = GetLastError();
        if (error != ERROR_INVALID_PARAMETER && error != ERROR_INVALID_FUNCTION &&
            error != ERROR_NOT_SUPPORTED && error != ERROR_CALL_NOT_IMPLEMENTED) {
            check_sharing();
            return 0;
        }
    }
    if (MoveFileA(from, to))
        return 1;
    check_sharing();
    return 0;
}

static int io_exists(void *context, const char *path)
{
    (void)context;
    if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES)
        return 1;
    return missing(GetLastError()) ? 0 : -1;
}

static int io_erase(void *context, const char *path, const unsigned char *digest)
{
    unsigned char actual[32];

    if (io_digest(context, path, actual) != 1 || memcmp(actual, digest, sizeof(actual)))
        return 0;
    if (DeleteFileA(path))
        return 1;
    check_sharing();
    return 0;
}

static int io_flush(void *context, const char *path)
{
    HANDLE file;
    int ok;

    (void)context;
    if (regular_file(path) != 1)
        return 0;
    file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        check_sharing();
        return 0;
    }
    ok = FlushFileBuffers(file);
    return CloseHandle(file) && ok;
}

static int io_write_new(void *context, const char *path, WkwdfxBlob blob)
{
    unsigned char want[32], got[32];

    (void)context;
    if (!write_blob(path, blob))
        return 0;
    WkSha256(blob.data, blob.size, want);
    if (io_digest(NULL, path, got) == 1 && !memcmp(want, got, sizeof(got)))
        return 1;
    return 0;
}

static int io_stage_backup(void *context, const char *backup, const char *stage,
                            const unsigned char *digest)
{
    WkwdfxBlob blob;
    unsigned char actual[32];
    int ok;

    if (regular_file(backup) != 1 || !read_file(backup, WKWDFX_MAX_IMAGE_SIZE, &blob))
        return 0;
    WkSha256(blob.data, blob.size, actual);
    ok = !memcmp(actual, digest, sizeof(actual)) && io_write_new(context, stage, blob);
    release_file(NULL, blob);
    return ok;
}

static int io_make_dir(void *context, const char *dir)
{
    (void)context;
    if (!CreateDirectoryA(dir, NULL))
        return 0;
    if (WkwdfxPlainDirectory(GetFileAttributesA(dir)))
        return 1;
    RemoveDirectoryA(dir);
    return 0;
}

static int io_remove_dir(void *context, const char *dir)
{
    DWORD error;

    (void)context;
    if (RemoveDirectoryA(dir))
        return 1;
    error = GetLastError();
    if (missing(error))
        return 1;
    return error == ERROR_DIR_NOT_EMPTY ? 0 : -1;
}

/* A service row longer than the record holds is present and not the kit's
 * (record 0180, section 3.1): its size says so, its bytes are not kept. */
static int long_service_row(const WkwdfxReg *entry, unsigned index, LONG rc, WkwdfxRegValue *out)
{
    HKEY key;

    if (rc != ERROR_MORE_DATA || index >= WKWDFX_IMAGE_REG_FIRST ||
        RegOpenKeyExA(HKEY_LOCAL_MACHINE, entry->key, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return 0;
    memset(out, 0, sizeof(*out));
    rc = RegQueryValueExA(key, entry->name, NULL, &out->type, NULL, &out->size);
    RegCloseKey(key);
    out->present = rc == ERROR_SUCCESS && out->size > sizeof(out->data);
    return out->present;
}

static int io_reg_get(void *context, unsigned index, WkwdfxRegValue *out)
{
    LONG rc;
    InstallContext *c = context;
    unsigned char **large = index >= WKWDFX_IMAGE_REG_FIRST && index < WKWDFX_MARKER
                            ? &c->large : NULL;

    free(c->large);
    c->large = NULL;
    rc = query(&c->entries[index], out, large);
    return rc == ERROR_SUCCESS || (c->retire && long_service_row(&c->entries[index], index, rc, out));
}

static int io_reg_put(void *context, unsigned index, const WkwdfxRegValue *value)
{
    return set_value(&((InstallContext *)context)->entries[index], value) == ERROR_SUCCESS;
}

static int io_save_pending(void *context, const WkwdfxPending *pending)
{
    WkwdfxReg entry = {NULL, WKWDFX_PENDING_NAME, NULL, 0, NULL};
    HKEY key;
    LONG rc;

    unsigned char *data;
    size_t size;

    entry.key = ((InstallContext *)context)->entries[WKWDFX_MARKER].key;
    if (!pending) {
        RegValue none;

        if (((InstallContext *)context)->retire) {
            /* Record 0180, section 3.1: a deletion that stands with a failed
             * flush is the registry's state for this start of Windows. */
            rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, entry.key, 0,
                               KEY_SET_VALUE | KEY_QUERY_VALUE, &key);
            if (missing(rc))
                return 1;
            if (rc != ERROR_SUCCESS)
                return 0;
            rc = RegDeleteValueA(key, entry.name);
            if (rc == ERROR_SUCCESS || missing(rc)) {
                int flushed = WkRegFlushKey(key) == ERROR_SUCCESS;

                RegCloseKey(key);
                if (!flushed)
                    printf("The %s record was deleted, but the registry could not be written "
                           "to disk; it is treated as cleared.\n", entry.name);
                return flushed ? 1 : 2;
            }
            RegCloseKey(key);
            return 0;
        }
        memset(&none, 0, sizeof(none));
        return set_value(&entry, &none) == ERROR_SUCCESS;
    }
    size = WkwdfxPendingSize(pending);
    if (!size || !(data = malloc(size)))
        return 0;
    if (!WkwdfxPendingEncode(pending, data)) {
        free(data);
        return 0;
    }
    rc = RegCreateKeyExA(HKEY_LOCAL_MACHINE, entry.key, 0, NULL,
                         REG_OPTION_NON_VOLATILE, KEY_SET_VALUE | KEY_QUERY_VALUE, NULL, &key, NULL);
    if (rc == ERROR_SUCCESS) {
        rc = RegSetValueExA(key, entry.name, 0, REG_BINARY, data, (DWORD)size);
        if (rc == ERROR_SUCCESS)
            rc = WkRegFlushKey(key);
        RegCloseKey(key);
    }
    free(data);
    return rc == ERROR_SUCCESS;
}

static void transaction_step(void *context)
{
    InstallContext *operation = context;

    operation->on_step(++operation->step);
}

static void install_io(WkwdfxInstallIO *io, InstallContext *context, const char *dir,
                       WkwdfxWinStep on_step)
{
    memset(io, 0, sizeof(*io));
    memset(context, 0, sizeof(*context));
    context->move_ex = (MoveFileExFn)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"),
                                                    "MoveFileExA");
    WkwdfxPath(context->image, dir, WkwdfxFiles[1]);
    WkwdfxRegistry(context->entries, dir, context->image, NULL, nt_registry(), NULL, NULL);
    io->entries = context->entries;
    io->context = context;
    io->digest = io_digest;
    io->move = io_move;
    io->exists = io_exists;
    io->erase = io_erase;
    io->flush = io_flush;
    io->stage_backup = io_stage_backup;
    io->write_new = io_write_new;
    io->make_dir = io_make_dir;
    io->remove_dir = io_remove_dir;
    io->reg_get = io_reg_get;
    io->reg_put = io_reg_put;
    io->save_pending = io_save_pending;
    context->on_step = on_step;
    io->step = on_step ? transaction_step : NULL;
}

static void report_pending(enum WkwdfxInstallResult result, const char *blocking)
{
    if (result == WKWDFX_INSTALL_STUCK || result == WKWDFX_INSTALL_CLEANUP)
        printf("KMDF operation stopped at %s. The %s record, if present, is retried by "
               "WKWDFX install or remove, or HOSTCTL kmdf extract.\n",
               blocking, WKWDFX_PENDING_NAME);
}

static enum WkwdfxResult check_ownership(const RegValue *marker, const char *owner,
                                       const char *dir)
{
    WkwdfxLedger record;
    const char *record_owner;

    if (!marker->present)
        return WKWDFX_OK;
    if (!WkwdfxReadLedger(marker, &record, &record_owner)) {
        printf("The recorded KMDF installation has an unusable ownership record.\n");
        return WKWDFX_WRITE;
    }
    if (WkwdfxEqual(record_owner, owner) && (!dir || WkwdfxEqual(record.dir, dir)))
        return WKWDFX_OK;
    printf("The recorded KMDF installation at %s belongs to another owner or destination.\n",
           record.dir);
    return WKWDFX_OWNERSHIP;
}

static enum WkwdfxResult check_live_ownership(const char *owner, const char *dir)
{
    WkwdfxReg entries[WKWDFX_REG_COUNT];
    RegValue marker;

    WkwdfxRegistry(entries, "", "", NULL, nt_registry(), NULL, NULL);
    if (query(&entries[WKWDFX_MARKER], &marker, NULL) != ERROR_SUCCESS)
        return WKWDFX_WRITE;
    return check_ownership(&marker, owner, dir);
}

/* Undo or finish an earlier attempt that did not end (record 0095): 1 when
 * nothing is left pending, 0 when it cannot be recovered or its ownership
 * record cannot be read, -1 when an install or removal pending belongs to
 * another owner or destination, -2 when an extraction of no owner is pending
 * and the caller has an owner (it is not this owner's to finish or undo). */
static int recover(const char *owner, const char *target, WkwdfxWinStep on_step)
{
    WkwdfxReg entry = {NULL, WKWDFX_PENDING_NAME, NULL, 0, NULL};
    unsigned char *large = NULL;
    RegValue value;
    WkwdfxPending pending;
    WkwdfxInstallIO io;
    InstallContext context;
    char dir[WKWDFX_PATH], blocking[WKWDFX_PATH];
    enum WkwdfxInstallResult result;
    int mismatch;
    LONG rc;

    if (nt_registry()) {
        HKEY legacy;
        rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, WKWDFX_PENDING_KEY, 0, KEY_QUERY_VALUE, &legacy);
        if (rc == ERROR_SUCCESS) {
            DWORD bytes = 0;
            rc = RegQueryValueExA(legacy, entry.name, NULL, NULL, NULL, &bytes);
            RegCloseKey(legacy);
            if (rc != ERROR_FILE_NOT_FOUND) {
                printf("The legacy NT Software-hive KmdfPending is present or unreadable. "
                       "Resolve it before running WKWDFX or HOSTCTL kmdf extract.\n");
                return 0;
            }
        } else if (!missing(rc)) {
            printf("Cannot check the legacy NT Software-hive KmdfPending (error %ld).\n", rc);
            return 0;
        }
    }
    entry.key = pending_key();
    rc = query(&entry, &value, &large);

    if (rc == ERROR_SUCCESS && !value.present) {
        free(large);
        return 1;
    }
    if (rc != ERROR_SUCCESS || value.type != REG_BINARY ||
        !WkwdfxPendingDecode(&pending, WkwdfxRegBytes(&value), value.size) ||
        pending.version != (nt_registry() ? WKWDFX_PENDING_NT_VERSION : WKWDFX_PENDING_VERSION) ||
        !destination(pending.dir, dir, pending.kind >= WKWDFX_PENDING_EXTRACT) ||
        !WkwdfxEqual(pending.dir, dir)) {
        free(large);
        printf("The pending KMDF record (HKLM\\%s, %s) is not usable.\n",
               entry.key, entry.name);
        if (nt_registry())
            printf("Have an administrator reconcile the interrupted changes before clearing an "
                   "obsolete journal. See design record 0095.\n");
        return 0;
    }
    mismatch = target && !WkwdfxEqual(dir, target);
    if (pending.kind >= WKWDFX_PENDING_EXTRACT) {
        /* An extraction of no owner is recognised first, at whatever
         * destination it was begun (HOSTCTL's default is System32\\Drivers):
         * it is not an owned operation's to finish, and its journal stays. */
        if (!*owner && mismatch) {
            free(large);
            printf("The pending KMDF extraction belongs to another destination.\n");
            return 0;
        }
        if (*owner) {
            free(large);
            printf("A KMDF extraction (HOSTCTL kmdf extract) was interrupted and is pending at %s;"
                   " run HOSTCTL kmdf extract or WKWDFX with no owner to finish it.\n", dir);
            return -2;
        }
    } else {
        enum WkwdfxResult before_rc = check_ownership(&pending.before[WKWDFX_MARKER], owner, target);
        enum WkwdfxResult after_rc = check_ownership(&pending.after[WKWDFX_MARKER], owner, target);

        if (before_rc == WKWDFX_WRITE || after_rc == WKWDFX_WRITE) {
            free(large);
            printf("The pending KMDF record has an unusable ownership record.\n");
            return 0;
        }
        if (mismatch || before_rc != WKWDFX_OK || after_rc != WKWDFX_OK ||
            (*owner && !pending.before[WKWDFX_MARKER].present &&
                       !pending.after[WKWDFX_MARKER].present)) {
            free(large);
            printf("The pending KMDF transaction belongs to another owner or destination.\n");
            return -1;
        }
    }
    printf("%s an incomplete KMDF %s at %s.\n",
           pending.kind == WKWDFX_PENDING_REMOVE || pending.state == WKWDFX_PENDING_COMMITTED
           ? "Finishing" : "Undoing",
           pending.kind == WKWDFX_PENDING_REMOVE ? "removal" :
           pending.kind == WKWDFX_PENDING_INSTALL ? "installation" : "extraction", dir);
    install_io(&io, &context, dir, on_step);
    result = WkwdfxRecover(&io, &pending, blocking);
    free(context.large);
    free(large);
    if (result == WKWDFX_INSTALL_STUCK || result == WKWDFX_INSTALL_CLEANUP)
        printf("Could not recover %s at %s.\n", entry.name, blocking);
    return result == WKWDFX_INSTALL_FAILED || result == WKWDFX_INSTALL_DONE;
}

static int read_snapshot(const WkwdfxReg *entries, WkwdfxPending *pending,
                         unsigned char **large, unsigned index)
{
    return query(&entries[index], &pending->before[index],
                 index >= WKWDFX_IMAGE_REG_FIRST && index < WKWDFX_MARKER
                 ? &large[index - WKWDFX_IMAGE_REG_FIRST] : NULL) == ERROR_SUCCESS;
}

static int install_files(const char *dir, const WkwdfxPair *pair, int force,
                         unsigned long kind, const char *owner, WkwdfxWinStep on_step)
{
    WkwdfxBlob previous[WKWDFX_FILE_COUNT];
    WkwdfxReg entries[WKWDFX_REG_COUNT];
    WkwdfxPending pending;
    unsigned char *large[WKWDFX_MARKER - WKWDFX_IMAGE_REG_FIRST] = { NULL };
    WkwdfxInstallIO io;
    InstallContext context;
    WkwdfxLedger record;
    const char *record_owner;
    BY_HANDLE_FILE_INFORMATION info;
    HANDLE file;
    char paths[WKWDFX_FILE_COUNT][WKWDFX_PATH], blocking[WKWDFX_PATH];
    unsigned char digest[32];
    unsigned i;
    int ok = 0, links, standalone = kind == WKWDFX_PENDING_INSTALL;
    int nt = nt_registry(), repairing = 0;
    DWORD attrs;
    enum WkwdfxInstallResult result;

    memset(previous, 0, sizeof(previous));
    memset(&pending, 0, sizeof(pending));
    memset(&record, 0, sizeof(record));
    pending.kind = kind;
    for (i = 0; i < WkwdfxPendingFileCount(&pending); ++i) {
        if (!WkwdfxPath(paths[i], dir, WkwdfxPendingFileName(&pending, i)))
            goto done;
        WkSha256(pair->files[i].data, pair->files[i].size, pending.installed[i]);
    }
    if (kind < WKWDFX_PENDING_CAB_61) {
        WkwdfxRegistry(entries, dir, paths[1], pair, nt, pending.installed[0], pending.installed[1]);
        for (i = standalone ? 0 : WKWDFX_MARKER; i < WKWDFX_REG_COUNT; ++i)
            if (!read_snapshot(entries, &pending, large, i))
                goto done;
        if (pending.before[WKWDFX_MARKER].present) {
            if (!WkwdfxReadLedger(&pending.before[WKWDFX_MARKER], &record, &record_owner))
                goto done;
            if (!WkwdfxEqual(record.dir, dir)) {
                if (standalone) {
                    printf("A different KMDF destination is registered. Remove it first.\n");
                    goto done;
                }
                memset(&record, 0, sizeof(record));
            } else if (!WkwdfxEqual(record_owner, owner)) {
                printf("This KMDF destination is registered to another owner.\n");
                goto done;
            }
        } else if (standalone) {
            i = WkwdfxInstallRegistryConflict(entries, pending.before, nt);
            if (i != WKWDFX_MARKER) {
                printf("Existing KMDF registry value %s belongs to another installation.\n",
                       entries[i].name);
                goto done;
            }
            /* Repair a legacy NT registration from the supplied pair.
             * Existing files and backups have no protected ownership record. */
            repairing = nt && pending.before[WKWDFX_SERVICE_IMAGE].present;
        }
    }

    record.version = WKWDFX_LEDGER_VERSION;
    strcpy(record.dir, dir);
    strcpy(pending.dir, dir);
    WkSha256((const unsigned char *)DIR_MARKER, sizeof(DIR_MARKER), pending.proof);
    attrs = GetFileAttributesA(dir);
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        if (!missing(GetLastError()))
            goto done;
        pending.made_dir = record.made_dir = 1;
    } else if ((attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) !=
               FILE_ATTRIBUTE_DIRECTORY) {
        goto done;
    }

    for (i = 0; i < WkwdfxPendingFileCount(&pending); ++i) {
        attrs = pending.made_dir ? INVALID_FILE_ATTRIBUTES : GetFileAttributesA(paths[i]);
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            if (!pending.made_dir && !missing(GetLastError()))
                goto done;
            if (record.owner[i] == WKWDFX_REPLACED) {
                printf("Kept backup %s\\%s. Remove the recorded installation first.\n", dir, backupNames[i]);
                goto done;
            }
            pending.action[i] = WKWDFX_ACTION_CREATE;
            record.owner[i] = WKWDFX_CREATED;
            memcpy(record.installed[i], pending.installed[i], 32);
            continue;
        }
        if (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
            goto done;
        file = CreateFileA(paths[i], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
        if (file == INVALID_HANDLE_VALUE)
            goto done;
        links = GetFileInformationByHandle(file, &info) ? (int)info.nNumberOfLinks : -1;
        if (links < 0 || !read_handle(file, WKWDFX_MAX_IMAGE_SIZE, &previous[i])) {
            CloseHandle(file);
            goto done;
        }
        CloseHandle(file);
        WkSha256(previous[i].data, previous[i].size, digest);
        if (record.owner[i] && memcmp(record.installed[i], digest, sizeof(digest))) {
            printf("Recorded file %s has changed. Remove the recorded installation first.\n", paths[i]);
            goto done;
        }
        if (!memcmp(digest, pending.installed[i], sizeof(digest))) {
            memcpy(record.installed[i], pending.installed[i], sizeof(digest));
            printf("Already matches %s.\n", paths[i]);
            continue;
        }
        if (!standalone && record.owner[i]) {
            printf("Remove the recorded installation before replacing %s.\n", paths[i]);
            goto done;
        }
        if (repairing) {
            printf("Legacy KMDF file %s differs from the supplied pair.\n", paths[i]);
            goto done;
        }
        printf("Different hash for %s. %s\n", paths[i],
               force ? "Replacing because /FORCE was specified." : "Use /FORCE to replace it.");
        if (!force)
            goto done;
        if (links != 1) {
            printf("%s has more than one name. Not replaced.\n", paths[i]);
            goto done;
        }
        pending.action[i] = WKWDFX_ACTION_REPLACE;
        memcpy(pending.prior[i], digest, sizeof(digest));
        if (!record.owner[i]) {
            pending.new_backup[i] = 1;
            record.owner[i] = WKWDFX_REPLACED;
            memcpy(record.original[i], digest, sizeof(digest));
        }
        memcpy(record.installed[i], pending.installed[i], 32);
    }
    if (standalone) {
        for (i = 0; i < WKWDFX_REG_COUNT; ++i)
            WkwdfxRegData(&entries[i], &pending.after[i]);
        if (!WkwdfxWriteLedger(&pending.after[WKWDFX_MARKER], &record, owner))
            goto done;
    } else {
        /* Recovery must leave routing and ownership alone for extraction. */
        memcpy(pending.after, pending.before, sizeof(pending.after));
    }

    install_io(&io, &context, dir, on_step);
    result = WkwdfxInstallRun(&io, &pending, pair->files, previous, blocking);
    free(context.large);
    report_pending(result, blocking);
    ok = result == WKWDFX_INSTALL_DONE || (standalone && result == WKWDFX_INSTALL_CLEANUP);
    if (ok) {
        if (pending.made_dir)
            printf("Created %s.\n", dir);
        for (i = 0; i < WkwdfxPendingFileCount(&pending); ++i)
            if (pending.action[i])
                printf("Wrote %s.\n", paths[i]);
        if (standalone)
            for (i = 0; i < WKWDFX_REG_COUNT; ++i)
                if (entries[i].name)
                    printf("Registered %s.\n", entries[i].name);
    }

done:
    for (i = 0; i < sizeof(large) / sizeof(large[0]); ++i)
        free(large[i]);
    for (i = 0; i < WkwdfxPendingFileCount(&pending); ++i)
        if (previous[i].data)
            release_file(NULL, previous[i]);
    return ok;
}

enum WkwdfxResult WkwdfxWinInstall(const char *target, const WkwdfxPair *pair, int force,
                                   const char *owner, WkwdfxWinStep on_step)
{
    char dir[WKWDFX_PATH];
    const char *expected_dir = *owner ? dir : NULL;
    enum WkwdfxResult rc;
    int recovered;

    /* Record 0180: Microsoft's pair is not laid on Windows 95, 98 and Me. */
    if (!WkwdfxLaysPair(GetVersion())) {
        printf("%s\n", WKWDFX_9X_REFUSAL);
        return WKWDFX_USAGE;
    }
    if (strlen(owner) >= WKWDFX_OWNER_SPACE || !destination(target, dir, 0))
        return WKWDFX_WRITE;
    rc = check_live_ownership(owner, expected_dir);
    if (rc != WKWDFX_OK)
        return rc;
    recovered = recover(owner, expected_dir, on_step);
    if (recovered == -1)
        return WKWDFX_OWNERSHIP;
    if (recovered <= 0 ||
        !install_files(dir, pair, force, WKWDFX_PENDING_INSTALL, owner, on_step))
        return WKWDFX_WRITE;
    return WKWDFX_OK;
}

/* Recover the original image values only from the bytes named by KmdfFiles. */
static int recorded_image(const char *path, const unsigned char *installed, WkwdfxImage *image)
{
    WkwdfxBlob blob;
    unsigned char digest[32];
    int ok;

    if (regular_file(path) != 1 || !read_file(path, WKWDFX_MAX_IMAGE_SIZE, &blob))
        return 0;
    WkSha256(blob.data, blob.size, digest);
    ok = !memcmp(digest, installed, sizeof(digest)) && WkwdfxImageMetadata(blob, image);
    release_file(NULL, blob);
    return ok;
}

enum WkwdfxResult WkwdfxWinRemove(const char *owner, const char *target, WkwdfxWinStep on_step)
{
    char dir[WKWDFX_PATH], paths[WKWDFX_FILE_COUNT][WKWDFX_PATH];
    char proof[WKWDFX_PATH], blocking[WKWDFX_PATH], expected_dir[WKWDFX_PATH];
    const char *record_owner;
    WkwdfxPair pair;
    int known_image[WKWDFX_FILE_COUNT];
    WkwdfxReg entries[WKWDFX_REG_COUNT];
    RegValue marker, image_path;
    WkwdfxPending pending;
    unsigned char *large[WKWDFX_MARKER - WKWDFX_IMAGE_REG_FIRST] = { NULL };
    WkwdfxInstallIO io;
    InstallContext context;
    WkwdfxLedger record;
    unsigned char digest[32];
    unsigned i;
    int ok = 0, nt = nt_registry();
    int recovered;
    enum WkwdfxResult rc;
    enum WkwdfxInstallResult result;

    if (target && !destination(target, expected_dir, 0))
        return WKWDFX_WRITE;
    rc = check_live_ownership(owner, target ? expected_dir : NULL);
    if (rc != WKWDFX_OK)
        return rc;
    recovered = recover(owner, target ? expected_dir : NULL, on_step);
    if (recovered == -1)
        return WKWDFX_OWNERSHIP;
    if (recovered == 0)
        return WKWDFX_WRITE;

    WkwdfxRegistry(entries, "", "", NULL, nt, NULL, NULL);
    if (query(&entries[WKWDFX_MARKER], &marker, NULL) != ERROR_SUCCESS)
        return WKWDFX_WRITE;
    if (!marker.present) {
        if (nt) {
            LONG error = query(&entries[WKWDFX_SERVICE_IMAGE], &image_path, NULL);
            if (error == ERROR_MORE_DATA || (error == ERROR_SUCCESS && image_path.present))
                return WKWDFX_REPAIR;
            if (error != ERROR_SUCCESS) {
                printf("Could not check the NT Wdf01000 ImagePath (error %ld).\n", error);
                return WKWDFX_WRITE;
            }
        }
        printf("No KMDF installation is recorded.\n");
        return WKWDFX_OK;
    }
    /* An extraction of no owner is pending, so the journal slot is in use. */
    if (recovered == -2)
        return WKWDFX_WRITE;
    if (!WkwdfxReadLedger(&marker, &record, &record_owner) ||
        !WkwdfxEqual(record_owner, owner) ||
        (target && !WkwdfxEqual(record.dir, expected_dir)) ||
        !destination(record.dir, dir, 0) ||
        !WkwdfxEqual(record.dir, dir) || !WkwdfxPath(proof, dir, DIR_MARKER))
        return WKWDFX_WRITE;

    for (i = 0; i < WKWDFX_FILE_COUNT; ++i)
        if (!WkwdfxPath(paths[i], dir, WkwdfxFiles[i]))
            return WKWDFX_WRITE;
    memset(&pending, 0, sizeof(pending));
    strcpy(pending.dir, dir);
    WkSha256((const unsigned char *)DIR_MARKER, sizeof(DIR_MARKER), pending.proof);
    if (record.made_dir && regular_file(proof) == 1) {
        if (io_digest(NULL, proof, digest) != 1)
            return WKWDFX_WRITE;
        pending.made_dir = !memcmp(digest, pending.proof, sizeof(digest));
    }
    memcpy(pending.action, record.owner, sizeof(pending.action));
    memcpy(pending.installed, record.installed, sizeof(pending.installed));
    memcpy(pending.prior, record.original, sizeof(pending.prior));

    memset(&pair, 0, sizeof(pair));
    for (i = 0; i < WKWDFX_FILE_COUNT; ++i)
        known_image[i] = !nt && recorded_image(paths[i], record.installed[i], &pair.images[i]);
    WkwdfxRegistry(entries, dir, paths[1], &pair, nt,
                   record.version == WKWDFX_LEDGER_VERSION ? record.installed[0] : NULL,
                   record.version == WKWDFX_LEDGER_VERSION ? record.installed[1] : NULL);
    for (i = 0; i < WKWDFX_MARKER; ++i)
        if (!read_snapshot(entries, &pending, large, i))
            goto done;
    WkwdfxRemoveRegistry(entries, &pending, known_image);
    pending.before[WKWDFX_MARKER] = marker;

    install_io(&io, &context, dir, on_step);
    result = WkwdfxRemoveRun(&io, &pending, blocking);
    free(context.large);
    report_pending(result, blocking);
    if (result == WKWDFX_REMOVE_REFUSED)
        printf("Removal refused for %s. Restore the installed or original file, "
               "or delete the file by hand, then retry WKWDFX remove.\n", blocking);
    else if (result == WKWDFX_REMOVE_BAD_BACKUP)
        printf("Removal requires a verified original backup at %s. "
               "Restore the original backup, then retry WKWDFX remove.\n", blocking);
    else if (result == WKWDFX_REMOVE_READ_ERROR)
        printf("Cannot read %s while checking KMDF removal. "
               "Resolve the read error, then retry WKWDFX remove.\n", blocking);
    if (result == WKWDFX_INSTALL_DONE) {
        for (i = 0; i < WKWDFX_FILE_COUNT; ++i)
            if (record.owner[i] == WKWDFX_CREATED && pending.action[i] == WKWDFX_ACTION_NONE)
                printf("Kept changed file %s. WKWDFX no longer owns it.\n", paths[i]);
        for (i = 0; i < WKWDFX_MARKER; ++i)
            if (pending.after[i].present)
                printf("Kept changed registry value %s.\n", entries[i].name);
        printf("Removed the recorded KMDF installation at %s.\n", dir);
        ok = 1;
    }
done:
    for (i = 0; i < sizeof(large) / sizeof(large[0]); ++i)
        free(large[i]);
    return ok ? WKWDFX_OK : WKWDFX_WRITE;
}

/* retire9x (record 0180, section 3.1): the Win32 side of WkwdfxRetire9x. */
static int retire_load_pending(void *context, WkwdfxPending *out)
{
    InstallContext *c = context;
    WkwdfxReg entry = {WKWDFX_PENDING_KEY, WKWDFX_PENDING_NAME, NULL, 0, NULL};
    RegValue value;

    free(c->pending_data);
    c->pending_data = NULL;
    if (query(&entry, &value, &c->pending_data) != ERROR_SUCCESS)
        return -1;
    if (!value.present)
        return 0;
    /* Decoding borrows the record's large snapshots from pending_data. */
    return value.type == REG_BINARY && value.large_data &&
           WkwdfxPendingDecode(out, value.large_data, value.size) &&
           out->version == WKWDFX_PENDING_VERSION ? 1 : -1;
}

static int retire_snapshot(void *context, unsigned index, WkwdfxRegValue *out)
{
    InstallContext *c = context;
    LONG rc;

    free(c->snap[index]);
    c->snap[index] = NULL;
    rc = query(&c->entries[index], out,
               index >= WKWDFX_IMAGE_REG_FIRST && index < WKWDFX_MARKER ? &c->snap[index] : NULL);
    return rc == ERROR_SUCCESS || long_service_row(&c->entries[index], index, rc, out);
}

static int retire_list(void *context, const char *dir, WkwdfxMember visit, void *arg)
{
    char pattern[WKWDFX_PATH], path[WKWDFX_PATH];
    WIN32_FIND_DATAA data;
    HANDLE find;
    DWORD error;

    (void)context;
    if (!WkwdfxPath(pattern, dir, "*.*"))
        return 0;
    find = FindFirstFileA(pattern, &data);
    if (find == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        /* A folder the removal pruned lists as empty. */
        return missing(error) && GetFileAttributesA(dir) == INVALID_FILE_ATTRIBUTES &&
               missing(GetLastError());
    }
    do {
        if (!strcmp(data.cFileName, ".") || !strcmp(data.cFileName, ".."))
            continue;
        if (!WkwdfxPath(path, dir, data.cFileName))
            strcpy(path, data.cFileName);
        visit(arg, path);
    } while (FindNextFileA(find, &data));
    error = GetLastError();
    FindClose(find);
    return error == ERROR_NO_MORE_FILES;
}

static int retire_locked(void *context)
{
    int seen = sharing_seen;

    (void)context;
    sharing_seen = 0;
    return seen;
}

static int retire_image(void *context, const char *path, const unsigned char *digest,
                        WkwdfxImage *out)
{
    (void)context;
    return recorded_image(path, digest, out);
}

static int retire_key_state(void *context, const char *name)
{
    char sub[WKWDFX_PATH];
    DWORD size = sizeof(sub);
    HKEY key;
    LONG rc;

    (void)context;
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, name, 0, KEY_READ, &key);
    if (rc != ERROR_SUCCESS)
        return missing(rc) ? 0 : -1;
    rc = RegEnumKeyA(key, 0, sub, sizeof(sub));
    if (rc == ERROR_NO_MORE_ITEMS)
        rc = RegEnumValueA(key, 0, sub, &size, NULL, NULL, NULL, NULL);
    RegCloseKey(key);
    return rc == ERROR_NO_MORE_ITEMS ? 1 : rc == ERROR_SUCCESS || rc == ERROR_MORE_DATA ? 2 : -1;
}

static int retire_drop_key(void *context, const char *name)
{
    char parent[WKWDFX_PATH], *cut;
    HKEY key;
    LONG rc;

    (void)context;
    if (strlen(name) >= sizeof(parent))
        return 0;
    strcpy(parent, name);
    cut = strrchr(parent, '\\');
    if (!cut)
        return 0;
    *cut = '\0';
    /* A flush needs KEY_QUERY_VALUE, which KEY_WRITE does not give. */
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, parent, 0, KEY_WRITE | KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return 0;
    rc = RegDeleteKeyA(key, cut + 1);
    if (rc == ERROR_SUCCESS)
        WkRegFlushKey(key);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

static void retire_note(void *context, const char *what, const char *name)
{
    (void)context;
    if (name)
        printf("%s %s\n", what, name);
    else
        printf("%s\n", what);
}

enum WkwdfxResult WkwdfxWinRetire9x(const char *target, WkwdfxWinStep on_step)
{
    static const unsigned char marker[] = WKWDFX_DIR_MARKER;
    static const WkwdfxReg location = {WKWDFX_PENDING_KEY, "InstallLocation", NULL, 0, NULL};
    char dir[WKWDFX_PATH], folder[WKWDFX_PATH], full[WKWDFX_PATH];
    const char *leaf;
    RegValue value;
    int kit;
    unsigned char proof[32];
    WkwdfxInstallIO io;
    InstallContext context;
    WkwdfxRetireIO retire;
    enum WkwdfxResult rc;
    unsigned i;

    if (nt_registry()) {
        printf("WKWDFX retire9x is for Windows 95, 98 and Me only.\n");
        return WKWDFX_USAGE;
    }
    leaf = destination(target, dir, 0) ? strrchr(dir, '\\') : NULL;
    if (!leaf || !WkwdfxEqual(leaf + 1, "WKWDF")) {
        printf("WKWDFX retire9x needs the kit's WKWDF folder: %s\n", target);
        return WKWDFX_USAGE;
    }
    /* The kit Setup or the uninstaller runs for, and no other's folder. Both
     * are compared in the full form of the names on the drive, as InstallLocation
     * may hold a short one. */
    kit = query(&location, &value, NULL) == ERROR_SUCCESS ? WkwdfxRetireKit(&value, folder) : -1;
    if (kit < 0 || (kit && !destination(folder, full, 0))) {
        printf("The kit's recorded folder cannot be read. Nothing was changed.\n");
        return WKWDFX_WRITE;
    }
    if (kit && !WkwdfxEqual(full, dir)) {
        printf("The folder is not the installed kit's WKWDF folder. Nothing was changed: %s\n", dir);
        return WKWDFX_OWNERSHIP;
    }
    WkSha256(marker, sizeof(marker), proof);
    install_io(&io, &context, dir, on_step);
    io.service_group = 1;
    context.retire = 1;
    retire.io = &io;
    retire.proof = proof;
    retire.load_pending = retire_load_pending;
    retire.snapshot = retire_snapshot;
    retire.list_dir = retire_list;
    retire.locked = retire_locked;
    retire.image = retire_image;
    retire.note = retire_note;
    retire.key_state = retire_key_state;
    retire.drop_key = retire_drop_key;
    sharing_seen = 0;
    printf("Retiring Microsoft's KMDF files in %s.\n", dir);
    rc = WkwdfxRetire9x(&retire, dir);
    free(context.large);
    free(context.pending_data);
    for (i = 0; i < WKWDFX_REG_COUNT; ++i)
        free(context.snap[i]);
    printf("WKWDFX retire9x exit code %d.\n", (int)rc);
    return rc;
}

HANDLE WkwdfxWinLock(void)
{
    HANDLE mutex;
    DWORD wait;

    mutex = CreateMutexA(NULL, FALSE, WK_WDF_WRITER_MUTEX);
    if (!mutex) {
        printf("Could not open the KMDF operation lock.\n");
        return NULL;
    }
    wait = WaitForSingleObject(mutex, INFINITE);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        printf("Could not acquire the KMDF operation lock.\n");
        CloseHandle(mutex);
        return NULL;
    }

    return mutex;
}

/* Registration is separate. Code 3 means the 1.11 update cabinet is laid. */
static int extract_files(const char *source, const char *dir, int force)
{
    Cabinet cab;
    WkwdfxIO io = {NULL, read_input, release_file, cabinet};
    WkwdfxPair pair;
    WkwdfxBlob image, inner;
    const char *name;
    char path[WKWDFX_PATH];
    DWORD attrs;
    int rc, folder;

    memset(&cab, 0, sizeof(cab));
    io.context = &cab;
    attrs = GetFileAttributesA(source);
    folder = WkwdfxPlainDirectory(attrs);
    if (WkwdfxReparseSource(attrs)) {
        printf("Source is a reparse point: %s\n", source);
        return WKWDFX_SOURCE;
    }
    printf("Reading %s.\n", source);
    rc = WkwdfxReadPair(&io, source, folder, &pair);
    if (rc == WKWDFX_OK) {
        printf("Verified native x86 PE32 drivers with matching file version %u.%u.%u.%u.\n",
               pair.version.major, pair.version.minor, pair.version.build, pair.version.revision);
        rc = install_files(dir, &pair, force, WKWDFX_PENDING_EXTRACT, "", NULL) ? 0 : 2;
        WkwdfxFreePair(&io, &pair);
    } else {
        rc = 1;
        if (!folder && read_file(source, WKWDFX_MAX_IMAGE_SIZE, &image)) {
            if (WkwdfxUpdateCabinet(&io, image, &name, &inner)) {
                rc = 2;
                if (!WkwdfxPath(path, dir, name)) {
                    printf("The extraction path in %s is too long.\n", dir);
                } else {
                    unsigned long kind = WkwdfxEqual(name, WkwdfxCabinetNames[0])
                                         ? WKWDFX_PENDING_CAB_61 : WKWDFX_PENDING_CAB_60;

                    memset(&pair, 0, sizeof(pair));
                    pair.files[0] = inner;
                    if (install_files(dir, &pair, force, kind, "", NULL)) {
                        rc = 3;
                        printf("KMDF 1.11's servicing cabinet is written to %s.\n"
                               "It holds the two files only as patches; no framework file is laid.\n"
                               "Use the folder form with the two finished files, wdfldr.sys and\n"
                               "wdf01000.sys, from a Windows 7 or later system.\n", path);
                    }
                }
                release_file(NULL, inner);
            }
            release_file(NULL, image);
        }
        if (rc == 1)
            printf("Expected two native x86 PE32 drivers with matching file versions. "
                   "Unpack wdfldr.sys and wdf01000.sys yourself and use the folder form "
                   "(cabinet.dll is needed to open a coinstaller).\n");
    }
    if (cab.module)
        FreeLibrary(cab.module);
    return rc;
}

int WkwdfxWinExtract(const char *source, const char *target, int force)
{
    HANDLE mutex;
    char dir[WKWDFX_PATH];
    int rc = 2;

    /* Record 0180: refused on Windows 95, 98 and Me before anything is read
     * or written, recovery included. */
    if (!WkwdfxLaysPair(GetVersion())) {
        printf("%s\n", WKWDFX_9X_REFUSAL);
        return WKWDFX_USAGE;
    }
    mutex = WkwdfxWinLock();
    if (!mutex)
        return rc;
    if (recover("", NULL, NULL) == 1) {
        if (destination(target, dir, 1))
            rc = extract_files(source, dir, force);
        else
            printf("Could not use the extraction directory %s.\n", target);
    }
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return rc;
}
