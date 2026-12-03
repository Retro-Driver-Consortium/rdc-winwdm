/* HOSTCTL.EXE - configures the WINWDM driver host (WDMHOST.SYS) on native
 * NT 3.1 - 4.0 and exercises the Kernel Streaming audio filters it exposes.
 * The ndis51 and wdm120 commands also configure loader-stub adoption on
 * Windows 2000.
 *
 *   HOSTCTL ndis51 adopt SERVICE|NNNN
 *   HOSTCTL ndis51 release SERVICE|NNNN
 *   HOSTCTL ndis51 inuse       print the miniports still adopted through the
 *                            loader stubs; exit 0 when none is left, 1 when
 *                            some remain (each named), 2 when a key or value
 *                            could not be read
 *
 *   HOSTCTL wdm120 adopt SERVICE
 *   HOSTCTL wdm120 release SERVICE
 *   HOSTCTL wdm120 inuse       the WDM 1.20 loader stubs (Windows 2000 only),
 *                            mirroring the ndis51 forms above
 *   HOSTCTL wdm120 placed      the kit's record of the stubs it placed on
 *                            Windows 2000, for the uninstaller: exit 0 none,
 *                            100 + the count of files moved, 2 unreadable
 *   HOSTCTL wdm120 mark        the uninstaller's take of the kit's mark for
 *                            the stubs, made only if not there (adopt takes
 *                            it too): exit 0 made, 1 there, 2 failed
 *
 *   HOSTCTL install NAME SYSFILE [/inf INFFILE ...] [/quirks N] [HWID ...]
 *                            several /inf options may be given; the hardware
 *                            IDs of all of them are recorded
 *   HOSTCTL remove NAME
 *                            remove the driver's imported INF settings and
 *                            registration at next host start; exit 1 on a
 *                            registry error, 2 for an invalid name
 *   HOSTCTL host register    register the host's service alone, the service
 *                            made or found first and WDMHOST.SYS copied to
 *                            System32\Drivers only when made; exit 0 made the
 *                            service, 1 found it already there (left as found),
 *                            2 failed
 *   HOSTCTL host unregister  stop the host if it can, delete the service and
 *                            WDMHOST.SYS; nonzero when the service or the image
 *                            cannot be removed, what was not removed stays
 *   HOSTCTL start            start the host service (demand start)
 *   HOSTCTL boot [auto]      start the host with the system (system start),
 *                            or with "auto" from the Service Control Manager;
 *                            NT 3.1 keeps demand start (WDMWAVE.DLL starts it)
 *   HOSTCTL log [/saved]     print the host's diagnostic log, or with /saved
 *                            the log the host saved at its last shutdown
 *   HOSTCTL controllers [/machine]  list hosted PCI USB controllers and ports
 *   HOSTCTL tree             print the host's device tree with node numbers
 *   HOSTCTL eject N          ask the host to remove node N
 *   HOSTCTL restart N        ask the host to stop and start node N again
 *   HOSTCTL rescan [N]       ask the host to enumerate node N's children
 *                            again, or those of every node
 *   HOSTCTL busctl add N | del N | stat | fail
 *                            add or take away test child N of WKBUS.SYS
 *                            (src/qa/bus_test.c), show its children, or make
 *                            its bus FDO's next start fail
 *   HOSTCTL busctl watch N | veto N | custom N | async N | refuse N
 *                            WKBUS.SYS's target device notification on child
 *                            N: watch it, watch it refusing every query,
 *                            report a custom event on it synchronously or
 *                            not, or have its PDO refuse its next query
 *   HOSTCTL hold PATH SECONDS
 *                            open PATH (\\.\WDMIF3, say) and keep it open
 *                            that long, for a surprise removal with a handle
 *                            open
 *   HOSTCTL list             list the device interfaces the host registered
 *   HOSTCTL play [SECONDS] [REFERENCE] [RATE]
 *                            render a 997 Hz (left) / 1511 Hz (right) tone
 *                            through the first matching KS render pin
 *   HOSTCTL record [SECONDS] [REFERENCE] [RATE] [WAVFILE]
 *                            capture 16-bit stereo through the first KS
 *                            capture pin and optionally save it
 *   HOSTCTL wave install|remove
 *                            copy WDMWAVE.DLL to System32 and register it as
 *                            a WinMM wave driver ([Drivers32] waveN)
 *   HOSTCTL selftest         run the host's kernel service self test
 *   HOSTCTL usb              USB devices the host sees through WINUSB's client
 *                            interface (descriptor read through the bridge)
 *   HOSTCTL kstest [REFERENCE] [RATE]
 *   HOSTCTL midi [REFERENCE]           KS MIDI render (timed) and capture pins
 *                            clock, events (end of stream, looped position,
 *                            clock marks) and cancellation of queued
 *                            stream requests on a render pin
 */
#include <windows.h>
#include <winsvc.h>
#include <winioctl.h>
#include "wkrt.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "hostctl_lib.h"
#include "hostctl_inventory.h"
#include "../host/hcontrol.h"
#include "hostctl_midi_profile.h"

#include "../include/wkvercap.h"
#define WH_LEVEL_CONSTANTS_ONLY
#include "../host/htree.h"
#undef WH_LEVEL_CONSTANTS_ONLY

#define HOST_KEY "System\\CurrentControlSet\\Services\\WDMHOST"
#define WH_IOCTL_LOG CTL_CODE(FILE_DEVICE_UNKNOWN, 0x900, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_STATUS CTL_CODE(FILE_DEVICE_UNKNOWN, 0x901, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_SELFTEST CTL_CODE(FILE_DEVICE_UNKNOWN, 0x902, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_USB CTL_CODE(FILE_DEVICE_UNKNOWN, 0x903, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_TREE CTL_CODE(FILE_DEVICE_UNKNOWN, 0x904, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_SAVEDLOG CTL_CODE(FILE_DEVICE_UNKNOWN, 0x908, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_LEVELS CTL_CODE(FILE_DEVICE_UNKNOWN, 0x909, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_ALL_NODES 0xFFFFFFFFUL
typedef struct {
    ULONG Id;
    USHORT Vid, Pid, BcdDevice, BcdUsb;
    UCHAR Class, SubClass, Protocol, Speed;
    UCHAR NumInterfaces, MaxPacket0, Configurations, DescriptorStatus;
    ULONG DeviceStatus;
    char Product[48];
    char Match[64];
} WH_USB_DEVICE;
#define IOCTL_KS_PROPERTY CTL_CODE(0x2f, 0x000, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_KS_WRITE_STREAM CTL_CODE(0x2f, 0x004, METHOD_NEITHER, FILE_WRITE_ACCESS)
#define IOCTL_KS_READ_STREAM CTL_CODE(0x2f, 0x005, METHOD_NEITHER, FILE_READ_ACCESS)
#define IOCTL_KS_ENABLE_EVENT CTL_CODE(0x2f, 0x001, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_KS_DISABLE_EVENT CTL_CODE(0x2f, 0x002, METHOD_NEITHER, FILE_ANY_ACCESS)

typedef struct { GUID Set; ULONG Id; ULONG Flags; } KSPROPERTY;
typedef struct { KSPROPERTY Property; ULONG PinId; ULONG Reserved; } KSP_PIN;
typedef struct { KSPROPERTY Property; ULONG NodeId; ULONG Reserved; } KSNODEPROPERTY;
typedef struct { KSNODEPROPERTY NodeProperty; LONG Channel; ULONG Reserved; } KSNODEPROPERTY_AUDIO_CHANNEL;
typedef struct { GUID Set; ULONG Id; ULONG Flags; } KSIDENTIFIER;
typedef struct { ULONG Size; ULONG Count; } KSMULTIPLE_ITEM;
typedef struct { ULONG PriorityClass; ULONG PrioritySubClass; } KSPRIORITY;
typedef struct { KSIDENTIFIER Interface; KSIDENTIFIER Medium; ULONG PinId; HANDLE PinToHandle; KSPRIORITY Priority; } KSPIN_CONNECT;
typedef struct { ULONG FormatSize, Flags, SampleSize, Reserved; GUID MajorFormat, SubFormat, Specifier; } KSDATAFORMAT;
typedef struct { KSDATAFORMAT DataRange; ULONG MaximumChannels, MinimumBitsPerSample, MaximumBitsPerSample,
                 MinimumSampleFrequency, MaximumSampleFrequency; } KSDATARANGE_AUDIO;
#pragma pack(push, 1)
typedef struct { WORD wFormatTag, nChannels; DWORD nSamplesPerSec, nAvgBytesPerSec; WORD nBlockAlign, wBitsPerSample, cbSize; } WAVEFMT;
#pragma pack(pop)
typedef struct { KSDATAFORMAT DataFormat; WAVEFMT WaveFormatEx; UCHAR Pad[6]; } KSDATAFORMAT_WAVE;
typedef struct { LONGLONG Time; ULONG Numerator, Denominator; } KSTIME;
typedef struct { ULONG Size, TypeSpecificFlags; KSTIME PresentationTime; LONGLONG Duration;
                 ULONG FrameExtent, DataUsed; PVOID Data; ULONG OptionsFlags; ULONG Pad; } KSSTREAM_HEADER;
typedef struct { ULONGLONG PlayOffset, WriteOffset; } KSAUDIO_POSITION;

typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } USTRING;
typedef struct { ULONG Length; HANDLE RootDirectory; USTRING *ObjectName; ULONG Attributes; PVOID Sd, Qos; } OBJATTR;
typedef struct { LONG Status; ULONG Information; } IOSB;
typedef LONG (WINAPI *NTCREATEFILE)(PHANDLE, ACCESS_MASK, OBJATTR *, IOSB *, PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);

