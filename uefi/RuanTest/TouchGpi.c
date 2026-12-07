/** @file
  ruan NT36532 chip-ID read without the SE3 FIFO (SE3 is GSI-only: GENI_IF_DISABLE_RO=1, 0x2008 is TZ-protected).

  GPI part: register map and command order from the downstream sm8450 kernel drivers/dma/qcom/gpi.c +
  msm_gpi_mmio.h (ee_base = gpi-top - qcom,gpi-ee-offset; GPII n regs at ee_base + 0x20000 + 0x4000*n).
  TRE layout from upstream drivers/dma/qcom/gpi.c gpi_create_spi_tre() and spi-geni-qcom.c setup_gsi_xfer().
  ruan DT: gpi_dma1 reg 0xa00000/0x60000, qcom,gpi-ee-offset 0x10000, static-gpii-mask 0x01,
  SE3 dmas = <&gpi 0 3 1 0x40 2>, <&gpi 1 3 1 0x40 2> -> static GPII 0, chid 0 TX / 1 RX, seid 3, proto 1 (SPI).
  Bit-bang part: macOS port RuanTouch.c bitbang_fast_transfer + hakios.novatek_ruan.h nvt_identify (device-proven).
  See windows/research/touch-gpi.md.
**/
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include "TouchGpi.h"

#define TG_RD(a)     (*(volatile UINT32 *)(UINTN)(a))
#define TG_WR(a, v)  (*(volatile UINT32 *)(UINTN)(a) = (UINT32)(v))

// ---- SE3 (GENI) ----
#define TG_SE3                0x00A8C000UL
#define TG_SE_DMA_MODE_EN     (TG_SE3 + 0x0258)
#define TG_SE_GSI_EVENT_EN    (TG_SE3 + 0x0E18)   // DMA_RX|DMA_TX|GENI_M|GENI_S event enables = 0xF in GPI mode
#define TG_SE_IRQ_EN          (TG_SE3 + 0x0E1C)

// ---- GPI (QUP wrapper 1), GPII 0 ----
#define TG_EE                 (0x00A00000UL - 0x10000UL)
#define TG_CH_CTX(k)          (TG_EE + 0x20000 + 0x80 * (k))
#define TG_CH_QOS(k)          (TG_EE + 0x2005C + 0x80 * (k))
#define TG_CH_SCR(k, i)       (TG_EE + 0x20060 + 0x80 * (k) + 4 * (i))
#define TG_EV_CTX             (TG_EE + 0x21000)
#define TG_CH_DB(k)           (TG_EE + 0x22000 + 8 * (k))
#define TG_EV_DB              (TG_EE + 0x22100)
#define TG_CH_CMD             (TG_EE + 0x23008)
#define TG_EV_CMD             (TG_EE + 0x23010)
#define TG_TYPE_IRQ           (TG_EE + 0x23080)
#define TG_GLOB_IRQ           (TG_EE + 0x23100)
#define TG_GPII_IRQ           (TG_EE + 0x23118)
#define TG_ERR_LOG            (TG_EE + 0x23200)
#define TG_STATE(ctx)         ((TG_RD (ctx) >> 20) & 0xF)   // CNTXT_0 CHSTATE: 0 none, 1 allocated, 2 started, 3 stopped

#define TG_CMD_ALLOC    0x00
#define TG_CMD_START    0x01
#define TG_CMD_STOP     0x02
#define TG_CMD_RESET    0x09
#define TG_CMD_DEALLOC  0x0A

#define TG_TRE_DMA      0x10
#define TG_TRE_GO       0x20
#define TG_TRE_CONFIG0  0x22
#define TG_F_CHAIN      BIT0
#define TG_F_IEOT       BIT9
#define TG_F_LINK       BIT11
#define TG_SPI_DUPLEX   3

// ring memory: page 0 = TX ring +0 (64 TREs), RX ring +0x400, TX buf +0x800, RX buf +0xC00; page 1 = event ring (128)
#define TG_RING_LEN     0x400
#define TG_EV_LEN       0x800
#define TG_MAX_XFER     64

