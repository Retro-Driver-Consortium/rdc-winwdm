/* wkwpasd.h - the security descriptor of the service's registry key and its
 * named pipe (record 0036, sections 3.6 and 3.8; question 387): the account
 * LocalSystem and the Administrators group, full access, no other entry.
 * Built with InitializeSecurityDescriptor, InitializeAcl and
 * AddAccessAllowedAce and not from an SDDL string, which needs Windows 2000,
 * so that one build serves NT 3.1 to 2000.
 *
 * The code calls the system through the table below, so that the build host's
 * test (qa/wpaprog_test.c) runs it over a model and sees every call; the
 * programs fill the table with the real functions of ADVAPI32.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPASD_H
#define WINWDM_WKWPASD_H

/* The buffers the caller gives WkWpaBuildSd. */
#define WKSD_SD_BYTES   64UL    /* holds a SECURITY_DESCRIPTOR (20 bytes on x86), aligned to 4 */
#define WKSD_ACL_BYTES  256UL   /* holds the ACL: 8 + for each entry 8 + the SID's length (16 and 12) */

/* ACE inheritance flags (winnt.h): CONTAINER_INHERIT_ACE, so that the keys
 * created under the registry key take the same two entries. */
/* SECURITY_DESCRIPTOR_REVISION and ACL_REVISION of winnt.h. */
#define WKSD_SD_REVISION       1UL
#define WKSD_ACL_REVISION      2UL

#define WKSD_INHERIT_NONE      0x00
#define WKSD_INHERIT_CONTAINER 0x02

/* The table. Every member returns non-zero on success (the system's BOOL),
 * except SidLength (the length in bytes). sd, acl and the ACE are the caller's
 * buffers and the system's structures, passed as they are. */
typedef struct WkWpaSdOps {
    int           (*InitializeSecurityDescriptor)(void *sd, unsigned long revision);
    int           (*AllocateSystemSid)(void **sid);         /* S-1-5-18 */
    int           (*AllocateAdminsSid)(void **sid);         /* S-1-5-32-544 */
    unsigned long (*SidLength)(void *sid);
    int           (*InitializeAcl)(void *acl, unsigned long bytes, unsigned long revision);
    int           (*AddAccessAllowedAce)(void *acl, unsigned long revision, unsigned long mask, void *sid);
    int           (*GetAce)(void *acl, unsigned long index, void **ace);
    int           (*SetSecurityDescriptorDacl)(void *sd, int present, void *acl, int defaulted);
    void          (*FreeSid)(void *sid);
} WkWpaSdOps;

/* The descriptor's whole state: what WkWpaBuildSd made and what must be freed. */
typedef struct WkWpaSd {
    unsigned char sd[WKSD_SD_BYTES];     /* the descriptor, to pass by pointer: SECURITY_ATTRIBUTES.lpSecurityDescriptor */
    unsigned char acl[WKSD_ACL_BYTES];   /* its DACL */
    void         *systemSid;
    void         *adminsSid;
} WkWpaSd;

/* Builds it: WKSD_SD_REVISION and WKSD_ACL_REVISION, two
 * ACCESS_ALLOWED entries in this order, LocalSystem then Administrators,
 * each with access mask `mask` (KEY_ALL_ACCESS 000F003Fh for the registry key,
 * GENERIC_ALL 10000000h for the pipe) and, by patching the ACE's second byte
 * (AceFlags, found with GetAce), `inherit` (WKSD_INHERIT_*); the DACL set
 * present, not defaulted. The SIDs are allocated and kept in *out. Returns 1,
 * or 0 with everything allocated freed and *out holding no SID (a failing
 * call, a SID longer than the ACL buffer allows, or a table member NULL). */
int WkWpaBuildSd(const WkWpaSdOps *ops, WkWpaSd *out, unsigned long mask, unsigned char inherit);

/* Frees the SIDs; safe to call on a zeroed WkWpaSd and twice. */
void WkWpaFreeSd(const WkWpaSdOps *ops, WkWpaSd *sd);

#endif
