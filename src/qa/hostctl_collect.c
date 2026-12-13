/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "hostctl_collect.h"
#include "../rt/rtsha256.h"
#include "../wpa/prog/wkwpastatewords.h"
#ifdef _WIN32
#include "wkrt.h"
#else
#include <stdio.h>
#include <string.h>
#endif

#define HC_STATUS_RESERVE 96U

const char *HcOmission(HC_RESULT reason)
{
    static const char *const reasons[] = {
        "", "not available: not installed", "not available: not applicable",
        "not available: not running", "not available: access denied",
        "not available: source missing", "not available: read failed",
        "not available: invalid reply", "not available: snapshot changed",
        "not available: not yet observed", "not available: redacted",
        "not available: size limit"
    };
    return reasons[(unsigned)reason < sizeof(reasons) / sizeof(*reasons) ? reason : HC_INVALID];
}

size_t HcRemaining(const HC_REPORT *report)
{
    return report->Used < report->Limit ? report->Limit - report->Used : 0;
}

static int append(HC_REPORT *report, const char *text, size_t bytes)
{
    if (bytes > HcRemaining(report)) return 0;
    memcpy(report->Data + report->Used, text, bytes);
    report->Used += bytes;
    return 1;
}

int HcRaw(HC_REPORT *report, const char *line)
{
    return append(report, line, strlen(line));
}

static int field(HC_REPORT *report, const char *source, const char *name,
                 const char *value, unsigned reserve)
{
    size_t src = strlen(source), key = strlen(name), size = strlen(value);
    if (src + key + size + 4 + reserve > HcRemaining(report)) return 0;
    HcRaw(report, source);
    HcRaw(report, ".");
    HcRaw(report, name);
    HcRaw(report, "=");
    HcRaw(report, value);
    HcRaw(report, "\r\n");
    return 1;
}

int HcField(HC_REPORT *report, const char *source, const char *name, const char *value)
{
    return field(report, source, name, value, HC_STATUS_RESERVE);
}

int HcNumber(HC_REPORT *report, const char *source, const char *name, ULONG value)
{
    char number[16];
    sprintf(number, "%lu", (unsigned long)value);
    return HcField(report, source, name, number);
}

int HcStatus(HC_REPORT *report, const char *source, HC_RESULT reason)
{
    return field(report, source, "Status", HcOmission(reason), 0);
}

int HcPublishReport(const HC_REPORT_SAVE *ops, void *context, const HC_REPORT *report)
{
    int complete = 1;
    size_t at = 0;
    while (at < report->Used && complete) {
        unsigned bytes = report->Used - at > 16384 ? 16384 : (unsigned)(report->Used - at);
        complete = ops->Write(context, report->Data + at, bytes);
        at += bytes;
    }
    if (ops->Close(context) && complete && ops->Publish(context)) return 1;
    ops->Discard(context);
    return 0;
}

int HcDecimal(const char *text, ULONG *value)
{
    ULONG number = 0;
    const char *p = text;
    for (; *p >= '0' && *p <= '9'; ++p) {
        unsigned digit = (unsigned)(*p - '0');
        if (number > (0xffffffffUL - digit) / 10) return 0;
        number = number * 10 + digit;
    }
    if (p == text || *p) return 0;
    *value = number;
    return 1;
}

void HcReportSystem(HC_REPORT *report, const char *family, ULONG major, ULONG minor,
                    int knownBuild, ULONG build, const char *machine, const char *csd)
{
    static const char service[] = "Service Pack ";
    char line[100], buildText[16], packText[24];
    size_t versionBytes, familyBytes = strlen(family), machineBytes = strlen(machine);
    const char *pack = HcOmission(HC_INVALID);
    ULONG number;

    if (knownBuild) sprintf(buildText, "%lu", (unsigned long)build);
    else strcpy(buildText, "unknown");
    if (familyBytes > 16 || machineBytes > 16) return;
    strcpy(line, "SystemVersion=");
    versionBytes = sizeof("SystemVersion=") - 1;
    memcpy(line + versionBytes, family, familyBytes);
    versionBytes += familyBytes;
    versionBytes += sprintf(line + versionBytes, " %lu.%lu.%s ",
                            (unsigned long)major, (unsigned long)minor, buildText);
    memcpy(line + versionBytes, machine, machineBytes);
    memcpy(line + versionBytes + machineBytes, "\r\n", 3);
    HcRaw(report, line);
    if (!csd) pack = HcOmission(HC_NOT_OBSERVED);
    else if (!*csd) pack = "none";
    else if (!strncmp(csd, service, sizeof(service) - 1) &&
             HcDecimal(csd + sizeof(service) - 1, &number)) {
        sprintf(packText, "Service Pack %lu", (unsigned long)number);
        pack = packText;
    }
    sprintf(line, "SystemServicePack=%s\r\n\r\n", pack);
    HcRaw(report, line);
}

