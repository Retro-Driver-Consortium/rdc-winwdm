/* Match the data ranges in a captured KSPROPERTY_PIN_DATAINTERSECTION request. */
#define _KSDDK_
#include "nt_legacy.h"
#include <ks.h>

/* The x86 DDK uses stdcall by default. The MinGW ks.h typedef omits it. */
#ifdef WK_AVS_TEST_X86
typedef NTSTATUS (__attribute__((stdcall)) *X86_INTERSECT)(PIRP, PKSP_PIN, PKSDATARANGE, PVOID);
#else
typedef NTSTATUS (NTAPI *X86_INTERSECT)(PIRP, PKSP_PIN, PKSDATARANGE, PVOID);
#endif

static BOOLEAN sameGuid(const GUID *left, const GUID *right)
{
    const UCHAR *a = (const UCHAR *)left, *b = (const UCHAR *)right;
    ULONG i;
    for (i = 0; i < sizeof(GUID); ++i)
        if (a[i] != b[i]) return FALSE;
    return TRUE;
}

static const GUID wildcard = {0};
static const GUID noSpecifier = { STATIC_KSDATAFORMAT_SPECIFIER_NONE };

static BOOLEAN matchGuid(const GUID *requested, const GUID *available)
{
    return sameGuid(requested, available) || sameGuid(requested, &wildcard) ||
           sameGuid(available, &wildcard);
}

#define ATTRIBUTE_MATCHED 0x80000000UL

/* A caller's range with KSDATARANGE_ATTRIBUTES is followed by its attribute
 * list, a KSMULTIPLE_ITEM of KSATTRIBUTE items quadword-aligned between
 * items, which counts as the next item of the range list. As XP SP3: only
 * KSATTRIBUTE_REQUIRED is a valid attribute flag, it is allowed only when the
 * range has KSDATARANGE_REQUIRED_ATTRIBUTES, such a range needs at least one
 * required attribute, and the items fill the list exactly. The caller has
 * checked that Size covers the header and lies inside the request. */
static BOOLEAN validAttributes(const KSMULTIPLE_ITEM *list, BOOLEAN required)
{
    const UCHAR *cursor = (const UCHAR *)(list + 1);
    ULONG remaining = list->Size - sizeof(*list), left = list->Count;
    BOOLEAN hasRequired = FALSE;
    for (; left; --left) {
        const KSATTRIBUTE *attribute = (const KSATTRIBUTE *)cursor;
        ULONG size;
        if (remaining < sizeof(*attribute)) return FALSE;
        size = attribute->Size;
        if (size < sizeof(*attribute) || size > remaining ||
            (attribute->Flags & ~(ULONG)KSATTRIBUTE_REQUIRED)) return FALSE;
        if (attribute->Flags & KSATTRIBUTE_REQUIRED) {
            if (!required) return FALSE;
            hasRequired = TRUE;
        }
        if (left > 1) {
            size = (size + 7) & ~7UL;
            if (size > remaining) return FALSE;
        }
        remaining -= size;
        cursor += size;
    }
    if (required && !hasRequired) return FALSE;
    return !remaining;
}

/* Match a factory range's attributes (KSATTRIBUTE_LIST, the next entry of
 * DataRanges when the range has KSDATARANGE_ATTRIBUTES) against the caller's
 * list, as XP SP3 does it:
 * - each factory attribute marks the first caller attribute with the same
 *   GUID by setting the top bit of its Flags in the caller's buffer; an
 *   unmatched factory attribute with KSATTRIBUTE_REQUIRED fails the pair;
 * - the count pass then reads the FIRST caller attribute once per caller
 *   attribute: when it is marked, its mark is cleared and every caller
 *   attribute counts as matched; when it is unmarked and required, the pair
 *   fails. Marks on the other caller attributes stay in the buffer.
 * A pair without a caller list matches with no attributes unless the factory
 * range has KSDATARANGE_REQUIRED_ATTRIBUTES. */
