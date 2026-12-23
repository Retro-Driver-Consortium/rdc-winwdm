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
 *   WAVETEST mixer [DEVICE]             the mixer devices, their lines and
 *                                       controls, each control set and read
 *                                       back, and mixerGetID for wave device
 *                                       DEVICE by ID and by handle
 *   WAVETEST latency [DEVICE]           100 times: a 10 ms buffer's
 *                                       waveOutWrite to its WOM_DONE and to
 *                                       the position passing its end
 *   WAVETEST cpu [DEVICE] [CLIENTS]     the share of the processor CLIENTS
 *                                       (4) streams take, in two sets of
 *                                       rates, from what an idle thread
 *                                       counts in 10 s with and without them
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

/* The mixer functions, found at run time: NT 3.1's WINMM.DLL may lack them,
 * and WAVETEST must still load there (design record 0181, section 8). The
 * Unicode forms serve only the lookup by target, which the SDK does not
 * allow through the ANSI form; Windows 95 has none that work. */
typedef UINT (WINAPI *MIXNUM)(void);
typedef MMRESULT (WINAPI *MIXCAPS)(UINT, LPMIXERCAPSA, UINT);
typedef MMRESULT (WINAPI *MIXOPEN)(LPHMIXER, UINT, DWORD, DWORD, DWORD);
typedef MMRESULT (WINAPI *MIXCLOSE)(HMIXER);
typedef MMRESULT (WINAPI *MIXLINE)(HMIXEROBJ, LPMIXERLINEA, DWORD);
typedef MMRESULT (WINAPI *MIXLINEW)(HMIXEROBJ, LPMIXERLINEW, DWORD);
typedef MMRESULT (WINAPI *MIXCONTROLS)(HMIXEROBJ, LPMIXERLINECONTROLSA, DWORD);
typedef MMRESULT (WINAPI *MIXDETAILS)(HMIXEROBJ, LPMIXERCONTROLDETAILS, DWORD);
typedef MMRESULT (WINAPI *MIXID)(HMIXEROBJ, UINT *, DWORD);
typedef MMRESULT (WINAPI *WAVECAPSW)(UINT, LPWAVEOUTCAPSW, UINT);

static struct {
    MIXNUM Num;
    MIXCAPS Caps;
    MIXOPEN Open;
    MIXCLOSE Close;
    MIXLINE Line;
    MIXLINEW LineW;
    MIXCONTROLS Controls;
    MIXDETAILS Get, Set;
    MIXID Id;
    WAVECAPSW WaveCapsW;
} mx;

static int mixerApi(void)
{
    HMODULE m = GetModuleHandle("WINMM.DLL");
    if (!m) return 0;
    mx.Num = (MIXNUM)GetProcAddress(m, "mixerGetNumDevs");
    mx.Caps = (MIXCAPS)GetProcAddress(m, "mixerGetDevCapsA");
    mx.Open = (MIXOPEN)GetProcAddress(m, "mixerOpen");
    mx.Close = (MIXCLOSE)GetProcAddress(m, "mixerClose");
    mx.Line = (MIXLINE)GetProcAddress(m, "mixerGetLineInfoA");
    mx.LineW = (MIXLINEW)GetProcAddress(m, "mixerGetLineInfoW");
    mx.Controls = (MIXCONTROLS)GetProcAddress(m, "mixerGetLineControlsA");
    mx.Get = (MIXDETAILS)GetProcAddress(m, "mixerGetControlDetailsA");
    mx.Set = (MIXDETAILS)GetProcAddress(m, "mixerSetControlDetails");
    mx.Id = (MIXID)GetProcAddress(m, "mixerGetID");
    mx.WaveCapsW = (WAVECAPSW)GetProcAddress(m, "waveOutGetDevCapsW");
    return mx.Num && mx.Caps && mx.Open && mx.Close && mx.Line && mx.Controls && mx.Get && mx.Set && mx.Id;
}

/* Reads or writes a control's values (one per channel, or one for a
 * uniform control). */
static MMRESULT controlValues(HMIXER h, const MIXERCONTROLA *c, DWORD channels, DWORD *values, int set)
{
    MIXERCONTROLDETAILS d;
    memset(&d, 0, sizeof(d));
    d.cbStruct = sizeof(d);
    d.dwControlID = c->dwControlID;
    d.cChannels = channels;
    d.cbDetails = sizeof(DWORD);       /* MIXERCONTROLDETAILS_UNSIGNED and _BOOLEAN are one DWORD-sized value */
    d.paDetails = values;
    return set ? mx.Set((HMIXEROBJ)h, &d, MIXER_OBJECTF_HMIXER | MIXER_SETCONTROLDETAILSF_VALUE)
               : mx.Get((HMIXEROBJ)h, &d, MIXER_OBJECTF_HMIXER | MIXER_GETCONTROLDETAILSF_VALUE);
}