void HcDigestHex(const unsigned char *digest, unsigned bytes, char *out)
{
    static const char hex[] = "0123456789abcdef";
    while (bytes--) {
        unsigned ch = *digest++;
        *out++ = hex[ch >> 4];
        *out++ = hex[ch & 15];
    }
    *out = 0;
}

int HcReplyValid(const WK_DIAG_REPLY *reply, ULONG bytes)
{
    ULONG i;
    static const WK_DIAG_ROW zero = {0};
    if (bytes != sizeof(*reply) || reply->cbSize != sizeof(*reply) ||
        reply->Version != WK_DIAG_VERSION || reply->Count > WK_DIAG_ROWS) return 0;
    for (i = 0; i < reply->Count; ++i) {
        const WK_DIAG_ROW *r = &reply->Rows[i];
        if (r->Ordinal != i || r->Route < WK_DIAG_ROUTE_A || r->Route > WK_DIAG_ROUTE_C ||
            r->Provider < WK_DIAG_WKN6 || r->Provider > WK_DIAG_HOSTED ||
            r->Lifecycle < WK_DIAG_STARTING || r->Lifecycle > WK_DIAG_FAILED ||
            (r->Valid & ~WK_DIAG_VALID)) return 0;
        if ((r->Valid & WK_DIAG_ASSOCIATION) ?
             r->Association < WK_DIAG_DISCONNECTED || r->Association > WK_DIAG_CONNECTED :
             r->Association != 0) return 0;
        if ((!(r->Valid & WK_DIAG_OIDS) && (r->OidSubmitted || r->OidFailed)) ||
            (!(r->Valid & WK_DIAG_BSS_COUNT) && r->BssCount) ||
            (!(r->Valid & WK_DIAG_BSS_AGE) && r->BssAgeMs) ||
            (!(r->Valid & WK_DIAG_SCAN_CACHE) && r->ScanCacheFresh) ||
            (!(r->Valid & WK_DIAG_SCAN_LINK) && r->ScanLinkActive)) return 0;
    }
    for (; i < WK_DIAG_ROWS; ++i) {
        if (memcmp(&reply->Rows[i], &zero, sizeof(zero))) return 0;
    }
    return 1;
}

static int counter(HC_REPORT *report, const char *source, const char *name,
                   ULONG value, int valid, HC_RESULT missing)
{
    return valid ? HcNumber(report, source, name, value) :
                   HcField(report, source, name, HcOmission(missing));
}

