/* qmi_linux: Android/Linux twin of qmi_probe (pdc + caps), over AF_QIPCRTR, to compare with Windows. Read-only.
 * Lookup: NEW_LOOKUP {service, instance=0} to QRTR_PORT_CTRL (filters by service). QMI header per linux qmi.h. */
#include <linux/qrtr.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>

static int fd; static struct sockaddr_qrtr me;

static int lookup(uint32_t svc, struct sockaddr_qrtr *out)
{
    int s = socket(AF_QIPCRTR, SOCK_DGRAM, 0); struct sockaddr_qrtr sq; socklen_t sl = sizeof(sq);
    getsockname(s, (struct sockaddr *)&sq, &sl);
    struct timeval tv = { 2, 0 }; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    struct qrtr_ctrl_pkt p; memset(&p, 0, sizeof(p)); p.cmd = QRTR_TYPE_NEW_LOOKUP; p.server.service = svc;
    sq.sq_port = QRTR_PORT_CTRL; sendto(s, &p, sizeof(p), 0, (struct sockaddr *)&sq, sizeof(sq));
    int found = -1;
    while (recv(s, &p, sizeof(p), 0) == sizeof(p)) {
        if (p.cmd != QRTR_TYPE_NEW_SERVER) continue;
        if (!p.server.service && !p.server.node && !p.server.port) break;
        if (p.server.service == svc && p.server.node != me.sq_node && found < 0) {
            out->sq_family = AF_QIPCRTR; out->sq_node = p.server.node; out->sq_port = p.server.port; found = 0; }
    }
    close(s); return found;
}

static void tlvs(const uint8_t *b, unsigned n)
{
    for (unsigned o = 0; o + 3 <= n;) {
        unsigned t = b[o], l = b[o + 1] | b[o + 2] << 8; if (o + 3 + l > n) break;
        printf("    TLV 0x%02x len %u:", t, l); for (unsigned i = 0; i < l && i < 64; i++) printf(" %02x", b[o + 3 + i]); printf("\n");
        o += 3 + l;
    }
}

static void q(struct sockaddr_qrtr *to, const char *what, uint16_t msg, const uint8_t *tlv, uint16_t tl, int ind)
{
    static uint16_t txn = 1; uint8_t b[512]; uint16_t id = txn++;
    b[0] = 0; b[1] = id; b[2] = id >> 8; b[3] = msg; b[4] = msg >> 8; b[5] = tl; b[6] = tl >> 8; memcpy(b + 7, tlv, tl);
    sendto(fd, b, 7 + tl, 0, (struct sockaddr *)to, sizeof(*to));
    printf("[%s]\n", what);
    for (int k = 0; k < 6; k++) {
        ssize_t r = recv(fd, b, sizeof(b), 0); if (r < 7) { printf("    timeout\n"); return; }
        uint16_t rm = b[3] | b[4] << 8, rl = b[5] | b[6] << 8;
        if (rm != msg) continue;
        if (b[0] == 2) { printf("  response:\n"); tlvs(b + 7, rl); if (!ind) return; }
        else if (b[0] == 4) { printf("  indication:\n"); tlvs(b + 7, rl); return; }
    }
}

int main(void)
{
    fd = socket(AF_QIPCRTR, SOCK_DGRAM, 0); if (fd < 0) { perror("socket"); return 1; }
    socklen_t sl = sizeof(me); getsockname(fd, (struct sockaddr *)&me, &sl);
    struct timeval tv = { 3, 0 }; setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    struct sockaddr_qrtr dms, nas, pdc;
    if (lookup(0x02, &dms) || lookup(0x03, &nas) || lookup(0x24, &pdc)) { printf("lookup failed\n"); return 2; }
    q(&dms, "DMS Get Operating Mode", 0x2d, NULL, 0, 0);
    q(&dms, "DMS Get Capabilities", 0x20, NULL, 0, 0);
    q(&dms, "DMS Get Band Capabilities", 0x45, NULL, 0, 0);
    for (uint8_t t = 0; t < 2; t++) {
        uint8_t lc[] = { 0x10, 4, 0, 0x11 + t, 0, 0, 0, 0x11, 4, 0, t, 0, 0, 0 };
        uint8_t gs[] = { 0x01, 4, 0, t, 0, 0, 0, 0x10, 4, 0, 0x22 + t, 0, 0, 0 };
        printf("== pdc type %u\n", t);
        q(&pdc, "PDC List Configs", 0x24, lc, sizeof(lc), 1);
        q(&pdc, "PDC Get Selected Config", 0x22, gs, sizeof(gs), 1);
    }
    return 0;
}
