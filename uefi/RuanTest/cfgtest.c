// Host test for RuanCfg.h: cc -I<dir of RuanCfg.h> cfgtest.c -o /tmp/cfgtest && /tmp/cfgtest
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
#include "RuanCfg.h"

static INTN P (const char *S, RUAN_CFG *C) { return CfgParse (S, strlen (S), C); }

int main (void)
{
  RUAN_CFG D = RUAN_CFG_DEFAULTS, C;

  C = D;  assert (P ("", &C) == 0 && memcmp (&C, &D, sizeof C) == 0);
  C = D;  assert (P ("\xEF\xBB\xBFusb=host\r\nmenu_timeout = 9 \r\n# x\r\n\r\npc_window=0\r\ntouch_probe=1\r\nfastboot_on_reset=0", &C) == 0);
  assert (C.UsbHost && C.MenuTimeout == 9 && C.PcWindow == 0 && C.TouchProbe && !C.FastbootOnReset);
  C = D;  assert (P ("usb=HOST\nmenu_timeout=-1\npc_window=99999\ntouch_probe=2\nfoo=1\njunk\n  usb = device # dev\n", &C) == 5);
  assert (!C.UsbHost && C.MenuTimeout == D.MenuTimeout && C.PcWindow == CFG_MAX_PC_WINDOW && C.TouchProbe == D.TouchProbe && C.FastbootOnReset);
  C = D;  assert (P ("display=1200x1920\n", &C) == 0 && C.DisplayW == 1200 && C.DisplayH == 1920);
  assert (P ("display=native\n", &C) == 0 && C.DisplayW == 0 && C.DisplayH == 0);
  C = D;  assert (P ("display=1200\ndisplay=0x5\ndisplay=x\ndisplay=12x\ndisplay=1200X1920\n", &C) == 5 && C.DisplayW == 0 && C.DisplayH == 0);
  C = D;  assert (P ("display=1200x1920\nscale=1\n", &C) == 0 && C.Scale && C.DisplayW == 1200);
  assert (P ("scale=0\nscale=2\nscale=yes\n", &C) == 2 && !C.Scale);
  C = D;  assert (P ("menu_timeout=1000\nmenu_timeout=\n=3\n", &C) == 2 && C.MenuTimeout == CFG_MAX_TIMEOUT);
  C = D;  assert (CfgParse ("\xFF\xFEu\0s\0b\0", 8, &C) == -1 && memcmp (&C, &D, sizeof C) == 0);
  C = D;  assert (CfgParse ("usb=host", 3, &C) == 1 && !C.UsbHost);  // length bound respected ("usb" only)
  C = D;  assert (C.Otg == RUAN_OTG_AUTO && P ("otg=on\n", &C) == 0 && C.Otg == RUAN_OTG_ON);
  assert (P ("otg=off\n", &C) == 0 && C.Otg == RUAN_OTG_OFF && P ("otg = auto # x\n", &C) == 0 && C.Otg == RUAN_OTG_AUTO);
  C = D;  assert (P ("otg=ON\notg=1\notg=\n", &C) == 3 && C.Otg == RUAN_OTG_AUTO);
  puts ("cfgtest ok");
  return 0;
}
