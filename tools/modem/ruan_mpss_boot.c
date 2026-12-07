/* ruan_mpss_boot: ask ruanipab (>= 1.0.0.8) to boot MPSS now (IOCTL_RUAN_BOOT_MPSS). Used when DeferMpssBoot = 1. */
#include <windows.h>
#include <stdio.h>
#include <winioctl.h>
#define IOCTL_RUAN_BOOT_MPSS CTL_CODE(FILE_DEVICE_BUS_EXTENDER, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS)
int main(void)
{
    HANDLE h = CreateFileA("\\\\.\\RuanIpab", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { printf("open RuanIpab fail: %lu\n", GetLastError()); return 1; }
    DWORD ret = 0;
    BOOL ok = DeviceIoControl(h, IOCTL_RUAN_BOOT_MPSS, NULL, 0, NULL, 0, &ret, NULL);
    printf("IOCTL_RUAN_BOOT_MPSS ok=%d err=%lu\n", ok, ok ? 0 : GetLastError());
    CloseHandle(h);
    return ok ? 0 : 1;
}
