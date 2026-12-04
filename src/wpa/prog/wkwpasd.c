/* wkwpasd.c - the descriptor of the service's registry key and pipe over a
 * table of the system's calls (wkwpasd.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpasd.h"
#include <string.h>

void WkWpaFreeSd(const WkWpaSdOps *ops, WkWpaSd *sd)
{
    if (!sd) return;
    if (ops && ops->FreeSid) {
        if (sd->systemSid) ops->FreeSid(sd->systemSid);
        if (sd->adminsSid) ops->FreeSid(sd->adminsSid);
    }
    sd->systemSid = sd->adminsSid = 0;
}
int WkWpaBuildSd(const WkWpaSdOps *ops, WkWpaSd *out, unsigned long systemMask,
                 unsigned long adminsMask, unsigned char inherit)
{
    unsigned long a, b, size;
    void *ace;
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!ops || !ops->InitializeSecurityDescriptor || !ops->AllocateSystemSid ||
        !ops->AllocateAdminsSid || !ops->SidLength || !ops->InitializeAcl ||
        !ops->AddAccessAllowedAce || !ops->GetAce || !ops->SetSecurityDescriptorDacl ||
        !ops->FreeSid) return 0;
    if (!ops->InitializeSecurityDescriptor(out->sd, WKSD_SD_REVISION) ||
        !ops->AllocateSystemSid(&out->systemSid) ||
        !ops->AllocateAdminsSid(&out->adminsSid)) goto fail;
    a = ops->SidLength(out->systemSid);
    b = ops->SidLength(out->adminsSid);
    /* Bound before adding, including on hosts with a wider unsigned long. */
    if (!a || !b || a > WKSD_ACL_BYTES-24 || b > WKSD_ACL_BYTES-24) goto fail;
    size = 8 + ((8+a+3) & ~3UL) + ((8+b+3) & ~3UL);
    if (size > WKSD_ACL_BYTES) goto fail;
    if (!ops->InitializeAcl(out->acl, size, WKSD_ACL_REVISION) ||
        !ops->AddAccessAllowedAce(out->acl, WKSD_ACL_REVISION, systemMask, out->systemSid) ||
        !ops->AddAccessAllowedAce(out->acl, WKSD_ACL_REVISION, adminsMask, out->adminsSid)) goto fail;
    if (!ops->GetAce(out->acl, 0, &ace) || !ace) goto fail;
    ((unsigned char *)ace)[1] = inherit;
    if (!ops->GetAce(out->acl, 1, &ace) || !ace) goto fail;
    ((unsigned char *)ace)[1] = inherit;
    if (!ops->SetSecurityDescriptorDacl(out->sd, 1, out->acl, 0)) goto fail;
    return 1;
fail:
    WkWpaFreeSd(ops, out);
    return 0;
}
