/* host self-test: gcc -Wall -o /tmp/soc_test test/soc_test.c && /tmp/soc_test  (live pairs from the device, 2026-12-03) */
#include <assert.h>
#include <stdio.h>
#include "../soc.h"

int main(void)
{
    unsigned pct = 255, polls = 0, i; int ocv = 0;
    assert(SocOcv(3939, -1283) > 3939);                    /* signed: discharge adds the IR drop */
    printf("3939/-1283 -> ocv %d pct %u\n", SocOcv(3939, -1283), SocFromOcv(SocOcv(3939, -1283)));
    assert(SocFromOcv(SocOcv(3939, -1283)) >= 55 && SocFromOcv(SocOcv(3939, -1283)) <= 75);
    assert(SocFromOcv(4367) == 100 && SocFromOcv(3000) == 0 && SocFromOcv(4287) == 90);
    for (i = 3000; i < 4500; i++) assert(SocFromOcv(i + 1) >= SocFromOcv(i));   /* monotonic */
    SocTrack(&pct, &ocv, &polls, 3939, -1283, 0);          /* seed */
    { unsigned seed = pct;
      SocTrack(&pct, &ocv, &polls, 4200, -1283, 0);        /* spike up while discharging: never rises */
      for (i = 0; i < 30; i++) SocTrack(&pct, &ocv, &polls, 4200, -900, 0);
      assert(pct == seed);
      for (i = 0; i < 6; i++) SocTrack(&pct, &ocv, &polls, 3700, -1300, 0);   /* drop: at most 1 % per 6 polls */
      assert(pct == seed - 1);
      seed = pct;
      for (i = 0; i < 12; i++) SocTrack(&pct, &ocv, &polls, 3700, 2000, 0);   /* charging but est lower: hold */
      assert(pct == seed);
      for (i = 0; i < 12; i++) SocTrack(&pct, &ocv, &polls, 4400, 20, 1);     /* full: climbs toward 100 */
      assert(pct == seed + 2); }
    puts("soc_test ok");
    return 0;
}
