// Read-only dump of what Qualcomm's UEFI leaves on the ADSP (LPASS) link at BDS time: ADSP PAS state, the IMEM load-info table,
// the SMEM partition table, the GLINK SMEM items of every remote edge (descriptor 478, FIFOs 479/480), the ADSP's SMP2P items,
// a few IPCC words, which Qualcomm UEFI protocols are installed (and by which driver), and the charger/GLINK lines in the log buffer.
// Why and how to read the result: windows/research/adsp.md.
// STRICTLY READ-ONLY: no SMEM allocation, no hardware mutex, no IPCC/mailbox write, no SCM call that changes state (only TZ PIL
// fn 0x07 is_supported and fn 0x1A, which Windows qcpil.sys uses as its "already loaded" query), no QDSP6 register access.
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PeCoffGetEntryPointLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/EFIScm.h>
#include <Protocol/LoadedImage.h>

#include "QcomSmem.h"
#include "AdspDump.h"

#define ADSP_PAS_ID      1             // uefipil.cfg [FULL_ADSP] SubsysID
#define ADSP_PID         2             // ruan-live.dts glink-edge "lpass" / smp2p-adsp qcom,remote-pid
#define SMEM_BASE        ((UINTN)0x80900000)  // MemoryMapLib "SMEM", uncached
#define SMEM_SIZE        0x200000U
#define ITEM_GLINK_DESC  478           // SMEM_GLINK_NATIVE_XPRT_DESCRIPTOR: tx tail, tx head, rx tail, rx head (apps view)
#define ITEM_GLINK_TX    479           // FIFO_0, apps -> remote, allocated by apps
#define ITEM_GLINK_RX    480           // FIFO_1, remote -> apps, allocated by the remote
#define ITEM_SMP2P_IN    443           // ruan-live.dts smp2p-adsp qcom,smem = <443 429>: inbound (ADSP writes)
#define ITEM_SMP2P_OUT   429           // outbound (apps writes "master-kernel", "sleepstate", "rdbg")
#define ITEM_SSR_ADSP    423           // ADSP subsystem failure reason text (macOS RuanAdsp kItemCrash)
#define IPCC_BASE        ((UINTN)0x0ED18000)  // ipcc@ed18000 APSS window; only words below SEND (0x0c) are read
#define IMEM_LOAD_INFO   ((UINTN)0x146AA94C)  // uefipil.cfg ImageLoadInfoBase
#define IMEM_LOAD_SIZE   200
#define LOG_BUF          ((UINTN)0xA7605000)  // MemoryMapLib "Log Buffer"
#define LOG_BUF_SIZE     0x8000U
#define SMP2P_MAGIC      0x504D5324U   // "$SMP"
#define FIFO_CAP         0x10000U      // copy at most 64 KiB of a FIFO
#define MAX_PROTOS       512

STATIC QcomSmem  mSmem = { (volatile uint8_t *)SMEM_BASE, SMEM_SIZE };

STATIC
UINT64
NowMs (
  VOID
  )
{
  UINT64  Count, Freq;

  __asm__ volatile ("isb; mrs %0, cntvct_el0" : "=r" (Count));
  __asm__ volatile ("mrs %0, cntfrq_el0" : "=r" (Freq));
  return Freq ? Count / (Freq / 1000) : 0;
}

STATIC
UINT32
Rd (
  IN UINT32  Off
  )
{
  return qcom_smem_read32 (&mSmem, Off);
}

// ---- ADSP state ----
STATIC
VOID
ScmPas (
  IN QCOM_SCM_PROTOCOL  *Scm,
  IN UINT32             Fn,
  IN CONST CHAR16       *What
  )
{
  UINT64      Param[SCM_MAX_NUM_PARAMETERS];
  UINT64      Res[SCM_MAX_NUM_RESULTS];
  UINT32      SmcId = 0x02000000U | (2U << 8) | Fn;  // TZ_SYSCALL_CREATE_SMC_ID (SIP, TZ_SVC_PIL, Fn)
  EFI_STATUS  Status;

  if ((Scm == NULL) || (Scm->ScmSipSysCall == NULL)) {
    Print (L"adsp: scm %s: no SCM protocol\n", What);
    return;
  }

  ZeroMem (Param, sizeof (Param));
  ZeroMem (Res, sizeof (Res));
  Param[0] = ADSP_PAS_ID;
  Status   = Scm->ScmSipSysCall (Scm, SmcId, 1 /* ParamId: 1 value arg */, Param, Res);
  Print (L"adsp: scm %s smc 0x%08x pas %u: %r res %lx %lx %lx %lx\n", What, SmcId, ADSP_PAS_ID, Status, Res[0], Res[1], Res[2], Res[3]);
}