/* Lists a control, sets each channel to a test value on the control's step
 * grid and at least a quarter of its range from the value it had, reads it
 * back and puts the old values back; a disabled control is only read, as
 * the SDK allows. exact: the mixer keeps full values (the hosted mixer,
 * record 0181, section 4.3), so the value read must be the value set;
 * otherwise a value within one step is accepted, and the output says
 * which; a value read back unchanged from the old one fails whatever the
 * steps. Adds to *tested bit 0 for a volume and bit 1 for a mute control
 * set and read back. Returns the failures. */
static int mixerControl(HMIXER h, const MIXERLINEA *line, const MIXERCONTROLA *c, int exact, DWORD *tested)
{
    DWORD channels = (c->fdwControl & MIXERCONTROL_CONTROLF_UNIFORM) ? 1 : line->cChannels;
    DWORD old[8], want[8], got[8], i, type = c->dwControlType & MIXERCONTROL_CT_UNITS_MASK;
    DWORD span = c->Bounds.dwMaximum - c->Bounds.dwMinimum, steps = c->Metrics.cSteps, step = 0;
    MMRESULT r;
    int failures = 0, same = 1;
    printf("      control %lu: %s (%s), type %08lx, flags %08lx, range %lu..%lu, steps %lu, channels %lu\n",
           c->dwControlID, c->szName, c->szShortName, c->dwControlType, c->fdwControl, c->Bounds.dwMinimum,
           c->Bounds.dwMaximum, c->Metrics.cSteps, channels);
    if (channels == 0 || channels > 8 || (c->fdwControl & MIXERCONTROL_CONTROLF_MULTIPLE) ||
        (type != MIXERCONTROL_CT_UNITS_UNSIGNED && type != MIXERCONTROL_CT_UNITS_BOOLEAN)) {
        printf("        not read: not a single-item volume or switch control\n");
        return 0;
    }
    r = controlValues(h, c, channels, old, 0);
    if (r) { printf("        GET error %u\n", r); return 1; }
    printf("        value");
    for (i = 0; i < channels; ++i) printf(" %lu", old[i]);
    printf("\n");
    if (c->fdwControl & MIXERCONTROL_CONTROLF_DISABLED) {
        printf("        disabled: read only\n");
        return 0;
    }
    if (type == MIXERCONTROL_CT_UNITS_UNSIGNED && steps > 1) step = span / (steps - 1);
    for (i = 0; i < channels; ++i) {
        if (type == MIXERCONTROL_CT_UNITS_BOOLEAN) {
            want[i] = !old[i];
        } else {
            /* A quarter or three quarters of the range, the one farther from
             * the old value, the channels a sixteenth apart, on the grid. */
            DWORD low = span / 4, high = span - span / 4, apart = span / 16 * i;
            DWORD pick = old[i] - c->Bounds.dwMinimum < span / 2 ? high - apart : low + apart;
            /* A mixer that keeps full values gets an odd value off the
             * grid, so one that keeps only its steps is caught. */
            if (exact) pick |= 1;
            else if (step) pick = pick / step * step;
            /* So coarse a grid that the pick is the old value: the far end. */
            if (c->Bounds.dwMinimum + pick == old[i]) pick = old[i] - c->Bounds.dwMinimum < span / 2 ? span : 0;
            want[i] = c->Bounds.dwMinimum + pick;
        }
    }
    r = controlValues(h, c, channels, want, 1);
    if (r) { printf("        SET error %u\n", r); return 1; }
    memset(got, 0xff, sizeof(got));
    r = controlValues(h, c, channels, got, 0);
    printf("        set");
    for (i = 0; i < channels; ++i) printf(" %lu", want[i]);
    printf(", read");
    for (i = 0; i < channels; ++i) printf(" %lu", got[i]);
    for (i = 0; i < channels; ++i) {
        /* Any nonzero value of a switch is true. */
        DWORD off = type == MIXERCONTROL_CT_UNITS_BOOLEAN ? (DWORD)(!got[i] != !want[i])
                  : got[i] > want[i] ? got[i] - want[i] : want[i] - got[i];
        DWORD moved = want[i] > old[i] ? want[i] - old[i] : old[i] - want[i];
        DWORD allowed = exact ? 0 : step;
        /* Never so loose that the old value, unchanged, would pass. */
        if (moved && allowed >= moved) allowed = moved - 1;
        if (off) same = 0;
        if (off > allowed) r = r ? r : MMSYSERR_ERROR;
    }
    if (r) { printf(": MISMATCH (error %u)", r); ++failures; }
    else {
        printf(same ? ": exact" : ": within one step");
        if (c->dwControlType == MIXERCONTROL_CONTROLTYPE_VOLUME) *tested |= 1;
        if (c->dwControlType == MIXERCONTROL_CONTROLTYPE_MUTE) *tested |= 2;
    }
    printf("\n");
    r = controlValues(h, c, channels, old, 1);
    if (r) { printf("        restore error %u\n", r); ++failures; }
    return failures;
}