void HcAdapters(HC_REPORT *report, const char *source, const WK_DIAG_REPLY *reply,
                ULONG bytes, ULONG *ordinal)
{
    static const char *const life[] = {"", "starting", "running", "stopping", "stopped", "failed"};
    static const char *const assoc[] = {"", "disconnected", "connecting", "connected"};
    ULONG i;
    if (!HcReplyValid(reply, bytes) || strlen(source) > 40) {
        HcStatus(report, source, HC_INVALID);
        return;
    }
    if (!HcNumber(report, source, "Count", reply->Count) ||
        !HcNumber(report, source, "Omitted", reply->Omitted)) {
        HcStatus(report, source, HC_LIMIT);
        return;
    }
    for (i = 0; i < reply->Count; ++i) {
        const WK_DIAG_ROW *r = &reply->Rows[i];
        HC_RESULT bss = r->Valid & WK_DIAG_ASSOCIATION ? HC_NOT_OBSERVED : HC_NOT_APPLICABLE;
        size_t start = report->Used;
        char label[64];
        sprintf(label, "%s.Adapter.%lu", source, (unsigned long)*ordinal);
        if (!HcNumber(report, label, "Route", r->Route) ||
            !HcNumber(report, label, "Provider", r->Provider) ||
            !HcField(report, label, "Lifecycle", life[r->Lifecycle]) ||
            !counter(report, label, "OidSubmitted", r->OidSubmitted, r->Valid & WK_DIAG_OIDS, HC_NOT_APPLICABLE) ||
            !counter(report, label, "OidFailed", r->OidFailed, r->Valid & WK_DIAG_OIDS, HC_NOT_APPLICABLE) ||
            !HcField(report, label, "Association", r->Valid & WK_DIAG_ASSOCIATION ?
                     assoc[r->Association] : HcOmission(HC_NOT_APPLICABLE)) ||
            !counter(report, label, "BssCount", r->BssCount, r->Valid & WK_DIAG_BSS_COUNT, bss) ||
            !counter(report, label, "BssAgeMs", r->BssAgeMs, r->Valid & WK_DIAG_BSS_AGE, bss) ||
            !counter(report, label, "ScanCacheFresh", r->ScanCacheFresh, r->Valid & WK_DIAG_SCAN_CACHE, HC_NOT_APPLICABLE) ||
            !counter(report, label, "ScanLinkActive", r->ScanLinkActive, r->Valid & WK_DIAG_SCAN_LINK, HC_NOT_APPLICABLE)) {
            report->Used = start;
            HcStatus(report, source, HC_LIMIT);
            return;
        }
        ++*ordinal;
    }
    if (reply->Omitted) HcStatus(report, source, HC_LIMIT);
}

static const char *eventText(const WK_EVLOG_RECORD *record, char *value, unsigned capacity)
{
    unsigned length;
    if (record->Tag != WK_EVLOG_HOST && record->Tag != WK_EVLOG_W120)
        return HcOmission(HC_REDACTED);
    if ((record->Id != WK_EVLOG_START && record->Id != WK_EVLOG_STOP) &&
        (record->Tag != WK_EVLOG_HOST || record->Id != WK_EVLOG_FAIL))
        return HcOmission(HC_REDACTED);
    length = WkEvLogRender(record, value, capacity);
    if (length < 2 || length >= capacity || value[length - 2] != '\r' ||
        value[length - 1] != '\n') return HcOmission(HC_REDACTED);
    value[length - 2] = 0;
    return value;
}

static int numbered(HC_REPORT *report, const char *source, const char *name,
                    ULONG ordinal, const char *value, unsigned reserve)
{
    char label[32];
    sprintf(label, "%s.%lu", name, (unsigned long)ordinal);
    return field(report, source, label, value, reserve);
}

void HcEvents(HC_REPORT *report, const char *source, const WK_EVLOG_REPLY *header,
              const WK_EVLOG_RECORD *records, ULONG bytes)
{
    ULONG i, omitted = 0;
    int limit = 0;
    if (bytes < sizeof(*header) || header->Version != WK_EVLOG_VERSION || header->RecordSize != sizeof(*records) ||
        header->Capacity != WK_EVLOG_CAPACITY || header->Retained > WK_EVLOG_CAPACITY ||
        header->Level < WK_EVLOG_ERROR || header->Level > WK_EVLOG_DEBUG ||
        bytes != sizeof(*header) + header->Retained * sizeof(*records)) {
        HcStatus(report, source, HC_INVALID);
        return;
    }
    HcNumber(report, source, "Generation", header->Generation);
    HcNumber(report, source, "Retained", header->Retained);
    HcNumber(report, source, "Lost", header->Lost);
    for (i = 0; i < header->Retained; ++i) {
        char value[WK_EVLOG_LINE_BYTES];
        const char *projection = eventText(&records[i], value, sizeof(value));
        if (projection != value) ++omitted;
        /* Keep room for the omission count and the size-limit status. */
        if (!limit && !numbered(report, source, "Event", i, projection, 2 * HC_STATUS_RESERVE)) limit = 1;
    }
    HcNumber(report, source, "Omitted", omitted);
    if (limit) HcStatus(report, source, HC_LIMIT);
}

