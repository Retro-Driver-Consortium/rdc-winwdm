/* Net class registry and SYSTEM file doubles for the Route B transaction.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

enum { NET6_TEST_STAGE = HC_N6_FILES + 1, NET6_TEST_FILES = NET6_TEST_STAGE + HC_N6_FILES };

typedef struct {
    HcValue values[HC_N6_VALUES], second[HC_N6_VALUES], history[3];
    unsigned char intents[2][HC_N6_INTENT_CAP];
    unsigned intentSize[2], flushedMasks[32], maskCount, records;
    int active, pending, unreadable, failIntentClear;
    int flushes, failFlush, afterFlush, afterPlace, stopOnFault, stopped;
    Image vendor, explicitVendor, stubImage;
    unsigned char *files[NET6_TEST_FILES];
    unsigned long sizes[NET6_TEST_FILES];
    unsigned cleanupMask;
    int conflict, template, writes, failWrite, collision, lateCollision, failDelete, reads, failRead, failPlace;
    int queued;                         /* SYSTEM\vendor.sys not yet placed by the copy queue */
    /* Retire faults: 1 the exclusive open fails, 2 the file changes before
     * it, 3 it changes between the rename and the second compare, 4 as 3
     * and the move back fails. */
    int retireFault, namedUnreadable, retired, corruptPlaced;
    HcValue foreign;                    /* an unmanaged Net key's FOREIGNNAME value */
    const char *foreignName;
} Net6Test;

/* The scheme every double and case below runs under (record 0148): the
 * whole suite runs once for each. */
static const HcN6Scheme *net6Kind = &hcN6Schemes[HC_N6_SCHEME_NDIS6];
static char net6TestPaths[NET6_TEST_FILES][32];
static char net6Stubs[2][13];

static void net6TestKind(const HcN6Scheme *k)
{
    net6Kind = k;
    sprintf(net6TestPaths[0], "SYSTEM\\%s0007.SYS", k->prefix);
    strcpy(net6TestPaths[1], "SYSTEM\\vendor.sys.W51.SYS");
    sprintf(net6TestPaths[2], "SYSTEM\\%s0008.SYS", k->prefix);
    strcpy(net6TestPaths[3], "SYSTEM\\STR0001.TMP");
    strcpy(net6TestPaths[4], "SYSTEM\\STR0002.TMP");
    hcN6Stub(net6Stubs[0], k, "0007");
    hcN6Stub(net6Stubs[1], k, "0008");
}

static int net6TestFile(const char *path)
{
    int i;
    for (i = 0; i < NET6_TEST_FILES; ++i)
        if (!strcmp(path, net6TestPaths[i])) return i;
    return -1;
}

static HcValue *net6TestValues(Net6Test *f)
{
    return f->active ? f->second : f->values;
}

static int net6TestRead(void *context, const char *name, HcValue *value)
{
    Net6Test *f = context;
    int i;
    if (++f->reads == f->failRead) return -1;
    for (i = 0; i < HC_N6_VALUES; ++i)
        if (!strcmp(name, net6Kind->values[i])) {
            *value = net6TestValues(f)[i];
            return value->present;
        }
    return !strcmp(name, net6Kind->conflicts[0]) && f->conflict;
}

static int net6TestWrite(void *context, const char *name, const HcValue *value)
{
    Net6Test *f = context;
    int i;
    if (++f->writes == f->failWrite) {
        f->stopped = f->stopOnFault;
        return 0;
    }
    for (i = 0; i < HC_N6_VALUES; ++i)
        if (!strcmp(name, net6Kind->values[i])) {
            if (i == HC_N6_CLEANUP && value->present && f->records < 3)
                f->history[f->records++] = *value;
            net6TestValues(f)[i] = *value;
            return 1;
        }
    return 0;
}

static int net6TestFlush(void *context)
{
    Net6Test *f = context;
    const HcValue *record = &net6TestValues(f)[HC_N6_CLEANUP];
    ++f->flushes;
    if (f->flushes == f->failFlush) {
        f->stopped = f->stopOnFault;
        if (!f->afterFlush) return 0;
    }
    if (f->maskCount < sizeof(f->flushedMasks) / sizeof(f->flushedMasks[0]))
        f->flushedMasks[f->maskCount++] = record->present ? record->data[0] : 256;
    f->cleanupMask = record->present ? record->data[0] : 0;
    return f->flushes != f->failFlush;
}

static int net6TestExists(void *context, const char *path)
{
    Net6Test *f = context;
    int i = net6TestFile(path);
    return i >= 0 ? (f->files[i] != NULL || (i == HC_N6_STUB_FILE && f->collision)) : -1;
}

static unsigned char *net6TestReadFile(void *context, const char *path, unsigned long *size,
                                      int *absent, int held)
{
    Net6Test *f = context;
    const unsigned char *source = NULL;
    unsigned char *copy;
    int i = net6TestFile(path);
    (void)held;
    if (i >= 0) {
        source = f->files[i];
        *size = f->sizes[i];
    } else if (!strcmp(path, "SYSTEM\\vendor.sys") && !f->queued) {
        source = f->vendor.bytes;
        *size = f->vendor.size;
    } else if (!strcmp(path, "DIST\\vendor.sys")) {
        source = f->explicitVendor.bytes;
        *size = f->explicitVendor.size;
    } else if (!strncmp(path, "SYSTEM\\", 7) && !strcmp(path + 7, net6Kind->template) && f->template) {
        source = f->stubImage.bytes;
        *size = f->stubImage.size;
    }
    *absent = !source;
    if (!source) return NULL;
    copy = malloc(*size);
    if (copy) memcpy(copy, source, *size);
    return copy;
}

static int net6TestStage(void *context, char *path, const unsigned char *data, unsigned long size)
{
    Net6Test *f = context;
    int i = NET6_TEST_STAGE + (size != f->stubImage.size || memcmp(data, f->stubImage.bytes, size));
    if (f->files[i]) return 0;
    f->files[i] = malloc(size);
    if (!f->files[i]) return 0;
    memcpy(f->files[i], data, size);
    f->sizes[i] = size;
    strcpy(path, net6TestPaths[i]);
    return 1;
}

static int net6TestPlace(void *context, const char *from, const char *path)
{
    Net6Test *f = context;
    int i = net6TestFile(path), staged = net6TestFile(from);
    /* Every placement follows its flushed mask bit, except a stub set
     * aside by retire going back before any record exists. */
    if (i >= 0 && !(f->retired && i == HC_N6_STUB_FILE && staged == NET6_TEST_STAGE + HC_N6_STUB_FILE &&
                    !net6TestValues(f)[HC_N6_CLEANUP].present))
        CHECK(f->cleanupMask & (i == HC_N6_COMPANION_FILE ? 2U : 1U));
    if (i < 0 || staged < NET6_TEST_STAGE || !f->files[staged] || f->files[i] ||
        f->failPlace == i + 1) return 0;
    f->sizes[i] = f->sizes[staged];
    if (f->lateCollision == i + 1) {
        f->files[i] = malloc(f->sizes[i]);
        if (f->files[i]) memcpy(f->files[i], f->files[staged], f->sizes[i]);
        f->stopped = f->stopOnFault;
        return 0;
    }
    f->files[i] = f->files[staged];
    f->files[staged] = NULL;
    if (f->corruptPlaced == i + 1) f->files[i][0] ^= 1;
    if (f->afterPlace == i + 1) {
        f->stopped = f->stopOnFault;
        return -1;
    }
    return 1;
}

static int net6TestRemove(void *context, const char *path)
{
    Net6Test *f = context;
    int i = net6TestFile(path);
    if (i < 0 || f->failDelete == i + 1) return 0;
    free(f->files[i]);
    f->files[i] = NULL;
    return 1;
}

static int net6TestDos(const char *path, char *out, unsigned size)
{
    /* An 8.3 stub name is its own alias. */
    if ((!strcmp(path, net6TestPaths[HC_N6_STUB_FILE]) || !strcmp(path, net6TestPaths[2])) &&
        size > strlen(path + 7)) {
        strcpy(out, path + 7);
        return (int)strlen(out);
    }
    if (strcmp(path, net6TestPaths[HC_N6_COMPANION_FILE]) || size < sizeof("VENDOR~1.SYS")) return 0;
    strcpy(out, "VENDOR~1.SYS");
    return (int)strlen(out);
}

static int net6TestGuid(char *out, unsigned capacity)
{
    CHECK(capacity == HC_N6_GUID_CAP);
    strcpy(out, "{01234567-89AB-CDEF-0123-456789ABCDEF}");
    return 1;
}

static int net6TestDosTooLong(const char *path, char *out, unsigned size)
{
    /* Even matching output bytes cannot make an oversized return valid. */
    return net6TestDos(path, out, size) ? (int)size : 0;
}

static int net6TestDosUnterminated(const char *path, char *out, unsigned size)
{
    int length = net6TestDos(path, out, size);
    if (length) out[length] = 'X';
    return length;
}

