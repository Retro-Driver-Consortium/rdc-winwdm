/* The pure parts of the NDIS 5.1 names (design record 0043, section 3.1;
 * design record 0044, sections 3.2 and 3.3): a block pool's checks and its
 * free list, and the partial cancel id. Plain C over the caller's records,
 * with no kernel call, so that the build host's test (qa/ndis51_test.c)
 * reads the code WKNDIS.SYS and the 5.1 layer run under their own locks:
 * every routine here that takes a pool expects the caller to hold the lock
 * that guards it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_NDIS51_H
#define WINWDM_NDIS51_H

/* Access a system NDIS buffer through the DDK accessor (or the host fake). */
void *Wk51NextBuffer(void *buffer);
void Wk51SetNextBuffer(void *buffer, void *next);

/* A block pool: blocks of one size, each after a header naming its pool,
 * a free block holding the next free block's address at LinkOffset. */
typedef struct WK51_BLOCK_POOL {
    unsigned BlockSize, LinkOffset;
    unsigned long Tag;
    void *Init;                     /* the initializer, or 0 */
    void *Free;                     /* the first free block, or 0 */
    unsigned long Out;              /* blocks taken and not given back */
    unsigned long Serial;           /* the caller's number for this pool, never reused while blocks may be out */
} WK51_BLOCK_POOL;

/* The header before each block, its size a multiple of 8 so that the block
 * keeps the alignment of the allocation it is in. */
typedef struct WK51_BLOCK_HEAD {
    WK51_BLOCK_POOL *Pool;
    unsigned long Serial;           /* the pool's serial when the block was made */
} WK51_BLOCK_HEAD;
#define WK51_HEAD_SIZE ((sizeof(WK51_BLOCK_HEAD) + 7u) & ~7u)

/* Whether a pool of that block size and link offset can be made: the link,
 * a pointer, must lie inside the block. */
int Wk51PoolValid(unsigned blockSize, unsigned linkOffset);
void Wk51PoolInit(WK51_BLOCK_POOL *pool, unsigned blockSize, unsigned linkOffset, unsigned long tag, void *init, unsigned long serial);
/* The bytes one allocation of a block takes, header included. */
unsigned long Wk51BlockBytes(const WK51_BLOCK_POOL *pool);
/* A block from the free list, or 0 when it is empty; counted as out. */
unsigned char *Wk51PoolTake(WK51_BLOCK_POOL *pool);
/* A block newly allocated (allocation of Wk51BlockBytes bytes): its header
 * written, counted as out; gives the block's address. */
unsigned char *Wk51PoolAdopt(WK51_BLOCK_POOL *pool, void *allocation);
/* The pool a block came from, by its header, and the pool's serial then: a
 * caller that may see a block after its pool is gone compares both with a
 * live pool before it touches the pool. */
WK51_BLOCK_POOL *Wk51BlockPool(const unsigned char *block);
unsigned long Wk51BlockSerial(const unsigned char *block);
/* A block given back to its pool's free list. */
void Wk51PoolPut(WK51_BLOCK_POOL *pool, unsigned char *block);
/* The allocation a block is in, for its free. */
void *Wk51BlockAllocation(unsigned char *block);
/* The first block of the free list taken off for the destroy's free, or 0. */
unsigned char *Wk51PoolDrain(WK51_BLOCK_POOL *pool);

/* The partial cancel id for the n-th call (n from an interlocked counter):
 * a byte never 0 (NdisGeneratePartialCancelId). */
unsigned char Wk51PartialCancelId(unsigned long n);

/* The cancel id's slot in NDIS 5.1's packet extension (PacketCancelId,
 * the Windows XP DDK's ndis.h). */
#define WK51_PACKET_CANCEL_ID_SLOT 8u


#endif
