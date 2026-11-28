/* STRMTEST's fixed-size pin GET requests, from the Windows 2000 DDK ks.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_STREAM_PIN_PROPERTY_H
#define WINWDM_QA_STREAM_PIN_PROPERTY_H

static const GUID KSPROPSETID_Pin = {0x8C134960, 0x51AD, 0x11CF, {0x87, 0x8A, 0x94, 0xF8, 0x01, 0xC1, 0x00, 0x00}};

static ULONG buildPinProperty(KSP_PIN *request, ULONG pin, ULONG id)
{
    request->Property.Set = KSPROPSETID_Pin;
    request->Property.Id = id;
    request->Property.Flags = KSPROPERTY_TYPE_GET;
    request->PinId = pin;
    request->Reserved = 0;
    /* CTYPES describes the filter's pin factories as a whole (record 0053). */
    return id == KSPROPERTY_PIN_CTYPES ? sizeof(request->Property) : sizeof(*request);
}

#endif
