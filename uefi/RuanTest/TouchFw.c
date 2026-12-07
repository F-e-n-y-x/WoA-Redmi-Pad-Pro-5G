/** @file
  ruan touch SE3 FIFO enable. Offsets and order from Linux drivers/soc/qcom/qcom-geni-se.c (geni_load_se_fw,
  geni_configure_xfer_mode) and include/linux/soc/qcom/geni-se.h. See windows/research/touch-fifo.md.
**/
#include <Library/UefiLib.h>
#include "TouchFw.h"

#define TFW_SE3                 0x00A8C000UL
#define TFW_RD(o)               (*(volatile UINT32 *)(UINTN)(TFW_SE3 + (o)))
#define TFW_WR(o, v)            (*(volatile UINT32 *)(UINTN)(TFW_SE3 + (o)) = (v))

#define TFW_GENI_IF_DISABLE_RO   0x0064  // bit0 = FIFO interface disabled (read-only view)
#define TFW_GENI_FW_REVISION_RO  0x0068  // bits 15:8 protocol (1 = SPI)
#define TFW_SE_GENI_DMA_MODE_EN  0x0258  // bit0 GENI_DMA_MODE_EN
#define TFW_SE_GSI_EVENT_EN      0x0E18
#define TFW_SE_IRQ_EN            0x0E1C  // DMA_RX | DMA_TX | GENI_M | GENI_S = 0xF
#define TFW_SE_DMA_IF_EN         0x2004  // bit0 DMA_IF_EN
#define TFW_SE_FIFO_IF_DISABLE   0x2008  // bit0 FIFO_IF_DISABLE (writable copy, programmed at fw load)

STATIC
VOID
TfwDump (
  IN CONST CHAR16  *Tag
  )
{
  Print (
    L"touchfw: %s fw_rev=%08x if_dis_ro=%08x fifo_if_dis=%08x dma_if_en=%08x dma_mode=%08x gsi_ev=%08x se_irq_en=%08x\n",
    Tag,
    TFW_RD (TFW_GENI_FW_REVISION_RO),
    TFW_RD (TFW_GENI_IF_DISABLE_RO),
    TFW_RD (TFW_SE_FIFO_IF_DISABLE),
    TFW_RD (TFW_SE_DMA_IF_EN),
    TFW_RD (TFW_SE_GENI_DMA_MODE_EN),
    TFW_RD (TFW_SE_GSI_EVENT_EN),
    TFW_RD (TFW_SE_IRQ_EN)
    );
}

EFI_STATUS
TouchSeFifoEnable (
  VOID
  )
{
  TfwDump (L"before");
  if (((TFW_RD (TFW_GENI_FW_REVISION_RO) >> 8) & 0xFF) != 1) {
    Print (L"touchfw: SE3 protocol is not SPI, no change\n");
    return EFI_NOT_READY;
  }

  if ((TFW_RD (TFW_GENI_IF_DISABLE_RO) & BIT0) == 0) {
    Print (L"touchfw: FIFO interface already enabled\n");
  } else {
    // Printed first: if TZ/xPU aborts this write, the panel shows this as the last line.
    Print (L"touchfw: clearing FIFO_IF_DISABLE @0x%x\n", TFW_SE3 + TFW_SE_FIFO_IF_DISABLE);
    TFW_WR (TFW_SE_FIFO_IF_DISABLE, TFW_RD (TFW_SE_FIFO_IF_DISABLE) & ~BIT0);
    TfwDump (L"after-write");
    if ((TFW_RD (TFW_GENI_IF_DISABLE_RO) & BIT0) != 0) {
      Print (L"touchfw: write ignored, SE3 stays GSI-only (TZ-locked?)\n");
      return EFI_ACCESS_DENIED;
    }
  }

  // geni_configure_xfer_mode(GENI_SE_FIFO)
  TFW_WR (TFW_SE_GENI_DMA_MODE_EN, TFW_RD (TFW_SE_GENI_DMA_MODE_EN) & ~BIT0);
  TFW_WR (TFW_SE_IRQ_EN, 0xF);
  TFW_WR (TFW_SE_GSI_EVENT_EN, 0);
  TfwDump (L"fifo-mode");
  return EFI_SUCCESS;
}