static int net6TestIntent(void *context, int mode, unsigned char *bytes, unsigned *size)
{
    Net6Test *f = context;
    unsigned *count = &f->intentSize[f->active];
    unsigned char *intent = f->intents[f->active];
    if (f->stopped) return -1;
    if (mode == HC_N6_INTENT_WRITE) {
        CHECK(*size <= HC_N6_INTENT_CAP);
        memcpy(intent, bytes, *size);
        *count = *size;
    } else if (mode == HC_N6_INTENT_CLEAR) {
        if (f->failIntentClear) return -1;
        *count = 0;
    } else {
        if (!*count) return 0;
        CHECK(*count <= *size);
        memcpy(bytes, intent, *count);
        *size = *count;
    }
    return 1;
}

static int net6TestOwners(void *context, const char *instance, const HcValue *record, const char *dos, int sharing)
{
    Net6Test *f = context;
    int first = !strcmp(instance, "0007");
    HcValue *other = first ? f->second : f->values;
    if (f->unreadable) return -1;
    if (f->pending == (first ? 8 : 7))
        return hcN6PendingOwner(&other[HC_N6_CLEANUP], record, sharing);
    return hcN6Owner(net6Kind, other, first ? "0008" : "0007", record, dos, sharing);
}

static int net6TestRetire(void *context, const char *path, const unsigned char *data,
                          unsigned long size, char *staged)
{
    Net6Test *f = context;
    int i = net6TestFile(path), s = NET6_TEST_STAGE + HC_N6_STUB_FILE;
    *staged = 0;
    /* Fault 6: the file is read-only. */
    if (i < 0 || !f->files[i] || f->files[s] || f->retireFault == 1 || f->retireFault == 6) return 0;
    if (f->retireFault == 2) f->files[i][0] ^= 1;
    if (f->sizes[i] != size || memcmp(f->files[i], data, size)) return 0;
    f->files[s] = f->files[i];
    f->sizes[s] = f->sizes[i];
    f->files[i] = NULL;
    strcpy(staged, net6TestPaths[s]);
    if (f->retireFault == 3 || f->retireFault == 4) f->files[s][0] ^= 1;
    if (!memcmp(f->files[s], data, size)) {
        if (f->retireFault == 5) f->files[s][1] ^= 1;
        f->retired = 1;
        return 1;
    }
    if (f->retireFault == 4) return -1;
    f->files[i] = f->files[s];
    f->sizes[i] = f->sizes[s];
    f->files[s] = NULL;
    *staged = 0;
    return 0;
}

/* Both instances' keys under the suite's scheme, and the unmanaged one. */
static int net6TestNamed(void *context, const char *const *leaves, unsigned count)
{
    static const int fileValues[] = {HC_N6_DRIVER, HC_N6_VXDS, HC_N6_SAVED_DRIVER,
        HC_N6_SAVED_VXDS, HC_N6_IMAGE, HC_N6_COMPANION};
    Net6Test *f = context;
    unsigned i;
    int state;
    if (f->namedUnreadable) return -1;
    for (i = 0; i < sizeof(fileValues) / sizeof(fileValues[0]); ++i) {
        const char *name = net6Kind->values[fileValues[i]];
        state = hcN6ValueNames(name, &f->values[fileValues[i]], leaves, count);
        if (!state) state = hcN6ValueNames(name, &f->second[fileValues[i]], leaves, count);
        if (state) return state;
    }
    return f->foreignName ? hcN6ValueNames(f->foreignName, &f->foreign, leaves, count) : 0;
}

static int net6TestPending(void *context, const char *instance)
{
    Net6Test *f = context;
    return f->pending < 0 ? -1 : f->pending && f->pending == atoi(instance);
}

static HcN6NetOps net6TestOps(Net6Test *f)
{
    /* The NDIS 6 runs leave the scheme to its default. */
    HcN6NetOps ops = { f, net6TestRead, net6TestWrite, net6TestFlush, net6TestExists,
        net6TestReadFile, net6TestStage, net6TestPlace, net6TestRemove, net6TestDos, net6TestGuid,
        net6TestIntent, net6TestOwners, NULL, net6TestPending, NULL, 0, NULL,
        net6TestRetire, net6TestNamed };
    if (net6Kind->ndis5) ops.scheme = net6Kind;
    return ops;
}

static void net6TestReset(Net6Test *f)
{
    const char *names[] = {"NdisMRegisterMiniportDriver", "NdisMSleep"};
    const char *legacy[] = {"NdisMRegisterMiniport", "NdisAllocateBuffer"};
    if (!net6TestPaths[0][0]) net6TestKind(net6Kind);
    memset(f, 0, sizeof(*f));
    buildImporter(&f->vendor, net6Kind->ndis5 ? legacy : names, 2, NULL, 0, 1, "ntoskrnl.exe");
    put32(f->vendor.bytes + 0x98 + 60, 0x200);
    f->explicitVendor = f->vendor;
    build(&f->stubImage, NULL, 0);
    f->template = 1;
    /* INFCONV's 98 SE/Me output writes DeviceVxDs alone. */
    hcN6SetString(&f->values[HC_N6_VXDS], "vendor.sys");
    f->second[HC_N6_VXDS] = f->values[HC_N6_VXDS];
}

static void net6TestUnbound(Net6Test *f)
{
    int i;
    CHECK(!f->values[HC_N6_DRIVER].present);
    CHECK(!strcmp((const char *)f->values[HC_N6_VXDS].data, "vendor.sys"));
    for (i = HC_N6_SAVED_DRIVER; i <= HC_N6_COMPANION; ++i) CHECK(!f->values[i].present);
    CHECK(!f->values[HC_N6_DEVICE].present);
}

static void net6TemplateRefusals(const HcN6NetOps *ops, Net6Test *f)
{
    const char *why;
    int fault;
    for (fault = 0; fault < 7; ++fault) {
        net6TestReset(f);
        switch (fault) {
        case 0: f->template = 0; break;
        case 1: f->stubImage.size = 63; break;
        case 2: f->stubImage.bytes[0] = 'X'; break;
        case 3: put32(f->stubImage.bytes + 0x3c, 0xffffffffUL); break;
        case 4:
            put32(f->stubImage.bytes + 0x3c, 4);
            memcpy(f->stubImage.bytes + 4, "PE\0\0", 4);
            put16(f->stubImage.bytes + 8, 0x14c);
            break;
        case 5: f->stubImage.bytes[0x80] = 'X'; break;
        case 6: put16(f->stubImage.bytes + 0x84, 0x8664); break;
        }
        CHECK(!HcNdis6Net(ops, "SYSTEM", "0007", "vendor.sys", &why) && !f->writes);
        CHECK(strstr(why, "is not a valid template; repair the NDIS layer") != NULL);
        CHECK(!f->files[0] && !f->files[1]);
        free(f->files[0]);
        free(f->files[1]);
    }
}

static void net6ReleaseStrays(const HcN6NetOps *ops, Net6Test *f)
{
    const char *why;
    int which;
    for (which = HC_N6_IMAGE; which <= HC_N6_COMPANION; ++which) {
        net6TestReset(f);
        hcN6SetString(&f->values[which], "stray.sys");
        CHECK(HcNdis6Net(ops, "SYSTEM", "0007", NULL, &why) == 1);
        net6TestUnbound(f);
    }

    net6TestReset(f);
    hcN6SetString(&f->values[HC_N6_IMAGE], "stray.sys");
    hcN6SetString(&f->values[HC_N6_COMPANION], "STRAY~1.SYS");
    hcN6SetString(&f->values[HC_N6_DRIVER], net6Stubs[0]);
    CHECK(!HcNdis6Net(ops, "SYSTEM", "0007", NULL, &why) && !f->writes);
    f->values[HC_N6_DRIVER].present = 0;
    hcN6SetString(&f->values[HC_N6_VXDS], net6Kind->ndis5 ?
                  "SYSTEM\\WKN51R.SYS" : "SYSTEM\\WKN6R.SYS");
    CHECK(!HcNdis6Net(ops, "SYSTEM", "0007", NULL, &why) && !f->writes);
    hcN6SetString(&f->values[HC_N6_VXDS], net6Kind->templateLeaf);
    CHECK(!HcNdis6Net(ops, "SYSTEM", "0007", NULL, &why) && !f->writes);
    hcN6SetString(&f->values[HC_N6_VXDS], "vendor.sys");
    hcN6SetString(&f->values[HC_N6_SAVED_VXDS], "vendor.sys");
    CHECK(!HcNdis6Net(ops, "SYSTEM", "0007", NULL, &why) && !f->writes);
    f->values[HC_N6_SAVED_VXDS].present = 0;

    f->failWrite = 2;
    CHECK(!HcNdis6Net(ops, "SYSTEM", "0007", NULL, &why));
    CHECK(f->values[HC_N6_IMAGE].present && f->values[HC_N6_COMPANION].present);
    f->failWrite = 0;
    CHECK(HcNdis6Net(ops, "SYSTEM", "0007", NULL, &why) == 1);
    net6TestUnbound(f);
}