#define TG_NVT_TRIM     0x1FB104
#define TG_NVT_SWRST    0x1FB43E   // ruan SWRST_SIF (hakios.novatek_ruan.h), not pipa's 0x03F0FE
#define TG_NVT_ENG_RST  0x7FFF80

typedef BOOLEAN (*TG_XFER)(CONST UINT8 *Tx, UINT8 *Rx, UINTN Len);

STATIC UINT8   *mTg;          // 2 pages, < 4 GiB, identity mapped
STATIC UINTN   mTxWp, mRxWp, mEvRp;
STATIC BOOLEAN mGpiUp;

STATIC
VOID
TgCacheFlush (
  VOID   *Buf,
  UINTN  Len
  )
{
  UINTN  A;

  // clean+invalidate: pushes CPU writes out before the doorbell, drops stale lines before reading DMA results
  for (A = (UINTN)Buf & ~(UINTN)63; A < (UINTN)Buf + Len; A += 64) {
    __asm__ volatile ("dc civac, %0" : : "r" (A) : "memory");
  }

  __asm__ volatile ("dsb sy" : : : "memory");
}

STATIC
VOID
TgDump (
  IN CONST CHAR16  *Tag
  )
{
  Print (
    L"touchgpi: %s ch0=%08x rp=%08x ch1=%08x rp=%08x ev=%08x rp=%08x type_irq=%08x glob=%08x gpii=%08x err=%08x\n",
    Tag,
    TG_RD (TG_CH_CTX (0)), TG_RD (TG_CH_CTX (0) + 0x10),
    TG_RD (TG_CH_CTX (1)), TG_RD (TG_CH_CTX (1) + 0x10),
    TG_RD (TG_EV_CTX), TG_RD (TG_EV_CTX + 0x10),
    TG_RD (TG_TYPE_IRQ), TG_RD (TG_GLOB_IRQ), TG_RD (TG_GPII_IRQ), TG_RD (TG_ERR_LOG)
    );
}

// write a command, poll the context state (no IRQ): at most 100 ms
STATIC
BOOLEAN
TgCmd (
  IN UINTN         CmdReg,
  IN UINT32        Op,
  IN UINT32        Chid,
  IN UINTN         Ctx,
  IN UINT32        Want,
  IN CONST CHAR16  *What
  )
{
  UINTN  i;

  TG_WR (CmdReg, (Op << 24) | Chid);
  for (i = 0; i < 2000; i++) {
    if (TG_STATE (Ctx) == Want) {
      return TRUE;
    }

    gBS->Stall (50);
  }

  Print (L"touchgpi: %s timeout, state=%u want=%u\n", What, TG_STATE (Ctx), Want);
  TgDump (L"cmd-timeout");
  return FALSE;
}

STATIC
VOID
TgTre (
  IN UINTN   Ring,
  IN UINTN   Idx,
  IN UINT32  D0,
  IN UINT32  D1,
  IN UINT32  D2,
  IN UINT32  D3
  )
{
  volatile UINT32  *T = (volatile UINT32 *)(mTg + Ring + 16 * Idx);

  T[0] = D0;
  T[1] = D1;
  T[2] = D2;
  T[3] = D3;
}

