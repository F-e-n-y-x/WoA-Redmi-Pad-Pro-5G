#include <windows.h>
#include <stdio.h>
#include <winioctl.h>

#define IOCTL_RUAN_FASTBOOT_RESET CTL_CODE(FILE_DEVICE_BUS_EXTENDER, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)

int main(void) {
    HANDLE vol = CreateFileA("\\\\.\\C:", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (vol != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(vol);
        CloseHandle(vol);
    }
    HANDLE h = CreateFileA("\\\\.\\RuanIpab", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        printf("open RuanIpab fail: %lu\n", GetLastError());
        return 1;
    }
    DWORD ret = 0;
    BOOL ok = DeviceIoControl(h, IOCTL_RUAN_FASTBOOT_RESET, NULL, 0, NULL, 0, &ret, NULL);
    printf("IOCTL_RUAN_FASTBOOT_RESET ok=%d err=%lu\n", ok, ok ? 0 : GetLastError());
    CloseHandle(h);
    return ok ? 0 : 1;
}