static void net6Adoption(void)
{
    Net6Test f;
    const char *why;
    int failure;
    HcN6NetOps ops = net6TestOps(&f);
    CHECK(!HcNdis6NetSystem(0x00000005UL, "4.90.3000"));
    CHECK(!HcNdis6NetSystem(0xc0000004UL, "4.00.950"));
    CHECK(!HcNdis6NetSystem(0xc0000a04UL, "4.10.1998"));
    CHECK(HcNdis6NetSystem(0xc0000a04UL, "4.10.2222"));
    CHECK(HcNdis6NetSystem(0xc0000a04UL, "4.90.3000"));
    CHECK(HcNdis6NetSystem(0xc0005a04UL, NULL));
    net6TemplateRefusals(&ops, &f);
    net6ReleaseStrays(&ops, &f);

    net6TestReset(&f);
    CHECK(!HcNdis6Net(&ops, "SYSTEM", "00/7", "vendor.sys", &why) && !f.reads);
    hcN6SetString(&f.values[HC_N6_DRIVER], "unrelated.sys");
    CHECK(!HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) && !f.writes);
    memset(&f.values[HC_N6_DRIVER], 0, sizeof(HcValue));
    f.conflict = 1;
    CHECK(!HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) && !f.writes);
    f.conflict = 0;
    hcN6SetString(&f.values[HC_N6_IMAGE], "older.sys");
    CHECK(!HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) && !f.writes);
    memset(&f.values[HC_N6_IMAGE], 0, sizeof(HcValue));
    f.explicitVendor.bytes[0x700] ^= 1;
    CHECK(!HcNdis6Net(&ops, "SYSTEM", "0007", "DIST\\vendor.sys", &why) && !f.writes);
    CHECK(strstr(why, "differs") != NULL);
    f.explicitVendor = f.vendor;
    f.collision = 1;
    CHECK(!HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) && !f.writes);
    f.collision = 0;
    f.failPlace = HC_N6_STUB_FILE + 1;
    CHECK(!HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why));
    CHECK(!f.files[0] && !f.files[1] && !f.values[HC_N6_CLEANUP].present);

    for (failure = 1; failure <= 10; ++failure) {
        net6TestReset(&f);
        f.failWrite = failure;
        CHECK(!HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why));
        net6TestUnbound(&f);
        CHECK(!f.values[HC_N6_GUID].present && !f.values[HC_N6_CLEANUP].present);
        CHECK(!f.files[HC_N6_STUB_FILE] && !f.files[HC_N6_COMPANION_FILE]);
    }

    net6TestReset(&f);
    ops.dosName = net6TestDosTooLong;
    /* Without the DOS alias no reference scan is complete: the placed
     * files stay and recovery is outstanding until a retry. */
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) == -1);
    net6TestUnbound(&f);
    CHECK(f.files[0] && f.files[1]);
    ops.dosName = net6TestDos;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", "DIST\\vendor.sys", &why) == 1);
    CHECK(!strcmp((const char *)f.values[HC_N6_DRIVER].data, net6Stubs[0]));
    CHECK(!strcmp((const char *)f.values[HC_N6_VXDS].data, net6Stubs[0]));
    CHECK(!f.values[HC_N6_SAVED_DRIVER].present);
    CHECK(!strcmp((const char *)f.values[HC_N6_SAVED_VXDS].data, "vendor.sys"));
    CHECK(!strcmp((const char *)f.values[HC_N6_IMAGE].data, "vendor.sys"));
    CHECK(!strcmp((const char *)f.values[HC_N6_COMPANION].data, "VENDOR~1.SYS"));
    CHECK(f.values[HC_N6_GUID].present);
    CHECK(f.files[0] && f.files[1]);
    if (!f.files[0] || !f.files[1]) return;
    ops.dosName = net6TestDosTooLong;
    f.writes = 0;
    CHECK(!HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) && !f.writes);
    CHECK(f.files[0] && f.files[1]);
    if (!f.files[0] || !f.files[1]) return;
    ops.dosName = net6TestDos;
    CHECK(HcCompanionMatches(f.vendor.bytes, f.vendor.size, f.files[1], f.sizes[1]) == HC_COMPANION_MATCH);
    hcN6SetString(&f.values[HC_N6_DRIVER], "other.sys");
    f.writes = 0;
    CHECK(!HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) && !f.writes);
    CHECK(f.files[0] && f.files[1]);
    hcN6SetString(&f.values[HC_N6_DRIVER], net6Stubs[0]);
    f.files[0][0] ^= 1;
    CHECK(!HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) && !f.writes);
    CHECK(f.files[0] && f.files[1]);
    f.files[0][0] ^= 1;
    f.failWrite = 4;
    CHECK(!HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why));
    CHECK(!strcmp((const char *)f.values[HC_N6_DRIVER].data, net6Stubs[0]));
    CHECK(f.values[HC_N6_IMAGE].present && f.files[0] && f.files[1]);

    f.failDelete = HC_N6_COMPANION_FILE + 1;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == -1);
    net6TestUnbound(&f);
    CHECK(!f.files[0] && f.files[1] && f.values[HC_N6_CLEANUP].present);
    f.failDelete = 0;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
    CHECK(!f.files[0] && !f.files[1] && !f.values[HC_N6_CLEANUP].present);
    CHECK(f.values[HC_N6_GUID].present);

    /* A GUID supplied by the INF remains byte-for-byte intact. */
    hcN6SetString(&f.values[HC_N6_GUID], "{BBBBBBBB-BBBB-BBBB-BBBB-BBBBBBBBBBBB}");
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) == 1);
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
    CHECK(!strcmp((const char *)f.values[HC_N6_GUID].data, "{BBBBBBBB-BBBB-BBBB-BBBB-BBBBBBBBBBBB}"));
    net6TestUnbound(&f);
}

static void net6TestDigest(const Image *image, char *string)
{
    static const char hex[] = "0123456789abcdef";
    unsigned char digest[32];
    unsigned i;
    WkSha256(image->bytes, image->size, digest);
    for (i = 0; i < sizeof(digest); ++i) {
        string[i * 2] = hex[digest[i] >> 4];
        string[i * 2 + 1] = hex[digest[i] & 15];
    }
    string[64] = 0;
}

static void net6SharedAndCallable(void)
{
    Net6Test f, manual;
    HcN6NetOps ops = net6TestOps(&f), man = net6TestOps(&manual);
    const char *why;
    char digest[65];
    unsigned i;
    int reverse, writes, fault, phase;
    net6TestReset(&f);
    net6TestReset(&manual);
    net6TestDigest(&f.vendor, digest);
    ops.identity = "Enum\\PCI\\VEN_1234\\1";
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "DIST\\vendor.sys", digest, &why));
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", "1234", &why));
    f.vendor.bytes[0x700] ^= 1;
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why));
    CHECK(!f.writes);
    f.vendor = f.explicitVendor;
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
    CHECK(HcNdis6Net(&man, "SYSTEM", "0007", "DIST\\vendor.sys", &why) == 1);
    for (i = 0; i < HC_N6_VALUES; ++i)
        if (i != HC_N6_DEVICE) CHECK(hcN6Equal(&f.values[i], &manual.values[i]));
    CHECK(hcN6SameDevice(&f.values[HC_N6_DEVICE], ops.identity));
    CHECK(!manual.values[HC_N6_DEVICE].present);
    for (i = 0; i < HC_N6_FILES; ++i) {
        CHECK(f.files[i] && manual.files[i] && f.sizes[i] == manual.sizes[i] &&
            !memcmp(f.files[i], manual.files[i], f.sizes[i]));
    }
    CHECK(f.records == 3 && manual.records == 3);
    for (i = 0; i < 3; ++i) CHECK(hcN6Equal(&f.history[i], &manual.history[i]));
    CHECK(f.maskCount == manual.maskCount &&
        !memcmp(f.flushedMasks, manual.flushedMasks, f.maskCount * sizeof(f.flushedMasks[0])));
    writes = f.writes;
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
    ops.identity = "Enum\\PCI\\VEN_1234\\reused";
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why));
    CHECK(f.writes == writes && !f.values[HC_N6_SAVED_DRIVER].present &&
        hcSame((const char *)f.values[HC_N6_SAVED_VXDS].data, "vendor.sys"));
    CHECK(!HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why));
    CHECK(f.writes == writes);
    ops.identity = NULL;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
    CHECK(HcNdis6Net(&man, "SYSTEM", "0007", NULL, &why) == 1);

    for (reverse = 0; reverse <= 1; ++reverse) {
        unsigned char *companion;
        net6TestReset(&f);
        ops.identity = NULL;
        CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) == 1);
        companion = f.files[1];
        f.active = 1;
        ops.identity = "Enum\\PCI\\VEN_1234\\2";
        f.failWrite = f.writes + 9;
        CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0008", "vendor.sys", digest, &why));
        CHECK(f.files[0] && f.files[1] == companion && !f.files[2] && !f.second[HC_N6_CLEANUP].present);
        CHECK(!f.intentSize[1]);
        f.failWrite = 0;
        f.unreadable = 1;
        CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0008", "vendor.sys", digest, &why));
        f.unreadable = 0;
        f.vendor.bytes[0x700] ^= 1;
        CHECK(!HcNdis6Net(&ops, "SYSTEM", "0008", "vendor.sys", &why));
        f.vendor = f.explicitVendor;
        CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0008", "vendor.sys", digest, &why) == 1);
        CHECK(f.files[0] && f.files[2] && f.files[1] == companion &&
            f.values[HC_N6_CLEANUP].data[0] == 3 && f.second[HC_N6_CLEANUP].data[0] == 3);
        ops.identity = NULL;
        f.active = reverse;
        CHECK(HcNdis6Net(&ops, "SYSTEM", reverse ? "0008" : "0007", NULL, &why) == 1);
        CHECK(f.files[1] == companion && f.files[reverse ? 0 : 2] && !f.files[reverse ? 2 : 0]);
        f.active = !reverse;
        CHECK(HcNdis6Net(&ops, "SYSTEM", reverse ? "0007" : "0008", NULL, &why) == 1);
        CHECK(!f.files[0] && !f.files[1] && !f.files[2]);

        /* A newly enumerated device cannot take a number with pending cleanup. */
        f.active = 1;
        f.pending = 8;
        writes = f.writes;
        ops.identity = "Enum\\USB\\VID_1234\\3";
        CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0008", "vendor.sys", digest, &why));
        CHECK(f.writes == writes);
        f.pending = 0;
        CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0008", "vendor.sys", digest, &why) == 1);
        CHECK(HcNdis6Net(&ops, "SYSTEM", "0008", NULL, &why) == 1);
    }

    for (phase = 0; phase <= 1; ++phase) {
        for (fault = 1; fault <= 2; ++fault) {
            net6TestReset(&f);
            f.failPlace = phase ? 0 : fault;
            f.afterPlace = phase ? fault : 0;
            CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why));
            net6TestUnbound(&f);
            CHECK(!f.files[0] && !f.files[1] && !f.intentSize[0]);
        }
        for (fault = 1; fault <= 7; ++fault) {
            net6TestReset(&f);
            f.failFlush = fault;
            f.afterFlush = phase;
            if (fault == 7) {
                CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == -1);
                CHECK(!f.intentSize[0] && f.files[0] && f.files[1]);
                f.failFlush = f.flushes + 1;
                CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == -1);
                CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
                CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
            } else CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why));
            net6TestUnbound(&f);
            CHECK(!f.files[0] && !f.files[1] && !f.intentSize[0]);
        }
    }
}

