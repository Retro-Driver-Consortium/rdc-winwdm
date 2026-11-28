/* Media declarations needed by the gateway host tests. The wire video
 * structures have the sizes and bitmap offsets of the Windows 2000 DDK.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_VMM_GATE_KSMEDIA_H
#define WINWDM_QA_VMM_GATE_KSMEDIA_H
#define STATIC_KSDATAFORMAT_TYPE_VIDEO 0x73646976,0,0x0010,{0x80,0,0,0xaa,0,0x38,0x9b,0x71}
#define STATIC_KSDATAFORMAT_SPECIFIER_VIDEOINFO 0x05589f80,0xc356,0x11ce,{0xbf,1,0,0xaa,0,0x55,0x59,0x5a}
typedef struct { ULONG biSize, Rest[9]; } KS_BITMAPINFOHEADER;
typedef struct { LONGLONG BeforeBitmap[6]; KS_BITMAPINFOHEADER bmiHeader; } KS_VIDEOINFOHEADER;
typedef struct { KSDATAFORMAT DataFormat; KS_VIDEOINFOHEADER VideoInfoHeader; } KS_DATAFORMAT_VIDEOINFOHEADER;
typedef struct {
    KSDATARANGE DataRange;
    ULONG Config[36];
    KS_VIDEOINFOHEADER VideoInfoHeader;
} KS_DATARANGE_VIDEO;
typedef struct {
    ULONG ExtendedHeaderSize, dwFrameFlags;
    LONGLONG PictureNumber, DropCount;
    ULONG OverlayAndReserved[10];
} KS_FRAME_INFO;
#endif