STATIC
VOID
LogImem (
  VOID
  )
{
  UINTN  Used = 0;

  for (UINTN i = 0; i + 20 <= IMEM_LOAD_SIZE; i += 20) {
    volatile UINT32  *E = (volatile UINT32 *)(IMEM_LOAD_INFO + i);
    CHAR8            Name[9];

    for (UINTN b = 0; b < 8; b++) {
      Name[b] = (CHAR8)(E[b / 4] >> (8 * (b % 4)));
      if ((Name[b] != 0) && ((Name[b] < 0x20) || (Name[b] > 0x7E))) {
        Name[b] = '?';
      }
    }

    Name[8] = 0;
    if ((E[0] | E[1] | E[2] | E[3] | E[4]) != 0) {
      Used++;
      Print (L"adsp: imem [%u] '%a' base 0x%08x%08x size 0x%x\n", (UINT32)(i / 20), Name, E[3], E[2], E[4]);
    }
  }

  Print (L"adsp: imem: %u of 10 load-info slots used\n", (UINT32)Used);
}

// ---- SMEM ----
STATIC
VOID
LogToc (
  VOID
  )
{
  UINT32  Toc = SMEM_SIZE - 0x1000;
  UINT32  Count;

  if (Rd (Toc) != 0x434f5424U) {
    Print (L"adsp: smem toc: no $TOC magic (0x%08x)\n", Rd (Toc));
    return;
  }

  Count = Rd (Toc + 8);
  Print (L"adsp: smem toc version %u entries %u\n", Rd (Toc + 4), Count);
  for (UINT32 i = 0; i < Count && i < 64; i++) {
    UINT32  E = Toc + 32 + i * 48;
    UINT32  H = Rd (E + 12);

    Print (L"adsp: smem part [%u] hosts %u<->%u off 0x%x size 0x%x flags 0x%x cacheline %u\n", i, H & 0xFFFF, H >> 16,
           Rd (E), Rd (E + 4), Rd (E + 8), Rd (E + 16));
  }
}

// The item in the apps<->Pid partition, else in the global one. Returns the place ("private"/"global") or NULL.
STATIC
CONST CHAR16 *
FindItem (
  IN  UINT16  Pid,
  IN  UINT16  Item,
  OUT UINT32  *Off,
  OUT UINT32  *Size
  )
{
  QcomSmemPartition  Part;

  if ((qcom_smem_partition (&mSmem, QCOM_SMEM_HOST_APPS, Pid, &Part) == 0) && (qcom_smem_find (&mSmem, &Part, Item, Off, Size) == 0)) {
    return L"private";
  }

  if ((qcom_smem_partition (&mSmem, QCOM_SMEM_HOST_GLOBAL, QCOM_SMEM_HOST_GLOBAL, &Part) == 0) &&
      (qcom_smem_find (&mSmem, &Part, Item, Off, Size) == 0))
  {
    return L"global";
  }

  return NULL;
}

