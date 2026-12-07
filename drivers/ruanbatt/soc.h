/*
 * soc.h - ruan battery percent from voltage + current (pure C, shared by ruanbatt.c and test/soc_test.c).
 *
 * Why not the gauge's own SoC: on ruan the HLOS QG is off (live DT qpnp,qg "qcom,pm7250b-qg" status = "disabled"),
 * the ADSP (pmic_glink battery_charger) runs the gauge. QG_SOC_MONOTONIC 0xBF and QG SDAM 0x47 are written only by
 * the Linux qpnp-qg driver (qg-util.c qg_write_monotonic_soc, qpnp-qg.c sdam_data[SDAM_SOC]); on the device 0xBF sat
 * at 252 (99 %) while vbat fell to 3.93 V under 1.2 A. So: OCV estimate with IR compensation, smoothed.
 */
#ifndef RUANBATT_SOC_H
#define RUANBATT_SOC_H

/* shortcut: effective pack resistance is a guess (device: ~30 mOhm instant dV/dI, plus polarisation); upgrade when
   a real ruan profile or the ADSP's rbat is readable */
#define RBAT_MOHM   70
#define STEP_POLLS  6      /* at most 1 % per 6 polls (60 s); real drain at 1.3 A on 10 Ah is ~0.2 %/min */
#define DEADBAND_MA 50

/* Open-circuit voltage: vbat minus the IR drop (ma < 0 while discharging, so OCV > vbat then) */
static int SocOcv(int mv, int ma) { return mv - ma * RBAT_MOHM / 1000; }

/* OCV -> percent, 25 C column of a Qualcomm 4.4 V profile (qg-batterydata-atl436186020H_3780mAh.dtsi pc-temp-v1-lut),
   top end moved so ruan's measured full-charge 4367 mV reads 100. shortcut: not ruan's own cell profile (that lives in
   the ADSP firmware); check fv= in RuanBattStatus: if the float voltage is 4.45/4.48 V, raise the top points. */
static unsigned SocFromOcv(int mv)
{
    static const int v[] = { 4360, 4287, 4173, 4069, 3982, 3890, 3843, 3814, 3776, 3710, 3659, 3450 };
    static const unsigned p[] = { 100, 90, 80, 70, 60, 50, 40, 30, 20, 10, 5, 0 };
    unsigned i;
    if (mv >= v[0]) return 100;
    for (i = 1; i < sizeof(v) / sizeof(v[0]); i++)
        if (mv >= v[i]) return p[i] + (unsigned)((mv - v[i]) * (int)(p[i - 1] - p[i]) / (v[i - 1] - v[i]));
    return 0;
}

/* Smoothed percent. Called once per poll. *pct > 100 = not seeded yet; *ocv = running average (0 = none).
   Moves 1 % per STEP_POLLS toward the estimate, only down while discharging, only up while charging (or full). */
static void SocTrack(unsigned *pct, int *ocv, unsigned *polls, int mv, int ma, int full)
{
    unsigned est;
    *ocv = *ocv ? (3 * *ocv + SocOcv(mv, ma)) / 4 : SocOcv(mv, ma);
    est = full ? 100 : SocFromOcv(*ocv);
    if (*pct > 100) { *pct = est; *polls = 0; return; }
    if (++*polls < STEP_POLLS) return;
    if (est < *pct && ma < -DEADBAND_MA) { --*pct; *polls = 0; }
    else if (est > *pct && (ma > DEADBAND_MA || full)) { ++*pct; *polls = 0; }
}

#endif
