/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * wpa_auth_glue.c - the two driver layers of the WPA handshake host test
 * (design record 0036, step 7): the callbacks hostapd's src/ap and the
 * supplicant's src/rsn_supp reach their drivers through, joined by an
 * in-memory wire, and the stubs of what hostapd's full build would supply
 * around the authenticator (the event loop, the random pool, the PMKSA
 * cache). The random pool is a fixed sequence, so the handshake and the
 * recorded exchange of the test are reproducible.
 */
#include "utils/includes.h"
#include "utils/common.h"
#include "common/defs.h"
#include "common/eapol_common.h"
#include "common/wpa_common.h"
#include "crypto/random.h"
#include "crypto/sha1.h"
#include "utils/eloop.h"
#include "rsn_supp/wpa.h"
#include "rsn_supp/wpa_i.h"
#include "ap/wpa_auth.h"
#include "ap/pmksa_cache_auth.h"
#include "wpa_auth_glue.h"

struct hostapd_data;

/* ------------------------------------------------------------------ random */

static u32 wpa_test_rng_state;

void wpa_test_random_reset(void)
{
	wpa_test_rng_state = 0x12345678u;
}

/* The pool the authenticator and the supplicant draw nonces and keys from.
 * It is a fixed sequence, so every run's frames are the same bytes. */
int random_get_bytes(void *buf, size_t len)
{
	u8 *p = buf;
	size_t i;

	for (i = 0; i < len; i++) {
		wpa_test_rng_state = wpa_test_rng_state * 1664525u + 1013904223u;
		p[i] = (u8) (wpa_test_rng_state >> 24);
	}
	return 0;
}

int random_pool_ready(void)
{
	return 1;
}

void random_add_randomness(const void *buf, size_t len)
{
	(void) buf;
	(void) len;
}

void random_mark_pool_ready(void)
{
}

/* ------------------------------------------------------------------- eloop */

/* Deferred state-machine work uses zero-delay timers even on a lossless
 * wire. Keep delayed timers too, so cancellation has the normal semantics;
 * pumping never sleeps or advances time to force a retransmission. */
#define TEST_TIMEOUTS_MAX 128
static struct test_timeout {
	eloop_timeout_handler handler;
	void *eloop_data;
	void *user_data;
	struct os_reltime due;
} test_timeouts[TEST_TIMEOUTS_MAX];

int eloop_register_timeout(unsigned int secs, unsigned int usecs,
			   eloop_timeout_handler handler, void *eloop_data,
			   void *user_data)
{
	int i;

	for (i = 0; i < TEST_TIMEOUTS_MAX; i++) {
		struct test_timeout *t = &test_timeouts[i];

		if (t->handler)
			continue;
		if (os_get_reltime(&t->due) < 0)
			return -1;
		t->due.sec += secs + usecs / 1000000;
		t->due.usec += usecs % 1000000;
		if (t->due.usec >= 1000000) {
			t->due.sec++;
			t->due.usec -= 1000000;
		}
		t->handler = handler;
		t->eloop_data = eloop_data;
		t->user_data = user_data;
		return 0;
	}
	return -1;
}

int eloop_cancel_timeout(eloop_timeout_handler handler, void *eloop_data,
			 void *user_data)
{
	int i, n = 0;

	for (i = 0; i < TEST_TIMEOUTS_MAX; i++) {
		struct test_timeout *t = &test_timeouts[i];

		if (t->handler == handler &&
		    (eloop_data == ELOOP_ALL_CTX || t->eloop_data == eloop_data) &&
		    (user_data == ELOOP_ALL_CTX || t->user_data == user_data)) {
			t->handler = NULL;
			n++;
		}
	}
	return n;
}

