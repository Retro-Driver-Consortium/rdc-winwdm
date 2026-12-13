/* The Win32 side of HOSTCTL ndis6 adopt, release and list with no Net
 * instance (Windows 98 SE/Me, Route B): the registry reads behind
 * hostctl_ndis6_scan.h, and the per-instance transactions of
 * hostctl_ndis6_win.h. Included by hostctl.c after ndis51TransactionTake.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "hostctl_ndis6_scan.h"

#ifndef HKEY_DYN_DATA
#define HKEY_DYN_DATA ((HKEY)0x80000006UL)
#endif
#ifndef HKEY_CURRENT_CONFIG
#define HKEY_CURRENT_CONFIG ((HKEY)0x80000005UL)
#endif

typedef struct {
    HKEY net, pending[HC_N6_SCHEMES];
    int split;                  /* the first pending index of the second scheme, -1 unknown */
    int pendingError;           /* a pending key exists but cannot be opened */
    char system[MAX_PATH];
} Ndis6Scan;

static int ndis6ScanNext(void *context, unsigned index, char *name, int capacity)
{
    Ndis6Scan *scan = (Ndis6Scan *)context;
    LONG rc;
    if (!scan->net) return 0;
    rc = RegEnumKey(scan->net, index, name, (DWORD)capacity);
    return rc == ERROR_SUCCESS ? 1 : rc == ERROR_NO_MORE_ITEMS ? 0 : -1;
}

static int ndis6ScanNextPending(void *context, unsigned index, char *name, int capacity)
{
    Ndis6Scan *scan = (Ndis6Scan *)context;
    if (scan->pendingError) return -1;
    for (;;) {
        int second = scan->split >= 0 && index >= (unsigned)scan->split;
        HKEY key = scan->pending[second];
        DWORD size = (DWORD)capacity;
        LONG rc = key ? RegEnumValue(key, second ? index - (unsigned)scan->split : index,
                                     name, &size, NULL, NULL, NULL, NULL) : ERROR_NO_MORE_ITEMS;
        if (rc == ERROR_SUCCESS || rc == ERROR_MORE_DATA) {
            if (rc == ERROR_MORE_DATA) name[0] = 0;
            return 1;
        }
        if (rc != ERROR_NO_MORE_ITEMS) return -1;
        if (second) return 0;
        scan->split = (int)index;
    }
}

/* The Enum key of the one devnode whose Driver value is Net\NNNN.
 * Returns how many name it (2 for more than one), or -1. */
static int ndis6ScanEnum(HKEY key, char *path, unsigned length, const char *expected,
                         char *found, unsigned depth)
{
    HcValue driver;
    HKEY child;
    DWORD index;
    char name[256];
    int count = 0;
    if (depth > 8) return -1;
    driver.present = adoptionQueryValue(key, "Driver", &driver, NULL);
    if (driver.present < 0) return -1;
    if (driver.present && driver.type == REG_SZ && hcString(&driver) &&
        hcSame((const char *)driver.data, expected)) {
        strcpy(found, path);
        ++count;
    }
    for (index = 0; ; ++index) {
        size_t n;
        int more;
        LONG rc = RegEnumKey(key, index, name, sizeof(name));
        if (rc == ERROR_NO_MORE_ITEMS) return count;
        if (rc != ERROR_SUCCESS) return -1;
        n = strlen(name);
        if (length + n + 2 > HC_N6_IDENTITY_CAP || RegOpenKey(key, name, &child) != ERROR_SUCCESS) return -1;
        path[length] = '\\';
        memcpy(path + length + 1, name, n + 1);
        more = ndis6ScanEnum(child, path, length + (unsigned)n + 1, expected, found, depth + 1);
        path[length] = 0;
        RegCloseKey(child);
        if (more < 0) return -1;
        count += more;
        if (count > 1) return 2;
    }
}

static int ndis6ScanFlagsOf(HKEY root, const char *path, const char *name, HcValue *value)
{
    HKEY key;
    LONG rc = RegOpenKey(root, path, &key);
    memset(value, 0, sizeof(*value));
    if (rc != ERROR_SUCCESS) return rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND ? 0 : -1;
    value->present = adoptionQueryValue(key, name, value, NULL);
    RegCloseKey(key);
    return value->present;
}

