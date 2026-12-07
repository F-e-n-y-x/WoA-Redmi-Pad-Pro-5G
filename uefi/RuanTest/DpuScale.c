// SM7435 (parrot) DPU boot display: read-only dump, and a VIG0 QSEED3LITE upscale so a smaller GOP window fills the panel.
// Addresses: ruan-live.dts qcom,mdss_mdp@ae00000 (mdp_phys 0xae00000; every qcom,sde-*-off is relative to it).
// Register recipe: Linux drivers/gpu/drm/msm/disp/dpu1 (torvalds master, copies in /DATA/fast/research/review-1202/clones/mainline):
// dpu_hw_sspp.c L21-37/L88/L347/L373-427, dpu_hw_sspp.h L66-84/L357-377, dpu_hw_util.c L17-50/L289-389, dpu_plane.c L37-38/L53-56/L423-511.
// Notes, values and test steps: windows/research/gpu.md "Stage 1".
#include <PiDxe.h>  // DxeServicesTableLib needs the PI DXE types
#include <Library/DxeServicesTableLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>

#include "DpuScale.h"

#define MDSS_BASE  0x0AE00000UL
#define MDSS_LEN   0x00100000UL                // mdp_phys (0x84000) + DSI0 0xae94000; MemoryMapLib has no entry for it
#define MDP_TOP    (MDSS_BASE + 0x1000)        // qcom,sde-off, sde-len 0x494
#define VIG0       (MDSS_BASE + 0x5000)        // sde-sspp-off[0], type "vig" (the only pipe with a scaler)
#define DMA0       (MDSS_BASE + 0x25000)
#define DMA1       (MDSS_BASE + 0x27000)
#define QSEED      (VIG0 + 0xA00)              // sde-vig-qseed-off, size 0xe0, qseedv3lite, scalar-version 0x3001
#define CTL0       (MDSS_BASE + 0x16000)       // sde-ctl-off[0], display-pref "primary"
#define LM0        (MDSS_BASE + 0x45000)       // sde-mixer-off[0], display-pref "primary"
#define PP0        (MDSS_BASE + 0x6A000)
#define INTF1      (MDSS_BASE + 0x36000)       // sde-intf-off[1], type "dsi"
#define DSI0       0x0AE94000UL                // qcom,mdss_dsi_ctrl0@ae94000, len 0x400

#define PANEL_W    1600
#define PANEL_H    2560
#define SIZE(w, h) (((UINT32)(h) << 16) | (UINT32)(w))

// SSPP (dpu_hw_sspp.c L21-37, L88)
#define SSPP_SRC_SIZE       0x00
#define SSPP_SRC_XY         0x08
#define SSPP_OUT_SIZE       0x0C
#define SSPP_OUT_XY         0x10
#define SSPP_SRC0_ADDR      0x14
#define SSPP_SRC_YSTRIDE0   0x24
#define SSPP_SRC_FORMAT     0x30
#define SSPP_SRC_OP_MODE    0x38
#define SSPP_PE_C0_LR       0x100              // SW_PIX_EXT_{C0,C1C2,C3}_{LR,TB,REQ_PIXELS}: +0x10 per component
#define SSPP_PE_C0_TB       0x104
#define SSPP_PE_C0_REQ      0x108
#define OP_PE_OVERRIDE      BIT31
// QSEED3 / 3LITE (dpu_hw_util.c L17-50)
#define QS_HW_VERSION       0x00
#define QS_OP_MODE          0x04
#define QS_PHASE_STEP_Y_H   0x10
#define QS_PHASE_STEP_Y_V   0x14
#define QS_PHASE_STEP_UV_H  0x18
#define QS_PHASE_STEP_UV_V  0x1C
#define QS_PRELOAD          0x20
#define QS_SRC_SIZE_Y_RGB_A 0x40
#define QS_SRC_SIZE_UV      0x44
#define QS_DST_SIZE         0x48
#define QS_PHASE_INIT_Y_H   0x90               // .._Y_V 0x94, .._UV_H 0x98, .._UV_V 0x9C (scaler_version != 0x1002)
// CTL: FLUSH +0x18, VIG0 = bit 0 (the macOS DPU flip uses the same write every frame, gpu.md)
#define CTL_FLUSH           0x18
#define INTF_FRAME_COUNT    0xAC               // macOS vsync poll