int eloop_deplete_timeout(unsigned int secs, unsigned int usecs,
			   eloop_timeout_handler handler, void *eloop_data,
			   void *user_data)
{
	struct os_reltime now, due;
	int i;

	if (os_get_reltime(&now) < 0)
		return -1;
	due = now;
	due.sec += secs + usecs / 1000000;
	due.usec += usecs % 1000000;
	if (due.usec >= 1000000) {
		due.sec++;
		due.usec -= 1000000;
	}
	for (i = 0; i < TEST_TIMEOUTS_MAX; i++) {
		struct test_timeout *t = &test_timeouts[i];

		if (t->handler == handler && t->eloop_data == eloop_data &&
		    t->user_data == user_data) {
			if (!os_reltime_before(&due, &t->due))
				return 0;
			t->due = due;
			return 1;
		}
	}
	return -1;
}

static int run_timeout(void)
{
	struct os_reltime now;
	struct test_timeout t;
	int i, first = -1;

	if (os_get_reltime(&now) < 0)
		return 0;
	for (i = 0; i < TEST_TIMEOUTS_MAX; i++)
		if (test_timeouts[i].handler &&
		    (first < 0 || os_reltime_before(&test_timeouts[i].due,
						  &test_timeouts[first].due)))
			first = i;
	if (first < 0 || os_reltime_before(&now, &test_timeouts[first].due))
		return 0;
	t = test_timeouts[first];
	test_timeouts[first].handler = NULL;
	t.handler(t.eloop_data, t.user_data);
	return 1;
}

/* ----------------------------------------------------------- PMKSA cache */

/* The authenticator's PMKSA cache, stubbed: nothing is cached, so the
 * PMKSA functions behave as an always-empty cache, which a PSK handshake
 * with disable_pmksa_caching does anyway. */
struct rsn_pmksa_cache {
	int dummy;
};

struct rsn_pmksa_cache *
pmksa_cache_auth_init(void (*free_cb)(struct rsn_pmksa_cache_entry *entry,
				      void *ctx), void *ctx)
{
	(void) free_cb;
	(void) ctx;
	return (struct rsn_pmksa_cache *) 1;
}

void pmksa_cache_auth_deinit(struct rsn_pmksa_cache *pmksa)
{
	(void) pmksa;
}

void pmksa_cache_auth_set_ctx(struct rsn_pmksa_cache *cache, void *ctx)
{
	(void) cache;
	(void) ctx;
}

struct rsn_pmksa_cache_entry *
pmksa_cache_auth_get(struct rsn_pmksa_cache *pmksa, const u8 *spa,
		     const u8 *pmkid)
{
	(void) pmksa;
	(void) spa;
	(void) pmkid;
	return NULL;
}

struct rsn_pmksa_cache_entry *
pmksa_cache_get_okc(struct rsn_pmksa_cache *pmksa, const u8 *spa,
		    const u8 *aa, const u8 *pmkid)
{
	(void) pmksa;
	(void) spa;
	(void) aa;
	(void) pmkid;
	return NULL;
}

struct rsn_pmksa_cache_entry *
pmksa_cache_auth_add(struct rsn_pmksa_cache *pmksa, const u8 *pmk,
		     size_t pmk_len, const u8 *pmkid, const u8 *kck,
		     size_t kck_len, const u8 *aa, const u8 *spa,
		     int session_timeout, struct eapol_state_machine *eapol,
		     int akmp)
{
	(void) pmksa;
	(void) pmk;
	(void) pmk_len;
	(void) pmkid;
	(void) kck;
	(void) kck_len;
	(void) aa;
	(void) spa;
	(void) session_timeout;
	(void) eapol;
	(void) akmp;
	return NULL;
}

struct rsn_pmksa_cache_entry *
pmksa_cache_auth_create_entry(const u8 *pmk, size_t pmk_len, const u8 *pmkid,
			      const u8 *kck, size_t kck_len, const u8 *aa,
			      const u8 *spa, int session_timeout,
			      struct eapol_state_machine *eapol, int akmp)
{
	(void) pmk;
	(void) pmk_len;
	(void) pmkid;
	(void) kck;
	(void) kck_len;
	(void) aa;
	(void) spa;
	(void) session_timeout;
	(void) eapol;
	(void) akmp;
	return NULL;
}

