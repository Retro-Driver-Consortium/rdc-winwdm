/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The cng.sys names as a binder table (kernel/pebind.h), for a loader stub
 * that binds an adopted image's imports by table rather than by the
 * system's loader: linked with wkcng.c and wkcngalg.c into the stub, it is
 * given as the resolver of module "cng.sys" ahead of any callback that
 * would ask the kernel (design record 0116, section 3). RDCCNG.SYS exports the
 * same names (kernel/rdccng.def); qa/wkcng_test.c holds the two lists equal.
 */
#include <ntddk.h>
#include "wkcng.h"
#include "pebind.h"

const WKPB_ENTRY WkCngExports[] = {
    { "BCryptCloseAlgorithmProvider", (void *)BCryptCloseAlgorithmProvider },
    { "BCryptCreateHash", (void *)BCryptCreateHash },
    { "BCryptDecrypt", (void *)BCryptDecrypt },
    { "BCryptDestroyHash", (void *)BCryptDestroyHash },
    { "BCryptDestroyKey", (void *)BCryptDestroyKey },
    { "BCryptEncrypt", (void *)BCryptEncrypt },
    { "BCryptFinishHash", (void *)BCryptFinishHash },
    { "BCryptGenerateSymmetricKey", (void *)BCryptGenerateSymmetricKey },
    { "BCryptGetProperty", (void *)BCryptGetProperty },
    { "BCryptHashData", (void *)BCryptHashData },
    { "BCryptOpenAlgorithmProvider", (void *)BCryptOpenAlgorithmProvider },
    { "BCryptSetProperty", (void *)BCryptSetProperty },
};
const unsigned long WkCngExportCount = sizeof(WkCngExports) / sizeof(WkCngExports[0]);
