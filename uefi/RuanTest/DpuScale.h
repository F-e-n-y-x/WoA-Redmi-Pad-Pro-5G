// SM7435 DPU (MDSS) boot-display helpers: read-only register dump, and the VIG0 QSEED3LITE upscale of a GOP window.
#ifndef DPU_SCALE_H
#define DPU_SCALE_H

VOID       DpuDump (VOID);
EFI_STATUS DpuScale (IN UINT32 W, IN UINT32 H, IN EFI_PHYSICAL_ADDRESS WinBase, IN UINT32 Stride);
VOID       DpuRestore (VOID);

#endif
