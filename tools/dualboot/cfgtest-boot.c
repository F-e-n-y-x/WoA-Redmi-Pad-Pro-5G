// Host test for RuanCfg.h of the dual boot tree (uefi-db2 = L3 + boot_default/boot_timeout/menu_rotate): make cfgtest
// Standalone: windows/uefi/RuanTest/cfgtest.c asserts the otg= key, which the L3 tree does not have.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef unsigned char BOOLEAN;
typedef char CHAR8;
typedef uint8_t UINT8;
typedef uint32_t UINT32;
typedef size_t UINTN;
typedef intptr_t INTN;
#define STATIC static
#define CONST const
#define IN
#define OUT
#define TRUE 1
#define FALSE 0
#include <RuanCfg.h>

static INTN P (const char *S, RUAN_CFG *C) { return CfgParse (S, strlen (S), C); }

int main (void)
{
  RUAN_CFG D = RUAN_CFG_DEFAULTS, C;

  // the old keys, unchanged (from cfgtest.c)
  C = D;  assert (P ("", &C) == 0 && memcmp (&C, &D, sizeof C) == 0);
  C = D;  assert (P ("\xEF\xBB\xBFusb=host\r\nmenu_timeout = 9 \r\n# x\r\n\r\npc_window=0\r\ntouch_probe=1\r\nfastboot_on_reset=0", &C) == 0);
  assert (C.UsbHost && C.MenuTimeout == 9 && C.PcWindow == 0 && C.TouchProbe && !C.FastbootOnReset);
  C = D;  assert (P ("usb=HOST\nmenu_timeout=-1\npc_window=99999\ntouch_probe=2\nfoo=1\njunk\n  usb = device # dev\n", &C) == 5);
  assert (!C.UsbHost && C.MenuTimeout == D.MenuTimeout && C.PcWindow == CFG_MAX_PC_WINDOW && C.TouchProbe == D.TouchProbe && C.FastbootOnReset);
  C = D;  assert (P ("display=1200x1920\nscale=1\n", &C) == 0 && C.Scale && C.DisplayW == 1200 && C.DisplayH == 1920);
  C = D;  assert (CfgParse ("\xFF\xFEu\0s\0b\0", 8, &C) == -1 && memcmp (&C, &D, sizeof C) == 0);

  // dual boot keys: default Windows in 5 s, menu turned 90 degrees
  assert (!D.BootAndroid && D.BootTimeout == 5 && D.MenuRotate == 90);
  C = D;  assert (P ("boot_default=android\nboot_timeout=12\n", &C) == 0 && C.BootAndroid && C.BootTimeout == 12);
  assert (P ("boot_default = windows # x\r\nboot_timeout=0\n", &C) == 0 && !C.BootAndroid && C.BootTimeout == 0);
  C = D;  assert (P ("boot_default=linux\nboot_timeout=x\nboot_timeout=999\n", &C) == 2 && !C.BootAndroid && C.BootTimeout == CFG_MAX_TIMEOUT);
  C = D;  assert (P ("menu_rotate=0\n", &C) == 0 && C.MenuRotate == 0);
  assert (P ("menu_rotate = 270\n", &C) == 0 && C.MenuRotate == 270);
  assert (P ("menu_rotate=180\nmenu_rotate=90x\nmenu_rotate=\n", &C) == 3 && C.MenuRotate == 270);
  assert (P ("menu_rotate=90\n", &C) == 0 && C.MenuRotate == 90);
  puts ("cfgtest-boot ok");
  return 0;
}