/* Configuration Manager's live devnodes (HKEY_DYN_DATA\Config Manager\Enum):
 * 1 the devnode's driver is loaded or started, 0 not listed or neither,
 * -1 cannot tell. */
static int ndis6ScanLoadedOf(const char *identity)
{
    HKEY root, node;
    HcValue value;
    DWORD index;
    char name[64];
    int result = 0, unsure = 0;
    if (RegOpenKey(HKEY_DYN_DATA, "Config Manager\\Enum", &root) != ERROR_SUCCESS) return -1;
    for (index = 0; ; ++index) {
        LONG rc = RegEnumKey(root, index, name, sizeof(name));
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS || RegOpenKey(root, name, &node) != ERROR_SUCCESS) { result = -1; break; }
        memset(&value, 0, sizeof(value));
        value.present = adoptionQueryValue(node, "HardWareKey", &value, NULL);
        /* An entry whose identity cannot be read could be this devnode. */
        if (value.present < 0 || (value.present && (value.type != REG_SZ || !hcString(&value)))) {
            unsure = 1;
            RegCloseKey(node);
            continue;
        }
        if (value.present && hcSame((const char *)value.data, identity + 5)) {
            unsigned long status;
            memset(&value, 0, sizeof(value));
            value.present = adoptionQueryValue(node, "Status", &value, NULL);
            result = value.present < 0 || HcN6ScanFlags(&value, &status) <= 0 ? -1 :
                HcN6ScanLoaded(status);
            RegCloseKey(node);
            break;
        }
        RegCloseKey(node);
    }
    RegCloseKey(root);
    return result == 1 ? 1 : unsure ? -1 : result;
}

static void ndis6ScanDevice(const char *instance, HcN6ScanItem *item)
{
    HKEY root;
    HcValue config, profile;
    char path[HC_N6_IDENTITY_CAP] = "Enum", expected[] = "Net\\0000";
    int count, a, b;
    item->device = HC_N6D_UNKNOWN;
    item->loaded = -1;
    memcpy(expected + 4, instance, 4);
    if (RegOpenKey(HKEY_LOCAL_MACHINE, path, &root) != ERROR_SUCCESS) return;
    count = ndis6ScanEnum(root, path, 4, expected, item->identity, 0);
    RegCloseKey(root);
    if (count != 1) {
        item->identity[0] = 0;
        if (!count) item->device = HC_N6D_NONE;
        return;
    }
    a = ndis6ScanFlagsOf(HKEY_LOCAL_MACHINE, item->identity, "ConfigFlags", &config);
    b = ndis6ScanFlagsOf(HKEY_CURRENT_CONFIG, item->identity, "CSConfigFlags", &profile);
    if (a < 0 || b < 0) return;
    switch (HcN6ScanDisabled(&config, &profile)) {
    case 1: item->device = HC_N6D_DISABLED; break;
    case 0: item->device = HC_N6D_ENABLED; break;
    default: return;
    }
    item->loaded = ndis6ScanLoadedOf(item->identity);
}

/* As ndis6Package, without a selected INF: the instance's Ndi carries the
 * hook and exactly one scheme's package SHA-256; the vendor leaf is the
 * image value, else the NTMPDriver or DeviceVxDs the INF wrote.
 * 1 converted, 0 not, -1 more than one package value or unreadable. */
