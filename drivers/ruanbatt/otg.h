/*
 * otg.h - USB-C VBUS boost policy (PM7250B OTG, SID 8), pure C shared by ruanbatt.c and test/otg_test.c.
 * Called once per 1 s tick with four registers read through the observer; returns what to write. research/usb-dock.md §6.
 *
 * Signals (smb5-reg.h): TYPEC 0x06 [6:0] = Rp/DAM seen = a source on CC; USBIN 0x10 b4 = VBUS present;
 * DCDC 0x40 b0 = boost on; DCDC 0x10 b0 otg-fail, b1 otg-oc-disable-sw, b2 otg-oc-hiccup (DT dcdc@1100 interrupt order).
 * - USBIN is trusted only with the boost off: while boosting it sees our own 5 V (UEFI auto switches the boost off and
 *   waits 300 ms before it reads USBIN for the same reason). With the boost on, a source is detected by its Rp only.
 * - A sink (OTG adapter, Rd) cannot be seen: TYPE_C_MODE_CFG 0x1544 = 02 (sink only), Rd-Rd gives no attach and that
 *   register is not ours to change. So auto = the UEFI auto rule: boost when nothing supplies the port.
 */
#ifndef RUANBATT_OTG_H
#define RUANBATT_OTG_H

#define OTG_MANUAL_OFF  0
#define OTG_MANUAL_ON   1
#define OTG_AUTO        2
#define OTG_RETRIES     3   /* fault retries before giving up (several USB devices browning the boost out) */
#define OTG_RETRY_TICKS 2   /* off, 2 s, re-check the port with the boost off, on */
#define OTG_CLEAR_TICKS 2   /* the port must look empty on 2 ticks in a row before auto turns the boost on */
#define OTG_GOOD_TICKS  30  /* fault-free seconds that reset the retry count */

typedef struct { unsigned char cmd, rt, snk, usbin; } OTG_REGS;   /* DCDC 0x40, DCDC 0x10, TYPEC 0x06, USBIN 0x10 */
typedef struct { unsigned mode, on, pend, wait, retries, clear, good, gaveUp; } OTG_ST;   /* on: boost we set/expect */
enum { OTG_NONE, OTG_SET_ON, OTG_SET_OFF };

static int OtgRp(const OTG_REGS *r) { return (r->snk & 0x7F) != 0; }
/* something else supplies (or is about to supply) VBUS: never boost into it */
static int OtgExternal(const OTG_REGS *r) { return OtgRp(r) || (!(r->cmd & 1) && (r->usbin & 0x10)); }

static int OtgStep(OTG_ST *s, const OTG_REGS *r, const char **why)
{
    int boost = r->cmd & 1, fault = r->rt & 7;
    *why = 0;
    if (!boost && OtgRp(r)) { s->retries = 0; s->gaveUp = 0; }   /* a real attach: fresh retry budget for the next empty port */
    if (boost && OtgRp(r)) {                            /* safety, every mode: never two sources on VBUS */
        s->on = s->pend = s->wait = s->clear = 0;
        if (s->mode == OTG_MANUAL_ON) s->mode = OTG_MANUAL_OFF;
        /* counted: Rp that shows only while we boost (never with the boost off) would otherwise flap the port every 3 s */
        if (++s->retries >= OTG_RETRIES) s->gaveUp = 1;
        *why = "source (Rp) on the port: boost off";
        return OTG_SET_OFF;
    }
    if (boost && !s->on && s->mode == OTG_AUTO) s->on = 1;   /* auto adopts a UEFI boost; manual-off-at-load leaves it alone */
    if (s->on) {
        if (!fault && boost) { if (++s->good >= OTG_GOOD_TICKS) s->retries = 0; return OTG_NONE; }
        s->on = s->clear = s->good = 0;
        if (s->retries >= OTG_RETRIES) {
            s->gaveUp = 1; s->pend = 0;
            if (s->mode == OTG_MANUAL_ON) s->mode = OTG_MANUAL_OFF;
            *why = "boost fault: gave up after 3 retries";
            return boost ? OTG_SET_OFF : OTG_NONE;
        }
        s->retries++; s->pend = 1; s->wait = OTG_RETRY_TICKS;
        *why = fault ? "boost fault: off, retry in 2 s" : "boost dropped: retry in 2 s";
        return boost ? OTG_SET_OFF : OTG_NONE;
    }
    if (s->wait && --s->wait) return OTG_NONE;
    if (!s->pend && !(s->mode == OTG_AUTO && !s->gaveUp)) { s->clear = 0; return OTG_NONE; }
    if (OtgExternal(r)) { s->clear = 0; s->pend = 0; return OTG_NONE; }
    if (!s->pend && ++s->clear < OTG_CLEAR_TICKS) return OTG_NONE;
    *why = s->pend ? "retry: port empty, boost on" : "port empty (no Rp, no USBIN): boost on";
    s->clear = s->pend = s->good = 0; s->on = 1;
    return OTG_SET_ON;
}

/* the ON write failed (denied/timeout): counts as a retry, so a dead write path does not loop every 2 s */
static void OtgOnFailed(OTG_ST *s)
{
    s->on = 0;
    if (++s->retries >= OTG_RETRIES) { s->gaveUp = 1; if (s->mode == OTG_MANUAL_ON) s->mode = OTG_MANUAL_OFF; }
    else { s->pend = 1; s->wait = OTG_RETRY_TICKS; }
}

#endif