static void net6RestartRecovery(void)
{
    Net6Test f;
    HcN6NetOps ops = net6TestOps(&f);
    const char *why;
    char digest[65];
    int kind, fault;
    for (kind = 0; kind < 3; ++kind) {
        int last = kind == 0 ? 2 : kind == 1 ? 6 : 11;
        for (fault = 1; fault <= last; ++fault) {
            net6TestReset(&f);
            net6TestDigest(&f.vendor, digest);
            f.stopOnFault = 1;
            if (kind == 0) f.afterPlace = fault;
            else if (kind == 1) f.failFlush = fault;
            else f.failWrite = fault;
            ops.identity = "Enum\\PCI\\VEN_1234\\original";
            CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) < 0);
            CHECK(f.intentSize[0] && f.stopped);
            f.stopped = f.failFlush = f.failWrite = f.afterPlace = 0;
            ops.identity = "Enum\\PCI\\VEN_1234\\different";
            CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) < 0);
            CHECK(f.intentSize[0]);
            ops.identity = "Enum\\PCI\\VEN_1234\\original";
            if (kind == 2 && fault == 11) {
                HcValue beforeCrash = f.values[HC_N6_DRIVER];
                hcN6SetString(&f.values[HC_N6_DRIVER], "foreign.sys");
                CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) < 0);
                CHECK(f.files[0] && f.files[1]);
                f.values[HC_N6_DRIVER] = beforeCrash;
            }
            CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
            CHECK(!f.intentSize[0] && f.files[0] && f.files[1]);
            CHECK(!f.values[HC_N6_SAVED_DRIVER].present &&
                hcSame((const char *)f.values[HC_N6_SAVED_VXDS].data, "vendor.sys"));
            CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
            net6TestUnbound(&f);
            CHECK(!f.files[0] && !f.files[1]);
        }
    }
}

static void net6PendingOwner(void)
{
    Net6Test f;
    HcN6NetOps ops = net6TestOps(&f);
    HcValue pending;
    char paths[HC_N6_FILES][HC_PATH_CAP];
    const char *why;
    net6TestReset(&f);
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) == 1);
    f.active = 1;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0008", "vendor.sys", &why) == 1);
    pending = f.second[HC_N6_CLEANUP];
    memset(f.second, 0, sizeof(f.second));
    /* Approximate the registry adapter's separate pending ownership root. */
    f.second[HC_N6_CLEANUP] = pending;
    f.pending = 8;
    f.active = 0;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
    CHECK(!f.files[0] && f.files[1] && f.files[2]);
    CHECK(hcN6Paths("SYSTEM", "vendor.sys", net6Stubs[1], paths));
    f.unreadable = 1;
    CHECK(!hcN6RemoveFiles(&ops, paths, &pending, "0008", 0));
    CHECK(f.files[1] && f.files[2]);
    f.unreadable = 0;
    f.failDelete = HC_N6_COMPANION_FILE + 1;
    CHECK(!hcN6RemoveFiles(&ops, paths, &pending, "0008", 0));
    CHECK(!f.files[2] && f.files[1]);
    /* The on-disk pending record still has mask 03h. The now absent stub
     * must also be accepted on the next restart. */
    pending = f.second[HC_N6_CLEANUP];
    f.failDelete = 0;
    CHECK(hcN6RemoveFiles(&ops, paths, &pending, "0008", 0));
    CHECK(!f.files[1] && !f.files[2]);
}

/* The Net values desktop.nsi's 9x removal scan (CheckNdis9xRemoval)
 * refuses on while any is present, besides a NTMPDriver or DeviceVxDs
 * naming the private stub or the template. */
static const char *const net6DesktopMarkers[] = {
    "WkNdis51Image", "WkNdis6Image", "WkNdis6Companion", "WkNdis6Cleanup",
    "WkNdis6Intent", "WkNdis6OriginalDriver", "WkNdis6OriginalVxDs"
};

static int net6DesktopRefuses(const Net6Test *f, const char *stub)
{
    unsigned i, j;
    for (i = 0; i < sizeof(net6DesktopMarkers) / sizeof(net6DesktopMarkers[0]); ++i) {
        const char *name = net6DesktopMarkers[i];
        int known = 0;
        if (!strcmp(name, "WkNdis51Image")) {
            if (f->conflict) return 1;
            continue;
        }
        if (!strcmp(name, "WkNdis6Intent")) {
            if (f->intentSize[0]) return 1;
            continue;
        }
        for (j = 0; j < HC_N6_VALUES; ++j)
            if (!strcmp(name, hcN6Values[j])) {
                known = 1;
                if (f->values[j].present) return 1;
            }
        /* A renamed value would leave the uninstaller's scan blind to it. */
        CHECK(known);
    }
    for (i = HC_N6_DRIVER; i <= HC_N6_VXDS; ++i) {
        const char *leaf = hcNetImage(&f->values[i]);
        if (leaf && (hcSame(leaf, stub) || hcSame(leaf, "WKN6R.SYS"))) return 1;
    }
    return 0;
}

/* What the kit's uninstaller sees after each documented release path. */
static void net6UninstallerView(void)
{
    Net6Test f;
    HcN6NetOps ops = net6TestOps(&f);
    const char *why;
    net6TestReset(&f);
    CHECK(!net6DesktopRefuses(&f, "WK6R0007.SYS"));
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) == 1);
    CHECK(net6DesktopRefuses(&f, "WK6R0007.SYS"));
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
    CHECK(!net6DesktopRefuses(&f, "WK6R0007.SYS"));
    CHECK(!f.files[HC_N6_STUB_FILE] && !f.files[HC_N6_COMPANION_FILE]);

    /* Release exit 4: the bindings are back but a file stayed, and the
     * cleanup record keeps the uninstaller out until a retry finishes. */
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) == 1);
    f.failDelete = HC_N6_COMPANION_FILE + 1;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == -1);
    CHECK(f.values[HC_N6_CLEANUP].present && net6DesktopRefuses(&f, "WK6R0007.SYS"));
    CHECK(strstr(why, "retry ndis6 release") != NULL);
    f.failDelete = 0;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
    CHECK(!net6DesktopRefuses(&f, "WK6R0007.SYS"));

    /* A pending removal of the number refuses release, changing nothing,
     * until it is settled (HOSTCTL ndis6 release settles it first). */
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) == 1);
    f.pending = 7;
    f.writes = 0;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 0 && !f.writes);
    CHECK(strstr(why, "pending removal") != NULL);
    f.pending = 0;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
    CHECK(!net6DesktopRefuses(&f, "WK6R0007.SYS"));
}

