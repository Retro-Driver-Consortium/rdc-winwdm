/* The x64 carrier image (wkcarrier.h, design record 0121).
 *
 * Layouts follow Microsoft's PE Format specification ("MS-DOS Stub",
 * "Signature", "COFF File Header", "Optional Header (Image Only)",
 * "Section Table", "The .reloc Section", "Checksum" as computed by
 * imagehlp's CheckSumMappedFile):
 * https://learn.microsoft.com/en-us/windows/win32/debug/pe-format
 * Every offset read from the vendor file is checked against the file.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkcarrier.h"

#define PE_OFFSET 0x40          /* the carrier's e_lfanew: no DOS stub */
#define OPT_OFFSET (PE_OFFSET + 24)
#define OPT_SIZE 0xF0           /* PE32+ with 16 directories */
#define SECTIONS (OPT_OFFSET + OPT_SIZE)
#define SECTION_MAX 95

#define SCN_MEM_DISCARDABLE 0x02000000UL
#define SCN_MEM_EXECUTE 0x20000000UL
#define SCN_MEM_READ 0x40000000UL
#define SCN_MEM_WRITE 0x80000000UL
#define SCN_TRAILER 0x60000020UL        /* code, execute, read */

static const unsigned char mark[8] = { 'W', 'K', 'N', '6', 'C', 'A', 'R', '1' };

/* The trailer's code. Entry (offset 0):
 *   lea rax, [rip + 7]        ; the unload routine at offset 14
 *   mov [rcx + 0x68], rax     ; DriverObject->DriverUnload
 *   xor eax, eax              ; STATUS_SUCCESS
 *   ret
 * Unload (offset 14):
 *   ret
 * Both are leaf functions that touch no stack, so they need no unwind entry. */
static const unsigned char code[15] = {
    0x48, 0x8D, 0x05, 0x07, 0x00, 0x00, 0x00,
    0x48, 0x89, 0x41, WKN6C_UNLOAD_SLOT,
    0x33, 0xC0,
    0xC3,
    0xC3
};

static unsigned long rd32(const unsigned char *p)
{
    return (unsigned long)p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}