static BOOLEAN matchAttributes(const KSATTRIBUTE_LIST *available, BOOLEAN availableRequired,
                               KSMULTIPLE_ITEM *requested, ULONG *matched)
{
    PKSATTRIBUTE *items = NULL;
    ULONG left = 0, count = 0, n;
    BOOLEAN ok = TRUE;
    *matched = 0;
    if (!requested && !availableRequired) return TRUE;
    if (available) {
        items = available->Attributes;
        left = available->Count;
    }
    for (; left; --left, ++items) {
        ULONG offset = sizeof(KSMULTIPLE_ITEM);
        for (n = requested ? requested->Count : 0; n; --n) {
            KSATTRIBUTE *candidate = (KSATTRIBUTE *)((UCHAR *)requested + offset);
            if (sameGuid(&(*items)->Attribute, &candidate->Attribute)) {
                candidate->Flags |= ATTRIBUTE_MATCHED;
                break;
            }
            /* Quadword steps from the list, which XP SP3 takes from the
             * address of its pool-aligned capture. */
            offset = (offset + candidate->Size + 7) & ~7UL;
        }
        if (!n && ((*items)->Flags & KSATTRIBUTE_REQUIRED)) break;
    }
    n = requested ? requested->Count : 0;
    if (n) {
        KSATTRIBUTE *first = (KSATTRIBUTE *)(requested + 1);
        if (first->Flags & ATTRIBUTE_MATCHED) {
            first->Flags &= ~ATTRIBUTE_MATCHED;
            count = n;
        } else if (first->Flags & KSATTRIBUTE_REQUIRED) ok = FALSE;
    }
    *matched = count;
    return !left && ok;
}

/* XP SP3 can return a bare format for SPECIFIER_NONE when neither
 * format GUID is left as a wildcard after combining the two ranges. */
