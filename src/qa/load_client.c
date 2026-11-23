/* LOADTEST.EXE - asks WINWDM.386 (Windows 95/98) to map, link and run a
 * WDM .SYS image through its PE loader (WK_IOCTL_LOAD) and prints the reply.
 *   LOADTEST <file.sys> [run]     run: call DriverEntry even when imports are missing */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WK_IOCTL_LOAD (((0x8337UL << 16) | (0x800UL << 2)) + 28)
#define WKLOADT_IOCTL ((0x22UL << 16) | (0x8a0UL << 2))

typedef struct { ULONG Flags, Code, Input, ImageBytes; } REQUEST;
typedef struct {
    ULONG Status, ImageSize, Imports, Missing, EntryStatus, Devices;
    ULONG CreateStatus, ControlStatus, CloseStatus, Reply, ReplyBytes, Unloaded;
    char MissingNames[2048];
} REPLY;

int main(int argc, char **argv)
{
    FILE *f;
    long size;
    REQUEST *q;
    REPLY r;
    DWORD got = 0;
    HANDLE dev;
    if (argc < 2) { printf("usage: LOADTEST file.sys [run]\n"); return 2; }
    f = fopen(argv[1], "rb");
    if (!f) { printf("cannot open %s\n", argv[1]); return 2; }
    fseek(f, 0, SEEK_END); size = ftell(f); fseek(f, 0, SEEK_SET);
    q = malloc(sizeof(*q) + size);
    fread(q + 1, 1, size, f);
    fclose(f);
    q->Flags = argc > 2 && !stricmp(argv[2], "run") ? 1 : 0;
    q->Code = WKLOADT_IOCTL;
    q->Input = 0x12345678;
    q->ImageBytes = (ULONG)size;
    dev = CreateFile("\\\\.\\WDMKIT", 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (dev == INVALID_HANDLE_VALUE) { printf("WDMKIT not open, error %lu\n", GetLastError()); return 1; }
    memset(&r, 0, sizeof(r));
    if (!DeviceIoControl(dev, WK_IOCTL_LOAD, q, sizeof(*q) + size, &r, sizeof(r), &got, NULL)) {
        printf("load request failed, error %lu\n", GetLastError());
        return 1;
    }
    printf("%s: %ld bytes, loader status %08lx, image %lu bytes, %lu import(s), %lu missing\n",
           argv[1], size, r.Status, r.ImageSize, r.Imports, r.Missing);
    if (r.Missing) printf("missing:\n%s", r.MissingNames);
    printf("DriverEntry %08lx, %lu device(s)\n", r.EntryStatus, r.Devices);
    printf("create %08lx, control %08lx reply %08lx (%lu bytes), close %08lx, unloaded %lu\n",
           r.CreateStatus, r.ControlStatus, r.Reply, r.ReplyBytes, r.CloseStatus, r.Unloaded);
    if (r.ControlStatus == 0 && r.Reply == ((0x12345678UL ^ 0x57444D21UL) + 1)) printf("loader test PASS\n");
    CloseHandle(dev);
    return 0;
}
