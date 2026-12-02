/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QRV_VECTORS_H
#define WINWDM_QRV_VECTORS_H

#include <ntddk.h>

/* Windows 2000 DDK inc/ddk/ntddk.h lines 1079-1146 (callback, table,
 * flags and query) and 1192-1200 (roots). Look up the same declarations
 * by symbol in the NT 4.0 DDK's inc/ntddk.h. The vectors record native
 * behavior, including cases outside the documented contract. */
#ifdef _MSC_VER
#define QRV_TEXT(s) L##s
#else
#define QRV_TEXT(s) u##s
#endif

typedef NTSTATUS (NTAPI *QRV_QUERY)(ULONG, PCWSTR, PRTL_QUERY_REGISTRY_TABLE,
    PVOID, PVOID);

typedef struct {
    QRV_QUERY Query;
    VOID (*Sink)(PVOID, ULONG, const char *);
    NTSTATUS (*Create)(PCWSTR, PHANDLE, PULONG);
    NTSTATUS (*Open)(PCWSTR, PHANDLE);
    NTSTATUS (*Set)(HANDLE, PCWSTR, ULONG, const VOID *, ULONG);
    NTSTATUS (*Enumerate)(HANDLE, ULONG, KEY_VALUE_BASIC_INFORMATION *, ULONG);
    NTSTATUS (*Delete)(HANDLE);
    NTSTATUS (*Close)(HANDLE);
    VOID (*Free)(PVOID);
    /* The guest adapter reports a caught exception separately from a return. */
    NTSTATUS (*Exception)(VOID);
    /* Optional: a vector the caller will not run (NT 3.51's system routine
     * takes a blue screen on some where NT 4.0 faults catchably). */
    BOOLEAN (*Skip)(ULONG id);
} QRV_OPS;

#define QRV_WDMKIT QRV_TEXT("\\Registry\\Machine\\Software\\WdmKit")
#define QRV_PARENT QRV_TEXT("\\Registry\\Machine\\Software\\WdmKit\\QrvProbe")
#define QRV_BASE QRV_TEXT("\\Registry\\Machine\\Software\\WdmKit\\QrvProbe\\Run")
#define QRV_CHILD QRV_TEXT("\\Registry\\Machine\\Software\\WdmKit\\QrvProbe\\Run\\Child")
#define QRV_MISSING QRV_TEXT("\\Registry\\Machine\\Software\\WdmKit\\QrvProbe\\Run\\Missing")
#define QRV_ENTRIES 5
#define QRV_CAPTURE 16
#define QRV_LINE 240
#define QRV_DIRECT_BYTES 64
#define QRV_STRING_SLOTS 4

typedef struct {
    PCWSTR Name;
    ULONG Type, Bytes;
    const VOID *Data;
} QRV_VALUE;

static const ULONG qrvWord = 0x12345678UL, qrvChildWord = 0x87654321UL;
static const UCHAR qrvBlob[] = { 0xa1, 0xb2, 0xc3, 0xd4, 0xe5, 0xf6 };
static const WCHAR qrvSz[] = QRV_TEXT("hello");
static const WCHAR qrvMulti[] = QRV_TEXT("one\0two\0");
static const WCHAR qrvEmptyMulti[] = QRV_TEXT("\0");
static const WCHAR qrvRoot[] = QRV_TEXT("%SystemRoot%");
static const WCHAR qrvUnknown[] = QRV_TEXT("a%NOSUCHVAR%b");
static const WCHAR qrvUnmatched[] = QRV_TEXT("a%QRVA");
static const WCHAR qrvPercents[] = QRV_TEXT("a%%b");
static const WCHAR qrvAdjacent[] = QRV_TEXT("%qrva%%SystemRoot%");
/* QRV_BASE without its leading backslash. */
static const WCHAR qrvNoSlash[] = QRV_TEXT("Registry\\Machine\\Software\\WdmKit\\QrvProbe\\Run");
static const WCHAR qrvEnv[] = QRV_TEXT("QRVA=alpha\0SystemRoot=X:\\QRV\0");

/* REG_LINK and REG_RESOURCE_LIST values from the 2000 DDK ntddk.h,
 * lines 8068-8070. These are ordinary values in an ordinary key. */
#define QRV_REG_LINK 6
#define QRV_REG_RESOURCE_LIST 8

