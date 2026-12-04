#include <stddef.h>
#include "wkcc.h"

/* Used by the DDK inline stack-copy routine in both freestanding images. */
void *WK_CDECL memcpy(void *destination, const void *source, size_t count)
{
    unsigned char *to = destination;
    const unsigned char *from = source;
    while (count--)
        *to++ = *from++;
    return destination;
}

#ifdef WK_LOCAL_MEMSET
/* NT 3.1 also needs a local fill routine for the KS class driver and client. */
void *WK_CDECL memset(void *destination, int value, size_t count)
{
    unsigned char *to = destination;
    while (count--)
        *to++ = (unsigned char)value;
    return destination;
}

#ifdef _MSC_VER
/* The 2000 DDK's IsEqualGUID is a memcmp call, which MinGW's DDK compares
 * inline; KS.SYS's list holds no memcmp import (design record 0028, 4.5). */
int WK_CDECL memcmp(const void *left, const void *right, size_t count)
{
    const unsigned char *a = left, *b = right;
    for (; count; --count, ++a, ++b)
        if (*a != *b)
            return *a < *b ? -1 : 1;
    return 0;
}
#endif
#endif
