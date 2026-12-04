/* WAVETEST.EXE - exercises the WinMM waveOut/waveIn API (and with it any
 * installed wave driver, such as WINWDM's WDMWAVE.DLL) on Win32.
 *
 *   WAVETEST list                       devices and capabilities
 *   WAVETEST play [DEVICE]              1 s of 997/1511 Hz in four PCM formats
 *   WAVETEST control [DEVICE]           loops, pause/restart, position, reset
 *   WAVETEST record SECONDS RATE BITS CHANNELS [WAVFILE]
 *   WAVETEST sound WAVFILE              sndPlaySound, synchronous
 *   WAVETEST wait SECONDS               sleep (lets a logon sound finish)
 *   WAVETEST driver DLL                 load a wave driver DLL directly and
 *                                       ask it for its device counts
 */
#include <windows.h>
#include <mmsystem.h>
#include "wkrt.h"
#include "wave_soak.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

static void tone(BYTE *data, DWORD frames, DWORD first, const PCMWAVEFORMAT *f)
{
    DWORD i;
    for (i = 0; i < frames; ++i) {
        double t = (double)(first + i) / f->wf.nSamplesPerSec;
        double l = sin(2 * 3.14159265358979 * 997.0 * t), r = sin(2 * 3.14159265358979 * 1511.0 * t);
        if (f->wBitsPerSample == 16) {
            short *p = (short *)data + i * f->wf.nChannels;
            p[0] = (short)(8000 * l);
            if (f->wf.nChannels == 2) p[1] = (short)(8000 * r);
        } else {
            BYTE *p = data + i * f->wf.nChannels;
            p[0] = (BYTE)(128 + 31 * l);
            if (f->wf.nChannels == 2) p[1] = (BYTE)(128 + 31 * r);
        }
    }
}

static void format(PCMWAVEFORMAT *f, DWORD rate, WORD bits, WORD channels)
{
    memset(f, 0, sizeof(*f));
    f->wf.wFormatTag = WAVE_FORMAT_PCM;
    f->wf.nChannels = channels;
    f->wf.nSamplesPerSec = rate;
    f->wBitsPerSample = bits;
    f->wf.nBlockAlign = (WORD)(channels * bits / 8);
    f->wf.nAvgBytesPerSec = rate * f->wf.nBlockAlign;
}

static int list(void)
{
    UINT i, n = waveOutGetNumDevs(), m = waveInGetNumDevs();
    printf("waveOut devices: %u, waveIn devices: %u\n", n, m);
    for (i = 0; i < n; ++i) {
        WAVEOUTCAPS c;
        if (!waveOutGetDevCaps(i, &c, sizeof(c)))
            printf("  out %u: %s, formats %08lx, %u channel(s), support %08lx\n", i, c.szPname, c.dwFormats, c.wChannels, c.dwSupport);
    }
    for (i = 0; i < m; ++i) {
        WAVEINCAPS c;
        if (!waveInGetDevCaps(i, &c, sizeof(c)))
            printf("  in %u: %s, formats %08lx, %u channel(s)\n", i, c.szPname, c.dwFormats, c.wChannels);
    }
    return n ? 0 : 1;
}