// Every item id/size in the apps<->Pid partition (uncached list up from the header, cached list down from the end).
STATIC
VOID
ListItems (
  IN UINT16  Pid
  )
{
  QcomSmemPartition  P;
  int                Rc = qcom_smem_partition (&mSmem, QCOM_SMEM_HOST_APPS, Pid, &P);
  UINT32             At, End, Hdr, Last, E, N = 0;

  if (Rc != 0) {
    Print (L"adsp: items apps<->%u: no partition (rc %d)\n", Pid, Rc);
    return;
  }

  End = Rd (P.offset + 12);
  Print (L"adsp: items apps<->%u: part off 0x%x size 0x%x free_uncached 0x%x free_cached 0x%x\n", Pid, P.offset, P.size, End,
         Rd (P.offset + 16));
  for (At = 32; At + 16 <= End && N < 200; N++) {
    UINT32  W0 = Rd (P.offset + At), Sz = Rd (P.offset + At + 4), Pad = Rd (P.offset + At + 8);

    if ((W0 & 0xFFFF) != 0xA5A5) {
      Print (L"adsp: items: bad canary at +0x%x\n", At);
      break;
    }

    Print (L"adsp: item %u uncached size %u (pad %u)\n", W0 >> 16, Sz, Pad & 0xFFFF);
    At += 16 + (Pad >> 16) + Sz;
  }

  Hdr  = (16 + P.cacheline - 1) & ~(P.cacheline - 1);
  Last = Rd (P.offset + 16);
  for (E = P.size - Hdr; E > Last && N < 200; N++) {
    UINT32  W0 = Rd (P.offset + E), Sz = Rd (P.offset + E + 4);

    if (((W0 & 0xFFFF) != 0xA5A5) || (Sz > E)) {
      Print (L"adsp: items: bad cached entry at +0x%x\n", E);
      break;
    }

    Print (L"adsp: item %u cached size %u\n", W0 >> 16, Sz);
    if (E < Sz + Hdr) {
      break;
    }

    E -= Sz + Hdr;
  }
}

// ---- GLINK ----
STATIC
BOOLEAN
GlinkDesc (
  IN  UINT16  Pid,
  OUT UINT32  D[8]
  )
{
  UINT32  Off, Size;

  if ((FindItem (Pid, ITEM_GLINK_DESC, &Off, &Size) == NULL) || (Size < 16)) {
    return FALSE;
  }

  for (UINT32 i = 0; i < 8; i++) {
    D[i] = (i * 4 + 4 <= Size) ? Rd (Off + i * 4) : 0;
  }

  return TRUE;
}

STATIC
VOID
LogEdge (
  IN UINT16        Pid,
  IN CONST CHAR16  *Name
  )
{
  UINT32        D[8];
  UINT32        Off, TxSize = 0, RxSize = 0, Size;
  CONST CHAR16  *Where = FindItem (Pid, ITEM_GLINK_DESC, &Off, &Size);

  if (Where == NULL) {
    Print (L"adsp: glink %s (pid %u): no item 478 (UEFI never opened this edge)\n", Name, Pid);
    return;
  }

  GlinkDesc (Pid, D);
  if (FindItem (Pid, ITEM_GLINK_TX, &Off, &TxSize) == NULL) {
    TxSize = 0;
  }

  if (FindItem (Pid, ITEM_GLINK_RX, &Off, &RxSize) == NULL) {
    RxSize = 0;
  }

  Print (L"adsp: glink %s (pid %u): 478 %s size %u words %x %x %x %x %x %x %x %x\n", Name, Pid, Where, Size, D[0], D[1], D[2], D[3],
         D[4], D[5], D[6], D[7]);
  Print (L"adsp: glink %s: tx(479, apps->remote) size %u tail %u head %u unread %u | rx(480, remote->apps) size %u tail %u head %u unread %u\n",
         Name, TxSize, D[0], D[1], TxSize ? (D[1] + TxSize - D[0]) % TxSize : 0, RxSize, D[2], D[3], RxSize ? (D[3] + RxSize - D[2]) % RxSize : 0);
}

