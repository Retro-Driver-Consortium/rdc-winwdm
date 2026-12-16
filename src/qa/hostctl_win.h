/* Win32 registry and file operations for HOSTCTL.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HOSTCTL_WIN_H
#define HOSTCTL_WIN_H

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

static int adoptionQueryValue(HKEY key, const char *name, HcValue *v)
{
    DWORD size = sizeof(v->data), type = 0;
    LONG r;
    v->size = 0;
    if (!key) return 0;
    r = RegQueryValueEx(key, name, NULL, &type, v->data, &size);
    if (r == ERROR_FILE_NOT_FOUND) return 0;
    if (r != ERROR_SUCCESS) return -1;
    v->type = type; v->size = size;
    return 1;
}

static int adoptionSetValue(HKEY key, const char *name, const HcValue *v)
{
    LONG r;
    if (v->present && v->size > sizeof(v->data)) return 0;
    r = v->present ? RegSetValueEx(key, name, 0, v->type,
                                       v->data, v->size)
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

/* The caller frees the buffer. */
static unsigned char *readWholeFile(const char *path, unsigned long *length)
{
    HANDLE file = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    unsigned char *data;
    if (file == INVALID_HANDLE_VALUE) return NULL;
    data = readWholeHandle(file, length);
    CloseHandle(file);
    return data;
}

static int adoptionStubExists(void *context, const char *path)
{
    DWORD attributes;
    (void)context;
    attributes = GetFileAttributes(path);
    if (attributes == 0xFFFFFFFF) {
        DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 0 : -1;
    }
    return !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}
#endif
