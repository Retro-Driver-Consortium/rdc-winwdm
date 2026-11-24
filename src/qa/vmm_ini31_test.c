/* Host test of the Windows 3.x platform's settings (src/kernel/vxd_ini31.c,
 * design record 0009, section 3.4): Entry lines into keys and values, the
 * registry functions over them, a write kept in memory, everything freed by
 * the reset. malloc stands in for the pool.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_ini31.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static long outstanding;
static int refuse;                     /* the next allocations to refuse */
static long allocations, failAt;       /* failAt: the allocation number to refuse, 0 none */
PVOID WkPoolAllocate(SIZE_T bytes)
{
    PVOID p;
    if (refuse) { --refuse; return NULL; }
    if (failAt && ++allocations == failAt) return NULL;
    p = calloc(1, bytes ? bytes : 1);
    if (p) ++outstanding;
    return p;
}
VOID WkPoolFree(PVOID address) { if (address) { --outstanding; free(address); } }

#define HKLM WK_HKEY_LOCAL_MACHINE

/* Get_Profile_String then Get_Next_Profile_String until the carry: a stand-in
 * that gives the section's Entry values in order, as the platform reads them. */
static const char *section[] = {
    "Enum\\PCI\\VEN_1234&DEV_11E8\\000800\\Driver=sz:WDMQA\\0000",
    "Enum\\PCI\\VEN_1234&DEV_11E8\\000800\\SoftwareKey=sz:System\\CurrentControlSet\\Services\\Class\\WDMQA\\0000",
    "System\\CurrentControlSet\\Services\\Class\\WDMQA\\0000\\NTMPDriver=sz:WKEDU.SYS",
    "System\\CurrentControlSet\\Services\\Class\\WDMQA\\0000\\Ports=dword:3f8",
    "System\\CurrentControlSet\\Services\\Class\\WDMQA\\0000\\Table=binary:01,02 0a FF",
    "System\\CurrentControlSet\\Services\\Class\\WDMQA\\0000\\Note=sz:a=b:c",
    "System\\CurrentControlSet\\Services\\Class\\WDMQA\\0000\\Ports=DWORD:2F8",
    "Top=sz:root value",
    "Enum\\Root\\=sz:default",
};
static const char *bad[] = {
    "no equals sign",
    "Enum\\X\\Name=sz",                /* no colon */
    "Enum\\X\\Name=word:12",           /* no such type */
    "Enum\\X\\Name=dword:",            /* no digits */
    "Enum\\X\\Name=dword:123456789",   /* nine digits */
    "Enum\\X\\Name=dword:12g",
    "Enum\\X\\Name=binary:1",          /* half a byte */
    "Enum\\X\\Name=binary:zz",
};

static ULONG dwordOf(WK_HKEY key, const char *name)
{
    ULONG type = 0, value = 0, bytes = sizeof(value);
    if (WkIni31RegQueryValue(key, name, &type, &value, &bytes) != WK_ERROR_SUCCESS || type != WK_INI31_TYPE_DWORD || bytes != 4)
        return 0xFFFFFFFFUL;
    return value;
}

