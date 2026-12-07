/* qrtr_list_linux: list every QRTR service (service, version, instance, node, port) on a Linux/Android device.
 * Oracle for comparing with Windows (qmi_probe scan). Uses the kernel name service: wildcard NEW_LOOKUP to
 * QRTR_PORT_CTRL; replies are NEW_SERVER packets, terminated by an all-zero one. Read-only. */
#include <linux/qrtr.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>

int main(void)
{
    int fd = socket(AF_QIPCRTR, SOCK_DGRAM, 0);
    if (fd < 0) { perror("socket AF_QIPCRTR"); return 1; }
    struct sockaddr_qrtr sq; socklen_t sl = sizeof(sq);
    if (getsockname(fd, (struct sockaddr *)&sq, &sl) < 0) { perror("getsockname"); return 1; }
    printf("local node %u port %u\n", sq.sq_node, sq.sq_port);
    struct timeval tv = { 3, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct qrtr_ctrl_pkt pkt; memset(&pkt, 0, sizeof(pkt));
    pkt.cmd = QRTR_TYPE_NEW_LOOKUP;                 /* service 0, instance 0 = all */
    sq.sq_port = QRTR_PORT_CTRL;
    if (sendto(fd, &pkt, sizeof(pkt), 0, (struct sockaddr *)&sq, sizeof(sq)) < 0) { perror("sendto"); return 1; }

    unsigned n = 0;
    for (;;) {
        ssize_t r = recv(fd, &pkt, sizeof(pkt), 0);
        if (r < 0) { perror("recv"); break; }
        if ((size_t)r < sizeof(pkt) || pkt.cmd != QRTR_TYPE_NEW_SERVER) continue;
        if (!pkt.server.service && !pkt.server.instance && !pkt.server.node && !pkt.server.port) break;
        printf("  svc 0x%03x ver %u inst %u -> node %u port %u\n", pkt.server.service,
               pkt.server.instance & 0xff, pkt.server.instance >> 8, pkt.server.node, pkt.server.port);
        n++;
    }
    printf("total %u\n", n);
    close(fd);
    return 0;
}
