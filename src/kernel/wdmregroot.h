/* The current user's registry root for RTL_REGISTRY_USER (record 0040,
 * 4.6). Pure and shared, so the host test holds both contexts: on the VMM
 * the one user's hive is .Default; on the host .Default is the system
 * process's, and a logged-on user's is \Registry\User\<SID>.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_REG_ROOT_H
#define WK_REG_ROOT_H
static NTSTATUS regUserRootText(BOOLEAN systemProcess, PCWSTR sid, PSTR buffer, ULONG chars)
{
    static const char def[] = "\\Registry\\User\\.Default";
    static const char pre[] = "\\Registry\\User\\";
    ULONG n = 0, i;
    if (systemProcess || !sid || !sid[0]) {
        if (chars < sizeof(def)) return STATUS_NAME_TOO_LONG;
        for (i = 0; def[i]; ++i) buffer[n++] = def[i];
    } else {
        /* Bound before each write, so a short buffer is refused, not run over. */
        for (i = 0; pre[i]; ++i) {
            if (n + 1 >= chars) return STATUS_NAME_TOO_LONG;
            buffer[n++] = pre[i];
        }
        for (i = 0; sid[i]; ++i) {
            if (n + 1 >= chars) return STATUS_NAME_TOO_LONG;
            buffer[n++] = (CHAR)sid[i];
        }
    }
    buffer[n] = 0;
    return STATUS_SUCCESS;
}
/* RTL_REGISTRY_USER's root: the current user's hive, .Default only for the
 * system process. A logged-on user's SID is read from the process's token
 * the way the native Rtl names read it; on a kernel that does not give the
 * SID, .Default is used with the log's line. The hooks are the system names
 * the host binds (record 0040, 4.6); a NULL Query or Convert hook is the
 * export's absence. */
typedef struct {
    BOOLEAN (*IsSystem)(void);
    PVOID (*Reference)(void);
    NTSTATUS (*Query)(PVOID token, PVOID *user);
    NTSTATUS (*Convert)(PUNICODE_STRING text, PVOID sid);
    PVOID (*UserSid)(PVOID user);
    void (*FreeUser)(PVOID user);
    void (*Release)(PVOID token);
    void (*FreeText)(PUNICODE_STRING text);
    void (*Log)(const char *text);
} WK_USER_ROOT_OPS;
static __inline NTSTATUS regUserRootResolve(const WK_USER_ROOT_OPS *ops, PSTR buffer, ULONG chars)
{
    BOOLEAN system = ops->IsSystem();
    UNICODE_STRING text = { 0, 0, NULL };
    PVOID token = NULL, user = NULL;
    PWSTR sid = NULL;
    NTSTATUS status;
    if (!system) {
        token = ops->Reference();
        if (token && ops->Query && ops->Convert &&
            NT_SUCCESS(ops->Query(token, &user)) && user &&
            NT_SUCCESS(ops->Convert(&text, ops->UserSid(user))))
            sid = text.Buffer;
        /* SeQueryInformationToken's answer is the caller's pool. */
        if (user) ops->FreeUser(user);
        if (token) ops->Release(token);
        if (!sid) ops->Log("host: the current user's registry hive is not readable; using .Default\n");
    }
    status = regUserRootText(system, sid, buffer, chars);
    if (text.Buffer) ops->FreeText(&text);
    return status;
}
#endif