int pmksa_cache_auth_add_entry(struct rsn_pmksa_cache *pmksa,
			       struct rsn_pmksa_cache_entry *entry)
{
	(void) pmksa;
	(void) entry;
	return 0;
}

struct rsn_pmksa_cache_entry *
pmksa_cache_add_okc(struct rsn_pmksa_cache *pmksa,
		    const struct rsn_pmksa_cache_entry *old_entry,
		    const u8 *aa, const u8 *pmkid)
{
	(void) pmksa;
	(void) old_entry;
	(void) aa;
	(void) pmkid;
	return NULL;
}


void pmksa_cache_free_entry(struct rsn_pmksa_cache *pmksa,
			    struct rsn_pmksa_cache_entry *entry)
{
	(void) pmksa;
	(void) entry;
}

int pmksa_cache_auth_radius_das_disconnect(struct rsn_pmksa_cache *pmksa,
					   struct radius_das_attrs *attr)
{
	(void) pmksa;
	(void) attr;
	return 0;
}

int pmksa_cache_auth_list(struct rsn_pmksa_cache *pmksa, char *buf, size_t len,
			  int *index)
{
	(void) pmksa;
	(void) buf;
	(void) len;
	(void) index;
	return 0;
}

void pmksa_cache_auth_flush(struct rsn_pmksa_cache *pmksa)
{
	(void) pmksa;
}

int pmksa_cache_auth_list_mesh(struct rsn_pmksa_cache *pmksa, const u8 *addr,
			       char *buf, size_t len)
{
	(void) pmksa;
	(void) addr;
	(void) buf;
	(void) len;
	return 0;
}

void pmksa_cache_from_eapol_data(struct rsn_pmksa_cache_entry *entry,
				 struct eapol_state_machine *eapol)
{
	(void) entry;
	(void) eapol;
}

/* ------------------------------------------------------- the two callbacks */

static void record_auth_key(struct wpa_test_rig *rig, enum wpa_alg alg,
			    const u8 *addr, int idx, const u8 *key,
			    size_t key_len, enum key_flag key_flag, int vlan_id)
{
	struct wpa_test_key *k;

	if (rig->n_key_auth >= WPA_TEST_KEYS_MAX || key_len > WPA_TK_MAX_LEN)
		return;
	k = &rig->key_auth[rig->n_key_auth++];
	k->alg = alg;
	if (addr)
		os_memcpy(k->addr, addr, ETH_ALEN);
	k->key_idx = idx;
	k->set_tx = 0;
	if (key_len)
		os_memcpy(k->key, key, key_len);
	k->key_len = key_len;
	k->key_flag = key_flag;
	k->vlan_id = vlan_id;
}

static void record_sta_key(struct wpa_test_rig *rig, enum wpa_alg alg,
			   const u8 *addr, int key_idx, int set_tx,
			   const u8 *key, size_t key_len,
			   enum key_flag key_flag)
{
	struct wpa_test_key *k;

	if (rig->n_key_sta >= WPA_TEST_KEYS_MAX || key_len > WPA_TK_MAX_LEN)
		return;
	k = &rig->key_sta[rig->n_key_sta++];
	k->alg = alg;
	if (addr)
		os_memcpy(k->addr, addr, ETH_ALEN);
	k->key_idx = key_idx;
	k->set_tx = set_tx;
	if (key_len)
		os_memcpy(k->key, key, key_len);
	k->key_len = key_len;
	k->key_flag = key_flag;
	k->vlan_id = 0;
}

/* The authenticator's callbacks, its reach to the driver. */
static void auth_logger(void *ctx, const u8 *addr, logger_level level,
			const char *txt)
{
	(void) ctx;
	(void) addr;
	(void) level;
	(void) txt;
}

static void auth_disconnect(void *ctx, const u8 *addr, u16 reason)
{
	(void) ctx;
	(void) addr;
	(void) reason;
}