static const GUID KSPROPSETID_Pin = {0x8C134960, 0x51AD, 0x11CF, {0x87, 0x8A, 0x94, 0xF8, 0x01, 0xC1, 0x00, 0x00}};
static const GUID KSPROPSETID_Connection = {0x1D58C920, 0xAC9B, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSPROPSETID_Topology = {0x720D4AC0, 0x7533, 0x11D0, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSPROPSETID_Audio = {0x45FFAAA0, 0x6E1B, 0x11D0, {0xBC, 0xF2, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const GUID KSINTERFACESETID_Standard = {0x1A8766A0, 0x62CE, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSMEDIUMSETID_Standard = {0x4747B320, 0x62CE, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSDATAFORMAT_TYPE_AUDIO = {0x73647561, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID KSDATAFORMAT_SUBTYPE_PCM = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID KSDATAFORMAT_SPECIFIER_WAVEFORMATEX = {0x05589f81, 0xc356, 0x11ce, {0xbf, 0x01, 0x00, 0xaa, 0x00, 0x55, 0x59, 0x5a}};
static const GUID KSNODETYPE_VOLUME = {0x3A5ACC00, 0xC557, 0x11D0, {0x8A, 0x2B, 0x00, 0xA0, 0xC9, 0x25, 0x5A, 0xC1}};
static const GUID KSNODETYPE_MUTE = {0x02B223C0, 0xC557, 0x11D0, {0x8A, 0x2B, 0x00, 0xA0, 0xC9, 0x25, 0x5A, 0xC1}};
static const WCHAR pinName[] = L"{146F1A80-4791-11D0-A5D6-28DB04C10000}\\";
static const WCHAR clockName[] = L"{53172480-4791-11D0-A5D6-28DB04C10000}\\";
static const WCHAR allocatorName[] = L"{642F5D00-4791-11D0-A5D6-28DB04C10000}\\";
static const GUID KSPROPSETID_StreamAllocator = {0xCF6E4342, 0xEC87, 0x11CF, {0xA1, 0x30, 0x00, 0x20, 0xAF, 0xD1, 0x56, 0xE4}};
typedef struct { ULONG OptionsFlags, PoolType, Frames, FrameSize, FileAlignment, Reserved; } KSALLOCATOR_FRAMING;
static const GUID KSEVENTSETID_Connection = {0x7f4bcbe0, 0x9ea5, 0x11cf, {0xa5, 0xd6, 0x28, 0xdb, 0x04, 0xc1, 0x00, 0x00}};
static const GUID KSEVENTSETID_LoopedStreaming = {0x4682B940, 0xC6EF, 0x11D0, {0x96, 0xD8, 0x00, 0xAA, 0x00, 0x51, 0xE5, 0x1D}};
static const GUID KSEVENTSETID_Clock = {0x364D8E20, 0x62C7, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSPROPSETID_Clock = {0xDF12A4C0, 0xAC17, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};

static int fail(const char *what)
{
    printf("%s failed, error %lu\n", what, GetLastError());
    return 1;
}

/* host register's failure: exit 2, never the 1 that means a service of the
 * name is already there, so the installer does not take a failure for it. */
static int failRegister(const char *what)
{
    printf("%s failed, error %lu\n", what, GetLastError());
    return 2;
}

/* the next PCI\VEN_, USB\VID_ or USB\CLASS_ ID in an upper-cased line */
static char *nextId(char *p)
{
    char *a = strstr(p, "PCI\\VEN_"), *b = strstr(p, "USB\\VID_"), *c = strstr(p, "USB\\CLASS_"), *best = a;
    if (b && (!best || b < best)) best = b;
    if (c && (!best || c < best)) best = c;
    return best;
}

/* The HardwareIds value being built: used bytes of strings, each with its
 * NUL, and the list's closing NUL at multi[used]. */
typedef struct { char *multi; int used, capacity; } IDLIST;

static void addId(IDLIST *l, const char *id)
{
    int n = (int)strlen(id), i;
    for (i = 0; i < l->used; i += (int)strlen(l->multi + i) + 1) if (!strcmp(l->multi + i, id)) return;
    if (l->used + n + 2 < l->capacity) { strcpy(l->multi + l->used, id); l->used += n + 1; }
    l->multi[l->used] = 0;
}

/* Collects every PCI and USB hardware ID of an INF (models of all sections).
 * Kept beside the models walk of infAllIds because it also finds the IDs of
 * decorated models sections, which an existing installation may rely on. */
static int infIds(const char *inf, IDLIST *l)
{
    FILE *f = fopen(inf, "rb");
    char line[512];
    if (!f) return -1;
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        for (p = line; *p; ++p) *p = (char)toupper((unsigned char)*p);
        p = line;
        while ((p = nextId(p)) != NULL) {
            char id[128];
            int n = 0;
            while (p[n] && p[n] != ',' && p[n] != ' ' && p[n] != '\t' && p[n] != '\r' && p[n] != '\n' && p[n] != ';' && n < 127) {
                id[n] = (char)toupper((unsigned char)p[n]);
                ++n;
            }
            id[n] = 0;
            addId(l, id);
            p += n;
            if (!*p) break;
        }
    }
    fclose(f);
    return 0;
}

/* ------------------------------------------------------- INF AddReg import
 * For every hardware ID of the INF's models the HKR entries of the install
 * section's AddReg sections (driver key), of its .HW section (hardware key)
 * and of its .Interfaces AddInterface sections (per reference string) are
 * stored under Drivers\<NAME>\AddReg\<ID>, with the DWORD Function telling
 * the host whether NAME is the device's function driver or is installed
 * on it otherwise (an upper filter). The host copies them to the device
 * when it starts it. NT decorations (.NTX86, .NT) are preferred like
 * Windows 2000 setup does. */
#define INF_LINES 4096
static char *infText, *infLine[INF_LINES];
static int infCount;

static void infLoad(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;
    char *p, *q;
    infCount = 0;
    if (!f) return;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    infText = malloc(n + 2);
    n = (long)fread(infText, 1, n, f);
    fclose(f);
    infText[n] = 0;
    for (p = infText; *p && infCount < INF_LINES;) {
        int quoted = 0;
        q = p;
        while (*q && *q != '\n') {
            if (*q == '"') quoted = !quoted;
            if (*q == ';' && !quoted) *q = 0;      /* comment: cut the rest */
            ++q;
        }
        if (*q) *q++ = 0;
        {
            char *e = p + strlen(p);
            while (e > p && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
            while (*p == ' ' || *p == '\t') ++p;
        }
        if (*p) infLine[infCount++] = p;
        p = q;
    }
}

/* Returns the index of the first line after [name], or -1. */
static int infSection(const char *name)
{
    int i;
    for (i = 0; i < infCount; ++i)
        if (infLine[i][0] == '[') {
            char *e = strchr(infLine[i], ']');
            if (e && (int)(e - infLine[i] - 1) == (int)strlen(name) && !strnicmp(infLine[i] + 1, name, strlen(name))) return i + 1;
        }
    return -1;
}

/* Copies a field, expanding %strings% and removing quotes. */
static void infExpand(const char *in, int length, char *out, int capacity)
{
    int n = 0, i;
    for (i = 0; i < length && n + 1 < capacity;) {
        if (in[i] == '"') { ++i; continue; }
        if (in[i] == '%') {
            int j = i + 1, k, s;
            while (j < length && in[j] != '%') ++j;
            if (j < length && j > i + 1 && (s = infSection("Strings")) >= 0) {
                for (k = s; k < infCount && infLine[k][0] != '['; ++k)
                    if (!strnicmp(infLine[k], in + i + 1, j - i - 1)) {
                        char *v = infLine[k] + (j - i - 1);
                        while (*v == ' ' || *v == '\t') ++v;
                        if (*v == '=') {
                            ++v;
                            while (*v == ' ' || *v == '\t') ++v;
                            while (*v && n + 1 < capacity) { if (*v != '"') out[n++] = *v; ++v; }
                            break;
                        }
                    }
                i = j + 1;
                continue;
            }
        }
        out[n++] = in[i++];
    }
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t')) --n;
    out[n] = 0;
    for (i = 0; out[i] == ' ' || out[i] == '\t'; ++i) ;
    if (i) memmove(out, out + i, strlen(out + i) + 1);
}

/* Splits "a, b, c" (respecting quotes) into expanded fields. */
static int infFields(const char *line, char fields[][256], int max)
{
    int count = 0, quoted = 0;
    const char *start = line, *p;
    for (p = line;; ++p) {
        if (*p == '"') quoted = !quoted;
        if ((*p == ',' && !quoted) || !*p) {
            if (count < max) infExpand(start, (int)(p - start), fields[count++], 256);
            if (!*p) break;
            start = p + 1;
        }
    }
    return count;
}

/* Value of "key = value" in a section (first match), expanded. */
static int infValue(int section, const char *key, char *out)
{
    int i;
    for (i = section; i >= 0 && i < infCount && infLine[i][0] != '['; ++i) {
        char *eq = strchr(infLine[i], '=');
        if (!eq) continue;
        infExpand(infLine[i], (int)(eq - infLine[i]), out, 256);
        if (!stricmp(out, key)) { infExpand(eq + 1, (int)strlen(eq + 1), out, 1024); return 1; }
    }
    return 0;
}

/* Writes the HKR lines of the AddReg sections listed in "list" below key. */
static int infAddReg(HKEY key, const char *list)
{
    static char names[16][256], f[6][256];
    int n = infFields(list, names, 16), i, written = 0;
    for (i = 0; i < n; ++i) {
        int s = infSection(names[i]), k;
        for (k = s; k >= 0 && k < infCount && infLine[k][0] != '['; ++k) {
            int c = infFields(infLine[k], f, 6);
            DWORD flags = c > 3 && f[3][0] ? strtoul(f[3], NULL, 0) : 0;
            HKEY sub;
            if (c < 3 || stricmp(f[0], "HKR")) continue;
            if (!f[1][0]) sub = key;                    /* RegCreateKey rejects an empty name */
            else if (RegCreateKey(key, f[1], &sub)) continue;
            if (flags & 4) RegDeleteValue(sub, f[2]);
            else if ((flags & 0x10001) == 0x10001) {
                DWORD v = 0;
                int b;
                if (c == 5 && !strchr(f[4], ' ')) v = strtoul(f[4], NULL, 0);
                for (b = 4; b < c && b < 8; ++b) v |= (DWORD)strtoul(f[b], NULL, 16) << (8 * (b - 4));
                if (c == 5) v = strtoul(f[4], NULL, 0);
                RegSetValueEx(sub, f[2], 0, REG_DWORD, (BYTE *)&v, 4);
            } else if (flags & 1) {
                BYTE data[64];
                int b, m = 0;
                for (b = 4; b < c && m < 64; ++b) data[m++] = (BYTE)strtoul(f[b], NULL, 16);
                RegSetValueEx(sub, f[2], 0, REG_BINARY, data, m);
            } else {
                char *value = c > 4 ? f[4] : "";
                DWORD type = flags & 0x20000 ? REG_EXPAND_SZ : REG_SZ;
                if (flags & 0x10000) {
                    static char multi[512];
                    int b, m = 0;
                    for (b = 4; b < c; ++b) { strcpy(multi + m, f[b]); m += (int)strlen(f[b]) + 1; }
                    multi[m++] = 0;
                    RegSetValueEx(sub, f[2], 0, REG_MULTI_SZ, (BYTE *)multi, m);
                } else RegSetValueEx(sub, f[2], 0, type, (BYTE *)value, (DWORD)strlen(value) + 1);
            }
            if (sub != key) RegCloseKey(sub);
            ++written;
        }
    }
    return written;
}

/* Finds the install section to use: NTX86, NT or undecorated. */
static int infInstall(const char *base, const char *suffix, char *chosen)
{
    static const char *decorations[] = { ".NTX86", ".NT", "" };
    int i;
    for (i = 0; i < 3; ++i) {
        sprintf(chosen, "%s%s%s", base, decorations[i], suffix);
        if (infSection(chosen) >= 0) return infSection(chosen);
    }
    return -1;
}

/* Calls visit with the install section and each hardware ID of every models
 * section [Manufacturer] names. Only the undecorated models section is read
 * (the first field after '='): the IDs of a decorated one stand for systems
 * newer than the host's. IDs are upper-cased, as the host compares them. */
typedef void (*INFVISIT)(const char *install, const char *id, void *context);

static void infModels(INFVISIT visit, void *context)
{
    static char f[16][256], models[1][256];
    int m = infSection("Manufacturer");
    for (; m >= 0 && m < infCount && infLine[m][0] != '['; ++m) {
        char *eq = strchr(infLine[m], '=');
        int s, k;
        if (!eq) continue;
        infFields(eq + 1, models, 1);
        for (s = infSection(models[0]), k = s; s >= 0 && k < infCount && infLine[k][0] != '['; ++k) {
            char *e = strchr(infLine[k], '=');
            int c, id;
            if (!e) continue;
            c = infFields(e + 1, f, 16);
            for (id = 1; id < c; ++id) {
                char *p;
                if (!f[id][0]) continue;
                for (p = f[id]; *p; ++p) *p = (char)toupper((unsigned char)*p);
                visit(f[0], f[id], context);
            }
        }
    }
}

static void collectId(const char *install, const char *id, void *context)
{
    (void)install;
    addId((IDLIST *)context, id);
}

/* The IDs of the raw scan of infIds and of the models sections. */
static int infAllIds(const char *inf, IDLIST *l)
{
    if (infIds(inf, l) < 0) return -1;
    infLoad(inf);
    infModels(collectId, l);
    free(infText);
    infText = NULL;
    return 0;
}

/* Function value of service NAME for a device of this install section: 1
 * when an AddService line names NAME with SPSVCINST_ASSOCSERVICE (0x2), so
 * NAME is the device's function driver; 0 when NAME is installed for the
 * device without it, as a filter the .HW section names in UpperFilters; -1
 * when no line names NAME, which leaves the host's older assumption that
 * NAME is the function driver. Include= and Needs= are not followed: what
 * they pull in names other services (machine.inf's PCI_DRV names pci). */
static int infFunction(const char *install, const char *name)
{
    static char key[256], a[3][256], section[300];
    int s = infInstall(install, ".Services", section), i, function = -1;
    for (i = s; i >= 0 && i < infCount && infLine[i][0] != '['; ++i) {
        char *q = strchr(infLine[i], '=');
        int c;
        if (!q) continue;
        infExpand(infLine[i], (int)(q - infLine[i]), key, 256);
        if (stricmp(key, "AddService")) continue;
        c = infFields(q + 1, a, 3);
        if (c < 1 || stricmp(a[0], name)) continue;
        if (c > 1 && (strtoul(a[1], NULL, 0) & 2)) function = 1;
        else if (function < 0) function = 0;
    }
    return function;
}

typedef struct { const char *name; int values, ids, function[2]; } INFIMPORT;

static void importId(const char *installName, const char *id, void *context)
{
    INFIMPORT *x = (INFIMPORT *)context;
    static char value[1024], section[300], key[600];
    int install, w = 0, function;
    char *p;
    HKEY h;
    sprintf(key, HOST_KEY "\\Drivers\\%s\\AddReg\\%s", x->name, id);
    for (p = key + strlen(HOST_KEY "\\Drivers\\") + strlen(x->name) + strlen("\\AddReg\\"); *p; ++p) if (*p == '\\') *p = '#';
    if (RegCreateKey(HKEY_LOCAL_MACHINE, key, &h)) return;
    if ((install = infInstall(installName, "", section)) >= 0 && infValue(install, "AddReg", value)) {
        HKEY d;
        if (!RegCreateKey(h, "Driver", &d)) { w += infAddReg(d, value); RegCloseKey(d); }
    }
    if ((install = infInstall(installName, ".HW", section)) >= 0 && infValue(install, "AddReg", value)) {
        HKEY d;
        if (!RegCreateKey(h, "Hardware", &d)) { w += infAddReg(d, value); RegCloseKey(d); }
    }
    if ((install = infInstall(installName, ".Interfaces", section)) >= 0) {
        int i;
        for (i = install; i < infCount && infLine[i][0] != '['; ++i) {
            char *q = strchr(infLine[i], '=');
            static char a[4][256];
            HKEY d;
            if (!q) continue;
            infExpand(infLine[i], (int)(q - infLine[i]), value, 256);
            if (stricmp(value, "AddInterface") || infFields(q + 1, a, 4) < 3) continue;
            sprintf(section, "Interfaces\\%s", a[1]);
            if (!RegCreateKey(h, section, &d)) {
                int sub = infSection(a[2]);
                if (sub >= 0 && infValue(sub, "AddReg", value)) w += infAddReg(d, value);
                RegCloseKey(d);
            }
        }
    }
    function = infFunction(installName, x->name);
    if (function >= 0) {
        DWORD v = (DWORD)function;
        RegSetValueEx(h, "Function", 0, REG_DWORD, (BYTE *)&v, 4);
        ++x->function[function];
    } else RegDeleteValue(h, "Function");          /* a reinstalled INF may no longer name NAME */
    /* The INF's class and class GUID, which the host answers for the device
     * (DevicePropertyClassName, DevicePropertyClassGuid) as Windows 2000
     * answers them from the INF it installed. */
    install = infSection("Version");
    if (install >= 0 && infValue(install, "Class", value) && value[0])
        RegSetValueEx(h, "Class", 0, REG_SZ, (BYTE *)value, (DWORD)strlen(value) + 1);
    else RegDeleteValue(h, "Class");
    if (install >= 0 && infValue(install, "ClassGUID", value) && value[0])
        RegSetValueEx(h, "ClassGuid", 0, REG_SZ, (BYTE *)value, (DWORD)strlen(value) + 1);
    else RegDeleteValue(h, "ClassGuid");
    RegCloseKey(h);
    x->values += w;
    ++x->ids;
}

static void importInf(const char *inf, const char *name)
{
    INFIMPORT x;
    memset(&x, 0, sizeof(x));
    x.name = name;
    infLoad(inf);
    infModels(importId, &x);
    printf("INF settings: %d value(s) for %d hardware ID(s) of %s; Function 1 for %d, Function 0 for %d\n",
           x.values, x.ids, inf, x.function[1], x.function[0]);
    free(infText);
    infText = NULL;
}

/* The file operations of hostctl_lib.h on the real disk. */
static int diskMakeTemp(void *context, const char *folder, char *out)
{
    (void)context;
    return GetTempFileName(folder, "STR", 0, out) != 0;     /* creates the file, so the name is ours alone */
}

static int diskExists(void *context, const char *path)
{
    (void)context;
    return GetFileAttributes(path) != 0xFFFFFFFF;
}

static int diskCopy(void *context, const char *from, const char *to)
{
    (void)context;
    return CopyFile(from, to, FALSE) != 0;
}

static int diskMoveNew(void *context, const char *from, const char *to)
{
    (void)context;
    return MoveFile(from, to) != 0;         /* no MOVEFILE_REPLACE_EXISTING: it fails when TO exists */
}

static int diskWritable(void *context, const char *path)
{
    (void)context;
    return SetFileAttributes(path, FILE_ATTRIBUTE_NORMAL) != 0;     /* CopyFile keeps a read-only source's attribute */
}

static int diskRemove(void *context, const char *path)
{
    (void)context;
    return DeleteFile(path) != 0;
}

/* The driver host's registration and removal on the real system: the image
 * copy and delayed removal of hostctl_lib.h, and the Service Control
 * Manager. The image copy replaces a file already there, as install's
 * CopyFile does; the removal deletes the file and, when it is in use, is
 * delayed to the next reboot. */
static int hostCopy(void *context, const char *from, const char *to)
{
    (void)context;
    return CopyFile(from, to, FALSE) != 0;
}

static int hostRemove(void *context, const char *path)
{
    (void)context;
    if (DeleteFile(path)) return 1;
    return MoveFileExA(path, NULL, MOVEFILE_DELAY_UNTIL_REBOOT) != 0;
}

static int hostOpen(void *context, void **out)
{
    (void)context;
    *out = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    return *out != NULL;
}

static int hostCreate(void *context, void *scm)
{
    SC_HANDLE svc;
    (void)context;
    svc = CreateService(scm, "WDMHOST", "WINWDM driver host", SERVICE_ALL_ACCESS, SERVICE_KERNEL_DRIVER,
                        SERVICE_DEMAND_START, SERVICE_ERROR_NORMAL, "\\SystemRoot\\System32\\drivers\\WDMHOST.SYS",
                        NULL, NULL, NULL, NULL, NULL);
    if (svc) { CloseServiceHandle(svc); return 1; }
    return GetLastError() == ERROR_SERVICE_EXISTS ? 0 : -1;
}

static int hostStop(void *context, void *scm)
{
    SC_HANDLE svc = OpenService(scm, "WDMHOST", SERVICE_STOP | SERVICE_QUERY_STATUS);
    SERVICE_STATUS state;
    (void)context;
    if (!svc) return 0;                          /* best effort */
    ControlService(svc, SERVICE_CONTROL_STOP, &state);
    CloseServiceHandle(svc);
    return 1;
}

static int hostDelete(void *context, void *scm)
{
    SC_HANDLE svc = OpenService(scm, "WDMHOST", DELETE);
    (void)context;
    if (!svc) return GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST;   /* nothing to remove */
    if (DeleteService(svc)) { CloseServiceHandle(svc); return 1; }
    CloseServiceHandle(svc);
    return 0;
}

static void hostClose(void *context, void *handle)
{
    (void)context;
    CloseServiceHandle(handle);
}

static const HcHost hostOps = {NULL, hostCopy, hostRemove, hostOpen, hostCreate, hostStop, hostDelete, hostClose};

/* Whether the driver file imports MODULE; -1 for an unreadable or invalid image. */
static int fileImportScan(const char *file, const char *module)
{
    HANDLE h = CreateFile(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size, got = 0;
    unsigned char *data;
    int result = -1;
    if (h == INVALID_HANDLE_VALUE) return -1;
    size = GetFileSize(h, NULL);
    if (size != 0xFFFFFFFF && size < 0x1000000 && (data = (unsigned char *)malloc(size ? size : 1)) != NULL) {
        if (ReadFile(h, data, size, &got, NULL) && got == size) result = HcImportsModule(data, size, module);
        free(data);
    }
    CloseHandle(h);
    return result;
}

static int fileImports(const char *file, const char *module)
{ return fileImportScan(file, module) == 1; }

typedef struct { HKEY service, parameters; int madeParameters; const HcAdopt *desc; } AdoptionKeys;

/* The value name of index WHICH: 0 ImagePath, 1 and 2 the scheme's saved and
 * image values, 3 Start, 4 and 5 the other scheme's saved and image values. */
static const char *adoptionValueName(const HcAdopt *desc, int which)
{
    if (which == 0) return "ImagePath";
    if (which == 3) return "Start";
    if (which == 4) return desc->otherSaved;
    if (which == 5) return desc->otherImage;
    return desc->valueName[which];
}

static int adoptionRead(void *context, int which, HcValue *v)
{
    AdoptionKeys *k = (AdoptionKeys *)context;
    const char *name = adoptionValueName(k->desc, which);
    HKEY key = (which == 0 || which == 3) ? k->service : k->parameters;
    DWORD size = sizeof(v->data), type = 0;
    LONG r;
    if (!key) return 0;
    r = RegQueryValueEx(key, name, NULL, &type, v->data, &size);
    if (r == ERROR_FILE_NOT_FOUND) return 0;
    if (r != ERROR_SUCCESS) return -1;
    v->type = type; v->size = size;
    return 1;
}

static int adoptionWrite(void *context, int which, const HcValue *v)
{
    AdoptionKeys *k = (AdoptionKeys *)context;
    HKEY key;
    LONG r;
    if (which && !k->parameters) {
        if (!v->present) return 1;
        if (RegCreateKey(k->service, "Parameters", &k->parameters)) return 0;
        k->madeParameters = 1;
    }
    key = which ? k->parameters : k->service;
    if (v->present) r = RegSetValueEx(key, adoptionValueName(k->desc, which), 0, v->type, v->data, v->size);
    else r = RegDeleteValue(key, adoptionValueName(k->desc, which));
    return r == ERROR_SUCCESS || (!v->present && r == ERROR_FILE_NOT_FOUND);
}

static int adoptionImports(void *context, const char *path, const char *module)
{
    (void)context;
    return fileImportScan(path, module);
}

/* The module rule (record 0039, section 3.2): the target may import only
 * ntoskrnl.exe, hal.dll, usbd.sys and ks.sys; the first import outside that set is
 * named. */
static int adoptionForeign(void *context, const char *path, char *out, int outCap)
{
    static const char *const allowed[] = { "ntoskrnl.exe", "hal.dll", "usbd.sys", "ks.sys" };
    HANDLE h;
    DWORD size, got = 0;
    unsigned char *data;
    int result = -1;
    (void)context;
    h = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    size = GetFileSize(h, NULL);
    if (size != 0xFFFFFFFF && size < 0x1000000 && (data = (unsigned char *)malloc(size ? size : 1)) != NULL) {
        if (ReadFile(h, data, size, &got, NULL) && got == size) {
            result = HcForeignImport(data, size, allowed, sizeof(allowed) / sizeof(allowed[0]), out, outCap);
            if (result == 0 && HcImportsModule(data, size, "ks.sys") == 1) result = 2;
        }
        free(data);
    }
    CloseHandle(h);
    return result;
}

static int adoptionStubExists(void *context, const char *path)
{
    DWORD attributes;
    (void)context;
    attributes = GetFileAttributes(path);
    return attributes != 0xFFFFFFFF && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

/* The registry operations of hostctl_lib.h's in-use scan on the real
 * registry. next maps RegEnumKey's ERROR_NO_MORE_ITEMS to the clean end and
 * any other failure to unreadable; openParameters and readImage map
 * ERROR_FILE_NOT_FOUND (no Parameters key, no value) to absent and any other
 * failure to unreadable, so the scan never takes a key or value it could not
 * read for free, as NSIS's EnumRegKey could. */
typedef struct { HKEY services, service, parameters; } InuseKeys;

static int inuseNext(void *context, unsigned index, char *name, int capacity)
{
    InuseKeys *k = (InuseKeys *)context;
    LONG r = RegEnumKey(k->services, index, name, capacity);
    return r == ERROR_SUCCESS ? 1 : r == ERROR_NO_MORE_ITEMS ? 0 : -1;
}

static int inuseOpenService(void *context, const char *name)
{
    InuseKeys *k = (InuseKeys *)context;
    k->service = NULL;
    return RegOpenKey(k->services, name, &k->service) == ERROR_SUCCESS ? 1 : -1;
}

static int inuseReadImagePath(void *context, char *value, int capacity)
{
    InuseKeys *k = (InuseKeys *)context;
    DWORD size = (DWORD)capacity, type;
    LONG r = RegQueryValueEx(k->service, "ImagePath", NULL, &type, (BYTE *)value, &size);
    return r == ERROR_SUCCESS ? 1 : r == ERROR_FILE_NOT_FOUND ? 0 : -1;
}

static int inuseOpenParameters(void *context)
{
    InuseKeys *k = (InuseKeys *)context;
    LONG r;
    k->parameters = NULL;
    r = RegOpenKey(k->service, "Parameters", &k->parameters);
    return r == ERROR_SUCCESS ? 1 : r == ERROR_FILE_NOT_FOUND ? 0 : -1;
}

static int inuseReadImage(void *context, char *value, int capacity)
{
    InuseKeys *k = (InuseKeys *)context;
    DWORD size = (DWORD)capacity, type;
    LONG r = RegQueryValueEx(k->parameters, "WkNdis51Image", NULL, &type, (BYTE *)value, &size);
    return r == ERROR_SUCCESS || r == ERROR_MORE_DATA ? 1 : r == ERROR_FILE_NOT_FOUND ? 0 : -1;
}

static int inuseReadImageWdm120(void *context, char *value, int capacity)
{
    InuseKeys *k = (InuseKeys *)context;
    DWORD size = (DWORD)capacity, type;
    LONG r = RegQueryValueEx(k->parameters, "WkW120Image", NULL, &type, (BYTE *)value, &size);
    return r == ERROR_SUCCESS || r == ERROR_MORE_DATA ? 1 : r == ERROR_FILE_NOT_FOUND ? 0 : -1;
}

static void inuseCloseKeys(void *context)
{
    InuseKeys *k = (InuseKeys *)context;
    if (k->parameters) { RegCloseKey(k->parameters); k->parameters = NULL; }
    if (k->service) { RegCloseKey(k->service); k->service = NULL; }
}

/* HOSTCTL ndis51 inuse: whether any service under System\CurrentControlSet\Services
 * is still adopted through the NDIS 5.1 loader stubs (record 0044, section
 * 3.4; question 466). Exit 0 when none is left, 1 when one or more remain
 * (each name printed), 2 when a key or value could not be read. The
 * uninstaller runs it before deleting the stubs, since NSIS's EnumRegKey
 * cannot tell a clean end of the services from a failure. */
static int ndis51InUse(void)
{
    InuseKeys keys;
    HcInuse ops;
    char names[4096], what[512];
    LONG r;
    int result;
    memset(&keys, 0, sizeof(keys));
    r = RegOpenKey(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services", &keys.services);
    if (r != ERROR_SUCCESS) {
        printf("ndis51 inuse: cannot open the Services key, error %ld\n", r);
        return 2;
    }
    ops.context = &keys;
    ops.next = inuseNext;
    ops.openService = inuseOpenService;
    ops.readImagePath = inuseReadImagePath;
    ops.openParameters = inuseOpenParameters;
    ops.readImage = inuseReadImage;
    ops.closeKeys = inuseCloseKeys;
    result = HcNdis51InUse(&ops, names, sizeof(names), what, sizeof(what));
    RegCloseKey(keys.services);
    if (result == HC_INUSE_FOUND) printf("ndis51 inuse: adopted miniport(s): %s\n", names);
    else if (result == HC_INUSE_UNREADABLE) printf("ndis51 inuse: %s\n", what);
    else printf("ndis51 inuse: no adopted miniport remains\n");
    return result;
}

static int ndis51Version(const char *target, const char *setting)
{
    HKEY key;
    char path[512];
    DWORD value, type, size = 0;
    LONG error;
    if ((strcmp(setting, "0") && strcmp(setting, "1")) ||
        !HcNdis51VersionKey(path, target, (GetVersion() & 0x80000000UL) != 0)) {
        printf("usage: HOSTCTL ndis51 version SERVICE|NNNN 0|1\n");
        return 2;
    }
    value = (DWORD)(setting[0] - '0');
    error = RegOpenKey(HKEY_LOCAL_MACHINE, path, &key);
    if (error == ERROR_SUCCESS) {
        error = RegQueryValueEx(key, "WkNdis51Image", NULL, &type, NULL, &size);
        if (error == ERROR_SUCCESS && (type != REG_SZ || size <= 1)) error = ERROR_INVALID_DATA;
        if (error == ERROR_SUCCESS)
            error = RegSetValueEx(key, "WkNdis51ReportVersion", 0, REG_DWORD, (const BYTE *)&value, sizeof(value));
        RegCloseKey(key);
    }
    if (error != ERROR_SUCCESS) {
        printf("ndis51 version %s: cannot set the adopted driver's version, error %ld\n", target, error);
        return 1;
    }
    printf("ndis51 version %s: NDIS 5.%lu after reload\n", target, value);
    return 0;
}

static int netAdoptionRead(void *context, int which, HcValue *v)
{
    DWORD size = sizeof(v->data), type;
    LONG r = RegQueryValueEx(*(HKEY *)context, hcNetNames[which], NULL, &type, v->data, &size);
    if (r == ERROR_FILE_NOT_FOUND) return 0;
    if (r != ERROR_SUCCESS) return -1;
    v->type = type; v->size = size;
    return 1;
}

static int netAdoptionWrite(void *context, int which, const HcValue *v)
{
    HKEY key = *(HKEY *)context;
    const char *name = hcNetNames[which];
    LONG r = v->present ? RegSetValueEx(key, name, 0, v->type, v->data, v->size) : RegDeleteValue(key, name);
    return r == ERROR_SUCCESS || (!v->present && r == ERROR_FILE_NOT_FOUND);
}

static int netShortCompanion(const char *path, char *leaf, unsigned capacity)
{
    WIN32_FIND_DATAA file;
    HANDLE search;
    const char *name;
    size_t length;
    /* HOSTCTL also loads on NT 3.1. FindFirstFileA supplies the DOS leaf
     * without adding a dependency on GetShortPathNameA. */
    search = FindFirstFileA(path, &file);
    if (search == INVALID_HANDLE_VALUE) return 0;
    FindClose(search);
    name = file.cAlternateFileName[0] ? file.cAlternateFileName : file.cFileName;
    length = strlen(name);
    if (length >= capacity) return 0;
    memcpy(leaf, name, length + 1);
    return (int)length;
}

static int ndis51Net(const char *target, int release)
{
    HKEY key;
    HANDLE mutex;
    DWORD wait;
    HcAdoption ops = { NULL, netAdoptionRead, netAdoptionWrite, NULL, adoptionStubExists, NULL };
    char path[512], system[MAX_PATH];
    const char *why;
    int result;
    LONG error;
    UINT length = GetSystemDirectory(system, sizeof(system));
    if (!HcNdis51VersionKey(path, target, 1) || !length || length >= sizeof(system)) {
        printf("ndis51: a four-digit Net class instance and a SYSTEM directory are required\n");
        return 2;
    }
    mutex = CreateMutex(NULL, FALSE, "WINWDM-NDIS51-Net-Adoption");
    if (!mutex) return fail("ndis51 adoption mutex");
    wait = WaitForSingleObject(mutex, INFINITE);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        CloseHandle(mutex);
        return fail("ndis51 wait for adoption mutex");
    }
    error = RegOpenKey(HKEY_LOCAL_MACHINE, path, &key);
    if (error != ERROR_SUCCESS) {
        printf("ndis51: cannot open Net class instance %s, error %ld\n", target, error);
        result = 0;
    } else {
        ops.context = &key;
        result = HcNdis51Net(&ops, netShortCompanion, system, target, release, &why);
        RegCloseKey(key);
        printf("ndis51 %s: %s\n", target, why);
    }
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return result == 1 ? 0 : 1;
}

static int ndis51(int argc, char **argv)
{
    AdoptionKeys keys;
    HcAdoption ops;
    char service[512], drivers[MAX_PATH];
    const char *why;
    LONG r;
    UINT length;
    int release, result;
    if (argc == 3 && !stricmp(argv[2], "inuse")) return ndis51InUse();
    if (argc == 5 && !stricmp(argv[2], "version")) return ndis51Version(argv[3], argv[4]);
    if (argc != 4 || (stricmp(argv[2], "adopt") && stricmp(argv[2], "release"))) {
        printf("usage: HOSTCTL ndis51 adopt SERVICE|NNNN\n       HOSTCTL ndis51 release SERVICE|NNNN\n       HOSTCTL ndis51 version SERVICE|NNNN 0|1\n       HOSTCTL ndis51 inuse\n");
        return 2;
    }
    release = !stricmp(argv[2], "release");
    if (GetVersion() & 0x80000000UL) return ndis51Net(argv[3], release);
    if (!argv[3][0] || strchr(argv[3], '\\') || strchr(argv[3], '/') || strlen(argv[3]) > 400) {
        printf("ndis51: invalid service name\n"); return 1;
    }
    memset(&keys, 0, sizeof(keys));
    keys.desc = &HcNdis51Desc;
    strcpy(service, "System\\CurrentControlSet\\Services\\"); strcat(service, argv[3]);
    r = RegOpenKey(HKEY_LOCAL_MACHINE, service, &keys.service);
    if (r) { printf("ndis51: cannot open service %s, error %ld\n", argv[3], r); return 1; }
    r = RegOpenKey(keys.service, "Parameters", &keys.parameters);
    if (r != ERROR_SUCCESS && r != ERROR_FILE_NOT_FOUND) {
        printf("ndis51: cannot open Parameters, error %ld\n", r);
        RegCloseKey(keys.service); return 1;
    }
    length = GetSystemDirectory(drivers, sizeof(drivers));
    if (!length || length >= sizeof(drivers) - 9) {
        printf("ndis51: cannot find System32\\Drivers\n");
        if (keys.parameters) RegCloseKey(keys.parameters);
        RegCloseKey(keys.service); return 1;
    }
    strcat(drivers, "\\Drivers");
    ops.context = &keys; ops.read = adoptionRead; ops.write = adoptionWrite;
    ops.imports = adoptionImports; ops.exists = adoptionStubExists; ops.foreign = NULL;
    result = HcNdis51(&ops, drivers, release, &why);
    if (keys.parameters) RegCloseKey(keys.parameters);
    if (!result && keys.madeParameters) {
        r = RegDeleteKey(keys.service, "Parameters");
        if (r) printf("ndis51: cannot remove new Parameters key, error %ld\n", r);
    }
    RegCloseKey(keys.service);
    printf("ndis51 %s: %s\n", argv[3], why);
    return result == 1 ? 0 : 1;
}

/* HOSTCTL wdm120 inuse: whether any service under System\CurrentControlSet\Services
 * is still adopted through the WDM 1.20 loader stubs (record 0039, section
 * 3.2). Exit 0 when none is left, 1 when one or more remain (each name
 * printed), 2 when a key or value could not be read. */
static int wdm120InUse(void)
{
    InuseKeys keys;
    HcInuse ops;
    char names[4096], what[512];
    LONG r;
    int result;
    memset(&keys, 0, sizeof(keys));
    r = RegOpenKey(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services", &keys.services);
    if (r != ERROR_SUCCESS) {
        printf("wdm120 inuse: cannot open the Services key, error %ld\n", r);
        return 2;
    }
    ops.context = &keys;
    ops.next = inuseNext;
    ops.openService = inuseOpenService;
    ops.readImagePath = inuseReadImagePath;
    ops.openParameters = inuseOpenParameters;
    ops.readImage = inuseReadImageWdm120;
    ops.closeKeys = inuseCloseKeys;
    result = HcWdm120InUse(&ops, names, sizeof(names), what, sizeof(what));
    RegCloseKey(keys.services);
    if (result == HC_INUSE_FOUND) printf("wdm120 inuse: adopted driver(s): %s\n", names);
    else if (result == HC_INUSE_UNREADABLE) printf("wdm120 inuse: %s\n", what);
    else printf("wdm120 inuse: no adopted driver remains\n");
    return result;
}

/* One REG_DWORD of KEY as hostctl_lib.h's HcWdm120Placed takes it. */
static void readDword(HKEY key, const char *name, HcDword *d)
{
    DWORD type = 0, size = 4, value = 0;
    LONG r = RegQueryValueEx(key, name, NULL, &type, (BYTE *)&value, &size);
    d->found = r == ERROR_SUCCESS ? 1 : r == ERROR_FILE_NOT_FOUND ? 0 : -1;
    d->type = type; d->size = size; d->value = value;
}

/* HOSTCTL wdm120 placed: the kit's record of the WDM 1.20 stubs it placed on
 * Windows 2000, as an exit code for the uninstaller (hostctl_lib.h,
 * HcWdm120Placed): 0 none, 100 + the count of files moved, 2 unsure. */
static int wdm120Placed(void)
{
    HKEY h;
    HcDword record, count;
    LONG r;
    int key, result;
    memset(&record, 0, sizeof(record));
    memset(&count, 0, sizeof(count));
    r = RegOpenKey(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit", &h);
    key = r == ERROR_SUCCESS ? 0 : r == ERROR_FILE_NOT_FOUND ? 1 : -1;
    if (key == 0) {
        readDword(h, "Wdm120Supplement", &record);
        readDword(h, "Wdm120Moved", &count);
        RegCloseKey(h);
    }
    result = HcWdm120Placed(key, &record, &count);
    if (result == HC_PLACED_NONE) printf("wdm120 placed: no record of the kit's\n");
    else if (result == HC_PLACED_UNSURE) printf("wdm120 placed: the kit's record cannot be read\n");
    else printf("wdm120 placed: %d of the supplement and its stubs\n", result - HC_PLACED_BASE);
    return result;
}

#define WDM120_MARK_KEY "Software\\WdmKit\\Wdm120Busy"

/* The kit's mark for its WDM 1.20 stubs, made only if it is not there
 * (HcWdm120Mark): taken by the uninstaller for its scan and deletes and by
 * HOSTCTL wdm120 adopt for its checks and write, so that the two never run
 * at once. ERROR gets the create's result. */
static int wdm120Take(LONG *error)
{
    HKEY h;
    DWORD disposition = 0;
    LONG r = RegCreateKeyEx(HKEY_LOCAL_MACHINE, WDM120_MARK_KEY, 0, NULL, REG_OPTION_NON_VOLATILE,
                            KEY_READ, NULL, &h, &disposition);
    if (r == ERROR_SUCCESS) RegCloseKey(h);
    *error = r;
    return HcWdm120Mark(r == ERROR_SUCCESS && disposition == REG_CREATED_NEW_KEY,
                        r == ERROR_SUCCESS && disposition == REG_OPENED_EXISTING_KEY);
}

/* HOSTCTL wdm120 mark: the uninstaller's take of the mark: exit 0 made, 1
 * there already, 2 failed. */
static int wdm120Mark(void)
{
    LONG r;
    int result = wdm120Take(&r);
    if (result == HC_MARK_MADE) printf("wdm120 mark: made\n");
    else if (result == HC_MARK_TAKEN)
        printf("wdm120 mark: setup, a removal, an adoption or a release holds it (the key HKEY_LOCAL_MACHINE\\%s)\n",
               WDM120_MARK_KEY);
    else printf("wdm120 mark: cannot be made, error %ld\n", r);
    return result;
}

/* HOSTCTL wdm120 adopt/release/inuse: the WDM 1.20 loader stubs on Windows
 * 2000 (record 0039, section 3.2; record 0042, section 6 step 5). */
static int wdm120Apply(const char *name, int release);
static int wdm120Stubs(int argc, char **argv)
{
    LONG r;
    int release, held, result;
    if ((GetVersion() & 0xff) != 5) {
        printf("wdm120 adopt, release and inuse are for Windows 2000\n");
        return 2;
    }
    if (argc == 3 && !stricmp(argv[2], "inuse")) return wdm120InUse();
    if (argc != 4 || (stricmp(argv[2], "adopt") && stricmp(argv[2], "release"))) {
        printf("usage: HOSTCTL wdm120 adopt SERVICE\n       HOSTCTL wdm120 release SERVICE\n       HOSTCTL wdm120 inuse\n");
        return 2;
    }
    release = !stricmp(argv[2], "release");
    if (!argv[3][0] || strchr(argv[3], '\\') || strchr(argv[3], '/') || strlen(argv[3]) > 400) {
        printf("wdm120: invalid service name\n"); return 1;
    }
    /* An adoption or a release holds the kit's mark through its checks,
     * its writes and their rollback, as setup holds it while it places the
     * stubs and the uninstaller through its scan and deletes: an adoption
     * either ends before the uninstaller's scan, which then finds it, or
     * starts after the stubs are deleted, and HcWdm120 refuses it; and no
     * release's rollback lands between the scan and the deletes. */
    held = wdm120Take(&r);
    if (held != HC_MARK_MADE) {
        if (held == HC_MARK_TAKEN)
            printf("wdm120 %s: the kit is being installed or removed, or another adoption or release is under way; nothing changed. "
                   "If none is running, delete the key HKEY_LOCAL_MACHINE\\%s with the registry editor, then try again.\n",
                   argv[3], WDM120_MARK_KEY);
        else
            printf("wdm120 %s: cannot make the kit's mark, error %ld; nothing changed\n", argv[3], r);
        return 1;
    }
    result = wdm120Apply(argv[3], release);
    r = RegDeleteKey(HKEY_LOCAL_MACHINE, WDM120_MARK_KEY);
    if (r != ERROR_SUCCESS) {
        printf("wdm120: cannot take away the kit's mark, error %ld; delete the key HKEY_LOCAL_MACHINE\\%s with the registry editor\n",
               r, WDM120_MARK_KEY);
        return 1;
    }
    return result;
}

/* The adoption or release of one service, its checks and its write. */
static int wdm120Apply(const char *name, int release)
{
    AdoptionKeys keys;
    HcAdoption ops;
    char service[512], drivers[MAX_PATH];
    const char *why;
    LONG r;
    UINT length;
    int result;
    memset(&keys, 0, sizeof(keys));
    keys.desc = &HcWdm120Desc;
    strcpy(service, "System\\CurrentControlSet\\Services\\"); strcat(service, name);
    r = RegOpenKey(HKEY_LOCAL_MACHINE, service, &keys.service);
    if (r) { printf("wdm120: cannot open service %s, error %ld\n", name, r); return 1; }
    r = RegOpenKey(keys.service, "Parameters", &keys.parameters);
    if (r != ERROR_SUCCESS && r != ERROR_FILE_NOT_FOUND) {
        printf("wdm120: cannot open Parameters, error %ld\n", r);
        RegCloseKey(keys.service); return 1;
    }
    length = GetSystemDirectory(drivers, sizeof(drivers));
    if (!length || length >= sizeof(drivers) - 9) {
        printf("wdm120: cannot find System32\\Drivers\n");
        if (keys.parameters) RegCloseKey(keys.parameters);
        RegCloseKey(keys.service); return 1;
    }
    strcat(drivers, "\\Drivers");
    ops.context = &keys; ops.read = adoptionRead; ops.write = adoptionWrite;
    ops.imports = adoptionImports; ops.exists = adoptionStubExists; ops.foreign = adoptionForeign;
    result = HcWdm120(&ops, drivers, release, &why);
    if (keys.parameters) RegCloseKey(keys.parameters);
    if (!result && keys.madeParameters) {
        r = RegDeleteKey(keys.service, "Parameters");
        if (r) printf("wdm120: cannot remove new Parameters key, error %ld\n", r);
    }
    RegCloseKey(keys.service);
    printf("wdm120 %s: %s\n", name, why);
    return result == 1 ? 0 : 1;
}

/* A driver that imports stream.sys needs it in System32\Drivers, where the
 * host's loader looks (design record 0033, section 3.9, question 327): put
 * the STREAM.SYS beside HOSTCTL.EXE there when none is, and never over one
 * that is. */
static void placeStreamLibrary(const char *driverFile)
{
    static const HcFiles disk = {NULL, diskMakeTemp, diskExists, diskCopy, diskMoveNew, diskWritable, diskRemove};
    char drivers[MAX_PATH], here[MAX_PATH], stray[HC_PATH_CAP];
    int result;
    if (!fileImports(driverFile, "stream.sys")) return;
    if (!GetSystemDirectory(drivers, MAX_PATH - 20)) return;
    strcat(drivers, "\\drivers");
    if (!GetModuleFileName(NULL, here, MAX_PATH) || !strrchr(here, '\\')) return;
    *strrchr(here, '\\') = 0;
    result = HcPlaceLibrary(&disk, drivers, here, HC_STREAM_NAME, stray);
    switch (result) {
    case HC_PLACED: printf("placed %s in %s\n", HC_STREAM_NAME, drivers); break;
    case HC_PRESENT: printf("%s is already in %s and is left as it is\n", HC_STREAM_NAME, drivers); break;
    case HC_NO_SOURCE: printf("the driver imports stream.sys; %s is not beside HOSTCTL.EXE and not in %s, copy it there\n",
                              HC_STREAM_NAME, drivers); break;
    default: printf("%s could not be placed in %s, error %lu\n", HC_STREAM_NAME, drivers, GetLastError()); break;
    }
    if (stray[0]) printf("the staging file %s could not be removed, delete it\n", stray);
}

/* Apply Setup's pending settings only to a newly created service. */
static int applySetupLevels(const char *drivers)
{
    static const char *const names[] = { "WdmApproximate", "WdmMaxLevel", "NdisMaxLevel" };
    HKEY settings, service;
    LONG result;
    unsigned i;
    result=RegOpenKey(HKEY_LOCAL_MACHINE,
        "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit", &settings);
    if (result==ERROR_FILE_NOT_FOUND) return 1;
    if (result==ERROR_SUCCESS) {
        result=RegOpenKey(HKEY_LOCAL_MACHINE, HOST_KEY, &service);
        if (result==ERROR_SUCCESS) {
            for (i=0;i<sizeof(names)/sizeof(names[0]);++i) {
                DWORD value, type, bytes=4;
                result=RegQueryValueEx(settings,names[i],NULL,&type,(BYTE *)&value,&bytes);
                if (result==ERROR_FILE_NOT_FOUND || result==ERROR_MORE_DATA) {
                    result=ERROR_SUCCESS;
                    continue;
                }
                if (result!=ERROR_SUCCESS) break;
                if (type!=REG_DWORD || bytes!=4 ||
                    (i==0 ? value!=1 : !WkVerCapIsLevel(i==1 ? WKVC_WDM : WKVC_NDIS,value))) continue;
                result=RegSetValueEx(service,names[i],0,REG_DWORD,(BYTE *)&value,4);
                if (result!=ERROR_SUCCESS) break;
            }
            RegCloseKey(service);
        }
        RegCloseKey(settings);
    }
    if (result==ERROR_SUCCESS) return 1;
    printf("Setup's reported levels could not be saved in the host's service key, error %ld.\n", result);
    if (HcHostUnregister(&hostOps, drivers)!=HC_HOST_REMOVED)
        printf("The new WDMHOST service could not be removed. Set its reported levels with HOSTCTL before starting it.\n");
    return 0;
}

static int install(int argc, char **argv)
{
    char sourceDir[MAX_PATH], drivers[MAX_PATH], image[MAX_PATH], key[256];
    static char multi[32768];                       /* several INFs; an xHCI INF alone takes 3.4 KB */
    IDLIST ids;
    HKEY h;
    int i, made;
    DWORD start = 3, quirks = 0;
    if (argc < 4) { printf("usage: HOSTCTL install NAME SYSFILE [/inf INF ...] [/quirks N] [HWID ...]\n"); return 2; }
    /* The driver host's image and service, as install always made them: the
     * image beside HOSTCTL.EXE is refreshed in System32\Drivers and the
     * WDMHOST service is made through the Service Control Manager. */
    if (!GetModuleFileName(NULL, sourceDir, MAX_PATH) || !strrchr(sourceDir, '\\'))
        return fail("GetModuleFileName");
    *strrchr(sourceDir, '\\') = 0;
    if (!GetSystemDirectory(drivers, MAX_PATH - 9)) return fail("GetSystemDirectory");
    strcat(drivers, "\\drivers");
    made = HcHostInstall(&hostOps, drivers, sourceDir);
    if (made == HC_HOST_FAILED) return fail("register WDMHOST");
    if (made == HC_HOST_CREATED && !applySetupLevels(drivers)) return 1;
    /* The driver goes to System32\Drivers like an INF installation, so that
     * the host also finds it when it starts with the system (drive letters
     * do not exist yet then). */
    {
        char full[MAX_PATH], *base, target[MAX_PATH];
        GetFullPathName(argv[3], MAX_PATH, full, &base);
        GetSystemDirectory(target, MAX_PATH);
        strcat(target, "\\drivers\\");
        strcat(target, base);
        if (stricmp(full, target) && !CopyFile(full, target, FALSE)) return fail("copy driver");
        placeStreamLibrary(full);
        sprintf(image, "\\SystemRoot\\System32\\drivers\\%s", base);
    }
    multi[0] = multi[1] = 0;
    ids.multi = multi;
    ids.used = 0;
    ids.capacity = sizeof(multi);
    for (i = 4; i < argc; ++i) {
        if (!stricmp(argv[i], "/inf") && i + 1 < argc) {
            if (infAllIds(argv[++i], &ids) < 0) return fail("open INF");
        } else if (!stricmp(argv[i], "/quirks") && i + 1 < argc) {
            quirks = (DWORD)strtoul(argv[++i], NULL, 0);
        } else {
            int n = (int)strlen(argv[i]);
            if (ids.used + n + 2 < ids.capacity) {
                strcpy(multi + ids.used, argv[i]);
                ids.used += n + 1;
                multi[ids.used] = 0;
            }
        }
    }
    sprintf(key, HOST_KEY "\\Drivers\\%s", argv[2]);
    if (RegCreateKey(HKEY_LOCAL_MACHINE, key, &h)) return fail("RegCreateKey");
    RegSetValueEx(h, "ImagePath", 0, REG_SZ, (BYTE *)image, (DWORD)strlen(image) + 1);
    if (ids.used) RegSetValueEx(h, "HardwareIds", 0, REG_MULTI_SZ, (BYTE *)multi, ids.used + 1);
    RegSetValueEx(h, "Start", 0, REG_DWORD, (BYTE *)&start, 4);
    if (quirks) RegSetValueEx(h, "PortQuirks", 0, REG_DWORD, (BYTE *)&quirks, 4);
    else RegDeleteValue(h, "PortQuirks");
    RegCloseKey(h);
    {
        char key2[256];
        sprintf(key2, HOST_KEY "\\Drivers\\%s\\AddReg", argv[2]);
        RegDeleteKey(HKEY_LOCAL_MACHINE, key2);     /* only removes an empty key; old IDs are overwritten */
        for (i = 4; i < argc; ++i) if (!stricmp(argv[i], "/inf") && i + 1 < argc) importInf(argv[i + 1], argv[2]);
    }
    printf("installed %s: %s\n", argv[2], image);
    for (i = 0; i < ids.used; i += (int)strlen(multi + i) + 1) printf("  hardware ID %s\n", multi + i);
    return 0;
}

/* HOSTCTL host register: the driver host alone, without a hosted driver.
 * Exit 0 when the WDMHOST service was made by this call, 1 when a service
 * of the name was already there and is left as found, 2 when the copy or
 * the manager failed. */
static int hostRegister(int argc, char **argv)
{
    char sourceDir[MAX_PATH], drivers[MAX_PATH];
    int result;
    if (argc != 3) { printf("usage: HOSTCTL host register\n"); return 2; }
    if (!GetModuleFileName(NULL, sourceDir, MAX_PATH) || !strrchr(sourceDir, '\\'))
        return failRegister("GetModuleFileName");
    *strrchr(sourceDir, '\\') = 0;
    if (!GetSystemDirectory(drivers, MAX_PATH - 9)) return failRegister("GetSystemDirectory");
    strcat(drivers, "\\drivers");
    result = HcHostRegister(&hostOps, drivers, sourceDir);
    if (result == HC_HOST_CREATED && !applySetupLevels(drivers)) return 2;
    if (result == HC_HOST_CREATED) { printf("registered the WDMHOST service\n"); return HcHostExit(result); }
    if (result == HC_HOST_PRESENT) { printf("the WDMHOST service is already there and is left as it is\n"); return HcHostExit(result); }
    return failRegister("register WDMHOST");
}

/* HOSTCTL host unregister: stops the host if it can, deletes the service
 * and the image. Exit 0 when both were removed, nonzero when either could
 * not be; what was not removed stays. */
static int hostUnregister(int argc, char **argv)
{
    char drivers[MAX_PATH];
    int result;
    if (argc != 3) { printf("usage: HOSTCTL host unregister\n"); return 2; }
    if (!GetSystemDirectory(drivers, MAX_PATH - 9)) return fail("GetSystemDirectory");
    strcat(drivers, "\\drivers");
    result = HcHostUnregister(&hostOps, drivers);
    if (result == HC_HOST_REMOVED) { printf("removed the WDMHOST service\n"); return 0; }
    printf("the WDMHOST service or its image could not be removed\n");
    return 1;
}

#include "hostctl_remove.h"

static int removeDriver(const char *name)
{
    static const char prefix[] = HOST_KEY "\\Drivers\\";
    char key[sizeof(prefix) + 255 + sizeof("\\AddReg") - 1];
    LONG result;
    if (!*name || strlen(name) > 255 || strchr(name, '\\')) {
        printf("remove: NAME must be 1 to 255 characters without a backslash\n");
        return 2;
    }
    sprintf(key, "%s%s\\AddReg", prefix, name);
    result = removeInfKey(HKEY_LOCAL_MACHINE, key);
    if (result == ERROR_SUCCESS) {
        key[strlen(prefix) + strlen(name)] = 0;
        result = RegDeleteKey(HKEY_LOCAL_MACHINE, key);
    }
    if (result != ERROR_SUCCESS) {
        printf("remove: cannot remove registry key or its INF settings: %s, error %ld\n",
               key, result);
        return 1;
    }
    printf("removed %s (takes effect at the next host start)\n", name);
    return 0;
}

static HANDLE openHost(DWORD access)
{
    return CreateFile("\\\\.\\WDMHOST", access, 0, NULL, OPEN_EXISTING, 0, NULL);
}

/* Closes the host's handle after a failed request without losing its error. */
static int hostFail(HANDLE h, const char *what)
{
    DWORD error = GetLastError();
    CloseHandle(h);
    SetLastError(error);
    return fail(what);
}

static unsigned long hostInventoryQuery(void *context, unsigned long code,
    void *buffer, unsigned long capacity, unsigned long *received)
{
    return DeviceIoControl((HANDLE)context, code, NULL, 0, buffer, capacity, received, NULL) ?
        ERROR_SUCCESS : GetLastError();
}

static int hostControllers(int argc, char **argv)
{
    WK_HOST_INV_HEADER_V2 first;
    WK_HOST_INV_HEADER *snapshot = &first.Prefix;
    DWORD capacity = sizeof(first), got, error, code = WK_IOCTL_HOST_CONTROLLERS_V2;
    HANDLE h;
    int attempt, result = 1;
    int machine = argc == 3 && !stricmp(argv[2], "/machine");
    if (argc != 2 && !machine) {
        fprintf(stderr, "usage: HOSTCTL controllers [/machine]\n");
        return 2;
    }
    h = openHost(GENERIC_READ);
    if (h == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "controllers: cannot open WDMHOST, error %lu\n", GetLastError());
        return 1;
    }
    for (attempt = 0; attempt < 5; ++attempt) {
        error = hcInventoryQuery(hostInventoryQuery, h, &code, snapshot, capacity, &got);
        if (error) {
            fprintf(stderr, "controllers: query failed, error %lu\n", error);
            break;
        }
        switch (hcInventoryCheck(snapshot, got, capacity)) {
        case HC_INV_FULL:
            if (snapshot->Version != (code == WK_IOCTL_HOST_CONTROLLERS_V2 ?
                WK_HOST_INV_VERSION_2 : WK_HOST_INV_VERSION)) {
                fprintf(stderr, "controllers: invalid inventory version\n");
                goto done;
            }
            result = hcInventoryPrint(stdout, snapshot, machine) ? 0 : 1;
            goto done;
        case HC_INV_BAD:
            fprintf(stderr, "controllers: invalid inventory reply\n");
            goto done;
        }
        capacity = snapshot->Size;
        if (snapshot != &first.Prefix) free(snapshot);
        snapshot = malloc(capacity);
        if (!snapshot) {
            fprintf(stderr, "controllers: cannot allocate inventory buffer\n");
            break;
        }
    }
    if (attempt == 5) fprintf(stderr, "controllers: inventory size kept changing\n");
done:
    if (snapshot != &first.Prefix) free(snapshot);
    CloseHandle(h);
    return result;
}

/* Prints the text the host returns for a request without input. */
static int hostText(DWORD code, const char *what)
{
    static char text[65536];
    DWORD got = 0;
    HANDLE h = openHost(GENERIC_READ);
    if (h == INVALID_HANDLE_VALUE) return fail("open WDMHOST");
    if (!DeviceIoControl(h, code, NULL, 0, text, sizeof(text), &got, NULL)) return hostFail(h, what);
    CloseHandle(h);
    fwrite(text, 1, got, stdout);
    if (got == sizeof(text)) printf("\n(%s filled the whole %lu-byte buffer and may be cut)\n", what, (DWORD)sizeof(text));
    return 0;
}

/* Sends a node request (eject, restart, rescan) and prints the NTSTATUS the
 * host returns for it; the request itself succeeds whatever that status. */
static int hostNode(DWORD code, const char *verb, ULONG node)
{
    ULONG status = 0;
    DWORD got = 0;
    HANDLE h = openHost(GENERIC_READ | GENERIC_WRITE);
    if (h == INVALID_HANDLE_VALUE) return fail("open WDMHOST");
    if (!DeviceIoControl(h, code, &node, sizeof(node), &status, sizeof(status), &got, NULL)) return hostFail(h, verb);
    CloseHandle(h);
    if (got < sizeof(status)) { printf("%s: the host returned no status\n", verb); return 1; }
    if (node == WH_ALL_NODES) printf("%s all: status %08lX\n", verb, status);
    else printf("%s %lu: status %08lX\n", verb, node, status);
    return (LONG)status < 0 ? 1 : 0;
}


/* The configured option in KEY, by the shared rule WkVerCapOptIn: only a
 * REG_DWORD 1 opts in, a missing value is the default and a malformed one is
 * ignored. KEY is given without a leading backslash. */
static int configuredApproximateIn(const char *key)
{
    HKEY h;
    DWORD type = 0, bytes = 4, value = 0;
    LONG result;
    unsigned notes;
    if (RegOpenKey(HKEY_LOCAL_MACHINE, key, &h) != ERROR_SUCCESS) return 0;
    result = RegQueryValueEx(h, "WdmApproximate", NULL, &type, (BYTE *)&value, &bytes);
    RegCloseKey(h);
    return WkVerCapOptIn(result != ERROR_FILE_NOT_FOUND, result == ERROR_SUCCESS ? type : 0,
        result == ERROR_SUCCESS ? bytes : 0, value, &notes);
}

/* The configured option is distinct from this start's effective option.
 * The latter is reported by WH_IOCTL_LEVELS (including a failed start mark). */
static int configuredApproximate(void)
{
    return configuredApproximateIn(HOST_KEY);
}

/* Wording approval: roadmap question 566 (records 0040 and 0042). */
static int wdm120(int argc, char **argv)
{
    HKEY h;
    LONG result;
    DWORD one = 1;
    int choice;
    const char *key;
    int hostIoctl;
    if (argc > 2 && (!stricmp(argv[2], "adopt") || !stricmp(argv[2], "release") || !stricmp(argv[2], "inuse")))
        return wdm120Stubs(argc, argv);
    if (argc == 3 && !stricmp(argv[2], "placed")) return wdm120Placed();
    if (argc == 3 && !stricmp(argv[2], "mark")) return wdm120Mark();
    hostIoctl = HcWdm120Key(GetVersion() & 0xff, &key);
    if (argc == 2) {
        if (hostIoctl) {
            printf("WdmApproximate is %s for the next start.\n", configuredApproximate() ? "on" : "off");
            return hostText(WH_IOCTL_LEVELS, "wdm120");
        }
        /* Only a kit key or value that is not there is the option off; a
         * key or value that cannot be read is reported, never taken as off. */
        result = RegOpenKey(HKEY_LOCAL_MACHINE, key, &h);
        if (result == ERROR_FILE_NOT_FOUND) { printf("WdmApproximate is off.\n"); return 0; }
        if (result != ERROR_SUCCESS) { printf("wdm120: cannot open %s, error %ld\n", key, result); return 1; }
        {
            DWORD type = 0, bytes = 4, value = 0;
            unsigned notes;
            result = RegQueryValueEx(h, "WdmApproximate", NULL, &type, (BYTE *)&value, &bytes);
            RegCloseKey(h);
            /* ERROR_MORE_DATA is a value too long for a REG_DWORD, which the
             * shared rule ignores as malformed, so the option is off. */
            if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND && result != ERROR_MORE_DATA) {
                printf("wdm120: cannot read WdmApproximate, error %ld\n", result);
                return 1;
            }
            printf("WdmApproximate is %s.\n", WkVerCapOptIn(result != ERROR_FILE_NOT_FOUND,
                result == ERROR_SUCCESS ? type : 0, result == ERROR_SUCCESS ? bytes : 0, value, &notes) ? "on" : "off");
        }
        return 0;
    }
    choice = argc == 3 ? WkVerCapOptInText(argv[2]) : -1;
    if (choice < 0) { printf("HOSTCTL wdm120 [on|off] | adopt SERVICE | release SERVICE | inuse | placed | mark\n"); return 2; }
    result = RegOpenKey(HKEY_LOCAL_MACHINE, key, &h);
    if (result != ERROR_SUCCESS) {
        if (hostIoctl) return fail("open WDMHOST key");
        /* Only a key that is not there is the option off already; any other
         * failure leaves the value unknown and is reported. */
        if (result != ERROR_FILE_NOT_FOUND) { printf("wdm120: cannot open %s, error %ld\n", key, result); return 1; }
        if (choice) { printf("wdm120: %s is not there; the WDM 1.20 kit is not installed\n", key); return 1; }
        printf("WdmApproximate is off.\n");
        return 0;
    }
    if (choice) result = RegSetValueEx(h, "WdmApproximate", 0, REG_DWORD, (BYTE *)&one, 4);
    else {
        result = RegDeleteValue(h, "WdmApproximate");
        if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
    }
    RegCloseKey(h);
    if (result != ERROR_SUCCESS) { printf("WdmApproximate could not be changed, error %ld\n", result); return 1; }
    if (hostIoctl) printf("WdmApproximate is %s. Takes effect at the next start.\n", choice ? "on" : "off");
    else printf("WdmApproximate is %s. Takes effect at the next load of the WDM 1.20 supplement, at the latest at the next start.\n", choice ? "on" : "off");
    return 0;
}

static DWORD configuredWdmLevel(void)
{
    return WH_WDM_MAJOR << 8 | (configuredApproximate() ? WH_WDM_MINOR_OPTED : WH_WDM_MINOR);
}

/* HOSTCTL level NAME 1.0|1.05|1.10|1.20|auto: the WdmLevel value of a driver's
 * entry (design record 0006, section 9; wording approval in roadmap question
 * 566). It takes effect at the driver's next load. The host reports
 * 1.10, or 1.20 with WdmApproximate; a higher value would not be honoured,
 * so it is not written. A
 * library a hosted image imports has an entry of its own by its file name
 * without the extension (section 12); it is made here when the library is
 * in System32\Drivers and has none yet. */
static int setLevel(const char *name, const char *value)
{
    char key[300], file[MAX_PATH];
    HKEY h;
    LONG result;
    unsigned long level = 0;
    if (!WkVerCapParseText(WKVC_WDM, value, &level) && stricmp(value, "auto")) {
        printf("level: %s is not 1.0, 1.05, 1.10, 1.20 or auto\n", value); return 2; }
    if (level > configuredWdmLevel()) { printf("%s is above what this host implements with the configured option; nothing was changed.\n", value); return 1; }
    if (strlen(name) > 200) { printf("level: the name %s is too long\n", name); return 2; }
    sprintf(key, HOST_KEY "\\Drivers\\%s", name);
    if (RegOpenKey(HKEY_LOCAL_MACHINE, key, &h)) {
        UINT n = GetSystemDirectory(file, MAX_PATH - 220);
        if (!n || n >= MAX_PATH - 220) return fail("GetSystemDirectory");
        sprintf(file + n, "\\drivers\\%s.sys", name);
        if (GetFileAttributes(file) == 0xFFFFFFFF) { printf("no driver or library %s is installed\n", name); return 1; }
        if ((result = RegCreateKey(HKEY_LOCAL_MACHINE, key, &h)) != ERROR_SUCCESS) {
            printf("level: the entry of %s could not be made, error %ld\n", name, result);
            return 1;
        }
        printf("%s: an entry made for the library %s\n", name, file);
    }
    if (level) result = RegSetValueEx(h, "WdmLevel", 0, REG_DWORD, (BYTE *)&level, 4);
    else {
        result = RegDeleteValue(h, "WdmLevel");
        if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
    }
    RegCloseKey(h);
    if (result != ERROR_SUCCESS) {
        printf("level: WdmLevel of %s could not be changed, error %ld; nothing was changed.\n", name, result);
        return 1;
    }
    if (level) printf("%s will be told WDM %s from its next start.\n", name, value);
    else printf("%s will be told what the host reports from its next start.\n", name);
    return 0;
}

/* HOSTCTL maxlevel [wdm|ndis LEVEL|auto] reads or writes the host's
 * WdmMaxLevel and NdisMaxLevel settings (design record 0006, section 13).
 * The ceilings take effect at the next start. WDM 1.20 requires the host
 * opt-in, and the NDIS layer implements both 5.0 and 5.1. */
static const char *maxName(DWORD kind, DWORD level)
{
    return WkVerCapIsLevel(kind, level) ? WkVerCapName(kind, level) : "not a level";
}

static int maxLevel(int argc, char **argv)
{
    static const char *const values[2] = { "WdmMaxLevel", "NdisMaxLevel" };
    static const char *const kinds[2] = { "WDM", "NDIS" };
    HKEY h;
    LONG result;
    DWORD kind, level = 0, type, bytes, data;
    if (argc == 2) {
        int failed = 0;
        if ((result = RegOpenKey(HKEY_LOCAL_MACHINE, HOST_KEY, &h)) != ERROR_SUCCESS) {
            printf("maxlevel: the host's key could not be opened, error %ld\n", result);
            return 1;
        }
        for (kind = 0; kind < 2; ++kind) {
            DWORD above = kind == 0 ? configuredWdmLevel() : 0x501;
            bytes = 4;
            data = 0;
            result = RegQueryValueEx(h, values[kind], NULL, &type, (BYTE *)&data, &bytes);
            if (result == ERROR_FILE_NOT_FOUND) printf("%s: no maximum (the default)\n", kinds[kind]);
            else if (result == ERROR_MORE_DATA || (result == ERROR_SUCCESS && (type != REG_DWORD || bytes != 4)))
                printf("%s: %s is not a REG_DWORD level; it is ignored\n", kinds[kind], values[kind]);
            else if (result != ERROR_SUCCESS) { printf("%s: %s could not be read, error %ld\n", kinds[kind], values[kind], result); failed = 1; }
            else if (!strcmp(maxName(kind, data), "not a level")) printf("%s: %s is %lX, which is not a level; it is ignored\n", kinds[kind], values[kind], data);
            else if (data > above) printf("%s: set to %s, above what is reported; it is ignored\n", kinds[kind], maxName(kind, data));
            else printf("%s: maximum %s\n", kinds[kind], maxName(kind, data));
        }
        RegCloseKey(h);
        if (hostText(WH_IOCTL_LEVELS, "maxlevel")) failed = 1;
        return failed;
    }
    if (argc != 4) { printf("maxlevel: HOSTCTL maxlevel [wdm|ndis LEVEL|auto]\n"); return 2; }
    kind = !stricmp(argv[2], "wdm") ? 0 : !stricmp(argv[2], "ndis") ? 1 : 2;
    if (kind == 2) { printf("maxlevel: %s is not wdm or ndis\n", argv[2]); return 2; }
    {
        unsigned long parsed;
        if (WkVerCapParseText(kind, argv[3], &parsed)) level = parsed;
    }
    if (!level && stricmp(argv[3], "auto")) {
        printf("maxlevel: %s is not %s or auto\n", argv[3], kind == 0 ? "1.0, 1.05, 1.10, 1.20" : "5.0, 5.1");
        return 2;
    }
    if (kind == 0 && level > configuredWdmLevel()) { printf("%s is above what this host implements with the configured option; nothing was changed.\n", argv[3]); return 1; }
    if ((result = RegOpenKey(HKEY_LOCAL_MACHINE, HOST_KEY, &h)) != ERROR_SUCCESS) {
        printf("maxlevel: the host's key is not there, error %ld; nothing was changed.\n", result);
        return 1;
    }
    if (level) result = RegSetValueEx(h, values[kind], 0, REG_DWORD, (BYTE *)&level, 4);
    else {
        result = RegDeleteValue(h, values[kind]);
        if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
    }
    RegCloseKey(h);
    if (result != ERROR_SUCCESS) {
        printf("maxlevel: %s could not be changed, error %ld; nothing was changed.\n", values[kind], result);
        return 1;
    }
    if (level) printf("The maximum reported %s level is %s from the next start of the system.\n", kinds[kind], argv[3]);
    else printf("The maximum reported %s level is removed from the next start of the system.\n", kinds[kind]);
    return 0;
}

/* A node named by its number, or by its device ID as the tree prints it, so
 * that a test script need not know the numbers a system's PCI walk gives:
 * the first line whose ID is the text. ~0 when there is none. */
static ULONG nodeArg(const char *arg)
{
    static char text[65536];
    DWORD got = 0;
    size_t length = strlen(arg);
    char *line, *end;
    HANDLE h;
    if (*arg >= '0' && *arg <= '9') return strtoul(arg, NULL, 10);
    h = openHost(GENERIC_READ);
    if (h == INVALID_HANDLE_VALUE) return ~0UL;
    if (!DeviceIoControl(h, WH_IOCTL_TREE, NULL, 0, text, sizeof(text) - 1, &got, NULL)) got = 0;
    CloseHandle(h);
    text[got] = 0;
    for (line = text; *line; line = *end ? end + 1 : end) {
        char *p;
        for (end = line; *end && *end != '\n'; ++end) ;
        for (p = line; p + length < end; ++p)
            if (p[0] == ' ' && !strnicmp(p + 1, arg, length) && (p[length + 1] == ' ' || p[length + 1] == '\r')) {
                while (*line == ' ') ++line;
                return strtoul(line, NULL, 10);
            }
    }
    printf("no node %s in the tree\n", arg);
    return ~0UL;
}

/* WKBUS.SYS's control device (src/qa/bus_test.c): a test child added or
 * taken away, so that the host sees a bus driver's relations change. */
static int busControl(const char *verb, ULONG child)
{
    static char text[256];
    static const char *watches[] = { "watch", "veto", "custom", "async", "refuse" };
    ULONG input[2];
    DWORD code = !stricmp(verb, "add") ? 0x222004 : !stricmp(verb, "del") ? 0x222008 :
                 !stricmp(verb, "fail") ? 0x222010 : 0x22200C, got = 0;
    HANDLE h;
    input[0] = child;
    for (input[1] = 0; input[1] < 5; ++input[1])
        if (!stricmp(verb, watches[input[1]])) { code = 0x222014; break; }
    h = CreateFile("\\\\.\\WKBUSCTL", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return fail("open WKBUSCTL");
    if (code == 0x22200C) {
        if (!DeviceIoControl(h, code, NULL, 0, text, sizeof(text) - 1, &got, NULL)) return hostFail(h, "busctl stat");
        text[got] = 0;
        fputs(text, stdout);
    } else if (!DeviceIoControl(h, code, input, code == 0x222014 ? sizeof(input) : sizeof(child), NULL, 0, &got, NULL))
        return hostFail(h, verb);
    else printf("busctl %s %lu: done\n", verb, child);
    CloseHandle(h);
    return 0;
}

/* Keeps a device open for a time: the host holds the final removal of a
 * surprise-removed device until its handles close (design record 0003). */
static int holdOpen(const char *path, DWORD seconds)
{
    HANDLE h = CreateFile(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return fail("open");
    printf("hold %s: open for %lu s\n", path, seconds);
    fflush(stdout);
    Sleep(seconds * 1000);
    CloseHandle(h);
    printf("hold %s: closed\n", path);
    return 0;
}

static void printLog(void)
{
    HANDLE h = openHost(GENERIC_READ);
    static char log[16384];
    DWORD got = 0, status[2];
    if (h == INVALID_HANDLE_VALUE) { printf("host not running (error %lu)\n", GetLastError()); return; }
    if (DeviceIoControl(h, WH_IOCTL_STATUS, NULL, 0, status, sizeof(status), &got, NULL))
        printf("host: NT %lx.%02lx, %lu hosted device(s)\n", status[0] >> 8, status[0] & 0xff, status[1]);
    if (DeviceIoControl(h, WH_IOCTL_LOG, NULL, 0, log, sizeof(log) - 1, &got, NULL)) {
        log[got] = 0;
        fputs(log, stdout);
    }
    CloseHandle(h);
}

static int setBoot(int early)
{
    SC_HANDLE scm = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS), svc;
    if (!scm) return fail("OpenSCManager");
    svc = OpenService(scm, "WDMHOST", SERVICE_ALL_ACCESS);
    if (!svc) return fail("OpenService");
    if (!ChangeServiceConfig(svc, SERVICE_NO_CHANGE, early ? SERVICE_SYSTEM_START : SERVICE_AUTO_START, SERVICE_NO_CHANGE,
                             NULL, NULL, NULL, NULL, NULL, NULL, NULL))
        return fail("ChangeServiceConfig");
    printf("WDMHOST starts %s\n", early ? "with the kernel (system start)" : "automatically (Service Control Manager)");
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return 0;
}

static int startHost(void)
{
    SC_HANDLE scm = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS), svc;
    if (!scm) return fail("OpenSCManager");
    svc = OpenService(scm, "WDMHOST", SERVICE_ALL_ACCESS);
    if (!svc) return fail("OpenService");
    if (!StartService(svc, 0, NULL) && GetLastError() != ERROR_SERVICE_ALREADY_RUNNING) {
        printf("StartService failed, error %lu\n", GetLastError());
        CloseServiceHandle(svc);
        return 1;
    }
    printf("WDMHOST running\n");
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    printLog();
    return 0;
}

/* Finds the user-mode path of the interface registered with a reference string. */
static int findInterface(const char *reference, char *path, int show)
{
    HKEY list, entry;
    char name[32], value[260], ref[64];
    DWORD i, bytes, type, enabled;
    int found = 0;
    if (RegOpenKey(HKEY_LOCAL_MACHINE, HOST_KEY "\\Interfaces", &list)) return 0;
    for (i = 0; !RegEnumKey(list, i, name, sizeof(name)); ++i) {
        if (RegOpenKey(list, name, &entry)) continue;
        ref[0] = 0;
        bytes = sizeof(ref);
        RegQueryValueEx(entry, "Reference", NULL, &type, (BYTE *)ref, &bytes);
        bytes = sizeof(value);
        RegQueryValueEx(entry, "Path", NULL, &type, (BYTE *)value, &bytes);
        bytes = 4;
        enabled = 0;
        RegQueryValueEx(entry, "Enabled", NULL, &type, (BYTE *)&enabled, &bytes);
        if (show) {
            char category[64], target[260];
            bytes = sizeof(category); category[0] = 0;
            RegQueryValueEx(entry, "Category", NULL, &type, (BYTE *)category, &bytes);
            bytes = sizeof(target); target[0] = 0;
            RegQueryValueEx(entry, "Target", NULL, &type, (BYTE *)target, &bytes);
            printf("%s %s %s -> %s%s\n", value, category, ref, target, enabled ? "" : " (disabled)");
        }
        if (!found && reference && enabled && !stricmp(ref, reference)) { strcpy(path, value); found = 1; }
        RegCloseKey(entry);
    }
    RegCloseKey(list);
    return found;
}

static BOOL property(HANDLE h, const GUID *set, ULONG id, ULONG flags, void *in, ULONG inBytes, void *out, ULONG outBytes, ULONG *got)
{
    KSPROPERTY *p = in;
    DWORD n = 0;
    BOOL ok;
    p->Set = *set;
    p->Id = id;
    p->Flags = flags;
    ok = DeviceIoControl(h, IOCTL_KS_PROPERTY, in, inBytes, out, outBytes, &n, NULL);
    if (got) *got = n;
    return ok;
}

static BOOL pinProperty(HANDLE h, ULONG pin, ULONG id, void *out, ULONG bytes, ULONG *got)
{
    KSP_PIN p;
    memset(&p, 0, sizeof(p));
    p.PinId = pin;
    return property(h, &KSPROPSETID_Pin, id, 1, &p, sizeof(p), out, bytes, got);
}

/* Unmutes and raises every volume and mute node of the topology filter. */
static void openMixer(void)
{
    char path[260];
    HANDLE h;
    static BYTE buffer[4096];
    KSMULTIPLE_ITEM *nodes = (KSMULTIPLE_ITEM *)buffer;
    ULONG got, i;
    KSPROPERTY p;
    if (!findInterface("Topology", path, 0)) { printf("no topology filter\n"); return; }
    h = CreateFile(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { printf("open %s failed, error %lu\n", path, GetLastError()); return; }
    memset(&p, 0, sizeof(p));
    if (!property(h, &KSPROPSETID_Topology, 1, 1, &p, sizeof(p), buffer, sizeof(buffer), &got)) {
        printf("topology nodes query failed, error %lu\n", GetLastError());
        CloseHandle(h);
        return;
    }
    for (i = 0; i < nodes->Count; ++i) {
        const GUID *type = (const GUID *)(nodes + 1) + i;
        KSNODEPROPERTY_AUDIO_CHANNEL c;
        LONG channel, level;
        int changed = 0;
        for (channel = 0; channel < 2; ++channel) {
            memset(&c, 0, sizeof(c));
            c.NodeProperty.NodeId = i;
            c.Channel = channel;
            if (!memcmp(type, &KSNODETYPE_VOLUME, sizeof(GUID))) {
                level = -6 * 65536;                          /* -6 dB */
                changed += property(h, &KSPROPSETID_Audio, 4, 2 | 0x10000000, &c, sizeof(c), &level, 4, &got) ? 1 : 0;
            } else if (!memcmp(type, &KSNODETYPE_MUTE, sizeof(GUID))) {
                BOOL off = FALSE;
                changed += property(h, &KSPROPSETID_Audio, 13, 2 | 0x10000000, &c, sizeof(c), &off, 4, &got) ? 1 : 0;
            }
        }
        if (changed) printf("node %lu: %s set on %d channel(s)\n", i, !memcmp(type, &KSNODETYPE_VOLUME, sizeof(GUID)) ? "volume" : "mute", changed);
    }
    CloseHandle(h);
}

#define RATE rate
#define CHUNK 4800                      /* 25 ms of 16-bit stereo */
#define DEPTH 12

static int play(int seconds, const char *reference, ULONG wanted)
{
    char path[260];
    HANDLE filter, pin = NULL;
    ULONG pins = 0, got, i, chosen = (ULONG)-1, rate = wanted;
    static BYTE ranges[2048];
    NTCREATEFILE create = (NTCREATEFILE)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtCreateFile");
    struct { KSPIN_CONNECT c; KSDATAFORMAT_WAVE f; } connect;
    BYTE name[sizeof(pinName) + sizeof(connect) + 2];
    USTRING u;
    OBJATTR oa;
    IOSB io;
    LONG status;
    ULONG state;
    KSPROPERTY p;
    static short audio[DEPTH][CHUNK / 2];
    KSSTREAM_HEADER headers[DEPTH];
    OVERLAPPED ov[DEPTH];
    ULONG total = 0, written = 0, completed = 0, frame = 0, start;
    KSAUDIO_POSITION position;
    if (!findInterface(reference, path, 0)) { printf("no enabled interface with reference %s\n", reference); return 1; }
    openMixer();
    filter = CreateFile(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (filter == INVALID_HANDLE_VALUE) return fail("open filter");
    if (!pinProperty(filter, 0, 1, &pins, 4, &got)) return fail("KSPROPERTY_PIN_CTYPES");
    printf("filter %s: %lu pin factories\n", path, pins);
    for (i = 0; i < pins; ++i) {
        ULONG flow = 0, comm = 0;
        KSMULTIPLE_ITEM *list = (KSMULTIPLE_ITEM *)ranges;
        pinProperty(filter, i, 2, &flow, 4, &got);
        pinProperty(filter, i, 7, &comm, 4, &got);
        if (!pinProperty(filter, i, 3, ranges, sizeof(ranges), &got)) list->Count = 0;
        printf("  pin %lu: data flow %lu, communication %lu, %lu data range(s)\n", i, flow, comm, list->Count);
        if (chosen == (ULONG)-1 && flow == 1 && (comm == 1 || comm == 3) && list->Count) {
            KSDATARANGE_AUDIO *r = (KSDATARANGE_AUDIO *)(list + 1);
            if (!memcmp(&r->DataRange.MajorFormat, &KSDATAFORMAT_TYPE_AUDIO, sizeof(GUID))) {
                printf("    audio: up to %lu channel(s), %lu-%lu bit, %lu-%lu Hz\n", r->MaximumChannels,
                       r->MinimumBitsPerSample, r->MaximumBitsPerSample, r->MinimumSampleFrequency, r->MaximumSampleFrequency);
                chosen = i;
                if (rate > r->MaximumSampleFrequency) rate = r->MaximumSampleFrequency;
                if (rate < r->MinimumSampleFrequency) rate = r->MinimumSampleFrequency;
            }
        }
    }
    if (chosen == (ULONG)-1) { printf("no PCM render sink pin\n"); return 1; }
    total = (ULONG)seconds * rate;
    memset(&connect, 0, sizeof(connect));
    connect.c.Interface.Set = KSINTERFACESETID_Standard;
    connect.c.Medium.Set = KSMEDIUMSETID_Standard;
    connect.c.PinId = chosen;
    connect.c.Priority.PriorityClass = 0x40000000;
    connect.c.Priority.PrioritySubClass = 1;
    connect.f.DataFormat.FormatSize = sizeof(connect.f);
    connect.f.DataFormat.SampleSize = 4;
    connect.f.DataFormat.MajorFormat = KSDATAFORMAT_TYPE_AUDIO;
    connect.f.DataFormat.SubFormat = KSDATAFORMAT_SUBTYPE_PCM;
    connect.f.DataFormat.Specifier = KSDATAFORMAT_SPECIFIER_WAVEFORMATEX;
    connect.f.WaveFormatEx.wFormatTag = 1;
    connect.f.WaveFormatEx.nChannels = 2;
    connect.f.WaveFormatEx.nSamplesPerSec = RATE;
    connect.f.WaveFormatEx.nAvgBytesPerSec = RATE * 4;
    connect.f.WaveFormatEx.nBlockAlign = 4;
    connect.f.WaveFormatEx.wBitsPerSample = 16;
    memcpy(name, pinName, sizeof(pinName) - 2);
    memcpy(name + sizeof(pinName) - 2, &connect, sizeof(connect));
    u.Length = u.MaximumLength = (USHORT)((sizeof(pinName) - 2 + sizeof(connect) + 1) & ~1u);
    u.Buffer = (PWSTR)name;
    memset(&oa, 0, sizeof(oa));
    oa.Length = sizeof(oa);
    oa.RootDirectory = filter;
    oa.ObjectName = &u;
    oa.Attributes = 0x40;
    status = create(&pin, GENERIC_WRITE | GENERIC_READ, &oa, &io, NULL, 0, 0, 1 /* FILE_OPEN */, 0, NULL, 0);
    printf("pin %lu create at %lu Hz: status %08lx\n", chosen, rate, status);
    if (status < 0) return 1;
    for (state = 1; state <= 3; ++state) {
        memset(&p, 0, sizeof(p));
        if (!property(pin, &KSPROPSETID_Connection, 0, 2, &p, sizeof(p), &state, 4, &got))
            printf("set state %lu failed, error %lu\n", state, GetLastError());
    }
    start = GetTickCount();
    memset(headers, 0, sizeof(headers));
    for (i = 0; i < DEPTH; ++i) { memset(&ov[i], 0, sizeof(ov[i])); ov[i].hEvent = CreateEvent(NULL, TRUE, TRUE, NULL); }
    while (completed < total) {
        for (i = 0; i < DEPTH; ++i) {
            DWORD n;
            if (WaitForSingleObject(ov[i].hEvent, 0) != WAIT_OBJECT_0) continue;
            if (headers[i].Size) {
                if (!GetOverlappedResult(pin, &ov[i], &n, FALSE)) { printf("stream write failed, error %lu\n", GetLastError()); total = 0; break; }
                completed += headers[i].DataUsed / 4;
                headers[i].Size = 0;
            }
            if (written < total) {
                ULONG f, frames = CHUNK / 4;
                if (frames > total - written) frames = total - written;
                for (f = 0; f < frames; ++f, ++frame) {
                    audio[i][2 * f] = (short)(8000.0 * sin(2 * 3.14159265358979 * 997.0 * frame / RATE));
                    audio[i][2 * f + 1] = (short)(8000.0 * sin(2 * 3.14159265358979 * 1511.0 * frame / RATE));
                }
                memset(&headers[i], 0, sizeof(headers[i]));
                headers[i].Size = 48;
                headers[i].PresentationTime.Numerator = headers[i].PresentationTime.Denominator = 1;
                headers[i].FrameExtent = CHUNK;
                headers[i].DataUsed = frames * 4;
                headers[i].Data = audio[i];
                ResetEvent(ov[i].hEvent);
                written += frames;
                if (!DeviceIoControl(pin, IOCTL_KS_WRITE_STREAM, NULL, 0, &headers[i], 48, &n, &ov[i]) &&
                    GetLastError() != ERROR_IO_PENDING) { printf("stream write error %lu\n", GetLastError()); total = 0; break; }
            }
        }
        if (GetTickCount() - start > (DWORD)seconds * 1000 + 15000) { printf("timeout\n"); break; }
        Sleep(5);
    }
    memset(&p, 0, sizeof(p));
    if (property(pin, &KSPROPSETID_Audio, 5, 1, &p, sizeof(p), &position, sizeof(position), &got))
        printf("position: play %lu, write %lu bytes\n", (ULONG)position.PlayOffset, (ULONG)position.WriteOffset);
    printf("played %lu of %lu frames in %lu ms\n", completed, (ULONG)seconds * RATE, GetTickCount() - start);
    for (state = 3; state-- > 0;) {
        memset(&p, 0, sizeof(p));
        property(pin, &KSPROPSETID_Connection, 0, 2, &p, sizeof(p), &state, 4, &got);
    }
    CloseHandle(pin);
    CloseHandle(filter);
    return completed == (ULONG)seconds * RATE ? 0 : 1;
}

/* Opens the first PCM pin of the given data flow (1 = render sink, 2 =
 * capture) on the filter with the reference string, at the nearest rate. */
static HANDLE openStream(const char *reference, ULONG flow, ULONG *rate, HANDLE *filterOut, ULONG *pinOut)
{
    char path[260];
    HANDLE filter, pin = NULL;
    ULONG pins = 0, got, i, chosen = (ULONG)-1;
    static BYTE ranges[2048];
    NTCREATEFILE create = (NTCREATEFILE)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtCreateFile");
    struct { KSPIN_CONNECT c; KSDATAFORMAT_WAVE f; } connect;
    BYTE name[sizeof(pinName) + sizeof(connect) + 2];
    USTRING u;
    OBJATTR oa;
    IOSB io;
    LONG status;
    if (!findInterface(reference, path, 0)) { printf("no enabled interface with reference %s\n", reference); return NULL; }
    filter = CreateFile(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (filter == INVALID_HANDLE_VALUE) { fail("open filter"); return NULL; }
    pinProperty(filter, 0, 1, &pins, 4, &got);
    for (i = 0; i < pins && chosen == (ULONG)-1; ++i) {
        ULONG f = 0, comm = 0;
        KSMULTIPLE_ITEM *list = (KSMULTIPLE_ITEM *)ranges;
        pinProperty(filter, i, 2, &f, 4, &got);
        pinProperty(filter, i, 7, &comm, 4, &got);
        if (!pinProperty(filter, i, 3, ranges, sizeof(ranges), &got)) list->Count = 0;
        if (f == flow && (comm == 1 || comm == 3) && list->Count) {
            KSDATARANGE_AUDIO *r = (KSDATARANGE_AUDIO *)(list + 1);
            if (memcmp(&r->DataRange.MajorFormat, &KSDATAFORMAT_TYPE_AUDIO, sizeof(GUID))) continue;
            printf("pin %lu: %s, up to %lu channel(s), %lu-%lu bit, %lu-%lu Hz\n", i, flow == 1 ? "render" : "capture",
                   r->MaximumChannels, r->MinimumBitsPerSample, r->MaximumBitsPerSample, r->MinimumSampleFrequency, r->MaximumSampleFrequency);
            chosen = i;
            if (*rate > r->MaximumSampleFrequency) *rate = r->MaximumSampleFrequency;
            if (*rate < r->MinimumSampleFrequency) *rate = r->MinimumSampleFrequency;
        }
    }
    if (chosen == (ULONG)-1) { printf("no PCM %s pin\n", flow == 1 ? "render" : "capture"); CloseHandle(filter); return NULL; }
    memset(&connect, 0, sizeof(connect));
    connect.c.Interface.Set = KSINTERFACESETID_Standard;
    connect.c.Medium.Set = KSMEDIUMSETID_Standard;
    connect.c.PinId = chosen;
    connect.c.Priority.PriorityClass = 0x40000000;
    connect.c.Priority.PrioritySubClass = 1;
    connect.f.DataFormat.FormatSize = sizeof(connect.f);
    connect.f.DataFormat.SampleSize = 4;
    connect.f.DataFormat.MajorFormat = KSDATAFORMAT_TYPE_AUDIO;
    connect.f.DataFormat.SubFormat = KSDATAFORMAT_SUBTYPE_PCM;
    connect.f.DataFormat.Specifier = KSDATAFORMAT_SPECIFIER_WAVEFORMATEX;
    connect.f.WaveFormatEx.wFormatTag = 1;
    connect.f.WaveFormatEx.nChannels = 2;
    connect.f.WaveFormatEx.nSamplesPerSec = *rate;
    connect.f.WaveFormatEx.nAvgBytesPerSec = *rate * 4;
    connect.f.WaveFormatEx.nBlockAlign = 4;
    connect.f.WaveFormatEx.wBitsPerSample = 16;
    memcpy(name, pinName, sizeof(pinName) - 2);
    memcpy(name + sizeof(pinName) - 2, &connect, sizeof(connect));
    u.Length = u.MaximumLength = (USHORT)((sizeof(pinName) - 2 + sizeof(connect) + 1) & ~1u);
    u.Buffer = (PWSTR)name;
    memset(&oa, 0, sizeof(oa));
    oa.Length = sizeof(oa);
    oa.RootDirectory = filter;
    oa.ObjectName = &u;
    oa.Attributes = 0x40;
    status = create(&pin, GENERIC_WRITE | GENERIC_READ, &oa, &io, NULL, 0, 0, 1, 0, NULL, 0);
    printf("pin %lu create at %lu Hz: status %08lx\n", chosen, *rate, status);
    if (status < 0) { CloseHandle(filter); return NULL; }
    *filterOut = filter;
    if (pinOut) *pinOut = chosen;
    return pin;
}

static void setPinState(HANDLE pin, ULONG target)
{
    KSPROPERTY p;
    ULONG got;
    memset(&p, 0, sizeof(p));
    if (!property(pin, &KSPROPSETID_Connection, 0, 2, &p, sizeof(p), &target, 4, &got))
        printf("set state %lu failed, error %lu\n", target, GetLastError());
}

static void putLong(FILE *f, ULONG v) { fwrite(&v, 4, 1, f); }

static int record(int seconds, const char *reference, ULONG rate, const char *file)
{
    HANDLE filter, pin;
    static short audio[DEPTH][CHUNK / 2];
    KSSTREAM_HEADER headers[DEPTH];
    OVERLAPPED ov[DEPTH];
    ULONG total, captured = 0, submitted = 0, i, start, packets = 0, state;
    int peak = 0;
    FILE *out = NULL;
    pin = openStream(reference, 2, &rate, &filter, NULL);
    if (!pin) return 1;
    total = (ULONG)seconds * rate * 4;
    if (file && (out = fopen(file, "wb")) != NULL) {
        fwrite("RIFF", 4, 1, out); putLong(out, 36 + total); fwrite("WAVEfmt ", 8, 1, out);
        putLong(out, 16); putLong(out, 0x00020001); putLong(out, rate); putLong(out, rate * 4); putLong(out, 0x00100004);
        fwrite("data", 4, 1, out); putLong(out, total);
    }
    for (state = 1; state <= 3; ++state) setPinState(pin, state);
    start = GetTickCount();
    memset(headers, 0, sizeof(headers));
    for (i = 0; i < DEPTH; ++i) { memset(&ov[i], 0, sizeof(ov[i])); ov[i].hEvent = CreateEvent(NULL, TRUE, TRUE, NULL); }
    while (captured < total) {
        for (i = 0; i < DEPTH; ++i) {
            DWORD n;
            if (WaitForSingleObject(ov[i].hEvent, 0) != WAIT_OBJECT_0) continue;
            if (headers[i].Size) {
                ULONG k, used;
                if (!GetOverlappedResult(pin, &ov[i], &n, FALSE)) { printf("stream read failed, error %lu\n", GetLastError()); total = 0; break; }
                used = headers[i].DataUsed;
                if (used > total - captured) used = total - captured;
                for (k = 0; k < used / 2; ++k) if (abs(audio[i][k]) > peak) peak = abs(audio[i][k]);
                if (out) fwrite(audio[i], 1, used, out);
                captured += used;
                ++packets;
                headers[i].Size = 0;
            }
            if (submitted < total) {
                memset(&headers[i], 0, sizeof(headers[i]));
                headers[i].Size = 48;
                headers[i].PresentationTime.Numerator = headers[i].PresentationTime.Denominator = 1;
                headers[i].FrameExtent = CHUNK;
                headers[i].Data = audio[i];
                ResetEvent(ov[i].hEvent);
                submitted += CHUNK;
                if (!DeviceIoControl(pin, IOCTL_KS_READ_STREAM, NULL, 0, &headers[i], 48, &n, &ov[i]) &&
                    GetLastError() != ERROR_IO_PENDING) { printf("stream read error %lu\n", GetLastError()); total = 0; break; }
            }
        }
        if (GetTickCount() - start > (DWORD)seconds * 1000 + 15000) { printf("timeout\n"); break; }
        Sleep(5);
    }
    printf("captured %lu bytes (%lu frames) in %lu packets, %lu ms, peak %d\n", captured, captured / 4, packets,
           GetTickCount() - start, peak);
    for (state = 3; state-- > 0;) setPinState(pin, state);
    if (out) fclose(out);
    CloseHandle(pin);
    CloseHandle(filter);
    return captured == (ULONG)seconds * rate * 4 ? 0 : 1;
}

typedef struct { ULONG NotificationType; HANDLE Handle; ULONG Reserved; LONG Adjustment; } EVENTDATA;
typedef struct { EVENTDATA Data; ULONGLONG Value; ULONGLONG Value2; } EVENTDATA_EX;

static BOOL enableEvent(HANDLE h, const GUID *set, ULONG id, EVENTDATA_EX *data, ULONG bytes)
{
    KSPROPERTY e;
    DWORD n;
    e.Set = *set;
    e.Id = id;
    e.Flags = 1;
    if (!DeviceIoControl(h, IOCTL_KS_ENABLE_EVENT, &e, sizeof(e), data, bytes, &n, NULL)) {
        printf("enable event %lu failed, error %lu\n", id, GetLastError());
        return FALSE;
    }
    return TRUE;
}

static short cancelAudio[4][CHUNK / 2];
static KSSTREAM_HEADER cancelHeaders[4];
static OVERLAPPED cancelOv[4];

static DWORD WINAPI cancelThread(LPVOID context)
{
    HANDLE pin = context;
    short (*audio)[CHUNK / 2] = cancelAudio;
    KSSTREAM_HEADER *headers = cancelHeaders;
    OVERLAPPED *ov = cancelOv;
    ULONG i;
    DWORD n;
    for (i = 0; i < 4; ++i) {
        memset(&headers[i], 0, sizeof(headers[i]));
        headers[i].Size = 48;
        headers[i].PresentationTime.Numerator = headers[i].PresentationTime.Denominator = 1;
        headers[i].FrameExtent = headers[i].DataUsed = CHUNK;
        headers[i].Data = audio[i];
        ov[i].hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        if (!DeviceIoControl(pin, IOCTL_KS_WRITE_STREAM, NULL, 0, &headers[i], 48, &n, &ov[i]) && GetLastError() != ERROR_IO_PENDING)
            printf("cancel test write error %lu\n", GetLastError());
    }
    return 0;                          /* thread exit cancels the pending requests */
}

static int kstest(const char *reference, ULONG rate)
{
    HANDLE filter, pin, clock = NULL, eos, mark, ticks, looped, thread;
    NTCREATEFILE create = (NTCREATEFILE)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtCreateFile");
    BYTE name[sizeof(clockName) + 8];
    ULONG flags = 0, got, i, frame = 0, total, written = 0, completed = 0, start, tickCount = 0, failures = 0;
    USTRING u;
    OBJATTR oa;
    IOSB io;
    LONG status;
    EVENTDATA_EX eosData, markData, tickData, loopData;
    static short audio[DEPTH][CHUNK / 2];
    KSSTREAM_HEADER headers[DEPTH];
    OVERLAPPED ov[DEPTH];
    KSPROPERTY p;
    LONGLONG t;
    struct { LONGLONG Time, System; } correlated;
    DWORD tid;
    pin = openStream(reference, 1, &rate, &filter, NULL);
    if (!pin) return 1;
    memcpy(name, clockName, sizeof(clockName) - 2);
    memcpy(name + sizeof(clockName) - 2, &flags, 4);
    u.Length = u.MaximumLength = (USHORT)(sizeof(clockName) - 2 + 4);
    u.Buffer = (PWSTR)name;
    memset(&oa, 0, sizeof(oa));
    oa.Length = sizeof(oa);
    oa.RootDirectory = pin;
    oa.ObjectName = &u;
    oa.Attributes = 0x40;
    status = create(&clock, GENERIC_READ, &oa, &io, NULL, 0, 0, 1, 0, NULL, 0);
    printf("clock create: status %08lx\n", status);
    if (status < 0) { ++failures; clock = NULL; }
    eos = CreateEvent(NULL, TRUE, FALSE, NULL);
    mark = CreateEvent(NULL, TRUE, FALSE, NULL);
    looped = CreateEvent(NULL, TRUE, FALSE, NULL);
    ticks = CreateSemaphore(NULL, 0, 1000, NULL);
    memset(&eosData, 0, sizeof(eosData)); eosData.Data.NotificationType = 1; eosData.Data.Handle = eos;
    memset(&loopData, 0, sizeof(loopData)); loopData.Data.NotificationType = 1; loopData.Data.Handle = looped;
    loopData.Value = rate * 4;                                 /* one second of data */
    failures += !enableEvent(pin, &KSEVENTSETID_Connection, 4, &eosData, sizeof(EVENTDATA));
    failures += !enableEvent(pin, &KSEVENTSETID_LoopedStreaming, 0, &loopData, sizeof(EVENTDATA) + 8);
    if (clock) {
        memset(&markData, 0, sizeof(markData)); markData.Data.NotificationType = 1; markData.Data.Handle = mark;
        markData.Value = 5000000;                              /* 500 ms */
        memset(&tickData, 0, sizeof(tickData)); tickData.Data.NotificationType = 2; tickData.Data.Handle = ticks;
        tickData.Data.Adjustment = 1;
        tickData.Value = 0; tickData.Value2 = 2500000;         /* every 250 ms */
        failures += !enableEvent(clock, &KSEVENTSETID_Clock, 1, &markData, sizeof(EVENTDATA) + 8);
        failures += !enableEvent(clock, &KSEVENTSETID_Clock, 0, &tickData, sizeof(EVENTDATA) + 16);
    }
    for (i = 1; i <= 3; ++i) setPinState(pin, i);
    total = 2 * rate;
    start = GetTickCount();
    memset(headers, 0, sizeof(headers));
    for (i = 0; i < DEPTH; ++i) { memset(&ov[i], 0, sizeof(ov[i])); ov[i].hEvent = CreateEvent(NULL, TRUE, TRUE, NULL); }
    while (completed < total) {
        for (i = 0; i < DEPTH; ++i) {
            DWORD n;
            if (WaitForSingleObject(ov[i].hEvent, 0) != WAIT_OBJECT_0) continue;
            if (headers[i].Size) {
                if (!GetOverlappedResult(pin, &ov[i], &n, FALSE)) { printf("stream write failed, error %lu\n", GetLastError()); total = 0; break; }
                completed += headers[i].DataUsed / 4;
                headers[i].Size = 0;
            }
            if (written < total) {
                ULONG f, frames = CHUNK / 4;
                if (frames > total - written) frames = total - written;
                for (f = 0; f < frames; ++f, ++frame) {
                    audio[i][2 * f] = (short)(8000.0 * sin(2 * 3.14159265358979 * 997.0 * frame / rate));
                    audio[i][2 * f + 1] = (short)(8000.0 * sin(2 * 3.14159265358979 * 1511.0 * frame / rate));
                }
                memset(&headers[i], 0, sizeof(headers[i]));
                headers[i].Size = 48;
                headers[i].PresentationTime.Numerator = headers[i].PresentationTime.Denominator = 1;
                headers[i].FrameExtent = CHUNK;
                headers[i].DataUsed = frames * 4;
                headers[i].Data = audio[i];
                written += frames;
                if (written == total) headers[i].OptionsFlags = 0x200;   /* KSSTREAM_HEADER_OPTIONSF_ENDOFSTREAM */
                ResetEvent(ov[i].hEvent);
                if (!DeviceIoControl(pin, IOCTL_KS_WRITE_STREAM, NULL, 0, &headers[i], 48, &n, &ov[i]) &&
                    GetLastError() != ERROR_IO_PENDING) { printf("stream write error %lu\n", GetLastError()); total = 0; break; }
            }
        }
        if (clock && GetTickCount() - start >= 500 * (tickCount + 1) && tickCount < 4) {
            memset(&p, 0, sizeof(p));
            if (property(clock, &KSPROPSETID_Clock, 0, 1, &p, sizeof(p), &t, 8, &got))
                printf("clock time %lu ms at %lu ms\n", (ULONG)(t / 10000), GetTickCount() - start);
            else { printf("clock time failed, error %lu\n", GetLastError()); ++failures; }
            ++tickCount;
        }
        if (GetTickCount() - start > 20000) { printf("timeout\n"); break; }
        Sleep(5);
    }
    printf("played %lu of %lu frames in %lu ms\n", completed, 2 * rate, GetTickCount() - start);
    i = WaitForSingleObject(eos, 2000);
    printf("end-of-stream event: %s\n", i == WAIT_OBJECT_0 ? "signaled" : "not signaled");
    failures += i != WAIT_OBJECT_0;
    i = WaitForSingleObject(looped, 0);
    printf("looped-streaming position event (1 s): %s\n", i == WAIT_OBJECT_0 ? "signaled" : "not signaled");
    failures += i != WAIT_OBJECT_0;
    if (clock) {
        ULONG count = 0;
        i = WaitForSingleObject(mark, 0);
        printf("clock position mark (500 ms): %s\n", i == WAIT_OBJECT_0 ? "signaled" : "not signaled");
        failures += i != WAIT_OBJECT_0;
        while (WaitForSingleObject(ticks, 0) == WAIT_OBJECT_0) ++count;
        printf("clock interval mark (250 ms): %lu signal(s)\n", count);
        failures += count < 6;
        memset(&p, 0, sizeof(p));
        if (property(clock, &KSPROPSETID_Clock, 2, 1, &p, sizeof(p), &correlated, sizeof(correlated), &got))
            printf("correlated time %lu ms, system %lu ms\n", (ULONG)(correlated.Time / 10000), (ULONG)(correlated.System / 10000));
        else ++failures;
        memset(&p, 0, sizeof(p));
        if (property(clock, &KSPROPSETID_Clock, 5, 1, &p, sizeof(p), &flags, 4, &got)) printf("clock state %lu\n", flags);
        else ++failures;
    }
    {
        /* Default allocator opened relative to the pin. */
        struct { KSALLOCATOR_FRAMING Framing; ULONG Allocated, Reserved; } st;
        KSALLOCATOR_FRAMING framing;
        BYTE an[sizeof(allocatorName) + sizeof(KSALLOCATOR_FRAMING)];
        HANDLE allocator = NULL;
        memset(&framing, 0, sizeof(framing));
        framing.Frames = 4;
        framing.FrameSize = 4096;
        framing.FileAlignment = 3;
        memcpy(an, allocatorName, sizeof(allocatorName) - 2);
        memcpy(an + sizeof(allocatorName) - 2, &framing, sizeof(framing));
        u.Length = u.MaximumLength = (USHORT)(sizeof(allocatorName) - 2 + sizeof(framing));
        u.Buffer = (PWSTR)an;
        status = create(&allocator, GENERIC_READ, &oa, &io, NULL, 0, 0, 1, 0, NULL, 0);
        printf("allocator create: status %08lx\n", status);
        memset(&p, 0, sizeof(p));
        if (status >= 0 && property(allocator, &KSPROPSETID_StreamAllocator, 1, 1, &p, sizeof(p), &st, sizeof(st), &got))
            printf("allocator status: %lu frame(s) of %lu bytes, %lu allocated\n", st.Framing.Frames, st.Framing.FrameSize, st.Allocated);
        else ++failures;
        if (status >= 0) CloseHandle(allocator);
    }
    /* Cancellation: queue requests on a paused pin from a thread that exits. */
    setPinState(pin, 2);
    thread = CreateThread(NULL, 0, cancelThread, pin, 0, &tid);
    WaitForSingleObject(thread, 5000);
    CloseHandle(thread);
    for (i = 0; i < 4; ++i) {
        DWORD n, error = 0;
        if (WaitForSingleObject(cancelOv[i].hEvent, 3000) != WAIT_OBJECT_0) { printf("queued request %lu still pending\n", i); ++failures; continue; }
        if (!GetOverlappedResult(pin, &cancelOv[i], &n, FALSE)) error = GetLastError();
        printf("queued request %lu after thread exit: error %lu\n", i, error);
        failures += error != ERROR_OPERATION_ABORTED;
    }
    for (i = 3; i-- > 0;) setPinState(pin, i);
    if (clock) CloseHandle(clock);
    CloseHandle(pin);
    CloseHandle(filter);
    printf("kstest: %lu failure(s)\n", failures);
    return failures ? 1 : 0;
}

/* MIDI through a KS MIDI pin (IPortMidi): every filter whose reference is REFERENCE (or,
 * without one, the first with a MIDI render pin) gets a render pin; three packets of
 * KSMUSICFORMAT events (note on / note off 300 ms later / all notes off) are written at
 * KSSTATE_RUN and timed; a capture pin, when there is one, gets one read that is
 * cancelled after 500 ms when nothing arrives. */
static const GUID KSDATAFORMAT_TYPE_MUSIC = {0xE725D360, 0x62CC, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSDATAFORMAT_SUBTYPE_MIDI = {0x1D262760, 0xE957, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSDATAFORMAT_SPECIFIER_NONE = {0x0F6417D6, 0xC318, 0x11D0, {0xA4, 0x3F, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96}};

static HANDLE midiPin(HANDLE filter, ULONG pinId)
{
    NTCREATEFILE create = (NTCREATEFILE)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtCreateFile");
    struct { KSPIN_CONNECT c; KSDATAFORMAT f; } connect;
    BYTE name[sizeof(pinName) + sizeof(connect) + 2];
    USTRING u;
    OBJATTR oa;
    IOSB io;
    LONG status;
    HANDLE pin = NULL;
    memset(&connect, 0, sizeof(connect));
    connect.c.Interface.Set = KSINTERFACESETID_Standard;
    connect.c.Medium.Set = KSMEDIUMSETID_Standard;
    connect.c.PinId = pinId;
    connect.c.Priority.PriorityClass = 0x40000000;
    connect.c.Priority.PrioritySubClass = 1;
    connect.f.FormatSize = sizeof(connect.f);
    connect.f.MajorFormat = KSDATAFORMAT_TYPE_MUSIC;
    connect.f.SubFormat = KSDATAFORMAT_SUBTYPE_MIDI;
    connect.f.Specifier = KSDATAFORMAT_SPECIFIER_NONE;
    memcpy(name, pinName, sizeof(pinName) - 2);
    memcpy(name + sizeof(pinName) - 2, &connect, sizeof(connect));
    u.Length = u.MaximumLength = (USHORT)((sizeof(pinName) - 2 + sizeof(connect) + 1) & ~1u);
    u.Buffer = (PWSTR)name;
    memset(&oa, 0, sizeof(oa));
    oa.Length = sizeof(oa);
    oa.RootDirectory = filter;
    oa.ObjectName = &u;
    oa.Attributes = 0x40;
    status = create(&pin, GENERIC_WRITE | GENERIC_READ, &oa, &io, NULL, 0, 0, 1, 0, NULL, 0);
    printf("MIDI pin %lu create: status %08lx\n", pinId, status);
    return status < 0 ? NULL : pin;
}

static int miditest(const char *reference)
{
    char path[260];
    HANDLE filter, pin;
    ULONG pins = 0, got, i, render = (ULONG)-1, capture = (ULONG)-1, failures = 0, start, took;
    static BYTE ranges[1024];
    static ULONG events[3][8];
    KSSTREAM_HEADER headers[3], rh;
    OVERLAPPED ov[3], rov;
    static BYTE in[256];
    if (!findInterface(reference, path, 0)) { printf("no enabled interface with reference %s\n", reference); return 1; }
    filter = CreateFile(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (filter == INVALID_HANDLE_VALUE) return fail("open filter");
    pinProperty(filter, 0, 1, &pins, 4, &got);
    printf("filter %s: %lu pin(s)\n", reference, pins);
    for (i = 0; i < pins; ++i) {
        ULONG f = 0, comm = 0;
        KSMULTIPLE_ITEM *list = (KSMULTIPLE_ITEM *)ranges;
        KSDATAFORMAT *r = (KSDATAFORMAT *)(list + 1);
        pinProperty(filter, i, 2, &f, 4, &got);
        pinProperty(filter, i, 7, &comm, 4, &got);
        if (!pinProperty(filter, i, 3, ranges, sizeof(ranges), &got)) list->Count = 0;
        printf("pin %lu: flow %lu, communication %lu, %lu range(s)%s\n", i, f, comm, list->Count,
               list->Count && !memcmp(&r->MajorFormat, &KSDATAFORMAT_TYPE_MUSIC, sizeof(GUID)) ?
               (!memcmp(&r->SubFormat, &KSDATAFORMAT_SUBTYPE_MIDI, sizeof(GUID)) ? ", MIDI" : ", music (bridge)") : "");
        if (!list->Count || memcmp(&r->MajorFormat, &KSDATAFORMAT_TYPE_MUSIC, sizeof(GUID)) ||
            memcmp(&r->SubFormat, &KSDATAFORMAT_SUBTYPE_MIDI, sizeof(GUID)) || (comm != 1 && comm != 3)) continue;
        if (f == 1 && render == (ULONG)-1) render = i;
        if (f == 2 && capture == (ULONG)-1) capture = i;
    }
    if (render == (ULONG)-1) { printf("no MIDI render pin\n"); CloseHandle(filter); return 1; }
    pin = midiPin(filter, render);
    if (!pin) { CloseHandle(filter); return 1; }
    for (i = 1; i <= 3; ++i) setPinState(pin, i);
    /* KSMUSICFORMAT: delta ms, byte count, bytes padded to 4 */
    events[0][0] = 0;   events[0][1] = 3; events[0][2] = 0x00403C90;      /* note on C4 */
    events[1][0] = 300; events[1][1] = 3; events[1][2] = 0x00003C80;      /* note off after 300 ms */
    events[2][0] = 100; events[2][1] = 3; events[2][2] = 0x00007BB0;      /* all notes off after 100 ms */
    start = GetTickCount();
    for (i = 0; i < 3; ++i) {
        DWORD n;
        memset(&headers[i], 0, sizeof(headers[i]));
        memset(&ov[i], 0, sizeof(ov[i]));
        ov[i].hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        headers[i].Size = 48;
        headers[i].PresentationTime.Numerator = headers[i].PresentationTime.Denominator = 1;
        headers[i].FrameExtent = headers[i].DataUsed = 12;
        headers[i].Data = events[i];
        if (!DeviceIoControl(pin, IOCTL_KS_WRITE_STREAM, NULL, 0, &headers[i], 48, &n, &ov[i]) &&
            GetLastError() != ERROR_IO_PENDING) { printf("MIDI write %lu error %lu\n", i, GetLastError()); ++failures; }
    }
    for (i = 0; i < 3; ++i) {
        DWORD n;
        if (WaitForSingleObject(ov[i].hEvent, 5000) != WAIT_OBJECT_0) { printf("MIDI packet %lu still pending\n", i); ++failures; continue; }
        if (!GetOverlappedResult(pin, &ov[i], &n, FALSE)) { printf("MIDI packet %lu failed, error %lu\n", i, GetLastError()); ++failures; }
        else printf("MIDI packet %lu done at %lu ms\n", i, GetTickCount() - start);
    }
    took = GetTickCount() - start;
    printf("MIDI render: 3 packets in %lu ms (events at 0, 300, 400 ms)\n", took);
    if (took < 350 || took > 1500) { printf("MIDI render timing off\n"); ++failures; }
    for (i = 3; i-- > 0;) setPinState(pin, i);
    CloseHandle(pin);
    if (capture != (ULONG)-1 && (pin = midiPin(filter, capture)) != NULL) {
        DWORD n, error = 0;
        for (i = 1; i <= 3; ++i) setPinState(pin, i);
        memset(&rh, 0, sizeof(rh));
        memset(&rov, 0, sizeof(rov));
        rov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        rh.Size = 48;
        rh.PresentationTime.Numerator = rh.PresentationTime.Denominator = 1;
        rh.FrameExtent = sizeof(in);
        rh.Data = in;
        if (!DeviceIoControl(pin, IOCTL_KS_READ_STREAM, NULL, 0, &rh, 48, &n, &rov) && GetLastError() != ERROR_IO_PENDING) {
            printf("MIDI read error %lu\n", GetLastError());
            ++failures;
        } else if (WaitForSingleObject(rov.hEvent, 500) == WAIT_OBJECT_0) {
            GetOverlappedResult(pin, &rov, &n, FALSE);
            printf("MIDI capture: %lu byte(s) arrived\n", rh.DataUsed);
        } else {
            setPinState(pin, 0);                             /* stop returns the request */
            if (WaitForSingleObject(rov.hEvent, 2000) != WAIT_OBJECT_0) { printf("MIDI read not returned at stop\n"); ++failures; }
            else {
                if (!GetOverlappedResult(pin, &rov, &n, FALSE)) error = GetLastError();
                printf("MIDI capture: nothing arrived, read returned at stop (error %lu)\n", error);
            }
        }
        for (i = 3; i-- > 0;) setPinState(pin, i);
        CloseHandle(pin);
    }
    CloseHandle(filter);
    printf("miditest: %lu failure(s)\n", failures);
    return failures ? 1 : 0;
}

/* Registers WDMWAVE.DLL as a [Drivers32] wave driver; NT maps the section
 * to HKLM\Software\Microsoft\Windows NT\CurrentVersion\Drivers32. NT 3.1's
 * WinMM loads only the "wave" entry, so there the previous value is kept in
 * "wdmwave.prev" and restored on removal; later releases also load wave1 -
 * wave9 and get the first free one. */
static int waveDriver(const char *action)
{
    static const char *keys[] = { "wave", "wave1", "wave2", "wave3", "wave4", "wave5", "wave6", "wave7", "wave8", "wave9" };
    char value[MAX_PATH], from[MAX_PATH], to[MAX_PATH];
    int i, free = -1, only = (GetVersion() & 0xffff) == 0x0a03;     /* 3.10 */
    for (i = 0; i < 10; ++i) {
        GetPrivateProfileString("Drivers32", keys[i], "", value, sizeof(value), "system.ini");
        if (!stricmp(value, "wdmwave.dll")) break;
        if (!value[0] && free < 0 && (i || !only)) free = i;
    }
    if (!stricmp(action, "remove")) {
        if (i < 10) {
            GetPrivateProfileString("Drivers32", "wdmwave.prev", "", value, sizeof(value), "system.ini");
            WritePrivateProfileString("Drivers32", keys[i], value[0] && !i ? value : NULL, "system.ini");
            WritePrivateProfileString("Drivers32", "wdmwave.prev", NULL, "system.ini");
        }
        printf("WDMWAVE.DLL %s\n", i < 10 ? "unregistered" : "was not registered");
        return 0;
    }
    GetModuleFileName(NULL, from, MAX_PATH);
    strcpy(strrchr(from, '\\') + 1, "WDMWAVE.DLL");
    GetSystemDirectory(to, MAX_PATH);
    strcat(to, "\\WDMWAVE.DLL");
    if (!CopyFile(from, to, FALSE)) return fail("copy WDMWAVE.DLL");
    if (i == 10) {
        if (only) {
            GetPrivateProfileString("Drivers32", "wave", "", value, sizeof(value), "system.ini");
            if (value[0]) WritePrivateProfileString("Drivers32", "wdmwave.prev", value, "system.ini");
            i = 0;
        } else if (free < 0) { printf("no free [Drivers32] wave entry\n"); return 1; }
        else i = free;
        if (!WritePrivateProfileString("Drivers32", keys[i], "wdmwave.dll", "system.ini")) return fail("WritePrivateProfileString");
    }
    printf("WDMWAVE.DLL registered as %s\n", keys[i]);
    return 0;
}


/* A wave client can have the very same DLL mapped when MIDI is added. */
static int midiSameFile(const char *from, const char *to)
{
    HANDLE a, b;
    BYTE left[1024], right[1024];
    DWORD n, m;
    int same = 0;
    a = CreateFile(from, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (a == INVALID_HANDLE_VALUE) return 0;
    b = CreateFile(to, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (b != INVALID_HANDLE_VALUE) {
        while (ReadFile(a, left, sizeof(left), &n, NULL) &&
               ReadFile(b, right, sizeof(right), &m, NULL) && n == m &&
               !memcmp(left, right, n)) {
            if (!n) { same = 1; break; }
        }
        CloseHandle(b);
    }
    CloseHandle(a);
    return same;
}

static int midiPlace(void *context)
{
    char from[MAX_PATH], to[MAX_PATH], *base;
    DWORD n;
    (void)context;
    n = GetModuleFileName(NULL, from, sizeof(from));
    if (!n || n >= sizeof(from) || !(base = strrchr(from, '\\')) ||
        sizeof(from) - (base + 1 - from) < sizeof(HC_MIDI_DLL)) return 0;
    strcpy(base + 1, "WDMWAVE.DLL");
    n = GetSystemDirectory(to, sizeof(to));
    if (!n || n >= sizeof(to) || sizeof(to) - n < sizeof("\\WDMWAVE.DLL")) return 0;
    strcat(to, "\\WDMWAVE.DLL");
    return midiSameFile(from, to) || CopyFile(from, to, FALSE);
}

static int midiDriver(int remove)
{
    static const HcMidiProfile profile = {NULL, midiProfileRead, midiProfileWrite, midiPlace};
    HANDLE mutex = CreateMutex(NULL, FALSE, "WdmKitDrivers32Midi");
    DWORD wait;
    int result;
    if (!mutex) return fail("CreateMutex");
    wait = WaitForSingleObject(mutex, INFINITE);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        CloseHandle(mutex);
        return fail("wait for Drivers32 MIDI");
    }
    /* NT 3.1 primary-slot takeover awaits the reading in record 0049. */
    result = HcMidiRegister(&profile, remove, (GetVersion() & 0xffff) == 0x0a03, 0);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    if (result == HC_MIDI_FULL) printf("no free [Drivers32] MIDI entry\n");
    if (result == HC_MIDI_FAILED) printf("could not update [Drivers32] MIDI registration\n");
    return result != HC_MIDI_OK;
}

static int usage(void)
{
    printf("HOSTCTL ndis51 adopt SERVICE|NNNN\n"
           "HOSTCTL ndis51 release SERVICE|NNNN\n"
           "HOSTCTL ndis51 version SERVICE|NNNN 0|1\n"
           "HOSTCTL ndis51 inuse\n"
           "HOSTCTL wdm120 adopt SERVICE\n"
           "HOSTCTL wdm120 release SERVICE\n"
           "HOSTCTL wdm120 inuse\n"
           "HOSTCTL install|remove|start|boot|log|list|play|record|wave|selftest|usb|usbtest|kstest|midi\n"
           "HOSTCTL midi install|remove | midi [reference]\n"
           "HOSTCTL host register|unregister   the host's service alone, without a driver\n"
           "HOSTCTL controllers [/machine]\n"
           "HOSTCTL tree | eject N | restart N | rescan [N] | log /saved\n"
           "  tree        the host's device tree; N is a node number it prints\n"
           "  eject N     remove node N; restart N: stop and start it again\n"
           "              (N may be a device ID as the tree prints it)\n"
           "  rescan [N]  enumerate node N's children again, or every node's\n"
           "  log /saved  the log the host saved at its last shutdown\n"
           "HOSTCTL busctl add N | del N | stat | fail   WKBUS.SYS's test children\n"
           "HOSTCTL busctl watch N | veto N | custom N | async N | refuse N   their target notification\n"
           "HOSTCTL hold PATH SECONDS   keep PATH open that long\n"
           "HOSTCTL level [NAME 1.0|1.05|1.10|1.20|auto]   the WDM level each image is told, or a driver's setting\n"
           "HOSTCTL wdm120 [on|off]   approximate WDM 1.20 services from the next start\n"
           "HOSTCTL maxlevel [wdm 1.0|1.05|1.10|1.20|auto | ndis 5.0|5.1|auto]   the maximum WDM or NDIS level reported\n");
    return 2;
}

int main(int argc, char **argv)
{
    if (argc < 2) return usage();
    if (!stricmp(argv[1], "ndis51")) return ndis51(argc, argv);
    if (!stricmp(argv[1], "install")) return install(argc, argv);
    if (!stricmp(argv[1], "host") && argc > 2 && !stricmp(argv[2], "register")) return hostRegister(argc, argv);
    if (!stricmp(argv[1], "host") && argc > 2 && !stricmp(argv[2], "unregister")) return hostUnregister(argc, argv);
    if (!stricmp(argv[1], "remove") && argc > 2) return removeDriver(argv[2]);
    if (!stricmp(argv[1], "start")) return startHost();
    if (!stricmp(argv[1], "boot")) return setBoot(!(argc > 2 && !stricmp(argv[2], "auto")));
    if (!stricmp(argv[1], "log") && argc > 2 && !stricmp(argv[2], "/saved")) return hostText(WH_IOCTL_SAVEDLOG, "saved log");
    if (!stricmp(argv[1], "log")) { printLog(); return 0; }
    if (!stricmp(argv[1], "tree")) return hostText(WH_IOCTL_TREE, "tree");
    if (!stricmp(argv[1], "controllers")) return hostControllers(argc, argv);
    if (!stricmp(argv[1], "level") && argc > 3) return setLevel(argv[2], argv[3]);
    if (!stricmp(argv[1], "level")) return hostText(WH_IOCTL_LEVELS, "level");
    if (!stricmp(argv[1], "wdm120")) return wdm120(argc, argv);
    if (!stricmp(argv[1], "maxlevel")) return maxLevel(argc, argv);
    /* Reject a failed device-ID lookup before submitting a node request; the
     * node is resolved once and that value is the one submitted. */
    if ((!stricmp(argv[1], "eject") || !stricmp(argv[1], "restart")) && argc > 2) {
        ULONG node = nodeArg(argv[2]);
        if (node == ~0UL) return 1;
        return !stricmp(argv[1], "eject") ? hostNode(WH_IOCTL_REMOVE, "eject", node)
                                          : hostNode(WH_IOCTL_RESTART, "restart", node);
    }
    if (!stricmp(argv[1], "rescan"))
        return hostNode(WH_IOCTL_RESCAN, "rescan", argc > 2 ? strtoul(argv[2], NULL, 10) : WH_ALL_NODES);
    if (!stricmp(argv[1], "hold") && argc > 3) return holdOpen(argv[2], strtoul(argv[3], NULL, 10));
    if (!stricmp(argv[1], "busctl") && argc > 2)
        return busControl(argv[2], argc > 3 ? strtoul(argv[3], NULL, 10) : 0);
    if (!stricmp(argv[1], "list")) { char p[260]; findInterface(NULL, p, 1); return 0; }
    if (!stricmp(argv[1], "play"))
        return play(argc > 2 ? atoi(argv[2]) : 3, argc > 3 ? argv[3] : "Wave", argc > 4 ? (ULONG)atol(argv[4]) : 48000);
    if (!stricmp(argv[1], "record"))
        return record(argc > 2 ? atoi(argv[2]) : 3, argc > 3 ? argv[3] : "Wave", argc > 4 ? (ULONG)atol(argv[4]) : 48000,
                      argc > 5 ? argv[5] : NULL);
    if (!stricmp(argv[1], "wave") && argc > 2) return waveDriver(argv[2]);
    if (!stricmp(argv[1], "selftest")) {
        HANDLE h = openHost(GENERIC_READ);
        DWORD failures = 1, got = 0;
        if (h == INVALID_HANDLE_VALUE) return fail("open WDMHOST");
        if (!DeviceIoControl(h, WH_IOCTL_SELFTEST, NULL, 0, &failures, 4, &got, NULL)) failures = 1;
        CloseHandle(h);
        printLog();
        printf("selftest: %lu failure(s)\n", failures);
        return failures ? 1 : 0;
    }
    if (!stricmp(argv[1], "usb")) {
        HANDLE h = openHost(GENERIC_READ);
        static WH_USB_DEVICE list[16];
        DWORD got = 0, i;
        if (h == INVALID_HANDLE_VALUE) return fail("open WDMHOST");
        if (!DeviceIoControl(h, WH_IOCTL_USB, NULL, 0, list, sizeof(list), &got, NULL)) got = 0;
        CloseHandle(h);
        printf("USB devices through WINUSB: %lu\n", got / sizeof(WH_USB_DEVICE));
        for (i = 0; i < got / sizeof(WH_USB_DEVICE); ++i) {
            WH_USB_DEVICE *d = &list[i];
            printf("  %lu: %04X:%04X class %02X/%02X/%02X speed %u, %u interface(s), \"%s\"\n", d->Id, d->Vid, d->Pid,
                   d->Class, d->SubClass, d->Protocol, d->Speed, d->NumInterfaces, d->Product);
            printf("     device descriptor via bridge: status %u, bcdUSB %X, ep0 %u bytes, %u configuration(s); GET_STATUS %lX%s%s\n",
                   d->DescriptorStatus, d->BcdUsb, d->MaxPacket0, d->Configurations, d->DeviceStatus,
                   d->Match[0] ? "; INF match: " : "", d->Match);
        }
        printLog();
        return got ? 0 : 1;
    }
    if (!stricmp(argv[1], "usbtest")) {                 /* the result text of WKUSBT.SYS */
        static char text[4096];
        HANDLE h = INVALID_HANDLE_VALUE;
        DWORD got = 0, tries;
        for (tries = 0; tries < 30 && h == INVALID_HANDLE_VALUE; ++tries) {
            h = CreateFile("\\\\.\\WKUSBT", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
            if (h == INVALID_HANDLE_VALUE) Sleep(1000);
        }
        if (h == INVALID_HANDLE_VALUE) { printLog(); return fail("open WKUSBT"); }
        for (tries = 0; tries < 30; ++tries) {
            if (DeviceIoControl(h, 0x222000, NULL, 0, text, sizeof(text) - 1, &got, NULL)) break;
            Sleep(1000);
        }
        CloseHandle(h);
        text[got] = 0;
        printf("%s", text);
        printLog();
        return strstr(text, "RESULT PASS") ? 0 : 1;
    }
    if (!stricmp(argv[1], "midi")) {
        if (argc > 2 && !stricmp(argv[2], "install")) return midiDriver(0);
        if (argc > 2 && !stricmp(argv[2], "remove")) return midiDriver(1);
        return miditest(argc > 2 ? argv[2] : "Uart");
    }
    if (!stricmp(argv[1], "kstest")) return kstest(argc > 2 ? argv[2] : "Wave", argc > 3 ? (ULONG)atol(argv[3]) : 48000);
    printf("unknown command %s\n", argv[1]);
    return usage();
}
