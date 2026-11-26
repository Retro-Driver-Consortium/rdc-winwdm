/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
/* XP wdm.h ZwSetInformationFile classes; NT 4.0 NTDDK.H file structures.
 * VMM size changes remain refused pending the ring-0 size-set reading. */
static NTSTATUS WkFileSetClass(FILE_INFORMATION_CLASS kind, ULONG length, ACCESS_MASK access,
    BOOLEAN synchronous, BOOLEAN systemVmm)
{
    ULONG needed;
    ACCESS_MASK required;
    switch (kind) {
    case FilePositionInformation: needed = sizeof(FILE_POSITION_INFORMATION); required = FILE_READ_DATA | FILE_WRITE_DATA; break;
    case FileBasicInformation: needed = sizeof(FILE_BASIC_INFORMATION); required = FILE_WRITE_ATTRIBUTES; break;
    case FileDispositionInformation: needed = sizeof(FILE_DISPOSITION_INFORMATION); required = DELETE; break;
    case FileEndOfFileInformation: case FileAllocationInformation:
        needed = sizeof(LARGE_INTEGER); required = FILE_WRITE_DATA; break;
    default: return STATUS_INVALID_INFO_CLASS;
    }
    if (length < needed) return STATUS_INFO_LENGTH_MISMATCH;
    if (!(access & required)) return STATUS_ACCESS_DENIED;
    if (kind == FilePositionInformation && !synchronous) return STATUS_INVALID_PARAMETER;
    if (systemVmm && (kind == FileEndOfFileInformation || kind == FileAllocationInformation)) return STATUS_INVALID_PARAMETER;
    return STATUS_SUCCESS;
}

/* Whether a FilePositionInformation set is stored: NT refuses a negative
 * position, and a file opened with FO_NO_INTERMEDIATE_BUFFERING takes only
 * positions that are a whole number of the device's sector size (the file
 * object's flags; NT 4.0 NTDDK.H). The file object keeps its old offset on
 * a refusal. */
static __inline BOOLEAN WkFilePositionValid(LONGLONG position, ULONG flags, ULONG sectorSize)
{
    if (position < 0) return FALSE;
    if ((flags & FO_NO_INTERMEDIATE_BUFFERING) && sectorSize && (position % (LONGLONG)sectorSize)) return FALSE;
    return TRUE;
}

/* Local NT time to the packed DOS date/time accepted by ring-0 attributes.
 * The caller applies the backend's current local-time bias first. */
#ifndef WK_FILE_NO_DOS_TIME
static BOOLEAN WkFileDosTime(LONGLONG time, PULONG date, PULONG clock)
{
    static const ULONG months[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    ULONGLONG seconds;
    ULONG days, year = 1601, month = 0, count, within;
    if (time < 0) return FALSE;
    seconds = (ULONGLONG)time / 10000000;
    if (seconds / 86400 >= 185177) return FALSE; /* beyond the DOS calendar */
    days = (ULONG)(seconds / 86400);
    within = (ULONG)(seconds % 86400);
    for (;;) {
        count = 365 + ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0);
        if (days < count) break;
        days -= count; ++year;
    }
    if (year < 1980 || year > 2107) return FALSE;
    for (;;) {
        count = months[month];
        if (month == 1 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) ++count;
        if (days < count) break;
        days -= count; ++month;
    }
    *date = ((year - 1980) << 9) | ((month + 1) << 5) | (days + 1);
    *clock = ((within / 3600) << 11) | (((within / 60) % 60) << 5) | ((within % 60) / 2);
    return TRUE;
}
#endif