static int mixerLine(HMIXER h, MIXERLINEA *line, int indent, int exact, DWORD *tested)
{
    MIXERLINECONTROLSA lc;
    MIXERCONTROLA *controls;
    DWORD i;
    int failures = 0;
    printf("%*sline %08lx: %s (%s), type %08lx, flags %08lx, channels %lu, connections %lu, controls %lu\n",
           indent, "", line->dwLineID, line->szName, line->szShortName, line->dwComponentType, line->fdwLine,
           line->cChannels, line->cConnections, line->cControls);
    printf("%*s  target type %lu, device %lu, mid %u, pid %u, version %08lx, %s\n", indent, "", line->Target.dwType,
           line->Target.dwDeviceID, line->Target.wMid, line->Target.wPid, (DWORD)line->Target.vDriverVersion,
           line->Target.szPname);
    if (!line->cControls) return 0;
    controls = malloc(line->cControls * sizeof(*controls));
    if (!controls) return 1;
    memset(&lc, 0, sizeof(lc));
    lc.cbStruct = sizeof(lc);
    lc.dwLineID = line->dwLineID;
    lc.cControls = line->cControls;
    lc.cbmxctrl = sizeof(*controls);
    lc.pamxctrl = controls;
    if (mx.Controls((HMIXEROBJ)h, &lc, MIXER_OBJECTF_HMIXER | MIXER_GETLINECONTROLSF_ALL)) {
        printf("%*s  mixerGetLineControls failed\n", indent, "");
        free(controls);
        return 1;
    }
    for (i = 0; i < line->cControls; ++i) failures += mixerControl(h, line, &controls[i], exact, tested);
    free(controls);
    return failures;
}

/* Whether mixer id has a wave output source line whose target is wave
 * output DEVICE by its index and its caps name: found through the source
 * lines, the ANSI form that every system has. */
static int mixerHasWave(UINT id, UINT device, const char *name)
{
    MIXERCAPSA c;
    HMIXER h;
    DWORD d, s;
    int found = 0;
    if (mx.Caps(id, &c, sizeof(c)) || mx.Open(&h, id, 0, 0, MIXER_OBJECTF_MIXER)) return 0;
    for (d = 0; d < c.cDestinations && !found; ++d) {
        MIXERLINEA line;
        memset(&line, 0, sizeof(line));
        line.cbStruct = sizeof(line);
        line.dwDestination = d;
        if (mx.Line((HMIXEROBJ)h, &line, MIXER_OBJECTF_HMIXER | MIXER_GETLINEINFOF_DESTINATION)) continue;
        for (s = 0; s < line.cConnections && !found; ++s) {
            MIXERLINEA source;
            memset(&source, 0, sizeof(source));
            source.cbStruct = sizeof(source);
            source.dwDestination = d;
            source.dwSource = s;
            if (mx.Line((HMIXEROBJ)h, &source, MIXER_OBJECTF_HMIXER | MIXER_GETLINEINFOF_SOURCE)) continue;
            found = source.Target.dwType == MIXERLINE_TARGETTYPE_WAVEOUT && source.Target.dwDeviceID == device &&
                    !strcmp(source.Target.szPname, name);
        }
    }
    mx.Close(h);
    return found;
}

/* The mixer of wave output DEVICE, found by its ID and by a handle and
 * holding a wave line whose target is that device; and
 * the wave line of that mixer found by the wave device's identity, through
 * the Unicode forms the SDK requires for that lookup. */
