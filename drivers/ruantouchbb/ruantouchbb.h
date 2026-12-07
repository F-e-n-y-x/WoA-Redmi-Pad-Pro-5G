/*
 * ruantouchbb.h - Redmi Pad Pro 5G (ruan, SM7435) NT36532 touch over bit-banged SPI on TLMM GPIO 10-13.
 * See ruantouchbb.c and windows/research/touch-driver-bb.md.
 */
#pragma once
#include <ntddk.h>
#include <wdf.h>
#include <hidport.h>

#define LOG(fmt, ...) DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "ruanbb: " fmt "\n", __VA_ARGS__)

/* TLMM: one 4 KiB block per pin, ctl at +0 ([1:0] pull, [5:2] func, [8:6] drive, [9] OE), io at +4 (bit 0 in, bit 1 out) */
#define TLMM_PHYS       0x0F100000ull
#define TLMM_MIN_LEN    0xE000u          /* must reach GPIO 13; the DSDT gives 0x37000 (GPIO 0-54) */
#define TLMM_CTL(n)     (0x1000u * (n))
#define TLMM_IO(n)      (0x1000u * (n) + 4)
#define PIN_MISO        10
#define PIN_MOSI        11
#define PIN_CLK         12
#define PIN_CS          13
#define CTL_OUT_6MA     ((2u << 6) | (1u << 9))   /* GPIO func, 6 mA, output, no pull (UEFI TgBbInit, proven 2026-12-03) */
#define CTL_IN_6MA      (2u << 6)
#define PIN_INT         54        /* NT36532 report line; macOS RuanTouch.c: GPIO, input, pull-up */
#define CTL_IN_PULLUP   3u

/* NT36532 memory map (hakios.novatek_ruan.h; ruan values, not pipa's) */
#define NVT_TRIM             0x1FB104
#define NVT_SWRST_SIF        0x1FB43E      /* ruan; pipa used 0x03F0FE */
#define NVT_ENG_RST          0x7FFF80
#define EVENT_BUF_ADDR       0x125800
#define EV_HOST_CMD          0x50
#define EV_RESET_COMPLETE    0x60
#define EV_FWINFO            0x78
#define BOOT_RDY_ADDR        0x1FB50D
#define TX_AUTO_COPY_EN      0x1FC925
#define ILM_LENGTH_ADDR      0x1FB518
#define DLM_LENGTH_ADDR      0x1FB530
#define ILM_DES_ADDR         0x1FB528
#define DLM_DES_ADDR         0x1FB52C
#define G_ILM_CHECKSUM_ADDR  0x1FB500
#define G_DLM_CHECKSUM_ADDR  0x1FB504
#define R_ILM_CHECKSUM_ADDR  0x1FB520
#define R_DLM_CHECKSUM_ADDR  0x1FB524
#define BLD_ILM_DLM_CRC_ADDR 0x1FB533
#define RESET_STATE_INIT     0xA0
#define RESET_STATE_REK      0xA1
#define RESET_STATE_MAX      0xAF

#define NVT_CHUNK       1024u   /* bytes per SRAM write */
#define MAX_RD          128u
#define POINT_DATA_LEN  65      /* 10 x 6-byte points + checksum at [64] */
#define POLL_MS         8
#define DEAD_POLLS      12      /* ~100 ms of 0x77 / 0xFD-0xFE pattern -> re-download */
#define WD_CHECK_100NS  20000000LL   /* liveness check every 2 s while no contact is reported */
#define WD_BAD_CHECKS   3            /* reset-state byte out of 0xA0..0xAF this many checks in a row -> re-download */
#define WD_GAP_100NS    300000000LL  /* at most one watchdog re-download per 30 s */

typedef struct _DEV_CTX {
    PUCHAR tlmm;
    ULONG tlmmLen;
    BOOLEAN fwOk;
    BOOLEAN timerRes;
    volatile BOOLEAN polling;
    WDFTIMER poll;
    WDFQUEUE readQ;
    USHORT absX, absY;
    UCHAR down[10]; USHORT lx[10], ly[10];   /* per-contact state: every contact that goes away gets a tip=0 report */
    ULONG hbPolls, hbFail, hbSum, hbReports, hbDropped, hbTouch, hbLift;   /* cumulative since load (RuanTouchStatus) */
    ULONG deadPolls, recoveries, hbIdle, bringups, bringupFails, rstBad;
    UCHAR lastRst, lastRaw[6];
    PCSTR lastCause;
    LONGLONG lastRecover, lastHb, lastReport, lastWd, upAt;
    ULONG pollMs, hostCmd, fdReload, fdAfterMs, clearLen;
    ULONG fastDl, dlMs, upMs, dlTries, intPull;
    ULONG fastRd, csMaxUs, csLong, fdCsMaxUs, dpuProbe, intf1En, intf1CntEn, intf1C0, intf1C1;   /* stall check, INTF1 probe */   /* FastDl knob; last download / whole bring-up time, download passes */   /* Device Parameters PollMs / HostCmd / FdReload (read at D0 entry) */
} DEV_CTX, *PDEV_CTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEV_CTX, GetCtx)
