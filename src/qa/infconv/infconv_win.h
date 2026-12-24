/*
 * The Win32 callbacks of RDC INF Converter's core (design record
 * 0111, section 2): files, folders, the running system's version, bitness
 * and own exports, and the ANSI code page. Shared by INFCONV.EXE and
 * INFCONVC.EXE.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef INFCONV_WIN_H
#define INFCONV_WIN_H
#include "infconv_core.h"

#define INFCONV_WIN_MODULES 8

typedef struct {
    char name[64];
    unsigned char *data;
    size_t size;
    int state; /* 1 read, -1 not readable */
} InfConvWinModule;

typedef struct {
    void (*print)(void *arg, const char *text);
    void *print_arg;
    InfConvWinModule modules[INFCONV_WIN_MODULES];
    unsigned next_module;
    int detected;
    const char *system;
    int x64;
    unsigned long build, major, minor;
    unsigned platform;
    char extra[128];
    /* The output folders held for the run (pin), as HANDLEs. */
    void **pins;
    unsigned pin_count, pin_cap;
    /* The output folder of a run that wrote its package, "" otherwise. */
    char folder[400];
} InfConvWin;

/* Fills io with the Win32 callbacks; text output goes to print (may be NULL). */
void InfConvWinSetup(InfConvWin *w, InfConvIO *io,
                     void (*print)(void *, const char *), void *arg);
/* Releases the export images read during a run and any folder still held. */
void InfConvWinClose(InfConvWin *w);
/* The running system's target ID (NULL when unsupported), its bitness and build. */
const char *InfConvWinSystem(InfConvWin *w, int *x64, unsigned long *build);
/* 1 present, 0 absent, -1 query failed. */
int InfConvWinExists(const char *path);

#endif