static int ndis6ScanPackage(HKEY key, HcValue *digest, HcValue *vendor, int *kind, const char **why)
{
    HKEY ndi;
    HcValue value;
    const char *const *names;
    int ok = 1, i, found = 0;
    LONG rc = RegOpenKeyEx(key, "Ndi", 0, KEY_QUERY_VALUE, &ndi);
    vendor->present = 0;
    if (rc != ERROR_SUCCESS) return rc == ERROR_FILE_NOT_FOUND ? 0 : -1;
    for (i = 0; ok && i < HC_N6_SCHEMES; ++i) {
        int present = ndis6Present(ndi, hcN6Schemes[i].package);
        if (present < 0 || (present && found++)) ok = 0;
        else if (present) {
            *kind = i;
            ok = ndis6String(ndi, hcN6Schemes[i].package, digest) && digest->size == 65;
        }
    }
    *why = "the Route B package values cannot be read";
    if (!ok) {
        RegCloseKey(ndi);
        return -1;
    }
    if (!found) {
        RegCloseKey(ndi);
        return 0;
    }
    *why = "the Net instance's INF does not register the Route B hook";
    ok = ndis6String(ndi, "NdiInstaller", &value) &&
        hcSame((const char *)value.data, "WKN6ADPT.DLL,WkN6AdoptNdi");
    RegCloseKey(ndi);
    names = hcN6Schemes[*kind].values;
    if (ndis6String(key, names[HC_N6_IMAGE], vendor) && hcNetImage(vendor)) return ok ? 1 : 2;
    if (ndis6String(key, names[HC_N6_DRIVER], vendor) && hcNetImage(vendor) &&
        !hcN6PrivateLeaf((const char *)vendor->data)) return ok ? 1 : 2;
    if (ndis6String(key, names[HC_N6_VXDS], vendor) && hcNetImage(vendor)) return ok ? 1 : 2;
    vendor->present = 0;
    if (ok) *why = "no vendor SYS is named";
    return 2;
}

/* The vendor leaf of a pending removal of either scheme. */
static int ndis6ScanPendingLeaf(const char *instance, char *vendor, char *identity)
{
    int i, found = 0;
    for (i = 0; i < HC_N6_SCHEMES && !found; ++i) {
        HKEY key;
        HcValue record;
        LONG rc = RegOpenKey(HKEY_LOCAL_MACHINE, hcN6Schemes[i].pending, &key);
        if (rc != ERROR_SUCCESS) {
            if (rc != ERROR_FILE_NOT_FOUND) return -1;
            continue;
        }
        found = ndis6PendingRead(key, instance, &record, identity, HC_N6_IDENTITY_CAP);
        RegCloseKey(key);
        if (found < 0) return -1;
        if (found && hcN6ValidRecord(&record))
            sprintf(vendor, "%.255s", (const char *)record.data + HC_N6_FILE_LEAF);
    }
    return found;
}

