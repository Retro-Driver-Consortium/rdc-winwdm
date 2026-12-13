#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build the unaltered program test, then require every altered copy to fail.
Run with --cc to choose GCC, and optional copy names to select cases.
The original sources are never written.
"""
import argparse
import contextlib
import os
from pathlib import Path
import subprocess
import tempfile

SRC = Path(__file__).resolve().parent.parent
UP = SRC / 'wpa/upstream/src'
PROG = SRC / 'wpa/prog'
CRYPTO = ['sha1.c', 'sha1-internal.c', 'sha1-pbkdf2.c', 'sha1-prf.c',
          'md5.c', 'md5-internal.c', 'rc4.c', 'aes-internal.c',
          'aes-internal-dec.c', 'aes-unwrap.c']
DEFS = ['-DCONFIG_CRYPTO_INTERNAL', '-DINTERNAL_SHA1', '-DINTERNAL_MD5', '-DINTERNAL_AES']
# Each replacement has one occurrence, to make a changed source fail closed.
COPIES = [
    ('passphrase-limit', 'ui', 'n <= 63', 'n <= 64'),
    ('host-busy-lost', 'ui', 'result == WKWPA_ERR_STATE || hostResult != WKWPA_OK', '(void) hostResult, 1'),
    ('host-state-kept', 'ui', 'result == WKWPA_ERR_STATE || hostResult', 'hostResult'),
    ('key-mgmt-not-noted', 'ui', 'status->securityGiven = 1;', ''),
    ('run-rewritten', 'ui', 'state == WKUI_RUN_UNKNOWN || state == (on ? WKUI_RUN_ON : WKUI_RUN_OFF)', 'state == WKUI_RUN_UNKNOWN'),
    ('run-not-read-back', 'ui', '    return ops->Read(ctx);\n}', '    return on ? WKUI_RUN_ON : WKUI_RUN_OFF;\n}'),
    ('connecting-empty-name', 'ui', 'if (length) sprintf(buf, words[8], ssid);', 'if (1) sprintf(buf, words[8], ssid);'),
    ('connected-keeps-failure', 'ui', 'return event && event_is(event, "CTRL-EVENT-CONNECTED");', 'return event && event_is(event, "CTRL-EVENT-CONNECTED-");'),
    ('not-found-event-prefix', 'ui',
     'return event && event_is(event, "CTRL-EVENT-NETWORK-NOT-FOUND");',
     'return event && strstr(event, "CTRL-EVENT-NETWORK-NOT-FOUND") == event;'),
    ('drain-allows-busy', 'ui',
     'return result == WKUI_DRAIN_FAILED || result == WKUI_DRAIN_DONE;',
     'return result != WKUI_DRAIN_SHUTDOWN;'),
    ('saved-reply-accepts-invalid-bssid', 'ui', 'if (!savedBssid(v[2]))',
     'if (!savedBssid("any"))'),
    ('saved-reply-ignores-enabled', 'ui', 'return disabled;', 'return disabled || 1;'),
    ('saved-reply-caps-absence-check', 'ui', 'if (!savedDisabled(v[3]))',
     'if (!savedDisabled(v[3]) || ++count == WKUI_SAVED_MAX)'),
    ('saved-reply-accepts-malformed-flags', 'ui', 'if (!savedDisabled(v[3]))',
     'if (!savedDisabled(v[3]) && !strstr(v[3], "[DISABLED]"))'),
    ('saved-reply-matches-partial-flag', 'ui', 'flags - start == 9 && !strncmp(start, "DISABLED", 8)',
     '!strncmp(start, "DISABLED", 8)'),
    ('saved-reply-assumes-long-list-complete', 'ui', 'length >= 4096 - 256', 'length >= WKUI_REPLY_MAX'),
    ('passphrase-short', 'ui', 'n >= 8', 'n >= 7'),
    ('hex-computed', 'ui', 'if (kind == WKUI_KEY_HEX64) {', 'if (kind == WKUI_KEY_HEX64 && 0) {'),
    ('pmk-twice', 'ui', 'rc = WkWpaPmk(key, ssid, ssidLength, pmk);', 'WkWpaPmk(key, ssid, ssidLength, pmk); rc = WkWpaPmk(key, ssid, ssidLength, pmk);'),
    ('allow-terminate', 'ui', '"WKWPA_SELECT", "WKWPA_INFO", "EVENTS"', '"WKWPA_SELECT", "WKWPA_INFO", "EVENTS", "TERMINATE"'),
    ('sae-only', 'ui', 'if (strstr(bracket, "SAE")) sae = 1;', 'if (strstr(bracket, "SAE")) return WKUI_SEC_WPA2;'),
    ('transition', 'ui', 'if (strstr(bracket, "PSK")) return WKUI_SEC_WPA2;', 'if (strstr(bracket, "PSK") && !strstr(bracket, "SAE")) return WKUI_SEC_WPA2;'),
    ('ring-slot', 'ui', 'ring->line[ring->last % WKUI_RING_COUNT]', 'ring->line[(ring->last+1) % WKUI_RING_COUNT]'),
    ('ring-oldest', 'ui', 'ring->last - WKUI_RING_COUNT + 1', 'ring->last - WKUI_RING_COUNT + 2'),
    ('ace-order', 'sd', 'systemMask, out->systemSid)', 'systemMask, out->adminsSid)'),
    ('ace-flags', 'sd', '((unsigned char *)ace)[1] = inherit;\n    if (!ops->GetAce', '((unsigned char *)ace)[1] = 0;\n    if (!ops->GetAce'),
    ('dacl-default', 'sd', 'out->sd, 1, out->acl, 0)', 'out->sd, 1, out->acl, 1)'),
    ('sid-leak', 'sd', 'if (sd->systemSid) ops->FreeSid(sd->systemSid);', 'if (sd->systemSid) { }'),
    ('wep-hex10', 'ui', 'n == 10 || n == 26', 'n == 26'),
    ('duplicate-signal', 'ui', 'if (signal_rank(item.signal) > signal_rank(items[i].signal))', 'if (signal_rank(item.signal) < signal_rank(items[i].signal))'),
    ('signal-rank', 'ui', 'return signal ? signal : -2147483647 - 1;', 'return signal;'),
    ('ssid-hex', 'ui', 'i += 2;', 'i += 1;'),
    ('wipe', 'ui', 'while (length--) *p++ = 0;', 'while (length--) *p++ = 1;'),
    ('ssid-length', 'ui', 'if (n == WKUI_SSID_MAX)', 'if (n == WKUI_SSID_MAX-1)'),
    ('automatic', 'ui', 'n->automatic ? 0 : 1', 'n->automatic ? 1 : 0'),
    ('proto', 'ui', '? "WPA RSN" : "WPA"', '? "RSN" : "WPA"'),
    ('status-connected', 'ui', 'status->state = WKUI_STATE_CONNECTED;', 'status->state = WKUI_STATE_CONNECTING;'),
    ('failure-key', 'ui', '"reason=15"', '"reason=16"'),
    ('events-number', 'ui', 'return decimal(command, &n) ? n : 0;', 'return decimal(command, &n) ? n+1 : 0;'),
    ('sd-revision', 'sd', 'out->sd, WKSD_SD_REVISION)', 'out->sd, WKSD_ACL_REVISION)'),
    ('acl-revision', 'sd', 'InitializeAcl(out->acl, size, WKSD_ACL_REVISION)', 'InitializeAcl(out->acl, size, WKSD_SD_REVISION)'),
    ('acl-size', 'sd', 'size = 8 +', 'size = 12 +'),
    ('sd-admin-mask', 'sd', 'adminsMask, out->adminsSid', 'systemMask + 0 * adminsMask, out->adminsSid'),
    ('acl-bound', 'sd', 'a > WKSD_ACL_BYTES-24', 'a > ~0UL'),
    ('wzc-disabled-not-told', 'ui', ': disabled ? WKUI_WZC_DISABLED : WKUI_WZC_FAILED', ': WKUI_WZC_FAILED'),
    ('wzc-stop-before-disable', 'ui', 'if (ops->Disable(ctx, service) &&', 'if ((ops->Disable(ctx, service) || 1) &&'),
    ('wzc-not-active-failed', 'ui', '|| error == 1062UL)) {', ')) {'),
    ('wzc-any-stop-error', 'ui', '|| error == 1062UL)) {', '|| error)) {'),
    ('wzc-service-leak', 'ui', '    ops->Close(ctx, service);\n    ops->Close(ctx, manager);\n    return stopped',
     '    ops->Close(ctx, manager);\n    return stopped'),
    ('wzc-manager-leak', 'ui', '    if (!service) {\n        ops->Close(ctx, manager);\n        return WKUI_WZC_FAILED;',
     '    if (!service) {\n        return WKUI_WZC_FAILED;'),
    ('wzc-unbounded-wait', 'ui', 'if (waited >= WKUI_WZC_STOP_MS) break;', 'if (waited >= 4 * WKUI_WZC_STOP_MS) break;'),
    ('wzc-query-failure-stopped', 'ui', 'if (!ops->Query(ctx, service, &state)) break;',
     'if (!ops->Query(ctx, service, &state)) { stopped = 1; break; }'),
    ('wzc-notice-before-denied', 'ui',
     '    else if (info & WKWPA_INFO_DENIED) s = words[13];\n    else if (info & WKWPA_INFO_WZC) s = words[21];',
     '    else if (info & WKWPA_INFO_WZC) s = words[21];\n    else if (info & WKWPA_INFO_DENIED) s = words[13];'),
    ('wzc-notice-dropped', 'ui', '    else if (info & WKWPA_INFO_WZC) s = words[21];\n', ''),
    ('get-network-any', 'ui', 'if (!strcmp(rest, variables[i])) return 1;', 'return 1;'),
    ('get-network-psk', 'ui', '"priority", "key_mgmt", "wep_key0"', '"priority", "key_mgmt", "wep_key0", "psk"'),
    ('get-network-long-id', 'ui', 'digits > 10 ||', 'digits > 11 ||'),
    ('tray-scan-off', 'ui', 'if (state == WKUI_STATE_SCANNING || state == WKUI_STATE_CONNECTING)',
     'if (state == WKUI_STATE_CONNECTING)'),
    ('tray-connected-busy', 'ui', 'if (state == WKUI_STATE_CONNECTED) return WKUI_TRAY_ON;',
     'if (state == WKUI_STATE_CONNECTED) return WKUI_TRAY_BUSY;'),
]

SERVICE_COPIES = [
    ('pipe-before-host', '    error = makePipes();\n',
     '    report(SERVICE_RUNNING, NO_ERROR, 0, 0);\n    error = makePipes();\n'),
    ('one-pipe-instance', '#define PIPE_INSTANCES 2', '#define PIPE_INSTANCES 1'),
    ('same-pipe-for-both-threads', 'serve, &pipes[i]', 'serve, &pipes[0]'),
    ('close-after-client', '        WkUiWipe(p->command', '        CloseHandle(p->pipe);\n        WkUiWipe(p->command'),
    ('skip-delayed-startup-window', 'if (wait == WAIT_TIMEOUT) {\n        logLine("wait delayed',
     'if (0) {\n        logLine("wait delayed'),
    ('signal-stop-with-command-active', 'if (stopping && !dispatching) SetEvent(hostStop);',
     'if (stopping) SetEvent(hostStop);'),
    ('commands-before-host', 'if (stopping || !hostReady)', 'if (stopping)'),
    ('startup-is-fail', 'stopping ? "FAIL" : WKUI_STARTING_REPLY', '"FAIL"'),
    ('startup-wait-forever', 'SERVICE_START_MS - elapsed);', 'INFINITE);'),
    ('startup-timeout-success', 'else if (wait == WAIT_TIMEOUT) error = ERROR_SERVICE_REQUEST_TIMEOUT;',
     'else if (wait == WAIT_TIMEOUT) error = NO_ERROR;'),
    ('running-before-listeners-ready', '    waits[PIPE_INSTANCES + 1] = listenersReady;',
     '    report(SERVICE_RUNNING, NO_ERROR, 0, 0);\n    waits[PIPE_INSTANCES + 1] = listenersReady;'),
    ('listener-count-from-interlocked-return',
     '            p->ready = TRUE;\n'
     '            for (i = 0; i < PIPE_INSTANCES && pipes[i].ready; ++i)\n'
     '                ;',
     '            {\n'
     '                static volatile LONG readyCount;\n'
     '                i = (unsigned)InterlockedIncrement(&readyCount);\n'
     '            }'),
    ('listener-retries-permanent-error', 'error != ERROR_PIPE_CONNECTED) return error;',
     'error != ERROR_PIPE_CONNECTED) continue;'),
    ('ignore-early-listener-exit', 'return error ? error : ERROR_GEN_FAILURE;', 'return error;'),
    ('omit-first-pipe-flag', 'if (!i) access |= FILE_FLAG_FIRST_PIPE_INSTANCE;',
     'if (i) access |= FILE_FLAG_FIRST_PIPE_INSTANCE;'),
    ('no-first-pipe-fallback', '                access = PIPE_ACCESS_DUPLEX;',
     '                break;'),
    ('retry-pipe-name-collision', 'error != ERROR_NOT_SUPPORTED)) break;',
     'error != ERROR_NOT_SUPPORTED && error != ERROR_ACCESS_DENIED)) break;'),
    ('admins-can-create-pipe', 'GENERIC_ALL, WKUI_PIPE_CLIENT_ACCESS, WKSD_INHERIT_NONE',
     'GENERIC_ALL, GENERIC_ALL, WKSD_INHERIT_NONE'),
    ('no-pipe-owner', 'if (built && !SetSecurityDescriptorOwner(sd.sd, sd.systemSid, FALSE))',
     'if (0 && built && !SetSecurityDescriptorOwner(sd.sd, sd.systemSid, FALSE))'),
    ('status-after-stopped', 'if (!finalizing && serviceStatus.dwCurrentState) sendStatus();',
     'if (serviceStatus.dwCurrentState) sendStatus();'),
    ('stopped-before-pipe-close', '    for (i = 0; i < PIPE_INSTANCES; ++i)\n        if (pipes[i].pipe',
     '    report(SERVICE_STOPPED, error, 0, 0);\n'
     '    for (i = 0; i < PIPE_INSTANCES; ++i)\n        if (pipes[i].pipe'),
    ('stopped-before-trace-join', '    if (!finishTrace()) {',
     '    report(SERVICE_STOPPED, error, 0, 0);\n    if (!finishTrace()) {'),
    ('host-join-forever', 'WaitForSingleObject(hostThread, SERVICE_JOIN_MS)',
     'WaitForSingleObject(hostThread, INFINITE)'),
    ('pipe-join-forever', 'WaitForMultipleObjects(servers, pipeThreads, TRUE, SERVICE_JOIN_MS)',
     'WaitForMultipleObjects(servers, pipeThreads, TRUE, INFINITE)'),
    ('ignore-host-error', 'error = hostResult ? (DWORD)hostResult : ERROR_GEN_FAILURE;',
     'error = hostResult ? NO_ERROR : ERROR_GEN_FAILURE;'),
    ('free-on-abandon', 'if (abandoned) {', 'if (0 && abandoned) {'),
    ('ignore-host-stop-failure', 'if (!WkHostStop()) return ERROR_SERVICE_REQUEST_TIMEOUT;',
     'if (!WkHostStop()) return NO_ERROR;'),
    ('ignore-renewal-join-timeout', '!GetExitCodeThread(hostThread, &hostExit) || hostExit',
     '!GetExitCodeThread(hostThread, &hostExit)'),
    ('stop-signal-outside-lock', '            SetEvent(stopEvent);\n        }\n        LeaveCriticalSection(&statusLock);',
     '        }\n        LeaveCriticalSection(&statusLock);\n        SetEvent(stopEvent);'),
    ('stop-after-pipe-join', 'if (hostStop && !dispatching) SetEvent(hostStop);',
     'if (hostStop && !dispatching && !servers) SetEvent(hostStop);'),
    ('stop-during-dispatch', '            SetEvent(stopEvent);',
     '            SetEvent(stopEvent);\n            SetEvent(hostStop);'),
    ('drain-ignores-stop', 'WaitForSingleObject(stopEvent, SERVICE_POLL_MS) == WAIT_TIMEOUT)',
     '(Sleep(SERVICE_POLL_MS), TRUE))'),
    ('drop-unread-reply', 'while (!stopping && GetTickCount() - start < WKUI_PIPE_IDLE_MS &&',
     'while (!stopping && GetTickCount() - start < 1 &&'),
    ('unregister-short-wait', 'now - start >= SERVICE_STOP_MS + 1000UL',
     'now - start >= 10000UL'),
    ('unbounded-unregister-stall', 'now - progress >= status->dwWaitHint + 1000UL',
     'now - progress >= SERVICE_STOP_MS + 1000UL'),
    ('trace-before-worker', '    if (logThread) WkWpaSetTrace(logLine);',
     '    if (logThread) { WkWpaSetTrace(logLine); writeTrace(NULL); }'),
    ('trace-duplicates-root-separator', "    if (path[length - 1] == '\\\\') --length;\n", ''),
    ('trace-rejects-fitting-path', 'if (length > sizeof(path) - sizeof(suffix))',
     'if (length >= sizeof(path) - sizeof(suffix))'),
    ('trace-no-capacity-check', '!logStopping && logCount < TRACE_SLOTS', '!logStopping'),
]


# The window-free model of record 0126 (wkwpanet.c), each copy shown to fail
# qa/wpanet_test.c.
NET_COPIES = [
    ('net-bars-threshold', 'if (signal >= -62) return 4;', 'if (signal >= -63) return 4;'),
    ('net-bars-quality', 'return (signal + 19) / 20;', 'return signal / 20;'),
    ('net-rows-saved-rank', 'if (a->saved != b->saved) return a->saved;', ''),
    ('net-rows-connected-first', 'return a->state != WKNET_STATE_NONE;', 'return a->state == WKNET_STATE_NONE;'),
    ('net-rows-missing-current', 'if (found || !status', 'if (1 || !status'),
    ('net-rows-last-ignored', 'who = status && status->ssidLength ? status->ssid : last;', 'who = status->ssid;'),
    ('net-rows-security-ignored', 'score = told ? fits(scan[i].security, security) : 0;', 'score = told ? 0 * fits(scan[i].security, security) : 0;'),
    ('net-rows-class-ignored', 'if ((told == WKUI_SEC_OPEN || told == WKUI_SEC_WEP)', 'if (0 && (told == WKUI_SEC_OPEN || told == WKUI_SEC_WEP)'),
    ('net-rows-wrong-class', 'if (!score && told && security >= WKUI_SEC_OPEN && security <= WKUI_SEC_WPA2) continue;', ''),
    ('net-rows-status-unsaved', 'j < savedCount && saved;', 'j < savedCount && saved && i < scanCount;'),
    ('net-rows-duplicate-current', 'if (found || !status', 'if (!status'),
    ('net-rows-connecting-security-ignored', 'status->ssidLength != 0 && status->securityGiven,', '0,'),
    ('net-rows-unknown-security-any', 'if (unique && best >= 0) return -1;', ''),
    ('net-rows-no-connecting-marker', 'row.state = WKNET_STATE_CONNECTING;', 'row.state = WKNET_STATE_NONE;'),
    ('net-rows-unsupported-unmatched', 'security <= WKUI_SEC_WPA2) continue;', 'security <= WKUI_SEC_UNSUPPORTED) continue;'),
    ('net-saved-header-only', 'if (served) return WKNET_SAVED_REFUSED;', 'if (served || 1) return WKNET_SAVED_REFUSED;'),
    ('net-saved-served-fail', 'if (served) return WKNET_SAVED_REFUSED;', 'if (0 && served) return WKNET_SAVED_REFUSED;'),
    ('net-saved-any-reply', 'return *reply ? WKNET_SAVED_REFUSED : WKNET_SAVED_NONE;', 'return WKNET_SAVED_NONE;'),
    ('net-saved-no-header', 'if (!strncmp(reply, header, sizeof(header) - 1)) return WKNET_SAVED_LIST;', 'if (!strncmp(reply, header, 7)) return WKNET_SAVED_LIST;'),
    ('net-saved-fail-only', 'if (!strncmp(reply, "FAIL", 4)) reply += 4;', 'if (strncmp(reply, "FAIL", 4)) return WKNET_SAVED_REFUSED;\r\n    reply += 4;'),
    ('net-priority-nine-digits', 'digits == 10', 'digits == 9'),
    ('net-priority-small-maximum', '2147483648UL : 2147483647UL', '2147483648UL : 2147483646UL'),
    ('net-priority-small-minimum', '2147483648UL : 2147483647UL', '2147483647UL : 2147483647UL'),
    ('net-priority-large-maximum', '2147483648UL : 2147483647UL', '2147483648UL : 2147483648UL'),
    ('net-priority-large-minimum', '2147483648UL : 2147483647UL', '2147483649UL : 2147483647UL'),
    ('net-priority-too-many-digits', 'digits == 10 || n > (limit - digit) / 10UL', 'digits == 11 || n > (limit - digit) / 10UL'),
    ('net-priority-no-bound', 'digits == 10 || n > (limit - digit) / 10UL', 'digits == 11 || n > limit * 100UL'),
    ('net-key-form-first', 'if (!confirm || strcmp(key, confirm)) return WKNET_KEY_MISMATCH;', 'if (0 && (!confirm || strcmp(key, confirm))) return WKNET_KEY_MISMATCH;'),
    ('net-apply-skips-large-priority', 'if (list[order[p]].priority == (long)(remaining - p)) continue;',
     'if (list[order[p]].priority > 999999999L || list[order[p]].priority == (long)(remaining - p)) continue;'),
    ('net-apply-always-renumber', 'if (!preferredBefore(&list[order[p-1]], &list[order[p]])) return 0;',
     'if (!list[order[p]].removed) return 0;'),
    ('net-apply-no-save', 'if (n && !put(cmds, &n, max, "SAVE_CONFIG")) return -1;\r\n    return n;\r\n}\r\n\r\nint WkNetConnectCommands', 'return n;\r\n}\r\n\r\nint WkNetConnectCommands'),
    ('net-apply-disable-inverted', 'list[i].automatic ? 0 : 1', 'list[i].automatic ? 1 : 0'),
    ('net-connect-no-move', 'order[remaining++] = chosen;\r\n    for (i = 0; i < count; i++)\r\n        if (i != chosen)', 'for (i = 0; i < count; i++)\r\n        if (1)'),
    ('net-connect-enable-all', 'if (i == chosen || !list[i].automaticBefore) continue;', 'if (i == chosen) continue;'),
    ('net-connect-tie-skips', 'list[0].priority > list[1].priority', 'list[0].priority >= list[1].priority'),
    ('net-psec-wep-open', 'return !strcmp(wep, "*") ? WKNET_PSEC_WEP : WKNET_PSEC_OPEN;', 'return WKNET_PSEC_OPEN;'),
    ('net-notice-disconnect', '(status->state == WKUI_STATE_NOT_CONNECTED || status->state == WKUI_STATE_UNKNOWN)', '(status->state == WKUI_STATE_NOT_CONNECTED)'),
]


def net_check(cc, work, names):
    source = (PROG / 'wkwpanet.c').read_text(encoding='ascii', newline='')
    copies = [('unaltered net', None, None)] + [c for c in NET_COPIES if not names or c[0] in names]
    exe = work / ('net' + ('.exe' if os.name == 'nt' else ''))
    for name, old, new in copies:
        if old is not None and source.count(old) != 1:
            raise RuntimeError('replacement must match exactly once: ' + name)
        altered = work / 'wkwpanet.c'
        altered.write_bytes((source if old is None else source.replace(old, new, 1)).encode('ascii'))
        rc, out = run([cc, '-iquote', SRC / 'wpa/port', '-I' + str(PROG), '-std=gnu99', '-O2', '-Wall', '-Wextra',
                       '-Werror', SRC / 'qa/wpanet_test.c', altered, PROG / 'wkwpaui.c', '-o', exe])
        if rc:
            if old is None:
                raise RuntimeError(out)
            print('caught ' + name + ' (build)')
            continue
        rc, out = run([exe])
        if old is None and rc:
            raise RuntimeError(out)
        if old is not None and not rc:
            raise RuntimeError('SURVIVED ' + name)
        print(out.strip() if old is None else 'caught ' + name)
    print('%d net altered copies caught' % (len(copies) - 1))


def client_access():
    shared = (PROG / 'wkwpaui.h').read_text(encoding='ascii')
    return ''.join(line + '\n' for line in shared.splitlines()
                   if line.startswith('#define WKUI_PIPE_CLIENT_ACCESS ') or line.startswith('#define WKUI_TRAY_'))


def service_source():
    source = (PROG / 'wkwpasvc.c').read_text(encoding='ascii')
    return client_access() + ''.join(source[source.index(start):source.index(end)] for start, end in [
        ('static CRITICAL_SECTION logLock;', 'static int sdInitialize'),
        ('static const char *serviceImagePath', 'static int registerService'),
        ('#define SERVICE_JOIN_MS', 'static int unregisterService'),
        ('static SERVICE_STATUS_HANDLE statusHandle;', 'int main('),
    ])


CLIENT_COPIES = [
    ('second-launch-no-show', '            ShowWindow(first,IsIconic(first) ? SW_RESTORE : SW_SHOW);\n', ''),
    ('second-launch-no-foreground', '            SetForegroundWindow(first);\n', ''),
    ('second-launch-no-post', '            PostMessageA(first,MSG_OPEN,0,0);\n', ''),
    ('no-initial-scan', '        if (!Closing && IsWindowVisible(hwnd)) RefreshOnOpen();\n', ''),
    ('no-tray-open-scan', '        RefreshOnOpen();\n', ''),
    ('open-scan-ignores-status', ' && StatusState==WKUI_STATE_NOT_CONNECTED', ''),
    ('open-scan-while-connected', 'StatusState==WKUI_STATE_NOT_CONNECTED',
     '(StatusState==WKUI_STATE_NOT_CONNECTED || StatusState==WKUI_STATE_CONNECTED)'),
    ('open-scan-while-connecting', 'StatusState==WKUI_STATE_NOT_CONNECTED',
     '(StatusState==WKUI_STATE_NOT_CONNECTED || StatusState==WKUI_STATE_CONNECTING)'),
    ('tray-open-uses-stale-status', '        ReadStatus();\n        RefreshOnOpen();', '        RefreshOnOpen();'),
    ('initial-scan-before-status', '        if (!Closing) ReadStatus();\n'
     '        if (!Closing && IsWindowVisible(hwnd)) RefreshOnOpen();',
     '        if (!Closing && IsWindowVisible(hwnd)) RefreshOnOpen();\n'
     '        if (!Closing) ReadStatus();'),
    ('trust-any-pipe-owner', 'owner && equal(owner, &system)', 'owner && (equal(owner, &system), TRUE)'),
    ('verify-wrong-pipe-handle', 'query(pipe, OWNER_SECURITY_INFORMATION',
     'query(pipe + 1, OWNER_SECURITY_INFORMATION'),
    ('send-on-other-handle', 'transact(pipe, (LPVOID)command', 'transact(pipe + 1, (LPVOID)command'),
    ('request-create-pipe-access', 'CreateFileA(WKUI_PIPE_NAME, WKUI_PIPE_CLIENT_ACCESS,',
     'CreateFileA(WKUI_PIPE_NAME, WKUI_PIPE_CLIENT_ACCESS | FILE_APPEND_DATA,'),
    ('allow-impersonation-before-verification', 'SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS', '0'),
    ('tray-icon-kept', 'if (TrayIcons[icon]) Tray.hIcon=TrayIcons[icon];', 'if (0) Tray.hIcon=TrayIcons[icon];'),
    ('tray-icon-unchecked', 'if (icon<0 || icon>=WKUI_TRAY_COUNT) icon=WKUI_TRAY_OFF;', ''),
    ('tray-add-first-icon', 'Tray.hIcon=TrayIcons[TrayIcon];', 'Tray.hIcon=TrayIcons[WKUI_TRAY_OFF];'),
    ('tray-large-image', 'IMAGE_ICON,16,16,LR_SHARED)', 'IMAGE_ICON,32,32,LR_SHARED)'),
    ('tray-private-image', 'IMAGE_ICON,16,16,LR_SHARED)', 'IMAGE_ICON,16,16,0)'),
    ('tray-modify-failure-ignored', 'if (!modified) TrayStale=1;', '(void)modified;'),
    ('tray-modify-unguarded', '        AddingTray=1;\n        TrayRestarted=0;\n        TrayStale=0;\n', '        TrayStale=0;\n'),
    ('tray-modify-clears-late', '        TrayStale=0;\n        modified=NotifyIcon(1,&Tray)!=0;\n        if (!modified) TrayStale=1;', '        modified=NotifyIcon(1,&Tray)!=0;\n        TrayStale=!modified;'),
    ('tray-add-old-tip', '                /* A SetState during the failed modify changed the state. */\n                TipText(Tray.szTip,sizeof(Tray.szTip));\n', ''),
    ('tray-stale-add-only', 'if (stale && TrayMayExist) {\n                modifyTried=1;\n                added=NotifyIcon(1,&Tray)!=0;\n            }', ''),
    ('adapter-keeps-last', '        if (NewShell) { WkNewAdapter(0,0); WkNewLastStale(); }', '        if (NewShell) { WkNewAdapter(0,0); if (0) WkNewLastStale(); }'),
    ('tray-add-fail-no-modify', '!added && !modifyTried && TrayMayExist', '!added && !modifyTried && 0'),
    ('tray-stale-not-retried', '(HasTray && !TrayStale)', 'HasTray'),
    ('tray-add-keeps-mark', '                TrayStale=0;\n                added=NotifyIcon(0,&Tray)!=0;', '                added=NotifyIcon(0,&Tray)!=0;'),
    ('tray-stale-lost', 'if (!added && stale) TrayStale=1;', ''),
    ('tray-modify-during-add', 'if (!Closing && AddingTray) TrayStale=1;\n    else if', 'if'),
    ('tray-no-fallback', 'if (!icon) icon=LoadIconA(Instance,MAKEINTRESOURCEA(id));', ''),
]


def client_source():
    window = (PROG / 'wkwpa.c').read_text(encoding='ascii')
    pipe = (PROG / 'wkwpapipe.c').read_text(encoding='ascii')
    dialog = (PROG / 'wkwpadlg.c').read_text(encoding='ascii')
    dialog_header = (PROG / 'wkwpadlg.h').read_text(encoding='ascii')
    second_launch = window[window.index('    if (error==ERROR_ALREADY_EXISTS) {'):
                           window.index('    version=GetVersion(); Is9x=')]
    # The client fixture models HWND as an integer handle.
    second_launch = second_launch.replace('first=NULL;', 'first=0;')
    launcher = '''\nstatic int secondLaunch(DWORD error, HANDLE mutex)
{
    HWND first;
    int attempt;
''' + second_launch + '''    return 1;
}
'''
    drain = dialog[dialog.index('static int drainEvents'):dialog.index('static int selectedRow')]
    app_io = window[window.index('static int DialogSend'):window.index('void WkAppRefresh(void)')]
    return client_access() + launcher + ''.join(source[source.index(start):source.index(end) if end else None]
                                     for source, start, end in [
        (window, '#define MSG_TRAY', '#define MSG_OPEN'),
        (window, '#define MSG_TRY_TRAY', '#define ID_OPEN'),
        (window, 'typedef struct WkTrayData', 'typedef struct Adapter'),
        (window, 'static WkNotifyIcon NotifyIcon;', 'static int Is9x, Family'),
        (window, 'static void Put(int', 'static void SetState'),
        (pipe, 'BOOL pipeRequest(', None),
        (window, '/* RunServices can start', 'static void TrayMenu'),
        (window, 'static void Refresh(void)', 'static void ToggleName(void)'),
        (window, 'static int Decimal(const char *text, unsigned long *value)\n{', 'static int SavedMatch'),
        (window, 'static int ReadSavedReply', 'static void ReadSaved'),
        (window, 'static int Events(void)', 'static void WipeJoin'),
        (window, 'static void Shutdown', 'static void Command'),
        (dialog_header, 'typedef struct WkDlgIo', 'struct WkMain {'),
    ]) + '''
struct WkMain { const WkDlgIo *io; };
''' + drain + app_io


def host_source():
    source = (PROG / 'wkwpahost.c').read_text(encoding='ascii')
    return source[source.index('static void replyText'):source.index('/* IPHLPAPI')]


RANDOM_COPIES = [
    ('random-no-fallback', 'result = fallback_random(buf, len);',
     'result = fallback_random(buf, len); result = -1;'),
    ('random-fallback-with-crypto', 'if (crypto_absent) {\n        result = fallback_random',
     'if (crypto_absent || provider) {\n        result = fallback_random'),
    ('random-fallback-on-acquire-error', 'if (!provider && !crypto_absent && open_provider())\n        goto done;',
     'if (!provider && !crypto_absent && open_provider()) {\n'
     '        if (provider) goto done;\n        crypto_absent = 1;\n    }'),
    ('random-fallback-on-generate-error', '    } else {\n        close_provider();',
     '    } else {\n        result = fallback_random(buf, len);\n        close_provider();'),
    ('random-accept-frozen', 'if (count >= RANDOM_DISTINCT)', 'if (count <= RANDOM_DISTINCT)'),
    ('random-count-requested-delay', '(!delay || count_both_delays)',
     '((void) count_both_delays, 1)'),
    ('random-accept-rtm-major', 'version.dwMajorVersion != 4 || ', ''),
    ('random-omit-rtm-long-deltas', '(!delay || count_both_delays)',
     '((void) count_both_delays, !delay)'),
    ('random-count-zero-delta', '&& sample.delta && count < RANDOM_DISTINCT',
     '&& count < RANDOM_DISTINCT'),
    ('random-reject-exactly-four', 'if (count >= RANDOM_DISTINCT)',
     'if (count > RANDOM_DISTINCT)'),
    ('random-ignore-sampler-hash-error', 'result = legacy_sha256_finish(&hash, seed);',
     '{ memset(seed, 0, SHA256_MAC_LEN); legacy_sha256_finish(&hash, seed); result = 0; }'),
    ('random-accept-backward', '|| sample.after.QuadPart < sample.before.QuadPart', ''),
    ('random-short-sampling', '#define RANDOM_SAMPLES 512', '#define RANDOM_SAMPLES 128'),
    ('random-skip-reseed', 'if (!counter || sample_entropy(counter, seed, is_win95_rtm(kernel)))',
     'if (!counter || (drbg.seeded ? (memset(seed, 0, sizeof(seed)), 0) : '
     'sample_entropy(counter, seed, is_win95_rtm(kernel))))'),
    ('random-constant-output', 'memcpy(buf, drbg.value, n);', 'memset(buf, 0x42, n);'),
    ('random-wrong-update-separator', 'const unsigned char *parts[] = { drbg.value, &separator, seed };',
     'separator = 0;\n    const unsigned char *parts[] = { drbg.value, &separator, seed };'),
    ('random-leave-failed-output', '        forced_memzero(buf, len);', ''),
    ('random-absent-with-partial-exports', 'if (!generate && !acquire && !release)',
     'if (!generate)'),
    ('random-absent-with-no-acquire', 'if (!generate && !acquire && !release)',
     'if (!acquire && !release)'),
    ('random-absent-on-dll-load-error', 'if (!crypto_module)\n        return -1;',
     'if (!crypto_module) { crypto_absent = 1; return 0; }'),
    ('random-accept-three-deltas', 'if (count >= RANDOM_DISTINCT)',
     'if (count >= RANDOM_DISTINCT - 1)'),
    ('random-mix-logged-thread', '    legacy_sha256_init(&hash);\n    for (i',
     '    DWORD thread = GetCurrentThreadId();\n'
     '    legacy_sha256_init(&hash);\n'
     '    legacy_sha256_add(&hash, &thread, sizeof(thread));\n    for (i'),
    ('random-log-seed', '    if (!drbg.seeded) {',
     '    WkWpaTrace("random source", "seed", seed[0], seed[1], seed[2]);\n    if (!drbg.seeded) {'),
    ('random-log-output', '        memcpy(buf, drbg.value, n);',
     '        WkWpaTrace("random source", "output", drbg.value[0], 0, 0);\n'
     '        memcpy(buf, drbg.value, n);'),
    ('random-log-sample', '        sample.previous = sample.after.QuadPart;',
     '        WkWpaTrace("random source", "sample", sample.before.QuadPart, 0, 0);\n'
     '        sample.previous = sample.after.QuadPart;'),
    ('random-debug-dump', '{ (void) level; (void) title; (void) buf; (void) len; }',
     '{ upstream_##name(level, title, buf, len); }'),
    ('random-no-post-update', 'result = drbg_update(0, NULL);', 'result = 0;'),
    ('random-leave-state-on-failure', '    if (result)\n        forced_memzero(&drbg, sizeof(drbg));',
     '    if (result) drbg.seeded = 0;'),
    ('random-no-teardown-wipe', '    crypto_absent = 0;\n    forced_memzero(&drbg, sizeof(drbg));',
     '    crypto_absent = 0;'),
    ('random-no-compression-wipe', '        hash->state[i] += v[i];\n    forced_memzero(&scratch, sizeof(scratch));',
     '        hash->state[i] += v[i];'),
    ('random-no-hmac-wipe', 'done:\n    forced_memzero(&scratch, sizeof(scratch));',
     'done:'),
    ('random-no-sampler-hash-wipe', '    forced_memzero(&hash, sizeof(hash));', ''),
    ('random-no-sampler-wipe', '    forced_memzero(&sample, sizeof(sample));', ''),
    ('random-no-seed-wipe', '    forced_memzero(seed, sizeof(seed));', ''),
    ('random-trace-every-request', '    return random_bytes(buf, len, NULL);',
     '    WkWpaTrace("random source", "extra", 0, 0, 0);\n    return random_bytes(buf, len, NULL);'),
    ('random-omit-startup-trace', '    WkWpaTrace("random source", source, 0, 0, 0);',
     '    if (0) WkWpaTrace("random source", source, 0, 0, 0);'),
]


def random_source():
    source = (SRC / 'wpa/port/wkwpaos.c').read_text(encoding='ascii')
    source = source[source.index('#define RANDOM_SAMPLES'):source.index('int os_daemonize')]
    # Inject an error from the real hash finalization when requested by the test.
    line = '    hash->block[hash->used++] = 0x80;'
    assert source.count(line) == 1
    return source.replace(line, '    if (fail_hash_finish()) return -1;\n' + line)


def random_log_source():
    source = (SRC / 'wpa/port/wkwpalog.c').read_text(encoding='ascii')
    return source + '''
int os_get_time(struct os_time *time)
{
    (void) time;
    return -1;
}

void bin_clear_free(void *buf, size_t size)
{
    if (buf) {
        forced_memzero(buf, size);
        free(buf);
    }
}

void wpaprog_capture_log(FILE *file)
{
    out_file = file;
}
'''


RANDOM_LOG_SEPARATOR = '\n/* End of random fixture. */\n'


def program_check(cc, work, names, program, source, mutations, flags=()):
    test = SRC / ('qa/wpaprog_%s_test.c' % program)
    header = work / ('wpaprog_%s_under_test.h' % program)
    exe = work / (program + ('.exe' if os.name == 'nt' else ''))
    copies = [('unaltered ' + program, None, None)] + [
        case for case in mutations if not names or case[0] in names]
    for name, old, new in copies:
        if old is not None and source.count(old) != 1:
            raise RuntimeError('replacement must match exactly once: ' + name)
        altered = source if old is None else source.replace(old, new, 1)
        link = []
        if program == 'client':
            flags = ['-iquote', SRC / 'wpa/port', '-I' + str(PROG)]
            link = [PROG / 'wkwpaui.c']
        standard = '-std=c99'
        if program == 'random':
            standard = '-std=gnu99'
            altered, logger = altered.split(RANDOM_LOG_SEPARATOR)
            log_source = work / 'random_log.c'
            log_object = work / 'random_log.o'
            log_source.write_text(logger, encoding='ascii')
            rc, out = run([cc, standard, '-DCONFIG_DEBUG_FILE', '-w', *flags,
                           '-c', log_source, '-o', log_object])
            if rc:
                raise RuntimeError(out)
            link = [log_object]
        header.write_text(altered, encoding='ascii')
        rc, out = run([cc, standard, '-Wall', '-Wextra', '-Werror',
                       '-I' + str(work), test, *flags, *link, '-o', exe])
        if rc:
            raise RuntimeError(out)
        rc, out = run([exe])
        if old is None and rc:
            raise RuntimeError(out)
        if old is not None and not rc:
            raise RuntimeError('SURVIVED ' + name)
        print(out.strip() if old is None else 'caught ' + name)
    print('%d %s altered copies caught' % (len(copies) - 1, program))


def run(cmd):
    p = subprocess.run([str(a) for a in cmd], capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def prepare(cc, work):
    inc = ['-isystem', UP, '-isystem', UP / 'utils']
    flags = DEFS + inc + ['-std=gnu99', '-O2']
    native = os.name == 'nt'
    if native:
        # Native GCC can exercise the same crypto using dead-section removal;
        # the Unix OS utilities are not needed by PBKDF2.
        flags += ['-DCONFIG_NATIVE_WINDOWS', '-ffunction-sections', '-fdata-sections']
    objs = []
    sources = [UP / 'crypto' / f for f in CRYPTO]
    sources += [UP / 'utils' / f for f in ['common.c', 'wpa_debug.c']]
    if not native:
        sources += [UP / 'utils/os_unix.c']
    for i, source in enumerate(sources):
        obj = work / ('crypto%d.o' % i)
        rc, out = run([cc] + flags + ['-w', '-c', source, '-o', obj])
        if rc:
            raise RuntimeError(out)
        objs.append(obj)
    (work / 'wpaprog_host_under_test.h').write_text(host_source(), encoding='ascii')
    obj = work / 'test.o'
    rc, out = run([cc] + flags + ['-I' + str(work), '-I' + str(PROG), '-iquote', str(SRC / 'wpa/port'),
                                  '-Wall', '-Wextra', '-Werror', '-c', SRC / 'qa/wpaprog_test.c', '-o', obj])
    if rc:
        raise RuntimeError(out)
    objs.append(obj)
    return flags, objs


def build_and_run(cc, work, flags, objs, ui, sd):
    own = []
    for name, source in [('ui', ui), ('sd', sd)]:
        obj = work / (name + '.o')
        alloc = ['-Dmalloc=wpaprog_malloc'] if name == 'ui' else []
        rc, out = run([cc] + flags + alloc + ['-I' + str(PROG), '-iquote', str(SRC / 'wpa/port'),
                                    '-Wall', '-Wextra', '-Werror', '-c', source, '-o', obj])
        if rc:
            return None, out
        own.append(obj)
    exe = work / ('test.exe' if os.name == 'nt' else 'test')
    link = ['-Wl,--gc-sections'] if os.name == 'nt' else []
    rc, out = run([cc] + objs + own + link + ['-o', exe])
    if rc:
        return None, out
    return run([exe])


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--cc', default='gcc')
    p.add_argument('--work-dir', help='keep build files in this directory')
    p.add_argument('--service-header', type=Path, help='write the service test fixture')
    p.add_argument('--client-header', type=Path, help='write the client test fixture')
    p.add_argument('--host-header', type=Path, help='write the host command fixture')
    p.add_argument('--random-header', type=Path, help='write the random test fixture')
    p.add_argument('--random-log', type=Path, help='write the debug log fixture')
    p.add_argument('names', nargs='*')
    args = p.parse_args()
    if args.service_header:
        args.service_header.write_text(service_source(), encoding='ascii')
        return 0
    if args.client_header:
        args.client_header.write_text(client_source(), encoding='ascii')
        return 0
    if args.host_header:
        args.host_header.write_text(host_source(), encoding='ascii')
        return 0
    if args.random_header:
        args.random_header.write_text(random_source(), encoding='ascii')
        return 0
    if args.random_log:
        args.random_log.write_text(random_log_source(), encoding='ascii')
        return 0
    unknown = set(args.names) - {c[0] for c in COPIES + SERVICE_COPIES + CLIENT_COPIES + RANDOM_COPIES + NET_COPIES}
    if unknown:
        p.error('unknown copies: ' + ', '.join(sorted(unknown)))
    ui = (PROG / 'wkwpaui.c').read_text(encoding='ascii')
    sd = (PROG / 'wkwpasd.c').read_text(encoding='ascii')
    if args.work_dir:
        Path(args.work_dir).mkdir(parents=True, exist_ok=True)
    context = contextlib.nullcontext(args.work_dir) if args.work_dir else tempfile.TemporaryDirectory()
    with context as tmp:
        work = Path(tmp)
        try:
            if not args.names or any(c[0] in args.names for c in SERVICE_COPIES):
                program_check(args.cc, work, args.names, 'service', service_source(), SERVICE_COPIES)
            if not args.names or any(c[0] in args.names for c in CLIENT_COPIES):
                program_check(args.cc, work, args.names, 'client', client_source(), CLIENT_COPIES)
            if not args.names or any(c[0] in args.names for c in NET_COPIES):
                net_check(args.cc, work, args.names)
            if not args.names or any(c[0] in args.names for c in RANDOM_COPIES):
                flags = ['-O2', '-isystem', UP, '-isystem', UP / 'utils', '-iquote', SRC / 'wpa/port']
                if os.name == 'nt':
                    flags.append('-DCONFIG_NATIVE_WINDOWS')
                program_check(args.cc, work, args.names, 'random',
                              random_source() + RANDOM_LOG_SEPARATOR + random_log_source(),
                              RANDOM_COPIES, flags)
            flags, objs = prepare(args.cc, work)
        except RuntimeError as e:
            print(e)
            return 1
        rc, out = build_and_run(args.cc, work, flags, objs, PROG / 'wkwpaui.c', PROG / 'wkwpasd.c')
        print(out, end='')
        if rc != 0:
            print('The unaltered sources must build and pass first.')
            return 1
        caught = total = 0
        for name, which, old, new in COPIES:
            if args.names and name not in args.names:
                continue
            original = ui if which == 'ui' else sd
            if original.count(old) != 1:
                print(name + ': replacement must match exactly once')
                return 1
            altered = work / 'altered.c'
            altered.write_text(original.replace(old, new), encoding='ascii', newline='\n')
            rc, out = build_and_run(args.cc, work, flags, objs,
                                    altered if which == 'ui' else PROG / 'wkwpaui.c',
                                    altered if which == 'sd' else PROG / 'wkwpasd.c')
            total += 1
            if rc != 0:
                caught += 1
                print('caught ' + name + (' (build)' if rc is None else ' (test)'))
            else:
                print('SURVIVED ' + name)
        print('%d of %d altered copies caught' % (caught, total))
        return int(caught != total)


if __name__ == '__main__':
    raise SystemExit(main())
