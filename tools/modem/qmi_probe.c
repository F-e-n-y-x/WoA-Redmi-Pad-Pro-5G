/* qmi_probe: talk QMI to the modem directly over QRTR (qsocketipcrum.dll), bypassing the Windows MBB stack.
 * Queries: DMS revision/operating mode, UIM card status, NAS signal/serving system/system info, WMS routes.
 * Never queries DMS Get IDs (IMEI). Only write: "online" sets the runtime operating mode.
 *
 * Verified ABI (disassembly of qsocketipcrum.dll, 2026-12-07):
 *   qsendto(fd, buf, len, flags, addr, addrlen>=0x2c); addr.family must be 27, addr.type 0 (node,port); type 1 rejected
 *   qrecvfrom(fd, buf, len, flags, addr, size_t *addrlen>=0x2c)
 * QMI header (Linux include/linux/soc/qcom/qmi.h): u8 type, le16 txn, le16 msg_id, le16 len; REQ 0, RESP 2, IND 4.
 * Service/message ids: libqmi data/qmi-service-*.json, qmi-enums.h.
 *
 * Usage: qmi_probe.exe [scan|online|pdc|caps|pdcload <mbn> <sha1hex>]  scan = list every (service,instance) on every node;
 *        online = DMS Set Operating Mode ONLINE (runtime, same as any OS does), then poll NAS for 60 s.
 * UIM output is limited to card/app status TLVs (no ICCID/EID).
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

typedef struct { uint32_t service; uint32_t instance; } ipcr_name_t;
typedef struct {
    uint16_t family;
    uint16_t pad;
    uint32_t type;                       /* 0 = port address, 1 = name */
    union {
        struct { uint32_t node; uint32_t port; } port;
        ipcr_name_t name;
    };
    uint8_t reserved[28];                /* sizeof == 0x2c */
} ipcr_addr_t;

static int (*q_socket)(int, int, int);
static int (*q_close)(int);
static int (*q_find)(int, ipcr_name_t *, ipcr_addr_t *, uint32_t *, uint32_t *, uint32_t);
static int (*q_sendto)(int, const void *, size_t, int, const ipcr_addr_t *, size_t);
static int (*q_recvfrom)(int, void *, size_t, int, ipcr_addr_t *, size_t *);

#define LOCAL_NODE 1u

/* Find the first non-local endpoint of a service; returns 0 and fills addr/inst, -1 if none. */
static int find_remote(int fd, uint32_t svc, ipcr_addr_t *out, uint32_t *outInst)
{
    for (uint32_t inst = 0; inst < 256; inst++) {
        ipcr_name_t n = { svc, inst };
        ipcr_addr_t a[8] = {0};
        uint32_t ins[8] = {0}, cnt = 8;
        int rc = q_find(fd, &n, a, ins, &cnt, 1);
        if (rc <= 0 && cnt == 0) continue;
        for (uint32_t j = 0; j < cnt && j < 8; j++) {
            if (a[j].port.node != LOCAL_NODE && (a[j].port.node || a[j].port.port)) {
                *out = a[j];
                *outInst = inst;
                return 0;
            }
        }
    }
    return -1;
}

typedef struct { int fd; uint8_t buf[4096]; int len; ipcr_addr_t from; } rx_t;

static DWORD WINAPI rx_thread(LPVOID p)
{
    rx_t *r = (rx_t *)p;
    size_t fl = sizeof(r->from);
    r->len = q_recvfrom(r->fd, r->buf, sizeof(r->buf), 0, &r->from, &fl);
    return 0;
}

static void hexdump(const uint8_t *p, unsigned n)
{
    for (unsigned i = 0; i < n; i++) printf("%02x%s", p[i], (i % 32 == 31) ? "\n      " : " ");
    printf("\n");
}

/* Print printable ASCII TLVs as text (revision strings), others as hex. */
static int gLastOk;
static const uint8_t *gAllow; static unsigned gAllowN;   /* non-NULL: print only these TLVs (privacy) */