#define QRV_VALUE_OF(name, type, data) { QRV_TEXT(name), type, sizeof(data), &(data) }
static const QRV_VALUE qrvValues[] = {
    QRV_VALUE_OF("Word", REG_DWORD, qrvWord),
    { QRV_TEXT("Byte1"), REG_BINARY, 1, qrvBlob },
    { QRV_TEXT("Byte2"), REG_BINARY, 2, qrvBlob },
    { QRV_TEXT("Byte3"), REG_BINARY, 3, qrvBlob },
    { QRV_TEXT("Zero"), REG_BINARY, 0, qrvBlob },
    QRV_VALUE_OF("Blob", REG_BINARY, qrvBlob),
    QRV_VALUE_OF("Sz", REG_SZ, qrvSz),
    { QRV_TEXT("BareSz"), REG_SZ, sizeof(qrvSz) - sizeof(WCHAR), qrvSz },
    { QRV_TEXT("OddSz"), REG_SZ, sizeof(qrvSz) - 1, qrvSz },
    QRV_VALUE_OF("Multi", REG_MULTI_SZ, qrvMulti),
    QRV_VALUE_OF("EmptyMulti", REG_MULTI_SZ, qrvEmptyMulti),
    QRV_VALUE_OF("Root", REG_EXPAND_SZ, qrvRoot),
    QRV_VALUE_OF("Unknown", REG_EXPAND_SZ, qrvUnknown),
    QRV_VALUE_OF("Unmatched", REG_EXPAND_SZ, qrvUnmatched),
    QRV_VALUE_OF("Percents", REG_EXPAND_SZ, qrvPercents),
    QRV_VALUE_OF("Adjacent", REG_EXPAND_SZ, qrvAdjacent),
    QRV_VALUE_OF("Link", QRV_REG_LINK, qrvSz),
    QRV_VALUE_OF("None", REG_NONE, qrvBlob),
    QRV_VALUE_OF("Resource", QRV_REG_RESOURCE_LIST, qrvBlob),
    { QRV_TEXT("ShortWord1"), REG_DWORD, 1, qrvBlob },
    { QRV_TEXT("ShortWord2"), REG_DWORD, 2, qrvBlob },
    { QRV_TEXT("ShortWord3"), REG_DWORD, 3, qrvBlob },
    { QRV_TEXT("ZeroWord"), REG_DWORD, 0, qrvBlob }
};
static const QRV_VALUE qrvEnumValues[] = {
    QRV_VALUE_OF("Word", REG_DWORD, qrvWord),
    QRV_VALUE_OF("", REG_SZ, qrvSz),
    QRV_VALUE_OF("Last", REG_BINARY, qrvBlob)
};
static const QRV_VALUE qrvChildValue = QRV_VALUE_OF("Word", REG_DWORD, qrvChildWord);
#undef QRV_VALUE_OF

typedef enum { QrvEmpty, QrvOne, QrvEnum, QrvNamed } QRV_SETUP;
typedef enum { QrvNoRoutine, QrvCall, QrvFail, QrvInfo, QrvReenter } QRV_ACTION;
typedef enum {
    QrvNoOutput, QrvRaw, QrvPositive, QrvNegative, QrvSmall,
    QrvString, QrvStringSmall, QrvStringAlloc
} QRV_OUTPUT;

typedef struct {
    PCWSTR Name;
    ULONG Flags;
    QRV_ACTION Action;
    QRV_OUTPUT Output;
    ULONG DefaultType;
    const VOID *DefaultData;
    ULONG DefaultLength;
} QRV_STEP;

typedef struct {
    ULONG Id;
    QRV_SETUP Setup;
    ULONG Relative;
    PCWSTR Path;
    const WCHAR *Environment;
    BOOLEAN NullTable;
    BOOLEAN PostState;
    QRV_STEP Steps[QRV_ENTRIES];
} QRV_VECTOR;

#define QRV_ABS RTL_REGISTRY_ABSOLUTE
#define QRV_REQUIRED RTL_QUERY_REGISTRY_REQUIRED
#define QRV_SUB RTL_QUERY_REGISTRY_SUBKEY
#define QRV_TOP RTL_QUERY_REGISTRY_TOPKEY
#define QRV_NOVALUE RTL_QUERY_REGISTRY_NOVALUE
#define QRV_NOEXP RTL_QUERY_REGISTRY_NOEXPAND
#define QRV_DIR RTL_QUERY_REGISTRY_DIRECT
#define QRV_DEL RTL_QUERY_REGISTRY_DELETE
#define QRV_STEP_OF(name, flags, action, output) \
    { name, flags, action, output, REG_NONE, NULL, 0 }
#define QRV_CALL(name, flags) QRV_STEP_OF(QRV_TEXT(name), flags, QrvCall, QrvNoOutput)
#define QRV_ENUM(flags) QRV_STEP_OF(NULL, flags, QrvCall, QrvNoOutput)
#define QRV_SELECT(name, flags) QRV_STEP_OF(QRV_TEXT(name), flags, QrvNoRoutine, QrvNoOutput)
#define QRV_SIMPLE(id, name, flags, env) \
    { id, QrvNamed, QRV_ABS, QRV_BASE, env, FALSE, FALSE, { QRV_CALL(name, flags) } }
#define QRV_DEFAULT(id, type, data, bytes, flags, env) \
    { id, QrvEmpty, QRV_ABS, QRV_BASE, env, FALSE, FALSE, \
        { { QRV_TEXT("Missing"), flags, QrvCall, QrvNoOutput, type, data, bytes } } }
#define QRV_DIRECT(id, name, output, flags, env) \
    { id, QrvNamed, QRV_ABS, QRV_BASE, env, FALSE, FALSE, \
        { QRV_STEP_OF(QRV_TEXT(name), QRV_DIR | (flags), QrvNoRoutine, output) } }
#define QRV_RELATIVE(id, relative, path) \
    { id, QrvEmpty, relative, path, NULL, FALSE, FALSE, { QRV_ENUM(QRV_NOVALUE) } }

