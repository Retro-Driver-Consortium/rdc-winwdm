/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <mmsystem.h>
#include "wkrt.h"
#include "soak_analysis.h"
#include "qa_number.h"
#include "wave_soak.h"

#define RING 8
#define BUFFERS_PER_SECOND 8
#define LATE_MS 20
#define TIMEOUT_MS 5000

typedef DWORD (WINAPI *CLOCK_MS)(void);
typedef struct {
    DWORD at, bytes;
} COMPLETION;
typedef struct {
    WAVEHDR headers[RING];
    COMPLETION *log;
    BYTE *data;
    DWORD submitted, finished, bytes, late, maxLate, start;
    unsigned prepared;
    BOOL closed;
} RING_STATE;
typedef struct {
    RING_STATE play, record;
    HWAVEOUT out;
    HWAVEIN in;
    HANDLE event;
    CLOCK_MS clock;
    unsigned long seconds, rate, bits, channels, hz;
    DWORD total, align, capacity, errors, firstError;
    BYTE *window;
    SOAK_WINDOW *windows;
    DWORD windowCount, windowBytes;
    unsigned zeroTail[2];
    const char *failure;
} SOAK;

static BOOL mm(SOAK *s, const char *call, MMRESULT code)
{
    if (!code) return TRUE;
    if (!s->errors++) s->firstError = code;
    printf("SOAK ERROR call=%s mmsyserr=%u\n", call, code);
    return FALSE;
}

static DWORD frameAt(const SOAK *s, DWORD n)
{
    return (n / BUFFERS_PER_SECOND) * s->rate + (n % BUFFERS_PER_SECOND) * s->rate / BUFFERS_PER_SECOND;
}

static DWORD dueAt(const SOAK *s, DWORD n)
{
    return (DWORD)(1000.0 * frameAt(s, n) / s->rate + 0.5);
}

static BOOL enqueue(SOAK *s, RING_STATE *ring, BOOL input)
{
    DWORD index = ring->submitted;
    DWORD first = frameAt(s, index), frames = frameAt(s, index + 1) - first;
    WAVEHDR *hdr = &ring->headers[index % RING];
    hdr->dwBufferLength = frames * s->align;
    hdr->dwBytesRecorded = 0;
    if (!input) SoakTone((BYTE *)hdr->lpData, frames, first, s->rate, s->bits, s->channels, s->hz);
    if (!(input ? mm(s, "waveInAddBuffer", waveInAddBuffer(s->in, hdr, sizeof(*hdr))) :
                  mm(s, "waveOutWrite", waveOutWrite(s->out, hdr, sizeof(*hdr))))) return FALSE;
    ++ring->submitted;
    return TRUE;
}

static BOOL prime(SOAK *s, RING_STATE *ring, BOOL input)
{
    unsigned i;
    ring->data = malloc(s->capacity * RING);
    ring->log = malloc(s->total * sizeof(*ring->log));
    if (!ring->data || !ring->log) {
        s->failure = "allocation";
        return FALSE;
    }
    for (i = 0; i < RING; ++i) {
        WAVEHDR *hdr = &ring->headers[i];
        hdr->lpData = (LPSTR)ring->data + i * s->capacity;
        hdr->dwBufferLength = s->capacity;
        if (!(input ? mm(s, "waveInPrepareHeader", waveInPrepareHeader(s->in, hdr, sizeof(*hdr))) :
                      mm(s, "waveOutPrepareHeader", waveOutPrepareHeader(s->out, hdr, sizeof(*hdr)))))
            return FALSE;
        ++ring->prepared;
        if (!enqueue(s, ring, input)) return FALSE;
    }
    return TRUE;
}