static unsigned rd16(const unsigned char *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

static void wr16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static void wr32(unsigned char *p, unsigned long v)
{
    wr16(p, (unsigned)(v & 0xFFFF));
    wr16(p + 2, (unsigned)(v >> 16));
}

static int inside(unsigned long offset, unsigned long length, unsigned long size)
{
    return offset <= size && length <= size - offset;
}

static int powerOfTwo(unsigned long v)
{
    return v && !(v & (v - 1));
}

/* Rounds v up to a power of two; 0 when the result would not fit. */
static unsigned long alignUp(unsigned long v, unsigned long alignment)
{
    if (v > 0xFFFFFFFFUL - (alignment - 1)) return 0;
    return (v + alignment - 1) & ~(alignment - 1);
}

typedef struct {
    unsigned long Pe, Opt, OptSize, Sections, Count;
} VENDOR;

static int vendorHeaders(const unsigned char *file, unsigned long size, VENDOR *v)
{
    if (!inside(0, 0x40, size) || file[0] != 'M' || file[1] != 'Z') return 0;
    v->Pe = rd32(file + 0x3C);
    if (!inside(v->Pe, 24, size) || rd32(file + v->Pe) != 0x00004550UL || rd16(file + v->Pe + 4) != 0x8664) return 0;
    v->Count = rd16(file + v->Pe + 6);
    v->OptSize = rd16(file + v->Pe + 20);
    v->Opt = v->Pe + 24;
    if (v->OptSize < 112 + 4 * 8 || !inside(v->Opt, v->OptSize, size) || rd16(file + v->Opt) != 0x20B) return 0;
    if (rd32(file + v->Opt + 108) < 4) return 0;         /* no exception directory slot */
    v->Sections = v->Opt + v->OptSize;
    return inside(v->Sections, v->Count * 40UL, size);
}

int WkN6CarrierPlan(const unsigned char *file, unsigned long fileSize, WKN6_CARRIER *plan)
{
    VENDOR v;
    unsigned long i, previous = 0, headerBytes, trailerRaw;
    const unsigned char *opt;

    if (!vendorHeaders(file, fileSize, &v)) return WKN6C_BAD_IMAGE;
    opt = file + v.Opt;
    plan->VendorImageSize = rd32(opt + 56);
    plan->SectionAlignment = rd32(opt + 32);
    plan->SectionCount = v.Count;
    plan->ExceptionRva = rd32(opt + 112 + 3 * 8);
    plan->ExceptionSize = rd32(opt + 112 + 3 * 8 + 4);
    plan->TimeStamp = rd32(file + v.Pe + 8);
    plan->CheckSum = rd32(opt + 64);
    plan->UnwRva = plan->UnwSize = 0;
    if (!v.Count || v.Count > SECTION_MAX || !powerOfTwo(plan->SectionAlignment) ||
        plan->SectionAlignment < 0x20 || plan->SectionAlignment > 0x10000 ||
        !plan->VendorImageSize || plan->VendorImageSize > 0x80000000UL) return WKN6C_LAYOUT;
    if ((plan->ExceptionRva || plan->ExceptionSize) &&
        !inside(plan->ExceptionRva, plan->ExceptionSize, plan->VendorImageSize)) return WKN6C_LAYOUT;
    for (i = 0; i < v.Count; ++i) {
        const unsigned char *sec = file + v.Sections + 40 * i;
        unsigned long va = rd32(sec + 12), span = rd32(sec + 8);
        if (!span) span = rd32(sec + 16);
        if (!span || va % plan->SectionAlignment || va < previous ||
            !inside(va, span, plan->VendorImageSize)) return WKN6C_LAYOUT;
        if (!i) plan->CopyStart = va;
        previous = va + span;
    }
    plan->FullRaw = plan->SectionAlignment < 0x1000;
    plan->FileAlignment = plan->FullRaw ? plan->SectionAlignment : 0x200;
    headerBytes = SECTIONS + 40 * (v.Count + 1);
    plan->HeaderSize = alignUp(headerBytes, plan->FileAlignment);
    plan->TrailerRva = alignUp(plan->VendorImageSize, plan->SectionAlignment);
    trailerRaw = alignUp(WKN6C_TRAILER_SIZE, plan->FileAlignment);
    if (!plan->HeaderSize || plan->HeaderSize > plan->CopyStart || !plan->TrailerRva ||
        plan->TrailerRva > 0x80000000UL) return WKN6C_LAYOUT;
    /* The system maps an image's sections right after its headers: a first section further up
     * would leave a hole the loader refuses. */
    if (plan->CopyStart > alignUp(plan->HeaderSize, plan->SectionAlignment)) return WKN6C_GAP;
    /* The copy starts at the first section: an exception directory below it would stay zero. */
    if (plan->ExceptionSize && plan->ExceptionRva < plan->CopyStart) return WKN6C_LAYOUT;
    plan->ImageSize = plan->TrailerRva + alignUp(WKN6C_TRAILER_SIZE, plan->SectionAlignment);
    plan->FileSize = (plan->FullRaw ? plan->TrailerRva : plan->HeaderSize) + trailerRaw;
    /* No larger than the loader reads back to know the file as its own. */
    if (plan->ImageSize > 0x80000000UL || plan->FileSize > WKN6C_FILE_MAX) return WKN6C_LAYOUT;
    return WKN6C_OK;
}

int WkN6CarrierPlanUnwind(WKN6_CARRIER *plan, unsigned long tableSize, unsigned long directorySize)
{
    unsigned long headerSize;
    if (plan->UnwSize || !tableSize || tableSize > WKN6C_UNWIND_MAX || !directorySize || directorySize % 12 ||
        directorySize > tableSize) return WKN6C_LAYOUT;
    /* One more section header: the headers may grow, but never over the vendor's first section. */
    headerSize = alignUp(SECTIONS + 40 * (plan->SectionCount + 2), plan->FileAlignment);
    if (!headerSize || headerSize > plan->CopyStart) return WKN6C_LAYOUT;
    if (plan->CopyStart > alignUp(headerSize, plan->SectionAlignment)) return WKN6C_GAP;
    plan->HeaderSize = headerSize;
    plan->UnwRva = plan->TrailerRva + alignUp(WKN6C_TRAILER_SIZE, plan->SectionAlignment);
    plan->UnwSize = tableSize;
    plan->ImageSize = alignUp(plan->UnwRva + tableSize, plan->SectionAlignment);
    plan->ExceptionRva = plan->UnwRva;
    plan->ExceptionSize = directorySize;
    /* Below a page the file is mapped as the image: the section's bytes are in the file, zero. */
    plan->FileSize = plan->FullRaw ? plan->UnwRva + alignUp(tableSize, plan->FileAlignment)
                                   : plan->HeaderSize + alignUp(WKN6C_TRAILER_SIZE, plan->FileAlignment);
    if (!plan->ImageSize || plan->ImageSize > 0x80000000UL || plan->FileSize > WKN6C_FILE_MAX) return WKN6C_LAYOUT;
    return WKN6C_OK;
}

/* The carrier's section count: the vendor's, the trailer and the WKUNW section when planned. */
static unsigned long carrierSections(const WKN6_CARRIER *plan)
{
    return plan->SectionCount + (plan->UnwSize ? 2 : 1);
}

static void writeMark(unsigned char *p, const WKN6_CARRIER *plan)
{
    unsigned i;
    for (i = 0; i < sizeof(mark); ++i) p[i] = mark[i];
    wr32(p + 8, plan->VendorImageSize);
    wr32(p + 12, plan->CopyStart);
    wr32(p + 16, plan->ExceptionRva);
    wr32(p + 20, plan->ExceptionSize);
    wr32(p + 24, plan->TimeStamp);
    wr32(p + 28, plan->CheckSum);
}

static int startsWith(const unsigned char *name, const char *prefix)
{
    for (; *prefix; ++name, ++prefix)
        if (*name != (unsigned char)*prefix) return 0;
    return 1;
}

static unsigned long checksum(const unsigned char *p, unsigned long size)
{
    unsigned long sum = 0, i;
    for (i = 0; i < size; i += 2) {
        sum += i + 1 < size ? rd16(p + i) : p[i];
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    sum = (sum & 0xFFFF) + (sum >> 16);
    return sum + size;
}

int WkN6CarrierWrite(const unsigned char *file, unsigned long fileSize, const WKN6_CARRIER *plan,
                     unsigned char *out, unsigned long outSize)
{
    VENDOR v;
    WKN6_CARRIER check;
    unsigned char *opt, *trailer;
    unsigned long i, trailerPtr, trailerRaw;
    int status = WkN6CarrierPlan(file, fileSize, &check);

    if (status != WKN6C_OK) return status;
    if (plan->UnwSize) {
        status = WkN6CarrierPlanUnwind(&check, plan->UnwSize, plan->ExceptionSize);
        if (status != WKN6C_OK) return status;
    }
    /* The plan must be this file's: every field the writer reads from it. */
    if (check.FileSize != plan->FileSize || check.ImageSize != plan->ImageSize ||
        check.SectionCount != plan->SectionCount || check.HeaderSize != plan->HeaderSize ||
        check.TrailerRva != plan->TrailerRva || check.FileAlignment != plan->FileAlignment ||
        check.SectionAlignment != plan->SectionAlignment || check.FullRaw != plan->FullRaw ||
        check.ExceptionRva != plan->ExceptionRva || check.ExceptionSize != plan->ExceptionSize ||
        check.VendorImageSize != plan->VendorImageSize || check.CopyStart != plan->CopyStart ||
        check.TimeStamp != plan->TimeStamp || check.CheckSum != plan->CheckSum ||
        check.UnwRva != plan->UnwRva || check.UnwSize != plan->UnwSize) return WKN6C_MISMATCH;
    if (outSize < plan->FileSize) return WKN6C_SMALL;
    vendorHeaders(file, fileSize, &v);
    for (i = 0; i < plan->FileSize; ++i) out[i] = 0;
    trailerRaw = alignUp(WKN6C_TRAILER_SIZE, plan->FileAlignment);
    trailerPtr = plan->FullRaw ? plan->TrailerRva : plan->HeaderSize;

    out[0] = 'M';
    out[1] = 'Z';
    wr32(out + 0x3C, PE_OFFSET);
    wr32(out + PE_OFFSET, 0x00004550UL);
    wr16(out + PE_OFFSET + 4, 0x8664);
    wr16(out + PE_OFFSET + 6, (unsigned)carrierSections(plan));
    wr32(out + PE_OFFSET + 8, plan->TimeStamp);
    wr16(out + PE_OFFSET + 20, OPT_SIZE);
    wr16(out + PE_OFFSET + 22, 0x0022);                 /* executable, large address aware */

    opt = out + OPT_OFFSET;
    wr16(opt, 0x20B);
    wr32(opt + 4, trailerRaw);                          /* SizeOfCode: the trailer */
    wr32(opt + 16, plan->TrailerRva);                   /* AddressOfEntryPoint */
    wr32(opt + 20, plan->TrailerRva);                   /* BaseOfCode */
    for (i = 0; i < 8; ++i) opt[24 + i] = file[v.Opt + 24 + i];   /* the vendor's preferred ImageBase */
    wr32(opt + 32, plan->SectionAlignment);
    wr32(opt + 36, plan->FileAlignment);
    wr16(opt + 40, 5); wr16(opt + 42, 2);               /* operating system 5.2 */
    wr16(opt + 48, 5); wr16(opt + 50, 2);               /* subsystem 5.2 */
    wr32(opt + 56, plan->ImageSize);
    wr32(opt + 60, plan->HeaderSize);
    wr16(opt + 68, 1);                                  /* IMAGE_SUBSYSTEM_NATIVE */
    wr32(opt + 72, 0x40000);                            /* stack reserve and commit, heap reserve and commit */
    wr32(opt + 80, 0x1000);
    wr32(opt + 88, 0x100000);
    wr32(opt + 96, 0x1000);
    wr32(opt + 108, 16);
    wr32(opt + 112 + 3 * 8, plan->ExceptionRva);
    wr32(opt + 112 + 3 * 8 + 4, plan->ExceptionSize);
    wr32(opt + 112 + 5 * 8, plan->TrailerRva + 0x10);   /* the base relocation block */
    wr32(opt + 112 + 5 * 8 + 4, 12);

    for (i = 0; i < plan->SectionCount; ++i) {
        const unsigned char *from = file + v.Sections + 40 * i;
        unsigned char *to = out + SECTIONS + 40 * i;
        unsigned long flags = rd32(from + 36), j, span;
        /* Each section reaches the next (the last, the vendor's image size), so the
         * gaps between the vendor's sections are mapped and writable too: the copy
         * writes the whole range from the first section on. */
        span = (i + 1 < plan->SectionCount ? rd32(from + 40 + 12) : plan->VendorImageSize) - rd32(from + 12);
        if (startsWith(from, "INIT")) {
            /* Windows frees INIT sections when the carrier's entry returns. */
            static const char kept[8] = { 'W', 'K', 'I', 'N', 'I', 'T', 0, 0 };
            for (j = 0; j < 8; ++j) to[j] = (unsigned char)kept[j];
        } else {
            for (j = 0; j < 8; ++j) to[j] = from[j];
        }
        wr32(to + 8, span);
        wr32(to + 12, rd32(from + 12));
        if (plan->FullRaw) {
            /* Below a page Windows maps the file as the image: raw data at its RVA. */
            wr32(to + 16, alignUp(span, plan->FileAlignment));
            wr32(to + 20, rd32(from + 12));
        }
        wr32(to + 36, (flags & ~SCN_MEM_DISCARDABLE) | SCN_MEM_READ | SCN_MEM_WRITE);
    }
    {
        static const char name[8] = { '.', 'w', 'k', 't', 'r', 'a', 'i', 'l' };
        unsigned char *to = out + SECTIONS + 40 * plan->SectionCount;
        for (i = 0; i < 8; ++i) to[i] = (unsigned char)name[i];
        wr32(to + 8, WKN6C_TRAILER_SIZE);
        wr32(to + 12, plan->TrailerRva);
        wr32(to + 16, trailerRaw);
        wr32(to + 20, trailerPtr);
        wr32(to + 36, SCN_TRAILER);
    }
    if (plan->UnwSize) {
        /* Zero-filled by the loader; the stub writes the table into it before the vendor's code runs. */
        static const char name[8] = WKN6C_UNWIND_NAME;
        unsigned char *to = out + SECTIONS + 40 * (plan->SectionCount + 1);
        for (i = 0; i < 8; ++i) to[i] = (unsigned char)name[i];
        wr32(to + 8, plan->UnwSize);
        wr32(to + 12, plan->UnwRva);
        if (plan->FullRaw) {
            wr32(to + 16, alignUp(plan->UnwSize, plan->FileAlignment));
            wr32(to + 20, plan->UnwRva);
        }
        wr32(to + 36, WKN6C_UNWIND_RIGHTS);
    }

    trailer = out + trailerPtr;
    for (i = 0; i < sizeof(code); ++i) trailer[i] = code[i];
    /* One block of ABSOLUTE entries: relocatable whatever the loader's rule for no directory.
     * A block names a 4 KB page. */
    wr32(trailer + 0x10, plan->TrailerRva & ~0xFFFUL);
    wr32(trailer + 0x14, 12);
    writeMark(trailer + WKN6C_MARK_OFFSET, plan);

    wr32(opt + 64, checksum(out, plan->FileSize));
    return WKN6C_OK;
}

/* The file offset of the trailer in a carrier file of plan. */
static unsigned long trailerOffset(const WKN6_CARRIER *plan)
{
    return plan->FullRaw ? plan->TrailerRva : plan->HeaderSize;
}

int WkN6CarrierMatches(const unsigned char *base, unsigned long size, const WKN6_CARRIER *plan,
                       const unsigned char *carrier)
{
    unsigned char expected[32];
    const unsigned char *opt;
    unsigned long i, table = 40 * carrierSections(plan);

    if (!base) return WKN6C_MISMATCH;
    opt = base + OPT_OFFSET;
    if (size != plan->ImageSize || size < plan->HeaderSize ||
        plan->HeaderSize < SECTIONS || plan->TrailerRva > size - WKN6C_TRAILER_SIZE) return WKN6C_MISMATCH;
    if (base[0] != 'M' || base[1] != 'Z' || rd32(base + 0x3C) != PE_OFFSET ||
        rd32(base + PE_OFFSET) != 0x00004550UL || rd16(base + PE_OFFSET + 4) != 0x8664 ||
        rd16(base + PE_OFFSET + 6) != carrierSections(plan) || rd16(base + PE_OFFSET + 20) != OPT_SIZE ||
        rd16(opt) != 0x20B || rd32(opt + 108) != 16 ||
        rd32(opt + 16) != plan->TrailerRva || rd32(opt + 56) != plan->ImageSize || rd32(opt + 60) != plan->HeaderSize ||
        rd32(opt + 112 + 3 * 8) != plan->ExceptionRva ||
        rd32(opt + 112 + 3 * 8 + 4) != plan->ExceptionSize) return WKN6C_MISMATCH;
    /* The trailer's section header, inside the headers, is the carrier's before any trailer byte is
     * read: a last section of another image may be discarded. */
    {
        const unsigned char *trail = base + SECTIONS + 40 * plan->SectionCount;
        if (SECTIONS + table > plan->HeaderSize || rd32(trail + 8) != WKN6C_TRAILER_SIZE ||
            rd32(trail + 12) != plan->TrailerRva || rd32(trail + 36) != SCN_TRAILER) return WKN6C_MISMATCH;
    }
    writeMark(expected, plan);
    for (i = 0; i < sizeof(expected); ++i)
        if (base[plan->TrailerRva + WKN6C_MARK_OFFSET + i] != expected[i]) return WKN6C_MISMATCH;
    /* The whole layout: the section table and the trailer exactly as this plan writes them
     * (the loader changes neither), so a carrier of other section geometry or rights fails. */
    if (carrier) {
        if (SECTIONS + table > plan->HeaderSize) return WKN6C_MISMATCH;
        for (i = 0; i < table; ++i)
            if (base[SECTIONS + i] != carrier[SECTIONS + i]) return WKN6C_MISMATCH;
        for (i = 0; i < WKN6C_TRAILER_SIZE; ++i)
            if (base[plan->TrailerRva + i] != carrier[trailerOffset(plan) + i]) return WKN6C_MISMATCH;
    }
    return WKN6C_OK;
}

static int sameName(const unsigned char *header, const char *name)
{
    unsigned i;
    for (i = 0; i < 8 && name[i]; ++i)
        if (header[i] != (unsigned char)name[i]) return 0;
    for (; i < 8; ++i)
        if (header[i]) return 0;
    return 1;
}

/* The trailer's section header, given the headers' section table end: the last section, or the one
 * before a last WKUNW section of the carrier's own rights. 0 for neither. */
static const unsigned char *trailerHeader(const unsigned char *headers, unsigned long count, unsigned long sections)
{
    const unsigned char *last = headers + sections - 40;
    if (sameName(last, ".wktrail")) return last;
    if (count >= 2 && sameName(last, WKN6C_UNWIND_NAME) && rd32(last + 36) == WKN6C_UNWIND_RIGHTS &&
        sameName(last - 40, ".wktrail")) return last - 40;
    return 0;
}

int WkN6CarrierIsCarrier(const unsigned char *file, unsigned long size)
{
    unsigned long count, sections, ptr, raw, i;
    const unsigned char *trailer, *trail;
    if (size < SECTIONS || file[0] != 'M' || file[1] != 'Z' || rd32(file + 0x3C) != PE_OFFSET ||
        rd32(file + PE_OFFSET) != 0x00004550UL || rd16(file + PE_OFFSET + 4) != 0x8664 ||
        rd16(file + PE_OFFSET + 20) != OPT_SIZE || rd16(file + OPT_OFFSET) != 0x20B) return WKN6C_MISMATCH;
    count = rd16(file + PE_OFFSET + 6);
    sections = SECTIONS + 40 * count;
    if (!count || count > SECTION_MAX + 2 || sections > size) return WKN6C_MISMATCH;
    /* The trailer is the last section, or the one before WKUNW; its raw data holds the code and the mark. */
    trail = trailerHeader(file, count, sections);
    if (!trail) return WKN6C_MISMATCH;
    ptr = rd32(trail + 20);
    raw = rd32(trail + 16);
    if (raw < WKN6C_TRAILER_SIZE || !inside(ptr, WKN6C_TRAILER_SIZE, size)) return WKN6C_MISMATCH;
    trailer = file + ptr;
    for (i = 0; i < sizeof(code); ++i)
        if (trailer[i] != code[i]) return WKN6C_MISMATCH;
    for (i = 0; i < sizeof(mark); ++i)
        if (trailer[WKN6C_MARK_OFFSET + i] != mark[i]) return WKN6C_MISMATCH;
    return WKN6C_OK;
}

int WkN6CarrierIsMapped(const unsigned char *base, unsigned long size)
{
    const unsigned char *opt, *trail;
    unsigned long count, sections, rva, i;
    if (!base || size < SECTIONS) return WKN6C_MISMATCH;
    opt = base + OPT_OFFSET;
    if (base[0] != 'M' || base[1] != 'Z' || rd32(base + 0x3C) != PE_OFFSET ||
        rd32(base + PE_OFFSET) != 0x00004550UL || rd16(base + PE_OFFSET + 4) != 0x8664 ||
        rd16(base + PE_OFFSET + 20) != OPT_SIZE || rd16(opt) != 0x20B || rd32(opt + 56) != size ||
        rd32(opt + 60) > size) return WKN6C_MISMATCH;
    count = rd16(base + PE_OFFSET + 6);
    sections = SECTIONS + 40 * count;
    if (!count || count > SECTION_MAX + 2 || sections > rd32(opt + 60)) return WKN6C_MISMATCH;
    /* The trailer is the last section (or the one before WKUNW) and the entry, with the carrier's own
     * rights and extent: only then are its bytes read (the headers are always mapped; a discardable or
     * other last section of another driver may not be). */
    trail = trailerHeader(base, count, sections);
    if (!trail) return WKN6C_MISMATCH;
    rva = rd32(trail + 12);
    if (rd32(trail + 36) != SCN_TRAILER || rd32(trail + 8) != WKN6C_TRAILER_SIZE || rva != rd32(opt + 16) ||
        !inside(rva, WKN6C_TRAILER_SIZE, size)) return WKN6C_MISMATCH;
    for (i = 0; i < sizeof(code); ++i)
        if (base[rva + i] != code[i]) return WKN6C_MISMATCH;
    for (i = 0; i < sizeof(mark); ++i)
        if (base[rva + WKN6C_MARK_OFFSET + i] != mark[i]) return WKN6C_MISMATCH;
    return WKN6C_OK;
}

/* Bytes the copy writes: [CopyStart, VendorImageSize). */
static int copied(const WKN6_CARRIER *plan, unsigned long rva, unsigned long length)
{
    return rva >= plan->CopyStart && inside(rva, length, plan->VendorImageSize);
}

/* Where the check reads: the copied range from image, the WKUNW section from table. */
typedef struct {
    const unsigned char *Image, *Table;
    const WKN6_CARRIER *Plan;
} VIEW;

/* length bytes at rva in the copied range or in the WKUNW section; 0 elsewhere. */
static const unsigned char *viewAt(const VIEW *view, unsigned long rva, unsigned long length)
{
    const WKN6_CARRIER *plan = view->Plan;
    if (copied(plan, rva, length)) return view->Image + rva;
    if (view->Table && plan->UnwSize && rva >= plan->UnwRva && inside(rva - plan->UnwRva, length, plan->UnwSize))
        return view->Table + (rva - plan->UnwRva);
    return 0;
}

/* Copied bytes inside one of the carrier's vendor sections that its own headers mark
 * IMAGE_SCN_MEM_EXECUTE (IMAGE_SCN_CNT_CODE alone does not make a page executable). */
static int runnable(const unsigned char *carrier, const WKN6_CARRIER *plan, unsigned long rva, unsigned long length)
{
    unsigned long s;
    if (!copied(plan, rva, length)) return 0;
    for (s = 0; s < plan->SectionCount; ++s) {
        const unsigned char *sec = carrier + SECTIONS + 40 * s;
        unsigned long va = rd32(sec + 12), span = rd32(sec + 8);
        if (rva >= va && rva - va < span && length <= span - (rva - va))
            return (rd32(sec + 36) & SCN_MEM_EXECUTE) != 0;
    }
    return 0;
}

/* UNWIND_INFO version 1 (Microsoft, "x64 exception handling": struct UNWIND_INFO and the
 * unwind operation codes; the slot counts are those the system's unwinder uses). */
#define UNW_HANDLERS 0x03       /* UNW_FLAG_EHANDLER | UNW_FLAG_UHANDLER */
#define UNW_CHAININFO 0x04
#define UNW_RESERVED 0x18       /* flag bits version 1 does not define */
#define UNW_CHAIN_MAX 32
#define UWOP_ALLOC_LARGE 1
#define UWOP_SET_FPREG 3
#define UWOP_PUSH_MACHFRAME 10

/* Every code of one UNWIND_INFO: a version 1 operation, its operand slots inside the count. With
 * primary set (a function's own record without UNW_FLAG_CHAININFO: the unwinder takes a chained
 * record's frame register without scanning), a record that names a frame register sets it
 * (UWOP_SET_FPREG), as the unwinder's prologue scan expects; that scan steps one slot at a time
 * and stops at the decoded UWOP_SET_FPREG, inside the count. Codes 6 and 7 are spare in the Server 2003 x64 unwinder (no slots):
 * refused. */
static int unwindCodes(const unsigned char *info, unsigned count, int primary)
{
    static const unsigned char slots[11] = { 1, 2, 1, 1, 2, 3, 0, 0, 2, 3, 1 };
    unsigned i = 0;
    int setsFrame = 0;
    while (i < count) {
        unsigned op = info[4 + 2 * i + 1] & 0x0F, opInfo = info[4 + 2 * i + 1] >> 4, need;
        if (op > UWOP_PUSH_MACHFRAME || !slots[op]) return 0;
        need = slots[op];
        if (op == UWOP_ALLOC_LARGE) {
            if (opInfo > 1) return 0;
            need += opInfo;
        } else if (op == UWOP_PUSH_MACHFRAME) {
            if (opInfo > 1) return 0;
        } else if (op == UWOP_SET_FPREG) {
            if (!(info[3] & 0x0F)) return 0;            /* no frame register named */
            setsFrame = 1;
        }
        if (need > count - i) return 0;
        i += need;
    }
    return !primary || !(info[3] & 0x0F) || setsFrame;
}

static int checkCode(const unsigned char *carrier, unsigned long size, const unsigned char *image,
                     const unsigned char *table, const WKN6_CARRIER *plan, unsigned long entryRva)
{
    const unsigned char *opt, *entries;
    unsigned long rva, length, at, previous = 0;
    VIEW view;

    /* The carrier's headers are this plan's: the exception directory the system registered at the
     * load is the one read here, and the section table lies inside the headers. */
    if (!carrier || !image || WkN6CarrierMatches(carrier, size, plan, (const unsigned char *)0) != WKN6C_OK ||
        SECTIONS + 40 * carrierSections(plan) > plan->HeaderSize) return WKN6C_MISMATCH;
    view.Image = image;
    view.Table = table;
    view.Plan = plan;
    opt = carrier + OPT_OFFSET;
    if (!runnable(carrier, plan, entryRva, 1)) return WKN6C_CODE;
    rva = rd32(opt + 112 + 3 * 8);
    length = rd32(opt + 112 + 3 * 8 + 4);
    if (!length) return WKN6C_OK;
    /* The system's binary search needs an aligned table sorted without overlap. */
    entries = viewAt(&view, rva, length);
    if ((rva & 3) || length % 12 || !entries) return WKN6C_CODE;
    for (at = 0; at < length; at += 12) {
        const unsigned char *fn = entries + at;
        unsigned long depth;
        unsigned long begin = rd32(fn), end = rd32(fn + 4);
        unsigned frame = 0;
        if (begin < previous) return WKN6C_CODE;
        previous = end;
        for (depth = 0; depth <= UNW_CHAIN_MAX; ++depth) {
            unsigned long b = rd32(fn), e = rd32(fn + 4), info = rd32(fn + 8);
            const unsigned char *record = viewAt(&view, info, 4);
            unsigned flags, count, codes;
            /* This is the system-visible table. NT 5.2 can stall on version 2
             * epilog codes. Check translated records here only after they are
             * version 1 (records 0121, section 8, and 0127). */
            if (b >= e || !runnable(carrier, plan, b, e - b) || (info & 3) || !record ||
                (record[0] & 7) != 1) return WKN6C_CODE;
            flags = record[0] >> 3;
            count = record[2];
            codes = (count + 1) & ~1U;
            if ((flags & UNW_RESERVED) || !viewAt(&view, info, 4 + codes * 2UL)) return WKN6C_CODE;
            if (!depth) frame = record[3] & 0x0F;   /* the primary's frame register */
            /* Every record's codes are decoded; the primary sets a frame register it names; a chained
             * record names none or its primary's (the unwinder takes the frame from the primary). */
            if (!unwindCodes(record, count, !depth && !(flags & UNW_CHAININFO)) ||
                (depth && (record[3] & 0x0F) && (record[3] & 0x0F) != frame)) return WKN6C_CODE;
            if (flags & UNW_HANDLERS) {
                const unsigned char *handler = viewAt(&view, info + 4 + codes * 2UL, 4);
                if ((flags & UNW_CHAININFO) || !handler || !runnable(carrier, plan, rd32(handler), 1)) return WKN6C_CODE;
                break;
            }
            if (!(flags & UNW_CHAININFO)) break;
            fn = viewAt(&view, info + 4 + codes * 2UL, 12);     /* the chained RUNTIME_FUNCTION */
            if (!fn) return WKN6C_CODE;
        }
        if (depth > UNW_CHAIN_MAX) return WKN6C_CODE;
    }
    return WKN6C_OK;
}

int WkN6CarrierCheckCode(const unsigned char *carrier, unsigned long size, const unsigned char *image,
                         const WKN6_CARRIER *plan, unsigned long entryRva)
{
    /* The WKUNW section read where the system reads it: in the carrier (size is checked to be the plan's). */
    return checkCode(carrier, size, image, carrier && plan->UnwSize ? carrier + plan->UnwRva : 0, plan, entryRva);
}

int WkN6CarrierCheckCodeTable(const unsigned char *carrier, unsigned long size, const unsigned char *image,
                              const unsigned char *table, const WKN6_CARRIER *plan, unsigned long entryRva)
{
    if (plan->UnwSize && !table) return WKN6C_MISMATCH;
    return checkCode(carrier, size, image, table, plan, entryRva);
}
