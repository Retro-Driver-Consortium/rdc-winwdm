/* KS imports exercised by the staged resolver and the private binder.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef AVSTREAM_REBIND_NAMES_H
#define AVSTREAM_REBIND_NAMES_H

static const char *const avsRebindNames[] = {
    "KsCreatePin",
    "KsValidateConnectRequest",
    "KsPinDataIntersection",
    "KsPinPropertyHandler",
    "KsTopologyPropertyHandler",
    "KsFilterFactorySetDeviceClassesState",
    "KsFilterFactoryUpdateCacheData",
    "KsFreeObjectCreateItemsByContext",
    "KsFilterAddTopologyConnections",
    "KsFilterCreatePinFactory",
    "KsFilterGetChildPinCount",
    "KsPinGetConnectedPinDeviceObject",
    "KsPinGetConnectedPinFileObject",
    "KsPinGetConnectedPinInterface",
    "KsRemoveItemFromObjectBag",
    "KsGetNodeIdFromIrp",
    "KsAddEvent",
    "KsGenerateEvents",
    "KsFilterAcquireProcessingMutex",
    "KsFilterAttemptProcessing",
    "KsFilterReleaseProcessingMutex",
    "KsPinAttemptProcessing",
    "KsPinGetAndGate",
    "KsPinRegisterIrpCompletionCallback",
    "KsProcessPinUpdate",
    "KsStreamPointerAdvanceOffsets",
    "KsStreamPointerGetIrp",
    "KsStreamPointerSetStatusCode",
    "KsCompletePendingRequest",
    "KsPinGetTrailingEdgeStreamPointer",
    "KsStreamPointerLock",
};

#define AVS_LEGACY_REBIND_COUNT 5
#define AVS_REBIND_COUNT (sizeof(avsRebindNames) / sizeof(avsRebindNames[0]))

#endif