static BOOL complete(SOAK *s, RING_STATE *ring, BOOL input)
{
    DWORD at, bytes, due;
    BOOL windowReady = FALSE;
    WAVEHDR *hdr = &ring->headers[ring->finished % RING];
    if (!(hdr->dwFlags & WHDR_DONE)) {
        if (s->clock() - ring->start > dueAt(s, ring->finished + 1) + TIMEOUT_MS) {
            s->failure = input ? "record-timeout" : "play-timeout";
            return FALSE;
        }
        return TRUE;
    }
    at = s->clock() - ring->start;
    bytes = input ? hdr->dwBytesRecorded : hdr->dwBufferLength;
    if (bytes > hdr->dwBufferLength || bytes % s->align || !bytes) {
        s->failure = "invalid-buffer-size";
        return FALSE;
    }
    ring->log[ring->finished].at = at;
    ring->log[ring->finished++].bytes = bytes;
    ring->bytes += bytes;
    due = dueAt(s, ring->finished);
    if (at > due && at - due > ring->maxLate) ring->maxLate = at - due;
    if (at > due + LATE_MS) ++ring->late;
    if (input) {
        DWORD remaining = s->rate * s->align - s->windowBytes;
        DWORD take = bytes < remaining ? bytes : remaining;
        memcpy(s->window + s->windowBytes, hdr->lpData, take);
        s->windowBytes += take;
        windowReady = s->windowBytes == s->rate * s->align;
        /* Save the next window's prefix before the driver can overwrite it. */
        if (windowReady && bytes > take) memcpy(s->window + s->windowBytes, hdr->lpData + take, bytes - take);
        if (windowReady) s->windowBytes = bytes - take;
    }
    if (ring->submitted < s->total && !enqueue(s, ring, input)) return FALSE;
    if (windowReady) {
        s->windows[s->windowCount++] = SoakAnalyze(s->window, s->rate, s->bits,
                                                   s->channels, s->hz, s->zeroTail);
        memmove(s->window, s->window + s->rate * s->align, s->windowBytes);
    }
    return TRUE;
}

static void release(SOAK *s, RING_STATE *ring, BOOL input)
{
    unsigned i;
    if (input) mm(s, "waveInReset", waveInReset(s->in));
    else mm(s, "waveOutReset", waveOutReset(s->out));
    for (i = 0; i < ring->prepared; ++i) {
        WAVEHDR *hdr = &ring->headers[i];
        if (input) mm(s, "waveInUnprepareHeader", waveInUnprepareHeader(s->in, hdr, sizeof(*hdr)));
        else mm(s, "waveOutUnprepareHeader", waveOutUnprepareHeader(s->out, hdr, sizeof(*hdr)));
    }
    ring->closed = input ? mm(s, "waveInClose", waveInClose(s->in)) :
                     mm(s, "waveOutClose", waveOutClose(s->out));
    if (ring->closed) free(ring->data);
    /* If close failed, the driver may still own the header and data. */
}

static void logRing(const SOAK *s, const RING_STATE *ring, const char *name)
{
    DWORD i;
    for (i = 0; i < ring->finished; ++i)
        printf("SOAK BUFFER %s index=%lu guest_ms=%lu due_ms=%lu late_ms=%ld bytes=%lu\n",
               name, i + 1, ring->log[i].at, dueAt(s, i + 1),
               (long)ring->log[i].at - (long)dueAt(s, i + 1), ring->log[i].bytes);
}

static DWORD elapsed(const RING_STATE *ring)
{
    return ring->finished ? ring->log[ring->finished - 1].at : 0;
}