static int mixerOfWave(UINT device)
{
    PCMWAVEFORMAT f;
    HWAVEOUT h;
    UINT byId = (UINT)-1, byHandle = (UINT)-1;
    MMRESULT r1, r2 = MMSYSERR_ERROR;
    int failures = 0;
    r1 = mx.Id((HMIXEROBJ)device, &byId, MIXER_OBJECTF_WAVEOUT);
    format(&f, 22050, 16, 2);
    if (!waveOutOpen(&h, device, (LPWAVEFORMATEX)&f, 0, 0, CALLBACK_NULL)) {
        r2 = mx.Id((HMIXEROBJ)h, &byHandle, MIXER_OBJECTF_HWAVEOUT);
        waveOutClose(h);
    } else {
        printf("wave out %u: waveOutOpen failed, no handle form\n", device);
    }
    printf("mixerGetID: wave out %u by ID: error %u, mixer %d; by handle: error %u, mixer %d\n", device, r1,
           (int)byId, r2, (int)byHandle);
    failures += r1 != 0 || r2 != 0 || byId != byHandle;
    if (!r1) {
        WAVEOUTCAPS wc;
        WAVEOUTCAPSW wcw;
        MIXERCAPSA mc;
        MIXERLINEW line;
        HMIXER m;
        MMRESULT r;
        if (mx.Caps(byId, &mc, sizeof(mc)) || waveOutGetDevCaps(device, &wc, sizeof(wc))) {
            printf("  mixer %u or wave out %u: caps not read\n", byId, device);
            return failures + 1;
        }
        printf("  mixer %u is %s, wave out %u is %s%s\n", byId, mc.szPname, device, wc.szPname,
               strcmp(mc.szPname, wc.szPname) ? " (names differ)" : "");
        if (mixerHasWave(byId, device, wc.szPname)) {
            printf("  mixer %u has the wave line of wave out %u\n", byId, device);
        } else {
            printf("  mixer %u has no wave line whose target is wave out %u: the wrong mixer\n", byId, device);
            ++failures;
        }
        if (!mx.LineW || !mx.WaveCapsW || mx.WaveCapsW(device, &wcw, sizeof(wcw))) {
            printf("  by target type: not available (no Unicode mixer and wave caps forms)\n");
            return failures;
        }
        if (mx.Open(&m, byId, 0, 0, MIXER_OBJECTF_MIXER)) { printf("  mixerOpen %u failed\n", byId); return failures + 1; }
        memset(&line, 0, sizeof(line));
        line.cbStruct = sizeof(line);
        line.Target.dwType = MIXERLINE_TARGETTYPE_WAVEOUT;
        line.Target.wMid = wcw.wMid;
        line.Target.wPid = wcw.wPid;
        line.Target.vDriverVersion = wcw.vDriverVersion;
        memcpy(line.Target.szPname, wcw.szPname, sizeof(line.Target.szPname));
        r = mx.LineW((HMIXEROBJ)m, &line, MIXER_OBJECTF_HMIXER | MIXER_GETLINEINFOF_TARGETTYPE);
        if (r == MMSYSERR_NOTSUPPORTED && !(mc.wMid == 0xffff && mc.wPid == 1)) {
            printf("  by target type: not available (error %u)\n", r);
        } else {
            printf("  by target type: error %u, line %08lx, target device %ld\n", r, r ? 0 : line.dwLineID,
                   r ? -1L : (long)line.Target.dwDeviceID);
            failures += r != 0 || line.Target.dwDeviceID != device;
        }
        mx.Close(m);
    }
    return failures;
}

