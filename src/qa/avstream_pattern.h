/* Test video pattern shared by the synthetic source and capture client.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef AVSTREAM_PATTERN_H
#define AVSTREAM_PATTERN_H

#define AVS_VIDEO_BYTES 12
#define AVS_VIDEO_INTERVAL 333333UL
#define AVS_VIDEO_BYTE(frame, offset) ((unsigned char)((frame) + (offset)))

/* XP DDK 5.1.2600.1106, inc/wxp/ksmedia.h. */
#define AVS_VIDEO_GUID 0x73646976,0,0x0010,{0x80,0,0,0xaa,0,0x38,0x9b,0x71}
#define AVS_VIDEOINFO_GUID 0x05589f80,0xc356,0x11ce,{0xbf,1,0,0xaa,0,0x55,0x59,0x5a}

#endif