/* Plays SECONDS of tone in four buffers and waits for all WOM_DONE. */
static int playFormat(UINT device, DWORD rate, WORD bits, WORD channels, DWORD ms)
{
    PCMWAVEFORMAT f;
    HWAVEOUT h;
    HANDLE done = CreateEvent(NULL, FALSE, FALSE, NULL);
    WAVEHDR hdr[4];
    BYTE *data;
    DWORD frames, i, start, finished = 0;
    MMTIME t;
    MMRESULT r;
    format(&f, rate, bits, channels);
    frames = rate * ms / 1000;
    data = malloc(frames * f.wf.nBlockAlign);
    tone(data, frames, 0, &f);
    r = waveOutOpen(&h, device, (LPWAVEFORMATEX)&f, (DWORD)done, 0, CALLBACK_EVENT);
    if (r) { printf("%lu Hz %u-bit %u ch: waveOutOpen error %u\n", rate, bits, channels, r); return 1; }
    WaitForSingleObject(done, 1000);                        /* WOM_OPEN */
    start = GetTickCount();
    for (i = 0; i < 4; ++i) {
        memset(&hdr[i], 0, sizeof(hdr[i]));
        hdr[i].lpData = (LPSTR)data + i * (frames / 4) * f.wf.nBlockAlign;
        hdr[i].dwBufferLength = (frames / 4) * f.wf.nBlockAlign;
        waveOutPrepareHeader(h, &hdr[i], sizeof(hdr[i]));
        waveOutWrite(h, &hdr[i], sizeof(hdr[i]));
    }
    {
        DWORD when[4] = {0, 0, 0, 0};
        while (finished < 4 && GetTickCount() - start < ms + 5000) {
            WaitForSingleObject(done, 20);
            for (finished = 0, i = 0; i < 4; ++i)
                if (hdr[i].dwFlags & WHDR_DONE) { ++finished; if (!when[i]) when[i] = GetTickCount() - start; }
        }
        printf("  buffers done at %lu, %lu, %lu, %lu ms\n", when[0], when[1], when[2], when[3]);
    }
    t.wType = TIME_SAMPLES;
    waveOutGetPosition(h, &t, sizeof(t));
    printf("%lu Hz %u-bit %u ch: %lu of 4 buffers done in %lu ms, position %lu samples\n", rate, bits, channels,
           finished, GetTickCount() - start, t.u.sample);
    for (i = 0; i < 4; ++i) waveOutUnprepareHeader(h, &hdr[i], sizeof(hdr[i]));
    r = waveOutClose(h);
    free(data);
    CloseHandle(done);
    return finished == 4 && !r ? 0 : 1;
}

static int play(UINT device)
{
    int failures = 0;
    failures += playFormat(device, 48000, 16, 2, 1000);
    Sleep(300);
    failures += playFormat(device, 44100, 16, 2, 1000);
    Sleep(300);
    failures += playFormat(device, 22050, 8, 1, 1000);
    Sleep(300);
    failures += playFormat(device, 11025, 16, 1, 1000);
    printf("play: %d failure(s)\n", failures);
    return failures;
}