static int auth_mic_failure_report(void *ctx, const u8 *addr)
{
	(void) ctx;
	(void) addr;
	return 0;
}

static void auth_psk_failure_report(void *ctx, const u8 *addr)
{
	(void) ctx;
	(void) addr;
}

static void auth_set_eapol(void *ctx, const u8 *addr, wpa_eapol_variable var,
			   int value)
{
	(void) ctx;
	(void) addr;
	(void) var;
	(void) value;
}

static int auth_get_eapol(void *ctx, const u8 *addr, wpa_eapol_variable var)
{
	(void) ctx;
	(void) addr;
	(void) var;
	return 0;
}

static const u8 *auth_get_psk(void *ctx, const u8 *addr,
			      const u8 *p2p_dev_addr, const u8 *prev_psk,
			      size_t *psk_len, int *vlan_id)
{
	struct wpa_test_rig *rig = ctx;

	(void) addr;
	(void) p2p_dev_addr;
	/* One PSK: the walk over the next ones ends after it. */
	if (prev_psk)
		return NULL;
	if (psk_len)
		*psk_len = rig->ap_pmk_len;
	if (vlan_id)
		*vlan_id = 0;
	return rig->ap_pmk;
}

static int auth_get_msk(void *ctx, const u8 *addr, u8 *msk, size_t *len)
{
	(void) ctx;
	(void) addr;
	(void) msk;
	(void) len;
	return -1;
}

static int auth_set_key(void *ctx, int vlan_id, enum wpa_alg alg,
			const u8 *addr, int idx, u8 *key, size_t key_len,
			enum key_flag key_flag)
{
	struct wpa_test_rig *rig = ctx;

	record_auth_key(rig, alg, addr, idx, key, key_len, key_flag, vlan_id);
	return 0;
}

static int auth_get_seqnum(void *ctx, const u8 *addr, int idx, u8 *seq)
{
	(void) ctx;
	(void) addr;
	(void) idx;
	/* No data frames have been sent on the in-memory wire. */
	os_memset(seq, 0, WPA_KEY_RSC_LEN);
	return 0;
}

static int auth_send_eapol(void *ctx, const u8 *addr, const u8 *data,
			   size_t data_len, int encrypt)
{
	struct wpa_test_rig *rig = ctx;

	(void) addr;
	(void) encrypt;
	if (data_len > sizeof(rig->to_sta))
		return -1;
	os_memcpy(rig->to_sta, data, data_len);
	rig->to_sta_len = data_len;
	rig->to_sta_pending = 1;
	if (rig->n_cap < 8 && data_len <= WPA_TEST_FRAME_MAX) {
		os_memcpy(rig->cap[rig->n_cap], data, data_len);
		rig->cap_len[rig->n_cap] = data_len;
		rig->n_cap++;
	}
	return 0;
}

static int auth_get_sta_count(void *ctx)
{
	(void) ctx;
	return 1;
}

static int auth_for_each_sta(void *ctx,
			     int (*cb)(struct wpa_state_machine *sm, void *ctx),
			     void *cb_ctx)
{
	struct wpa_test_rig *rig = ctx;

	if (!rig->auth_sm)
		return 0;
	return cb(rig->auth_sm, cb_ctx);
}

static int auth_for_each_auth(void *ctx,
			      int (*cb)(struct wpa_authenticator *a, void *ctx),
			      void *cb_ctx)
{
	struct wpa_test_rig *rig = ctx;

	if (!rig->auth)
		return 0;
	return cb(rig->auth, cb_ctx);
}

static int auth_send_ether(void *ctx, const u8 *dst, u16 proto,
			   const u8 *data, size_t data_len)
{
	(void) ctx;
	(void) dst;
	(void) proto;
	(void) data;
	(void) data_len;
	return 0;
}

