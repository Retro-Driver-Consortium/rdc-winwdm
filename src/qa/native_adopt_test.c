/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../gui/nativeadopt.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define INUSE_HEADER "wdm120 inuse: adopted driver(s):"
#define INUSE_NAME "wdm120 inuse:   "

static void names(void)
{
    static const char forbidden[] = "\\\\/\"'&|<>^%!();`$*?";
    char longName[WK_ADOPT_NAME_MAX + 2], bad[] = "ServiceX";
    const char *c;
    assert(WkAdoptName("Driver_123.ext-test"));
    assert(WkAdoptName("Service Name"));
    assert(!WkAdoptName(""));
    assert(!WkAdoptName("name\t") && !WkAdoptName("name\n"));
    assert(!WkAdoptName("name\x7f") && !WkAdoptName("name\xff"));
    for (c = forbidden; *c; ++c) {
        bad[7] = *c;
        assert(!WkAdoptName(bad));
    }
    memset(longName, 'x', sizeof(longName) - 1);
    longName[sizeof(longName) - 1] = 0;
    assert(!WkAdoptName(longName));
    longName[WK_ADOPT_NAME_MAX] = 0;
    assert(WkAdoptName(longName));
}

static void buttons(void)
{
    static const struct {
        int nineX;
        unsigned major, minor, build;
        int enabled;
    } systems[] = {
        {1, 4, 0, 950, 0}, {1, 4, 10, 1998, 0}, {1, 4, 10, 2222, 0},
        {1, 4, 90, 3000, 0}, {0, 3, 51, 1057, 0}, {0, 4, 0, 1381, 0},
        {0, 5, 0, 2195, 1}, {0, 5, 1, 2600, 1}, {0, 5, 2, 3790, 1},
        {0, 6, 0, 6000, 0}
    };
    WkAdoptList list;
    size_t i;
    WkAdoptInUse(&list, 1, INUSE_HEADER "\r\n" INUSE_NAME "Alpha\r\n" INUSE_NAME "Beta-2\r\n");
    assert(list.readable && !memcmp(list.names, "Alpha\0Beta-2\0", sizeof("Alpha\0Beta-2\0")));
    assert(WkAdoptButtonState(WK_INFO_2000, 1, 0, &list, "Alpha2") == WK_ADOPT_ENABLE);
    for (i = 0; i < sizeof(systems) / sizeof(systems[0]); ++i) {
        WkInfoSystem system = WkInfoChoose(systems[i].nineX, systems[i].major,
                                           systems[i].minor, systems[i].build);
        assert(WkAdoptSystem(system) == systems[i].enabled);
        assert(WkAdoptButtonState(system, 1, 0, &list, "ALPHA") ==
               (systems[i].enabled ? WK_RELEASE_ENABLE : WK_ADOPT_DISABLED));
        assert(WkAdoptButtonState(system, 1, 0, &list, "Alph") ==
               (systems[i].enabled ? WK_ADOPT_ENABLE : WK_ADOPT_DISABLED));
        assert(WkAdoptButtonState(system, 0, 0, &list, "ALPHA") == WK_ADOPT_DISABLED);
        assert(WkAdoptButtonState(system, 0, 0, &list, "Other") == WK_ADOPT_DISABLED);
        assert(WkAdoptButtonState(system, 1, 1, &list, "ALPHA") == WK_ADOPT_DISABLED);
        assert(WkAdoptButtonState(system, 1, 1, &list, "Other") == WK_ADOPT_DISABLED);
        assert(WkAdoptButtonState(system, 1, 0, &list, "bad/name") == WK_ADOPT_DISABLED);
    }
    WkAdoptInUse(&list, 1, INUSE_HEADER "\n" INUSE_NAME "Alpha2\n");
    assert(WkAdoptButtonState(WK_INFO_2000, 1, 0, &list, "Alpha") == WK_ADOPT_ENABLE);
    WkAdoptInUse(&list, 1, INUSE_HEADER "\n" INUSE_NAME "Acme Filter\n");
    assert(list.readable && !memcmp(list.names, "Acme Filter\0", sizeof("Acme Filter\0")));
    assert(WkAdoptButtonState(WK_INFO_2000, 1, 0, &list, "Acme Filter") == WK_RELEASE_ENABLE);
    assert(WkAdoptButtonState(WK_INFO_2000, 1, 0, &list, "Acme") == WK_ADOPT_ENABLE);
    WkAdoptInUse(&list, 1, INUSE_HEADER "\nwarning extra text\n");
    assert(!list.readable && !list.names[0]);
    WkAdoptInUse(&list, 1, INUSE_HEADER "\n" INUSE_NAME "Alpha\nwarning extra text\n");
    assert(!list.readable && !list.names[0]);
    WkAdoptInUse(&list, 0, "wdm120 inuse: no adopted driver remains\nwarning\n");
    assert(!list.readable);
    WkAdoptInUse(&list, 0, "wdm120 inuse: no adopted driver remains\n");
    assert(list.readable && !list.names[0]);
    assert(WkAdoptButtonState(WK_INFO_2000, 1, 0, &list, "Alpha") == WK_ADOPT_ENABLE);
    WkAdoptInUse(&list, 2, "wdm120 inuse: Alpha: cannot read ImagePath\r\n");
    assert(!list.readable && !list.names[0]);
    assert(WkAdoptButtonState(WK_INFO_2000, 1, 0, &list, "Alpha") == WK_ADOPT_DISABLED);
    WkAdoptInUse(&list, 2, "wdm120 inuse: the list of adopted drivers is too long to show\r\n");
    assert(!list.readable && !list.names[0]);
    WkAdoptInUse(&list, 1, INUSE_HEADER "\n" INUSE_NAME "Alpha");
    assert(!list.readable && !list.names[0]);
    WkAdoptInUse(&list, 1, INUSE_HEADER " Alpha Beta-2\r\n");
    assert(!list.readable && !list.names[0]);
    WkAdoptInUse(&list, 2, "wdm120 inuse: no adopted driver remains\n");
    assert(!list.readable);
}

