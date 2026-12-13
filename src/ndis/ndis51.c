/* The pure parts of the NDIS 5.1 names (ndis51.h; design record 0043,
 * section 3.1).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ndis51.h"

#ifdef _MSC_VER
#include <ndis.h>

/* The Windows 2000 DDK provides this accessor as a macro. The 9x
 * NDIS_BUFFER has the same leading link, even when it is not an MDL. */
void *Wk51NextBuffer(void *buffer)
{
    PNDIS_BUFFER next;
    NdisGetNextBuffer((PNDIS_BUFFER)buffer, &next);
    return next;
}

void Wk51SetNextBuffer(void *buffer, void *next)
{
    ((PNDIS_BUFFER)buffer)->Next = (PNDIS_BUFFER)next;
}
#endif

int Wk51PoolValid(unsigned blockSize, unsigned linkOffset)
{
    if (blockSize < sizeof(void *)) return 0;
    return linkOffset <= blockSize - sizeof(void *);
}

void Wk51PoolInit(WK51_BLOCK_POOL *pool, unsigned blockSize, unsigned linkOffset, unsigned long tag, void *init, unsigned long serial)
{
    pool->Serial = serial;
    pool->BlockSize = blockSize;
    pool->LinkOffset = linkOffset;
    pool->Tag = tag;
    pool->Init = init;
    pool->Free = 0;
    pool->Out = 0;
}

unsigned long Wk51BlockBytes(const WK51_BLOCK_POOL *pool)
{
    return (unsigned long)WK51_HEAD_SIZE + pool->BlockSize;
}

/* The link of a free block is read and written byte for byte: the offset
 * the driver gives need not be aligned for a pointer. */
static void *linkOf(const WK51_BLOCK_POOL *pool, const unsigned char *block)
{
    void *next;
    const unsigned char *from = block + pool->LinkOffset;
    unsigned char *to = (unsigned char *)&next;
    unsigned i;
    for (i = 0; i < sizeof(next); ++i) to[i] = from[i];
    return next;
}

static void setLink(const WK51_BLOCK_POOL *pool, unsigned char *block, void *next)
{
    unsigned char *to = block + pool->LinkOffset;
    const unsigned char *from = (const unsigned char *)&next;
    unsigned i;
    for (i = 0; i < sizeof(next); ++i) to[i] = from[i];
}

unsigned char *Wk51PoolTake(WK51_BLOCK_POOL *pool)
{
    unsigned char *block = pool->Free;
    if (!block) return 0;
    pool->Free = linkOf(pool, block);
    ++pool->Out;
    return block;
}

unsigned char *Wk51PoolAdopt(WK51_BLOCK_POOL *pool, void *allocation)
{
    WK51_BLOCK_HEAD *head = allocation;
    head->Pool = pool;
    head->Serial = pool->Serial;
    ++pool->Out;
    return (unsigned char *)allocation + WK51_HEAD_SIZE;
}

WK51_BLOCK_POOL *Wk51BlockPool(const unsigned char *block)
{
    return ((const WK51_BLOCK_HEAD *)(block - WK51_HEAD_SIZE))->Pool;
}

unsigned long Wk51BlockSerial(const unsigned char *block)
{
    return ((const WK51_BLOCK_HEAD *)(block - WK51_HEAD_SIZE))->Serial;
}

void Wk51PoolPut(WK51_BLOCK_POOL *pool, unsigned char *block)
{
    setLink(pool, block, pool->Free);
    pool->Free = block;
    if (pool->Out) --pool->Out;
}

void *Wk51BlockAllocation(unsigned char *block)
{
    return block - WK51_HEAD_SIZE;
}

unsigned char *Wk51PoolDrain(WK51_BLOCK_POOL *pool)
{
    unsigned char *block = pool->Free;
    if (block) pool->Free = linkOf(pool, block);
    return block;
}

unsigned char Wk51PartialCancelId(unsigned long n)
{
    return (unsigned char)(n % 255u + 1u);
}