static int auth_send_oui(void *ctx, const u8 *dst, u8 oui_suffix,
			 const u8 *data, size_t data_len)
{
	(void) ctx;
	(void) dst;
	(void) oui_suffix;
	(void) data;
	(void) data_len;
	return 0;
}

static int auth_channel_info(void *ctx, struct wpa_channel_info *ci)
{
	(void) ctx;
	(void) ci;
	return -1;
}

static int auth_update_vlan(void *ctx, const u8 *addr, int vlan_id)
{
	(void) ctx;
	(void) addr;
	(void) vlan_id;
	return 0;
}

static int auth_get_sta_tx_params(void *ctx, const u8 *addr,
				  int ap_max_chanwidth, int ap_seg1_idx,
				  int *bandwidth, int *seg1_idx)
{
	(void) ctx;
	(void) addr;
	(void) ap_max_chanwidth;
	(void) ap_seg1_idx;
	(void) bandwidth;
	(void) seg1_idx;
	return 0;
}

static void auth_store_ptksa(void *ctx, const u8 *addr, int cipher,
			     u32 life_time, const struct wpa_ptk *ptk)
{
	(void) ctx;
	(void) addr;
	(void) cipher;
	(void) life_time;
	(void) ptk;
}

static void auth_clear_ptksa(void *ctx, const u8 *addr, int cipher)
{
	(void) ctx;
	(void) addr;
	(void) cipher;
}

static void auth_request_radius_psk(void *ctx, const u8 *addr, int key_mgmt,
				    const u8 *anonce, const u8 *eapol,
				    size_t eapol_len)
{
	(void) ctx;
	(void) addr;
	(void) key_mgmt;
	(void) anonce;
	(void) eapol;
	(void) eapol_len;
}

static int auth_get_drv_flags(void *ctx, u64 *drv_flags, u64 *drv_flags2)
{
	(void) ctx;
	(void) drv_flags;
	(void) drv_flags2;
	return -1;
}

static int auth_remove_pmkid(void *ctx, const u8 *sta_addr, const u8 *pmkid)
{
	(void) ctx;
	(void) sta_addr;
	(void) pmkid;
	return 0;
}

static bool auth_first_sta_seen_mbssid(void *ctx, int vlan_id)
{
	(void) ctx;
	(void) vlan_id;
	return false;
}

/* The supplicant's callbacks, its reach to the driver. */
static void sta_set_state(void *ctx, enum wpa_states state)
{
	struct wpa_test_rig *rig = ctx;

	rig->sta_state = state;
}

static enum wpa_states sta_get_state(void *ctx)
{
	struct wpa_test_rig *rig = ctx;

	return rig->sta_state;
}

static void sta_deauthenticate(void *ctx, u16 reason_code)
{
	(void) ctx;
	(void) reason_code;
}

static void sta_reconnect(void *ctx)
{
	(void) ctx;
}

static int sta_set_key(void *ctx, int link_id, enum wpa_alg alg,
		       const u8 *addr, int key_idx, int set_tx, const u8 *seq,
		       size_t seq_len, const u8 *key, size_t key_len,
		       enum key_flag key_flag)
{
	struct wpa_test_rig *rig = ctx;

	(void) link_id;
	(void) seq;
	(void) seq_len;
	record_sta_key(rig, alg, addr, key_idx, set_tx, key, key_len, key_flag);
	return 0;
}

static void *sta_get_network_ctx(void *ctx)
{
	/* A NULL network makes upstream discard message 1 as missing SSID
	 * configuration. The rig is the identity of this one PSK network. */
	return ctx;
}

static int sta_get_bssid(void *ctx, u8 *bssid)
{
	struct wpa_test_rig *rig = ctx;

	os_memcpy(bssid, rig->ap_addr, ETH_ALEN);
	return 0;
}