static int control(UINT device)
{
    PCMWAVEFORMAT f;
    HWAVEOUT h;
    HANDLE done = CreateEvent(NULL, FALSE, FALSE, NULL);
    WAVEHDR loop, tail, a, b;
    BYTE *data;
    DWORD frames = 22050 / 5, start, ms;
    MMTIME t;
    int failures = 0;
    format(&f, 22050, 16, 2);
    data = malloc(frames * 4 * 2);
    tone(data, frames * 2, 0, &f);
    if (waveOutOpen(&h, device, (LPWAVEFORMATEX)&f, (DWORD)done, 0, CALLBACK_EVENT)) { printf("open failed\n"); return 1; }
    /* A 200 ms buffer looped three times followed by a 200 ms buffer. */
    memset(&loop, 0, sizeof(loop));
    loop.lpData = (LPSTR)data;
    loop.dwBufferLength = frames * 4;
    loop.dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP;
    loop.dwLoops = 3;
    memset(&tail, 0, sizeof(tail));
    tail.lpData = (LPSTR)data + frames * 4;
    tail.dwBufferLength = frames * 4;
    waveOutPrepareHeader(h, &loop, sizeof(loop));
    waveOutPrepareHeader(h, &tail, sizeof(tail));
    start = GetTickCount();
    waveOutWrite(h, &loop, sizeof(loop));
    waveOutWrite(h, &tail, sizeof(tail));
    {
        DWORD loopAt = 0;
        while (!(tail.dwFlags & WHDR_DONE) && GetTickCount() - start < 5000) {
            WaitForSingleObject(done, 10);
            if (!loopAt && (loop.dwFlags & WHDR_DONE)) loopAt = GetTickCount() - start;
        }
        ms = GetTickCount() - start;
        printf("loop header done at %lu ms, tail at %lu ms\n", loopAt, ms);
    }
    t.wType = TIME_MS;
    waveOutGetPosition(h, &t, sizeof(t));
    printf("loop x3 + tail: %lu ms (800 expected), position %lu ms, loop done %d\n", ms, t.u.ms, (loop.dwFlags & WHDR_DONE) != 0);
    failures += ms < 700 || !(loop.dwFlags & WHDR_DONE);
    /* Pause for 500 ms in the middle of a 400 ms buffer. */
    memset(&a, 0, sizeof(a));
    a.lpData = (LPSTR)data;
    a.dwBufferLength = frames * 4 * 2;
    waveOutPrepareHeader(h, &a, sizeof(a));
    start = GetTickCount();
    waveOutWrite(h, &a, sizeof(a));
    Sleep(150);
    waveOutPause(h);
    t.wType = TIME_MS;
    waveOutGetPosition(h, &t, sizeof(t));
    Sleep(500);
    {
        MMTIME u;
        u.wType = TIME_MS;
        waveOutGetPosition(h, &u, sizeof(u));
        printf("paused at %lu ms, after 500 ms paused %lu ms\n", t.u.ms, u.u.ms);
        failures += u.u.ms > t.u.ms + 60;
    }
    waveOutRestart(h);
    while (!(a.dwFlags & WHDR_DONE) && GetTickCount() - start < 5000) WaitForSingleObject(done, 50);
    ms = GetTickCount() - start;
    printf("400 ms buffer with 500 ms pause: %lu ms\n", ms);
    failures += ms < 800;
    /* Reset while a buffer plays: both headers must come back. */
    memset(&b, 0, sizeof(b));
    b.lpData = (LPSTR)data;
    b.dwBufferLength = frames * 4 * 2;
    waveOutPrepareHeader(h, &b, sizeof(b));
    waveOutWrite(h, &a, sizeof(a));
    waveOutWrite(h, &b, sizeof(b));
    Sleep(100);
    start = GetTickCount();
    waveOutReset(h);
    printf("reset: %lu ms, headers done %d %d\n", GetTickCount() - start, (a.dwFlags & WHDR_DONE) != 0, (b.dwFlags & WHDR_DONE) != 0);
    failures += !(a.dwFlags & WHDR_DONE) || !(b.dwFlags & WHDR_DONE);
    waveOutUnprepareHeader(h, &loop, sizeof(loop));
    waveOutUnprepareHeader(h, &tail, sizeof(tail));
    waveOutUnprepareHeader(h, &a, sizeof(a));
    waveOutUnprepareHeader(h, &b, sizeof(b));
    failures += waveOutClose(h) != 0;
    printf("control: %d failure(s)\n", failures);
    return failures;
}

static void putLong(FILE *f, DWORD v) { fwrite(&v, 4, 1, f); }