static int ndis6ScanInspect(void *context, const char *instance, int pendingOnly, HcN6ScanItem *item)
{
    Ndis6Scan *scan = (Ndis6Scan *)context;
    char path[512], file[HC_PATH_CAP], identity[HC_N6_IDENTITY_CAP];
    HKEY key = NULL;
    HcValue value, digest, vendor;
    int kind = HC_N6_SCHEME_NDIS6, package = 0, record = 0, intent = 0, pending, schemeOf = 0;
    LONG rc;
    if (!HcNdis51VersionKey(path, instance, 1)) return 0;
    rc = RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key);
    if (rc != ERROR_SUCCESS) {
        key = NULL;
        if (rc != ERROR_FILE_NOT_FOUND && rc != ERROR_PATH_NOT_FOUND) return -1;
        if (!pendingOnly) return 0;
    }
    identity[0] = 0;
    pending = ndis6ScanPendingLeaf(instance, item->vendor, identity);
    if (pending < 0) goto unreadable;
    if (key) {
        if (ndis6String(key, "DriverDesc", &value)) sprintf(item->desc, "%.127s", (const char *)value.data);
        schemeOf = ndis6SchemeOf(key);
        if (schemeOf >= 0) {
            record = ndis6Present(key, hcN6Schemes[schemeOf].values[HC_N6_CLEANUP]);
            intent = ndis6Present(key, hcN6Schemes[schemeOf].intent);
            if (record < 0 || intent < 0) goto unreadable;
        }
        package = ndis6ScanPackage(key, &digest, &vendor, &kind, &item->why);
    } else strcpy(item->desc, "(removed)");
    if (!pending && !record && !intent && !package && schemeOf >= 0) {
        if (key) RegCloseKey(key);
        return 0;
    }
    if (pending) item->state = HC_N6S_PENDING;
    else if (schemeOf < 0) {
        item->state = HC_N6S_CONFLICT;
        item->why = "the Net instance carries records of both schemes or cannot be read";
    } else if (intent) {
        /* An interrupted adoption can hold its cleanup record already. */
        item->state = HC_N6S_INTERRUPTED;
    } else if (record) {
        item->state = HC_N6S_ADOPTED;
        memset(&value, 0, sizeof(value));
        value.present = adoptionQueryValue(key, hcN6Schemes[schemeOf].values[HC_N6_CLEANUP], &value, NULL);
        if (value.present == 1 && hcN6ValidRecord(&value))
            sprintf(item->vendor, "%.255s", (const char *)value.data + HC_N6_FILE_LEAF);
    } else if (package < 0) {
        item->state = HC_N6S_CONFLICT;
    } else if (!package) {
        item->state = HC_N6S_CONFLICT;
        item->why = "Route B values without a converted package";
    } else {
        item->state = HC_N6S_UNFIT;
        if (vendor.present) sprintf(item->vendor, "%.255s", (const char *)vendor.data);
        if (package == 1) {
            unsigned char expected[HC_N6_SHA_SIZE], actual[HC_N6_SHA_SIZE];
            unsigned long size = 0;
            int absent = 0;
            unsigned char *data;
            item->why = "the package SHA-256 is malformed";
            if (hcN6Expected((const char *)digest.data, expected)) {
                item->why = "cannot form the vendor SYS path in SYSTEM";
                if (hcJoin(file, scan->system, item->vendor)) {
                    data = readWholeFile(file, &size, &absent);
                    item->why = absent ? "the vendor SYS is not in SYSTEM" : "cannot read the vendor SYS in SYSTEM";
                    if (data) {
                        WkSha256(data, size, actual);
                        free(data);
                        item->why = "installed vendor SYS differs from the package SHA-256";
                        if (!memcmp(expected, actual, sizeof(actual))) {
                            item->state = HC_N6S_ELIGIBLE;
                            item->why = "";
                        }
                    }
                }
            }
        }
    }
    if (key) RegCloseKey(key);
    ndis6ScanDevice(instance, item);
    if (!*item->identity && *identity && item->state == HC_N6S_PENDING) {
        /* A removed adapter: its Enum key is normally gone. */
        item->device = HC_N6D_NONE;
    }
    return 1;
unreadable:
    if (key) RegCloseKey(key);
    return -1;
}

static int ndis6ScanAdopt(void *context, const HcN6ScanItem *item, const char **why)
{
    Ndis6NetKeys net;
    HcN6NetOps ops = ndis6NetOperations;
    HcValue digest, vendor;
    char path[512];
    int kind = HC_N6_SCHEME_NDIS6, result = 0;
    (void)context;
    *why = "cannot open the Net instance";
    if (!ndis6NetPaths(&net, item->instance, path)) return 0;
    ops.context = &net;
    if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_READ | KEY_WRITE, &net.keys.key) != ERROR_SUCCESS) {
        net.keys.key = NULL;
        return 0;
    }
    *why = "no single device in Device Manager names this Net instance";
    if (*item->identity && ndis6EnumLink(item->identity, item->instance) == 1 &&
        ndis6EnumReferences(item->instance, item->identity) == 0) {
        const char *reason;
        *why = "not a converted Route B package";
        if (ndis6ScanPackage(net.keys.key, &digest, &vendor, &kind, &reason) == 1) {
            ops.identity = item->identity;
            ops.scheme = net.scheme = &hcN6Schemes[kind];
            ops.me = ndis6NetMe();
            result = HcNdis6NetAdopt(&ops, net.system, item->instance, (const char *)vendor.data,
                                     (const char *)digest.data, why);
        }
    }
    ndis6NetClose(&net);
    return result;
}

