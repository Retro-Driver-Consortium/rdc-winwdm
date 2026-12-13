/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WH_PRODUCT_H
#define WH_PRODUCT_H

/* NT's ProductOptions\ProductType is a single REG_SZ. Keep unknown
 * distinct from a known workstation when resolving the Boolean API. */
enum { WH_PRODUCT_UNKNOWN, WH_PRODUCT_WORKSTATION, WH_PRODUCT_SERVER };

static __inline int WhVersionProductType(const unsigned short *value, unsigned long bytes)
{
    static const char *const products[] = { "winnt", "lanmannt", "servernt" };
    unsigned i, j;
    if (bytes < sizeof(*value) || bytes % sizeof(*value)) return WH_PRODUCT_UNKNOWN;
    bytes /= sizeof(*value);
    for (i = 0; i < sizeof(products) / sizeof(products[0]); ++i) {
        for (j = 0; j < bytes && products[i][j]; ++j) {
            unsigned short c = value[j];
            if (c >= 'A' && c <= 'Z') c = (unsigned short)(c + ('a' - 'A'));
            if (c != (unsigned short)products[i][j]) break;
        }
        if (j + 1 == bytes && !products[i][j] && !value[j])
            return i + 1;
    }
    return WH_PRODUCT_UNKNOWN;
}
static __inline int WhProductType(const unsigned short *value, unsigned long bytes)
{
    int product = WhVersionProductType(value, bytes);
    return product > 1 ? WH_PRODUCT_SERVER : product;
}
#endif