int main(void)
{
    WK_HKEY soft = 0, hard = 0, enumKey = 0, k = 0;
    char text[300];
    UCHAR bin[8];
    ULONG type, bytes, i, chars;
    LONG r;

    for (i = 0; i < sizeof(section) / sizeof(section[0]); ++i) CHECK(WkIni31AddLine(section[i]));
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) CHECK(!WkIni31AddLine(bad[i]));
    CHECK(WkIni31RegOpenKey(HKLM, "Enum\\X", &k) == WK_ERROR_FILE_NOT_FOUND && k == 0);

    /* The keys the manager reads (record 0009, section 3.4). */
    CHECK(WkIni31RegOpenKey(HKLM, "enum\\pci\\ven_1234&dev_11e8\\000800", &hard) == WK_ERROR_SUCCESS);
    bytes = sizeof(text);
    CHECK(WkIni31RegQueryValue(hard, "Driver", &type, text, &bytes) == WK_ERROR_SUCCESS);
    CHECK(type == WK_INI31_TYPE_SZ && !strcmp(text, "WDMQA\\0000") && bytes == strlen("WDMQA\\0000") + 1);
    CHECK(WkIni31RegOpenKey(HKLM, "System\\CurrentControlSet\\Services\\Class\\WDMQA\\0000", &soft) == WK_ERROR_SUCCESS);
    bytes = sizeof(text);
    CHECK(WkIni31RegQueryValue(soft, "NTMPDriver", &type, text, &bytes) == WK_ERROR_SUCCESS && !strcmp(text, "WKEDU.SYS"));
    CHECK(dwordOf(soft, "Ports") == 0x2F8);   /* the later line wins */
    bytes = sizeof(bin);
    CHECK(WkIni31RegQueryValue(soft, "table", &type, bin, &bytes) == WK_ERROR_SUCCESS);
    CHECK(type == WK_INI31_TYPE_BINARY && bytes == 4 && bin[0] == 1 && bin[1] == 2 && bin[2] == 0x0A && bin[3] == 0xFF);
    bytes = sizeof(text);
    CHECK(WkIni31RegQueryValue(soft, "Note", &type, text, &bytes) == WK_ERROR_SUCCESS && !strcmp(text, "a=b:c"));
    bytes = sizeof(text);
    CHECK(WkIni31RegQueryValue(HKLM, "Top", &type, text, &bytes) == WK_ERROR_SUCCESS && !strcmp(text, "root value"));
    CHECK(WkIni31RegOpenKey(HKLM, "Enum\\Root", &k) == WK_ERROR_SUCCESS);
    bytes = sizeof(text);
    CHECK(WkIni31RegQueryValue(k, "", &type, text, &bytes) == WK_ERROR_SUCCESS && !strcmp(text, "default"));
    bytes = sizeof(text);
    CHECK(WkIni31RegQueryValue(k, NULL, &type, text, &bytes) == WK_ERROR_SUCCESS && !strcmp(text, "default"));
    CHECK(WkIni31RegCloseKey(k) == WK_ERROR_SUCCESS);
    CHECK(WkIni31RegCloseKey(k) != WK_ERROR_SUCCESS);   /* closed twice */
    CHECK(WkIni31RegQueryValue(k, "", &type, text, &bytes) != WK_ERROR_SUCCESS);

    /* Sizes: asked for, too small, missing. */
    bytes = 0;
    CHECK(WkIni31RegQueryValue(soft, "NTMPDriver", &type, NULL, &bytes) == WK_ERROR_SUCCESS && bytes == 10);
    bytes = 4;
    CHECK(WkIni31RegQueryValue(soft, "NTMPDriver", &type, text, &bytes) == WK_ERROR_MORE_DATA && bytes == 10);
    CHECK(WkIni31RegQueryValue(soft, "Missing", &type, text, &bytes) == WK_ERROR_FILE_NOT_FOUND);

    /* Enumeration keeps the order of the lines. */
    CHECK(WkIni31RegEnumKey(HKLM, 0, text, sizeof(text)) == WK_ERROR_SUCCESS && !strcmp(text, "Enum"));
    CHECK(WkIni31RegEnumKey(HKLM, 1, text, sizeof(text)) == WK_ERROR_SUCCESS && !strcmp(text, "System"));
    CHECK(WkIni31RegEnumKey(HKLM, 2, text, sizeof(text)) == WK_ERROR_NO_MORE_ITEMS);
    CHECK(WkIni31RegEnumKey(HKLM, 0, text, 4) == WK_ERROR_MORE_DATA);
    chars = sizeof(text); bytes = sizeof(bin) - 4; type = 0;
    CHECK(WkIni31RegEnumValue(soft, 0, text, &chars, &type, bin, &bytes) == WK_ERROR_MORE_DATA);
    chars = sizeof(text); bytes = sizeof(text);
    {
        char data[300];
        CHECK(WkIni31RegEnumValue(soft, 0, text, &chars, &type, data, &bytes) == WK_ERROR_SUCCESS);
        CHECK(!strcmp(text, "NTMPDriver") && chars == 10 && !strcmp(data, "WKEDU.SYS"));
        chars = sizeof(text); bytes = sizeof(data);
        CHECK(WkIni31RegEnumValue(soft, 1, text, &chars, &type, data, &bytes) == WK_ERROR_SUCCESS && !strcmp(text, "Ports"));
        chars = 3; bytes = sizeof(data);
        CHECK(WkIni31RegEnumValue(soft, 2, text, &chars, &type, data, &bytes) == WK_ERROR_MORE_DATA && chars == 6);
        chars = sizeof(text); bytes = sizeof(data);
        CHECK(WkIni31RegEnumValue(soft, 4, text, &chars, &type, data, &bytes) == WK_ERROR_NO_MORE_ITEMS);
    }

    /* A hosted driver's write: kept in memory, read back, deleted. */
    {
        ULONG v = 0x1234;
        CHECK(WkIni31RegSetValue(soft, "Written", WK_INI31_TYPE_DWORD, &v, 4) == WK_ERROR_SUCCESS);
        CHECK(dwordOf(soft, "WRITTEN") == 0x1234);
        CHECK(WkIni31RegSetValue(soft, "Empty", WK_INI31_TYPE_BINARY, NULL, 0) == WK_ERROR_SUCCESS);
        bytes = 0;
        CHECK(WkIni31RegQueryValue(soft, "Empty", &type, NULL, &bytes) == WK_ERROR_SUCCESS && bytes == 0);
        CHECK(WkIni31RegSetValue(soft, "Bad", WK_INI31_TYPE_BINARY, NULL, 4) != WK_ERROR_SUCCESS);
        CHECK(WkIni31RegDeleteValue(soft, "written") == WK_ERROR_SUCCESS);
        CHECK(WkIni31RegDeleteValue(soft, "written") == WK_ERROR_FILE_NOT_FOUND);
    }

    /* Keys made and deleted; a handle into a deleted key no longer works. */
    CHECK(WkIni31RegCreateKey(HKLM, "Enum\\Root\\New\\Deeper", &k) == WK_ERROR_SUCCESS);
    CHECK(WkIni31RegOpenKey(HKLM, "Enum\\Root\\New", &enumKey) == WK_ERROR_SUCCESS);
    CHECK(WkIni31RegDeleteKey(HKLM, "Enum\\Root\\New") == WK_ERROR_SUCCESS);
    CHECK(WkIni31RegQueryValue(k, "", &type, text, &bytes) != WK_ERROR_SUCCESS);
    CHECK(WkIni31RegQueryValue(enumKey, "", &type, text, &bytes) != WK_ERROR_SUCCESS);
    CHECK(WkIni31RegOpenKey(HKLM, "Enum\\Root\\New\\Deeper", &k) == WK_ERROR_FILE_NOT_FOUND);
    CHECK(WkIni31RegDeleteKey(HKLM, "Enum\\Root\\New") == WK_ERROR_FILE_NOT_FOUND);
    CHECK(WkIni31RegDeleteKey(HKLM, "") != WK_ERROR_SUCCESS);

    /* Out of memory: nothing half made. */
    refuse = 1;
    CHECK(!WkIni31AddLine("Enum\\Mem\\Value=sz:x"));
    CHECK(WkIni31RegOpenKey(HKLM, "Enum\\Mem", &k) == WK_ERROR_FILE_NOT_FOUND);
    refuse = 1;
    r = WkIni31RegCreateKey(HKLM, "Enum\\Mem2", &k);
    CHECK(r != WK_ERROR_SUCCESS && r != WK_ERROR_FILE_NOT_FOUND);
    refuse = 0;

    /* Every allocation of a line refused in turn: a new path with a binary
     * value, and the replacement of a value; nothing is left of a refused line
     * and an existing value keeps its data. */
    {
        static const char *lines[] = {
            "Enum\\Fail\\A\\B\\Data=binary:0102030405",
            "System\\CurrentControlSet\\Services\\Class\\WDMQA\\0000\\NTMPDriver=sz:OTHER.SYS",
        };
        int which;
        for (which = 0; which < 2; ++which) {
            long n, before;
            for (n = 1; n < 20; ++n) {
                before = outstanding;
                allocations = 0; failAt = n;
                if (WkIni31AddLine(lines[which])) { failAt = 0; break; }
                failAt = 0;
                CHECK(outstanding == before);
                if (which == 0) CHECK(WkIni31RegOpenKey(HKLM, "Enum\\Fail", &k) == WK_ERROR_FILE_NOT_FOUND);
                bytes = sizeof(text);
                CHECK(WkIni31RegQueryValue(soft, "NTMPDriver", &type, text, &bytes) == WK_ERROR_SUCCESS && !strcmp(text, "WKEDU.SYS"));
            }
            CHECK(n > 1 && n < 20);    /* some allocation was refused, and then all were made */
        }
        CHECK(WkIni31RegOpenKey(HKLM, "Enum\\Fail\\A\\B", &k) == WK_ERROR_SUCCESS);
        bytes = sizeof(bin);
        CHECK(WkIni31RegQueryValue(k, "Data", &type, bin, &bytes) == WK_ERROR_SUCCESS && bytes == 5 && bin[4] == 5);
        CHECK(WkIni31RegCloseKey(k) == WK_ERROR_SUCCESS);
        CHECK(WkIni31AddLine("System\\CurrentControlSet\\Services\\Class\\WDMQA\\0000\\NTMPDriver=sz:WKEDU.SYS"));
    }

    /* Binary values longer than 64 bytes, and names at the length limit. */
    {
        char line[700], name[300];
        UCHAR big[80];
        strcpy(line, "Enum\\Big\\Value=binary:");
        for (i = 0; i < 65; ++i) sprintf(line + strlen(line), "%02x", (unsigned)(i + 1));
        CHECK(WkIni31AddLine(line));
        CHECK(WkIni31RegOpenKey(HKLM, "Enum\\Big", &k) == WK_ERROR_SUCCESS);
        bytes = sizeof(big);
        CHECK(WkIni31RegQueryValue(k, "Value", &type, big, &bytes) == WK_ERROR_SUCCESS && bytes == 65 && big[64] == 65);
        CHECK(WkIni31RegCloseKey(k) == WK_ERROR_SUCCESS);
        memset(name, 'n', 255); name[255] = 0;
        sprintf(line, "Enum\\%s\\%s=sz:x", name, name);
        CHECK(WkIni31AddLine(line));          /* 255 characters: taken */
        memset(name, 'm', 256); name[256] = 0;
        sprintf(line, "Enum\\%s\\v=sz:x", name);
        CHECK(!WkIni31AddLine(line));         /* 256: refused, nothing made */
        sprintf(line, "Enum\\Short\\%s=sz:x", name);
        CHECK(!WkIni31AddLine(line));
        CHECK(WkIni31RegOpenKey(HKLM, "Enum\\Short", &k) == WK_ERROR_FILE_NOT_FOUND);
    }

    /* Exact-fit and short buffers: the bytes past the size are not written. */
    memset(text, '#', sizeof(text));
    bytes = 10;
    CHECK(WkIni31RegQueryValue(soft, "NTMPDriver", &type, text, &bytes) == WK_ERROR_SUCCESS && bytes == 10 && text[10] == '#');
    memset(text, '#', sizeof(text));
    bytes = 9;
    CHECK(WkIni31RegQueryValue(soft, "NTMPDriver", &type, text, &bytes) == WK_ERROR_MORE_DATA && bytes == 10 && text[0] == '#');

    /* A handle into a deleted key keeps its number until it is closed: a new
     * key opened meanwhile gets another number, and the old one stays invalid. */
    {
        WK_HKEY old = 0, fresh = 0;
        CHECK(WkIni31RegCreateKey(HKLM, "Enum\\Gone", &old) == WK_ERROR_SUCCESS);
        CHECK(WkIni31RegDeleteKey(HKLM, "Enum\\Gone") == WK_ERROR_SUCCESS);
        CHECK(WkIni31RegCreateKey(HKLM, "Enum\\Fresh", &fresh) == WK_ERROR_SUCCESS && fresh != old);
        CHECK(WkIni31RegSetValue(old, "x", WK_INI31_TYPE_DWORD, &bytes, 4) != WK_ERROR_SUCCESS);
        CHECK(WkIni31RegCloseKey(old) == WK_ERROR_SUCCESS);
        CHECK(WkIni31RegCloseKey(old) != WK_ERROR_SUCCESS);
        CHECK(WkIni31RegSetValue(fresh, "x", WK_INI31_TYPE_DWORD, &bytes, 4) == WK_ERROR_SUCCESS);
        CHECK(WkIni31RegCloseKey(fresh) == WK_ERROR_SUCCESS);
    }

    /* A handle that was never given, and the predefined keys. */
    CHECK(WkIni31RegQueryValue(0x1234, "x", &type, text, &bytes) != WK_ERROR_SUCCESS);
    CHECK(WkIni31RegQueryValue(0x80000004UL, "x", &type, text, &bytes) != WK_ERROR_SUCCESS);
    CHECK(WkIni31RegEnumKey(WK_HKEY_CURRENT_USER, 0, text, sizeof(text)) == WK_ERROR_NO_MORE_ITEMS);
    CHECK(WkIni31RegCloseKey(HKLM) == WK_ERROR_SUCCESS);

    WkIni31Reset();
    CHECK(outstanding == 0);
    CHECK(WkIni31RegOpenKey(HKLM, "Enum", &k) == WK_ERROR_FILE_NOT_FOUND);
    CHECK(WkIni31RegQueryValue(soft, "NTMPDriver", &type, text, &bytes) != WK_ERROR_SUCCESS);

    if (failures) { printf("%d of %d settings checks failed\n", failures, checks); return 1; }
    printf("PASS: %d settings checks of the Windows 3.x platform: Entry lines of each type into keys and values, "
           "lines that do not parse refused, the later of two lines kept, default values, sizes and enumeration in "
           "the lines' order, a write kept in memory, keys made and deleted with their handles, no memory, "
           "everything freed by the reset.\n", checks);
    return 0;
}