static void lists(void)
{
    static const char found[] = INUSE_HEADER "\n" INUSE_NAME "Alpha\n";
    static const char odd[] = INUSE_HEADER "\n" INUSE_NAME "Alpha\n" INUSE_NAME "Mix()!$%&|\n"
        INUSE_NAME "bad\"quote\n" INUSE_NAME "back\\slash\n" INUSE_NAME "fwd/slash\n"
        INUSE_NAME "bad\ttab\n" INUSE_NAME "bad\x7f\n" INUSE_NAME "bad\xff\n" INUSE_NAME "Beta\n";
    static const char shortLine[] = INUSE_NAME "a\r\n";
    WkAdoptList list;
    char output[WK_ADOPT_OUTPUT_CAP];
    char *end;
    size_t i;

    WkAdoptInUse(&list, 0, found);
    assert(!list.readable && !list.names[0]);
    WkAdoptInUse(&list, 2, found);
    assert(!list.readable && !list.names[0]);
    WkAdoptInUse(&list, 1, INUSE_HEADER "\n" INUSE_NAME "Alpha\n" INUSE_NAME "\n");
    assert(list.readable && !memcmp(list.names, "Alpha\0", sizeof("Alpha\0")));

    WkAdoptInUse(&list, 1, odd);
    assert(list.readable &&
           !memcmp(list.names, "Alpha\0Mix()!$%&|\0Beta\0", sizeof("Alpha\0Mix()!$%&|\0Beta\0")));
    assert(WkAdoptButtonState(WK_INFO_2000, 1, 0, &list, "Beta") == WK_RELEASE_ENABLE);
    assert(WkAdoptButtonState(WK_INFO_2000, 1, 0, &list, "Mix()!$%&|") == WK_ADOPT_DISABLED);

    strcpy(output, INUSE_HEADER "\n" INUSE_NAME);
    end = output + strlen(output);
    memset(end, 'x', WK_ADOPT_NAME_MAX + 1);
    strcpy(end + WK_ADOPT_NAME_MAX + 1, "\n" INUSE_NAME "Beta\n");
    WkAdoptInUse(&list, 1, output);
    assert(list.readable && !memcmp(list.names, "Beta\0", sizeof("Beta\0")));

    strcpy(output, INUSE_HEADER "\r\n");
    end = output + strlen(output);
    for (i = 0; i < WK_ADOPT_LIST_CAP - 4; i += 2) {
        memcpy(end, shortLine, sizeof(shortLine) - 1);
        end += sizeof(shortLine) - 1;
    }
    strcpy(end, INUSE_NAME "aa\r\n");
    WkAdoptInUse(&list, 1, output);
    assert(list.readable && !memcmp(list.names + i, "aa\0", sizeof("aa\0")));
    strcpy(end, INUSE_NAME "aaa\r\n");
    WkAdoptInUse(&list, 1, output);
    assert(!list.readable && !list.names[0]);
}

static void results(void)
{
    assert(WkAdoptClassify(0) == WK_ADOPT_DONE);
    assert(WkAdoptClassify(1) == WK_ADOPT_FAILED);
    assert(WkAdoptClassify(2) == WK_ADOPT_NOT_APPLICABLE);
    assert(WkAdoptClassify(3) == WK_ADOPT_MISSING_USBD);
    assert(WkAdoptClassify(4) == WK_ADOPT_FAILED);
}

int main(void)
{
    names();
    buttons();
    lists();
    results();
    puts("native_adopt_test: passed");
    return 0;
}
