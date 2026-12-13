/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * wpa_handshake_test.c - the WPA handshake host tests (design record 0036,
 * step 7): the supplicant's state machine (src/rsn_supp/wpa.c) against an
 * authenticator built from hostapd's src/ap, over the in-memory wire of
 * wpa_auth_glue.c. It checks WPA2-PSK with CCMP and WPA-PSK with TKIP, a
 * wrong passphrase refused, a message 3 sent again (its replay counter, the
 * key reinstallation guard and its MIC each held), a group rekey with the
 * same group key installed once, and the recorded frames of the CCMP
 * handshake replayed against the supplicant alone.
 */
#include "utils/includes.h"
#include "utils/common.h"
#include "utils/wpa_debug.h"
#include "common/wpa_common.h"
#include "common/eapol_common.h"
#include "crypto/sha1.h"
#include "rsn_supp/wpa.h"
#include "ap/wpa_auth.h"
#include "ap/wpa_auth_i.h"
#include "wpa_auth_glue.h"

#include <stdio.h>

#include "wifi_fixture.h"


static int failures;
static int checks;

#define CHECK(cond) do { \
	checks++; \
	if (!(cond)) { \
		printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); \
		failures++; \
	} \
} while (0)

#define RECORD_FILE "qa/wpa_handshake_rec.hex"

static const u8 ap_addr[ETH_ALEN] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 };
static const u8 sta_addr[ETH_ALEN] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x02 };

/* The last key a side set with a given flag bit, newest first. */
static const struct wpa_test_key *find_key(const struct wpa_test_key *keys,
					   int n, enum key_flag flag)
{
	int i;

	for (i = n - 1; i >= 0; i--)
		/* Upstream also calls set_key with ALG_NONE to delete a key. */
		if (keys[i].alg != WPA_ALG_NONE && keys[i].key_len &&
		    (keys[i].key_flag & flag) == flag)
			return &keys[i];
	return NULL;
}

static const struct wpa_test_key *auth_pairwise(const struct wpa_test_rig *rig)
{
	return find_key(rig->key_auth, rig->n_key_auth, KEY_FLAG_PAIRWISE);
}

static const struct wpa_test_key *auth_group(const struct wpa_test_rig *rig)
{
	return find_key(rig->key_auth, rig->n_key_auth, KEY_FLAG_GROUP);
}

static const struct wpa_test_key *sta_pairwise(const struct wpa_test_rig *rig)
{
	/* The full install carries TX; the earlier RX-only install does not. */
	return find_key(rig->key_sta, rig->n_key_sta,
			(enum key_flag) (KEY_FLAG_PAIRWISE | KEY_FLAG_TX));
}

static const struct wpa_test_key *sta_group(const struct wpa_test_rig *rig)
{
	return find_key(rig->key_sta, rig->n_key_sta, KEY_FLAG_GROUP);
}

static int sta_pairwise_count(const struct wpa_test_rig *rig)
{
	int i, n = 0;

	for (i = 0; i < rig->n_key_sta; i++)
		if ((rig->key_sta[i].key_flag &
		     (KEY_FLAG_PAIRWISE | KEY_FLAG_TX)) ==
		    (KEY_FLAG_PAIRWISE | KEY_FLAG_TX))
			n++;
	return n;
}

static int sta_group_count(const struct wpa_test_rig *rig)
{
	int i, n = 0;

	for (i = 0; i < rig->n_key_sta; i++)
		if (rig->key_sta[i].key_flag & KEY_FLAG_GROUP)
			n++;
	return n;
}

/* Upstream swaps the station's TKIP Michael TX/RX keys for the driver's
 * direction, in both the PTK and the GTK; compare the corresponding keys. */
static int temporal_equal(const struct wpa_test_key *a,
			  const struct wpa_test_key *s)
{
	if (!a || !s || a->alg != s->alg || a->key_len != s->key_len)
		return 0;
	if (a->alg != WPA_ALG_TKIP)
		return os_memcmp(a->key, s->key, a->key_len) == 0;
	return a->key_len == 32 &&
		os_memcmp(a->key, s->key, 16) == 0 &&
		os_memcmp(a->key + 16, s->key + 24, 8) == 0 &&
		os_memcmp(a->key + 24, s->key + 16, 8) == 0;
}