static void net6JournalStates(void)
{
    Net6Test f;
    HcN6NetOps ops = net6TestOps(&f);
    HcValue before[HC_N6_VALUES], after[HC_N6_VALUES];
    char staged[HC_N6_FILES][HC_PATH_CAP] = {"SYSTEM\\STR0001.TMP", "SYSTEM\\STR0002.TMP"};
    const char *why;
    char digest[65];
    int alias, writes;
    unsigned i;

    /* Restart with only the first commit-order value written. Exercise
     * both the early journal and one with the companion alias filled in. */
    for (alias = 0; alias <= 1; ++alias) {
        net6TestReset(&f);
        f.values[HC_N6_DRIVER] = f.values[HC_N6_VXDS];
        memcpy(before, f.values, sizeof(before));
        CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) == 1);
        memcpy(after, f.values, sizeof(after));
        after[HC_N6_COMPANION].present = alias;
        CHECK(hcN6IntentSave(&ops, "0007", 0, staged, before, after));
        memcpy(f.values, before, sizeof(before));
        f.values[HC_N6_CLEANUP] = after[HC_N6_CLEANUP];
        f.values[HC_N6_SAVED_DRIVER] = after[HC_N6_SAVED_DRIVER];
        writes = f.writes;
        CHECK(hcN6Recover(&ops, "SYSTEM", "0008", net6Stubs[1], f.values, 0) == -1);
        CHECK(f.intentSize[0] && f.writes == writes && f.files[0] && f.files[1]);
        CHECK(hcN6Recover(&ops, "SYSTEM", "0007", net6Stubs[0], f.values, 0) == 1);
        CHECK(!f.intentSize[0] && !f.files[0] && !f.files[1]);
        CHECK(hcN6ReadValues(&ops, f.values));
        for (i = 0; i < HC_N6_VALUES; ++i) CHECK(hcN6Equal(&f.values[i], &before[i]));
    }

    net6TestReset(&f);
    memcpy(before, f.values, sizeof(before));
    net6TestDigest(&f.vendor, digest);
    f.failIntentClear = 1;
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == -1);
    CHECK(f.intentSize[0] && f.files[0] && f.files[1]);
    CHECK(hcN6LiveBinding(f.values, net6Stubs[0], "vendor.sys"));
    writes = f.writes;
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == -1);
    CHECK(f.intentSize[0] && f.writes == writes);
    f.failIntentClear = 0;
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
    CHECK(!f.intentSize[0] && f.writes == writes && strstr(why, "already adopted"));

    /* A fully written journal without an alias still finalizes. */
    f.values[HC_N6_COMPANION].present = 0;
    CHECK(hcN6IntentSave(&ops, "0007", 0, staged, before, f.values));
    ops.dosName = net6TestDosTooLong;
    CHECK(hcN6Recover(&ops, "SYSTEM", "0007", net6Stubs[0], f.values, 0) == 1);
    CHECK(!f.intentSize[0] && f.writes == writes && f.files[0] && f.files[1]);
    free(f.files[0]);
    free(f.files[1]);
}

static void net6ReviewRegressions(void)
{
    Net6Test f;
    HcN6NetOps ops = net6TestOps(&f), incomplete = ops;
    const char *why;
    unsigned char data[HC_N6_PENDING_CAP];
    static const char identity[] = "Enum\\PCI\\VEN_1234\\1";
    char decoded[sizeof(identity)], tooLong[257], dos[13], digest[65];
    HcValue record, pending;
    unsigned len;
    unsigned char *foreign;

    net6TestReset(&f);
    incomplete.pending = NULL;
    CHECK(!HcNdis6Net(&incomplete, "SYSTEM", "0007", "vendor.sys", &why));
    incomplete = ops;
    incomplete.intent = NULL;
    CHECK(!HcNdis6Net(&incomplete, "SYSTEM", "0007", "vendor.sys", &why));
    incomplete = ops;
    incomplete.owners = NULL;
    CHECK(!HcNdis6Net(&incomplete, "SYSTEM", "0007", "vendor.sys", &why));
    CHECK(!HcNdis6Net(&ops, "SYSTEM", NULL, "vendor.sys", &why));
    CHECK(!hcN6Instance("000") && !hcN6Instance("00070") && hcN6Instance("0007"));
    f.pending = -1;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) == -1);
    CHECK(!f.reads && !f.writes);
    f.pending = 0;
    f.vendor.size = 63;
    net6TestDigest(&f.vendor, digest);
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why));
    CHECK(strstr(why, "must be an x86 PE") && !f.writes);
    ops.dosName = net6TestDosUnterminated;
    CHECK(!hcN6DosName(&ops, net6TestPaths[HC_N6_COMPANION_FILE], dos, sizeof(dos)));
    ops.dosName = net6TestDos;

    memset(tooLong, 'x', sizeof(tooLong) - 1);
    tooLong[sizeof(tooLong) - 1] = 0;
    CHECK(!hcN6Record(&record, tooLong));
    CHECK(hcN6Record(&record, "vendor.sys"));
    record.data[0] = 3;
    memcpy(data, identity, sizeof(identity));
    memcpy(data + sizeof(identity), record.data, record.size);
    len = sizeof(identity) + (unsigned)record.size;
    memset(&pending, 0xa5, sizeof(pending));
    CHECK(!hcN6PendingDecode(data, len, &pending, decoded, sizeof(decoded) - 1));
    CHECK(!hcN6PendingDecode(data, sizeof(identity), &pending, NULL, 0));
    CHECK(!hcN6PendingDecode(data, sizeof(data), &pending, NULL, 0));
    CHECK(hcN6PendingDecode(data, len, &pending, decoded, sizeof(decoded)));
    CHECK(!pending.largeData && hcN6Equal(&pending, &record) && !strcmp(decoded, identity));
    pending.present = 0;
    CHECK(!hcN6ValidRecord(&pending));
    CHECK(hcN6PendingOwner(&pending, &record, 0) == -1);
    pending = record;
    pending.size = 0;
    CHECK(!hcN6ValidRecord(&pending));
    pending = record;
    pending.data[pending.size - 1] = 'X';
    CHECK(!hcN6ValidRecord(&pending));

    /* An identical destination appeared after the name check. A crash
     * before clearing the speculative mask must leave it alone. */
    net6TestReset(&f);
    f.lateCollision = HC_N6_STUB_FILE + 1;
    f.stopOnFault = 1;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) == -1);
    CHECK(f.intentSize[0] && f.files[0] && f.files[1] && f.files[NET6_TEST_STAGE]);
    foreign = f.files[0];
    f.stopped = 0;
    f.reads = 0;
    f.failRead = HC_N6_VALUES + 1;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == -1);
    CHECK(strstr(why, "reread") != NULL);
    CHECK(f.files[0] == foreign && !f.files[1] && !f.files[NET6_TEST_STAGE] && !f.intentSize[0]);
    net6TestUnbound(&f);
    free(f.files[0]);
}

static void net6IntentCapacity(void)
{
    Net6Test f;
    HcN6NetOps ops = net6TestOps(&f);
    HcValue after[HC_N6_VALUES] = {{0}}, decoded[2 * HC_N6_VALUES];
    char leaf[256], identity[HC_N6_IDENTITY_CAP];
    char paths[HC_N6_FILES][HC_PATH_CAP] = {"SYSTEM\\STR0001.TMP", "SYSTEM\\STR0002.TMP"};
    const char *staged[HC_N6_FILES] = {"", ""};
    unsigned prefix = 7 + sizeof(identity), stages = 2 * sizeof("STR0001.TMP"), size;

    net6TestReset(&f);
    memset(leaf, 'a', sizeof(leaf) - sizeof(".sys"));
    strcpy(leaf + sizeof(leaf) - sizeof(".sys"), ".sys");
    memset(identity, 'x', sizeof(identity) - 1);
    identity[sizeof(identity) - 1] = 0;
    ops.identity = identity;
    hcN6SetString(&f.values[HC_N6_DRIVER], leaf);
    f.values[HC_N6_VXDS] = f.values[HC_N6_DRIVER];
    f.values[HC_N6_GUID].present = 1;
    f.values[HC_N6_GUID].type = 3;
    f.values[HC_N6_GUID].size = HC_VALUE_CAP;
    after[HC_N6_SAVED_DRIVER] = f.values[HC_N6_DRIVER];
    after[HC_N6_SAVED_VXDS] = f.values[HC_N6_VXDS];
    after[HC_N6_IMAGE] = f.values[HC_N6_DRIVER];
    after[HC_N6_GUID] = f.values[HC_N6_GUID];
    hcN6SetString(&after[HC_N6_DEVICE], identity);
    CHECK(hcN6Record(&after[HC_N6_CLEANUP], leaf));
    after[HC_N6_CLEANUP].data[0] = 3;
    CHECK(hcN6IntentSave(&ops, "0007", 0, paths, f.values, after));
    size = f.intentSize[0];
    CHECK(size > 4096);
    if (size < prefix + stages) return;
    CHECK(hcN6IntentDecode(f.intents[0], size, "0007", identity, decoded, staged));
    CHECK(!strcmp(staged[0], "STR0001.TMP") && !strcmp(staged[1], "STR0002.TMP"));
    CHECK(hcN6Equal(&after[HC_N6_CLEANUP], &decoded[HC_N6_VALUES + HC_N6_CLEANUP]));
    CHECK(!hcN6IntentDecode(f.intents[0], 7, "0007", identity, decoded, staged));
    CHECK(!hcN6IntentDecode(f.intents[0], size, "000", identity, decoded, staged));
    CHECK(!hcN6IntentDecode(f.intents[0], size, "00070", identity, decoded, staged));
    CHECK(!hcN6IntentDecode(f.intents[0], size, "0008", identity, decoded, staged));

    /* Existing records do not carry the two staging names. */
    f.intents[0][0] = 1;
    memmove(f.intents[0] + prefix, f.intents[0] + prefix + stages, size - prefix - stages);
    CHECK(hcN6IntentDecode(f.intents[0], size - stages, "0007", identity, decoded, staged));
    CHECK(!*staged[0] && !*staged[1]);
}

/* Record 0148: each scheme takes only its own image class, the NDIS 5
 * scheme writes WKN51R.SYS's values with its template and the companion of
 * the system's form, and the two schemes' stubs and package values differ. */