// Copies a FIFO with 32-bit reads, then logs GLINK OPEN commands (8-aligned: u16 cmd 2, u16 lcid, u32 name length, name),
// VERSION commands, printable strings, and the whole FIFO as hex (log only). The ring is not zeroed after use, so old opens remain.
STATIC
VOID
DumpFifo (
  IN UINT16        Item,
  IN CONST CHAR16  *Dir
  )
{
  UINT32  Off, Size, Len, Strings = 0, Opens = 0;
  UINT8   *B;
  CHAR8   Line[160];

  if (FindItem (ADSP_PID, Item, &Off, &Size) == NULL) {
    Print (L"adsp: fifo %u (%s): not there\n", Item, Dir);
    return;
  }

  Len = MIN (Size, FIFO_CAP) & ~3U;
  B   = AllocatePool (Len);
  if (B == NULL) {
    Print (L"adsp: fifo %u: no memory\n", Item);
    return;
  }

  for (UINT32 i = 0; i < Len; i += 4) {
    *(UINT32 *)(B + i) = Rd (Off + i);
  }

  Print (L"adsp: fifo %u (%s): smem off 0x%x size %u (copied %u)\n", Item, Dir, Off, Size, Len);
  for (UINT32 i = 0; i + 8 <= Len && Opens < 64; i += 8) {
    UINT16  Cmd = *(UINT16 *)(B + i), P1 = *(UINT16 *)(B + i + 2);
    UINT32  P2  = *(UINT32 *)(B + i + 4);

    if ((Cmd == 2) && (P2 >= 2) && (P2 <= 32) && (i + 8 + P2 <= Len) && (B[i + 8 + P2 - 1] == 0)) {
      BOOLEAN  Ok = TRUE;

      for (UINT32 k = 0; k + 1 < P2; k++) {
        Ok = Ok && (B[i + 8 + k] >= 0x20) && (B[i + 8 + k] < 0x7F);
      }

      if (Ok) {
        Print (L"adsp: fifo %u +0x%04x OPEN lcid %u '%a'\n", Item, i, P1, (CHAR8 *)(B + i + 8));
        Opens++;
      }
    } else if (((Cmd == 0) || (Cmd == 1)) && (P1 == 1) && (P2 < 0x100)) {
      Print (L"adsp: fifo %u +0x%04x VERSION%s v%u features 0x%x\n", Item, i, Cmd ? L"_ACK" : L"", P1, P2);
    }
  }

  for (UINT32 i = 0; i < Len && Strings < 64;) {
    UINT32  S = i;

    while (i < Len && B[i] >= 0x20 && B[i] < 0x7F) {
      i++;
    }

    if (i - S >= 4) {
      UINT32  n = MIN (i - S, 48U);

      CopyMem (Line, B + S, n);
      Line[n] = 0;
      Print (L"adsp: fifo %u str +0x%04x '%a'\n", Item, S, Line);
      Strings++;
    }

    i++;
  }

  for (UINT32 i = 0; i < Len; i += 32) {
    UINT32  *W = (UINT32 *)(B + i);

    if (i + 32 > Len) {
      break;
    }

    AsciiSPrint (Line, sizeof (Line), "adsp: hex %u +%04x: %08x %08x %08x %08x %08x %08x %08x %08x\n", Item, i, W[0], W[1], W[2], W[3],
                 W[4], W[5], W[6], W[7]);
    RuanLogOnly (Line);
  }

  FreePool (B);
}

// ---- SMP2P ----
STATIC
VOID
LogSmp2p (
  IN UINT16        Item,
  IN CONST CHAR16  *Dir
  )
{
  UINT32        Off, Size, W[5], Total;
  CONST CHAR16  *Where = FindItem (ADSP_PID, Item, &Off, &Size);

  if (Where == NULL) {
    Print (L"adsp: smp2p %u (%s): not there\n", Item, Dir);
    return;
  }

  for (UINT32 i = 0; i < 5; i++) {
    W[i] = (i * 4 + 4 <= Size) ? Rd (Off + i * 4) : 0;
  }

  Total = W[3] & 0xFFFF;
  Print (L"adsp: smp2p %u (%s): %s size %u magic %s ver %u feat 0x%x local %u remote %u total %u valid %u flags 0x%x\n", Item, Dir,
         Where, Size, W[0] == SMP2P_MAGIC ? L"ok" : L"BAD", W[1] & 0xFF, W[1] >> 8, W[2] & 0xFFFF, W[2] >> 16, Total, W[3] >> 16, W[4]);
  for (UINT32 i = 0; i < Total && i < 16 && 20 + 20 * (i + 1) <= Size; i++) {
    UINT32  E = Off + 20 + 20 * i;
    CHAR8   Name[17];

    for (UINT32 b = 0; b < 16; b++) {
      CHAR8  C = (CHAR8)(Rd (E + (b & ~3U)) >> (8 * (b % 4)));

      Name[b] = (C == 0 || (C >= 0x20 && C < 0x7F)) ? C : '?';
    }

    Name[16] = 0;
    Print (L"adsp: smp2p %u [%u] '%a' = 0x%08x\n", Item, i, Name, Rd (E + 16));
  }
}

