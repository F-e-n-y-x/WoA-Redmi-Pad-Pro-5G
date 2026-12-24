/* tftp_probe: act like the modem's TFTP client against the Windows TFTP server (QcTftpKmdf, QRTR service 0x1000).
 * For each published instance, send RRQ <path> and print the reply (DATA/OACK/ERROR). Read-only.
 * TFTP opcodes (RFC 1350 + 2347): RRQ 1, WRQ 2, DATA 3, ACK 4, ERROR 5, OACK 6 — as used by Linux tqftpserv.
 * Usage: tftp_probe.exe [path ...]   default paths: modem RF module + modem.mdt */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

typedef struct { uint32_t service; uint32_t instance; } ipcr_name_t;
typedef struct { uint16_t family, pad; uint32_t type; union { struct { uint32_t node, port; } port; ipcr_name_t name; }; uint8_t reserved[28]; } ipcr_addr_t;
static int (*q_socket)(int, int, int); static int (*q_close)(int);
static int (*q_find)(int, ipcr_name_t *, ipcr_addr_t *, uint32_t *, uint32_t *, uint32_t);
static int (*q_sendto)(int, const void *, size_t, int, const ipcr_addr_t *, size_t);
static int (*q_recvfrom)(int, void *, size_t, int, ipcr_addr_t *, size_t *);
typedef struct { int fd; uint8_t buf[2048]; int len; } rx_t;
static DWORD WINAPI rx(LPVOID p) { rx_t *r = p; ipcr_addr_t a; size_t l = sizeof(a); r->len = q_recvfrom(r->fd, r->buf, sizeof(r->buf), 0, &a, &l); return 0; }

static void probe(uint32_t inst, ipcr_addr_t *to, const char *path)
{
    int fd = q_socket(27, 2, 0);
    uint8_t p[512]; int n = 0;
    p[n++] = 0; p[n++] = 1;                                   /* RRQ */
    n += sprintf((char *)p + n, "%s", path) + 1;
    n += sprintf((char *)p + n, "octet") + 1;
    n += sprintf((char *)p + n, "blksize") + 1; n += sprintf((char *)p + n, "512") + 1;
    n += sprintf((char *)p + n, "tsize") + 1;   n += sprintf((char *)p + n, "0") + 1;
    int s = q_sendto(fd, p, n, 0, to, sizeof(*to));
    rx_t r = { .fd = fd };
    HANDLE h = CreateThread(NULL, 0, rx, &r, 0, NULL);
    if (WaitForSingleObject(h, 3000) != WAIT_OBJECT_0) { printf("inst %2u port %u: send %d, NO REPLY (3 s)\n", inst, to->port.port, s); TerminateThread(h, 1); }
    else if (r.len >= 4) {
        int op = r.buf[0] << 8 | r.buf[1];
        if (op == 5) printf("inst %2u port %u: ERROR %u \"%.*s\"\n", inst, to->port.port, r.buf[2] << 8 | r.buf[3], r.len - 4, r.buf + 4);
        else if (op == 6) { printf("inst %2u port %u: OACK", inst, to->port.port); for (int i = 2; i < r.len; i++) putchar(r.buf[i] ? r.buf[i] : ' '); printf("\n"); }
        else if (op == 3) printf("inst %2u port %u: DATA block %u, %d bytes (file served)\n", inst, to->port.port, r.buf[2] << 8 | r.buf[3], r.len - 4);
        else printf("inst %2u port %u: opcode %d len %d\n", inst, to->port.port, op, r.len);
        uint8_t e[] = { 0, 5, 0, 0, 'a', 'b', 'o', 'r', 't', 0 };     /* abort the transfer politely */
        ipcr_addr_t from = *to; q_sendto(fd, e, sizeof(e), 0, &from, sizeof(from));
    } else printf("inst %2u: recv %d\n", inst, r.len);
    CloseHandle(h); q_close(fd);
}

int main(int argc, char **argv)
{
    HMODULE h = LoadLibraryA("qsocketipcrum.dll"); if (!h) { printf("no qsocketipcrum.dll\n"); return 1; }
    q_socket = (void *)GetProcAddress(h, "qsocket"); q_close = (void *)GetProcAddress(h, "qclose");
    q_find = (void *)GetProcAddress(h, "ipcr_find_name"); q_sendto = (void *)GetProcAddress(h, "qsendto"); q_recvfrom = (void *)GetProcAddress(h, "qrecvfrom");
    const char *def[] = { "/readonly/firmware/image/modem_pr/so/900_0_0.mbn", "/readonly/firmware/image/modem.mdt" };
    int np = argc > 1 ? argc - 1 : 2; const char **paths = argc > 1 ? (const char **)argv + 1 : def;
    int fd = q_socket(27, 2, 0);
    for (uint32_t inst = 1; inst <= 16; inst++) {
        ipcr_name_t nm = { 0x1000, inst }; ipcr_addr_t a[4] = {0}; uint32_t ins[4] = {0}, cnt = 4;
        if (q_find(fd, &nm, a, ins, &cnt, 1) <= 0 && cnt == 0) continue;
        a[0].family = 27; a[0].type = 0;
        for (int i = 0; i < np; i++) { printf("[%s] ", paths[i]); probe(inst, &a[0], paths[i]); }
    }
    q_close(fd);
    return 0;
}