STATIC
EFI_STATUS
TgGpiSetup (
  VOID
  )
{
  EFI_PHYSICAL_ADDRESS  Pa = 0xFFFFFFFFULL;
  EFI_STATUS            Status;
  UINT32                k;

  // read-only peek first: a fault here means the GPII 0 window is not EL1-accessible
  Print (L"touchgpi: peek GPII0 @%lx (reads only)\n", (UINT64)TG_CH_CTX (0));
  TgDump (L"before");
  Print (
    L"touchgpi: se3 dma_mode=%08x gsi_ev=%08x se_irq_en=%08x\n",
    TG_RD (TG_SE_DMA_MODE_EN), TG_RD (TG_SE_GSI_EVENT_EN), TG_RD (TG_SE_IRQ_EN)
    );

  Status = gBS->AllocatePages (AllocateMaxAddress, EfiBootServicesData, 2, &Pa);
  if (EFI_ERROR (Status)) {
    Print (L"touchgpi: AllocatePages %r\n", Status);
    return Status;
  }

  mTg = (UINT8 *)(UINTN)Pa;
  ZeroMem (mTg, 2 * EFI_PAGE_SIZE);
  TgCacheFlush (mTg, 2 * EFI_PAGE_SIZE);
  Print (L"touchgpi: rings at %lx\n", (UINT64)Pa);

  // stale state from an earlier user: reset + de-allocate (downstream gpi_ch_init error path order)
  for (k = 0; k < 2; k++) {
    if (TG_STATE (TG_CH_CTX (k)) != 0) {
      Print (L"touchgpi: ch%u busy (state %u), reset+dealloc\n", k, TG_STATE (TG_CH_CTX (k)));
      if (TG_STATE (TG_CH_CTX (k)) == 2) {
        TgCmd (TG_CH_CMD, TG_CMD_STOP, k, TG_CH_CTX (k), 3, L"ch stop");
      }

      TgCmd (TG_CH_CMD, TG_CMD_RESET, k, TG_CH_CTX (k), 1, L"ch reset");
      if (!TgCmd (TG_CH_CMD, TG_CMD_DEALLOC, k, TG_CH_CTX (k), 0, L"ch dealloc")) {
        return EFI_DEVICE_ERROR;
      }
    }
  }

  if (TG_STATE (TG_EV_CTX) != 0) {
    Print (L"touchgpi: ev busy (state %u), reset+dealloc\n", TG_STATE (TG_EV_CTX));
    TgCmd (TG_EV_CMD, TG_CMD_RESET, 0, TG_EV_CTX, 1, L"ev reset");
    if (!TgCmd (TG_EV_CMD, TG_CMD_DEALLOC, 0, TG_EV_CTX, 0, L"ev dealloc")) {
      return EFI_DEVICE_ERROR;
    }
  }

  // SE3 in GPI mode (geni_se_select_mode GENI_GPI_DMA); TZ already left DMA_MODE_EN=1
  if (((TG_RD (TG_SE_DMA_MODE_EN) & BIT0) == 0) || (TG_RD (TG_SE_GSI_EVENT_EN) != 0xF)) {
    TG_WR (TG_SE_DMA_MODE_EN, TG_RD (TG_SE_DMA_MODE_EN) | BIT0);
    TG_WR (TG_SE_GSI_EVENT_EN, 0xF);
    Print (L"touchgpi: se3 -> dma_mode=%08x gsi_ev=%08x\n", TG_RD (TG_SE_DMA_MODE_EN), TG_RD (TG_SE_GSI_EVENT_EN));
  }

  // event ring (gpi_alloc_ev_chan): ALLOCATE, program context, then hand all slots to HW via the doorbell
  if (!TgCmd (TG_EV_CMD, TG_CMD_ALLOC, 0, TG_EV_CTX, 1, L"ev alloc")) {
    return EFI_DEVICE_ERROR;
  }

  TG_WR (TG_EV_CTX + 0x00, (16U << 24) | (1U << 16) | 2U);  // el_size 16, INTYPE_IRQ, CHTYPE_GPI_EV
  TG_WR (TG_EV_CTX + 0x04, TG_EV_LEN);
  TG_WR (TG_EV_CTX + 0x08, (UINT32)(Pa + EFI_PAGE_SIZE));
  TG_WR (TG_EV_CTX + 0x0C, 0);
  TG_WR (TG_EV_DB + 4, 0);
  TG_WR (TG_EV_CTX + 0x20, 0);
  TG_WR (TG_EV_CTX + 0x28, 0);
  TG_WR (TG_EV_CTX + 0x2C, 0);
  TG_WR (TG_EV_CTX + 0x30, 0);
  TG_WR (TG_EV_CTX + 0x34, 0);
  __asm__ volatile ("dsb sy" : : : "memory");
  TG_WR (TG_EV_DB, (UINT32)(Pa + EFI_PAGE_SIZE + TG_EV_LEN - 16));

  // channels (gpi_alloc_chan): ALLOCATE, program context + scratch (pair, proto, seid) + QOS
  for (k = 0; k < 2; k++) {
    if (!TgCmd (TG_CH_CMD, TG_CMD_ALLOC, k, TG_CH_CTX (k), 1, L"ch alloc")) {
      return EFI_DEVICE_ERROR;
    }

    TG_WR (TG_CH_CTX (k) + 0x00, (16U << 24) | (0U << 14) | ((k == 0 ? 1U : 0U) << 3) | 2U);  // TX = DIR_OUT
    TG_WR (TG_CH_CTX (k) + 0x04, TG_RING_LEN);
    TG_WR (TG_CH_CTX (k) + 0x08, (UINT32)(Pa + k * TG_RING_LEN));
    TG_WR (TG_CH_CTX (k) + 0x0C, 0);
    TG_WR (TG_CH_DB (k) + 4, 0);
    TG_WR (TG_CH_SCR (k, 0), ((k == 0 ? 1U : 0U) << 16) | (1U << 4) | 3U);  // pair chid, proto SPI, seid 3
    TG_WR (TG_CH_SCR (k, 1), 0);
    TG_WR (TG_CH_SCR (k, 2), 0);
    TG_WR (TG_CH_SCR (k, 3), 0);
    TG_WR (TG_CH_QOS (k), 1);
  }

  __asm__ volatile ("dsb sy" : : : "memory");
  for (k = 0; k < 2; k++) {
    if (!TgCmd (TG_CH_CMD, TG_CMD_START, k, TG_CH_CTX (k), 2, L"ch start")) {
      return EFI_DEVICE_ERROR;
    }
  }

  TgDump (L"started");
  mTxWp  = 0;
  mRxWp  = 0;
  mEvRp  = 0;
  mGpiUp = TRUE;
  return EFI_SUCCESS;
}