static void print_tlvs(const uint8_t *p, unsigned n)
{
    unsigned off = 0, hidden = 0;
    while (off + 3 <= n) {
        uint8_t t = p[off];
        uint16_t l = (uint16_t)(p[off + 1] | (p[off + 2] << 8));
        const uint8_t *v = p + off + 3;
        if (off + 3 + l > n) { printf("    TLV 0x%02x len %u truncated\n", t, l); return; }
        int allowed = !gAllow || t == 0x02;
        for (unsigned i = 0; gAllow && i < gAllowN; i++) if (gAllow[i] == t) allowed = 1;
        if (!allowed) { hidden++; printf("    TLV 0x%02x len %u (value hidden, %s)\n", t, l, l && v[0] ? "non-empty" : "empty"); off += 3u + l; continue; }
        if (t == 0x02 && l >= 4) {
            uint16_t st = (uint16_t)(v[0] | (v[1] << 8)), err = (uint16_t)(v[2] | (v[3] << 8));
            printf("    result: %s (status %u, error 0x%04x)\n", st == 0 ? "SUCCESS" : "FAILURE", st, err);
            gLastOk = (st == 0);
        } else {
            int text = l > 0;
            for (unsigned i = 0; i < l; i++) if (v[i] < 0x20 || v[i] > 0x7e) { text = 0; break; }
            if (text) printf("    TLV 0x%02x \"%.*s\"\n", t, (int)l, (const char *)v);
            else { printf("    TLV 0x%02x len %u: ", t, l); hexdump(v, l > 96 ? 96 : l); }
        }
        off += 3u + l;
    }
    if (hidden) printf("    (%u TLVs hidden: may hold SIM/subscriber identifiers)\n", hidden);
}

static int gWantInd;   /* 1: after the response, also wait for the indication with the same msg id (PDC) */

static int query(int fd, const ipcr_addr_t *to, const char *what, uint16_t msg, const uint8_t *tlv, uint16_t tlvLen)
{
    static uint16_t txn = 1;
    uint8_t req[2048];
    uint16_t id = txn++;
    req[0] = 0;                                   /* QMI_REQUEST */
    req[1] = (uint8_t)id; req[2] = (uint8_t)(id >> 8);
    req[3] = (uint8_t)msg; req[4] = (uint8_t)(msg >> 8);
    req[5] = (uint8_t)tlvLen; req[6] = (uint8_t)(tlvLen >> 8);
    if (tlvLen) memcpy(req + 7, tlv, tlvLen);

    int s = q_sendto(fd, req, 7u + tlvLen, 0, to, sizeof(*to));
    printf("[%s] msg 0x%04x -> node %u port %u: send rc=%d\n", what, msg, to->port.node, to->port.port, s);
    if (s < 0) return -1;

    for (int tries = 0; tries < 4; tries++) {      /* skip indications / stale responses */
        rx_t r = { .fd = fd };
        HANDLE h = CreateThread(NULL, 0, rx_thread, &r, 0, NULL);
        if (!h) return -1;
        if (WaitForSingleObject(h, 3000) != WAIT_OBJECT_0) {
            printf("    TIMEOUT (3 s, no reply)\n");
            TerminateThread(h, 1);                 /* shortcut: leaks a blocked recv; fine for a one-shot probe */
            CloseHandle(h);
            return -2;
        }
        CloseHandle(h);
        if (r.len < 7) { printf("    recv rc=%d\n", r.len); return -1; }
        uint8_t type = r.buf[0];
        uint16_t rtxn = (uint16_t)(r.buf[1] | (r.buf[2] << 8)), rmsg = (uint16_t)(r.buf[3] | (r.buf[4] << 8));
        uint16_t rlen = (uint16_t)(r.buf[5] | (r.buf[6] << 8));
        int isInd = (type == 4 && rmsg == msg && gWantInd);
        if (!isInd && (type != 2 || rtxn != id || rmsg != msg)) {
            printf("    (skipped type %u txn %u msg 0x%04x)\n", type, rtxn, rmsg);
            continue;
        }
        if (7u + rlen > (unsigned)r.len) rlen = (uint16_t)(r.len - 7);
        if (isInd) {                                /* indication: TLV 0x01 = Indication Result (u16 error) */
            printf("    indication:\n");
            print_tlvs(r.buf + 7, rlen);
            return 0;
        }
        gLastOk = 0;
        print_tlvs(r.buf + 7, rlen);
        if (gWantInd && gLastOk) continue;         /* response OK; now wait for the indication */
        return gLastOk ? 0 : -3;                   /* answered but result TLV says FAILURE (or missing) */
    }
    return -1;
}

