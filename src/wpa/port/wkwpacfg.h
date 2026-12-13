/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPACFG_H
#define WINWDM_WKWPACFG_H
#define CONFIG_NATIVE_WINDOWS
#define CONFIG_DRIVER_NDIS
#define CONFIG_NDIS_EVENTS_INTEGRATED
#define CONFIG_CTRL_IFACE
#define CONFIG_CRYPTO_INTERNAL
#define CONFIG_INTERNAL_LIBTOMMATH
#define CONFIG_INTERNAL_SHA384
#define CONFIG_INTERNAL_SHA512
#define CONFIG_SHA256
#define CONFIG_NO_RANDOM_POOL
#define CONFIG_NO_ROAMING
#define CONFIG_NO_ROBUST_AV
#define CONFIG_NO_RRM
#define CONFIG_NO_WMM_AC
#define CONFIG_DEBUG_FILE
#define OS_NO_C_LIB_DEFINES
/* The socket types the supplicant's headers name (struct in6_addr among
 * them); no socket function is called, so nothing is imported for them. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "wkwpa.h"

#if defined(__i386__)
/* Some MinGW headers declare a DLL import here. A memory xchg is
 * implicitly locked on the 386 and needs no kernel32 export. */
#undef InterlockedExchange
#define InterlockedExchange WkWpaInterlockedExchange
static inline LONG WkWpaInterlockedExchange(volatile LONG *target, LONG value)
{
    __asm__ __volatile__("xchgl %0, %1"
                         : "+r" (value), "+m" (*target) : : "memory");
    return value;
}
#endif

#define WPA_KEY_PREFIX TEXT(WKWPA_KEY_PREFIX)
/* ip_addr.c formats IPv4 text even though this build opens no sockets. */
char *WkWpaInetNtoa(struct in_addr address);
#define inet_ntoa WkWpaInetNtoa
#endif
