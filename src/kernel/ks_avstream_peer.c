/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"

/* A connection-state response does not authenticate a KS file.
 * Only a file created and tagged by this provider can back its proxy. */
BOOLEAN WkAvsVerifyPeer(PFILE_OBJECT file, AVS_TYPE type)
{
    AVS_OBJECT *peer = WkAvsFromFile(file);
    return (BOOLEAN)(peer && peer->Type == type && peer->File == file);
}