static const QRV_VECTOR qrvVectors[] = {
    { 1, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE, { QRV_ENUM(0) } },
    { 2, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE, { QRV_ENUM(QRV_NOVALUE) } },
    { 3, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_CALL("Word", 0), QRV_SELECT("Child", QRV_SUB), QRV_CALL("Word", 0),
          QRV_CALL("Word", QRV_TOP), QRV_CALL("", 0) } },
    { 4, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_SELECT("Child", QRV_SUB | QRV_REQUIRED), QRV_CALL("Word", QRV_REQUIRED) } },
    { 5, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_CALL("Missing", QRV_REQUIRED), QRV_CALL("Word", 0) } },
    { 6, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_SELECT("Missing", QRV_SUB | QRV_REQUIRED), QRV_CALL("Word", QRV_TOP) } },
    { 7, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_SELECT("Missing", QRV_SUB), QRV_CALL("Word", 0), QRV_CALL("Word", QRV_TOP) } },
    QRV_DEFAULT(8, REG_DWORD, &qrvWord, sizeof(qrvWord), QRV_REQUIRED, NULL),
    { 9, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE, { QRV_CALL("wOrD", QRV_REQUIRED) } },
    { 10, QrvEnum, RTL_REGISTRY_HANDLE, QRV_BASE, NULL, FALSE, FALSE, { QRV_CALL("Word", 0) } },
    { 11, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, TRUE,
        { QRV_CALL("Word", QRV_DEL), QRV_ENUM(0) } },
    { 12, QrvEnum, RTL_REGISTRY_HANDLE, QRV_BASE, NULL, FALSE, TRUE,
        { QRV_ENUM(QRV_DEL) } },
    { 13, QrvEnum, RTL_REGISTRY_HANDLE, QRV_BASE, NULL, FALSE, TRUE,
        { QRV_STEP_OF(QRV_TEXT("Word"), QRV_DEL, QrvFail, QrvNoOutput), QRV_CALL("Last", 0) } },
    { 14, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_CALL("Word", 0), QRV_CALL("Last", 0) } },
    { 15, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_CALL("Word", 0), QRV_STEP_OF(QRV_TEXT("Last"), 0, QrvFail, QrvNoOutput) } },
    { 16, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_CALL("Word", 0), QRV_STEP_OF(QRV_TEXT("Last"), 0, QrvInfo, QrvNoOutput) } },
    { 17, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_STEP_OF(QRV_TEXT("Word"), 0, QrvReenter, QrvNoOutput), QRV_CALL("Last", 0) } },
    { 18, QrvOne, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_SELECT("Word", 0), QRV_CALL("Word", 0) } },
    { 19, QrvOne, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_STEP_OF(NULL, QRV_DIR, QrvNoRoutine, QrvRaw), QRV_CALL("Word", 0) } },
    { 20, QrvOne, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_STEP_OF(NULL, QRV_DIR, QrvCall, QrvRaw), QRV_CALL("Word", 0) } },
    { 21, QrvOne, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE, { { 0 } } },
    { 22, QrvEmpty, QRV_ABS, QRV_MISSING, NULL, FALSE, FALSE, { QRV_ENUM(0) } },
    { 23, QrvEmpty, QRV_ABS | RTL_REGISTRY_OPTIONAL, QRV_MISSING,
        NULL, FALSE, FALSE, { QRV_ENUM(0), QRV_ENUM(QRV_NOVALUE) } },
    QRV_RELATIVE(24, QRV_ABS, qrvNoSlash),
    QRV_RELATIVE(25, RTL_REGISTRY_SERVICES, QRV_TEXT("")),
    QRV_RELATIVE(26, RTL_REGISTRY_CONTROL, QRV_TEXT("")),
    QRV_RELATIVE(27, RTL_REGISTRY_WINDOWS_NT, QRV_TEXT("")),
    QRV_RELATIVE(28, RTL_REGISTRY_DEVICEMAP, QRV_TEXT("")),
    QRV_RELATIVE(29, RTL_REGISTRY_USER, QRV_TEXT("")),
    QRV_RELATIVE(30, 6, QRV_BASE),
    QRV_RELATIVE(31, QRV_ABS, NULL),
    QRV_RELATIVE(32, RTL_REGISTRY_SERVICES, NULL),
    QRV_RELATIVE(33, QRV_ABS | RTL_REGISTRY_OPTIONAL, QRV_BASE),
    { 34, QrvEnum, RTL_REGISTRY_HANDLE, QRV_BASE, NULL, FALSE, TRUE,
        { QRV_STEP_OF(QRV_TEXT("Word"), QRV_DIR | QRV_DEL, QrvNoRoutine, QrvRaw),
          QRV_CALL("Last", 0) } },
    { 35, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, TRUE, { QRV_ENUM(QRV_DEL) } },
    { 36, QrvEnum, RTL_REGISTRY_HANDLE, QRV_BASE, NULL, FALSE, TRUE,
        { QRV_CALL("Word", QRV_DEL), QRV_CALL("Word", QRV_REQUIRED) } },
    { 37, QrvEnum, RTL_REGISTRY_HANDLE, QRV_BASE, NULL, FALSE, TRUE,
        { QRV_ENUM(QRV_DEL | QRV_NOVALUE) } },
    { 38, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_SELECT("Child", QRV_SUB), QRV_ENUM(0), QRV_ENUM(QRV_TOP) } },
    { 39, QrvEnum, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_STEP_OF(QRV_TEXT("Word"), QRV_DIR, QrvFail, QrvRaw) } },
    { 40, QrvEmpty, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE, { QRV_ENUM(QRV_REQUIRED) } },
    { 41, QrvOne, QRV_ABS, QRV_BASE, NULL, FALSE, FALSE,
        { QRV_CALL("Word", QRV_NOVALUE) } },
    QRV_RELATIVE(42, RTL_REGISTRY_SERVICES, QRV_TEXT("EventLog")),
    QRV_RELATIVE(43, RTL_REGISTRY_CONTROL, QRV_TEXT("Session Manager")),
    { 44, QrvEmpty, QRV_ABS | RTL_REGISTRY_OPTIONAL, QRV_MISSING, NULL, FALSE, FALSE,
        { { QRV_TEXT("Missing"), 0, QrvCall, QrvNoOutput, REG_DWORD, &qrvWord, sizeof(qrvWord) } } },
    QRV_DEFAULT(45, REG_NONE, qrvBlob, 0, 0, NULL),
    QRV_DEFAULT(46, REG_NONE, qrvBlob, sizeof(qrvBlob), 0, NULL),
    QRV_DEFAULT(47, REG_NONE, NULL, 0, 0, NULL),
    QRV_DEFAULT(48, REG_SZ, qrvSz, 0, 0, NULL),
    QRV_DEFAULT(49, REG_SZ, qrvSz, sizeof(qrvSz), 0, NULL),
    QRV_DEFAULT(50, REG_SZ, NULL, 0, 0, NULL),
    QRV_DEFAULT(51, REG_EXPAND_SZ, qrvRoot, 0, 0, qrvEnv),
    QRV_DEFAULT(52, REG_EXPAND_SZ, qrvRoot, sizeof(qrvRoot), 0, qrvEnv),
    QRV_DEFAULT(53, REG_EXPAND_SZ, NULL, 0, 0, qrvEnv),
    QRV_DEFAULT(54, REG_MULTI_SZ, qrvMulti, 0, 0, NULL),
    QRV_DEFAULT(55, REG_MULTI_SZ, qrvMulti, sizeof(qrvMulti), 0, NULL),
    QRV_DEFAULT(56, REG_MULTI_SZ, NULL, 0, 0, NULL),
    QRV_DEFAULT(57, REG_DWORD, &qrvWord, 0, 0, NULL),
    QRV_DEFAULT(58, REG_DWORD, &qrvWord, sizeof(qrvWord), 0, NULL),
    QRV_DEFAULT(59, REG_DWORD, NULL, 0, 0, NULL),
    QRV_DEFAULT(60, REG_BINARY, qrvBlob, 0, 0, NULL),
    QRV_DEFAULT(61, REG_BINARY, qrvBlob, sizeof(qrvBlob), 0, NULL),
    QRV_DEFAULT(62, REG_BINARY, NULL, 0, 0, NULL),
    QRV_SIMPLE(63, "Multi", 0, NULL),
    QRV_SIMPLE(64, "Multi", QRV_NOEXP, NULL),
    QRV_SIMPLE(65, "EmptyMulti", 0, NULL),
    QRV_SIMPLE(66, "EmptyMulti", QRV_NOEXP, NULL),
    QRV_SIMPLE(67, "Sz", 0, NULL),
    QRV_SIMPLE(68, "BareSz", 0, NULL),
    QRV_SIMPLE(69, "OddSz", 0, NULL),
    QRV_SIMPLE(70, "Root", QRV_NOEXP, qrvEnv),
    QRV_SIMPLE(71, "Link", 0, NULL),
    QRV_SIMPLE(72, "None", 0, NULL),
    QRV_SIMPLE(73, "Resource", 0, NULL),
    QRV_SIMPLE(74, "Root", 0, NULL),
    QRV_SIMPLE(75, "Root", 0, qrvEnv),
    QRV_SIMPLE(76, "Unknown", 0, NULL),
    QRV_SIMPLE(77, "Unknown", 0, qrvEnv),
    QRV_SIMPLE(78, "Unmatched", 0, NULL),
    QRV_SIMPLE(79, "Unmatched", 0, qrvEnv),
    QRV_SIMPLE(80, "Percents", 0, NULL),
    QRV_SIMPLE(81, "Percents", 0, qrvEnv),
    QRV_SIMPLE(82, "Adjacent", 0, NULL),
    QRV_SIMPLE(83, "Adjacent", 0, qrvEnv),
    QRV_DIRECT(84, "Word", QrvRaw, 0, NULL),
    QRV_DIRECT(85, "Byte1", QrvRaw, 0, NULL),
    QRV_DIRECT(86, "Byte2", QrvRaw, 0, NULL),
    QRV_DIRECT(87, "Byte3", QrvRaw, 0, NULL),
    QRV_DIRECT(88, "Zero", QrvRaw, 0, NULL),
    QRV_DIRECT(89, "ShortWord1", QrvRaw, 0, NULL),
    QRV_DIRECT(90, "ShortWord2", QrvRaw, 0, NULL),
    QRV_DIRECT(91, "ShortWord3", QrvRaw, 0, NULL),
    QRV_DIRECT(92, "ZeroWord", QrvRaw, 0, NULL),
    QRV_DIRECT(93, "Blob", QrvPositive, 0, NULL),
    QRV_DIRECT(94, "Blob", QrvNegative, 0, NULL),
    QRV_DIRECT(95, "Blob", QrvSmall, 0, NULL),
    QRV_DIRECT(96, "Link", QrvPositive, 0, NULL),
    QRV_DIRECT(97, "Link", QrvNegative, 0, NULL),
    QRV_DIRECT(98, "Link", QrvSmall, 0, NULL),
    QRV_DIRECT(99, "None", QrvPositive, 0, NULL),
    QRV_DIRECT(100, "None", QrvNegative, 0, NULL),
    QRV_DIRECT(101, "None", QrvSmall, 0, NULL),
    QRV_DIRECT(102, "Resource", QrvPositive, 0, NULL),
    QRV_DIRECT(103, "Resource", QrvNegative, 0, NULL),
    QRV_DIRECT(104, "Resource", QrvSmall, 0, NULL),
    QRV_DIRECT(105, "Sz", QrvString, 0, NULL),
    QRV_DIRECT(106, "Sz", QrvStringSmall, 0, NULL),
    QRV_DIRECT(107, "Sz", QrvStringAlloc, 0, NULL),
    QRV_DIRECT(108, "BareSz", QrvString, 0, NULL),
    QRV_DIRECT(109, "BareSz", QrvStringSmall, 0, NULL),
    QRV_DIRECT(110, "BareSz", QrvStringAlloc, 0, NULL),
    QRV_DIRECT(111, "OddSz", QrvString, 0, NULL),
    QRV_DIRECT(112, "OddSz", QrvStringSmall, 0, NULL),
    QRV_DIRECT(113, "OddSz", QrvStringAlloc, 0, NULL),
    QRV_DIRECT(114, "Multi", QrvString, 0, NULL),
    QRV_DIRECT(115, "Multi", QrvStringSmall, 0, NULL),
    QRV_DIRECT(116, "Multi", QrvStringAlloc, 0, NULL),
    QRV_DIRECT(117, "EmptyMulti", QrvString, 0, NULL),
    QRV_DIRECT(118, "EmptyMulti", QrvStringSmall, 0, NULL),
    QRV_DIRECT(119, "EmptyMulti", QrvStringAlloc, 0, NULL),
    QRV_DIRECT(120, "Root", QrvString, 0, qrvEnv),
    QRV_DIRECT(121, "Root", QrvStringSmall, 0, qrvEnv),
    QRV_DIRECT(122, "Root", QrvStringAlloc, 0, qrvEnv),
    QRV_DIRECT(123, "Multi", QrvString, QRV_NOEXP, NULL),
    QRV_DIRECT(124, "EmptyMulti", QrvString, QRV_NOEXP, NULL),
    QRV_DIRECT(125, "Root", QrvString, QRV_NOEXP, qrvEnv),
    QRV_DIRECT(126, "Root", QrvString, 0, NULL),
    QRV_DIRECT(127, "Adjacent", QrvString, 0, qrvEnv),
    QRV_DIRECT(128, "Unknown", QrvString, 0, qrvEnv),
    { 129, QrvEmpty, QRV_ABS, QRV_BASE, NULL, TRUE, FALSE, { { 0 } } }
};

