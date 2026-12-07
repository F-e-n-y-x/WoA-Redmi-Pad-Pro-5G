/* Host self-check (aarch64 via qemu-user): the stock firmware fits what ruangpu.c assumes, using the same copied headers.
 * Build + run: test/fwcheck.sh. Checks: sha256 pins, GMU regions fit the 0x80000 page-table pool, the zap mbn parses with
 * metadata <= one page and a span <= the 0x2000 carveout, and the SQE size. */
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include "../RuanGmuBoard.h"
#include "../RuanGmuMmu.h"
#include "../RuanZap.h"
static unsigned char *slurp(const char *p, size_t *n)
{
	FILE *f = fopen(p, "rb"); assert(f);
	fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
	unsigned char *b = malloc(*n); assert(fread(b, 1, *n, f) == *n); fclose(f); return b;
}
int main(int argc, char **argv)
{
	char p[512]; size_t n; struct gpb_mdt m; struct ruan_pt pt; struct ruan_gmu_region r[RUAN_GMU_MAX_REGIONS];
	assert(argc == 2);
	snprintf(p, sizeof p, "%s/gmu_gen70000.bin", argv[1]);
	unsigned char *g = slurp(p, &n);
	assert(ruan_gmu_fw_ok(g, n));
	unsigned char *pool = aligned_alloc(4096, RUAN_GMU_POOL_BYTES);
	assert(!ruan_pt_init(&pt, pool, 0x880000000ull, RUAN_GMU_POOL_BYTES));
	int k = ruan_gmu_layout(&pt, g, n, r);
	assert(k > 0);
	printf("gmu: %d regions, %u of %u pool pages\n", k, pt.used, pt.pages);
	assert(ruan_gmu_cpu(&pt, r, (unsigned)k, RUAN_GMU_HFI_VA, RUAN_GMU_HFI_BYTES));
	snprintf(p, sizeof p, "%s/a710_zap.mbn", argv[1]);
	unsigned char *z = slurp(p, &n);
	assert(ruan_sha256_matches_hex(z, n, "21c5a569cecfb09a00bc86cf1a6e6cd008893596065ad2d3a5ba802c855cca12"));
	unsigned rule = gpb_mdt_parse(z, (uint32_t)n, (uint32_t)RUAN_ZAP_REGION_BYTES, &m);
	printf("zap: rule %u meta %x loads %u span %x-%x\n", rule, m.meta_bytes, m.loads, m.min_addr, m.max_addr);
	assert(rule == 0 && m.meta_bytes <= 0x1000 && m.max_addr - m.min_addr <= RUAN_ZAP_REGION_BYTES);
	snprintf(p, sizeof p, "%s/a710_sqe.fw", argv[1]);
	(void)slurp(p, &n);
	assert(n == RUAN_SQE_FW_BYTES && n - 4 <= 0x10000);   /* the 64 KiB SQE slot */
	puts("fwcheck ok");
	return 0;
}