static NTSTATUS bareFormat(PIRP irp, PVOID output, ULONG capacity,
                           const KSDATARANGE *requested, const KSDATARANGE *available)
{
    KSDATAFORMAT format = *available;
    if (sameGuid(&format.MajorFormat, &wildcard)) format.MajorFormat = requested->MajorFormat;
    if (sameGuid(&format.SubFormat, &wildcard)) format.SubFormat = requested->SubFormat;
    if (sameGuid(&format.MajorFormat, &wildcard) || sameGuid(&format.SubFormat, &wildcard))
        return STATUS_NO_MATCH;
    if (!capacity) {
        irp->IoStatus.Information = sizeof(format);
        return STATUS_BUFFER_OVERFLOW;
    }
    if (capacity < sizeof(format)) return STATUS_BUFFER_TOO_SMALL;
    if (sameGuid(&format.Specifier, &wildcard)) format.Specifier = requested->Specifier;
    RtlCopyMemory(output, &format, sizeof(format));
    irp->IoStatus.Information = sizeof(format);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI KsPinDataIntersection(PIRP irp, PKSP_PIN pin, PVOID output,
                                     ULONG count, const KSPIN_DESCRIPTOR *descriptors,
                                     PFNKSINTERSECTHANDLER intersect)
{
    PIO_STACK_LOCATION stack;
    const KSPIN_DESCRIPTOR *factory;
    const KSMULTIPLE_ITEM *list;
    UCHAR *cursor;
    ULONG input, capacity, remaining, left, j;
    if (!irp) return STATUS_INVALID_PARAMETER;
    irp->IoStatus.Information = 0;
    stack = IoGetCurrentIrpStackLocation(irp);
    input = stack->Parameters.DeviceIoControl.InputBufferLength;
    if (!pin || !descriptors || !intersect) return STATUS_INVALID_PARAMETER;
    if (input < sizeof(*pin) + sizeof(*list)) return STATUS_INVALID_BUFFER_SIZE;
    if (pin->PinId >= count || pin->Reserved) return STATUS_INVALID_PARAMETER;
    if (pin->Property.Id != KSPROPERTY_PIN_DATAINTERSECTION ||
        !(pin->Property.Flags & KSPROPERTY_TYPE_GET)) return STATUS_NOT_SUPPORTED;
    capacity = stack->Parameters.DeviceIoControl.OutputBufferLength;
    if (!output && capacity) return STATUS_INVALID_PARAMETER;
    list = (const KSMULTIPLE_ITEM *)(pin + 1);
    if (list->Size < sizeof(*list) || list->Size > input - sizeof(*pin)) return STATUS_INVALID_BUFFER_SIZE;
    factory = &descriptors[pin->PinId];
    if (factory->DataRangesCount && !factory->DataRanges) return STATUS_INVALID_PARAMETER;
    cursor = (UCHAR *)(list + 1);
    remaining = list->Size - sizeof(*list);
    for (left = list->Count; left; --left) {
        PKSDATARANGE requested = (PKSDATARANGE)cursor;
        KSMULTIPLE_ITEM *attributes = NULL;
        ULONG size, step;
        if (remaining < sizeof(*requested)) return STATUS_INVALID_BUFFER_SIZE;
        size = requested->FormatSize;
        if (size < sizeof(*requested) || size > remaining) return STATUS_INVALID_BUFFER_SIZE;
        if (size > sizeof(*requested) && (sameGuid(&requested->Specifier, &wildcard) ||
            sameGuid(&requested->Specifier, &noSpecifier))) return STATUS_INVALID_BUFFER_SIZE;
        if ((requested->Flags & ~(KSDATARANGE_ATTRIBUTES | KSDATARANGE_REQUIRED_ATTRIBUTES)) ||
            requested->Flags == KSDATARANGE_REQUIRED_ATTRIBUTES) return STATUS_INVALID_PARAMETER;
        step = size;
        if (left > 1) {
            step = (size + 7) & ~7UL;
            if (step > remaining) return STATUS_INVALID_BUFFER_SIZE;
        }
        if (requested->Flags & KSDATARANGE_ATTRIBUTES) {
            /* The attribute list is the next item; the last item cannot
             * carry attributes. */
            if (left == 1) return STATUS_INVALID_BUFFER_SIZE;
            --left;
            if (remaining - step < sizeof(*attributes)) return STATUS_INVALID_BUFFER_SIZE;
            attributes = (KSMULTIPLE_ITEM *)(cursor + step);
            if (attributes->Size < sizeof(*attributes) || attributes->Size > remaining - step ||
                !validAttributes(attributes, (BOOLEAN)((requested->Flags & KSDATARANGE_REQUIRED_ATTRIBUTES) != 0)))
                return STATUS_INVALID_BUFFER_SIZE;
            step += attributes->Size;
            if (left > 1) {
                step = (step + 7) & ~7UL;
                if (step > remaining) return STATUS_INVALID_BUFFER_SIZE;
            }
        }
        for (j = 0; j < factory->DataRangesCount; ++j) {
            const KSDATARANGE *available = factory->DataRanges[j];
            const KSATTRIBUTE_LIST *availableAttributes = NULL;
            BOOLEAN listed;
            ULONG matched;
            NTSTATUS status;
            if (!available || available->FormatSize < sizeof(*available)) return STATUS_INVALID_PARAMETER;
            /* A factory range with KSDATARANGE_ATTRIBUTES takes two entries
             * of DataRanges: the range, then its KSATTRIBUTE_LIST. */
            listed = (available->Flags & KSDATARANGE_ATTRIBUTES) != 0;
            if (listed) {
                if (j + 1 >= factory->DataRangesCount || !factory->DataRanges[j + 1])
                    return STATUS_INVALID_PARAMETER;
                availableAttributes = (const KSATTRIBUTE_LIST *)factory->DataRanges[j + 1];
            }
            if (matchGuid(&requested->MajorFormat, &available->MajorFormat) &&
                matchGuid(&requested->SubFormat, &available->SubFormat) &&
                matchGuid(&requested->Specifier, &available->Specifier) &&
                matchAttributes(availableAttributes,
                                (BOOLEAN)((available->Flags & KSDATARANGE_REQUIRED_ATTRIBUTES) != 0),
                                attributes, &matched)) {
                if (!matched && !(requested->Flags & KSDATARANGE_REQUIRED_ATTRIBUTES) &&
                    !(available->Flags & KSDATARANGE_REQUIRED_ATTRIBUTES) &&
                    (sameGuid(&requested->Specifier, &noSpecifier) ||
                     sameGuid(&available->Specifier, &noSpecifier))) {
                    status = bareFormat(irp, output, capacity, requested, available);
                    if (status != STATUS_NO_MATCH) return status;
                }
                /* XP SP3 matches each pair of ranges, then gives the legacy
                 * callback the caller's range, with the factory range's
                 * attribute list in the IRP when attributes matched.
                 * NO_MATCH tries the next pair. */
                if (matched)
                    irp->Tail.Overlay.DriverContext[2] = (PVOID)availableAttributes;
                status = ((X86_INTERSECT)(void (*)(void))intersect)(irp, pin, requested, output);
                if (status != STATUS_NO_MATCH) {
                    /* A format from a factory range without attributes
                     * leaves with the attribute flags cleared. */
                    if (NT_SUCCESS(status) && output && !listed &&
                        capacity >= FIELD_OFFSET(KSDATAFORMAT, Flags) + sizeof(ULONG))
                        ((PKSDATAFORMAT)output)->Flags &=
                            ~(ULONG)(KSDATAFORMAT_ATTRIBUTES | KSDATARANGE_REQUIRED_ATTRIBUTES);
                    return status;
                }
                irp->IoStatus.Information = 0;
            }
            if (listed) ++j;
        }
        cursor += step;
        remaining -= step;
    }
    return STATUS_NO_MATCH;
}