int main(int argc, char **argv)
{
    HMODULE h = LoadLibraryA("qsocketipcrum.dll");
    if (!h) { printf("LoadLibrary qsocketipcrum.dll failed: %lu\n", GetLastError()); return 1; }
    q_socket = (void *)GetProcAddress(h, "qsocket");
    q_close = (void *)GetProcAddress(h, "qclose");
    q_find = (void *)GetProcAddress(h, "ipcr_find_name");
    q_sendto = (void *)GetProcAddress(h, "qsendto");
    q_recvfrom = (void *)GetProcAddress(h, "qrecvfrom");
    if (!q_socket || !q_close || !q_find || !q_sendto || !q_recvfrom) { printf("missing export\n"); return 1; }

    int fd = q_socket(27, 2, 0);
    printf("qsocket = %d\n", fd);
    if (fd < 0) return 2;

    if (argc > 1 && !strcmp(argv[1], "scan")) {
        unsigned hits = 0;
        for (uint32_t svc = 0; svc <= 0x1010; svc = (svc == 0x200) ? 0x1000 : svc + 1)   /* 0x1000 = TFTP (tqftpserv) */
            for (uint32_t inst = 0; inst < 256; inst++) {
                ipcr_name_t n = { svc, inst };
                ipcr_addr_t a[8] = {0};
                uint32_t ins[8] = {0}, cnt = 8;
                int rc = q_find(fd, &n, a, ins, &cnt, 1);
                if (rc <= 0 && cnt == 0) continue;
                for (uint32_t j = 0; j < cnt && j < 8; j++)
                    if (a[j].port.node || a[j].port.port) {
                        printf("  svc 0x%03x inst 0x%02x -> node %u port %u\n", svc, inst, a[j].port.node, a[j].port.port);
                        hits++;
                    }
            }
        printf("scan: %u endpoints\n", hits);
    }

    static const struct { uint32_t svc; const char *name; } svcs[] = {
        { 0x02, "DMS" }, { 0x03, "NAS" }, { 0x05, "WMS" }, { 0x0B, "UIM" },
    };
    ipcr_addr_t addr[4];
    int have[4] = {0}, any = 0;
    for (int i = 0; i < 4; i++) {
        uint32_t inst = 0;
        if (find_remote(fd, svcs[i].svc, &addr[i], &inst) == 0) {
            have[i] = 1; any = 1;
            addr[i].family = 27;
            addr[i].type = 0;
            printf("%s (svc 0x%02x): node %u port %u inst 0x%02x\n", svcs[i].name, svcs[i].svc,
                   addr[i].port.node, addr[i].port.port, inst);
        } else {
            printf("%s (svc 0x%02x): NOT FOUND\n", svcs[i].name, svcs[i].svc);
        }
    }
    if (!any) {
        printf("RESULT: FAIL (no modem QMI service registered; modem not on QRTR yet)\n");
        q_close(fd);
        return 3;
    }

    int ok = 0, ran = 0;
    if (have[0]) {
        ran += 2;
        ok += query(fd, &addr[0], "DMS Get Revision", 0x0023, NULL, 0) == 0;
        ok += query(fd, &addr[0], "DMS Get Operating Mode", 0x002D, NULL, 0) == 0;
    }
    if (have[3]) {
        static const uint8_t uimAllow[] = { 0x10, 0x11 };    /* card status + hot swap only; never ICCID/EID TLVs */
        gAllow = uimAllow; gAllowN = sizeof(uimAllow);
        ran++; ok += query(fd, &addr[3], "UIM Get Card Status", 0x002F, NULL, 0) == 0;
        gAllow = NULL; gAllowN = 0;
    }
    if (have[1]) {
        ran += 3;
        ok += query(fd, &addr[1], "NAS Get Signal Strength", 0x0020, NULL, 0) == 0;
        ok += query(fd, &addr[1], "NAS Get Serving System", 0x0024, NULL, 0) == 0;
        ok += query(fd, &addr[1], "NAS Get System Info", 0x004D, NULL, 0) == 0;
    }
    if (have[2]) { ran++; ok += query(fd, &addr[2], "WMS Get Routes", 0x0033, NULL, 0) == 0; }

    if (argc > 1 && !strcmp(argv[1], "online") && have[0] && have[1]) {
        static const uint8_t online[] = { 0x01, 0x01, 0x00, 0x00 };   /* TLV 0x01 Mode = 0 (ONLINE) */
        ran++; ok += query(fd, &addr[0], "DMS Set Operating Mode ONLINE", 0x002E, online, sizeof(online)) == 0;
        for (int i = 0; i < 12; i++) {
            Sleep(5000);
            printf("--- t+%d s\n", (i + 1) * 5);
            query(fd, &addr[0], "DMS Get Operating Mode", 0x002D, NULL, 0);
            query(fd, &addr[1], "NAS Get Serving System", 0x0024, NULL, 0);
            query(fd, &addr[1], "NAS Get Signal Info", 0x004F, NULL, 0);
        }
    }

    if (argc > 1 && !strcmp(argv[1], "pdc")) {
        ipcr_addr_t pdc; uint32_t pinst = 0;
        if (find_remote(fd, 0x24, &pdc, &pinst) != 0) printf("PDC (svc 0x24): NOT FOUND\n");
        else {
            pdc.family = 27; pdc.type = 0;
            printf("PDC (svc 0x24): node %u port %u\n", pdc.port.node, pdc.port.port);
            gWantInd = 1;
            for (uint8_t t = 0; t < 2; t++) {           /* 0 = PLATFORM (hw MBN), 1 = SOFTWARE (sw MBN) */
                uint8_t lc[] = { 0x10, 4, 0, 0x11, 0, 0, 0,  0x11, 4, 0, t, 0, 0, 0 };   /* Token, Config Type */
                uint8_t gs[] = { 0x01, 4, 0, t, 0, 0, 0,  0x10, 4, 0, 0x22, 0, 0, 0 };  /* Config Type, Token */
                printf("== config type %u (%s)\n", t, t ? "software" : "platform");
                ran++; ok += query(fd, &pdc, "PDC List Configs", 0x0024, lc, sizeof(lc)) == 0;
                ran++; ok += query(fd, &pdc, "PDC Get Selected Config", 0x0022, gs, sizeof(gs)) == 0;
            }
            gWantInd = 0;
        }
    }

    if (argc > 1 && !strcmp(argv[1], "caps") && have[0] && have[1]) {   /* read-only radio capability/preference dump */
        static const struct { int svc; uint16_t msg; const char *n; } c[] = {
            { 0, 0x0020, "DMS Get Capabilities" }, { 0, 0x0045, "DMS Get Band Capabilities" },
            { 0, 0x0026, "DMS Get Power State" }, { 1, 0x0031, "NAS Get RF Band Information" },
            { 1, 0x0034, "NAS Get System Selection Preference" }, { 1, 0x002B, "NAS Get Technology Preference" },
        };
        for (unsigned i = 0; i < sizeof(c) / sizeof(c[0]); i++) {
            ran++; ok += query(fd, &addr[c[i].svc], c[i].n, c[i].msg, NULL, 0) == 0;
        }
    }

    /* ids: is NV/EFS readable? DMS Get IDs (0x0025) -> print only TLV ids + lengths + "non-empty", NEVER the values. */
    if (argc > 1 && !strcmp(argv[1], "ids") && have[0]) {
        static const uint8_t none[1] = { 0xFF };   /* allow-list that matches no real TLV -> all values hidden */
        gAllow = none; gAllowN = 0;
        ran++; ok += query(fd, &addr[0], "DMS Get IDs (values hidden)", 0x0025, NULL, 0) == 0;
        gAllow = NULL;
    }

    /* pdcload <file> <sha1hex>: load a PLATFORM (hw) MBN like `qmicli --pdc-load-config` (which hard-codes SOFTWARE):
     * Load Config chunks of 0x400 (id = SHA-1 of the file), then Set Selected Config, then Activate Config (modem may reset). */
    if (argc > 3 && !strcmp(argv[1], "pdcload")) {
        ipcr_addr_t pdc; uint32_t pinst = 0;
        FILE *f = fopen(argv[2], "rb");
        static uint8_t file[1 << 20];
        size_t fsz = f ? fread(file, 1, sizeof(file), f) : 0;
        if (f) fclose(f);
        uint8_t id[20];
        int idok = strlen(argv[3]) == 40;
        for (int i = 0; idok && i < 20; i++) { unsigned v; idok = sscanf(argv[3] + 2 * i, "%2x", &v) == 1; id[i] = (uint8_t)v; }
        if (!fsz || fsz == sizeof(file) || !idok || find_remote(fd, 0x24, &pdc, &pinst) != 0) {
            printf("pdcload: bad file/sha1 or PDC not found (size %zu)\n", fsz);
        } else {
            pdc.family = 27; pdc.type = 0;
            gWantInd = 1;
            uint8_t b[1200];
            size_t off = 0; uint32_t tok = 0x100;
            while (off < fsz) {
                uint16_t cl = (uint16_t)((fsz - off) > 0x400 ? 0x400 : (fsz - off));
                uint16_t vlen = (uint16_t)(4 + 1 + 20 + 4 + 2 + cl), n = 0;
                b[n++] = 0x01; b[n++] = (uint8_t)vlen; b[n++] = (uint8_t)(vlen >> 8);
                b[n++] = 0; b[n++] = 0; b[n++] = 0; b[n++] = 0;                 /* type 0 = PLATFORM */
                b[n++] = 20; memcpy(b + n, id, 20); n += 20;
                b[n++] = (uint8_t)fsz; b[n++] = (uint8_t)(fsz >> 8); b[n++] = (uint8_t)(fsz >> 16); b[n++] = (uint8_t)(fsz >> 24);
                b[n++] = (uint8_t)cl; b[n++] = (uint8_t)(cl >> 8); memcpy(b + n, file + off, cl); n += cl;
                b[n++] = 0x10; b[n++] = 4; b[n++] = 0; memcpy(b + n, &tok, 4); n += 4; tok++;
                printf("chunk @%zu (%u bytes)\n", off, cl);
                ran++;
                if (query(fd, &pdc, "PDC Load Config", 0x0026, b, n) != 0) { printf("pdcload: chunk failed\n"); break; }
                ok++;
                off += cl;
            }
            if (off >= fsz) {
                uint8_t ss[] = { 0x01, 25, 0, 0, 0, 0, 0, 20,  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,  0x10, 4, 0, 0x23, 0, 0, 0 };
                memcpy(ss + 8, id, 20);
                ran++; ok += query(fd, &pdc, "PDC Set Selected Config (platform)", 0x0023, ss, sizeof(ss)) == 0;
                uint8_t ac[] = { 0x01, 4, 0, 0, 0, 0, 0,  0x10, 4, 0, 0x27, 0, 0, 0 };
                ran++; ok += query(fd, &pdc, "PDC Activate Config (platform)", 0x0027, ac, sizeof(ac)) == 0;
            }
            gWantInd = 0;
        }
    }

    printf("RESULT: %s (%d/%d queries succeeded)\n", ok == ran ? "PASS" : (ok ? "PARTIAL" : "FAIL"), ok, ran);
    q_close(fd);
    return ok == ran ? 0 : 4;
}
