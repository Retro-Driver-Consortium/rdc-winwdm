/* wkwpajoin.h - the network being joined, added to the supplicant's STATUS
 * reply (design record 0126, section 13).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPAJOIN_H
#define WINWDM_WKWPAJOIN_H

/* OID_802_11_SSID (ntddndis.h; driver_ndis.c's own declaration): its data is
 * NDIS_802_11_SSID, a ULONG SsidLength and 32 bytes of Ssid. */
#define WKWPA_OID_802_11_SSID 0x0d010102UL

/* The SSID last given to the adapter by OID_802_11_SSID (data, length bytes
 * of NDIS_802_11_SSID), recorded when the set succeeded and forgotten when it
 * failed (ok zero) or the data is not a whole NDIS_802_11_SSID (36 bytes)
 * naming at most 32. driver_ndis.c joins by this set, at the end of its associate call,
 * and leaves a network by setting a random SSID; both run on the eloop
 * thread, as STATUS does. */
void WkWpaJoinTarget(const void *data, unsigned long length, int ok);

/* wpa_supplicant's STATUS gives the ssid line only from WPA_ASSOCIATED on
 * (ctrl_iface.c, wpa_supplicant_ctrl_iface_status), but from WPA_ASSOCIATING
 * on its current_ssid is already the network being joined:
 * wpas_start_assoc_cb sets it just before it enters WPA_ASSOCIATING, the only
 * place that state is entered, and the port builds no SME, so
 * WPA_AUTHENTICATING is never entered. The window would otherwise have to
 * guess the network from the one the user last chose, which an automatic
 * join of another saved network makes wrong.
 *
 * For state WPA_AUTHENTICATING or WPA_ASSOCIATING (the enum wpa_states value)
 * and an ssid of 1 to 32 bytes that is also the SSID last given to the
 * adapter (WkWpaJoinTarget; a profile edited in place since does not match),
 * appends "ssid=<text>\n", the text as wpa_ssid_txt writes it (as STATUS
 * writes its own ssid line), to answer (length bytes, its last a newline)
 * unless it already has an ssid line, and keeps a NUL after the new length.
 * Any other state, ssid or answer, or an allocation failure, leaves answer and
 * length as they are. Returns the answer, possibly reallocated. */
char *WkWpaJoiningStatus(char *answer, size_t *length, int state,
                         const unsigned char *ssid, size_t ssidLength);

#endif
