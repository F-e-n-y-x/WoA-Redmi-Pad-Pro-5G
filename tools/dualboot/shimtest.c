// Host test of the shim's flag logic (shim.c + DualBootFlag.h) against a software model of the SPMI arbiter v7: make test
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned int g_core[0x3000 / 4], g_cnfg[0x4000 / 4], g_obs[0x40000 / 4], g_chnl[0x100000 / 4];
#define SPMI_CORE ((unsigned long)g_core)
#define SPMI_CNFG ((unsigned long)g_cnfg)
#define SPMI_OBS  ((unsigned long)g_obs)
#define SPMI_CHNL ((unsigned long)g_chnl)
#include "shim.c"

enum { APID = 37 };
#define OBS(r)  g_obs[(0x20 * APID + (r)) / 4]   // EE 0 observer channel of the SDAM APID
#define CHN(r)  g_chnl[(0x1000 * APID + (r)) / 4]

static void model(unsigned flag, int owner) {
  memset(g_core, 0, sizeof g_core); memset(g_cnfg, 0, sizeof g_cnfg); memset(g_obs, 0, sizeof g_obs); memset(g_chnl, 0, sizeof g_chnl);
  g_core[0] = 0x70020000; g_core[1] = 300;
  g_core[(0x2000 + 4 * 5) / 4] = 0x0F0 << 8;     // some other peripheral
  g_core[(0x2000 + 4 * APID) / 4] = 0x071 << 8;  // SID 0 peripheral 0x71 = SDAM 2
  g_cnfg[APID] = owner;
  OBS(BR_STATUS) = BR_STATUS_DONE; OBS(BR_RDATA0) = flag;
  CHN(BR_STATUS) = BR_STATUS_DONE; CHN(BR_CMD) = 0xdeadbeef;
}
static int wrote(unsigned v) {return CHN(BR_CMD) == br_cmd(BR_OP_EXT_WRITEL, DB_FLAG_ADDR, 0) && CHN(BR_WDATA0) == v;}

int main(void) {
  uint8_t n;
  assert(db_shim_choice(DB_FLAG_NONE, &n) == DB_BOOT_UEFI && n == DB_FLAG_PENDING);
  assert(db_shim_choice(DB_FLAG_ANDROID, &n) == DB_BOOT_ANDROID && n == DB_FLAG_NONE);
  assert(db_shim_choice(DB_FLAG_PENDING, &n) == DB_BOOT_ANDROID && n == DB_FLAG_NONE);
  assert(db_shim_choice(0x33, &n) == DB_BOOT_ANDROID && n == 0x33);

  model(DB_FLAG_NONE, 0);    assert(db_decide() == DB_BOOT_UEFI && wrote(DB_FLAG_PENDING));
  assert(OBS(BR_CMD) == br_cmd(BR_OP_EXT_READL, DB_FLAG_ADDR, 0));
  model(DB_FLAG_ANDROID, 0); assert(db_decide() == DB_BOOT_ANDROID && wrote(DB_FLAG_NONE));
  model(DB_FLAG_PENDING, 0); assert(db_decide() == DB_BOOT_ANDROID && wrote(DB_FLAG_NONE));
  model(0x33, 0);            assert(db_decide() == DB_BOOT_ANDROID && CHN(BR_CMD) == 0xdeadbeef);  // foreign value: no write
  model(DB_FLAG_NONE, 2);    assert(db_decide() == DB_BOOT_ANDROID && OBS(BR_CMD) == 0 && CHN(BR_CMD) == 0xdeadbeef);  // not EE 0's
  model(DB_FLAG_NONE, 0); g_core[0] = 0x60000000; assert(db_decide() == DB_BOOT_ANDROID);  // unknown arbiter
  model(DB_FLAG_NONE, 0); CHN(BR_STATUS) = BR_STATUS_DONE | 4; assert(db_decide() == DB_BOOT_ANDROID);  // PENDING not stored
  model(DB_FLAG_NONE, 0); OBS(BR_STATUS) = 0; assert(db_decide() == DB_BOOT_ANDROID);  // read timeout
  puts("shimtest ok");
  return 0;
}