static void net6Schemes(void)
{
    Net6Test f;
    HcN6NetOps ops;
    const char *why;
    char digest[65];
    unsigned char *expected;
    unsigned long size;
    int me;
    const HcN6Scheme *six = &hcN6Schemes[HC_N6_SCHEME_NDIS6], *five = &hcN6Schemes[HC_N6_SCHEME_NDIS5];

    CHECK(!strcmp(five->values[HC_N6_IMAGE], "WkNdis51Image") &&
          !strcmp(five->values[HC_N6_COMPANION], "WkNdis51Companion") &&
          !strcmp(five->values[HC_N6_SAVED_DRIVER], "WkNdis51OriginalDriver") &&
          !strcmp(five->values[HC_N6_SAVED_VXDS], "WkNdis51OriginalVxDs"));
    CHECK(strcmp(five->values[HC_N6_DEVICE], six->values[HC_N6_DEVICE]) &&
          strcmp(five->values[HC_N6_CLEANUP], six->values[HC_N6_CLEANUP]) &&
          strcmp(five->intent, six->intent) && strcmp(five->pending, six->pending));
    CHECK(!strcmp(five->values[HC_N6_GUID], six->values[HC_N6_GUID]));
    CHECK(hcN6Listed("WkNdis51Cleanup", six->conflicts) && hcN6Listed("WkNdis6Cleanup", five->conflicts));

    /* The NDIS 6 scheme refuses an NDIS 5 image, and the reverse. */
    net6TestKind(five);
    net6TestReset(&f);
    net6TestKind(six);
    ops = net6TestOps(&f);
    ops.identity = "Enum\\PCI\\VEN_1234\\1";
    net6TestDigest(&f.vendor, digest);
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f.writes);
    CHECK(strstr(why, "NDIS 6 imports") != NULL);
    net6TestReset(&f);
    net6TestKind(five);
    ops = net6TestOps(&f);
    CHECK(!HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) && !f.writes);
    CHECK(strstr(why, "NDIS 5 imports") != NULL);

    for (me = 0; me <= 1; ++me) {
        net6TestReset(&f);
        ops = net6TestOps(&f);
        ops.me = me;
        ops.identity = "Enum\\PCI\\VEN_10EC&DEV_8168\\1";
        net6TestDigest(&f.vendor, digest);
        CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
        CHECK(!strcmp((const char *)f.values[HC_N6_DRIVER].data, "WK510007.SYS") &&
              !strcmp((const char *)f.values[HC_N6_VXDS].data, "WK510007.SYS"));
        CHECK(f.files[HC_N6_STUB_FILE] && f.sizes[HC_N6_STUB_FILE] == f.stubImage.size &&
              !memcmp(f.files[HC_N6_STUB_FILE], f.stubImage.bytes, f.stubImage.size));
        expected = HcNdis5Companion(f.vendor.bytes, f.vendor.size, "vendor.sys.W51.SYS", me, &size, &why);
        CHECK(expected && f.files[HC_N6_COMPANION_FILE] && f.sizes[HC_N6_COMPANION_FILE] == size &&
              !memcmp(f.files[HC_N6_COMPANION_FILE], expected, size));
        free(expected);
        CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
        net6TestUnbound(&f);
        CHECK(!f.files[0] && !f.files[1]);
    }
    net6TestKind(six);
}

/* hcN6InfMatches: Me's selected node names the INF\OTHER copy; 98 SE's
 * names the source folder while InfPath names the copy's 8.3 leaf. */
typedef struct {
    const char *copy;       /* the path whose bytes equal the selected INF */
    char seen[4][HC_PATH_CAP];
    int calls;
} Net6InfFiles;

static int net6InfSame(void *context, const char *a, const char *b)
{
    Net6InfFiles *files = (Net6InfFiles *)context;
    if (files->calls < 4) strcpy(files->seen[files->calls], a);
    ++files->calls;
    return files->copy && hcSame(a, files->copy) && hcSame(b, "C:\\T2UBCV\\NETRTWLANU.INF");
}

/* T2UB on 98 SE: under DI_NOVCP the copy queue places SYSTEM\vendor.sys
 * only after NDI_INSTALL returns (t2ubwiki-98se-7 left RTWLANU.001). The
 * hook then reads the copy beside the selected INF under the package
 * SHA-256; nothing else changes. */
static void net6QueuedImage(void)
{
    Net6Test f, placed;
    HcN6NetOps ops = net6TestOps(&f), ref = net6TestOps(&placed);
    const char *why;
    char digest[65], out[HC_PATH_CAP];
    unsigned i;

    CHECK(hcN6PackageImage("C:\\T2UBCV\\NETRTWLANU.INF", "rtwlanu.sys", out) &&
          !strcmp(out, "C:\\T2UBCV\\rtwlanu.sys"));
    CHECK(hcN6PackageImage("C:\\NET.INF", "a.sys", out) && !strcmp(out, "C:\\a.sys"));
    CHECK(!hcN6PackageImage("NET.INF", "a.sys", out));
    CHECK(!hcN6PackageImage("C:NET.INF", "a.sys", out));
    CHECK(!hcN6PackageImage("C:\\T2UBCV\\", "a.sys", out));
    CHECK(!hcN6PackageImage("C:\\T2UBCV\\NET.INF", "X\\a.sys", out));
    CHECK(!hcN6PackageImage("C:\\T2UBCV\\NET.INF", "", out));
    CHECK(!hcN6PackageImage(NULL, "a.sys", out));

    net6TestReset(&placed);
    net6TestDigest(&placed.vendor, digest);
    ref.identity = "Enum\\USB\\VID_0BDA&PID_C820&MI_02\\1";
    CHECK(HcNdis6NetAdopt(&ref, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);

    net6TestReset(&f);
    f.queued = 1;
    ops.identity = ref.identity;
    /* No package copy: refused as before, nothing written. */
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f.writes);
    CHECK(!strcmp(why, "cannot read the installed vendor SYS in SYSTEM"));
    /* A package copy of another leaf is not consulted. */
    ops.package = "DIST\\other.sys";
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f.writes);
    /* A package copy whose bytes differ from the pinned digest: refused. */
    ops.package = "DIST\\vendor.sys";
    f.explicitVendor.bytes[0x700] ^= 1;
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f.writes);
    CHECK(!strcmp(why, "installed vendor SYS differs from the package SHA-256"));
    f.explicitVendor.bytes[0x700] ^= 1;
    /* A manual adoption has no pinned digest and never falls back. */
    CHECK(!HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) && !f.writes);
    /* The pinned package copy adopts exactly as the placed image does. */
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
    for (i = 0; i < HC_N6_VALUES; ++i)
        if (i != HC_N6_GUID) CHECK(hcN6Equal(&f.values[i], &placed.values[i]));
    for (i = 0; i < HC_N6_FILES; ++i)
        CHECK(f.files[i] && placed.files[i] && f.sizes[i] == placed.sizes[i] &&
              !memcmp(f.files[i], placed.files[i], f.sizes[i]));
    /* Once the queue has placed the image, the repeat reads it in SYSTEM. */
    f.queued = 0;
    ops.package = NULL;
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
    ops.identity = NULL;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
    net6TestUnbound(&f);

    /* An installed image that differs is refused even with a good package copy. */
    net6TestReset(&f);
    ops.identity = ref.identity;
    ops.package = "DIST\\vendor.sys";
    f.vendor.bytes[0x700] ^= 1;
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f.writes);
}

/* SETUPX rolled the install back after the hook's commit (98 SE, a
 * cancelled wizard: the NULL driver with FAILEDINSTALL deletes the Net
 * key and leaves WK6RNNNN.SYS and the companion). Simulate the deleted
 * key and the fresh one Windows writes on the retry. */
static void net6TestRolledBack(Net6Test *f)
{
    int i;
    for (i = 0; i < HC_N6_VALUES; ++i) memset(&f->values[i], 0, sizeof(HcValue));
    hcN6SetString(&f->values[HC_N6_VXDS], "vendor.sys");
    f->writes = f->flushes = 0;
    f->records = f->maskCount = 0;
    f->cleanupMask = 0;
}