// ---- protocols ----
typedef struct {
  CONST CHAR16  *Label;
  EFI_GUID      Guid;
} NAMED_GUID;

// Static evidence for each: windows/research/adsp.md "Protocols". "?" = inferred owner, settled by the inventory below.
STATIC NAMED_GUID  mNamed[] = {
  { L"SMEM (SmemDxe)",                { 0xF4E5C7D0, 0xD239, 0x47CB, { 0xAA, 0xCD, 0x7F, 0x66, 0xEF, 0x76, 0x32, 0x38 } } },
  { L"SCM (ScmDxe)",                  { 0x77ED108D, 0x8524, 0x4B8B, { 0x9D, 0x2E, 0x34, 0x98, 0x7A, 0xEC, 0xB9, 0xC1 } } },
  { L"IPCC (IPCCDxe)",                { 0x52858AD7, 0x8B16, 0x4137, { 0x9C, 0x64, 0xDF, 0xE0, 0x4D, 0x94, 0x2E, 0x80 } } },
  { L"GLINK? (GLinkDxe)",             { 0x3BFCF64D, 0x00CD, 0x41CB, { 0xBE, 0xA5, 0xA7, 0x6C, 0x3A, 0x24, 0x3D, 0xED } } },
  { L"PmicGlink? (PmicGlinkDxe)",     { 0x7429EB07, 0xF2E3, 0x4A6B, { 0xAA, 0x96, 0xC9, 0x09, 0xCD, 0x95, 0x6E, 0xF7 } } },
  { L"ChargerEx (ChargerExDxe)",      { 0x6EDC8A6D, 0x2663, 0x43CD, { 0x90, 0xFF, 0x46, 0x21, 0xFF, 0xD1, 0x0D, 0xF5 } } },
  { L"UsbPwrCtrl (UsbPwrCtrlDxe)",    { 0xE07DF17E, 0xE79E, 0x4150, { 0x93, 0x78, 0x50, 0x62, 0x3A, 0x14, 0x99, 0x4A } } },
  { L"PIL (PILDxe)",                  { 0x1F4F1DA3, 0x4D8D, 0x4894, { 0xBA, 0x2A, 0x13, 0xD3, 0x20, 0x7F, 0x97, 0x39 } } },
  { L"PIL proxy ADSP (PILProxyDxe)",  { 0x36FE27E1, 0x33E9, 0x45AD, { 0x98, 0xDA, 0xC8, 0x84, 0x38, 0xCA, 0x88, 0x16 } } },
};

typedef struct {
  EFI_GUID  Guid;
  UINT32    Handles;
  VOID      *Iface;
} PROTO_ROW;

typedef struct {
  UINTN        Base, Size;
  CONST CHAR8  *Name;
} IMAGE_ROW;

STATIC
CONST CHAR8 *
BaseName (
  IN CONST CHAR8  *Path
  )
{
  CONST CHAR8  *B = Path;

  for (CONST CHAR8 *S = Path; *S != 0; S++) {
    if ((*S == '/') || (*S == '\\')) {
      B = S + 1;
    }
  }

  return B;
}