static int ndis6ScanRelease(void *context, const HcN6ScanItem *item, const char **why)
{
    Ndis6NetKeys net;
    HcN6NetOps ops = ndis6NetOperations;
    char path[512];
    int kind, result = 0;
    (void)context;
    *why = "cannot open the Net instance";
    if (!ndis6NetPaths(&net, item->instance, path)) return 0;
    ops.context = &net;
    if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_READ | KEY_WRITE, &net.keys.key) != ERROR_SUCCESS) {
        net.keys.key = NULL;
        return 0;
    }
    {
        /* Device Manager does not take the transaction mutex: read the
         * device state again just before the release. */
        HcN6ScanItem now;
        memset(&now, 0, sizeof(now));
        ndis6ScanDevice(item->instance, &now);
        *why = "the device was enabled or its driver started again; nothing changed";
        if (now.device != HC_N6D_DISABLED || now.loaded != 0 || strcmp(now.identity, item->identity)) {
            ndis6NetClose(&net);
            return 0;
        }
    }
    kind = ndis6SchemeOf(net.keys.key);
    *why = "the Net instance carries records of both schemes or cannot be read";
    if (kind >= 0) {
        if (*item->identity) ops.identity = item->identity;
        ops.scheme = net.scheme = &hcN6Schemes[kind];
        result = HcNdis6Net(&ops, net.system, item->instance, NULL, why);
    }
    ndis6NetClose(&net);
    return result;
}

/* A NetTrans instance whose Ndi\DeviceID is WKNWPA (src/ndis/wknwpa.inf). */
static int ndis6ScanWpa(void *context)
{
    HKEY root, ndi;
    HcValue value;
    DWORD index;
    char name[256], path[300];
    int result = 0;
    (void)context;
    if (RegOpenKey(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services\\Class\\NetTrans", &root) != ERROR_SUCCESS)
        return 0;
    for (index = 0; !result; ++index) {
        LONG rc = RegEnumKey(root, index, name, sizeof(name));
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS) { result = -1; break; }
        sprintf(path, "%.250s\\Ndi", name);
        if (RegOpenKey(root, path, &ndi) != ERROR_SUCCESS) continue;
        if (ndis6String(ndi, "DeviceID", &value) && hcSame((const char *)value.data, "WKNWPA")) result = 1;
        RegCloseKey(ndi);
    }
    RegCloseKey(root);
    return result;
}

static void ndis6ScanPrint(void *context, const char *line)
{
    (void)context;
    printf("%s\n", line);
}

/* MODE: 'a' adopt, 'r' release, 'l' list. Called under the transaction mutex. */
static int ndis6ScanAll(int mode)
{
    Ndis6Scan scan;
    HcN6ScanOps ops = { NULL, ndis6ScanNext, ndis6ScanNextPending, ndis6ScanInspect,
                        ndis6ScanAdopt, ndis6ScanRelease, ndis6ScanPrint, ndis6ScanWpa };
    UINT length;
    LONG rc;
    int result, i;
    memset(&scan, 0, sizeof(scan));
    scan.split = -1;
    ops.context = &scan;
    length = GetSystemDirectory(scan.system, sizeof(scan.system));
    if (!length || length >= sizeof(scan.system)) {
        printf("ndis6: cannot find SYSTEM\n");
        return mode == 'l' ? 2 : 1;
    }
    rc = RegOpenKey(HKEY_LOCAL_MACHINE, N6_NET_CLASS, &scan.net);
    if (rc != ERROR_SUCCESS) {
        scan.net = NULL;
        if (rc != ERROR_FILE_NOT_FOUND && rc != ERROR_PATH_NOT_FOUND) {
            printf("ndis6: cannot open the Net class\n");
            return mode == 'l' ? 2 : 1;
        }
    }
    for (i = 0; i < HC_N6_SCHEMES; ++i) {
        rc = RegOpenKey(HKEY_LOCAL_MACHINE, hcN6Schemes[i].pending, &scan.pending[i]);
        if (rc != ERROR_SUCCESS) {
            scan.pending[i] = NULL;
            if (rc != ERROR_FILE_NOT_FOUND && rc != ERROR_PATH_NOT_FOUND) scan.pendingError = 1;
        }
    }
    result = mode == 'a' ? HcNdis6AdoptAll(&ops) : mode == 'r' ? HcNdis6ReleaseAll(&ops) : HcNdis6List(&ops);
    for (i = 0; i < HC_N6_SCHEMES; ++i)
        if (scan.pending[i]) RegCloseKey(scan.pending[i]);
    if (scan.net) RegCloseKey(scan.net);
    return result;
}
