/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkcab.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef WKCAB_CHECK
void *WkCabTestAlloc(size_t size);
#define malloc WkCabTestAlloc
#endif

#define CAB_LIMIT (64UL * 1024 * 1024)
#define FOLDER_LIMIT (256UL * 1024 * 1024)
#define CAB_FOLDER_LIMIT 256U
#define CAB_MEMBER_LIMIT 4096U
#define NAME_LIMIT 256
#define FRAME_SIZE 32768U
#define LZX_MAIN_MAX (256 + 8 * 50)
#define LZX_LENGTHS 249

static unsigned le16(const unsigned char *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

static uint32_t le32(const unsigned char *p)
{
    return le16(p) | (uint32_t)le16(p + 2) << 16;
}

typedef struct {
    const unsigned char *next, *end;
    uint32_t word;
    unsigned left;
    int lzx, failed;
} Bits;

/* RFC 1951 uses low bits first, but transmits Huffman codes high bit first.
 * CAB LZX reads high bits first from little-endian 16-bit words. */
static unsigned bits(Bits *b, unsigned count)
{
    unsigned value = 0, shift = 0;

    while (count && !b->failed) {
        unsigned take, part, mask;

        if (!b->left) {
            unsigned unit = b->lzx ? 2 : 1;
            if ((size_t)(b->end - b->next) < unit) {
                b->failed = 1;
                break;
            }
            b->word = b->lzx ? le16(b->next) : *b->next;
            b->next += unit;
            b->left = unit * 8;
        }
        take = count < b->left ? count : b->left;
        mask = (1U << take) - 1;
        b->left -= take;
        if (b->lzx) {
            part = (unsigned)(b->word >> b->left) & mask;
            value = (value << take) | part;
        } else {
            part = (unsigned)b->word & mask;
            b->word >>= take;
            value |= part << shift;
            shift += take;
        }
        count -= take;
    }
    return value;
}

static const unsigned char *raw(Bits *b, size_t size)
{
    const unsigned char *p = b->next;

    if (b->failed || size > (size_t)(b->end - p)) {
        b->failed = 1;
        return NULL;
    }
    b->next += size;
    return p;
}

typedef struct {
    unsigned count[17], first[17], index[17], max;
    unsigned short symbols[LZX_MAIN_MAX];
} Huffman;

static int huffman(Huffman *h, const unsigned char *lengths, unsigned count,
                   unsigned max)
{
    unsigned used[17] = {0};
    unsigned i, len, code = 0, index = 0;

    memset(h->count, 0, sizeof(h->count));
    h->max = 0;
    for (i = 0; i < count; ++i) {
        len = lengths[i];
        if (len > max)
            return 0;
        if (len) {
            ++h->count[len];
            if (len > h->max)
                h->max = len;
        }
    }
    for (len = 1; len <= h->max; ++len) {
        code = (code + h->count[len - 1]) << 1;
        if (code + h->count[len] > (1U << len))
            return 0;
        h->first[len] = code;
        h->index[len] = index;
        index += h->count[len];
    }
    for (i = 0; i < count; ++i) {
        len = lengths[i];
        if (len)
            h->symbols[h->index[len] + used[len]++] = (unsigned short)i;
    }
    return 1;
}

static int symbol(Bits *b, const Huffman *h)
{
    unsigned len, code = 0;

    for (len = 1; len <= h->max; ++len) {
        unsigned offset;

        code = (code << 1) | bits(b, 1);
        if (b->failed)
            return -1;
        offset = code - h->first[len];
        if (offset < h->count[len])
            return h->symbols[h->index[len] + offset];
    }
    return -1;
}

typedef struct {
    unsigned char *bytes;
    size_t size;
} History;

/* The window size is a power of two, and each bulk copy fits in a window. */
static void history_write(History *history, size_t pos,
                          const unsigned char *data, size_t count)
{
    size_t index = pos & (history->size - 1);
    size_t first = history->size - index;

    if (first > count)
        first = count;
    memcpy(history->bytes + index, data, first);
    memcpy(history->bytes, data + first, count - first);
}

static void history_read(const History *history, size_t pos,
                         unsigned char *data, size_t count)
{
    size_t index = pos & (history->size - 1);
    size_t first = history->size - index;

    if (first > count)
        first = count;
    memcpy(data, history->bytes + index, first);
    memcpy(data + first, history->bytes, count - first);
}

static void match(History *history, size_t pos, size_t distance, unsigned count)
{
    const size_t mask = history->size - 1;

    /* Each newly emitted byte is also available to overlapping matches. */
    while (count--) {
        history->bytes[pos & mask] = history->bytes[(pos - distance) & mask];
        ++pos;
    }
}

static int zip_trees(Bits *b, unsigned type, Huffman *literal, Huffman *distance)
{
    static const unsigned char order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    unsigned char lengths[288 + 32], codes[19] = {0};
    unsigned i, literals, distances, code_count;
    Huffman tree;

    if (type == 1) {
        memset(lengths, 8, 144);
        memset(lengths + 144, 9, 112);
        memset(lengths + 256, 7, 24);
        memset(lengths + 280, 8, 8);
        memset(lengths + 288, 5, 32);
        literals = 288;
        distances = 32;
    } else {
        literals = bits(b, 5) + 257;
        distances = bits(b, 5) + 1;
        code_count = bits(b, 4) + 4;
        if (literals > 286)
            return 0;
        for (i = 0; i < code_count; ++i)
            codes[order[i]] = (unsigned char)bits(b, 3);
        if (!huffman(&tree, codes, 19, 7))
            return 0;
        for (i = 0; i < literals + distances;) {
            int code = symbol(b, &tree);
            unsigned repeat = 1, value = 0;

            if (code < 0)
                return 0;
            if (code < 16) {
                value = (unsigned)code;
            } else if (code == 16) {
                if (!i)
                    return 0;
                value = lengths[i - 1];
                repeat = bits(b, 2) + 3;
            } else if (code == 17) {
                repeat = bits(b, 3) + 3;
            } else {
                repeat = bits(b, 7) + 11;
            }
            if (b->failed || repeat > literals + distances - i)
                return 0;
            memset(lengths + i, value, repeat);
            i += repeat;
        }
    }
    return lengths[256] && huffman(literal, lengths, literals, 15) &&
           huffman(distance, lengths + literals, distances, 15);
}

static int mszip(const unsigned char *data, size_t size, History *history,
                 size_t pos, size_t end)
{
    Bits b;
    Huffman literal, distance;
    unsigned last;

    if (size < 2 || data[0] != 'C' || data[1] != 'K')
        return 0;
    memset(&b, 0, sizeof(b));
    b.next = data + 2;
    b.end = data + size;
    do {
        unsigned type;

        last = bits(&b, 1);
        type = bits(&b, 2);
        if (b.failed || type == 3)
            return 0;
        if (!type) {
            const unsigned char *p;
            unsigned len;

            b.left = 0;
            p = raw(&b, 4);
            if (!p)
                return 0;
            len = le16(p);
            if ((len ^ 0xffffU) != le16(p + 2) || len > end - pos)
                return 0;
            p = raw(&b, len);
            if (!p)
                return 0;
            history_write(history, pos, p, len);
            pos += len;
            continue;
        }
        if (!zip_trees(&b, type, &literal, &distance))
            return 0;
        for (;;) {
            static const unsigned short length_base[29] = {
                3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27,
                31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
            };
            int code = symbol(&b, &literal);
            unsigned len, dist, extra, slot;

            if (code < 0 || code > 285)
                return 0;
            if (code == 256)
                break;
            if (code < 256) {
                if (pos == end)
                    return 0;
                history->bytes[pos++ & (history->size - 1)] = (unsigned char)code;
                continue;
            }
            slot = (unsigned)code - 257;
            extra = slot >= 8 && slot < 28 ? (slot - 4) / 4 : 0;
            len = length_base[slot] + bits(&b, extra);
            code = symbol(&b, &distance);
            if (code < 0 || code > 29)
                return 0;
            slot = (unsigned)code;
            extra = slot >= 4 ? slot / 2 - 1 : 0;
            dist = slot < 4 ? slot + 1 :
                   ((2 + (slot & 1)) << extra) + 1 + bits(&b, extra);
            if (b.failed || dist > pos || dist > history->size || len > end - pos)
                return 0;
            match(history, pos, dist, len);
            pos += len;
        }
    } while (!last);

    return pos == end && b.next == b.end;
}

typedef struct {
    Huffman main, length, aligned;
    unsigned char main_lengths[LZX_MAIN_MAX], lengths[LZX_LENGTHS];
    unsigned slots, type, remaining, raw_pad, pending;
    uint32_t recent[3], intel_size, pending_distance;
    size_t produced;
    int started;
} Lzx;

/* MS-PATCH sections 2.3 and 2.5 describe block headers and pretree deltas.
 * The CAB variant uses the original LZX match lengths and window sizes. */
static int lzx_lengths(Bits *b, unsigned char *lengths, unsigned count)
{
    unsigned char codes[20];
    Huffman tree;
    unsigned i;

    for (i = 0; i < 20; ++i)
        codes[i] = (unsigned char)bits(b, 4);
    if (!huffman(&tree, codes, 20, 15))
        return 0;
    for (i = 0; i < count;) {
        int code = symbol(b, &tree);
        unsigned repeat = 1, value = 0;

        if (code < 0)
            return 0;
        if (code == 17) {
            repeat = bits(b, 4) + 4;
        } else if (code == 18) {
            repeat = bits(b, 5) + 20;
        } else {
            if (code == 19) {
                repeat = bits(b, 1) + 4;
                code = symbol(b, &tree);
                if (code < 0 || code > 16)
                    return 0;
            }
            value = (lengths[i] + 17 - (unsigned)code) % 17;
        }
        if (b->failed || repeat > count - i)
            return 0;
        memset(lengths + i, value, repeat);
        i += repeat;
    }
    return 1;
}

static int lzx_header(Lzx *lz, Bits *b)
{
    unsigned high, i, main_count = 256 + lz->slots * 8;
    unsigned char aligned[8];
    const unsigned char *p;

    lz->type = bits(b, 3);
    high = bits(b, 16);
    lz->remaining = (high << 8) | bits(b, 8);
    if (!lz->remaining)
        return 0;
    if (lz->type == 3) {
        /* The raw header is preceded by 1 to 16 alignment bits. */
        if (!b->left)
            (void)bits(b, 16);
        b->left = 0;
        p = raw(b, 12);
        if (!p)
            return 0;
        for (i = 0; i < 3; ++i)
            lz->recent[i] = le32(p + 4 * i);
        lz->raw_pad = lz->remaining & 1;
        return 1;
    }
    if (lz->type == 2) {
        for (i = 0; i < 8; ++i)
            aligned[i] = (unsigned char)bits(b, 3);
        if (!huffman(&lz->aligned, aligned, 8, 7))
            return 0;
    } else if (lz->type != 1) {
        return 0;
    }
    return lzx_lengths(b, lz->main_lengths, 256) &&
           lzx_lengths(b, lz->main_lengths + 256, main_count - 256) &&
           lzx_lengths(b, lz->lengths, LZX_LENGTHS) &&
           huffman(&lz->main, lz->main_lengths, main_count, 16) &&
           huffman(&lz->length, lz->lengths, LZX_LENGTHS, 16);
}

static unsigned lzx_extra(unsigned slot)
{
    unsigned extra = slot / 2 - 1;

    return extra < 17 ? extra : 17;
}

static uint32_t lzx_distance(Lzx *lz, Bits *b, unsigned slot)
{
    uint32_t distance;

    if (slot < 3) {
        distance = lz->recent[slot];
        lz->recent[slot] = lz->recent[0];
    } else {
        unsigned extra = lzx_extra(slot);

        /* Bases double every pair up to slot 38, then advance by 128 KiB
         * per slot. The formatted offset is two more than the distance
         * (MS-PATCH section 2.6.2). */
        if (slot < 38)
            distance = ((uint32_t)(2 + (slot & 1)) << extra) - 2;
        else
            distance = ((uint32_t)(slot - 34) << 17) - 2;
        if (lz->type == 2 && extra >= 3) {
            int low;
            distance += (uint32_t)bits(b, extra - 3) << 3;
            low = symbol(b, &lz->aligned);
            if (low < 0)
                return 0;
            distance += (unsigned)low;
        } else {
            distance += bits(b, extra);
        }
        lz->recent[2] = lz->recent[1];
        lz->recent[1] = lz->recent[0];
    }
    lz->recent[0] = distance;
    return distance;
}

static int lzx_frame(Lzx *lz, const unsigned char *data, size_t size,
                     History *history, size_t end, size_t total)
{
    Bits b;

    memset(&b, 0, sizeof(b));
    b.lzx = 1;
    b.next = data;
    b.end = data + size;
    if (!lz->started) {
        if (bits(&b, 1)) {
            uint32_t high = bits(&b, 16);
            lz->intel_size = (high << 16) | bits(&b, 16);
        }
        lz->started = 1;
    }
    /* Deferring a match tail keeps the previous frame intact until it has
     * been read, even when the frame fills the window. */
    if (lz->pending) {
        unsigned len = lz->pending;

        if (len > end - lz->produced)
            len = (unsigned)(end - lz->produced);
        match(history, lz->produced, lz->pending_distance, len);
        lz->produced += len;
        lz->pending -= len;
    }
    while (lz->produced < end) {
        unsigned len;
        int code;

        if (!lz->remaining) {
            if (lz->raw_pad && !raw(&b, 1))
                return 0;
            lz->raw_pad = 0;
            if (!lzx_header(lz, &b))
                return 0;
        }
        if (lz->type == 3) {
            const unsigned char *p;

            len = lz->remaining;
            if (len > end - lz->produced)
                len = (unsigned)(end - lz->produced);
            p = raw(&b, len);
            if (!p)
                return 0;
            history_write(history, lz->produced, p, len);
        } else {
            code = symbol(&b, &lz->main);
            if (code < 0)
                return 0;
            len = 1;
            if (code < 256) {
                history->bytes[lz->produced & (history->size - 1)] = (unsigned char)code;
            } else {
                unsigned element = (unsigned)code - 256;
                uint32_t distance;

                len = (element & 7) + 2;
                if (len == 9) {
                    code = symbol(&b, &lz->length);
                    if (code < 0)
                        return 0;
                    len += (unsigned)code;
                }
                distance = lzx_distance(lz, &b, element >> 3);
                if (b.failed || !distance || distance > history->size ||
                    distance > lz->produced || len > lz->remaining ||
                    len > total - lz->produced)
                    return 0;
                if (len > end - lz->produced) {
                    lz->pending = len - (unsigned)(end - lz->produced);
                    lz->pending_distance = distance;
                    lz->remaining -= lz->pending;
                    len -= lz->pending;
                }
                match(history, lz->produced, distance, len);
            }
        }
        lz->remaining -= len;
        lz->produced += len;
    }
    if (!lz->remaining && lz->raw_pad && b.next != b.end) {
        ++b.next;
        lz->raw_pad = 0;
    }
    /* No word is read ahead; dropping the residual bits aligns the frame. */
    return !b.failed && b.next == b.end;
}

/* MS-PATCH section 2.2.2. Translate a frame copy so matches always see the
 * original bytes across frame boundaries. */
static void lzx_translate(unsigned char *frame, size_t size, size_t pos,
                          uint32_t intel_size)
{
    size_t i;

    if (size <= 10 || !intel_size || pos >= 32768UL * FRAME_SIZE)
        return;
    for (i = 0; i < size - 10; ++i) {
        uint32_t address, current, relative;
        unsigned j;

        if (frame[i] != 0xe8)
            continue;
        current = (uint32_t)(pos + i);
        address = le32(frame + i + 1);
        if (address <= 0x7fffffffUL) {
            if (address < intel_size)
                relative = address - current;
            else {
                i += 4;
                continue;
            }
        } else if (0U - address <= current) {
            relative = address + intel_size;
        } else {
            i += 4;
            continue;
        }
        for (j = 1; j <= 4; ++j) {
            frame[i + j] = (unsigned char)relative;
            relative >>= 8;
        }
        i += 4;
    }
}

typedef struct {
    size_t start, total;
    unsigned blocks, type;
} Folder;

typedef struct {
    const unsigned char *data;
    size_t packed, expanded, next;
} DataBlock;

/* MS-CAB section 3.1 groups the payload and the header separately. The
 * final partial word in each group has its bytes in reverse order. */
static uint32_t checksum(const unsigned char *data, size_t size)
{
    uint32_t sum = 0, tail = 0;

    while (size >= 4) {
        sum ^= le32(data);
        data += 4;
        size -= 4;
    }
    while (size--)
        tail = (tail << 8) | *data++;
    return sum ^ tail;
}

static int data_block(const unsigned char *cab, size_t end, size_t pos,
                      unsigned reserve, DataBlock *block)
{
    size_t header = 8 + reserve;

    if (pos > end || header > end - pos)
        return 0;
    block->packed = le16(cab + pos + 4);
    block->expanded = le16(cab + pos + 6);
    if (!block->expanded || block->expanded > FRAME_SIZE ||
        block->packed > end - pos - header)
        return 0;
    block->data = cab + pos + header;
    block->next = pos + header + block->packed;
    return 1;
}

static int folder_info(const unsigned char *cab, size_t end, size_t floor,
                       const unsigned char *entry, unsigned reserve,
                       size_t *budget, Folder *folder)
{
    uint32_t start = le32(entry);
    size_t pos;
    unsigned i, window;

    folder->blocks = le16(entry + 4);
    folder->type = le16(entry + 6);
    window = folder->type >> 8;
    if (folder->type > 1 &&
        ((folder->type & 0xff) != 3 || window < 15 || window > 21))
        return 0;
    if (start > end || (folder->blocks && start < floor))
        return 0;
    folder->start = pos = (size_t)start;
    folder->total = 0;
    for (i = 0; i < folder->blocks; ++i) {
        DataBlock block;
        uint32_t sum;

        if (!data_block(cab, end, pos, reserve, &block) ||
            block.next - pos > *budget ||
            block.expanded > FOLDER_LIMIT - folder->total)
            return 0;
        if (!folder->type && block.packed != block.expanded)
            return 0;
        sum = le32(cab + pos);
        if (sum && sum != (checksum(block.data, block.packed) ^
                           checksum(cab + pos + 4, 4 + reserve)))
            return 0;
        *budget -= block.next - pos;
        folder->total += block.expanded;
        pos = block.next;
    }
    return 1;
}

static int extract_folder(const unsigned char *cab, size_t end, unsigned reserve,
                          const Folder *folder, size_t offset, size_t size,
                          WkwdfxBlob *out)
{
    static const unsigned char slots[] = {30, 32, 34, 36, 38, 42, 50};
    History history = {NULL, 0};
    unsigned char *result, *frame = NULL;
    Lzx *lz = NULL;
    size_t pos = folder->start, start = 0;
    unsigned i;
    int ok = 0;

    result = malloc(size ? size : 1);
    if (!result)
        return 0;
    if (!size) {
        ok = 1;
        goto done;
    }
    if (folder->type) {
        history.size = folder->type == 1 ? FRAME_SIZE : (size_t)1 << (folder->type >> 8);
        history.bytes = malloc(history.size);
        if (!history.bytes)
            goto done;
    }
    if (folder->type > 1) {
        unsigned window = folder->type >> 8;

        lz = malloc(sizeof(*lz));
        if (!lz)
            goto done;
        memset(lz, 0, sizeof(*lz));
        lz->slots = slots[window - 15];
        lz->recent[0] = lz->recent[1] = lz->recent[2] = 1;
    }
    for (i = 0; i < folder->blocks; ++i) {
        DataBlock block;
        const unsigned char *bytes;
        size_t stop;

        if (!data_block(cab, end, pos, reserve, &block))
            goto done;
        pos = block.next;
        stop = start + block.expanded;
        bytes = block.data;
        if (lz) {
            if (!lzx_frame(lz, bytes, block.packed, &history, stop, folder->total))
                goto done;
        } else if (folder->type == 1 &&
                   !mszip(bytes, block.packed, &history, start, stop)) {
            goto done;
        }
        if (start < offset + size && offset < stop) {
            size_t first = start > offset ? start : offset;
            size_t last = stop < offset + size ? stop : offset + size;
            unsigned char *dest = result + (first - offset);

            if (lz && lz->intel_size) {
                if (!frame) {
                    frame = malloc(FRAME_SIZE);
                    if (!frame)
                        goto done;
                }
                history_read(&history, start, frame, block.expanded);
                lzx_translate(frame, block.expanded, start, lz->intel_size);
                memcpy(dest, frame + (first - start), last - first);
            } else if (history.bytes) {
                history_read(&history, first, dest, last - first);
            } else {
                memcpy(dest, bytes + (first - start), last - first);
            }
        }
        start = stop;
    }
    ok = !lz || (!lz->remaining && !lz->pending && !lz->raw_pad);

done:
    free(frame);
    free(lz);
    free(history.bytes);
    if (ok) {
        out->data = result;
        out->size = size;
    } else {
        free(result);
    }
    return ok;
}

/* Match cab_notify's ASCII case folding, including non-ASCII byte identity. */
static unsigned fold(unsigned c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static int same_name(const unsigned char *a, const char *b)
{
    while (fold(*a) == fold((unsigned char)*b++)) {
        if (!*a++)
            return 1;
    }
    return 0;
}

int WkCabReadLimit(WkwdfxBlob cab, WkwdfxMember visit, void *arg,
                   const char *member, size_t max_member, WkwdfxBlob *out)
{
    const unsigned char *p = cab.data;
    uint32_t declared, files;
    size_t end, table = 36, stride = 8, pos, floor, budget;
    size_t offset = 0, length = 0;
    unsigned folders, members, flags, reserve = 0, i, selected = 0;
    Folder *info;
    int ok = 0, found = 0;

    if (out)
        memset(out, 0, sizeof(*out));
    if ((!visit && (!member || !out)) || !p || cab.size < 36 ||
        cab.size > CAB_LIMIT || le32(p) != 0x4643534dUL)
        return 0;
    declared = le32(p + 8);
    files = le32(p + 16);
    folders = le16(p + 26);
    members = le16(p + 28);
    flags = le16(p + 30);
    if (declared < table || declared > cab.size ||
        folders > CAB_FOLDER_LIMIT || members > CAB_MEMBER_LIMIT ||
        p[24] != 3 || p[25] != 1 || (flags & ~4U))
        return 0;
    end = (size_t)declared;
    if (flags & 4) {
        if (end - table < 4)
            return 0;
        table += 4 + le16(p + 36);
        stride += p[38];
        reserve = p[39];
    }
    if (table > end || folders > (end - table) / stride ||
        (members && (files < table + folders * stride || files > end ||
                     members > (end - files) / 17)))
        return 0;

    /* Locate the end of the name table before accepting any CFDATA offsets.
     * The header bounds the count, and MS-CAB bounds each name to 256 bytes. */
    pos = members ? (size_t)files : table + folders * stride;
    for (i = 0; i < members; ++i) {
        size_t name = 0;

        if (end - pos < 17)
            return 0;
        pos += 16;
        while (name <= NAME_LIMIT && name < end - pos && p[pos + name])
            ++name;
        if (!name || name > NAME_LIMIT || name == end - pos)
            return 0;
        if (!visit && !found && same_name(p + pos, member)) {
            uint32_t size = le32(p + pos - 16);

            if (size > max_member)
                return 0;
            selected = le16(p + pos - 8);
            offset = le32(p + pos - 12);
            length = (size_t)size;
            found = 1;
        }
        pos += name + 1;
    }
    floor = pos;
    budget = end - floor;
    info = malloc((folders ? folders : 1) * sizeof(*info));
    if (!info)
        return 0;
    for (i = 0; i < folders; ++i) {
        if (!folder_info(p, end, floor, p + table + i * stride, reserve,
                         &budget, info + i))
            goto done;
    }
    pos = (size_t)files;
    for (i = 0; i < members; ++i) {
        uint32_t size = le32(p + pos), start = le32(p + pos + 4);
        unsigned folder = le16(p + pos + 8);

        if (folder >= folders || folder >= 0xfffd ||
            start > info[folder].total || size > info[folder].total - start)
            goto done;
        pos += 16;
        while (p[pos++])
            ;
    }
    if (visit) {
        pos = (size_t)files;
        for (i = 0; i < members; ++i) {
            pos += 16;
            visit(arg, (const char *)(p + pos));
            while (p[pos++])
                ;
        }
        ok = 1;
    } else if (found) {
        ok = extract_folder(p, end, reserve, info + selected, offset, length, out);
    }

done:
    free(info);
    return ok;
}

int WkCabRead(WkwdfxBlob cab, WkwdfxMember visit, void *arg,
              const char *member, WkwdfxBlob *out)
{
    return WkCabReadLimit(cab, visit, arg, member, WKCAB_MAX_MEMBER, out);
}