static void net6RolledBackLeftovers(void)
{
    Net6Test f;
    HcN6NetOps ops = net6TestOps(&f);
    const char *why;
    char digest[65];
    unsigned char *stub, *companion;
    unsigned long stubSize;
    int which;

    /* Both leftovers: the retry reclaims them and adopts as the first time. */
    net6TestReset(&f);
    net6TestDigest(&f.vendor, digest);
    ops.identity = "Enum\\PCI\\VEN_8086&DEV_4229\\BUS_00&DEV_06&FUNC_00";
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
    CHECK(f.files[0] && f.files[1] && !f.intentSize[0]);
    net6TestRolledBack(&f);
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
    CHECK(!strcmp(why, "adopted; original Net binding saved"));
    CHECK(!strcmp((const char *)f.values[HC_N6_VXDS].data, net6Stubs[0]));
    CHECK(f.values[HC_N6_CLEANUP].present && f.values[HC_N6_CLEANUP].data[0] == HC_N6_ALL_FILES);
    CHECK(f.files[0] && f.files[1] && !f.intentSize[0]);
    CHECK(f.files[0] && f.sizes[0] == f.stubImage.size && !memcmp(f.files[0], f.stubImage.bytes, f.sizes[0]));
    CHECK(f.files[1] && HcCompanionMatches(f.vendor.bytes, f.vendor.size, f.files[1], f.sizes[1]) ==
          HC_COMPANION_MATCH);
    /* Release removes both: the reclaimed companion has no other owner. */
    ops.identity = NULL;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
    CHECK(!f.files[0] && !f.files[1]);
    net6TestUnbound(&f);

    /* Either leftover alone is reclaimed too. */
    for (which = 0; which < HC_N6_FILES; ++which) {
        net6TestReset(&f);
        ops.identity = "Enum\\PCI\\VEN_8086&DEV_4229\\BUS_00&DEV_06&FUNC_00";
        CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
        free(f.files[which]);
        f.files[which] = NULL;
        net6TestRolledBack(&f);
        CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
        CHECK(f.files[0] && f.files[1] && f.values[HC_N6_CLEANUP].present);
        ops.identity = NULL;
        CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
        CHECK(!f.files[0] && !f.files[1]);
    }

    /* A manual adoption reclaims them the same way (the documented repair). */
    net6TestReset(&f);
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) == 1);
    net6TestRolledBack(&f);
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", "vendor.sys", &why) == 1);
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
    CHECK(!f.files[0] && !f.files[1]);

    /* A stub-named file that is not the template stays and refuses. */
    net6TestReset(&f);
    ops.identity = "Enum\\PCI\\VEN_8086&DEV_4229\\BUS_00&DEV_06&FUNC_00";
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
    net6TestRolledBack(&f);
    f.files[0][0] ^= 1;
    stub = f.files[0];
    stubSize = f.sizes[0];
    companion = f.files[1];
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f.writes);
    CHECK(!strcmp(why, "a private stub name is already in use by a file other than the current template"));
    CHECK(f.files[0] == stub && f.sizes[0] == stubSize && f.files[1] == companion);
    f.files[0][0] ^= 1;

    /* The stub is set aside only under the exclusive handle's verdict:
     * an open that fails, or bytes that change before it, refuse with
     * the file in place and nothing written. */
    for (which = 1; which <= 2; ++which) {
        f.retireFault = which;
        CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f.writes);
        CHECK(!strcmp(why, "the leftover private stub changed or could not be set aside"));
        CHECK(f.files[0] == stub && f.files[1] == companion && !f.files[NET6_TEST_STAGE]);
        if (which == 2) f.files[0][0] ^= 1;
    }
    /* A read-only stub refuses: release could never delete it. */
    f.retireFault = 6;
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f.writes);
    CHECK(f.files[0] == stub && f.files[1] == companion && !f.files[NET6_TEST_STAGE]);
    /* A file swapped in between the rename and the second compare goes
     * back under the stub name and refuses. */
    f.retireFault = 3;
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f.writes);
    CHECK(!strcmp(why, "the leftover private stub changed or could not be set aside"));
    CHECK(f.files[0] == stub && f.files[1] == companion && !f.files[NET6_TEST_STAGE]);
    f.files[0][0] ^= 1;
    /* If it cannot go back, the staged file is kept, never deleted. */
    f.retireFault = 4;
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == -1 && !f.writes);
    CHECK(!f.files[0] && f.files[NET6_TEST_STAGE] == stub && f.files[1] == companion);
    f.retireFault = 0;
    stub[0] ^= 1;
    f.files[0] = stub;
    f.files[NET6_TEST_STAGE] = NULL;
    /* A failure after the stub is set aside but before the intent (here
     * the companion cannot be staged) puts it back under its name. */
    f.files[1] = NULL;
    f.files[NET6_TEST_STAGE + HC_N6_COMPANION_FILE] = companion;
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f.writes);
    CHECK(!strcmp(why, "cannot stage the private companion or stub"));
    CHECK(f.files[0] == stub && !f.files[NET6_TEST_STAGE] && !f.files[1]);
    f.files[1] = companion;
    f.files[NET6_TEST_STAGE + HC_N6_COMPANION_FILE] = NULL;

    /* A companion whose bytes differ stays and refuses; the stub is untouched. */
    f.files[1][f.sizes[1] - 1] ^= 1;
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f.writes);
    CHECK(!strcmp(why, "existing companion is foreign, unreadable or has conflicting owners"));
    CHECK(f.files[0] == stub && f.files[1] == companion);
    f.files[1][f.sizes[1] - 1] ^= 1;

    /* Owners that cannot be read, or a pending removal, refuse first. */
    f.unreadable = 1;
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f.writes);
    CHECK(f.files[0] == stub && f.files[1] == companion);
    f.unreadable = 0;
    f.pending = 7;
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f.writes);
    CHECK(f.files[0] == stub && f.files[1] == companion);
    f.pending = 0;

    /* A failure after the reclaim keeps the companion (borrowed) and
     * restores the plain binding; the retry then adopts. */
    f.failWrite = 3;
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why));
    net6TestUnbound(&f);
    CHECK(f.files[1] == companion && !f.values[HC_N6_CLEANUP].present && !f.intentSize[0]);
    f.failWrite = 0;
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
    CHECK(f.files[0] && f.files[1] == companion);
    ops.identity = NULL;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
    CHECK(!f.files[0] && !f.files[1]);
}