static int mixer(UINT device)
{
    UINT i, n;
    int failures = 0;
    if (!mixerApi()) { printf("WINMM.DLL exports no mixer functions\n"); return 1; }
    n = mx.Num();
    printf("mixer devices: %u\n", n);
    for (i = 0; i < n; ++i) {
        MIXERCAPSA c;
        HMIXER h;
        DWORD d, s, sources;
        int lines = 1, waves = 0;
        int exact;
        if (mx.Caps(i, &c, sizeof(c))) { printf("  mixer %u: mixerGetDevCaps failed\n", i); ++failures; continue; }
        /* The hosted mixer's identity (record 0181, section 7). */
        exact = c.wMid == 0xffff && c.wPid == 1;
        printf("  mixer %u: %s, mid %u, pid %u, version %08lx, support %08lx, destinations %lu%s\n", i, c.szPname,
               c.wMid, c.wPid, (DWORD)c.vDriverVersion, c.fdwSupport, c.cDestinations, exact ? ", hosted" : "");
        if (mx.Open(&h, i, 0, 0, MIXER_OBJECTF_MIXER)) { printf("    mixerOpen failed\n"); ++failures; continue; }
        for (d = 0; d < c.cDestinations; ++d) {
            MIXERLINEA line;
            memset(&line, 0, sizeof(line));
            line.cbStruct = sizeof(line);
            line.dwDestination = d;
            if (mx.Line((HMIXEROBJ)h, &line, MIXER_OBJECTF_HMIXER | MIXER_GETLINEINFOF_DESTINATION)) {
                printf("    destination %lu: mixerGetLineInfo failed\n", d);
                ++failures;
                continue;
            }
            {
                DWORD tested = 0;
                failures += mixerLine(h, &line, 4, exact, &tested);
                if (tested != 3) lines = 0;
            }
            for (s = 0, sources = line.cConnections; s < sources; ++s) {
                MIXERLINEA source;
                memset(&source, 0, sizeof(source));
                source.cbStruct = sizeof(source);
                source.dwDestination = d;
                source.dwSource = s;
                if (mx.Line((HMIXEROBJ)h, &source, MIXER_OBJECTF_HMIXER | MIXER_GETLINEINFOF_SOURCE)) {
                    printf("      source %lu: mixerGetLineInfo failed\n", s);
                    ++failures;
                    continue;
                }
                {
                    DWORD tested = 0;
                    failures += mixerLine(h, &source, 6, exact, &tested);
                    if (source.dwComponentType == MIXERLINE_COMPONENTTYPE_SRC_WAVEOUT) {
                        ++waves;
                        if (tested != 3) lines = 0;
                    }
                }
            }
        }
        mx.Close(h);
        /* The hosted mixer must offer the controls of section 7: a volume
         * and a mute, each set and read back, on every destination and on
         * every wave source, and a wave source. */
        if (exact && (!lines || !waves)) {
            printf("  mixer %u: a destination or wave line without its volume and mute set and read back\n", i);
            ++failures;
        }
    }
    if (waveOutGetNumDevs() > device) failures += mixerOfWave(device);
    else { printf("no wave out %u for mixerGetID\n", device); ++failures; }
    printf("mixer: %d failure(s)\n", failures);
    return failures;
}

static void sortTimes(DWORD *t, int n)
{
    int i, j;
    for (i = 1; i < n; ++i)
        for (j = i; j > 0 && t[j - 1] > t[j]; --j) { DWORD x = t[j]; t[j] = t[j - 1]; t[j - 1] = x; }
}

static DWORD positionBytes(HWAVEOUT h, const PCMWAVEFORMAT *f)
{
    MMTIME t;
    t.wType = TIME_BYTES;
    if (waveOutGetPosition(h, &t, sizeof(t))) return 0;
    if (t.wType == TIME_SAMPLES) return t.u.sample * f->wf.nBlockAlign;
    if (t.wType == TIME_MS)
        return t.u.ms / 1000 * f->wf.nAvgBytesPerSec + t.u.ms % 1000 * f->wf.nAvgBytesPerSec / 1000;
    return t.wType == TIME_BYTES ? t.u.cb : 0;
}

/* Each round writes one 10 ms buffer to an idle stream; 100 rounds time
 * its WOM_DONE (the time the callback takes, with the header marked
 * done) waiting on nothing else, and 100
 * others, alternating with them, the position passing its end, the time
 * taken after each query. Measured, not claimed. A buffer the driver
 * does not return stops the rounds; it is taken back by waveOutReset, and
 * the header and data, kept in static storage, are reused or freed only
 * once unprepared and the device closed. */
static WAVEHDR latencyHeader;
static HANDLE latencyEvent;
static volatile DWORD latencyDoneAt, latencyDones;

/* WOM_DONE's time, taken in the callback itself; timeGetTime and SetEvent
 * are among the calls the SDK allows there. */
static void CALLBACK latencyCallback(HWAVEOUT h, UINT msg, DWORD user, DWORD p1, DWORD p2)
{
    (void)h; (void)user; (void)p1; (void)p2;
    if (msg == WOM_DONE) {
        latencyDoneAt = timeGetTime();
        ++latencyDones;
    }
    SetEvent(latencyEvent);
}