#define RD(a)     (*(volatile UINT32 *)(UINTN)(a))
#define WR(a, v)  (*(volatile UINT32 *)(UINTN)(a) = (v))

STATIC EFI_STATUS mMapped = EFI_NOT_STARTED;

// MemoryMapLib does not map MDSS: add it to the GCD as uncached MMIO and let CpuDxe map it (RuanTest only).
STATIC
EFI_STATUS
DpuMap (VOID)
{
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR D;

  if (mMapped == EFI_NOT_STARTED) {
    if (!EFI_ERROR (gDS->GetMemorySpaceDescriptor (MDSS_BASE, &D)) && D.GcdMemoryType == EfiGcdMemoryTypeNonExistent) {
      gDS->AddMemorySpace (EfiGcdMemoryTypeMemoryMappedIo, MDSS_BASE, MDSS_LEN, EFI_MEMORY_UC);
    }

    mMapped = gDS->SetMemorySpaceAttributes (MDSS_BASE, MDSS_LEN, EFI_MEMORY_UC);
    Print (L"RuanTest: dpu: map MDSS 0x%08x+0x%x: %r\n", (UINT32)MDSS_BASE, (UINT32)MDSS_LEN, mMapped);
  }

  return mMapped;
}

STATIC
VOID
PipeLine (IN CONST CHAR16 *Name, IN UINTN B)
{
  Print (L"dpu %s: src %ux%u @%u,%u out %ux%u @%u,%u addr %08x ystride %08x fmt %08x op %08x\n", Name,
         RD (B + SSPP_SRC_SIZE) & 0xFFFF, RD (B + SSPP_SRC_SIZE) >> 16, RD (B + SSPP_SRC_XY) & 0xFFFF, RD (B + SSPP_SRC_XY) >> 16,
         RD (B + SSPP_OUT_SIZE) & 0xFFFF, RD (B + SSPP_OUT_SIZE) >> 16, RD (B + SSPP_OUT_XY) & 0xFFFF, RD (B + SSPP_OUT_XY) >> 16,
         RD (B + SSPP_SRC0_ADDR), RD (B + SSPP_SRC_YSTRIDE0), RD (B + SSPP_SRC_FORMAT), RD (B + SSPP_SRC_OP_MODE));
}

// Read-only. Ranges stay inside the block sizes the DT gives (holes can raise an SError); all-zero rows are left out.
VOID
DpuDump (VOID)
{
  STATIC CONST struct {
    CONST CHAR16 *Name;
    UINTN         Base;
    UINTN         Len;
  } R[] = {
    { L"MDSS",  MDSS_BASE, 0x20  }, { L"TOP",  MDP_TOP, 0x494 }, { L"VIG0", VIG0, 0x328 }, { L"QSEED", QSEED, 0xE0 },
    { L"DMA0",  DMA0,      0x40  }, { L"DMA1", DMA1,    0x40  }, { L"CTL0", CTL0, 0x204 }, { L"LM0",   LM0,   0x130 },
    { L"PP0",   PP0,       0xD4  }, { L"INTF1", INTF1,  0x2C4 }, { L"DSI0", DSI0, 0x400 },
  };
  UINT32 Fc;

  if (EFI_ERROR (DpuMap ())) {
    return;
  }

  for (UINTN i = 0; i < ARRAY_SIZE (R); i++) {
    for (UINTN o = 0; o < R[i].Len; o += 16) {
      UINT32 V[4] = { 0, 0, 0, 0 };

      for (UINTN k = 0; k < 4 && o + 4 * k < R[i].Len; k++) {
        V[k] = RD (R[i].Base + o + 4 * k);
      }

      if (V[0] | V[1] | V[2] | V[3]) {
        Print (L"dpu %s %08x +%03x: %08x %08x %08x %08x\n", R[i].Name, (UINT32)R[i].Base, (UINT32)o, V[0], V[1], V[2], V[3]);
      }
    }
  }

  PipeLine (L"VIG0", VIG0);
  PipeLine (L"DMA0", DMA0);
  PipeLine (L"DMA1", DMA1);
  Fc = RD (INTF1 + INTF_FRAME_COUNT);
  gBS->Stall (50000);
  Print (L"dpu: CTL0 layer(LM0) %08x flush %08x; QSEED ver %08x op %08x; INTF1 en %08x frames %u -> %u in 50 ms\n", RD (CTL0),
         RD (CTL0 + CTL_FLUSH), RD (QSEED + QS_HW_VERSION), RD (QSEED + QS_OP_MODE), RD (INTF1), Fc, RD (INTF1 + INTF_FRAME_COUNT));
}

