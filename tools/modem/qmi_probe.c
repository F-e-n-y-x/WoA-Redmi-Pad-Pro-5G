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
 * Usage: qmi_probe.exe [scan|online|pdc|caps|ids|sysinfo|slots|uimcfg|provision [cs]|deprovision [0|2]|sms [s]|smsraw <pdu>|msisdn|ipasvc [s] [init]|csonly|datacentric|voicecentric|pdcload <mbn> <sha1hex>]  scan = list every (service,instance) on every node;
 *        online = DMS Set Operating Mode ONLINE (runtime, same as any OS does), then poll NAS for 60 s.
 * UIM output is limited to card/app status TLVs (no ICCID/EID).
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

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
static int (*q_bind)(int, const ipcr_addr_t *, size_t);

#define LOCAL_NODE 1u

/* Find the first non-local endpoint of a service; returns 0 and fills addr/inst, -1 if none. */
static int find_remote(int fd, uint32_t svc, ipcr_addr_t *out, uint32_t *outInst)
{
    static const uint32_t pref[] = { 0x201, 0x200, 0x101, 0x100 };
    for (unsigned p = 0; p < sizeof(pref) / sizeof(pref[0]); p++) {
        ipcr_name_t n = { svc, pref[p] };
        ipcr_addr_t a[8] = {0};
        uint32_t ins[8] = {0}, cnt = 8;
        int rc = q_find(fd, &n, a, ins, &cnt, 1);
        if (rc > 0 || cnt) {
            for (uint32_t j = 0; j < cnt && j < 8; j++) {
                if (a[j].port.node != LOCAL_NODE && (a[j].port.node || a[j].port.port)) {
                    *out = a[j];
                    *outInst = ins[j] ? ins[j] : pref[p];
                    return 0;
                }
            }
        }
    }
    for (uint32_t inst = 0; inst < 256; inst++) {
        ipcr_name_t n = { svc, inst };
        ipcr_addr_t a[8] = {0};
        uint32_t ins[8] = {0}, cnt = 8;
        int rc = q_find(fd, &n, a, ins, &cnt, 1);
        if (rc <= 0 && cnt == 0) continue;
        for (uint32_t j = 0; j < cnt && j < 8; j++) {
            if (a[j].port.node != LOCAL_NODE && (a[j].port.node || a[j].port.port)) {
                *out = a[j];
                *outInst = ins[j] ? ins[j] : inst;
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

static DWORD gQueryMs = 3000;   /* reply wait per try; INIT_DRIVER: upstream waits up to 60 s */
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
        if (WaitForSingleObject(h, gQueryMs) != WAIT_OBJECT_0) {
            printf("    TIMEOUT (%u ms, no reply)\n", (unsigned)gQueryMs);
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

typedef struct { int fd; int srv; ipcr_addr_t ms; ipcr_addr_t to; uint8_t t[200]; unsigned n; } ipa_init_ctx_t;

static DWORD WINAPI ipa_init_thread(LPVOID p)
{
    ipa_init_ctx_t *c = (ipa_init_ctx_t *)p;
    gQueryMs = 15000;
    int qr = -1;
    for (int try = 0; try < 3; try++) {
        qr = query(c->fd, &c->ms, "IPA INIT_DRIVER", 0x21, c->t, (uint16_t)c->n);
        if (qr == 0 || qr == -3) break;
        Sleep(2000);
    }
    gQueryMs = 3000;
    if (qr == 0) {
        uint8_t ind[14] = { 4, 1, 0, 0x22, 0, 7, 0, 0x02, 4, 0, 0, 0, 0, 0 };   /* INIT_COMPLETE ind, status ok */
        printf("  INIT_DRIVER rc=0; INIT_COMPLETE ind rc=%d\n", q_sendto(c->srv, ind, sizeof(ind), 0, &c->to, sizeof(c->to)));
    } else {
        printf("  INIT_DRIVER rc=%d; skipping INIT_COMPLETE ind\n", qr);
    }
    free(c);
    return 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);   /* live output over ssh */
    HMODULE h = LoadLibraryA("qsocketipcrum.dll");
    if (!h) { printf("LoadLibrary qsocketipcrum.dll failed: %lu\n", GetLastError()); return 1; }
    q_socket = (void *)GetProcAddress(h, "qsocket");
    q_close = (void *)GetProcAddress(h, "qclose");
    q_find = (void *)GetProcAddress(h, "ipcr_find_name");
    q_sendto = (void *)GetProcAddress(h, "qsendto");
    q_recvfrom = (void *)GetProcAddress(h, "qrecvfrom");
    q_bind = (void *)GetProcAddress(h, "qbind");
    if (!q_socket || !q_close || !q_find || !q_sendto || !q_recvfrom) { printf("missing export\n"); return 1; }

    int fd = q_socket(27, 2, 0);
    printf("qsocket = %d\n", fd);
    if (fd < 0) return 2;

    /* ipasvc [s]: IPA QMI handshake probe (no IPA hardware access). Look up the modem's IPA service (0x31; instance
     * field = version | instance << 8, modem = instance 2), publish the AP side (0x31, version 1 instance 1) with qbind,
     * then log every message the modem sends (ids only) and answer requests with a bare success. Linux ipa_qmi.c msgs:
     * 0x20 INDICATION_REGISTER, 0x21 INIT_DRIVER, 0x22 INIT_COMPLETE ind, 0x35 DRIVER_INIT_COMPLETE. */
    if (argc > 1 && !strcmp(argv[1], "ipasvc")) {
        int secs = argc > 2 ? atoi(argv[2]) : 90, doInit = argc > 3 && !strcmp(argv[3], "init");
        static const uint32_t insts[] = { 0x201, 0x101, 0x001, 0x002, 0x200, 0x100 };
        for (unsigned i = 0; i < sizeof(insts) / sizeof(insts[0]); i++) {
            ipcr_name_t nm = { 0x31, insts[i] }; ipcr_addr_t a2[4] = {0}; uint32_t in2[4] = {0}, cnt = 4;
            int rc = q_find(fd, &nm, a2, in2, &cnt, 1);
            if (rc > 0 || cnt) for (uint32_t j = 0; j < cnt && j < 4; j++) if (a2[j].port.node || a2[j].port.port)
                printf("svc 0x31 inst 0x%03x -> node %u port %u\n", insts[i], a2[j].port.node, a2[j].port.port);
        }
        int srv = q_socket(27, 2, 0);
        ipcr_addr_t me = {0}; me.family = 27; me.type = 1; me.name.service = 0x31; me.name.instance = 0x101;
        int b = q_bind ? q_bind(srv, &me, sizeof(me)) : -99;
        printf("qbind(0x31, 0x101) = %d; listening %d s\n", b, secs);
        DWORD end = GetTickCount() + (DWORD)secs * 1000;
        while (b >= 0 && GetTickCount() < end) {
            rx_t r = { .fd = srv }; HANDLE th = CreateThread(NULL, 0, rx_thread, &r, 0, NULL);
            if (WaitForSingleObject(th, 5000) != WAIT_OBJECT_0) { TerminateThread(th, 1); CloseHandle(th); continue; }
            CloseHandle(th);
            if (r.len < 7) { printf("recv %d\n", r.len); continue; }
            uint8_t type = r.buf[0]; uint16_t txn = (uint16_t)(r.buf[1] | r.buf[2] << 8), msg = (uint16_t)(r.buf[3] | r.buf[4] << 8), len = (uint16_t)(r.buf[5] | r.buf[6] << 8);
            printf("from node %u port %u: type %u txn %u msg 0x%04x len %u\n", r.from.port.node, r.from.port.port, type, txn, msg, len);
            if (len > 0 && 7u + len <= (unsigned)r.len) {
                const uint8_t *oldAllow = gAllow; unsigned oldN = gAllowN;
                gAllow = NULL; gAllowN = 0;
                print_tlvs(r.buf + 7, len);
                gAllow = oldAllow; gAllowN = oldN;
            }
            if (type == 0) {   /* request -> success response */
                uint8_t rsp[14] = { 2, (uint8_t)txn, (uint8_t)(txn >> 8), (uint8_t)msg, (uint8_t)(msg >> 8), 7, 0, 0x02, 4, 0, 0, 0, 0, 0 };
                ipcr_addr_t to = r.from; to.family = 27; to.type = 0;
                printf("  -> success response rc=%d\n", q_sendto(srv, rsp, sizeof(rsp), 0, &to, sizeof(to)));
                if (msg == 0x20 && doInit) {   /* modem registered: INIT_DRIVER to its server, then INIT_COMPLETE ind */
                    ipcr_addr_t ms; uint32_t mi = 0;
                    if (find_remote(fd, 0x31, &ms, &mi) != 0) { printf("  modem IPA server not found\n"); continue; }
                    ms.family = 27; ms.type = 0;
                    printf("  modem IPA server: node %u port %u inst 0x%x\n", ms.port.node, ms.port.port, mi);
                    /* v5.2 SRAM layout (upstream ipa_data-v5.2.c), M = 0 (Android gen_reg: SHARED_MEM_RESTRICTED 0) */
                    uint8_t t[200]; unsigned n = 0;
                    #define TLV32(ty, v) do { t[n++] = (ty); t[n++] = 4; t[n++] = 0; uint32_t x_ = (v); memcpy(t + n, &x_, 4); n += 4; } while (0)
                    #define TLV2(ty, a, b) do { t[n++] = (ty); t[n++] = 8; t[n++] = 0; uint32_t x_[2] = { (a), (b) }; memcpy(t + n, x_, 8); n += 8; } while (0)
                    TLV32(0x10, 3);                  /* platform MSM_ANDROID */
                    TLV2(0x11, 0x708, 0x947);        /* modem header */
                    TLV2(0x12, 0x528, 10); TLV2(0x13, 0x668, 10);
                    TLV32(0x14, 0x308); TLV32(0x15, 0x408);
                    TLV2(0x16, 0x2898, 0xD48);       /* modem mem */
                    TLV32(0x17, 18);                 /* ctrl_comm_dest_end_pt = AP_MODEM_RX */
                    t[n++] = 0x18; t[n++] = 1; t[n++] = 0; t[n++] = 1;   /* skip_uc_load = 1 (test if INIT_DRIVER hangs on uC load) */
                    TLV2(0x19, 0xB40, 0x165F);       /* modem proc ctx */
                    TLV2(0x1B, 0x488, 10); TLV2(0x1C, 0x5C8, 10);
                    TLV32(0x1D, 0x288); TLV32(0x1E, 0x388);
                    TLV32(0x1F, 0x1868); TLV32(0x20, 0x60);
                    TLV32(0x21, 0x2870); TLV32(0x22, 0x20);
                    ipa_init_ctx_t *ctx = calloc(1, sizeof(*ctx));
                    if (ctx) {
                        ctx->fd = fd; ctx->srv = srv; ctx->ms = ms; ctx->to = to;
                        memcpy(ctx->t, t, n); ctx->n = n;
                        HANDLE ith = CreateThread(NULL, 0, ipa_init_thread, ctx, 0, NULL);
                        if (ith) CloseHandle(ith); else free(ctx);
                    }
                }
            }
        }
        q_close(srv);
    }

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

    /* slots / uimcfg / provision: UIM slot status (no ICCID printed), auto-selection config, and activate provisioning
     * sessions (card 1 USIM -> primary GW, card 2 USIM -> secondary GW) like Android's RIL does in DSDS. */
    if (argc > 1 && (!strcmp(argv[1], "slots") || !strcmp(argv[1], "uimcfg") || !strcmp(argv[1], "provision")) && have[3]) {
        if (!strcmp(argv[1], "slots")) {
            uint8_t req[7] = { 0, 0x61, 0, 0x47, 0, 0, 0 }; q_sendto(fd, req, 7, 0, &addr[3], sizeof(addr[3]));
            rx_t r = { .fd = fd }; HANDLE th = CreateThread(NULL, 0, rx_thread, &r, 0, NULL);
            if (WaitForSingleObject(th, 3000) == WAIT_OBJECT_0 && r.len > 7) {
                const uint8_t *b = r.buf + 7; unsigned n = (unsigned)r.len - 7;
                for (unsigned off = 0; off + 3 <= n;) { uint8_t t = b[off]; uint16_t l = (uint16_t)(b[off+1] | b[off+2] << 8); const uint8_t *v = b + off + 3;
                    if (t == 0x02 && l >= 4) printf("result %u error 0x%04x\n", v[0] | v[1] << 8, v[2] | v[3] << 8);
                    if (t == 0x10 && l >= 1) { unsigned c = v[0], o = 1;
                        for (unsigned i = 0; i < c && o + 10 <= l; i++) { uint32_t cs = v[o] | v[o+1] << 8, ss = v[o+4] | v[o+5] << 8; uint8_t ls = v[o+8], il = v[o+9];
                            printf("physical slot %u: card %s, slot %s, logical slot %u (ICCID %u bytes, hidden)\n", i + 1,
                                   cs == 2 ? "PRESENT" : cs == 1 ? "ABSENT" : "unknown", ss ? "ACTIVE" : "inactive", ls, il); o += 10u + il; } }
                    off += 3u + l; }
            } else TerminateThread(th, 1);
            CloseHandle(th);
        } else if (!strcmp(argv[1], "uimcfg")) {
            static const uint8_t m[] = { 0x10, 4, 0, 0x07, 0, 0, 0 };
            static const uint8_t allow[] = { 0x10, 0x12 }; gAllow = allow; gAllowN = sizeof(allow);
            query(fd, &addr[3], "UIM Get Configuration (0x10 auto-selection, 0x12 halt subscription)", 0x003A, m, sizeof(m));
            gAllow = NULL;
        } else {   /* provision */
            uint8_t req[7] = { 0, 0x62, 0, 0x2F, 0, 0, 0 }; q_sendto(fd, req, 7, 0, &addr[3], sizeof(addr[3]));
            rx_t r = { .fd = fd }; HANDLE th = CreateThread(NULL, 0, rx_thread, &r, 0, NULL);
            int got = WaitForSingleObject(th, 3000) == WAIT_OBJECT_0 && r.len > 7; if (!got) TerminateThread(th, 1); CloseHandle(th);
            const uint8_t *cs = NULL; unsigned csl = 0;
            for (unsigned off = 0; got && off + 3 <= (unsigned)r.len - 7;) { const uint8_t *b = r.buf + 7; uint16_t l = (uint16_t)(b[off+1] | b[off+2] << 8);
                if (b[off] == 0x10) { cs = b + off + 3; csl = l; } off += 3u + l; }
            if (!cs || csl < 9) { printf("provision: no card status\n"); }
            else { unsigned o = 8, cards = cs[o++];
                printf("card status: %u card(s), primary GW index %02x%02x, secondary GW index %02x%02x\n", cards, cs[1], cs[0], cs[5], cs[4]);
                for (unsigned c = 0; c < cards && o + 6 <= csl; c++) {
                    uint8_t cstate = cs[o]; unsigned apps = cs[o + 5]; o += 6;
                    for (unsigned a2 = 0; a2 < apps && o + 7 <= csl; a2++) {
                        uint8_t type = cs[o], st = cs[o + 1], al = cs[o + 6]; const uint8_t *aid = cs + o + 7;
                        printf("card %u (state %u) app %u: type %u state %u aid %u bytes\n", c, cstate, a2, type, st, al);
                        if (type == 2 && a2 == 0) {   /* first USIM of the card */
                            uint8_t t[64]; unsigned k = 0; uint8_t session = c == 0 ? 0 : 2;   /* primary GW / secondary GW */
                            t[k++] = 0x01; t[k++] = 2; t[k++] = 0; t[k++] = session; t[k++] = 1;
                            t[k++] = 0x10; t[k++] = (uint8_t)(2 + al); t[k++] = 0; t[k++] = (uint8_t)(c + 1); t[k++] = al; memcpy(t + k, aid, al); k += al;
                            char nm[64]; sprintf(nm, "UIM Change Provisioning Session (card %u -> %s)", c + 1, session ? "secondary GW" : "primary GW");
                            ran++; ok += query(fd, &addr[3], nm, 0x0038, t, (uint16_t)k) == 0;
                            if (argc > 2 && !strcmp(argv[2], "cs") && c == 0) {   /* race the data setup: CS-only right after activation */
                                static const uint8_t cs[] = { 0x17, 1, 0, 0,  0x18, 4, 0, 0, 0, 0, 0,  0x11, 2, 0, 0x0C, 0 };
                                for (int tries = 0; tries < 10; tries++) {
                                    query(fd, &addr[1], "NAS Set SSP (CS only, GSM+UMTS) after activation", 0x0033, cs, sizeof(cs));
                                    static const uint8_t al[] = { 0x11, 0x18 }; gAllow = al; gAllowN = sizeof(al);
                                    query(fd, &addr[1], "NAS Get SSP", 0x0034, NULL, 0); gAllow = NULL;
                                    Sleep(500);
                                }
                            }
                        }
                        o += 7u + al + 7u;
                    }
                }
            }
        }
    }

    /* deprovision [0|2]: UIM Change Provisioning Session, activate = 0 (default session 0 = primary GW = card 1). */
    if (argc > 1 && !strcmp(argv[1], "deprovision") && have[3]) {
        uint8_t t[5] = { 0x01, 2, 0, (uint8_t)(argc > 2 ? atoi(argv[2]) : 0), 0 };
        ran++; ok += query(fd, &addr[3], "UIM Change Provisioning Session (deactivate)", 0x0038, t, sizeof(t)) == 0;
    }

    /* msisdn: DMS Get MSISDN (0x0024) -> the active SIM's own number, printed to stdout only (never log it). */
    if (argc > 1 && !strcmp(argv[1], "msisdn") && have[0]) {
        static const uint8_t allow[] = { 0x01 }; gAllow = allow; gAllowN = sizeof(allow);
        query(fd, &addr[0], "DMS Get MSISDN (screen only)", 0x0024, NULL, 0);
        gAllow = NULL;
    }

    /* smsraw <hexpdu>: WMS Raw Send (0x0020), format 6 GSM/WCDMA PP. PDU built on the PC (sms_decode.encode_submit). */
    if (argc > 2 && !strcmp(argv[1], "smsraw") && have[2]) {
        uint8_t t[300]; size_t hl = strlen(argv[2]), pl = hl / 2; unsigned k = 0;
        if (pl == 0 || pl > 250) { printf("smsraw: bad pdu\n"); }
        else {
            t[k++] = 0x01; t[k++] = (uint8_t)(3 + pl); t[k++] = 0; t[k++] = 6; t[k++] = (uint8_t)pl; t[k++] = (uint8_t)(pl >> 8);
            for (size_t i = 0; i < pl; i++) { unsigned v; sscanf(argv[2] + 2 * i, "%2x", &v); t[k++] = (uint8_t)v; }
            static const uint8_t allow[] = { 0x01, 0x12, 0x13 }; gAllow = allow; gAllowN = sizeof(allow);
            ran++; ok += query(fd, &addr[2], "WMS Raw Send (0x01 msg id, 0x12 RP/TP cause, 0x13 failure type)", 0x0020, t, (uint16_t)k) == 0;
            gAllow = NULL;
        }
    }

    /* sms [seconds]: WMS Set Event Report (new MT message), list counts on SIM/NV, then wait for a new SMS and print its raw
     * PDU (stdout only, never logged by the tools). Decode on the PC with tools/modem/sms_decode.py. */
    if (argc > 1 && !strcmp(argv[1], "sms") && have[2]) {
        int secs = argc > 2 ? atoi(argv[2]) : 300;
        static const uint8_t ev[] = { 0x10, 1, 0, 1 };
        query(fd, &addr[2], "WMS Set Event Report (new MT)", 0x0001, ev, sizeof(ev));
        for (uint8_t st = 0; st < 2; st++) {
            uint8_t lm[] = { 0x01, 1, 0, st,  0x12, 1, 0, 1 };      /* storage UIM(0)/NV(1), mode GW */
            static const uint8_t none[1] = { 0xFF }; gAllow = none; gAllowN = 0;
            printf("storage %s: ", st ? "NV" : "UIM");
            query(fd, &addr[2], "WMS List Messages (count only)", 0x0031, lm, sizeof(lm));
            gAllow = NULL;
        }
        printf("waiting %d s for a new SMS ...\n", secs);
        DWORD end = GetTickCount() + (DWORD)secs * 1000;
        while (GetTickCount() < end) {
            rx_t r = { .fd = fd }; HANDLE th = CreateThread(NULL, 0, rx_thread, &r, 0, NULL);
            if (WaitForSingleObject(th, 5000) != WAIT_OBJECT_0) { TerminateThread(th, 1); CloseHandle(th); continue; }
            CloseHandle(th);
            if (r.len < 7 || r.buf[0] != 4 || (r.buf[3] | r.buf[4] << 8) != 0x0001) continue;
            const uint8_t *b = r.buf + 7; unsigned n = (unsigned)r.len - 7;
            for (unsigned off = 0; off + 3 <= n;) {
                uint8_t t = b[off]; uint16_t l = (uint16_t)(b[off + 1] | b[off + 2] << 8); const uint8_t *v = b + off + 3;
                if (t == 0x10 && l >= 5) {
                    uint32_t idx = v[1] | v[2] << 8 | v[3] << 16 | (uint32_t)v[4] << 24;
                    printf("NEW SMS: storage %u index %u\n", v[0], idx);
                    uint8_t rr[] = { 0x01, 5, 0, v[0], (uint8_t)idx, (uint8_t)(idx >> 8), (uint8_t)(idx >> 16), (uint8_t)(idx >> 24),  0x10, 1, 0, 1 };
                    uint8_t q[32]; memcpy(q, rr, sizeof(rr));
                    uint8_t req[7 + sizeof(rr)] = { 0, 0x55, 0, 0x22, 0, sizeof(rr), 0 }; memcpy(req + 7, q, sizeof(rr));
                    q_sendto(fd, req, sizeof(req), 0, &addr[2], sizeof(addr[2]));
                    rx_t r2 = { .fd = fd }; HANDLE t2 = CreateThread(NULL, 0, rx_thread, &r2, 0, NULL);
                    if (WaitForSingleObject(t2, 3000) == WAIT_OBJECT_0 && r2.len > 7) {
                        const uint8_t *c = r2.buf + 7; unsigned m = (unsigned)r2.len - 7;
                        for (unsigned o2 = 0; o2 + 3 <= m;) { uint8_t tt = c[o2]; uint16_t ll = (uint16_t)(c[o2 + 1] | c[o2 + 2] << 8);
                            if (tt == 0x01 && ll >= 4) { const uint8_t *w = c + o2 + 3; uint16_t pl = (uint16_t)(w[2] | w[3] << 8);
                                printf("PDU tag %u format %u len %u: ", w[0], w[1], pl);
                                for (unsigned i = 0; i < pl && 4u + i < ll; i++) printf("%02X", w[4 + i]); printf("\n"); }
                            o2 += 3u + ll; }
                    } else { TerminateThread(t2, 1); printf("raw read: no reply\n"); }
                    CloseHandle(t2);
                }
                if (t == 0x11 && l >= 8) { uint16_t pl = (uint16_t)(v[6] | v[7] << 8); printf("NEW SMS (transfer-only) len %u: ", pl);
                    for (unsigned i = 0; i < pl && 8u + i < l; i++) printf("%02X", v[8 + i]); printf("\n"); }
                off += 3u + l;
            }
        }
    }

    /* csonly: NAS Set System Selection Preference, power cycle only: service domain CS_ONLY (0) + RAT GSM|UMTS (0x0C).
     * No PS attach => no default bearer => the modem never needs the (missing) IPA data path; SMS/voice over 2G/3G CS. */
    if (argc > 1 && !strcmp(argv[1], "csonly") && have[1]) {
        static const uint8_t t[] = { 0x17, 1, 0, 0,  0x18, 4, 0, 0, 0, 0, 0,  0x11, 2, 0, 0x0C, 0 };
        ran++; ok += query(fd, &addr[1], "NAS Set System Selection Preference (CS only, GSM+UMTS)", 0x0033, t, sizeof(t)) == 0;
        static const uint8_t allow[] = { 0x11, 0x18 }; gAllow = allow; gAllowN = sizeof(allow);
        query(fd, &addr[1], "NAS Get System Selection Preference (0x11 mode, 0x18 domain)", 0x0034, NULL, 0);
        gAllow = NULL;
    }

    /* datacentric: NAS Set System Selection Preference usage = DATA_CENTRIC (2) for this power cycle only (TLV 0x17 = 0).
     * Without IMS a voice-centric UE drops LTE (3GPP 24.301); data-centric keeps LTE PS-only. Restore: voicecentric. */
    if (argc > 1 && (!strcmp(argv[1], "datacentric") || !strcmp(argv[1], "voicecentric")) && have[1]) {
        uint8_t usage = !strcmp(argv[1], "datacentric") ? 2 : 1;
        uint8_t t[] = { 0x17, 1, 0, 0,  0x21, 4, 0, usage, 0, 0, 0 };
        ran++; ok += query(fd, &addr[1], "NAS Set System Selection Preference (usage)", 0x0033, t, sizeof(t)) == 0;
        query(fd, &addr[1], "NAS Get System Selection Preference", 0x0034, NULL, 0);
    }

    /* sysinfo: poll NAS Get System Info and decode LTE/NR5G service + registration reject cause (no cell/location ids). */
    if (argc > 1 && !strcmp(argv[1], "sysinfo") && have[1]) {
        for (int k = 0; k < 10; k++) {
            uint8_t req[7] = { 0, (uint8_t)(0x70 + k), 0, 0x4D, 0x00, 0, 0 };
            if (q_sendto(fd, req, 7, 0, &addr[1], sizeof(addr[1])) < 0) break;
            rx_t r = { .fd = fd }; HANDLE th = CreateThread(NULL, 0, rx_thread, &r, 0, NULL);
            if (WaitForSingleObject(th, 3000) != WAIT_OBJECT_0) { TerminateThread(th, 1); CloseHandle(th); printf("sysinfo: timeout\n"); continue; }
            CloseHandle(th);
            unsigned n = r.len > 7 ? (unsigned)r.len - 7 : 0; const uint8_t *b = r.buf + 7;
            printf("[%2d] ", k);
            for (unsigned off = 0; off + 3 <= n;) {
                uint8_t t = b[off]; uint16_t l = (uint16_t)(b[off + 1] | b[off + 2] << 8); const uint8_t *v = b + off + 3;
                if (off + 3 + l > n) break;
                if (t == 0x14 && l >= 2) printf("LTE srv %u/true %u  ", v[0], v[1]);
                if (t == 0x4A && l >= 2) printf("NR5G srv %u/true %u  ", v[0], v[1]);
                if (t == 0x19 && l >= 26) printf("LTE dom %u cap %u roam %u forb %u | reject valid %u domain %u CAUSE %u | plmn %.3s-%.3s  ",
                                                v[1], v[3], v[5], v[7], v[16], v[17], v[18], (const char *)v + 20, (const char *)v + 23);
                if (t == 0x21 && l >= 1) printf("voice-support %u  ", v[0]);
                if (t == 0x2A && l >= 4) printf("voice-domain %u  ", v[0]);
                if (t == 0x27 && l >= 4) printf("SIM-reject %u  ", v[0]);
                off += 3u + l;
            }
            printf("\n");
            Sleep(6000);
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
