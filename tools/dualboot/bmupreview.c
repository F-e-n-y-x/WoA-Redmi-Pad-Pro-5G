// Host preview of the power-on menu: the exact BootMenuUi.c of the UEFI tree, rendered to PPM (make preview -> PNG).
//   bmupreview <outdir>   writes <name>-panel.ppm (the 1600x2560 portrait panel as scanned out) and <name>-held.ppm (as held)
#define BMU_HOST
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "BootMenuUi.c"

#define PW 1600
#define PH 2560

static void Ppm (const char *Dir, const char *Name, const char *Kind, const UINT32 *P, int W, int H)
{
  char  Path[512];
  FILE *F;

  snprintf (Path, sizeof Path, "%s/%s-%s.ppm", Dir, Name, Kind);
  F = fopen (Path, "wb");
  assert (F != NULL);
  fprintf (F, "P6 %d %d 255\n", W, H);
  for (long i = 0; i < (long)W * H; i++) {
    fputc ((P[i] >> 16) & 255, F);
    fputc ((P[i] >> 8) & 255, F);
    fputc (P[i] & 255, F);
  }

  fclose (F);
}

static void Shot (const char *Dir, const char *Name, int Rotate, BMU_STATE St)
{
  int       Lw = Rotate == 0 ? PW : PH, Lh = Rotate == 0 ? PH : PW;
  UINT32   *Lp = calloc ((size_t)Lw * Lh, 4), *Pp = calloc ((size_t)PW * PH, 4);
  BMU_SURF  L = { Lp, Lw, Lh, Lw, 0, 0, Lw, Lh };
  BMU_RECT  All = { 0, 0, Lw, Lh }, Out, Cd;
  clock_t   T0 = clock ();

  BmuDraw (&L, &St);
  BmuRotate (&L, Pp, PW, PH, PW, Rotate, &All, &Out);
  assert (Out.X == 0 && Out.Y == 0 && Out.W == PW && Out.H == PH);
  printf ("%-22s rotate %3d: full draw + rotate %.1f ms\n", Name, Rotate, (clock () - T0) * 1000.0 / CLOCKS_PER_SEC);

  // a countdown tick redraws only BmuCountdownRect: must give the same pixels as a full draw
  if (!St.Starting && St.LeftMs > 1000) {
    UINT32  *Full = malloc ((size_t)Lw * Lh * 4);
    BMU_SURF C = L;

    St.LeftMs -= 1000;
    BmuDraw (&L, &St);
    memcpy (Full, Lp, (size_t)Lw * Lh * 4);
    St.LeftMs += 1000;
    BmuDraw (&L, &St);
    BmuCountdownRect (Lw, Lh, &Cd);
    C.X0 = Cd.X; C.Y0 = Cd.Y; C.X1 = Cd.X + Cd.W; C.Y1 = Cd.Y + Cd.H;
    St.LeftMs -= 1000;
    T0 = clock ();
    BmuDraw (&C, &St);
    printf ("%-22s             tick draw %.2f ms\n", "", (clock () - T0) * 1000.0 / CLOCKS_PER_SEC);
    assert (memcmp (Full, Lp, (size_t)Lw * Lh * 4) == 0);
    St.LeftMs += 1000;
    BmuDraw (&L, &St);
    free (Full);
  }

  Ppm (Dir, Name, "panel", Pp, PW, PH);
  if (Rotate != 0) {
    Ppm (Dir, Name, "held", Lp, Lw, Lh);
  }

  free (Lp);
  free (Pp);
}

int main (int argc, char **argv)
{
  const char *D = argc > 1 ? argv[1] : ".";
  BMU_STATE   S;

  // rotation self-check: a marked logical pixel lands where the doc says (90: logical top -> physical right edge)
  {
    UINT32   Lp[6] = { 0 }, Pp[6] = { 0 };
    BMU_SURF L = { Lp, 3, 2, 3, 0, 0, 3, 2 };
    BMU_RECT R = { 0, 0, 3, 2 }, O;

    Lp[1] = 7;  // logical (1,0), top row
    BmuRotate (&L, Pp, 2, 3, 2, 90, &R, &O);
    assert (Pp[1 * 2 + 1] == 7 && O.W == 2 && O.H == 3);   // physical (1,1): right column
    memset (Pp, 0, sizeof Pp);
    BmuRotate (&L, Pp, 2, 3, 2, 270, &R, &O);
    assert (Pp[1 * 2 + 0] == 7);                           // physical (0,1): left column
  }

  S = (BMU_STATE){ BMU_WINDOWS, BMU_WINDOWS, BMU_PC_LINK, 5000, 3400, 0 };
  Shot (D, "01-windows-countdown", 90, S);
  S = (BMU_STATE){ BMU_ANDROID, BMU_WINDOWS, BMU_PC_LINK, 5000, -1, 0 };
  Shot (D, "02-android-selected", 90, S);
  S = (BMU_STATE){ BMU_WINDOWS, BMU_WINDOWS, BMU_PC_LINK, 5000, -1, 0 };
  Shot (D, "03-countdown-stopped", 90, S);
  S = (BMU_STATE){ BMU_FASTBOOT, BMU_WINDOWS, BMU_PC_LINK, 5000, -1, 0 };
  Shot (D, "04-fastboot-selected", 90, S);
  S = (BMU_STATE){ BMU_WINDOWS, BMU_WINDOWS, BMU_PC_LINK, 5000, -1, 1 };
  Shot (D, "05-starting-windows", 90, S);
  S = (BMU_STATE){ BMU_ANDROID, BMU_ANDROID, BMU_PC_LINK, 5000, 4200, 0 };
  Shot (D, "06-android-default", 270, S);
  S = (BMU_STATE){ BMU_PC_LINK, BMU_WINDOWS, BMU_COUNT, 15000, -1, 0 };
  Shot (D, "07-ram-boot-pclink", 90, S);
  S = (BMU_STATE){ BMU_WINDOWS, BMU_WINDOWS, BMU_PC_LINK, 5000, 2600, 0 };
  Shot (D, "08-rotate0-countdown", 0, S);
  puts ("bmupreview ok");
  return 0;
}