// one full-duplex transfer, CS0 asserted for its length only (FRAG=0), as setup_gsi_xfer builds it
STATIC
BOOLEAN
TgGpiXfer (
  IN  CONST UINT8  *Tx,
  OUT UINT8        *Rx,
  IN  UINTN        Len
  )
{
  UINT8                 *TxBuf = mTg + 0x800, *RxBuf = mTg + 0xC00, *Ev = mTg + EFI_PAGE_SIZE;
  EFI_PHYSICAL_ADDRESS  Pa     = (UINTN)mTg;
  UINT32                Seen   = 0, D[4];
  UINTN                 i;

  if ((Len == 0) || (Len > TG_MAX_XFER) || (mTxWp + 3 > TG_RING_LEN / 16) || (mRxWp + 1 > TG_RING_LEN / 16)) {
    Print (L"touchgpi: xfer len %u / ring full (tx %u rx %u)\n", Len, mTxWp, mRxWp);
    return FALSE;
  }

  CopyMem (TxBuf, Tx, Len);
  SetMem (RxBuf, Len, 0xEE);
  // CONFIG0: word_len 8-4, CPOL/CPHA 0, TX/RX pack; clk_div 2 (19.2 MHz / 2 = 9.6 MHz, DT max), clk_src DFS 0
  TgTre (0, mTxWp++, 4 | BIT24 | BIT25, 0, 2, (TG_TRE_CONFIG0 << 16) | TG_F_CHAIN);
  TgTre (0, mTxWp++, TG_SPI_DUPLEX | (0U << 8), 0, 0, (TG_TRE_GO << 16) | TG_F_CHAIN | TG_F_LINK);
  TgTre (0, mTxWp++, (UINT32)(Pa + 0x800), 0, (UINT32)Len, (TG_TRE_DMA << 16) | TG_F_IEOT);
  // shortcut: IEOT on the RX DMA TRE too (upstream leaves it 0; downstream sets it), so polling sees both EOTs
  TgTre (TG_RING_LEN, mRxWp++, (UINT32)(Pa + 0xC00), 0, (UINT32)Len, (TG_TRE_DMA << 16) | TG_F_IEOT);
  TgCacheFlush (mTg, EFI_PAGE_SIZE);

  // RX first, then TX
  TG_WR (TG_CH_DB (1), (UINT32)(Pa + TG_RING_LEN + 16 * mRxWp));
  TG_WR (TG_CH_DB (0), (UINT32)(Pa + 16 * mTxWp));

  for (i = 0; i < 200000 && Seen != 3; i++) {
    TgCacheFlush (Ev + 16 * mEvRp, 16);
    CopyMem (D, Ev + 16 * mEvRp, 16);
    if (((D[3] >> 16) & 0xFF) == 0) {
      gBS->Stall (1);
      continue;
    }

    Print (L"touchgpi: ev[%u] %08x %08x %08x %08x (type %02x chid %u code %u len %u)\n",
      mEvRp, D[0], D[1], D[2], D[3], (D[3] >> 16) & 0xFF, D[3] >> 24, D[2] >> 24, D[2] & 0xFFFFFF);
    Seen |= 1U << ((D[3] >> 24) & 1);
    ZeroMem (Ev + 16 * mEvRp, 16);
    TgCacheFlush (Ev + 16 * mEvRp, 16);
    mEvRp = (mEvRp + 1) % (TG_EV_LEN / 16);
  }

  if (Seen != 3) {
    Print (L"touchgpi: xfer timeout, events seen mask=%x\n", Seen);
    TgDump (L"xfer-timeout");
    return FALSE;
  }

  TgCacheFlush (RxBuf, Len);
  CopyMem (Rx, RxBuf, Len);
  return TRUE;
}

