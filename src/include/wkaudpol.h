/* The settings of hosted WinMM audio (design record 0181, sections 4.1 and
 * 4.7): their values, what an absent or invalid one means, the processor
 * rule of the Best conversion, and the reply in which WINWDM.386 and
 * WDMHOST.SYS tell what they use. Pure, and shared by both drivers, their
 * front ends, HOSTCTL, Info and the host tests.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_AUDPOL_H
#define WK_AUDPOL_H

#if defined(_WIN32) || defined(_MSC_VER) || defined(__WINDOWS__) || defined(WK_VMM)
typedef unsigned long WK_POLICY_U32;
#else
#include <stdint.h>
typedef uint32_t WK_POLICY_U32;
#endif

#if defined(__GNUC__)
#define WK_POLICY_INLINE static __inline__
#else
#define WK_POLICY_INLINE static __inline
#endif

#define WK_AUDIO_VOLUME_NAME "VolumeControl"          /* 0 off, 1 on */
#define WK_AUDIO_MIXER_NAME "SoftwareMixer"           /* 0 off, 1 a pin of one stream, 2 every pin */
#define WK_AUDIO_QUALITY_NAME "RateConversionQuality" /* 0 Good, 1 Better, 2 Best */

enum { WK_AUDIO_SETTING_VOLUME, WK_AUDIO_SETTING_MIXER, WK_AUDIO_SETTING_QUALITY, WK_AUDIO_SETTINGS };

/* Best is offered in this version; 0 after a measurement that withdraws it
 * (section 4.7). */
#define WK_AUDIO_BEST_OFFERED 1

/* What WDMWAVE.DLL sets in a render pin's connect request (its priority's
 * subclass) to be given a client of the host's mixer, and the host's own
 * property set, GET, one 32-bit value each: 0, which only such a client
 * answers, the version, 1; 1, of a PortCls filter for a pin (KSP_PIN),
 * whether the mixer serves that pin. */
#define WK_MIX_MARK 0x574d4958UL
#define WK_MIX_CLIENT_SET {0x1d5b3b0a, 0x6c41, 0x4c0e, {0x9a, 0x57, 0x2e, 0x71, 0x4f, 0x08, 0xb3, 0x96}}

#define WK_AUDIO_POLICY_VERSION 1

/* The reply of WK_IOCTL_AUDIO_POLICY and WH_IOCTL_AUDIO_POLICY: the
 * settings as read at the driver's start, and the quality in force. */
typedef struct {
    WK_POLICY_U32 Version;
    WK_POLICY_U32 VolumeControl, SoftwareMixer, QualitySetting;
    WK_POLICY_U32 Quality;             /* QualitySetting, lowered by the processor rule */
    WK_POLICY_U32 BestAllowed;
} WK_AUDIO_POLICY;

WK_POLICY_INLINE const char *WkAudioSettingName(unsigned setting)
{
    return setting == WK_AUDIO_SETTING_VOLUME ? WK_AUDIO_VOLUME_NAME :
           setting == WK_AUDIO_SETTING_MIXER ? WK_AUDIO_MIXER_NAME : WK_AUDIO_QUALITY_NAME;
}

WK_POLICY_INLINE WK_POLICY_U32 WkAudioSettingDefault(unsigned setting)
{
    return setting == WK_AUDIO_SETTING_QUALITY ? 0 : 1;
}

WK_POLICY_INLINE WK_POLICY_U32 WkAudioSettingLast(unsigned setting)
{
    return setting == WK_AUDIO_SETTING_VOLUME ? 1 : 2;
}

/* The setting's value from what the registry gave: found, of the type
 * REG_DWORD (4), 4 bytes and in range; anything else is its default.
 * *invalid, when given, is set for a value present and refused. */
WK_POLICY_INLINE WK_POLICY_U32 WkAudioSettingValue(unsigned setting, int found, WK_POLICY_U32 type, WK_POLICY_U32 bytes,
                                         WK_POLICY_U32 value, int *invalid)
{
    int good = found && type == 4 && bytes == 4 && value <= WkAudioSettingLast(setting);
    if (invalid) *invalid = found && !good;
    return good ? value : WkAudioSettingDefault(setting);
}

/* Best runs on every processor: the choice is the user's. signature, CPUID
 * leaf 1 EAX or 0 without the instruction, refuses none. */
WK_POLICY_INLINE int WkCpuBestAllowed(WK_POLICY_U32 signature)
{
    (void)signature;
    return WK_AUDIO_BEST_OFFERED;
}

WK_POLICY_INLINE void WkAudioPolicyDecide(WK_AUDIO_POLICY *p, const WK_POLICY_U32 settings[WK_AUDIO_SETTINGS],
                                WK_POLICY_U32 signature)
{
    p->Version = WK_AUDIO_POLICY_VERSION;
    p->VolumeControl = settings[WK_AUDIO_SETTING_VOLUME];
    p->SoftwareMixer = settings[WK_AUDIO_SETTING_MIXER];
    p->QualitySetting = settings[WK_AUDIO_SETTING_QUALITY];
    p->BestAllowed = (WK_POLICY_U32)WkCpuBestAllowed(signature);
    p->Quality = p->QualitySetting == 2 && !p->BestAllowed ? 1 : p->QualitySetting;
}

#endif