static int latency(UINT device)
{
    enum { ROUNDS = 100 };
    static DWORD done[ROUNDS], passed[ROUNDS];
    WAVEHDR *hdr = &latencyHeader;
    PCMWAVEFORMAT f;
    HWAVEOUT h;
    HANDLE event;
    BYTE *data;
    DWORD frames, bytes, written = 0, nd = 0, np = 0;
    int round, failures = 0, prepared = 0;
    MMRESULT r;
    format(&f, 44100, 16, 2);
    frames = 441;
    bytes = frames * f.wf.nBlockAlign;
    event = latencyEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (!event) { printf("latency: CreateEvent failed\n"); return 1; }
    data = malloc(bytes);
    if (!data) { printf("latency: no memory\n"); CloseHandle(event); return 1; }
    tone(data, frames, 0, &f);
    timeBeginPeriod(1);
    r = waveOutOpen(&h, device, (LPWAVEFORMATEX)&f, (DWORD)latencyCallback, 0, CALLBACK_FUNCTION);
    if (r) timeEndPeriod(1);
    if (r) { printf("latency: waveOutOpen error %u\n", r); free(data); CloseHandle(event); return 1; }
    WaitForSingleObject(event, 1000);                       /* WOM_OPEN */
    for (round = 0; round < 2 * ROUNDS; ++round) {
        DWORD start, end, now, dones;
        int timesDone = !(round & 1);
        memset(hdr, 0, sizeof(*hdr));
        hdr->lpData = (LPSTR)data;
        hdr->dwBufferLength = bytes;
        r = waveOutPrepareHeader(h, hdr, sizeof(*hdr));
        if (r) { printf("latency: waveOutPrepareHeader error %u in round %d\n", r, round); ++failures; break; }
        prepared = 1;
        ResetEvent(event);
        dones = latencyDones;
        start = timeGetTime();
        r = waveOutWrite(h, hdr, sizeof(*hdr));
        if (r) { printf("latency: waveOutWrite error %u in round %d\n", r, round); ++failures; break; }
        written += bytes;
        end = written;
        if (timesDone) {
            int got = 0;
            do {
                WaitForSingleObject(event, 50);
                now = timeGetTime();
                got = latencyDones != dones && (hdr->dwFlags & WHDR_DONE);
            } while (!got && now - start < 2000);
            if (got) done[nd++] = latencyDoneAt - start;
            else { printf("latency: round %d: no WOM_DONE%s\n", round, hdr->dwFlags & WHDR_DONE ? " callback" : ""); ++failures; }
        } else {
            int got = 0;
            do {
                got = positionBytes(h, &f) >= end;
                now = timeGetTime();
                if (!got) Sleep(1);
            } while (!got && now - start < 2000);
            if (got) passed[np++] = now - start;
            else { printf("latency: round %d: the position did not pass the buffer's end\n", round); ++failures; }
        }
        while (!(hdr->dwFlags & WHDR_DONE) && timeGetTime() - start < 5000) WaitForSingleObject(event, 10);
        if (!(hdr->dwFlags & WHDR_DONE)) { printf("latency: round %d's buffer not returned in 5 s; stopped\n", round); break; }
        r = waveOutUnprepareHeader(h, hdr, sizeof(*hdr));
        if (r) { printf("latency: waveOutUnprepareHeader error %u in round %d; stopped\n", r, round); ++failures; break; }
        prepared = 0;
    }
    timeEndPeriod(1);
    sortTimes(done, (int)nd);
    sortTimes(passed, (int)np);
    printf("latency: 2 x %d rounds of a %lu ms buffer at %lu Hz, %u-bit, %u channel(s)\n", ROUNDS, frames * 1000 / 44100,
           f.wf.nSamplesPerSec, f.wBitsPerSample, f.wf.nChannels);
    if (nd) printf("  write to WOM_DONE: min %lu ms, median %lu ms, max %lu ms (%lu of %d)\n", done[0],
                   (done[(nd - 1) / 2] + done[nd / 2]) / 2, done[nd - 1], nd, ROUNDS);
    if (np) printf("  write to position past its end: min %lu ms, median %lu ms, max %lu ms (%lu of %d)\n", passed[0],
                   (passed[(np - 1) / 2] + passed[np / 2]) / 2, passed[np - 1], np, ROUNDS);
    if ((nd < ROUNDS || np < ROUNDS) && !failures) failures = 1;
    /* A header still prepared is taken back by a reset and unprepared
     * before the close; the close is tried again after a reset. */
    if (prepared) {
        DWORD start = GetTickCount();
        waveOutReset(h);
        while (!(hdr->dwFlags & WHDR_DONE) && GetTickCount() - start < 1000) WaitForSingleObject(event, 10);
        if (!waveOutUnprepareHeader(h, hdr, sizeof(*hdr))) prepared = 0;
    }
    r = waveOutClose(h);
    if (r) {
        waveOutReset(h);
        if (prepared && !waveOutUnprepareHeader(h, hdr, sizeof(*hdr))) prepared = 0;
        r = waveOutClose(h);
    }
    if (r) {
        /* The driver may still hold the header and the data: both stay. */
        printf("latency: waveOutClose error %u; the buffer is not freed\n", r);
        ++failures;
    } else {
        free(data);
        CloseHandle(event);
    }
    printf("latency: %d failure(s)\n", failures);
    return failures;
}

