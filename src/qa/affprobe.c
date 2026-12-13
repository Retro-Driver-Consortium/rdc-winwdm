/* AFFPROBE.EXE - multiprocessor reading of the hosted affinity pair (design
 * record 0086, finding on NT 4.0 SMP). Restricts its own process to
 * processor 0, then asks the WKW600T affinity device (qa/wkw600t.c built with
 * WK_AFFPROBE) to bind the caller's thread to processor 1, outside the
 * process mask, and to revert. The host must answer without the system
 * stopping. Prints the process mask and the device's three replies. Exits 5
 * (NOT-TWO-CPUS) unless the guest has two or more active processors, so a
 * one-processor boot can never pass as the reading. */
#include <windows.h>
#include <winioctl.h>
#include <stdlib.h>
#include <stdio.h>

#define AFFPROBE_IOCTL CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)

int main(int argc, char **argv)
{
    DWORD request = argc > 1 ? (DWORD)strtoul(argv[1], NULL, 16) : 2;
    DWORD out[3], got = 0;
    DWORD proc = 0, sys = 0;
    BOOL ok;
    HANDLE h;
    if (argc > 2 && !SetProcessAffinityMask(GetCurrentProcess(), (DWORD)strtoul(argv[2], NULL, 16)))
        printf("AFFPROBE: SetProcessAffinityMask failed %lu\n", GetLastError());
    GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys);
    printf("AFFPROBE: process mask %lx system mask %lx\n", (unsigned long)proc, (unsigned long)sys);
    if (!(sys & (sys - 1))) {
        printf("AFFPROBE: NOT-TWO-CPUS system mask %lx: the reading needs two active processors\n", (unsigned long)sys);
        return 5;
    }
    h = CreateFileA("\\\\.\\WKW600T", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { printf("AFFPROBE: open failed %lu\n", GetLastError()); return 2; }
    ok = DeviceIoControl(h, AFFPROBE_IOCTL, &request, sizeof request, out, sizeof out, &got, NULL);
    if (!ok) { printf("AFFPROBE: ioctl failed %lu\n", GetLastError()); CloseHandle(h); return 3; }
    printf("AFFPROBE: request %lx previous %lx bound-on %lu after %lu bytes %lu\n", (unsigned long)request,
           (unsigned long)out[0], (unsigned long)out[1], (unsigned long)out[2], (unsigned long)got);
    printf("AFFPROBE: SURVIVED\n");
    CloseHandle(h);
    return 0;
}
