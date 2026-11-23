/* Import resolution for host-mapped images. */
#include "host.h"

extern const WH_EXPORT WhKernelFallback[], WhKernelFallback2[], WhKernelFallback3[], WhKernelOverride[], WhHalFallback[];

static PVOID lookup(const WH_EXPORT *table, const char *name)
{
    for (; table->Name; ++table) {
        const char *a = table->Name, *b = name;
        while (*a && *a == *b) ++a, ++b;
        if (!*a && !*b) return table->Address;
    }
    return NULL;
}

static PVOID real(const char *module, const char *name)
{
    WH_MODULE *m = WhFindModule(module);
    return m ? WhModuleExport(m, name, 0, FALSE) : NULL;
}

PVOID WhResolveImport(const char *module, const char *name)
{
    PVOID p;
    if (!WhStrICmp(module, "ntoskrnl.exe")) {
        if ((p = lookup(WhKernelOverride, name))) return p;
        if ((p = real("ntoskrnl.exe", name))) return p;
        if ((p = real("hal.dll", name))) return p;      /* moved between modules across releases */
        if ((p = lookup(WhKernelFallback, name))) return p;
        if ((p = lookup(WhKernelFallback2, name))) return p;
        if ((p = lookup(WhKernelFallback3, name))) return p;
        return lookup(WhHalFallback, name);
    }
    if (!WhStrICmp(module, "hal.dll")) {
        if ((p = real("hal.dll", name))) return p;
        if ((p = real("ntoskrnl.exe", name))) return p;
        if ((p = lookup(WhHalFallback, name))) return p;
        if ((p = lookup(WhKernelOverride, name))) return p;
        return lookup(WhKernelFallback, name);
    }
    if (!WhStrICmp(module, "portcls.sys")) return lookup(WhPortClsExports, name);
    if (!WhStrICmp(module, "ks.sys")) return lookup(WhKsExports, name);
    if (!WhStrICmp(module, "usbd.sys")) return lookup(WhUsbdExports, name);
    {
        WH_MODULE *m = WhFindModule(module);
        return m ? WhModuleExport(m, name, 0, FALSE) : NULL;
    }
}
