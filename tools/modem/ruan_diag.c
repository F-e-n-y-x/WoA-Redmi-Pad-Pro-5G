#include <windows.h>
#include <stdio.h>
#include <winioctl.h>

#define IOCTL_RUAN_GET_DIAG CTL_CODE(FILE_DEVICE_BUS_EXTENDER, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)

typedef struct {
    ULONG Size;
    ULONG SmemPartOk;
    ULONG Smp428Val;
    ULONG Smp435Found;
    ULONG Smp435Val;
    ULONG GlinkTxTail;
    ULONG GlinkTxHead;
    ULONG GlinkRxTail;
    ULONG GlinkRxHead;
    ULONG Glink479Sz;
    ULONG Glink480Sz;
    ULONG BtGpio35Ctl;
    ULONG BtGpio35Io;
    ULONG BtGpio61Ctl;
    ULONG BtGpio61Io;
    ULONG BtGccCbcr;
    ULONG BtGccRcgr;
    ULONG BtGccVote;
    unsigned char Crash[64];
    unsigned char GlinkTx[128];
    unsigned char GlinkRx[128];
    ULONG Crash421Size;
    unsigned char Crash421[256];
} RUAN_DIAG_OUT;

int main(void) {
    HANDLE h = CreateFileA("\\\\.\\RuanIpab", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { printf("open RuanIpab fail: %lu\n", GetLastError()); return 1; }
    RUAN_DIAG_OUT out = {0};
    DWORD ret = 0;
    if (!DeviceIoControl(h, IOCTL_RUAN_GET_DIAG, NULL, 0, &out, sizeof(out), &ret, NULL)) {
        printf("IOCTL fail: %lu\n", GetLastError());
        CloseHandle(h);
        return 1;
    }
    CloseHandle(h);
    printf("SmemOk=%lu 428=0x%lx 435(f=%lu)=0x%lx\n", out.SmemPartOk, out.Smp428Val, out.Smp435Found, out.Smp435Val);
    printf("Glink tx(%lu) tail=%lu head=%lu | rx(%lu) tail=%lu head=%lu\n",
           out.Glink479Sz, out.GlinkTxTail, out.GlinkTxHead, out.Glink480Sz, out.GlinkRxTail, out.GlinkRxHead);
    printf("Crash: %.64s\n", out.Crash);
    if (ret >= sizeof(out)) printf("Crash421 (size %lu): %.255s\n", out.Crash421Size, out.Crash421);
    else printf("Crash421: n/a (driver older than 1.0.0.6, %lu bytes returned)\n", ret);
    printf("BT GPIO35 ctl=0x%08lx io=0x%lx | GPIO61 ctl=0x%08lx io=0x%lx | CBCR=0x%08lx RCGR=0x%08lx VOTE=0x%08lx\n",
           out.BtGpio35Ctl, out.BtGpio35Io, out.BtGpio61Ctl, out.BtGpio61Io, out.BtGccCbcr, out.BtGccRcgr, out.BtGccVote);
    printf("Tx[0..63]:");
    for (int i = 0; i < 64; i++) printf("%s%02x", (i%16==0)?"\n  ":" ", out.GlinkTx[i]);
    printf("\nRx[0..63]:");
    for (int i = 0; i < 64; i++) printf("%s%02x", (i%16==0)?"\n  ":" ", out.GlinkRx[i]);
    printf("\n");
    return 0;
}