STATIC
VOID
LogProtocols (
  VOID
  )
{
  EFI_HANDLE  *All = NULL;
  UINTN       N    = 0, NImg = 0, NRows = 0;
  PROTO_ROW   *Rows;
  IMAGE_ROW   *Img;

  for (UINTN i = 0; i < ARRAY_SIZE (mNamed); i++) {
    VOID        *If = NULL;
    EFI_STATUS  S   = gBS->LocateProtocol (&mNamed[i].Guid, NULL, &If);

    Print (L"adsp: proto %s %g: %r first qword 0x%lx\n", mNamed[i].Label, &mNamed[i].Guid, S,
           (!EFI_ERROR (S) && If != NULL) ? *(UINT64 *)If : 0);
  }

  if (EFI_ERROR (gBS->LocateHandleBuffer (AllHandles, NULL, NULL, &N, &All))) {
    Print (L"adsp: proto inventory: LocateHandleBuffer failed\n");
    return;
  }

  Rows = AllocateZeroPool (MAX_PROTOS * sizeof (PROTO_ROW));
  Img  = AllocateZeroPool (N * sizeof (IMAGE_ROW));
  if ((Rows == NULL) || (Img == NULL)) {
    Print (L"adsp: proto inventory: no memory\n");
    return;
  }

  for (UINTN h = 0; h < N; h++) {
    EFI_LOADED_IMAGE_PROTOCOL  *Li;
    EFI_GUID                   **G = NULL;
    UINTN                      Cnt = 0;

    if (!EFI_ERROR (gBS->HandleProtocol (All[h], &gEfiLoadedImageProtocolGuid, (VOID **)&Li)) && (Li->ImageBase != NULL)) {
      CONST CHAR8  *Pdb = (CONST CHAR8 *)PeCoffLoaderGetPdbPointer (Li->ImageBase);

      Img[NImg].Base = (UINTN)Li->ImageBase;
      Img[NImg].Size = (UINTN)Li->ImageSize;
      Img[NImg].Name = Pdb ? BaseName (Pdb) : "?";
      NImg++;
    }

    if (EFI_ERROR (gBS->ProtocolsPerHandle (All[h], &G, &Cnt))) {
      continue;
    }

    for (UINTN p = 0; p < Cnt; p++) {
      UINTN  r;

      for (r = 0; r < NRows && !CompareGuid (&Rows[r].Guid, G[p]); r++) {
      }

      if (r == NRows) {
        if (NRows == MAX_PROTOS) {
          continue;
        }

        CopyGuid (&Rows[r].Guid, G[p]);
        gBS->HandleProtocol (All[h], G[p], &Rows[r].Iface);
        NRows++;
      }

      Rows[r].Handles++;
    }

    FreePool (G);
  }

  Print (L"adsp: proto inventory: %u handles, %u images, %u distinct protocols\n", (UINT32)N, (UINT32)NImg, (UINT32)NRows);
  for (UINTN r = 0; r < NRows; r++) {
    CONST CHAR8  *Owner = "-";

    for (UINTN i = 0; i < NImg; i++) {
      if (((UINTN)Rows[r].Iface >= Img[i].Base) && ((UINTN)Rows[r].Iface < Img[i].Base + Img[i].Size)) {
        Owner = Img[i].Name;
      }
    }

    Print (L"adsp: proto %g handles %u iface %p owner %a\n", &Rows[r].Guid, Rows[r].Handles, Rows[r].Iface, Owner);
  }

  FreePool (Rows);
  FreePool (Img);
  FreePool (All);
}

// ---- Qualcomm DEBUG text in the shared log buffer ----
STATIC CONST CHAR8  *mKeys[] = { "Glink", "GLink", "glink", "Charger", "charger", "adsp", "ADSP", "PIL", "pil-" };

STATIC
VOID
LogBufferLines (
  VOID
  )
{
  CONST CHAR8  *Buf = (CONST CHAR8 *)LOG_BUF;
  UINTN        Lines = 0;

  for (UINTN i = 0; i < LOG_BUF_SIZE && Lines < 80; i++) {
    UINTN  k;

    for (k = 0; k < ARRAY_SIZE (mKeys); k++) {
      UINTN  L = AsciiStrLen (mKeys[k]);

      if ((i + L <= LOG_BUF_SIZE) && (CompareMem (Buf + i, mKeys[k], L) == 0)) {
        break;
      }
    }

    if (k == ARRAY_SIZE (mKeys)) {
      continue;
    }

    UINTN  S = i, E = i, n = 0;
    CHAR8  Line[161];

    while (S > 0 && i - S < 80 && Buf[S - 1] >= 0x20 && Buf[S - 1] < 0x7F) {
      S--;
    }

    while (E < LOG_BUF_SIZE && E - S < 160 && Buf[E] >= 0x20 && Buf[E] < 0x7F) {
      E++;
    }

    for (UINTN j = S; j < E; j++) {
      Line[n++] = Buf[j];
    }

    Line[n] = 0;
    Print (L"adsp: dbg %a\n", Line);
    Lines++;
    i = E;
  }

  Print (L"adsp: dbg: %u matching lines in the log buffer\n", (UINT32)Lines);
}