/* Record 0181, section 4.7: the load of streams that play without a break.
 * Each has a second of its tone in ten buffers, none over 64 KB, which a
 * thread gives again as they return: WDMWAV16.DRV takes no loops. This
 * thread alone is idle and counts what the rest leaves. */
enum { CPU_MOST = 8, CPU_BUFFERS = 10 };
static struct {
    HWAVEOUT H;
    BYTE *Data;
    WAVEHDR Header[CPU_BUFFERS];
    int Next;
    volatile DWORD Returned;
} cpuStream[CPU_MOST];
static volatile LONG cpuFeed, cpuErrors;

static DWORD WINAPI cpuFeeder(LPVOID streams)
{
    int i, n = *(int *)streams;
    while (cpuFeed) {
        for (i = 0; i < n; ++i)
            while (cpuStream[i].Header[cpuStream[i].Next].dwFlags & WHDR_DONE) {
                WAVEHDR *h = &cpuStream[i].Header[cpuStream[i].Next];
                if (waveOutWrite(cpuStream[i].H, h, sizeof(*h))) { ++cpuErrors; break; }
                cpuStream[i].Next = (cpuStream[i].Next + 1) % CPU_BUFFERS;
                ++cpuStream[i].Returned;
            }
        Sleep(20);
    }
    return 0;
}

static DWORD idleCount(void)
{
    volatile DWORD spin;
    DWORD count = 0, start = GetTickCount();
    while (GetTickCount() == start) {}
    start = GetTickCount();
    while (GetTickCount() - start < 10000) {
        for (spin = 0; spin < 200; ++spin) {}
        ++count;
    }
    return count;
}

/* Opens stream i and queues its second of tone. */
static BOOL cpuOpen(int i, UINT device, DWORD rate)
{
    PCMWAVEFORMAT f;
    MMRESULT r;
    DWORD part;
    int k;
    format(&f, rate, 16, 2);
    part = f.wf.nAvgBytesPerSec / CPU_BUFFERS;
    memset(&cpuStream[i], 0, sizeof(cpuStream[i]));
    cpuStream[i].Data = malloc(f.wf.nAvgBytesPerSec);
    if (!cpuStream[i].Data) { printf("cpu: no memory\n"); return FALSE; }
    tone(cpuStream[i].Data, rate, 0, &f);
    r = waveOutOpen(&cpuStream[i].H, device, (LPWAVEFORMATEX)&f, 0, 0, CALLBACK_NULL);
    if (r) {
        printf("cpu: stream %d at %lu Hz: waveOutOpen error %u\n", i, rate, r);
        cpuStream[i].H = NULL;
        free(cpuStream[i].Data);
        return FALSE;
    }
    for (k = 0; k < CPU_BUFFERS && !r; ++k) {
        WAVEHDR *h = &cpuStream[i].Header[k];
        h->lpData = (LPSTR)cpuStream[i].Data + k * part;
        h->dwBufferLength = part;
        r = waveOutPrepareHeader(cpuStream[i].H, h, sizeof(*h));
        if (!r) r = waveOutWrite(cpuStream[i].H, h, sizeof(*h));
    }
    if (r) printf("cpu: stream %d: write error %u\n", i, r);
    return !r;
}

static int cpuClose(int i)
{
    MMRESULT r;
    int k;
    if (!cpuStream[i].H) return 0;
    waveOutReset(cpuStream[i].H);
    for (k = 0; k < CPU_BUFFERS; ++k)
        if (cpuStream[i].Header[k].dwFlags & WHDR_PREPARED)
            waveOutUnprepareHeader(cpuStream[i].H, &cpuStream[i].Header[k], sizeof(WAVEHDR));
    r = waveOutClose(cpuStream[i].H);
    /* A driver that still holds the buffers keeps them. */
    if (r) { printf("cpu: waveOutClose error %u\n", r); return 1; }
    free(cpuStream[i].Data);
    return 0;
}