/* The two sides' temporal keys (the part each sets) agree. */
static int pairwise_equal(const struct wpa_test_rig *rig)
{
	const struct wpa_test_key *a = auth_pairwise(rig);
	const struct wpa_test_key *s = sta_pairwise(rig);

	return temporal_equal(a, s);
}

/* The group keys are the same bytes, the supplicant's TKIP MIC keys being
 * given to the driver in the opposite order from the authenticator's. */
static int group_equal(const struct wpa_test_rig *rig, int tkip)
{
	const struct wpa_test_key *a = auth_group(rig);
	const struct wpa_test_key *s = sta_group(rig);

	if (!a || !s || a->key_len != s->key_len)
		return 0;
	if (!tkip)
		return os_memcmp(a->key, s->key, a->key_len) == 0;
	if (a->key_len != 32)
		return 0;
	return os_memcmp(a->key, s->key, 16) == 0 &&
		os_memcmp(a->key + 16, s->key + 24, 8) == 0 &&
		os_memcmp(a->key + 24, s->key + 16, 8) == 0;
}

/* Run one rig to quiescence. */
static void run(struct wpa_test_rig *rig)
{
	wpa_test_rig_pump(rig, 100);
}

/* A completed WPA2-PSK CCMP or WPA-PSK TKIP handshake, keys checked. */
static void test_live(struct wpa_test_rig *rig, int tkip)
{
	CHECK(wpa_test_rig_start(rig) == 0);
	run(rig);
	CHECK(rig->sta_state == WPA_COMPLETED);
	CHECK(pairwise_equal(rig));
	CHECK(group_equal(rig, tkip));
}

/* The recorded exchanges: capture the four frames of one live CCMP handshake
 * to a hex file (CRLF), then replay message 1 and message 3 against a fresh
 * supplicant alone and hold it to the recorded answers. */