VOID
AdspDump (
  VOID
  )
{
  QCOM_SCM_PROTOCOL  *Scm = NULL;
  EFI_STATUS         Status;
  UINT32             D[8], Prev[8];
  UINT64             T0;
  CONST CHAR16       *Where;
  UINT32             Off, Size;

  Print (L"adsp: dump start t=%lu ms (read-only)\n", NowMs ());

  Status = gBS->LocateProtocol (&gQcomScmProtocolGuid, NULL, (VOID **)&Scm);
  Print (L"adsp: scm protocol %r rev 0x%lx\n", Status, EFI_ERROR (Status) ? 0 : Scm->Revision);
  ScmPas (EFI_ERROR (Status) ? NULL : Scm, 0x07, L"is_supported");
  ScmPas (EFI_ERROR (Status) ? NULL : Scm, 0x1A, L"state");
  LogImem ();

  LogToc ();
  LogEdge (1, L"modem");
  LogEdge (ADSP_PID, L"lpass");
  LogEdge (5, L"cdsp");
  LogEdge (13, L"wpss");
  ListItems (ADSP_PID);
  LogSmp2p (ITEM_SMP2P_IN, L"in, ADSP writes");
  LogSmp2p (ITEM_SMP2P_OUT, L"out, apps writes");

  Where = FindItem (ADSP_PID, ITEM_SSR_ADSP, &Off, &Size);
  if (Where != NULL) {
    CHAR8  Txt[129];
    UINT32 n = 0;

    for (; n < 128 && n < Size; n++) {
      CHAR8  C = (CHAR8)(Rd (Off + (n & ~3U)) >> (8 * (n % 4)));

      if (C == 0) {
        break;
      }

      Txt[n] = (C >= 0x20 && C < 0x7F) ? C : '?';
    }

    Txt[n] = 0;
    Print (L"adsp: ssr item 423 %s size %u: '%a'\n", Where, Size, Txt);
  } else {
    Print (L"adsp: ssr item 423: not there\n");
  }

  Print (L"adsp: ipcc 0x00 %08x 0x04 %08x 0x08 %08x\n", *(volatile UINT32 *)IPCC_BASE, *(volatile UINT32 *)(IPCC_BASE + 4),
         *(volatile UINT32 *)(IPCC_BASE + 8));

  // Is UEFI still talking on the lpass edge? Log every change of the descriptor for 5 s.
  if (GlinkDesc (ADSP_PID, Prev)) {
    T0 = NowMs ();
    do {
      gBS->Stall (100000);
      if (GlinkDesc (ADSP_PID, D) && (CompareMem (D, Prev, sizeof (D)) != 0)) {
        Print (L"adsp: glink lpass t+%u ms: tx tail %u head %u rx tail %u head %u\n", (UINT32)(NowMs () - T0), D[0], D[1], D[2], D[3]);
        CopyMem (Prev, D, sizeof (D));
      }
    } while (NowMs () - T0 < 5000);

    Print (L"adsp: glink lpass after 5 s: tx tail %u head %u rx tail %u head %u\n", Prev[0], Prev[1], Prev[2], Prev[3]);
  }

  DumpFifo (ITEM_GLINK_TX, L"apps->adsp");
  DumpFifo (ITEM_GLINK_RX, L"adsp->apps");
  LogSmp2p (ITEM_SMP2P_IN, L"in, after 5 s");
  LogProtocols ();
  LogBufferLines ();
  Print (L"adsp: dump done t=%lu ms\n", NowMs ());
}