static int sta_ether_send(void *ctx, const u8 *dest, u16 proto, const u8 *buf,
			  size_t len)
{
	struct wpa_test_rig *rig = ctx;

	(void) dest;
	(void) proto;
	if (len > sizeof(rig->to_auth))
		return -1;
	os_memcpy(rig->to_auth, buf, len);
	rig->to_auth_len = len;
	rig->to_auth_pending = 1;
	if (rig->n_cap < 8 && len <= WPA_TEST_FRAME_MAX) {
		os_memcpy(rig->cap[rig->n_cap], buf, len);
		rig->cap_len[rig->n_cap] = len;
		rig->n_cap++;
	}
	return 0;
}

static int sta_get_beacon_ie(void *ctx)
{
	(void) ctx;
	return -1;
}

static void sta_cancel_auth_timeout(void *ctx)
{
	(void) ctx;
}

static u8 *sta_alloc_eapol(void *ctx, u8 type, const void *data, u16 data_len,
			   size_t *msg_len, void **data_pos)
{
	struct ieee802_1x_hdr *hdr;

	(void) ctx;
	*msg_len = sizeof(*hdr) + data_len;
	hdr = os_malloc(*msg_len);
	if (!hdr)
		return NULL;
	hdr->version = 2;
	hdr->type = type;
	hdr->length = host_to_be16(data_len);
	if (data)
		os_memcpy(hdr + 1, data, data_len);
	else
		os_memset(hdr + 1, 0, data_len);
	if (data_pos)
		*data_pos = hdr + 1;
	return (u8 *) hdr;
}

static int sta_add_pmkid(void *ctx, void *network_ctx, const u8 *bssid,
			 const u8 *pmkid, const u8 *fils_cache_id,
			 const u8 *pmk, size_t pmk_len, u32 pmk_lifetime,
			 u8 pmk_reauth_threshold, int akmp)
{
	(void) ctx;
	(void) network_ctx;
	(void) bssid;
	(void) pmkid;
	(void) fils_cache_id;
	(void) pmk;
	(void) pmk_len;
	(void) pmk_lifetime;
	(void) pmk_reauth_threshold;
	(void) akmp;
	return 0;
}

static int sta_remove_pmkid(void *ctx, void *network_ctx, const u8 *bssid,
			    const u8 *pmkid, const u8 *fils_cache_id)
{
	(void) ctx;
	(void) network_ctx;
	(void) bssid;
	(void) pmkid;
	(void) fils_cache_id;
	return 0;
}

static int sta_mlme_setprotection(void *ctx, const u8 *addr,
				  int protection_type, int key_type)
{
	(void) ctx;
	(void) addr;
	(void) protection_type;
	(void) key_type;
	return 0;
}

/* ----------------------------------------------------------------- the rig */

int wpa_test_pmk(const char *passphrase, u8 pmk[PMK_LEN])
{
	return pbkdf2_sha1(passphrase, (const u8 *) WPA_TEST_SSID,
			   os_strlen(WPA_TEST_SSID), 4096, pmk, PMK_LEN);
}

void wpa_test_sta_callbacks(struct wpa_sm_ctx *ctx, struct wpa_test_rig *rig)
{
	ctx->ctx = rig;
	ctx->msg_ctx = rig;
	ctx->set_state = sta_set_state;
	ctx->get_state = sta_get_state;
	ctx->deauthenticate = sta_deauthenticate;
	ctx->reconnect = sta_reconnect;
	ctx->set_key = sta_set_key;
	ctx->get_network_ctx = sta_get_network_ctx;
	ctx->get_bssid = sta_get_bssid;
	ctx->ether_send = sta_ether_send;
	ctx->get_beacon_ie = sta_get_beacon_ie;
	ctx->cancel_auth_timeout = sta_cancel_auth_timeout;
	ctx->alloc_eapol = sta_alloc_eapol;
	ctx->add_pmkid = sta_add_pmkid;
	ctx->remove_pmkid = sta_remove_pmkid;
	ctx->mlme_setprotection = sta_mlme_setprotection;
}

