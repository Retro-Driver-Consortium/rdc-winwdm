# The WPA handshake: the supplicant's state machine against the build host's authenticator

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was built for design record 0036, step 7 (roadmap task 6.9; section 5's handshake host tests), and what each check holds. Run on the build host under WSL in `make check`: 68 checks pass, and the six altered copies of section 3 are each caught (`make wpa-handshake-alter`). Nothing here was read in a guest.

## 1. What is built

The authenticator is hostapd's `src/ap`, taken from the same wpa_supplicant 2.12 archive as the supplicant: `wpa_auth.c` and `wpa_auth_ie.c`, their headers `wpa_auth.h`, `wpa_auth_i.h` and `wpa_auth_ie.h`, and what those need, `ieee802_11.h`, `pmksa_cache_auth.h`, `eapol_auth/eapol_auth_sm.h`, `radius/radius.h` and `utils/state_machine.h`, each byte for byte but for CRLF (`docs/legal-provenance.md`, "The supplicant"). The supplicant's state machine is `src/rsn_supp/wpa.c` and its neighbours, already arrived.

`src/qa/wpa_auth_glue.c` is this repository's own: the callbacks the two sides reach their drivers through (`struct wpa_auth_callbacks` and `struct wpa_sm_ctx`) over an in-memory wire, a fixed passphrase's PMK made with `pbkdf2_sha1` from upstream, and the stubs hostapd's full build would give the authenticator around the state machine: the event loop's timers (due timers run during the pump, which neither sleeps nor advances the time to force a later one), the random pool (a fixed sequence, so the recorded exchange is the same bytes each run), and the PMKSA cache (always empty, as a PSK handshake with caching off is).

`src/qa/wpa_handshake_test.c` (built by `src/mk/wpa.mk`, run by `make check`; `qa/wpa_auth_glue.c` and the test built with `-Wall -Wextra -Werror`, the upstream files with `-w` as they came) runs the checks below, prints `FAIL file:line` on each failure, ends `PASS: n WPA handshake checks` or exits 1, and holds a 60-second alarm. Each check that reads the supplicant's message 3 uses the fixed PMK, addresses `020000000001` and `020000000002`, and the SSID `test-ssid` with passphrase `test-passphrase`.

## 2. What each check holds

- **(a) WPA2-PSK with CCMP.** The 4-way handshake runs to completion: the supplicant reaches `WPA_COMPLETED`; the temporal keys the two sides gave their drivers are the same bytes; the group key is the same bytes.
- **(b) WPA-PSK with TKIP.** The same, and the group key held against the supplicant's TKIP order of the two MIC keys (the driver's order), the authenticator storing them the other way round.
- **(c) A wrong passphrase.** The supplicant's PMK differs from the authenticator's; message 2 is refused by the authenticator (its MIC does not verify), so no message 3 is sent and neither side sets a pairwise key.
- **(d) Message 3 sent again.** After (a) completes: the recorded message 3 replayed is dropped by the supplicant's replay counter check (no message 4); the authenticator's message 3 sent again is answered with message 4, its flags the first reply's, its replay counter the new message 3's and its MIC verified with the authenticator's own KCK, but the pairwise key is not installed twice (the reinstallation guard); a message 3 with one MIC byte flipped is dropped.
- **(e) A group rekey.** After (a) completes, a rekey makes a new group key, which the two sides agree on after the group key handshake; the same group key given twice is installed once.
- **(f) The recorded exchange.** The four frames of (a) are written to `qa/wpa_handshake_rec.hex` (hex, CRLF) and read back, then message 1 and message 3 are replayed against a supplicant alone whose SNonce is the recording's; its message 2 and message 4 are held byte for byte to the recording, and it completes.

## 3. The altered copies

`python3 qa/wpa_handshake_alter.py` (`make wpa-handshake-alter`) copies the supplicant's `src/rsn_supp/wpa.c` five times, each with one rule of the state machine changed, and holds each to `wpa_handshake_test` failing. The unaltered files are built first and must pass.

| Copy | What it changes | Caught |
|---|---|---|
| `m3-replay-counter` | the supplicant's message 3 replay counter check removed | caught |
| `ptk-reinstall-guard` | the key reinstallation guard removed | caught |
| `m3-mic` | the MIC check of message 3 removed | caught |
| `gtk-install-skip` | the GTK install skipped | caught |
| `gtk-reinstall-guard` | the GTK reinstallation guard removed | caught |
| `m4-again-mic` | the MIC of the message 4 answering a repeated message 3 corrupted | caught |
