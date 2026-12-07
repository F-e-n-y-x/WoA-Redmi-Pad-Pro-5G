/** @file
  ruan touch (NT36532 on QUP wrapper 1 SE3, 0x0A8C000): chip-ID read without the SE FIFO.
  1) GPI DMA (GSI mode, GPII 0 of gpi_dma1 @0xA00000), polled.  2) Fallback: bit-banged SPI on gpio10-13,
  the path the macOS port uses on this tablet. See windows/research/touch-gpi.md.
**/
#ifndef RUAN_TOUCH_GPI_H_
#define RUAN_TOUCH_GPI_H_

#include <Uefi.h>

/**
  Reads Len (<= 16) bytes of the NT36532 chip-ID/trim register 0x1FB104 into Id.
  QUP wrapper 1 clocks (m/s-ahb, core, core2x, s3 @19.2 MHz) must already be on (TouchProbe step 1).
  Tries GPI DMA first; if that fails or the ID does not match, runs the Novatek identify sequence over bit-banged SPI.

  @retval EFI_SUCCESS            Id[3..5] = 32 65 03 (NT36532).
  @retval EFI_NOT_FOUND          Transfers ran but the ID does not match.
  @retval EFI_INVALID_PARAMETER  Bad arguments.
  @retval other                  GPI setup/transfer error and the bit-bang fallback also failed.
**/
EFI_STATUS
TouchGpiReadChipId (
  OUT UINT8  *Id,
  IN  UINTN  Len
  );

#endif