// ---- bit-banged SPI mode 0 on gpio10 (MISO) / 11 (MOSI) / 12 (CLK) / 13 (CS), macOS bitbang_fast_transfer ----
#define TG_TLMM_CTL(n)  (0x0F100000UL + 0x1000UL * (n))
#define TG_TLMM_IO(n)   (TG_TLMM_CTL (n) + 4)

STATIC
VOID
TgBbInit (
  VOID
  )
{
  TG_WR (TG_TLMM_IO (13), 2);                 // level first: CS high
  TG_WR (TG_TLMM_CTL (13), (2U << 6) | BIT9); // GPIO, 6 mA, output, no pull
  TG_WR (TG_TLMM_IO (12), 0);
  TG_WR (TG_TLMM_CTL (12), (2U << 6) | BIT9);
  TG_WR (TG_TLMM_IO (11), 0);
  TG_WR (TG_TLMM_CTL (11), (2U << 6) | BIT9);
  TG_WR (TG_TLMM_CTL (10), (2U << 6));        // input
  gBS->Stall (1000);
  Print (L"touchgpi: bitbang pins ctl10..13 %08x %08x %08x %08x in=%u\n",
    TG_RD (TG_TLMM_CTL (10)), TG_RD (TG_TLMM_CTL (11)), TG_RD (TG_TLMM_CTL (12)), TG_RD (TG_TLMM_CTL (13)),
    TG_RD (TG_TLMM_IO (10)) & 1);
}

STATIC
BOOLEAN
TgBbXfer (
  IN  CONST UINT8  *Tx,
  OUT UINT8        *Rx,
  IN  UINTN        Len
  )
{
  UINTN  i;
  INTN   b;
  UINT8  o, v;

  TG_WR (TG_TLMM_IO (13), 0);
  (VOID)TG_RD (TG_TLMM_IO (12));
  for (i = 0; i < Len; i++) {
    o = Tx[i];
    v = 0;
    for (b = 7; b >= 0; b--) {
      TG_WR (TG_TLMM_IO (11), ((o >> b) & 1) ? 2 : 0);
      (VOID)TG_RD (TG_TLMM_IO (11));          // settle before the rising edge
      TG_WR (TG_TLMM_IO (12), 2);
      (VOID)TG_RD (TG_TLMM_IO (12));
      v = (UINT8)((v << 1) | (TG_RD (TG_TLMM_IO (10)) & 1));
      TG_WR (TG_TLMM_IO (12), 0);
    }

    Rx[i] = v;
  }

  (VOID)TG_RD (TG_TLMM_IO (12));
  TG_WR (TG_TLMM_IO (13), 2);
  gBS->Stall (5);
  return TRUE;
}

