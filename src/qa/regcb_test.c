/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <ntddk.h>
#include "wdmregstr.h"
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER, gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static int entered, releaseCallback, waiting, removed, failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static PVOID regAlloc(SIZE_T bytes) { return calloc(1, bytes); }
static VOID regFree(PVOID block) { free(block); }
static ULONG regLock(VOID) { pthread_mutex_lock(&lock); return 0; }
static VOID regUnlock(ULONG token) { (void)token; pthread_mutex_unlock(&lock); }
static VOID regPause(VOID)
{
    pthread_mutex_lock(&gate);
    waiting = 1;
    pthread_cond_broadcast(&changed);
    while (!releaseCallback) pthread_cond_wait(&changed, &gate);
    pthread_mutex_unlock(&gate);
}
#include "wdmregcb.h"
static LARGE_INTEGER cookie;
static NTSTATUS NTAPI callback(PVOID context, PVOID kind, PVOID information)
{
    (void)context; (void)kind; (void)information;
    pthread_mutex_lock(&gate);
    entered = 1;
    pthread_cond_broadcast(&changed);
    while (!releaseCallback) pthread_cond_wait(&changed, &gate);
    pthread_mutex_unlock(&gate);
    return STATUS_SUCCESS;
}
static void *notify(void *context) { (void)context; regNotify(1, NULL); return NULL; }
static void *removeCallback(void *context)
{
    NTSTATUS status;
    (void)context;
    status = regUnregister(cookie);
    pthread_mutex_lock(&gate);
    removed = status == STATUS_SUCCESS;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&gate);
    return NULL;
}
static LARGE_INTEGER lateCookie;
static int firstCalls, lateCalls;
static NTSTATUS NTAPI late(PVOID context, PVOID kind, PVOID information)
{ (void)context; (void)kind; (void)information; ++lateCalls; return STATUS_INVALID_PARAMETER; }
static NTSTATUS NTAPI installLate(PVOID context, PVOID kind, PVOID information)
{
    (void)context; (void)kind; (void)information;
    if (!firstCalls++) CHECK(regRegister(late, NULL, &lateCookie) == STATUS_SUCCESS);
    return STATUS_SUCCESS;
}
int main(void)
{
    pthread_t caller, remover;
    WCHAR parentText[] = { '\\', 'R', 0 }, tailText[] = { 'K', 0 }, buffer[8];
    UNICODE_STRING parent = { 4, 4, parentText }, tail = { 2, 2, tailText }, joined;
    CHECK(WkRegNameJoin(&parent, &tail, buffer, sizeof(buffer), &joined) == STATUS_SUCCESS &&
        joined.Length == 8 && buffer[2] == '\\' && buffer[3] == 'K' && buffer[4] == 0);
    CHECK(WkRegNameJoin(NULL, &tail, buffer, sizeof(buffer), &joined) == STATUS_SUCCESS && joined.Length == 2);
    CHECK(WkRegNameJoin(&parent, &tail, buffer, 2, &joined) == STATUS_BUFFER_TOO_SMALL);
    tail.Length = 1;
    CHECK(WkRegNameJoin(&parent, &tail, buffer, sizeof(buffer), &joined) == STATUS_INVALID_PARAMETER);
    {
        WCHAR m[8];
        ULONG out;
        CHECK(regIsString(WK_REG_SZ) && regIsString(WK_REG_EXPAND_SZ) && regIsString(WK_REG_MULTI_SZ));
        CHECK(!regIsString(WK_REG_NONE));
        out = 0; CHECK(regNormalize(WK_REG_NONE, m, 5, &out) == STATUS_SUCCESS && out == 5);
        m[0] = 'A'; m[1] = 0; out = 0;
        CHECK(regNormalize(WK_REG_SZ, m, 4, &out) == STATUS_SUCCESS && out == 4 && m[0] == 'A');
        m[0] = 'B'; out = 0;
        CHECK(regNormalize(WK_REG_SZ, m, 2, &out) == STATUS_SUCCESS && out == 4 && m[1] == 0);
        out = 0; CHECK(regNormalize(WK_REG_SZ, m, 0, &out) == STATUS_SUCCESS && out == 2 && m[0] == 0);
        out = 0; CHECK(regNormalize(WK_REG_SZ, m, 3, &out) == STATUS_INVALID_BUFFER_SIZE);
        m[0] = 'C'; m[1] = 0; m[2] = 0; out = 0;
        CHECK(regNormalize(WK_REG_MULTI_SZ, m, 6, &out) == STATUS_SUCCESS && out == 6 && m[2] == 0);
        m[0] = 'D'; m[1] = 0; out = 0;
        CHECK(regNormalize(WK_REG_MULTI_SZ, m, 4, &out) == STATUS_SUCCESS && out == 6 && m[2] == 0);
        m[0] = 'F'; m[1] = 'G'; out = 0;
        CHECK(regNormalize(WK_REG_MULTI_SZ, m, 4, &out) == STATUS_SUCCESS && out == 8 && m[2] == 0 && m[3] == 0);
    }
    CHECK(!regWatched());
    CHECK(regRegister(callback, NULL, &cookie) == STATUS_SUCCESS && regWatched());
    CHECK(pthread_create(&caller, NULL, notify, NULL) == 0);
    pthread_mutex_lock(&gate);
    while (!entered) pthread_cond_wait(&changed, &gate);
    pthread_mutex_unlock(&gate);
    CHECK(pthread_create(&remover, NULL, removeCallback, NULL) == 0);
    pthread_mutex_lock(&gate);
    while (!waiting && !removed) pthread_cond_wait(&changed, &gate);
    CHECK(waiting && !removed);
    releaseCallback = 1;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&gate);
    pthread_join(caller, NULL);
    pthread_join(remover, NULL);
    CHECK(removed && regCallbacks == NULL);
    CHECK(regUnregister(cookie) == STATUS_INVALID_PARAMETER);
    CHECK(regNotify(1, NULL) == STATUS_SUCCESS);
    CHECK(regRegister(installLate, NULL, &cookie) == STATUS_SUCCESS);
    CHECK(regNotify(1, NULL) == STATUS_SUCCESS && firstCalls == 1 && lateCalls == 0);
    CHECK(regNotify(1, NULL) == STATUS_INVALID_PARAMETER && firstCalls == 2 && lateCalls == 1);
    CHECK(regNotify(11, NULL) == STATUS_SUCCESS);
    CHECK(regNotify(13, NULL) == STATUS_SUCCESS);
    CHECK(regNotify(14, NULL) == STATUS_SUCCESS && lateCalls == 4);
    CHECK(regUnregister(cookie) == STATUS_SUCCESS && regUnregister(lateCookie) == STATUS_SUCCESS);
    CHECK(!regWatched());
    printf("%s: %d callback lifetime checks\n", failures ? "FAIL" : "PASS", checks);
    return failures != 0;
}
