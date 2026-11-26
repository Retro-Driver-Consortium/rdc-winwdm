/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * wpa_auth_glue.h - the two driver layers of the WPA handshake host test
 * (design record 0036, step 7): an authenticator built from hostapd's
 * src/ap and the supplicant's state machine from src/rsn_supp, joined by an
 * in-memory wire. The glue supplies the callbacks each side reaches its
 * driver through, a fixed passphrase's PMK, and the stubs hostapd's full
 * build would otherwise give the authenticator (the event loop, the random
 * pool and the PMKSA cache).
 */
#ifndef WPA_AUTH_GLUE_H
#define WPA_AUTH_GLUE_H

#include "common/defs.h"
#include "common/wpa_common.h"
#include "rsn_supp/wpa.h"
#include "ap/wpa_auth.h"
#include "ap/pmksa_cache_auth.h"

#define WPA_TEST_FRAME_MAX 4096
#define WPA_TEST_KEYS_MAX 64

/* One key a side gave its set_key callback. */
struct wpa_test_key {
	enum wpa_alg alg;
	u8 addr[ETH_ALEN];
	int key_idx;
	int set_tx;
	u8 key[WPA_TK_MAX_LEN];
	size_t key_len;
	enum key_flag key_flag;
	int vlan_id;		/* the authenticator's vlan, 0 here */
};

/* A test rig: one authenticator and one supplicant over the wire. */
struct wpa_test_rig {
	struct wpa_authenticator *auth;
	struct wpa_state_machine *auth_sm;
	struct wpa_sm *sta;

	struct wpa_auth_callbacks auth_cb;
	struct wpa_sm_ctx sta_ctx;

	/* One pending frame in each direction, in the order each was sent. */
	u8 to_sta[WPA_TEST_FRAME_MAX];
	size_t to_sta_len;
	int to_sta_pending;
	u8 to_auth[WPA_TEST_FRAME_MAX];
	size_t to_auth_len;
	int to_auth_pending;

	/* The keys each side recorded. */
	struct wpa_test_key key_auth[WPA_TEST_KEYS_MAX];
	int n_key_auth;
	struct wpa_test_key key_sta[WPA_TEST_KEYS_MAX];
	int n_key_sta;

	/* The frames each side sent, in order, for the recorded exchanges. */
	u8 cap[8][WPA_TEST_FRAME_MAX];
	size_t cap_len[8];
	int n_cap;

	/* Identity and key material. */
	u8 ap_addr[ETH_ALEN];
	u8 sta_addr[ETH_ALEN];
	u8 ap_pmk[PMK_LEN];
	size_t ap_pmk_len;
	u8 sta_pmk[PMK_LEN];
	size_t sta_pmk_len;

	/* The negotiated configuration. */
	int proto;		/* WPA_PROTO_WPA or WPA_PROTO_RSN */
	int pairwise;		/* WPA_CIPHER_TKIP or WPA_CIPHER_CCMP */
	int group;
	int key_mgmt;		/* WPA_KEY_MGMT_PSK */
	enum wpa_states sta_state;	/* the supplicant's state */

	/* Each side's own WPA/RSN IE. */
	u8 ap_ie[256];
	size_t ap_ie_len;
	u8 sta_ie[256];
	size_t sta_ie_len;
};

/* The fixed SSID and passphrase whose PMK both sides start from. */
#define WPA_TEST_SSID "test-ssid"
#define WPA_TEST_PASSPHRASE "test-passphrase"

/* Derive the PSK of the fixed passphrase (or any passphrase) into pmk. */
int wpa_test_pmk(const char *passphrase, u8 pmk[PMK_LEN]);

/* Reset the fixed random pool's sequence, for a reproducible handshake. */
void wpa_test_random_reset(void);

/* Make a rig with the given configuration and PMKs. */
void wpa_test_rig_init(struct wpa_test_rig *rig, int proto, int pairwise,
		       int group, const u8 *ap_pmk, const u8 *sta_pmk,
		       const u8 *ap_addr, const u8 *sta_addr);

/* Fill ctx with the supplicant's callbacks, for a supplicant alone (the
 * recorded exchanges' replay). */
void wpa_test_sta_callbacks(struct wpa_sm_ctx *ctx, struct wpa_test_rig *rig);

/* Build the authenticator and the supplicant, ready for the first frame. */
int wpa_test_rig_start(struct wpa_test_rig *rig);

/* Tear the rig down. */
void wpa_test_rig_deinit(struct wpa_test_rig *rig);

/* Pump pending frames and due timers until idle, without waiting for future
 * timers. At most steps iterations run; return the number of active ones. */
int wpa_test_rig_pump(struct wpa_test_rig *rig, int steps);

/* Force the supplicant's SNonce, for the recorded exchanges' replay. */
void wpa_test_sta_set_snonce(struct wpa_test_rig *rig, const u8 *snonce);

#endif /* WPA_AUTH_GLUE_H */