#define QRV_VECTOR_COUNT ((ULONG)(sizeof(qrvVectors) / sizeof(qrvVectors[0])))

#define QRV_MALFORMED ((NTSTATUS)0xc0e10001L)
#define QRV_CALLBACK_FAILURE ((NTSTATUS)0xc0e10002L)
#define QRV_CALLBACK_INFO ((NTSTATUS)0x40e10003L)

typedef struct {
    HANDLE Keys[4];
    BOOLEAN Owned[4];
    HANDLE QueryKey;
} QRV_FIXTURE;

static VOID qrvFill(PVOID buffer, UCHAR byte, ULONG size)
{
    PUCHAR p = buffer;
    while (size--) *p++ = byte;
}

static BOOLEAN qrvSameName(PCWSTR a, PCWSTR b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static NTSTATUS qrvCreate(const QRV_OPS *ops, QRV_FIXTURE *fixture, ULONG slot,
    PCWSTR path, BOOLEAN exclusive)
{
    ULONG disposition;
    NTSTATUS status = ops->Create(path, &fixture->Keys[slot], &disposition);
    if (!NT_SUCCESS(status)) return status;
    fixture->Owned[slot] = disposition == REG_CREATED_NEW_KEY;
    return exclusive && !fixture->Owned[slot] ? (NTSTATUS)0xc0000035L /* STATUS_OBJECT_NAME_COLLISION */
        : STATUS_SUCCESS;
}

static VOID qrvRemember(NTSTATUS *result, NTSTATUS status)
{
    if (NT_SUCCESS(*result) && !NT_SUCCESS(status)) *result = status;
}

static NTSTATUS qrvTeardown(const QRV_OPS *ops, QRV_FIXTURE *fixture)
{
    NTSTATUS status = STATUS_SUCCESS;
    ULONG i = sizeof(fixture->Keys) / sizeof(fixture->Keys[0]);
    if (fixture->QueryKey) qrvRemember(&status, ops->Close(fixture->QueryKey));
    while (i--) {
        if (!fixture->Keys[i]) continue;
        if (fixture->Owned[i]) qrvRemember(&status, ops->Delete(fixture->Keys[i]));
        qrvRemember(&status, ops->Close(fixture->Keys[i]));
    }
    return status;
}

static NTSTATUS qrvSet(const QRV_OPS *ops, HANDLE key, const QRV_VALUE *value)
{
    return ops->Set(key, value->Name, value->Type, value->Data, value->Bytes);
}

static NTSTATUS qrvSetup(const QRV_OPS *ops, const QRV_VECTOR *vector, QRV_FIXTURE *fixture)
{
    ULONG i;
    NTSTATUS status;
    qrvFill(fixture, 0, sizeof(*fixture));
    status = qrvCreate(ops, fixture, 0, QRV_WDMKIT, FALSE);
    if (!NT_SUCCESS(status)) return status;
    status = qrvCreate(ops, fixture, 1, QRV_PARENT, FALSE);
    if (!NT_SUCCESS(status)) return status;
    status = qrvCreate(ops, fixture, 2, QRV_BASE, TRUE);
    if (!NT_SUCCESS(status)) return status;

    switch (vector->Setup) {
    case QrvEmpty:
        break;
    case QrvOne:
        status = qrvSet(ops, fixture->Keys[2], &qrvValues[0]);
        break;
    case QrvEnum:
        status = qrvCreate(ops, fixture, 3, QRV_CHILD, TRUE);
        if (!NT_SUCCESS(status)) return status;
        status = qrvSet(ops, fixture->Keys[3], &qrvChildValue);
        for (i = 0; NT_SUCCESS(status) && i < sizeof(qrvEnumValues) / sizeof(qrvEnumValues[0]); ++i)
            status = qrvSet(ops, fixture->Keys[2], &qrvEnumValues[i]);
        break;
    case QrvNamed:
        for (i = 0; i < sizeof(qrvValues) / sizeof(qrvValues[0]); ++i) {
            if (qrvSameName(vector->Steps[0].Name, qrvValues[i].Name)) {
                status = qrvSet(ops, fixture->Keys[2], &qrvValues[i]);
                break;
            }
        }
        if (i == sizeof(qrvValues) / sizeof(qrvValues[0])) return QRV_MALFORMED;
        break;
    }
    if (!NT_SUCCESS(status)) return status;
    if (vector->Relative & RTL_REGISTRY_HANDLE)
        return ops->Open(vector->Path, &fixture->QueryKey);
    return STATUS_SUCCESS;
}

typedef struct {
    RTL_QUERY_REGISTRY_TABLE Table[QRV_ENTRIES + 1];
    struct {
        LONG Raw[QRV_DIRECT_BYTES / sizeof(LONG)];
        UNICODE_STRING Text[QRV_STRING_SLOTS];
        WCHAR Buffer[QRV_STRING_SLOTS][QRV_DIRECT_BYTES / sizeof(WCHAR)];
    } Output[QRV_ENTRIES];
    const QRV_OPS *Ops;
    const QRV_VECTOR *Vector;
    ULONG Lines;
    BOOLEAN Overflow, InNested;
    UCHAR Tokens[QRV_ENTRIES + 1];
    char Callbacks[QRV_CAPTURE][QRV_LINE];
} QRV_WORK;

static char *qrvAppend(char *p, const char *s)
{
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

static char *qrvNumber(char *p, ULONG value)
{
    char digits[10];
    ULONG n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (n) *p++ = digits[--n];
    *p = 0;
    return p;
}

static char *qrvStatus(char *p, NTSTATUS status)
{
    static const char hex[] = "0123456789abcdef";
    ULONG shift = 32;
    while (shift) {
        shift -= 4;
        *p++ = hex[((ULONG)status >> shift) & 15];
    }
    *p = 0;
    return p;
}

static char *qrvBytes(char *p, const VOID *data, ULONG count, ULONG limit)
{
    static const char hex[] = "0123456789abcdef";
    const UCHAR *bytes = data;
    ULONG i;
    if (!bytes) return qrvAppend(p, "-");
    if (count > limit) count = limit;
    for (i = 0; i < count; ++i) {
        *p++ = hex[bytes[i] >> 4];
        *p++ = hex[bytes[i] & 15];
    }
    *p = 0;
    return p;
}

static char *qrvName(char *p, PCWSTR name, ULONG count)
{
    ULONG i;
    if (!name) return qrvAppend(p, "<null>");
    if (!count || !*name) return qrvAppend(p, "<empty>");
    for (i = 0; i < count && i < 32 && name[i]; ++i)
        *p++ = name[i] > 32 && name[i] < 127 ? (char)name[i] : '?';
    *p = 0;
    return p;
}

static NTSTATUS NTAPI qrvCallback(PWSTR name, ULONG type, PVOID data, ULONG bytes,
    PVOID context, PVOID entry)
{
    QRV_WORK *work = context;
    ULONG index;
    char *p;
    NTSTATUS status;
    RTL_QUERY_REGISTRY_TABLE nested[2];
    if (!work) return QRV_MALFORMED;
    if (work->Lines == QRV_CAPTURE) {
        work->Overflow = TRUE;
        return QRV_MALFORMED;
    }
    for (index = 0; index <= QRV_ENTRIES && entry != &work->Tokens[index]; ++index) {}
    p = qrvNumber(qrvAppend(work->Callbacks[work->Lines], "C "), work->Vector->Id);
    p = qrvNumber(qrvAppend(p, " "), work->Lines++);
    p = qrvName(qrvAppend(p, " name="), name, 32);
    p = qrvNumber(qrvAppend(p, " type="), type);
    p = qrvNumber(qrvAppend(p, " len="), bytes);
    p = qrvBytes(qrvAppend(p, " data="), data, bytes, 32);
    p = qrvNumber(qrvAppend(p, " ctx="), work->InNested ? 1 : 0);
    p = qrvAppend(p, " ent=");
    if (index > QRV_ENTRIES) qrvAppend(p, entry ? "other" : "null");
    else qrvNumber(p, index);
    if (index >= QRV_ENTRIES) return STATUS_SUCCESS;
    switch (work->Vector->Steps[index].Action) {
    case QrvFail:
        return QRV_CALLBACK_FAILURE;
    case QrvInfo:
        return QRV_CALLBACK_INFO;
    case QrvReenter:
        if (work->InNested) return QRV_MALFORMED;
        qrvFill(nested, 0, sizeof(nested));
        nested[0].Name = QRV_TEXT("Last");
        nested[0].QueryRoutine = qrvCallback;
        nested[0].EntryContext = &work->Tokens[QRV_ENTRIES];
        work->InNested = TRUE;
        status = work->Ops->Query(QRV_ABS, QRV_BASE, nested, work, NULL);
        work->InNested = FALSE;
        return status;
    default:
        return STATUS_SUCCESS;
    }
}

static VOID qrvPrepare(QRV_WORK *work, const QRV_VECTOR *vector)
{
    ULONG i, j;
    qrvFill(work->Table, 0, sizeof(work->Table));
    qrvFill(work->Output, 0, sizeof(work->Output));
    work->Lines = 0;
    work->Overflow = FALSE;
    work->InNested = FALSE;
    work->Vector = vector;
    for (i = 0; i < QRV_ENTRIES; ++i) {
        const QRV_STEP *step = &vector->Steps[i];
        RTL_QUERY_REGISTRY_TABLE *entry = &work->Table[i];
        QRV_OUTPUT output = step->Output;
        entry->Name = (PWSTR)step->Name;
        entry->Flags = step->Flags;
        entry->DefaultType = step->DefaultType;
        entry->DefaultData = (PVOID)step->DefaultData;
        entry->DefaultLength = step->DefaultLength;
        if (step->Action != QrvNoRoutine) {
            entry->QueryRoutine = qrvCallback;
            entry->EntryContext = &work->Tokens[i];
        }
        if (output >= QrvString) {
            entry->EntryContext = work->Output[i].Text;
            if (output == QrvStringAlloc) continue;
            for (j = 0; j < QRV_STRING_SLOTS; ++j) {
                UNICODE_STRING *s = &work->Output[i].Text[j];
                s->Buffer = work->Output[i].Buffer[j];
                s->MaximumLength = output == QrvStringSmall ? sizeof(WCHAR) : QRV_DIRECT_BYTES;
                qrvFill(s->Buffer, 0xa5, QRV_DIRECT_BYTES);
            }
        } else if (output != QrvNoOutput) {
            entry->EntryContext = work->Output[i].Raw;
            qrvFill(entry->EntryContext, 0xa5, QRV_DIRECT_BYTES);
            if (output == QrvPositive) work->Output[i].Raw[0] = QRV_DIRECT_BYTES;
            if (output == QrvNegative) work->Output[i].Raw[0] = -QRV_DIRECT_BYTES;
            if (output == QrvSmall) work->Output[i].Raw[0] = sizeof(LONG);
        }
    }
}

static VOID qrvEmitDirect(QRV_WORK *work, PVOID sink, ULONG i)
{
    char line[QRV_LINE], *p;
    ULONG j, id = work->Vector->Id;
    QRV_OUTPUT output = work->Vector->Steps[i].Output;
    const QRV_OPS *ops = work->Ops;
    if (output == QrvNoOutput) return;
    p = qrvNumber(qrvAppend(line, "D "), id);
    p = qrvNumber(qrvAppend(p, " "), i);
    if (output < QrvString) {
        qrvBytes(qrvAppend(p, " "), work->Output[i].Raw, QRV_DIRECT_BYTES, QRV_DIRECT_BYTES);
        ops->Sink(sink, id, line);
        return;
    }

    /* MULTI_SZ implementations may advance EntryContext through an array. */
    for (j = 0; j < QRV_STRING_SLOTS; ++j) {
        UNICODE_STRING *s = &work->Output[i].Text[j];
        BOOLEAN callerBuffer = s->Buffer == work->Output[i].Buffer[j];
        BOOLEAN allocated = output == QrvStringAlloc && s->Buffer != NULL;
        ULONG initial = output == QrvStringSmall ? sizeof(WCHAR) : QRV_DIRECT_BYTES;
        char *end;
        if (j && !s->Length && (output == QrvStringAlloc ? !s->Buffer : callerBuffer &&
                s->MaximumLength == initial && work->Output[i].Buffer[j][0] == 0xa5a5))
            continue;
        end = qrvNumber(qrvAppend(p, " slot="), j);
        end = qrvNumber(qrvAppend(end, " len="), s->Length);
        end = qrvNumber(qrvAppend(end, " max="), s->MaximumLength);
        end = qrvAppend(end, " buf=");
        end = qrvAppend(end, callerBuffer ? "caller" : allocated ? "allocated" : s->Buffer ? "other" : "null");
        if (callerBuffer || allocated) {
            ULONG bytes = s->MaximumLength;
            if (allocated) {
                /* Bytes past the logical string and terminator may be uninitialized. */
                bytes = (ULONG)s->Length + sizeof(WCHAR);
                if (bytes > s->MaximumLength) bytes = s->MaximumLength;
            }
            qrvBytes(qrvAppend(end, " data="), s->Buffer, bytes, QRV_DIRECT_BYTES);
        }
        ops->Sink(sink, id, line);
        if (allocated) ops->Free(s->Buffer);
    }
}

static NTSTATUS qrvPostState(const QRV_OPS *ops, HANDLE key, PVOID sink, ULONG id)
{
    char line[QRV_LINE], *p;
    ULONG i;
    union {
        KEY_VALUE_BASIC_INFORMATION Info;
        UCHAR Buffer[128];
    } value;
    NTSTATUS status;
    p = qrvAppend(qrvNumber(qrvAppend(line, "P "), id), " left=");
    for (i = 0; i < sizeof(qrvEnumValues) / sizeof(qrvEnumValues[0]) + 1; ++i) {
        status = ops->Enumerate(key, i, &value.Info, sizeof(value));
        if (status == STATUS_NO_MORE_ENTRIES) {
            if (!i) qrvAppend(p, "-");
            ops->Sink(sink, id, line);
            return STATUS_SUCCESS;
        }
        if (!NT_SUCCESS(status)) return status;
        if (i) p = qrvAppend(p, ",");
        p = qrvName(p, value.Info.Name, value.Info.NameLength / sizeof(WCHAR));
    }
    return QRV_MALFORMED;
}

static VOID qrvLogStatus(const QRV_OPS *ops, PVOID sink, ULONG id, const char *prefix,
    NTSTATUS status, NTSTATUS exception)
{
    char line[QRV_LINE], *p;
    p = qrvStatus(qrvAppend(qrvNumber(qrvAppend(line, prefix), id), " st="), status);
    if (exception) qrvStatus(qrvAppend(p, " exception="), exception);
    ops->Sink(sink, id, line);
}

/* The returned status describes the harness. Query statuses are observations. */
static NTSTATUS qrvRun(const QRV_OPS *ops, PVOID sink, QRV_WORK *work, PULONG completed)
{
    ULONG i, j, id;
    NTSTATUS status, exception, cleanup, result = STATUS_SUCCESS;
    QRV_FIXTURE fixture;
    *completed = 0;
    work->Ops = ops;
    for (i = 0; i < QRV_VECTOR_COUNT; ++i) {
        const QRV_VECTOR *vector = &qrvVectors[i];
        id = vector->Id;
        if (ops->Skip && ops->Skip(id)) continue;
        status = qrvSetup(ops, vector, &fixture);
        if (NT_SUCCESS(status)) {
            PCWSTR path = fixture.QueryKey ? (PCWSTR)fixture.QueryKey : vector->Path;
            qrvPrepare(work, vector);
            status = ops->Query(vector->Relative, path, vector->NullTable ? NULL : work->Table,
                work, (PVOID)vector->Environment);
            exception = ops->Exception ? ops->Exception() : STATUS_SUCCESS;
            qrvLogStatus(ops, sink, id, "V", status, exception);
            for (j = 0; j < work->Lines; ++j) ops->Sink(sink, id, work->Callbacks[j]);
            for (j = 0; j < QRV_ENTRIES; ++j) qrvEmitDirect(work, sink, j);
            status = work->Overflow ? QRV_MALFORMED : STATUS_SUCCESS;
            if (vector->PostState)
                qrvRemember(&status, qrvPostState(ops, fixture.Keys[2], sink, id));
            if (NT_SUCCESS(status)) ++*completed;
            else qrvLogStatus(ops, sink, id, "E post ", status, STATUS_SUCCESS);
        } else {
            qrvLogStatus(ops, sink, id, "E setup ", status, STATUS_SUCCESS);
        }
        cleanup = qrvTeardown(ops, &fixture);
        if (!NT_SUCCESS(cleanup)) {
            qrvLogStatus(ops, sink, id, "E cleanup ", cleanup, STATUS_SUCCESS);
            return cleanup;
        }
        qrvRemember(&result, status);
    }
    return result;
}

#endif