static int cpu(UINT device, int clients)
{
    static const DWORD sets[2][2] = { {22050, 32000}, {96000, 96000} };
    HANDLE (WINAPI *thisThread)(void);
    BOOL (WINAPI *priority)(HANDLE, int);
    HANDLE (WINAPI *createThread)(LPSECURITY_ATTRIBUTES, DWORD, LPTHREAD_START_ROUTINE, LPVOID, DWORD, LPDWORD);
    HMODULE kernel = GetModuleHandle("KERNEL32.DLL");
    DWORD baseline, count, load, id;
    int set, i, opened, failures = 0;
    if (clients < 1 || clients > CPU_MOST) { printf("cpu: 1 to %d streams\n", CPU_MOST); return 2; }
    thisThread = (HANDLE (WINAPI *)(void))GetProcAddress(kernel, "GetCurrentThread");
    priority = (BOOL (WINAPI *)(HANDLE, int))GetProcAddress(kernel, "SetThreadPriority");
    createThread = (HANDLE (WINAPI *)(LPSECURITY_ATTRIBUTES, DWORD, LPTHREAD_START_ROUTINE, LPVOID, DWORD, LPDWORD))
                   GetProcAddress(kernel, "CreateThread");
    if (!thisThread || !priority || !createThread) { printf("cpu: no threads\n"); return 1; }
    priority(thisThread(), THREAD_PRIORITY_IDLE);
    baseline = idleCount();
    printf("cpu: baseline %lu\n", baseline);
    if (baseline < 10) return 1;
    for (set = 0; set < 2; ++set) {
        HANDLE feeder = NULL;
        priority(thisThread(), THREAD_PRIORITY_NORMAL);
        for (opened = 0; opened < clients && cpuOpen(opened, device, sets[set][opened & 1]); ++opened) ;
        cpuFeed = 1;
        cpuErrors = 0;
        if (opened == clients) feeder = createThread(NULL, 0, cpuFeeder, &clients, 0, &id);
        if (feeder) {
            Sleep(1000);
            for (i = 0; i < clients; ++i) cpuStream[i].Returned = 0;
            priority(thisThread(), THREAD_PRIORITY_IDLE);
            count = idleCount();
            priority(thisThread(), THREAD_PRIORITY_NORMAL);
            cpuFeed = 0;
            WaitForSingleObject(feeder, 5000);
            CloseHandle(feeder);
            load = count >= baseline ? 0 : 1000 - count * 100 / (baseline / 10);
            printf("cpu: %d streams at %lu and %lu Hz: count %lu, load %lu.%lu%%; buffers played", clients, sets[set][0], sets[set][1],
                   count, load / 10, load % 10);
            for (i = 0; i < clients; ++i) printf(" %lu", cpuStream[i].Returned);
            printf(" of 100\n");
            /* A stream that fell behind makes the load no measure. */
            for (i = 0; i < clients; ++i) if (cpuStream[i].Returned < 90 || cpuErrors) { ++failures; break; }
        } else ++failures;
        for (i = 0; i < clients && i <= opened; ++i) failures += cpuClose(i);
    }
    printf("cpu: %d failure(s)\n", failures);
    return failures;
}

int main(int argc, char **argv)
{
    if (argc < 2) { printf("WAVETEST list|play|control|record|sound|soak|mixer|latency|cpu\n"); return 2; }
    if (!stricmp(argv[1], "soak")) return WaveSoak(argc - 2, argv + 2);
    if (!stricmp(argv[1], "list")) return list();
    if (!stricmp(argv[1], "driver") && argc > 2) return driver(argv[2]);
    if (!stricmp(argv[1], "wait") && argc > 2) { Sleep(atol(argv[2]) * 1000); return 0; }
    if (!stricmp(argv[1], "play")) return play(argc > 2 ? atoi(argv[2]) : 0);
    if (!stricmp(argv[1], "control")) return control(argc > 2 ? atoi(argv[2]) : 0);
    if (!stricmp(argv[1], "mixer")) return mixer(argc > 2 ? atoi(argv[2]) : 0);
    if (!stricmp(argv[1], "latency")) return latency(argc > 2 ? atoi(argv[2]) : 0);
    if (!stricmp(argv[1], "cpu")) return cpu(argc > 2 ? atoi(argv[2]) : 0, argc > 3 ? atoi(argv[3]) : 4);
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