static int hexval(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static void write_record(const u8 frames[4][WPA_TEST_FRAME_MAX],
			 const size_t lens[4])
{
	FILE *f = fopen(RECORD_FILE, "wb");
	size_t i, j;

	CHECK(f != NULL);
	if (!f)
		return;
	for (i = 0; i < 4; i++) {
		for (j = 0; j < lens[i]; j++)
			fprintf(f, "%02x", frames[i][j]);
		fputs("\r\n", f);
	}
	fclose(f);
}

static int read_record(u8 frames[4][WPA_TEST_FRAME_MAX], size_t lens[4])
{
	FILE *f = fopen(RECORD_FILE, "rb");
	int i;

	if (!f)
		return -1;
	for (i = 0; i < 4; i++) {
		size_t len = 0;
		int c;

		while ((c = fgetc(f)) != EOF && c != '\n' && c != '\r') {
			int hi = hexval(c);
			int lo;

			if (hi < 0) {
				fclose(f);
				return -1;
			}
			lo = fgetc(f);
			if (lo == EOF || hexval(lo) < 0 || len >= WPA_TEST_FRAME_MAX) {
				fclose(f);
				return -1;
			}
			frames[i][len++] = (u8) ((hi << 4) | hexval(lo));
		}
		if (len == 0) {
			fclose(f);
			return -1;
		}
		if (c == '\r')
			fgetc(f);	/* the LF of the CRLF */
		lens[i] = len;
	}
	fclose(f);
	return 0;
}

/* A supplicant alone, set up as the CCMP handshake's station, its SNonce
 * taken from the recorded message 2 so its PTK matches the recording. */
static void setup_replay(struct wpa_test_rig *rig, const u8 *pmk,
			 const u8 *msg2, const u8 *ap_ie, size_t ap_ie_len)
{
	const u8 *snonce;
	size_t ie_len;

	os_memset(rig, 0, sizeof(*rig));
	rig->proto = WPA_PROTO_RSN;
	rig->pairwise = WPA_CIPHER_CCMP;
	rig->group = WPA_CIPHER_CCMP;
	rig->key_mgmt = WPA_KEY_MGMT_PSK;
	os_memcpy(rig->ap_addr, ap_addr, ETH_ALEN);
	os_memcpy(rig->sta_addr, sta_addr, ETH_ALEN);
	os_memcpy(rig->ap_pmk, pmk, PMK_LEN);
	rig->ap_pmk_len = PMK_LEN;
	os_memcpy(rig->sta_pmk, pmk, PMK_LEN);
	rig->sta_pmk_len = PMK_LEN;
	wpa_test_sta_callbacks(&rig->sta_ctx, rig);

	/* The state machine owns its context and frees it at its end. */
	rig->sta = wpa_sm_init(os_memdup(&rig->sta_ctx, sizeof(rig->sta_ctx)));
	CHECK(rig->sta != NULL);
	wpa_sm_set_param(rig->sta, WPA_PARAM_PROTO, WPA_PROTO_RSN);
	wpa_sm_set_param(rig->sta, WPA_PARAM_PAIRWISE, WPA_CIPHER_CCMP);
	wpa_sm_set_param(rig->sta, WPA_PARAM_GROUP, WPA_CIPHER_CCMP);
	wpa_sm_set_param(rig->sta, WPA_PARAM_KEY_MGMT, WPA_KEY_MGMT_PSK);
	wpa_sm_set_param(rig->sta, WPA_PARAM_RSN_ENABLED, 1);
	wpa_sm_set_own_addr(rig->sta, rig->sta_addr);
	wpa_sm_set_pmk(rig->sta, rig->sta_pmk, rig->sta_pmk_len, NULL, NULL);

	/* Use the live AP's IE, including its RSN capabilities. */
	ie_len = sizeof(rig->sta_ie);
	CHECK(wpa_sm_set_assoc_wpa_ie_default(rig->sta, rig->sta_ie,
					    &ie_len) == 0);
	CHECK(wpa_sm_set_ap_rsn_ie(rig->sta, ap_ie, ap_ie_len) == 0);

	wpa_sm_notify_assoc(rig->sta, rig->ap_addr);

	/* The recorded SNonce stands in for the station's, so the PTK of the
	 * replay is the recording's; notify_assoc set renew_snonce, so set the
	 * nonce after it. */
	snonce = msg2 + sizeof(struct ieee802_1x_hdr) +
		offsetof(struct wpa_eapol_key, key_nonce);
	wpa_test_sta_set_snonce(rig, snonce);
}

int main(void)
{
	char ssid[17], passphrase[25], wrongPassphrase[25];
	u8 pmk[PMK_LEN];
	u8 wrong_pmk[PMK_LEN];
	struct wpa_test_rig rig;
	struct wpa_test_rig replay;
	u8 frames[4][WPA_TEST_FRAME_MAX];
	size_t lens[4];
	u8 ap_ie[256];
	size_t ap_ie_len;
	struct wpa_test_key recorded_ptk, recorded_gtk, old_gtk;
	int i;

	WifiFixture(ssid, 16, 1);
	WifiFixture(passphrase, 24, 2);
	WifiFixture(wrongPassphrase, 24, 3);
	alarm(60);
	wpa_debug_level = MSG_ERROR;
	wpa_test_random_reset();
	CHECK(wpa_test_pmk(ssid, passphrase, pmk) == 0);
	CHECK(wpa_test_pmk(ssid, wrongPassphrase, wrong_pmk) == 0);

	/* (a) WPA2-PSK CCMP, and its four frames recorded. */
	wpa_test_rig_init(&rig, WPA_PROTO_RSN, WPA_CIPHER_CCMP, WPA_CIPHER_CCMP,
			  pmk, pmk, ap_addr, sta_addr);
	CHECK(wpa_test_rig_start(&rig) == 0);
	run(&rig);
	CHECK(rig.sta_state == WPA_COMPLETED);
	CHECK(pairwise_equal(&rig));
	CHECK(group_equal(&rig, 0));
	CHECK(rig.n_cap == 4);
	if (rig.n_cap != 4 || !sta_pairwise(&rig) || !sta_group(&rig)) {
		wpa_test_rig_deinit(&rig);
		return 1;
	}
	recorded_ptk = *sta_pairwise(&rig);
	recorded_gtk = *sta_group(&rig);
	ap_ie_len = rig.ap_ie_len;
	os_memcpy(ap_ie, rig.ap_ie, ap_ie_len);
	for (i = 0; i < 4; i++) {
		os_memcpy(frames[i], rig.cap[i], rig.cap_len[i]);
		lens[i] = rig.cap_len[i];
	}
	wpa_test_rig_deinit(&rig);

	/* (f) replay the recorded frames against the supplicant alone. */
	write_record(frames, lens);
	CHECK(read_record(frames, lens) == 0);
	setup_replay(&replay, pmk, frames[1], ap_ie, ap_ie_len);
	CHECK(wpa_sm_rx_eapol(replay.sta, replay.ap_addr, frames[0], lens[0],
			      FRAME_NOT_ENCRYPTED) >= 0);
	CHECK(replay.to_auth_pending == 1);
	CHECK(replay.to_auth_len == lens[1]);
	CHECK(os_memcmp(replay.to_auth, frames[1], lens[1]) == 0);
	replay.to_auth_pending = 0;
	CHECK(wpa_sm_rx_eapol(replay.sta, replay.ap_addr, frames[2], lens[2],
			      FRAME_NOT_ENCRYPTED) >= 0);
	CHECK(replay.to_auth_pending == 1);
	CHECK(replay.to_auth_len == lens[3]);
	CHECK(os_memcmp(replay.to_auth, frames[3], lens[3]) == 0);
	CHECK(replay.sta_state == WPA_COMPLETED);
	CHECK(temporal_equal(&recorded_ptk, sta_pairwise(&replay)));
	CHECK(temporal_equal(&recorded_gtk, sta_group(&replay)));
	wpa_test_rig_deinit(&replay);

	/* (b) WPA-PSK TKIP. */
	wpa_test_rig_init(&rig, WPA_PROTO_WPA, WPA_CIPHER_TKIP, WPA_CIPHER_TKIP,
			  pmk, pmk, ap_addr, sta_addr);
	test_live(&rig, 1);
	wpa_test_rig_deinit(&rig);

	/* (c) a wrong passphrase: message 2's MIC refused, no key set. */
	wpa_test_rig_init(&rig, WPA_PROTO_RSN, WPA_CIPHER_CCMP, WPA_CIPHER_CCMP,
			  pmk, wrong_pmk, ap_addr, sta_addr);
	CHECK(wpa_test_rig_start(&rig) == 0);
	run(&rig);
	CHECK(rig.sta_state != WPA_COMPLETED);
	CHECK(auth_pairwise(&rig) == NULL);
	CHECK(sta_pairwise(&rig) == NULL);
	CHECK(rig.n_cap == 2);
	CHECK(rig.n_key_sta == 0);
	CHECK(sta_group(&rig) == NULL);
	wpa_test_rig_deinit(&rig);

	/* (d) message 3 sent again. */
	wpa_test_rig_init(&rig, WPA_PROTO_RSN, WPA_CIPHER_CCMP, WPA_CIPHER_CCMP,
			  pmk, pmk, ap_addr, sta_addr);
	CHECK(wpa_test_rig_start(&rig) == 0);
	run(&rig);
	CHECK(rig.sta_state == WPA_COMPLETED);
	CHECK(sta_pairwise_count(&rig) == 1);

	/* (d) This association's message 3, same replay counter: dropped. */
	wpa_sm_rx_eapol(rig.sta, rig.ap_addr, rig.cap[2], rig.cap_len[2],
			FRAME_NOT_ENCRYPTED);
	CHECK(rig.to_auth_pending == 0);
	CHECK(sta_pairwise_count(&rig) == 1);

	/* (d) the authenticator's message 3 retransmitted: answered again, the
	 * key not installed twice. */
	CHECK(wpa_auth_resend_m3(rig.auth_sm, NULL, NULL, NULL) == 0);
	CHECK(rig.to_sta_pending == 1);
	/* Inspect message 4 before the pump delivers it to the authenticator. */
	rig.to_sta_pending = 0;
	CHECK(wpa_sm_rx_eapol(rig.sta, rig.ap_addr, rig.to_sta,
			      rig.to_sta_len, FRAME_NOT_ENCRYPTED) == 1);
	CHECK(rig.to_auth_pending == 1);
	CHECK(rig.to_auth_len == rig.cap_len[3]);
	/* Message 4 has the original reply's flags and the new message 3's
	 * replay counter. Its MIC is recalculated for that counter. */
	CHECK(os_memcmp(rig.to_auth + sizeof(struct ieee802_1x_hdr) +
			offsetof(struct wpa_eapol_key, key_info),
			rig.cap[3] + sizeof(struct ieee802_1x_hdr) +
			offsetof(struct wpa_eapol_key, key_info), 2) == 0);
	CHECK(os_memcmp(rig.to_auth + sizeof(struct ieee802_1x_hdr) +
			offsetof(struct wpa_eapol_key, replay_counter),
			rig.to_sta + sizeof(struct ieee802_1x_hdr) +
			offsetof(struct wpa_eapol_key, replay_counter),
			WPA_REPLAY_COUNTER_LEN) == 0);
	/* Its MIC verified with the authenticator's own KCK, derived on that
	 * side from the PMK, the addresses and the nonces: the authenticator,
	 * already done, drops the frame before its own check. */
	{
		struct wpa_state_machine *a = rig.auth_sm;
		u8 frame[WPA_TEST_FRAME_MAX], want[WPA_EAPOL_KEY_MIC_MAX_LEN];
		size_t mic_len = wpa_mic_len(a->wpa_key_mgmt, a->pmk_len, a->hash_alg);
		size_t at = sizeof(struct ieee802_1x_hdr) + sizeof(struct wpa_eapol_key);
		u16 info;

		CHECK(rig.to_auth_len <= sizeof(frame) && at + mic_len <= rig.to_auth_len);
		os_memcpy(frame, rig.to_auth, rig.to_auth_len);
		os_memset(frame + at, 0, mic_len);
		info = WPA_GET_BE16(frame + sizeof(struct ieee802_1x_hdr) +
				    offsetof(struct wpa_eapol_key, key_info));
		CHECK(wpa_eapol_key_mic(a->PTK.kck, a->PTK.kck_len, a->wpa_key_mgmt, a->hash_alg,
					info & WPA_KEY_INFO_TYPE_MASK, frame,
					rig.to_auth_len, want) == 0);
		CHECK(os_memcmp(want, rig.to_auth + at, mic_len) == 0);
	}
	CHECK(sta_pairwise_count(&rig) == 1);
	run(&rig);

	/* (d) a message 3 with a bad MIC: dropped. */
	CHECK(wpa_auth_resend_m3(rig.auth_sm, NULL, NULL, NULL) == 0);
	CHECK(rig.to_sta_pending == 1);
	/* In 2.12 the variable-length MIC follows the key structure. */
	rig.to_sta[sizeof(struct ieee802_1x_hdr) +
		   sizeof(struct wpa_eapol_key)] ^= 0x01;
	wpa_sm_rx_eapol(rig.sta, rig.ap_addr, rig.to_sta, rig.to_sta_len,
			FRAME_NOT_ENCRYPTED);
	rig.to_sta_pending = 0;
	CHECK(rig.to_auth_pending == 0);
	CHECK(sta_pairwise_count(&rig) == 1);
	wpa_test_rig_deinit(&rig);

	/* (e) a group rekey: the new group key set, the same one given twice
	 * installed once. */
	wpa_test_rig_init(&rig, WPA_PROTO_RSN, WPA_CIPHER_CCMP, WPA_CIPHER_CCMP,
			  pmk, pmk, ap_addr, sta_addr);
	CHECK(wpa_test_rig_start(&rig) == 0);
	run(&rig);
	CHECK(sta_group_count(&rig) == 1);
	os_memset(&old_gtk, 0, sizeof(old_gtk));
	if (sta_group(&rig))
		old_gtk = *sta_group(&rig);
	/* Unlike the testing-only wpa_gtk_rekey, this schedules the real
	 * group state machine, including message 1 and message 2. */
	CHECK(wpa_auth_rekey_gtk(rig.auth) == 0);
	run(&rig);
	CHECK(rig.n_cap == 6);
	CHECK(rig.to_sta_pending == 0 && rig.to_auth_pending == 0);
	CHECK(rig.sta_state == WPA_COMPLETED);
	CHECK(sta_group_count(&rig) == 2);
	CHECK(!temporal_equal(&old_gtk, sta_group(&rig)));
	CHECK(group_equal(&rig, 0));
	CHECK(wpa_auth_resend_group_m1(rig.auth_sm, NULL, NULL, NULL) == 0);
	CHECK(rig.to_sta_pending == 1);
	run(&rig);
	CHECK(rig.n_cap == 8);
	CHECK(sta_group_count(&rig) == 2);
	CHECK(group_equal(&rig, 0));
	wpa_test_rig_deinit(&rig);

	printf("%s: %d WPA handshake checks\n", failures ? "FAIL" : "PASS", checks);
	return failures ? 1 : 0;
}