static int nibble(unsigned char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int readHex(const char *p, unsigned digits, ULONG *value)
{
    ULONG n = 0;
    while (digits--) {
        int d = nibble((unsigned char)*p++);
        if (d < 0) return 0;
        n = (n << 4) | (unsigned)d;
    }
    *value = n;
    return 1;
}

#define HC_LOG_VALUE_BYTES 128

static const char *mirrored(const char *line, unsigned length, char *out)
{
    WK_EVLOG_RECORD record = {0};
    ULONG id;
    if ((length != 20 && length != 29) || line[8] != ' ' || line[13] != ' ' ||
        line[15] != ' ' || !readHex(line, 8, &record.Tick) || !readHex(line + 16, 4, &id))
        return NULL;
    if (!memcmp(line + 9, "HOST", 4)) record.Tag = WK_EVLOG_HOST;
    else if (!memcmp(line + 9, "W120", 4)) record.Tag = WK_EVLOG_W120;
    else return NULL;
    record.Level = (UCHAR)(line[14] - '0');
    record.Id = (USHORT)id;
    if (length == 29) {
        if (line[20] != ' ' || !readHex(line + 21, 8, &record.Args[0])) return NULL;
        record.ArgCount = 1;
    }
    return eventText(&record, out, HC_LOG_VALUE_BYTES);
}

/* These formatted fields are clock samples or process exit codes at
 * their producer sites. The matcher consumes the complete input line. */
static const char *typedLogValue(const char *line, unsigned size, int setup, char *value)
{
    static const struct {
        const char *Prefix, *Suffix;
        unsigned Hex;
        ULONG Max;
    } templates[] = {
        {"WINWDM: Init_Complete, VMM clock ", "", 8, 0xffffffffUL},
        {"WINWDM: Kernel32_Initialized, VMM clock ", "", 8, 0xffffffffUL},
        {"WINWDM: interrupt gate closed, clock ", "", 0, 0xffffffffUL},
        {"Setup rollback: HOSTCTL host unregister failed (exit ", "). Driver files were retained.", 0, 255},
        {"Setup rollback: NTSVC remove failed (launch error or exit ", "). Driver files were retained.", 0, 255}
    };
    unsigned i;
    for (i = setup ? 3 : 0; i < (setup ? 5U : 3U); ++i) {
        size_t prefix = strlen(templates[i].Prefix), suffix = strlen(templates[i].Suffix);
        ULONG number;
        unsigned digits;
        char decimal[11];
        if (size <= prefix + suffix || memcmp(line, templates[i].Prefix, prefix) ||
            memcmp(line + size - suffix, templates[i].Suffix, suffix)) continue;
        digits = (unsigned)(size - prefix - suffix);
        if (templates[i].Hex) {
            if (digits != templates[i].Hex || !readHex(line + prefix, digits, &number)) continue;
        } else {
            if (digits >= sizeof(decimal)) continue;
            memcpy(decimal, line + prefix, digits);
            decimal[digits] = 0;
            if (!HcDecimal(decimal, &number) || number > templates[i].Max) continue;
        }
        if (prefix + 10 + suffix >= HC_LOG_VALUE_BYTES) return NULL;
        memcpy(value, templates[i].Prefix, prefix);
        digits = (unsigned)sprintf(value + prefix, "%lu", (unsigned long)number);
        memcpy(value + prefix + digits, templates[i].Suffix, suffix + 1);
        return value;
    }
    return NULL;
}

static const char *logValue(const char *line, unsigned size, int setup, char *value)
{
    static const char *const ring[] = {
        "WINWDM: containment finished",
        "WINWDM: structured exceptions: selector not readable",
        "WINWDM: a thread's entry returned",
        "WINWDM: the file worker made",
        "WINWDM: VWIN32 has no _VWIN32_CreateRing0Thread",
        "WINWDM: _VWIN32_CreateRing0Thread refused"
    };
    static const char *const installer[] = {
        "USBD.SYS could not be placed from the Driver Cache",
        "Setup aborted: An uninstall entry for this kit already exists.",
        "Setup aborted: A WINWDM Info desktop shortcut already exists.",
        "Setup aborted: A RDC WinWDM Info desktop shortcut already exists.",
        "Setup aborted: A driver registration for the kit's service name is already present.",
        "Setup aborted: Setup could not finish repairing the kit. The files were retained for another run.",
        "Setup aborted: The supplicant could not be removed. NDIS files were retained.",
        "Setup aborted: Could not remove the Add/Remove Programs entry. Run Uninstall to retry.",
        "Setup aborted: Setup could not remove the WINWDM.386 boot registration. Driver files were retained.",
        "Setup aborted during component installation. See preceding entries for the failed operation.",
        "Setup: could not complete the component change.",
        "NDIS 6.20 Uninstall could not start.",
        "The WKN6.SYS carrier was kept with its ownership record for removal after restart.",
        "Restart Windows to finish removing NDIS 6.20, then run Uninstall again.",
        "Could not verify or finish deferred removal of WKN6.OLD."
    };
    const char *const *literals = setup ? installer : ring;
    unsigned i, count = setup ? sizeof(installer) / sizeof(*installer) : sizeof(ring) / sizeof(*ring);
    ULONG stamp;
    const char *event;

    if (!setup) {
        if (size < 11 || line[0] != '[' || line[9] != ']' || line[10] != ' ' ||
            !readHex(line + 1, 8, &stamp)) return NULL;
        line += 11;
        size -= 11;
        event = mirrored(line, size, value);
        if (event) return event == value ? value : NULL;
    }
    for (i = 0; i < count; ++i) {
        if (size == strlen(literals[i]) && !memcmp(line, literals[i], size)) return literals[i];
    }
    return typedLogValue(line, size, setup, value);
}

void HcTextLog(HC_REPORT *report, const char *source, char *text, unsigned bytes,
               int partial, int setup)
{
    ULONG count = 0, omitted = 0;
    unsigned at = 0;
    int limit = partial;
    if (partial) {
        while (at < bytes && text[at++] != '\n') {}
    }
    while (at < bytes) {
        char value[HC_LOG_VALUE_BYTES];
        const char *projection = NULL;
        unsigned begin = at, size;
        while (at < bytes && text[at] != '\n') ++at;
        size = at - begin;
        if (size && text[begin + size - 1] == '\r') --size;
        if (size > HC_INPUT_LINE) limit = 1;
        else if (at < bytes) projection = logValue(text + begin, size, setup, value);
        if (!projection) ++omitted;
        if ((!setup || projection) &&
            !numbered(report, source, setup ? "Line" : "Event", count,
                      projection ? projection : HcOmission(size > HC_INPUT_LINE ? HC_LIMIT : HC_REDACTED),
                      3 * HC_STATUS_RESERVE)) {
            limit = 1;
            break;
        }
        ++count;
        if (at < bytes) ++at;
    }
    HcNumber(report, source, "Count", count);
    HcNumber(report, source, "Omitted", omitted);
    if (limit) HcStatus(report, source, HC_LIMIT);
}

static int ssidDigest(const char *p, unsigned bytes, char *hex)
{
    unsigned char ssid[32], digest[32];
    unsigned count = 0;
    const char *end = p + bytes;
    while (p != end) {
        unsigned char ch = (unsigned char)*p++;
        if (count == sizeof(ssid) || ch < 32 || ch > 126 || ch == '"') return 0;
        if (ch == '\\') {
            if (p == end) return 0;
            switch (*p++) {
            case '\\': case '"': ch = (unsigned char)p[-1]; break;
            case 'n': ch = '\n'; break;
            case 'r': ch = '\r'; break;
            case 't': ch = '\t'; break;
            case 'e': ch = 27; break;
            case 'x': {
                ULONG byte;
                if (end - p < 2 || !readHex(p, 2, &byte) || (byte >= 32 && byte <= 126) ||
                    byte == 9 || byte == 10 || byte == 13 || byte == 27) return 0;
                ch = (unsigned char)byte;
                p += 2;
                break;
            }
            default: return 0;
            }
        }
        ssid[count++] = ch;
    }
    if (!count) return 0;
    WkSha256(ssid, count, digest);
    HcDigestHex(digest, 4, hex);
    return 1;
}

static int hasNul(const char *text, unsigned bytes)
{
    while (bytes--) {
        if (!*text++) return 1;
    }
    return 0;
}

void HcPipeStatus(HC_REPORT *report, const char *text, unsigned bytes)
{
    static const char *const states[] = {
        "DISCONNECTED", "INACTIVE", "INTERFACE_DISABLED", "SCANNING", "AUTHENTICATING",
        "ASSOCIATING", "ASSOCIATED", "4WAY_HANDSHAKE", "GROUP_HANDSHAKE", "COMPLETED"
    };
    unsigned at = 0, statesSeen = 0, ssidsSeen = 0;
    const char *state = NULL;
    char digest[9] = "";

    if (bytes && text[bytes - 1] == 0) --bytes;
    if (bytes == 8 && !memcmp(text, "STARTING", 8)) {
        HcStatus(report, "WKWPA", HC_NOT_OBSERVED);
        return;
    }
    if (!bytes || text[bytes - 1] != '\n' || hasNul(text, bytes)) {
        HcStatus(report, "WKWPA", HC_INVALID);
        return;
    }
    while (at < bytes) {
        unsigned start = at, length, i;
        while (text[at] != '\n') ++at;
        length = at++ - start;
        if (length >= 10 && !memcmp(text + start, "wpa_state=", 10)) {
            ++statesSeen;
            for (i = 0; i < sizeof(states) / sizeof(*states); ++i) {
                if (length - 10 == strlen(states[i]) &&
                    !memcmp(text + start + 10, states[i], length - 10)) state = states[i];
            }
        } else if (length >= 5 && !memcmp(text + start, "ssid=", 5)) {
            ++ssidsSeen;
            if (!ssidDigest(text + start + 5, length - 5, digest)) digest[0] = 0;
        }
    }
    HcField(report, "WKWPA", "State", statesSeen == 1 && state ? state : HcOmission(HC_INVALID));
    HcField(report, "WKWPA", "SsidDigest",
            ssidsSeen == 1 && digest[0] && statesSeen == 1 && state ? digest :
            HcOmission(ssidsSeen ? HC_INVALID : HC_NOT_OBSERVED));
}

void HcWindowState(HC_REPORT *report, const char *value)
{
    const char *state;
    if (!*value || !strcmp(value, WKUI_START)) state = HcOmission(HC_NOT_OBSERVED);
    else if (!strcmp(value, WKUI_DENIED)) state = HcOmission(HC_DENIED);
    else if (!strcmp(value, WKUI_SERVICE)) state = HcOmission(HC_NOT_RUNNING);
    else if (!strcmp(value, WKUI_TRANSPORT)) state = HcOmission(HC_READ_FAILED);
    else if (!strcmp(value, WKUI_DISCONNECTED)) state = "disconnected";
    else if (!strcmp(value, WKUI_SCANNING)) state = "scanning";
    else if (!strcmp(value, WKUI_CONNECTING_UNNAMED)) state = "connecting";
    else if (!strncmp(value, WKUI_CONNECTING, sizeof(WKUI_CONNECTING) - 1)) state = "connecting";
    else if (!strncmp(value, WKUI_CONNECTED, sizeof(WKUI_CONNECTED) - 1)) state = "connected";
    else state = HcOmission(HC_INVALID);
    HcField(report, "WKWPA", "WindowState", state);
}

/* Bounded fixed-version traversal, following WkwdfxVersionOf and the PE
 * Resource Directory layout. PE32+ moves only the directory array used here. */
typedef struct {
    HC_IMAGE_READ Read;
    void *Context;
    ULONG Size;
    ULONG TreeAt, TreeSize;
    ULONG Sections;
    unsigned SectionCount;
} HC_PE;

static unsigned word(const unsigned char *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

static ULONG dword(const unsigned char *p)
{
    return word(p) | ((ULONG)word(p + 2) << 16);
}

static int imageRead(const HC_PE *pe, ULONG at, void *out, unsigned bytes)
{
    return at <= pe->Size && bytes <= pe->Size - at && pe->Read(pe->Context, at, out, bytes);
}

static int mapRva(const HC_PE *pe, ULONG rva, ULONG bytes, ULONG *at)
{
    unsigned i;
    for (i = 0; i < pe->SectionCount; ++i) {
        unsigned char section[40];
        ULONG address, span, raw, offset;
        if (!imageRead(pe, pe->Sections + i * 40, section, sizeof(section))) return 0;
        address = dword(section + 12);
        span = dword(section + 16);
        raw = dword(section + 20);
        if (rva < address || rva - address > span) continue;
        offset = rva - address;
        if (bytes > span - offset || raw > pe->Size || offset > pe->Size - raw ||
            bytes > pe->Size - raw - offset) return 0;
        *at = raw + offset;
        return 1;
    }
    return 0;
}

static int treeRead(const HC_PE *pe, ULONG at, void *out, unsigned bytes)
{
    return at <= pe->TreeSize && bytes <= pe->TreeSize - at &&
           imageRead(pe, pe->TreeAt + at, out, bytes);
}

static int resourceChild(const HC_PE *pe, ULONG *at, int findVersion, int directory)
{
    unsigned char header[16], entry[8];
    unsigned i, count;
    ULONG base = *at, child;
    if (!treeRead(pe, base, header, sizeof(header))) return 0;
    count = word(header + 12) + word(header + 14);
    if (count > 1024 || count * 8UL > pe->TreeSize - base - sizeof(header)) return 0;
    base += sizeof(header);
    for (i = 0; i < count; ++i) {
        if (!treeRead(pe, base + i * 8, entry, sizeof(entry))) return 0;
        child = dword(entry + 4);
        if ((!findVersion || dword(entry) == 16) && !!(child & 0x80000000UL) == directory) {
            *at = child & 0x7fffffffUL;
            return 1;
        }
    }
    return 0;
}

int HcImageVersion(HC_IMAGE_READ read, void *context, ULONG size, unsigned version[4])
{
    static const char key[] = "VS_VERSION_INFO";
    HC_PE pe;
    unsigned char dos[64], header[24], optional[136], data[16], fixed[92];
    unsigned optionalSize, directory, i;
    ULONG at, rva, bytes;
    memset(&pe, 0, sizeof(pe));
    pe.Read = read;
    pe.Context = context;
    pe.Size = size;
    if (!imageRead(&pe, 0, dos, sizeof(dos)) || word(dos) != 0x5a4d) return 0;
    at = dword(dos + 60);
    if (!imageRead(&pe, at, header, sizeof(header)) || dword(header) != 0x4550) return 0;
    pe.SectionCount = word(header + 6);
    optionalSize = word(header + 20);
    at += sizeof(header);
    if (!pe.SectionCount || pe.SectionCount > 96 || optionalSize < 120 ||
        optionalSize > size - at ||
        !imageRead(&pe, at, optional, optionalSize < sizeof(optional) ? optionalSize : sizeof(optional)))
        return 0;
    if (word(optional) == 0x10b) directory = 96;
    else if (word(optional) == 0x20b) directory = 112;
    else return 0;
    if (optionalSize < directory + 24 || dword(optional + directory - 4) < 3) return 0;
    pe.Sections = at + optionalSize;
    if (pe.SectionCount * 40UL > size - pe.Sections) return 0;
    rva = dword(optional + directory + 16);
    pe.TreeSize = dword(optional + directory + 20);
    if (pe.TreeSize < 16 || !mapRva(&pe, rva, pe.TreeSize, &pe.TreeAt)) return 0;
    at = 0;
    if (!resourceChild(&pe, &at, 1, 1) || !resourceChild(&pe, &at, 0, 1) ||
        !resourceChild(&pe, &at, 0, 0) || !treeRead(&pe, at, data, sizeof(data))) return 0;
    bytes = dword(data + 4);
    if (bytes < sizeof(fixed) || !mapRva(&pe, dword(data), bytes, &at) ||
        !imageRead(&pe, at, fixed, sizeof(fixed)) || word(fixed) < sizeof(fixed) ||
        word(fixed) > bytes || word(fixed + 2) < 52 || word(fixed + 2) > word(fixed) - 40 ||
        word(fixed + 4) != 0 || dword(fixed + 40) != 0xfeef04bdUL) return 0;
    for (i = 0; i < sizeof(key); ++i)
        if (word(fixed + 6 + i * 2) != (unsigned char)key[i]) return 0;
    version[0] = word(fixed + 50);
    version[1] = word(fixed + 48);
    version[2] = word(fixed + 54);
    version[3] = word(fixed + 52);
    return 1;
}