// ---- Novatek SPI protocol (hakios.novatek_ruan.h / Linux nt36xxx_spi) ----
STATIC
BOOLEAN
TgNvtWrite (
  IN TG_XFER  X,
  IN UINT32   Addr,
  IN UINT8    Val
  )
{
  UINT8  Tx[3] = { 0xFF, (UINT8)(Addr >> 15), (UINT8)(Addr >> 7) }, Rx[3];

  if (!X (Tx, Rx, 3)) {
    return FALSE;
  }

  Tx[0] = (UINT8)((Addr & 0x7F) | 0x80);
  Tx[1] = Val;
  return X (Tx, Rx, 2);
}

STATIC
BOOLEAN
TgNvtRead (
  IN  TG_XFER  X,
  IN  UINT32   Addr,
  OUT UINT8    *Out,
  IN  UINTN    Len
  )
{
  UINT8  Tx[TG_MAX_XFER], Rx[TG_MAX_XFER];

  Tx[0] = 0xFF;
  Tx[1] = (UINT8)(Addr >> 15);
  Tx[2] = (UINT8)(Addr >> 7);
  if (!X (Tx, Rx, 3)) {
    return FALSE;
  }

  ZeroMem (Tx, Len + 2);
  Tx[0] = (UINT8)(Addr & 0x7F);
  if (!X (Tx, Rx, Len + 2)) {
    return FALSE;
  }

  CopyMem (Out, Rx + 2, Len);
  return TRUE;
}

STATIC
BOOLEAN
TgIdOk (
  IN CONST CHAR16  *Tag,
  IN CONST UINT8   *Id,
  IN UINTN         Len
  )
{
  UINTN  i;

  Print (L"touchgpi: %s id:", Tag);
  for (i = 0; i < Len; i++) {
    Print (L" %02x", Id[i]);
  }

  Print (L"\n");
  return (Len >= 6 && Id[3] == 0x32 && Id[4] == 0x65 && Id[5] == 0x03);
}

// raw read; if no match: engine reset + bootloader reset (ruan SWRST_SIF) + read again, as nvt_identify does
STATIC
BOOLEAN
TgIdentify (
  IN  TG_XFER       X,
  IN  CONST CHAR16  *Tag,
  OUT UINT8         *Id,
  IN  UINTN         Len
  )
{
  if (!TgNvtRead (X, TG_NVT_TRIM, Id, Len)) {
    return FALSE;
  }

  if (TgIdOk (Tag, Id, Len)) {
    return TRUE;
  }

  Print (L"touchgpi: %s no match, ENG_RST 0x5A + SWRST_SIF 0x69, retry\n", Tag);
  if (!TgNvtWrite (X, TG_NVT_ENG_RST, 0x5A)) {
    return FALSE;
  }

  gBS->Stall (11000);
  if (!TgNvtWrite (X, TG_NVT_SWRST, 0x69)) {
    return FALSE;
  }

  gBS->Stall (5000);
  return TgNvtRead (X, TG_NVT_TRIM, Id, Len) && TgIdOk (Tag, Id, Len);
}

EFI_STATUS
TouchGpiReadChipId (
  OUT UINT8  *Id,
  IN  UINTN  Len
  )
{
  EFI_STATUS  Status;

  if ((Id == NULL) || (Len < 6) || (Len > 16)) {
    return EFI_INVALID_PARAMETER;
  }

  Print (L"touchgpi: start (GPI GPII0 @0xA10000, SE3 seid 3, CS0)\n");
  Status = mGpiUp ? EFI_UNSUPPORTED : (EFI_STATUS)(EFI_UNSUPPORTED | (0 * (UINTN)TgGpiSetup));  // GPI register access hangs the bus on ruan (06:25 video): bit-bang only
  if (!EFI_ERROR (Status) && TgIdentify (TgGpiXfer, L"gpi", Id, Len)) {
    Print (L"touchgpi: NT36532 OK via GPI DMA\n");
    return EFI_SUCCESS;
  }

  Print (L"touchgpi: GPI path failed (%r), bit-bang fallback\n", Status);
  TgBbInit ();
  if (TgIdentify (TgBbXfer, L"bitbang", Id, Len)) {
    Print (L"touchgpi: NT36532 OK via bit-bang\n");
    return EFI_SUCCESS;
  }

  Print (L"touchgpi: no NT36532 answer\n");
  return EFI_NOT_FOUND;
}