void wpa_test_rig_init(struct wpa_test_rig *rig, int proto, int pairwise,
		       int group, const u8 *ap_pmk, const u8 *sta_pmk,
		       const u8 *ap_addr, const u8 *sta_addr)
{
	os_memset(rig, 0, sizeof(*rig));
	rig->proto = proto;
	rig->pairwise = pairwise;
	rig->group = group;
	rig->key_mgmt = WPA_KEY_MGMT_PSK;
	os_memcpy(rig->ap_addr, ap_addr, ETH_ALEN);
	os_memcpy(rig->sta_addr, sta_addr, ETH_ALEN);
	os_memcpy(rig->ap_pmk, ap_pmk, PMK_LEN);
	rig->ap_pmk_len = PMK_LEN;
	os_memcpy(rig->sta_pmk, sta_pmk, PMK_LEN);
	rig->sta_pmk_len = PMK_LEN;

	rig->auth_cb.logger = auth_logger;
	rig->auth_cb.disconnect = auth_disconnect;
	rig->auth_cb.mic_failure_report = auth_mic_failure_report;
	rig->auth_cb.psk_failure_report = auth_psk_failure_report;
	rig->auth_cb.set_eapol = auth_set_eapol;
	rig->auth_cb.get_eapol = auth_get_eapol;
	rig->auth_cb.get_psk = auth_get_psk;
	rig->auth_cb.get_msk = auth_get_msk;
	rig->auth_cb.set_key = auth_set_key;
	rig->auth_cb.get_seqnum = auth_get_seqnum;
	rig->auth_cb.send_eapol = auth_send_eapol;
	rig->auth_cb.get_sta_count = auth_get_sta_count;
	rig->auth_cb.for_each_sta = auth_for_each_sta;
	rig->auth_cb.for_each_auth = auth_for_each_auth;
	rig->auth_cb.send_ether = auth_send_ether;
	rig->auth_cb.send_oui = auth_send_oui;
	rig->auth_cb.channel_info = auth_channel_info;
	rig->auth_cb.update_vlan = auth_update_vlan;
	rig->auth_cb.get_sta_tx_params = auth_get_sta_tx_params;
	rig->auth_cb.store_ptksa = auth_store_ptksa;
	rig->auth_cb.clear_ptksa = auth_clear_ptksa;
	rig->auth_cb.request_radius_psk = auth_request_radius_psk;
	rig->auth_cb.get_drv_flags = auth_get_drv_flags;
	rig->auth_cb.remove_pmkid = auth_remove_pmkid;
	rig->auth_cb.first_sta_seen_mbssid = auth_first_sta_seen_mbssid;

	wpa_test_sta_callbacks(&rig->sta_ctx, rig);
}

