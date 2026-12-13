/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKCAB_H
#define WKCAB_H

#include "wkwdfx_core.h"

#define WKCAB_MAX_MEMBER (8UL * 1024 * 1024)

/* Enumerate with visit, or extract member into out for release with free.
 * WkCabRead uses WKCAB_MAX_MEMBER. Enumeration ignores the member limit.
 * Returns 1 on success. A supplied out is cleared on failure. */
int WkCabRead(WkwdfxBlob cab, WkwdfxMember visit, void *arg,
              const char *member, WkwdfxBlob *out);

int WkCabReadLimit(WkwdfxBlob cab, WkwdfxMember visit, void *arg,
                   const char *member, size_t max_member, WkwdfxBlob *out);

#endif