static int record(DWORD seconds, DWORD rate, WORD bits, WORD channels, const char *file)
{
    PCMWAVEFORMAT f;
    HWAVEIN h;
    HANDLE ready = CreateEvent(NULL, FALSE, FALSE, NULL);
    WAVEHDR hdr[4];
    BYTE *data;
    DWORD per, total, got = 0, buffers = 0, start, i, peak = 0;
    MMTIME t;
    MMRESULT r;
    FILE *out = NULL;
    format(&f, rate, bits, channels);
    per = f.wf.nAvgBytesPerSec / 4 / f.wf.nBlockAlign * f.wf.nBlockAlign;      /* 250 ms */
    total = f.wf.nAvgBytesPerSec * seconds;
    data = malloc(per * 4);
    r = waveInOpen(&h, 0, (LPWAVEFORMATEX)&f, (DWORD)ready, 0, CALLBACK_EVENT);
    if (r) { printf("waveInOpen error %u\n", r); return 1; }
    if (file && (out = fopen(file, "wb")) != NULL) {
        fwrite("RIFF", 4, 1, out); putLong(out, 36 + total); fwrite("WAVEfmt ", 8, 1, out); putLong(out, 16);
        fwrite(&f, 16, 1, out); fwrite("data", 4, 1, out); putLong(out, total);
    }
    for (i = 0; i < 4; ++i) {
        memset(&hdr[i], 0, sizeof(hdr[i]));
        hdr[i].lpData = (LPSTR)data + i * per;
        hdr[i].dwBufferLength = per;
        waveInPrepareHeader(h, &hdr[i], sizeof(hdr[i]));
        waveInAddBuffer(h, &hdr[i], sizeof(hdr[i]));
    }
    start = GetTickCount();
    waveInStart(h);
    while (got < total && GetTickCount() - start < seconds * 1000 + 5000) {
        WaitForSingleObject(ready, 100);
        for (i = 0; i < 4; ++i)
            if ((hdr[i].dwFlags & WHDR_DONE) && got < total) {
                DWORD k, n = hdr[i].dwBytesRecorded;
                if (n > total - got) n = total - got;
                for (k = 0; k + 1 < n && bits == 16; k += 2) {
                    DWORD v = (DWORD)abs(*(short *)(hdr[i].lpData + k));
                    if (v > peak) peak = v;
                }
                if (out) fwrite(hdr[i].lpData, 1, n, out);
                got += n;
                ++buffers;
                hdr[i].dwFlags &= ~WHDR_DONE;
                if (got < total) waveInAddBuffer(h, &hdr[i], sizeof(hdr[i]));
            }
    }
    t.wType = TIME_BYTES;
    waveInGetPosition(h, &t, sizeof(t));
    printf("record %lu Hz %u-bit %u ch: %lu of %lu bytes in %lu buffers, %lu ms, position %lu bytes, peak %lu\n", rate, bits,
           channels, got, total, buffers, GetTickCount() - start, t.u.cb, peak);
    waveInStop(h);
    waveInReset(h);
    for (i = 0; i < 4; ++i) waveInUnprepareHeader(h, &hdr[i], sizeof(hdr[i]));
    r = waveInClose(h);
    if (out) fclose(out);
    return got == total && !r ? 0 : 1;
}

typedef DWORD (APIENTRY *DRVMESSAGE)(UINT, UINT, DWORD, DWORD, DWORD);

static int driver(const char *name)
{
    char value[260];
    HMODULE m = LoadLibrary(name);
    DRVMESSAGE wod, wid;
    GetPrivateProfileString("Drivers32", "wave", "", value, sizeof(value), "system.ini");
    printf("[Drivers32] wave=%s\n", value);
    if (!m) { printf("LoadLibrary %s failed, error %lu\n", name, GetLastError()); return 1; }
    wod = (DRVMESSAGE)GetProcAddress(m, "wodMessage");
    wid = (DRVMESSAGE)GetProcAddress(m, "widMessage");
    printf("%s: wodMessage %p, widMessage %p\n", name, wod, wid);
    if (wod) printf("  output devices %lu\n", wod(0, 3, 0, 0, 0));
    if (wid) printf("  input devices %lu\n", wid(0, 50, 0, 0, 0));
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) { printf("WAVETEST list|play|control|record|sound|soak\n"); return 2; }
    if (!stricmp(argv[1], "soak")) return WaveSoak(argc - 2, argv + 2);
    if (!stricmp(argv[1], "list")) return list();
    if (!stricmp(argv[1], "driver") && argc > 2) return driver(argv[2]);
    if (!stricmp(argv[1], "wait") && argc > 2) { Sleep(atol(argv[2]) * 1000); return 0; }
    if (!stricmp(argv[1], "play")) return play(argc > 2 ? atoi(argv[2]) : 0);
    if (!stricmp(argv[1], "control")) return control(argc > 2 ? atoi(argv[2]) : 0);
    if (!stricmp(argv[1], "record") && argc > 5)
        return record(atol(argv[2]), atol(argv[3]), (WORD)atoi(argv[4]), (WORD)atoi(argv[5]), argc > 6 ? argv[6] : NULL);
    if (!stricmp(argv[1], "sound") && argc > 2) {
        DWORD start = GetTickCount();
        BOOL ok = sndPlaySound(argv[2], SND_SYNC | SND_NODEFAULT);
        printf("sndPlaySound %s: %s, %lu ms\n", argv[2], ok ? "TRUE" : "FALSE", GetTickCount() - start);
        return ok ? 0 : 1;
    }
    printf("unknown command\n");
    return 2;
}