int wpa_test_rig_start(struct wpa_test_rig *rig)
{
	struct wpa_auth_config conf;
	const u8 *ap_ie;
	size_t ap_ie_len, sta_ie_len;

	/* The state machine owns its context and frees it at its end. */
	{
		struct wpa_sm_ctx *ctx = os_memdup(&rig->sta_ctx, sizeof(rig->sta_ctx));
		if (!ctx)
			return -1;
		rig->sta = wpa_sm_init(ctx);
		if (!rig->sta) {
			os_free(ctx);
			return -1;
		}
	}
	wpa_sm_set_param(rig->sta, WPA_PARAM_PROTO, (unsigned int) rig->proto);
	wpa_sm_set_param(rig->sta, WPA_PARAM_PAIRWISE, (unsigned int) rig->pairwise);
	wpa_sm_set_param(rig->sta, WPA_PARAM_GROUP, (unsigned int) rig->group);
	wpa_sm_set_param(rig->sta, WPA_PARAM_KEY_MGMT, (unsigned int) rig->key_mgmt);
	wpa_sm_set_param(rig->sta, WPA_PARAM_RSN_ENABLED,
			 (unsigned int) (rig->proto == WPA_PROTO_RSN));
	wpa_sm_set_own_addr(rig->sta, rig->sta_addr);
	wpa_sm_set_pmk(rig->sta, rig->sta_pmk, rig->sta_pmk_len, NULL, NULL);

	os_memset(&conf, 0, sizeof(conf));
	conf.wpa = rig->proto;
	conf.wpa_key_mgmt = rig->key_mgmt;
	conf.wpa_pairwise = rig->pairwise;
	conf.wpa_group = rig->group;
	conf.rsn_pairwise = rig->pairwise;
	conf.eapol_version = 2;
	conf.ieee80211w = NO_MGMT_FRAME_PROTECTION;
	conf.rsn_override_omit_rsnxe = 1;
	conf.disable_pmksa_caching = 1;
	conf.wpa_group_update_count = 4;
	conf.wpa_pairwise_update_count = 4;

	rig->auth = wpa_init(rig->ap_addr, &conf, &rig->auth_cb, rig);
	if (!rig->auth)
		return -1;
	if (wpa_init_keys(rig->auth) < 0)
		return -1;

	ap_ie = wpa_auth_get_wpa_ie(rig->auth, &ap_ie_len);
	if (!ap_ie || ap_ie_len > sizeof(rig->ap_ie))
		return -1;
	os_memcpy(rig->ap_ie, ap_ie, ap_ie_len);
	rig->ap_ie_len = ap_ie_len;
	if (rig->proto == WPA_PROTO_RSN)
		wpa_sm_set_ap_rsn_ie(rig->sta, rig->ap_ie, rig->ap_ie_len);
	else
		wpa_sm_set_ap_wpa_ie(rig->sta, rig->ap_ie, rig->ap_ie_len);

	sta_ie_len = sizeof(rig->sta_ie);
	if (wpa_sm_set_assoc_wpa_ie_default(rig->sta, rig->sta_ie,
					    &sta_ie_len) < 0)
		return -1;
	rig->sta_ie_len = sta_ie_len;

	rig->auth_sm = wpa_auth_sta_init(rig->auth, rig->sta_addr, NULL);
	if (!rig->auth_sm)
		return -1;
	if (wpa_validate_wpa_ie(rig->auth, rig->auth_sm, 0,
				rig->sta_ie, rig->sta_ie_len,
				NULL, 0, NULL, 0, NULL, 0, NULL, false) !=
	    WPA_IE_OK)
		return -1;
	if (wpa_auth_sta_associated(rig->auth, rig->auth_sm) != 0)
		return -1;

	wpa_sm_notify_assoc(rig->sta, rig->ap_addr);
	return 0;
}

void wpa_test_rig_deinit(struct wpa_test_rig *rig)
{
	if (rig->auth_sm) {
		wpa_auth_sta_deinit(rig->auth_sm);
		rig->auth_sm = NULL;
	}
	if (rig->sta) {
		wpa_sm_deinit(rig->sta);
		rig->sta = NULL;
	}
	if (rig->auth) {
		wpa_deinit(rig->auth);
		rig->auth = NULL;
	}
	rig->auth_sm = NULL;
}

int wpa_test_rig_pump(struct wpa_test_rig *rig, int steps)
{
	int n = 0;
	int i;

	for (i = 0; i < steps; i++) {
		int did = 0;

		if (rig->to_auth_pending) {
			rig->to_auth_pending = 0;
			wpa_receive(rig->auth, rig->auth_sm, rig->to_auth,
				    rig->to_auth_len);
			did = 1;
		}
		if (rig->to_sta_pending) {
			rig->to_sta_pending = 0;
			wpa_sm_rx_eapol(rig->sta, rig->ap_addr, rig->to_sta,
					rig->to_sta_len, FRAME_NOT_ENCRYPTED);
			did = 1;
		}
		if (!did)
			did = run_timeout();
		if (!did)
			break;
		n++;
	}
	return n;
}

void wpa_test_sta_set_snonce(struct wpa_test_rig *rig, const u8 *snonce)
{
	os_memcpy(rig->sta->snonce, snonce, WPA_NONCE_LEN);
	rig->sta->renew_snonce = 0;
}
