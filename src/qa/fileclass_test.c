/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <ntddk.h>
#include "wdmfile.h"
static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
int main(void)
{
    FILE_INFORMATION_CLASS classes[] = { FileBasicInformation, FileDispositionInformation,
        FilePositionInformation, FileEndOfFileInformation, FileAllocationInformation };
    ULONG lengths[] = { sizeof(FILE_BASIC_INFORMATION), sizeof(FILE_DISPOSITION_INFORMATION),
        sizeof(FILE_POSITION_INFORMATION), sizeof(LARGE_INTEGER), sizeof(LARGE_INTEGER) };
    ACCESS_MASK access[] = { FILE_WRITE_ATTRIBUTES, DELETE, FILE_READ_DATA, FILE_WRITE_DATA, FILE_WRITE_DATA };
    ULONG i, date, clock;
    for (i = 0; i < 5; ++i) {
        CHECK(WkFileSetClass(classes[i], lengths[i], access[i], TRUE, FALSE) == STATUS_SUCCESS);
        CHECK(WkFileSetClass(classes[i], lengths[i] - 1, access[i], TRUE, FALSE) == STATUS_INFO_LENGTH_MISMATCH);
        CHECK(WkFileSetClass(classes[i], lengths[i], 0, TRUE, FALSE) == STATUS_ACCESS_DENIED);
    }
    CHECK(WkFileSetClass(FilePositionInformation, 8, FILE_WRITE_DATA, TRUE, FALSE) == STATUS_SUCCESS);
    CHECK(WkFileSetClass(FilePositionInformation, 8, FILE_READ_DATA, FALSE, FALSE) == STATUS_INVALID_PARAMETER);
    CHECK(WkFileSetClass(FileEndOfFileInformation, 8, FILE_WRITE_DATA, TRUE, TRUE) == STATUS_INVALID_PARAMETER);
    CHECK(WkFileSetClass(FileAllocationInformation, 8, FILE_WRITE_DATA, TRUE, TRUE) == STATUS_INVALID_PARAMETER);
    CHECK(WkFileSetClass(FileRenameInformation, 128, 0xffffffff, TRUE, FALSE) == STATUS_INVALID_INFO_CLASS);
    CHECK(WkFileSetClass(FileLinkInformation, 128, 0xffffffff, TRUE, FALSE) == STATUS_INVALID_INFO_CLASS);
    CHECK(WkFilePositionValid(0, 0, 512) && WkFilePositionValid(4096, 0, 512) && WkFilePositionValid(512, FO_NO_INTERMEDIATE_BUFFERING, 512));
    CHECK(!WkFilePositionValid(-1, 0, 512) && !WkFilePositionValid(-4096, FO_NO_INTERMEDIATE_BUFFERING, 512));
    CHECK(!WkFilePositionValid(513, FO_NO_INTERMEDIATE_BUFFERING, 512) && !WkFilePositionValid(1, FO_NO_INTERMEDIATE_BUFFERING, 512));
    CHECK(WkFilePositionValid(513, FO_NO_INTERMEDIATE_BUFFERING, 0) && WkFilePositionValid(513, 0, 512));
    CHECK(WkFilePositionValid(0, FO_NO_INTERMEDIATE_BUFFERING, 512));
    CHECK(WkFileDosTime(119600064000000000LL, &date, &clock) && date == 0x21 && clock == 0);
    CHECK(WkFileDosTime(125963423980000000LL, &date, &clock) && date == 0x285d && clock == 0xbf7d);
    CHECK(!WkFileDosTime(0, &date, &clock));
    CHECK(!WkFileDosTime(-1, &date, &clock));
    CHECK(!WkFileDosTime(160000000000000000LL, &date, &clock));
    printf("%s: %d set-file class and DOS-time checks\n", failures ? "FAIL" : "PASS", checks);
    return failures != 0;
}