/* Adopt 0007, then roll the install back as SETUPX does, leaving both files. */
static void net6TestLeftovers(Net6Test *f, HcN6NetOps *ops, const char *digest, HcValue *record)
{
    const char *why;
    net6TestReset(f);
    ops->identity = "Enum\\PCI\\VEN_8086&DEV_4229\\BUS_00&DEV_06&FUNC_00";
    CHECK(HcNdis6NetAdopt(ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
    *record = f->values[HC_N6_CLEANUP];
    net6TestRolledBack(f);
}

/* Refused with both leftovers, and nothing written, under the same names. */
static void net6TestKeptLeftovers(Net6Test *f, const HcN6NetOps *ops, const char *digest, const char *expected)
{
    const char *why;
    unsigned char *stub = f->files[0], *companion = f->files[1];
    CHECK(!HcNdis6NetAdopt(ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f->writes);
    CHECK(!expected || !strcmp(why, expected));
    CHECK(f->files[0] == stub && f->files[1] == companion && !f->files[NET6_TEST_STAGE]);
}

/* A leftover is reclaimed only when nothing references it: no pending
 * removal or delete-phase record of another instance, and no Net key,
 * managed or not, naming it by leaf or DOS alias in any value a loader
 * opens files through. Release never deletes a file such a key names. */
static void net6ReclaimReferences(void)
{
    static const char companionNamed[] = "a Net key still names the leftover companion";
    static const char stubNamed[] = "a Net key still names the leftover private stub";
    Net6Test f;
    HcN6NetOps ops = net6TestOps(&f);
    HcValue record, text;
    const char *why, *leaves[2];
    char digest[65], path[64];

    net6TestReset(&f);
    net6TestDigest(&f.vendor, digest);

    /* The value parser: entries, paths, image suffixes and types. */
    leaves[0] = "WK6R0007.SYS";
    leaves[1] = NULL;
    hcN6SetString(&text, "ndis.vxd, C:\\WINDOWS\\SYSTEM\\wk6r0007.sys");
    CHECK(hcN6ValueNames("DeviceVxDs", &text, leaves, 2) == 1);
    hcN6SetString(&text, "WK6R00070.SYS,WK6R0008.SYS");
    CHECK(hcN6ValueNames("DeviceVxDs", &text, leaves, 2) == 0);
    leaves[1] = "vendor.sys.W51.SYS";
    hcN6SetString(&text, "vendor.sys");
    CHECK(hcN6ValueNames("WkNdis6Image", &text, leaves, 2) == 1);
    CHECK(hcN6ValueNames("NTMPDriver", &text, leaves, 2) == 0);
    text.type = 3;
    CHECK(hcN6ValueNames("NTMPDriver", &text, leaves, 2) == -1);
    text.present = 0;
    CHECK(hcN6ValueNames("NTMPDriver", &text, leaves, 2) == 0);
    hcN6SetString(&text, "");
    CHECK(hcN6ValueNames("NTMPDriver", &text, leaves, 2) == 0);
    text.size = 0;
    CHECK(hcN6ValueNames("NTMPDriver", &text, leaves, 2) == 0);
    text.size = 2;
    CHECK(hcN6ValueNames("NTMPDriver", &text, leaves, 2) == -1);

    /* The production list holds every file value of both schemes. */
    {
        static const int fileValues[] = {HC_N6_DRIVER, HC_N6_VXDS, HC_N6_SAVED_DRIVER,
            HC_N6_SAVED_VXDS, HC_N6_IMAGE, HC_N6_COMPANION};
        unsigned k, v, j;
        for (k = 0; k < HC_N6_SCHEMES; ++k)
            for (v = 0; v < sizeof(fileValues) / sizeof(fileValues[0]); ++v) {
                for (j = 0; hcN6FileValues[j]; ++j)
                    if (!strcmp(hcN6FileValues[j], hcN6Schemes[k].values[fileValues[v]])) break;
                CHECK(hcN6FileValues[j] != NULL);
            }
    }

    /* Medium 1: another instance's pending removal still references the
     * companion. Sharing mode alone answers 0 for it. */
    net6TestLeftovers(&f, &ops, digest, &record);
    f.second[HC_N6_CLEANUP] = record;
    f.pending = 8;
    CHECK(net6TestOwners(&f, "0007", &record, "VENDOR~1.SYS", 1) == 0);
    net6TestKeptLeftovers(&f, &ops, digest, "existing companion is foreign, unreadable or has conflicting owners");
    f.pending = 0;
    /* ... or its delete-phase record does (its image already cleared). */
    record.data[0] = HC_N6_COMPANION_BIT;
    f.second[HC_N6_CLEANUP] = record;
    CHECK(net6TestOwners(&f, "0007", &f.second[HC_N6_CLEANUP], "VENDOR~1.SYS", 1) == 0);
    net6TestKeptLeftovers(&f, &ops, digest, "existing companion is foreign, unreadable or has conflicting owners");
    memset(&f.second[HC_N6_CLEANUP], 0, sizeof(HcValue));
    /* With neither, the leftovers are reclaimed. */
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);

    /* Medium 2: an unmanaged Net key names the stub, by NTMPDriver or in a
     * DeviceVxDs list; Medium 3: one names the companion by its explicit
     * alias, its image or a path. Each refuses with the files kept. */
    net6TestLeftovers(&f, &ops, digest, &record);
    f.foreignName = "NTMPDriver";
    hcN6SetString(&f.foreign, net6Stubs[0]);
    net6TestKeptLeftovers(&f, &ops, digest, stubNamed);
    f.foreignName = "DeviceVxDs";
    sprintf(path, "ndis.vxd,%s", net6Stubs[0]);
    hcN6SetString(&f.foreign, path);
    net6TestKeptLeftovers(&f, &ops, digest, stubNamed);
    f.foreignName = net6Kind->values[HC_N6_COMPANION];
    hcN6SetString(&f.foreign, "VENDOR~1.SYS");
    net6TestKeptLeftovers(&f, &ops, digest, companionNamed);
    f.foreignName = net6Kind->values[HC_N6_IMAGE];
    hcN6SetString(&f.foreign, "vendor.sys");
    net6TestKeptLeftovers(&f, &ops, digest, companionNamed);
    f.foreignName = "NTMPDriver";
    hcN6SetString(&f.foreign, "C:\\WINDOWS\\SYSTEM\\VENDOR.SYS.W51.SYS");
    net6TestKeptLeftovers(&f, &ops, digest, companionNamed);
    /* A key that cannot be read, or a value that is not a string, refuses. */
    f.foreignName = NULL;
    f.namedUnreadable = 1;
    net6TestKeptLeftovers(&f, &ops, digest, companionNamed);
    f.namedUnreadable = 0;
    f.foreignName = "DeviceVxDs";
    f.foreign.type = 3;
    net6TestKeptLeftovers(&f, &ops, digest, companionNamed);
    /* A well-formed empty binding names nothing. */
    hcN6SetString(&f.foreign, "");
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
    ops.identity = NULL;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
    CHECK(!f.files[0] && !f.files[1]);
    net6TestLeftovers(&f, &ops, digest, &record);
    f.foreignName = "DeviceVxDs";
    /* Another adapter on the same vendor SYS names neither file. */
    hcN6SetString(&f.foreign, "vendor.sys");
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == 1);
    CHECK(f.files[0] && f.files[1] && f.values[HC_N6_CLEANUP].present);
    f.foreignName = NULL;

    /* Release keeps a stub another key names and reports the retry; the
     * retry finishes once the reference is gone. */
    ops.identity = NULL;
    f.foreignName = "NTMPDriver";
    hcN6SetString(&f.foreign, net6Stubs[0]);
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == -1);
    CHECK(!strcmp(why, "original Net binding restored; retry ndis6 release to finish file cleanup"));
    CHECK(f.files[0] && f.files[1]);
    /* ... and a companion another key names by its alias. */
    f.foreignName = net6Kind->values[HC_N6_COMPANION];
    hcN6SetString(&f.foreign, "VENDOR~1.SYS");
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == -1);
    CHECK(!f.files[0] && f.files[1]);
    /* A companion whose DOS alias cannot be read stays too: a key may
     * name it only by that alias. */
    f.foreignName = NULL;
    ops.dosName = net6TestDosTooLong;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == -1);
    CHECK(!f.files[0] && f.files[1]);
    ops.dosName = net6TestDos;
    CHECK(HcNdis6Net(&ops, "SYSTEM", "0007", NULL, &why) == 1);
    CHECK(!f.files[0] && !f.files[1]);
    net6TestUnbound(&f);

    /* A placed file that changed before the commit rolls the binding back
     * and is kept; the adoption reports recovery outstanding. */
    net6TestLeftovers(&f, &ops, digest, &record);
    f.corruptPlaced = HC_N6_STUB_FILE + 1;
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == -1);
    net6TestUnbound(&f);
    CHECK(f.files[0] && f.files[1]);
    f.corruptPlaced = 0;

    /* A stub set aside that can neither go back nor still holds the
     * template's bytes is kept and reported, never deleted. */
    net6TestLeftovers(&f, &ops, digest, &record);
    f.files[1] = NULL;      /* the companion is staged, and staging fails */
    f.files[NET6_TEST_STAGE + HC_N6_COMPANION_FILE] = malloc(1);
    f.failPlace = HC_N6_STUB_FILE + 1;
    f.retireFault = 5;
    CHECK(HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) == -1 && !f.writes);
    CHECK(!f.files[0] && f.files[NET6_TEST_STAGE]);
    /* If it still holds them, it is deleted: the template regenerates it. */
    net6TestLeftovers(&f, &ops, digest, &record);
    f.files[1] = NULL;
    f.files[NET6_TEST_STAGE + HC_N6_COMPANION_FILE] = malloc(1);
    f.failPlace = HC_N6_STUB_FILE + 1;
    CHECK(!HcNdis6NetAdopt(&ops, "SYSTEM", "0007", "vendor.sys", digest, &why) && !f.writes);
    CHECK(!f.files[0] && !f.files[NET6_TEST_STAGE]);
    f.failPlace = 0;
}

static void net6InfMatch(void)
{
    Net6InfFiles files;
    const char *selected = "C:\\T2UBCV\\NETRTWLANU.INF";

    /* The same leaf (Me, or an INF already in INF) needs no file read. */
    memset(&files, 0, sizeof(files));
    CHECK(hcN6InfMatches("C:\\WINDOWS\\INF\\OTHER\\MICROS~1.INF", "MICROS~1.INF", "C:\\WINDOWS",
                         net6InfSame, &files) == 1 && !files.calls);
    CHECK(hcN6InfMatches("C:\\WINDOWS\\INF\\RBSETUP.INF", "rbsetup.inf", NULL, NULL, NULL) == 1);

    /* 98 SE: the INF\OTHER copy with the selected bytes matches. */
    memset(&files, 0, sizeof(files));
    files.copy = "C:\\WINDOWS\\INF\\OTHER\\TP-LIN~1.INF";
    CHECK(hcN6InfMatches(selected, "TP-LIN~1.INF", "C:\\WINDOWS", net6InfSame, &files) == 1);
    CHECK(files.calls == 1 && !strcmp(files.seen[0], "C:\\WINDOWS\\INF\\OTHER\\TP-LIN~1.INF"));

    /* A Windows folder given with its slash; a same-named file in INF
     * itself is never consulted. */
    memset(&files, 0, sizeof(files));
    files.copy = "D:\\INF\\OTHER\\TP-LIN~1.INF";
    CHECK(hcN6InfMatches(selected, "TP-LIN~1.INF", "D:\\", net6InfSame, &files) == 1);
    CHECK(files.calls == 1 && !strcmp(files.seen[0], "D:\\INF\\OTHER\\TP-LIN~1.INF"));
    memset(&files, 0, sizeof(files));
    files.copy = "C:\\WINDOWS\\INF\\TP-LIN~1.INF";
    CHECK(!hcN6InfMatches(selected, "TP-LIN~1.INF", "C:\\WINDOWS", net6InfSame, &files) && files.calls == 1);

    /* Different bytes, a folder in InfPath, a bare selected leaf, no
     * Windows folder or no reader: no match. */
    memset(&files, 0, sizeof(files));
    CHECK(!hcN6InfMatches(selected, "TP-LIN~1.INF", "C:\\WINDOWS", net6InfSame, &files) && files.calls == 1);
    memset(&files, 0, sizeof(files));
    files.copy = "C:\\WINDOWS\\INF\\OTHER\\TP-LIN~1.INF";
    CHECK(!hcN6InfMatches(selected, "OTHER\\TP-LIN~1.INF", "C:\\WINDOWS", net6InfSame, &files) && !files.calls);
    CHECK(!hcN6InfMatches("NETRTWLANU.INF", "TP-LIN~1.INF", "C:\\WINDOWS", net6InfSame, &files) && !files.calls);
    CHECK(!hcN6InfMatches(selected, "TP-LIN~1.INF", "", net6InfSame, &files) && !files.calls);
    CHECK(!hcN6InfMatches(selected, "TP-LIN~1.INF", "C:\\WINDOWS", NULL, NULL));
    CHECK(!hcN6InfMatches(selected, "", "C:\\WINDOWS", net6InfSame, &files) && !files.calls);
    CHECK(!hcN6InfMatches(NULL, "TP-LIN~1.INF", "C:\\WINDOWS", net6InfSame, &files) && !files.calls);
    CHECK(!hcN6InfMatches("C:\\T2UBCV\\", "TP-LIN~1.INF", "C:\\WINDOWS", net6InfSame, &files) && !files.calls);
}
