/** @file
  ruan touch SE3 (QUP wrapper 1, 0x0A8C000): switch the GENI SPI engine from GSI-only to FIFO mode.
**/
#ifndef RUAN_TOUCH_FW_H_
#define RUAN_TOUCH_FW_H_

#include <Uefi.h>

/**
  Clears FIFO_IF_DISABLE on SE3 the way Linux geni_load_se_fw() does after loading SE firmware.
  The QUP clocks must already be on (TouchProbe step 1). No loops, every step is printed.

  @retval EFI_SUCCESS        FIFO interface enabled (or already enabled), FIFO transfer mode set.
  @retval EFI_NOT_READY      SE3 does not run SPI firmware.
  @retval EFI_ACCESS_DENIED  The write did not take (register locked by TZ/xPU).
**/
EFI_STATUS
TouchSeFifoEnable (
  VOID
  );

#endif