#define NREG  25
STATIC UINTN   mAddr[NREG];
STATIC UINT32  mOld[NREG];
STATIC BOOLEAN mScaled;

// Write CTL0 flush (VIG0) and wait until the hardware latched it at the next vsync (60 Hz: < 17 ms).
STATIC
BOOLEAN
Flush (VOID)
{
  WR (CTL0 + CTL_FLUSH, BIT0);
  for (UINTN i = 0; i < 100; i++) {
    if ((RD (CTL0 + CTL_FLUSH) & BIT0) == 0) {
      return TRUE;
    }

    gBS->Stall (1000);
  }

  return FALSE;
}

VOID
DpuRestore (VOID)
{
  if (!mScaled) {
    return;
  }

  for (UINTN i = NREG; i-- > 0; ) {
    WR (mAddr[i], mOld[i]);
  }

  mScaled = FALSE;
  Flush ();
}

// The GOP window WxH (centred in the native 1600x2560 buffer, stride Stride pixels, first pixel at WinBase) is cropped by
// the VIG0 source rect and upscaled to the full panel. Only if VIG0 shows exactly the 1:1 native scanout XBL leaves
// behind; otherwise nothing is written and the letterbox stays.
EFI_STATUS
DpuScale (IN UINT32 W, IN UINT32 H, IN EFI_PHYSICAL_ADDRESS WinBase, IN UINT32 Stride)
{
  UINT32 X = (PANEL_W - W) / 2, Y = (PANEL_H - H) / 2;
  UINT32 Fmt, StepX, StepY, QsOp, Ver;

  if (W == 0 || H == 0 || W >= PANEL_W || H >= PANEL_H || mScaled || EFI_ERROR (DpuMap ())) {
    return EFI_INVALID_PARAMETER;
  }

  Fmt = RD (VIG0 + SSPP_SRC_FORMAT);
  Ver = RD (QSEED + QS_HW_VERSION);
  PipeLine (L"VIG0 before", VIG0);
  Print (L"dpu: QSEED ver %08x op %08x, CTL0 flush %08x\n", Ver, RD (QSEED + QS_OP_MODE), RD (CTL0 + CTL_FLUSH));
  if (RD (VIG0 + SSPP_SRC_SIZE) != SIZE (PANEL_W, PANEL_H) || RD (VIG0 + SSPP_OUT_SIZE) != SIZE (PANEL_W, PANEL_H) ||
      RD (VIG0 + SSPP_SRC_XY) != 0 || RD (VIG0 + SSPP_OUT_XY) != 0 || Stride != PANEL_W ||
      (RD (VIG0 + SSPP_SRC_YSTRIDE0) & 0xFFFF) != PANEL_W * 4 ||
      (UINT64)RD (VIG0 + SSPP_SRC0_ADDR) + ((UINT64)Y * Stride + X) * 4 != WinBase ||  // DPU fetches the buffer Windows draws
      (Fmt >> 30) != 0 || ((Fmt >> 9) & 3) != 3 ||                                       // linear, 4 bytes per pixel
      (RD (QSEED + QS_OP_MODE) & BIT0) != 0 || Ver == 0 || Ver == 0xFFFFFFFF ||          // scaler present and still bypassed
      (RD (CTL0 + CTL_FLUSH) & BIT0) != 0) {
    return EFI_UNSUPPORTED;
  }

  // _dpu_plane_setup_scaler3: phase step = (1 << 21) * src / dst; preload = QSEED4 defaults (version >= 0x3000);
  // y_rgb_filter_cfg = DPU_SCALE_BIL (= 3, enum dpu_hw_filter_yuv), blend_cfg 1, no LUT, no detail enhancer.
  StepX = (UINT32)(((UINT64)1 << 21) * W / PANEL_W);
  StepY = (UINT32)(((UINT64)1 << 21) * H / PANEL_H);
  QsOp  = BIT0 | (3U << 16) | BIT31 | BIT14;  // BIT14: not a 10-bit DX format
  if (Fmt & BIT8) {
    QsOp |= BIT10 | (1U << 29);  // SRCC3_EN (alpha) in the format: alpha_filter_cfg = DPU_SCALE_ALPHA_BIL
  }

  {
    CONST struct {
      UINTN  Addr;
      UINT32 Val;
    } N[NREG] = {
      { VIG0 + SSPP_SRC_SIZE,          SIZE (W, H) },  // dpu_hw_setup_rects_impl: crop = the GOP window
      { VIG0 + SSPP_SRC_XY,            (Y << 16) | X },
      { VIG0 + SSPP_PE_C0_LR,          0 },            // setup_pe_config: no extra fetch/repeat, REQ = src size
      { VIG0 + SSPP_PE_C0_TB,          0 },
      { VIG0 + SSPP_PE_C0_REQ,         SIZE (W, H) },
      { VIG0 + SSPP_PE_C0_LR + 0x10,   0 },
      { VIG0 + SSPP_PE_C0_TB + 0x10,   0 },
      { VIG0 + SSPP_PE_C0_REQ + 0x10,  SIZE (W, H) },
      { VIG0 + SSPP_PE_C0_LR + 0x20,   0 },
      { VIG0 + SSPP_PE_C0_TB + 0x20,   0 },
      { VIG0 + SSPP_PE_C0_REQ + 0x20,  SIZE (W, H) },
      { VIG0 + SSPP_SRC_OP_MODE,       RD (VIG0 + SSPP_SRC_OP_MODE) | OP_PE_OVERRIDE },
      { QSEED + QS_PHASE_INIT_Y_H,     0 },
      { QSEED + QS_PHASE_INIT_Y_H + 4, 0 },
      { QSEED + QS_PHASE_INIT_Y_H + 8, 0 },
      { QSEED + QS_PHASE_INIT_Y_H + 12, 0 },
      { QSEED + QS_PHASE_STEP_Y_H,     StepX },
      { QSEED + QS_PHASE_STEP_Y_V,     StepY },
      { QSEED + QS_PHASE_STEP_UV_H,    StepX },
      { QSEED + QS_PHASE_STEP_UV_V,    StepY },
      { QSEED + QS_PRELOAD,            0x02040204 },   // x 4, y 2 for both components
      { QSEED + QS_SRC_SIZE_Y_RGB_A,   SIZE (W, H) },  // RGB: the UV size equals the Y size
      { QSEED + QS_SRC_SIZE_UV,        SIZE (W, H) },
      { QSEED + QS_DST_SIZE,           SIZE (PANEL_W, PANEL_H) },
      { QSEED + QS_OP_MODE,            QsOp },         // last, as in dpu_hw_setup_scaler3 (restored first)
    };

    for (UINTN i = 0; i < NREG; i++) {
      mAddr[i] = N[i].Addr;
      mOld[i]  = RD (N[i].Addr);
    }

    for (UINTN i = 0; i < NREG; i++) {
      WR (N[i].Addr, N[i].Val);
    }
  }

  mScaled = TRUE;
  if (!Flush ()) {
    DpuRestore ();
    Print (L"dpu: flush did not clear in 100 ms, registers restored (letterbox)\n");
    return EFI_TIMEOUT;
  }

  PipeLine (L"VIG0 after", VIG0);
  Print (L"dpu: scaled %ux%u -> %ux%u: step %06x/%06x QSEED op %08x\n", W, H, PANEL_W, PANEL_H, StepX, StepY, RD (QSEED + QS_OP_MODE));
  return EFI_SUCCESS;
}
