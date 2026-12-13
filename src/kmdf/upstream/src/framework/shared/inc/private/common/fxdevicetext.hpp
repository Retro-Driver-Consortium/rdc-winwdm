/*++

Copyright (c) Microsoft Corporation

Module Name:

    FxDeviceText.hpp

Abstract:

    This module implements the device text object.

Author:



Environment:

    Both kernel and user mode

Revision History:

--*/

/* Changes: Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */


#ifndef _FXDEVICETEXT_H_
#define _FXDEVICETEXT_H_

struct  FxDeviceText : public FxStump {
    SINGLE_LIST_ENTRY m_Entry;
    PWCHAR m_Description;
    PWCHAR m_LocationInformation;
    LCID m_LocaleId;

    FxDeviceText(
        VOID
        );

    ~FxDeviceText(
        VOID
        );

    static
    FxDeviceText*
    _FromEntry(
        __in PSINGLE_LIST_ENTRY Entry
        )
    {
        return CONTAINING_RECORD(Entry, FxDeviceText, m_Entry);
    }

    static VOID
    _CleanupList(
        __inout PSINGLE_LIST_ENTRY Head
        )
    {
        PSINGLE_LIST_ENTRY ple;

        ple = Head->Next;

        if (ple != NULL) {
            FxDeviceText* pText;

            pText = FxDeviceText::_FromEntry(ple);
            ple = ple->Next;

            //
            // Destructor verifies the entry is not on any list
            //
            pText->m_Entry.Next = NULL;
            delete pText;
        }

        Head->Next = NULL;
    }

    VOID
    operator delete(
        __in PVOID Pool
        )
    {
        FxPoolFree(Pool);
    }
};

#endif // _FXDEVICETEXT_H_
