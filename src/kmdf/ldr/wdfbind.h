/* The client-binding checks of the own KMDF (design record 0101, section 3,
 * items 5 and 7), pure C with no kernel header, so that the loader and the
 * host tests compile the same lines. The loader applies them before it calls
 * the library, so that a client the library would refuse is refused with the
 * library's own status and a log line naming it; the library applies the same
 * rules again (the library's source is Microsoft's).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_KMDF_WDFBIND_H
#define WINWDM_KMDF_WDFBIND_H

/* The function table sizes of the released frameworks up to the one the own
 * pair reports (1.11): 1.0 383, 1.1 386, 1.5 and 1.7 387, 1.9 396, 1.11 432. */
#define WKB_COUNT_V1_0   383UL
#define WKB_COUNT_V1_1   386UL
#define WKB_COUNT_V1_5   387UL
#define WKB_COUNT_V1_9   396UL
#define WKB_COUNT_V1_11  432UL

/* The verdicts, mapped to NTSTATUS by the loader. */
#define WKB_OK            0
#define WKB_BAD_PARAMETER 1   /* STATUS_INVALID_PARAMETER */
#define WKB_MINOR_TOO_NEW 2   /* STATUS_OBJECT_TYPE_MISMATCH */
#define WKB_BAD_COUNT     3   /* STATUS_INVALID_PARAMETER, count logged */

/* One released table size? (Not 1.7's: it equals 1.5's.) */
static int WkbReleasedCount(unsigned long count)
{
    return count == WKB_COUNT_V1_0 || count == WKB_COUNT_V1_1 ||
           count == WKB_COUNT_V1_5 || count == WKB_COUNT_V1_9 ||
           count == WKB_COUNT_V1_11;
}

/* The table size of the framework of a released minor, 0 for a minor above
 * the ones this loader judges (the library judges those itself). */
static unsigned long WkbCountOfMinor(unsigned long Minor)
{
    switch (Minor) {
    case 0:  return WKB_COUNT_V1_0;
    case 1:  return WKB_COUNT_V1_1;
    case 5:
    case 7:  return WKB_COUNT_V1_5;
    case 9:  return WKB_COUNT_V1_9;
    case 11: return WKB_COUNT_V1_11;
    default: return 0;
    }
}

/* ClientMinor and FuncCount are the client's (WDF_BIND_INFO.Version.Minor and
 * .FuncCount); LibMinor is the library's (its WDF_LIBRARY_INFO Version.Minor,
 * 11 for the own library, whose table count is then 432). The minor is judged
 * first: a 1.13 client is refused for its minor whatever its count. A count
 * above the library's is refused, as the library refuses it; a count up to it
 * must be a released size (395 and 433 are neither). A library of a minor this
 * file does not know is not judged on the count. */
static int WkbCheckBind(unsigned long ClientMinor, unsigned long FuncCount,
                        unsigned long LibMinor)
{
    unsigned long libCount = WkbCountOfMinor(LibMinor);

    if (ClientMinor > LibMinor)
        return WKB_MINOR_TOO_NEW;
    if (FuncCount == 0)
        return WKB_BAD_COUNT;
    if (libCount == 0)
        return WKB_OK;
    if (FuncCount > libCount || !WkbReleasedCount(FuncCount))
        return WKB_BAD_COUNT;
    return WKB_OK;
}

/* The bytes the library copies from its own function table into the client's:
 * FuncCount pointers (the table of a client up to 1.13 is in its image). */
static unsigned long WkbCopyBytes(unsigned long FuncCount, unsigned long PointerSize)
{
    return FuncCount * PointerSize;
}

#endif
