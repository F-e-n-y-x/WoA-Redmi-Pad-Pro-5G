#include <windows.h>
#include <stdio.h>
#include <stdint.h>

typedef struct { uint32_t service; uint32_t instance; } ipcr_name_t;
typedef struct {
    uint16_t sa_family;
    uint16_t pad;
    uint32_t addrtype;
    union {
        struct { uint32_t node_id; uint32_t port_id; } port_addr;
        ipcr_name_t port_name;
    };
    uint8_t reserved[28]; /* sizeof == 44 == 0x2c */
} ipcr_addr_t;

int main(void) {
    HMODULE h = LoadLibraryA("qsocketipcrum.dll");
    if (!h) { printf("LoadLibrary failed: %lu\n", GetLastError()); return 1; }
    int (*qsocket)(int, int, int) = (void *)GetProcAddress(h, "qsocket");
    int (*qclose)(int) = (void *)GetProcAddress(h, "qclose");
    int (*find_name)(int, ipcr_name_t *, ipcr_addr_t *, uint32_t *, uint32_t *, uint32_t) =
        (void *)GetProcAddress(h, "ipcr_find_name");
    int fd = qsocket(27, 2, 0);
    printf("qsocket(27,2,0) = %d\n", fd);
    if (fd < 0) return 2;

    /* Test single lookup with GetLastError diagnostic */
    {
        ipcr_name_t n = { 1, 0 };
        ipcr_addr_t addrs[8] = {0};
        uint32_t insts[8] = {0};
        uint32_t num_entries = 8;
        SetLastError(0);
        int rc = find_name(fd, &n, addrs, insts, &num_entries, 1);
        printf("diag (svc=1,inst=0): rc=%d lastErr=%lu\n", rc, GetLastError());
    }

    int found = 0;
    for (uint32_t svc = 0; svc <= 128; svc++) {
        for (uint32_t inst = 0; inst < 256; inst++) {
            ipcr_name_t n = { svc, inst };
            ipcr_addr_t addrs[8] = {0};
            uint32_t insts[8] = {0};
            uint32_t num_entries = 8;
            int rc = find_name(fd, &n, addrs, insts, &num_entries, 1);
            if (rc > 0 || (rc == 0 && num_entries > 0)) {
                printf("  svc=0x%03x inst=0x%02x rc=%d n=%u ->", svc, inst, rc, num_entries);
                for (uint32_t j = 0; j < num_entries && j < 8; j++) {
                    printf(" [node=%u port=%u inst=0x%x]",
                           addrs[j].port_addr.node_id,
                           addrs[j].port_addr.port_id,
                           insts[j]);
                }
                printf("\n");
                found++;
            }
        }
    }
    printf("Total (svc,inst) hits in 0..128 x 0..255: %d\n", found);
    qclose(fd);
    return 0;
}