static int runSoak(SOAK *s, BOOL play, BOOL record)
{
    WAVEFORMATEX f;
    HMODULE winmm = GetModuleHandle("WINMM.DLL");
    DWORD i, expected, playMs, recordMs, playClockBytes, recordClockBytes;
    BOOL ok;
    if (winmm) s->clock = (CLOCK_MS)GetProcAddress(winmm, "timeGetTime");
    if (!s->clock) s->clock = GetTickCount;
    memset(&f, 0, sizeof(f));
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = (WORD)s->channels;
    f.nSamplesPerSec = s->rate;
    f.wBitsPerSample = (WORD)s->bits;
    f.nBlockAlign = (WORD)(s->channels * s->bits / 8);
    f.nAvgBytesPerSec = f.nSamplesPerSec * f.nBlockAlign;
    s->align = f.nBlockAlign;
    s->capacity = ((s->rate + BUFFERS_PER_SECOND - 1) / BUFFERS_PER_SECOND) * s->align;
    s->total = s->seconds * BUFFERS_PER_SECOND;
    s->event = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (!s->event) {
        s->failure = "event";
        goto done;
    }
    if (play) {
        if (!mm(s, "waveOutOpen", waveOutOpen(&s->out, 0, &f, (DWORD)s->event, 0, CALLBACK_EVENT))) {
            s->out = NULL;
            goto done;
        }
        if (!mm(s, "waveOutPause", waveOutPause(s->out)) || !prime(s, &s->play, FALSE)) goto done;
    }
    if (record) {
        s->window = malloc(f.nAvgBytesPerSec + s->capacity);
        s->windows = malloc(s->seconds * sizeof(*s->windows));
        if (!s->window || !s->windows) {
            s->failure = "allocation";
            goto done;
        }
        if (!mm(s, "waveInOpen", waveInOpen(&s->in, 0, &f, (DWORD)s->event, 0, CALLBACK_EVENT))) {
            s->in = NULL;
            goto done;
        }
        if (!prime(s, &s->record, TRUE)) goto done;
        s->record.start = s->clock();
        if (!mm(s, "waveInStart", waveInStart(s->in))) goto done;
    }
    if (play) {
        s->play.start = s->clock();
        if (!mm(s, "waveOutRestart", waveOutRestart(s->out))) goto done;
    }
    while ((play && s->play.finished < s->total) || (record && s->record.finished < s->total)) {
        DWORD completed = s->play.finished + s->record.finished;
        if (play && s->play.finished < s->total && !complete(s, &s->play, FALSE)) break;
        if (record && s->record.finished < s->total && !complete(s, &s->record, TRUE)) break;
        if (completed == s->play.finished + s->record.finished &&
            WaitForSingleObject(s->event, LATE_MS) == WAIT_FAILED) {
            s->failure = "wait";
            break;
        }
    }
done:
    if (s->in) release(s, &s->record, TRUE);
    if (s->out) release(s, &s->play, FALSE);
    /* The event and the static headers remain valid through process exit. */
    if (s->event && (!s->in || s->record.closed) && (!s->out || s->play.closed))
        CloseHandle(s->event);
    logRing(s, &s->play, "play");
    logRing(s, &s->record, "record");
    expected = f.nAvgBytesPerSec * s->seconds;
    playMs = elapsed(&s->play);
    recordMs = elapsed(&s->record);
    playClockBytes = (DWORD)((double)f.nAvgBytesPerSec * playMs / 1000 + 0.5);
    recordClockBytes = (DWORD)((double)f.nAvgBytesPerSec * recordMs / 1000 + 0.5);
    ok = !s->failure && !s->errors &&
         (!play || (s->play.finished == s->total && s->play.bytes == expected)) &&
         (!record || (s->record.finished == s->total && s->windowCount == s->seconds &&
                      SoakByteRate(s->record.bytes, f.nAvgBytesPerSec, recordMs)));
    for (i = 0; i < s->windowCount; ++i) {
        SOAK_WINDOW w = s->windows[i];
        BOOL pass = SoakWindowPass(w, s->rate, s->hz);
        printf("SOAK WINDOW index=%lu tone_millihz=%lu zero_frames=%lu %s\n",
               i + 1, w.milliHz, w.zeroFrames, pass ? "PASS" : "FAIL");
        if (!pass) ok = FALSE;
    }
    printf("SOAK VERDICT %s threshold_ms=%u target_bytes=%lu"
           " play_buffers=%lu play_late=%lu play_max_late_ms=%lu play_ms=%lu play_bytes=%lu play_clock_bytes=%lu"
           " record_buffers=%lu record_late=%lu record_max_late_ms=%lu record_ms=%lu record_bytes=%lu"
           " record_clock_bytes=%lu mmsyserr=%lu mm_errors=%lu failure=%s\n",
           ok ? "PASS" : "FAIL", LATE_MS, expected, s->play.finished, s->play.late, s->play.maxLate,
           playMs, s->play.bytes, playClockBytes, s->record.finished, s->record.late,
           s->record.maxLate, recordMs, s->record.bytes, recordClockBytes, s->firstError, s->errors,
           s->failure ? s->failure : "none");
    free(s->play.log);
    free(s->record.log);
    free(s->window);
    free(s->windows);
    return ok ? 0 : 1;
}

int WaveSoak(int argc, char **argv)
{
    static SOAK s;
    BOOL play = TRUE, record = FALSE;
    s.rate = 48000;
    s.bits = 16;
    s.channels = 2;
    s.hz = 997;
    if (argc < 1 || argc > 6 || !QaNumber(argv[0], 1, 3600, &s.seconds)) goto usage;
    if (argc > 1) {
        play = !stricmp(argv[1], "play") || !stricmp(argv[1], "duplex");
        record = !stricmp(argv[1], "record") || !stricmp(argv[1], "duplex");
        if (!play && !record) goto usage;
    }
    if ((argc > 2 && !QaNumber(argv[2], 8000, 192000, &s.rate)) ||
        (argc > 3 && (!QaNumber(argv[3], 8, 16, &s.bits) || (s.bits != 8 && s.bits != 16))) ||
        (argc > 4 && !QaNumber(argv[4], 1, 2, &s.channels)) ||
        (argc > 5 && !QaNumber(argv[5], 1, (s.rate - 1) / 2, &s.hz))) goto usage;
    return runSoak(&s, play, record);
usage:
    printf("WAVETEST soak <seconds> [play|record|duplex] [rate] [bits] [channels] [tone Hz]\n");
    return 2;
}
