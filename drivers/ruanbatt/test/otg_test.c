/* host self-test: gcc -Wall -Wno-unused-function -o /tmp/otg_test test/otg_test.c && /tmp/otg_test */
#include <assert.h>
#include <stdio.h>
#include "../otg.h"

static OTG_REGS R(int boost, int rt, int snk, int usbin) { OTG_REGS r = { (unsigned char)boost, (unsigned char)rt, (unsigned char)snk, (unsigned char)usbin }; return r; }
static int Step(OTG_ST *s, OTG_REGS r) { const char *why; return OtgStep(s, &r, &why); }

int main(void)
{
    OTG_ST s = { OTG_AUTO }; int i;
    /* auto, empty port: on after 2 clear ticks */
    assert(Step(&s, R(0, 0, 0, 0)) == OTG_NONE);
    assert(Step(&s, R(0, 0, 0, 0)) == OTG_SET_ON && s.on);
    /* boosting: USBIN b4 is our own VBUS, no Rp -> stays on (no oscillation) */
    for (i = 0; i < 40; i++) assert(Step(&s, R(1, 0, 0, 0x10)) == OTG_NONE);
    /* PC/dock plugged while boosting: Rp -> off at once, mode stays auto */
    assert(Step(&s, R(1, 0, 0x08, 0x10)) == OTG_SET_OFF && !s.on && s.mode == OTG_AUTO);
    /* source present, boost off: nothing; Rp gone but VBUS still decaying (USBIN): nothing */
    assert(Step(&s, R(0, 0, 0x08, 0x10)) == OTG_NONE);
    assert(Step(&s, R(0, 0, 0, 0x10)) == OTG_NONE);
    /* cable out: on again after 2 empty ticks */
    assert(Step(&s, R(0, 0, 0, 0)) == OTG_NONE);
    assert(Step(&s, R(0, 0, 0, 0)) == OTG_SET_ON);
    /* PC cable at boot (boost off, USBIN + Rp): auto never turns on */
    { OTG_ST b = { OTG_AUTO }; for (i = 0; i < 10; i++) assert(Step(&b, R(0, 0, 0x08, 0x10)) == OTG_NONE); }
    /* fault: off, retry 2 s later only if the port is still empty; 3 retries then give up */
    for (i = 1; i <= 3; i++) {
        assert(Step(&s, R(1, 0x04, 0, 0x10)) == OTG_SET_OFF && s.retries == (unsigned)i);
        assert(Step(&s, R(0, 0, 0, 0)) == OTG_NONE);
        assert(Step(&s, R(0, 0, 0, 0)) == OTG_SET_ON);
    }
    assert(Step(&s, R(1, 0x01, 0, 0x10)) == OTG_SET_OFF && s.gaveUp);
    for (i = 0; i < 10; i++) assert(Step(&s, R(0, 0, 0, 0)) == OTG_NONE);
    /* a source attach resets the budget; after it leaves, auto boosts again */
    assert(Step(&s, R(0, 0, 0x04, 0x10)) == OTG_NONE && !s.gaveUp && s.retries == 0);
    assert(Step(&s, R(0, 0, 0, 0)) == OTG_NONE);
    assert(Step(&s, R(0, 0, 0, 0)) == OTG_SET_ON);
    /* retry cancelled when a dock appears during the wait */
    assert(Step(&s, R(1, 0x02, 0, 0x10)) == OTG_SET_OFF && s.pend);
    assert(Step(&s, R(0, 0, 0, 0x10)) == OTG_NONE);
    assert(Step(&s, R(0, 0, 0, 0x10)) == OTG_NONE && !s.pend);   /* USBIN with boost off = external */
    /* 30 good ticks reset the retry count */
    assert(Step(&s, R(0, 0, 0, 0)) == OTG_NONE); assert(Step(&s, R(0, 0, 0, 0)) == OTG_SET_ON);
    for (i = 0; i < 30; i++) Step(&s, R(1, 0, 0, 0x10));
    assert(s.retries == 0);
    /* Rp seen only while boosting (never with the boost off): stops after 3 offs instead of flapping */
    { OTG_ST f = { OTG_AUTO }; int offs = 0;
      for (i = 0; i < 40; i++) {
          OTG_REGS r = R(f.on, 0, f.on ? 0x08 : 0, f.on ? 0x10 : 0);
          offs += Step(&f, r) == OTG_SET_OFF;
      }
      assert(offs == 3 && f.gaveUp); }
    /* manual on: Rp -> off and mode drops to manual off; manual off never boosts */
    { OTG_ST m = { OTG_MANUAL_ON, 1 };
      assert(Step(&m, R(1, 0, 0x02, 0x10)) == OTG_SET_OFF && m.mode == OTG_MANUAL_OFF);
      for (i = 0; i < 10; i++) assert(Step(&m, R(0, 0, 0, 0)) == OTG_NONE); }
    /* boost left on by UEFI, OtgAuto=0: not adopted, a fault bit changes nothing; only the Rp safety acts */
    { OTG_ST m = { OTG_MANUAL_OFF };
      assert(Step(&m, R(1, 0, 0, 0x10)) == OTG_NONE && !m.on);
      for (i = 0; i < 10; i++) assert(Step(&m, R(1, 0x04, 0, 0x10)) == OTG_NONE);
      assert(Step(&m, R(1, 0, 0x08, 0x10)) == OTG_SET_OFF); }
    /* auto adopts a UEFI boost and supervises it */
    { OTG_ST a = { OTG_AUTO };
      assert(Step(&a, R(1, 0, 0, 0x10)) == OTG_NONE && a.on);
      assert(Step(&a, R(1, 0x04, 0, 0x10)) == OTG_SET_OFF && a.pend); }
    /* failed ON write counts as a retry */
    { OTG_ST f = { OTG_AUTO };
      for (i = 0; i < 3; i++) { while (Step(&f, R(0, 0, 0, 0)) != OTG_SET_ON) ; OtgOnFailed(&f); }
      assert(f.gaveUp);
      for (i = 0; i < 10; i++) assert(Step(&f, R(0, 0, 0, 0)) == OTG_NONE); }
    puts("otg_test ok");
    return 0;
}
