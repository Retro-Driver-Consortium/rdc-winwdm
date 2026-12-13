/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WH_XP_IDENTITY_H
#define WH_XP_IDENTITY_H

typedef struct {
    unsigned int Version, Rva, Signature, CidOffset;
} WH_XP_ID_PROFILE;

#define WH_XP_ID_PROFILE_BYTES 18

/* The CLIENT_ID copy to PsCreateSystemThread's fourth argument.
 * The profile signatures are FNV-1a over the 18 bytes at the given RVA.
 * Qualified image SHA-256 values in profile order:
 * 3a73765d37b3254ae711a9043cdcd03ba1d22a3ca6b12737775224dbc99a305f
 * 53fbab64fc65db823540bb6987ffeac0b869b09744739c94eb5cdd1ecf3eea58
 * 16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1
 * XP SP3 reads the same CLIENT_ID members without a service call.
 * The early kernels examined export no current-thread query callable
 * at the XP entry points' required IRQL. */
static __inline const WH_XP_ID_PROFILE *WhXpThreadProfile(unsigned int version)
{
    static const WH_XP_ID_PROFILE profiles[] = {
        { 0x0310, 0x6ee78, 0x54e6ad2cU, 0x208 },
        { 0x0350, 0x4f002, 0xbdd75fadU, 0x1e0 },
        { 0x0351, 0x7c933, 0xbdd75fadU, 0x1e0 },
    };
    unsigned int i;
    for (i = 0; i < sizeof(profiles) / sizeof(profiles[0]); ++i)
        if (profiles[i].Version == version) return &profiles[i];
    return 0;
}

static __inline unsigned int WhXpThreadLayout(const unsigned char *image, unsigned int bytes,
                                              const WH_XP_ID_PROFILE *p)
{
    unsigned int n, signature = 2166136261U;
    if (!image || !p || p->Rva > bytes || bytes - p->Rva < WH_XP_ID_PROFILE_BYTES)
        return 0;
    for (n = 0; n < WH_XP_ID_PROFILE_BYTES; ++n)
        signature = (signature ^ image[p->Rva + n]) * 16777619U;
    return signature == p->Signature ? p->CidOffset : 0;
}

#endif
