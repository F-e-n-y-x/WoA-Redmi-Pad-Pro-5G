// E1 Wi-Fi experiment: start the WPSS (WCN6750's wireless processor, PAS id 6) the way Qualcomm's UEFI does it, through ruan's own
// PILDxe.efi, and log every step. Facts and offsets: windows/research/wifi-port.md ("qcsubsys already-loaded detection", "E1").
//   PIL protocol: PILDxe installs GUID 1f4f1da3-... (InstallMultipleProtocolInterfaces at PILDxe 0x1660, table .data 0x18198:
//   Revision 0x10003, then 0x16f8 = ProcessPilImage(CHAR16 *FwName), no This pointer). It reads uefipil.cfg [FULL_WPSS]
//   (modem_a FAT, \image\qca6750\wpss.mdt + .bNN, carveout 0x85300000/0x1900000), runs PAS init_image, mem_setup, auth_and_reset
//   through TZ and records the image in the IMEM load-info table. Its proxy votes are skipped: PILProxyDxe has no WPSS ProxyGuid.
//   SCM 0x0200021A (svc PIL, fn 0x1A, 1 value arg = PAS id) is what Windows qcpil.sys asks TZ to decide "already loaded by UEFI".
//   wpss2 (section 11): PILDxe finds PartiLabel partitions only through Qualcomm's gEfiPartitionRecordGuid, which our Mu
//   PartitionDxe never installs (E1: Load Error in 2 ms). We put that record on modem_a for the one call, and capture PILDxe's own
//   DEBUG text (dropped by the RELEASE SerialPortLibNull) by pointing its cached "SerialPort Lib" pointer at our writer.
// Writes outside our own memory (E1/wpss2 PILDxe path, SubsysBoot, now unused): the AOSS QMP mailbox (one load_state message), one
// IPCC doorbell to the AOP, and whatever PILDxe/TZ do; SMEM only read. wpss4 (WifiWpssRun) also writes RPMh votes, TLMM gpio36, SMEM
// item 616 (our outbound SMP2P item, as iPadOS) and the WPSS carveout. Nothing touches UFS (modem_a is only read through FAT).
// adsp3: AdspBootRun boots the ADSP (PAS 1) with the wpss4 raw-SMC PasBoot below (no PILDxe), research/adsp-route.md + audio-plan.md 3.
// wpss4 (wifi-port.md section 12): WifiWpssRun no longer uses PILDxe (wpss2 hung inside it). It runs the iPadOS rbu185u sequence
// (macOS/unixnu-ruan/package RuanWifiWpss.cpp + WpssProbe.cpp start() + RuanWifi.cpp voteVrms) itself, one screen line per step.
#include <Uefi.h>
#include <Library/ArmSmcLib.h>
#include <Library/IoLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/EFIScm.h>
#include <Protocol/PartitionInfo.h>
#include <Protocol/SimpleFileSystem.h>

#include "QcomSmem.h"
#include "QcomQmp.h"
#include "QcomMdt.h"
#include "QcomRpmh.h"
#include "QcomScm.h"
#include "QcomSmp2p.h"
#include "SmmuBypass.h"
#include "WifiWpss.h"

// One remote processor: log tag, uefipil.cfg section, AOSS load_state name, PAS id, SMP2P remote pid, its inbound SMP2P item
// (holds its "slave-kernel" entry; the apps outbound item is never created here), and how long to watch for "ready"; for PasBoot the
// modem_a firmware dir, the split image name (NAME.bNN) and the carveout.
typedef struct {
  CONST CHAR8     *Tag;
  CONST CHAR16    *Cfg;
  CONST CHAR8     *Qmp;
  UINT32          Pas, Pid, Smp2pIn, WaitMs;
  CONST CHAR16    *Dir, *File;
  UINT64          Base, Size;
} RUAN_SUBSYS;

// WPSS: ruan-live.dts smp2p-wpss remote-pid 13, items 617 in / 616 out; wpss_region (DT) = the PT_LOAD span of wpss.mdt
STATIC CONST RUAN_SUBSYS  mWpss = { "wpss", L"FULL_WPSS", "wpss", 6, 13, 617, 3000, L"\\image\\qca6750", L"wpss", 0x85300000, 0x1900000 };
STATIC CONST CHAR8        *mTag = "wpss";  // log tag of the subsystem being booted (partition-record and PILDxe-text lines)
#define SMEM_BASE       ((UINTN)0x80900000)  // MemoryMapLib "SMEM", uncached
#define SMEM_SIZE       0x200000U
#define AOSS_QMP        ((UINTN)0x0C300000)  // aoss_qmp message RAM (0x400), inside MemoryMapLib "AOSS"
#define IPCC_SEND       ((UINTN)0x0ED1800C)  // ipcc@ed18000 + SEND; id = client AOP 0 << 16 | signal GLINK_QMP 0
#define IMEM_LOAD_INFO  ((UINTN)0x146AA94C)  // uefipil.cfg ImageLoadInfoBase = Windows qcpil IMEM 0x146AA000 + 0x94C
#define IMEM_LOAD_SIZE  200           // 10 x { char name[8]; u64 base; u32 size } (Linux qcom_pil_info layout)
// Binaries/ruan PILDxe.efi (sha256 87e26b18...e2ee) offsets, section 11
#define PIL_OFF_LOAD    0x16F8U       // ProcessPilImage
#define PIL_OFF_PROTO   0x18198U      // protocol table it installs
#define PIL_OFF_NAME    0x134C0U      // "PILDxe"
#define PIL_OFF_SIO     0x1B080U      // cached EFI_SERIAL_PORT_LIBRARY * (read at 0x12754, Write = +0x10)
#define SMP2P_MAGIC     0x504D5324U   // "$SMP"

STATIC EFI_GUID  mPilGuid        = { 0x1F4F1DA3, 0x4D8D, 0x4894, { 0xBA, 0x2A, 0x13, 0xD3, 0x20, 0x7F, 0x97, 0x39 } };
STATIC EFI_GUID  mPartRecordGuid = { 0xFE2555BE, 0xD716, 0x4686, { 0xB9, 0xD0, 0x79, 0xDB, 0x59, 0x21, 0xB7, 0x0D } };  // QcomPkg gEfiPartitionRecordGuid
STATIC EFI_GUID  mPartInfoGuid   = EFI_PARTITION_INFO_PROTOCOL_GUID;

typedef struct {
  UINT64        Revision;
  EFI_STATUS    (EFIAPI *ProcessPilImage)(IN CHAR16 *FwName);
} RUAN_PIL_PROTOCOL;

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

// SIP syscall in the PIL service with the PAS id as the only (value) argument; everything raw, the meaning is checked on the PC.
STATIC
VOID
ScmPas (
  IN CONST RUAN_SUBSYS  *S,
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
    Print (L"%a: scm %s: no SCM protocol\n", S->Tag, What);
    return;
  }

  ZeroMem (Param, sizeof (Param));
  ZeroMem (Res, sizeof (Res));
  Param[0] = S->Pas;
  Status   = Scm->ScmSipSysCall (Scm, SmcId, 1 /* ParamId: 1 value arg */, Param, Res);
  Print (L"%a: scm %s smc 0x%08x pas %u: %r res %lx %lx %lx %lx\n", S->Tag, What, SmcId, S->Pas, Status, Res[0], Res[1], Res[2], Res[3]);
}

// The remote's SMP2P item: returns 0 and its "slave-kernel" value (bit0 fatal, 1 ready, 2 handover, 3 stop-ack), or a negative step code.
STATIC
INTN
SlaveKernel (
  IN  CONST RUAN_SUBSYS  *S,
  OUT UINT32  *Value,
  OUT UINT32  *Entries
  )
{
  QcomSmem           Smem = { (volatile uint8_t *)SMEM_BASE, SMEM_SIZE };
  QcomSmemPartition  Part;
  uint32_t           Off, Size;
  volatile UINT32    *It;
  int                Rc;

  Rc = qcom_smem_partition (&Smem, QCOM_SMEM_HOST_APPS, S->Pid, &Part);
  if (Rc != 0) {
    return -100 + Rc;  // -101 no SMEM table, -102 no apps<->pid partition, -103 bad partition
  }

  Rc = qcom_smem_find (&Smem, &Part, S->Smp2pIn, &Off, &Size);
  if (Rc != 0) {
    return -200 + Rc;  // -207: the item is not there yet (the remote makes it when it runs)
  }

  It = (volatile UINT32 *)(SMEM_BASE + Off);
  if ((Size < 20) || (It[0] != SMP2P_MAGIC)) {
    return -300;
  }

  // header: magic, version|features, local|remote pid, total|valid entries, flags; then { char name[16]; u32 value } x total
  *Entries = It[3] >> 16;
  for (UINT32 i = 0; i < *Entries && 20 + 20 * (i + 1) <= Size; i++) {
    volatile UINT32  *E = It + 5 + 5 * i;
    CHAR8            Name[17];

    for (UINTN b = 0; b < 16; b++) {
      Name[b] = (CHAR8)(E[b / 4] >> (8 * (b % 4)));
    }

    Name[16] = 0;
    if (AsciiStrCmp (Name, "slave-kernel") == 0) {
      *Value = E[4];
      return 0;
    }
  }

  return -400;  // item there, entry not (yet)
}

STATIC
VOID
LogSmp2p (
  IN CONST RUAN_SUBSYS  *S,
  IN CONST CHAR16       *When
  )
{
  UINT32  Value = 0, Entries = 0;
  INTN    Rc    = SlaveKernel (S, &Value, &Entries);

  if (Rc == 0) {
    Print (L"%a: smp2p %s: item %u entries %u slave-kernel 0x%x (fatal %u ready %u handover %u)\n", S->Tag, When, S->Smp2pIn, Entries, Value,
           Value & 1, (Value >> 1) & 1, (Value >> 2) & 1);
  } else {
    Print (L"%a: smp2p %s: rc %d (entries %u)\n", S->Tag, When, Rc, Entries);
  }
}

// The apps<->WPSS GLINK edge, read only (wifi-port.md section 10): item 478 = {tx tail, tx head, rx tail, rx head} from our side,
// 479 = our TX FIFO, 480 = the WPSS's. Windows qcglink7280 zeroes tx head + rx tail at init and declares the link up only if
// tx tail is still 0 (0x14000c284), i.e. nobody in UEFI has sent the WPSS anything it read.
STATIC
VOID
LogGlink (
  IN CONST RUAN_SUBSYS  *S,
  IN CONST CHAR16       *When
  )
{
  QcomSmem           Smem = { (volatile uint8_t *)SMEM_BASE, SMEM_SIZE };
  QcomSmemPartition  Part;
  uint32_t           Off, Size, Off479 = 0, Size479 = 0, Off480 = 0, Size480 = 0;
  volatile UINT32    *D;

  if (qcom_smem_partition (&Smem, QCOM_SMEM_HOST_APPS, S->Pid, &Part) != 0) {
    Print (L"%a: glink %s: no apps<->%u partition\n", S->Tag, When, S->Pid);
    return;
  }

  if ((qcom_smem_find (&Smem, &Part, 478, &Off, &Size) != 0) || (Size < 16)) {
    Print (L"%a: glink %s: no item 478 (nobody opened the edge yet)\n", S->Tag, When);
    return;
  }

  D = (volatile UINT32 *)(SMEM_BASE + Off);
  qcom_smem_find (&Smem, &Part, 479, &Off479, &Size479);
  qcom_smem_find (&Smem, &Part, 480, &Off480, &Size480);
  Print (L"%a: glink %s: tx tail %u head %u, rx tail %u head %u, 479 size %u, 480 size %u\n", S->Tag, When, D[0], D[1], D[2], D[3],
         Size479, Size480);
  if ((Size480 >= 8) && (D[3] != D[2]) && (D[2] + 8 <= Size480)) {
    volatile UINT32  *M = (volatile UINT32 *)(SMEM_BASE + Off480 + D[2]);

    Print (L"%a: glink %s: first unread rx cmd %u param1 %u param2 0x%x (0 = VERSION)\n", S->Tag, When, M[0] & 0xFFFF, M[0] >> 16, M[1]);
  }
}

STATIC
VOID
LogImem (
  IN CONST RUAN_SUBSYS  *S,
  IN CONST CHAR16       *When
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
      Print (L"%a: imem %s [%u] '%a' base 0x%08x%08x size 0x%x\n", S->Tag, When, (UINT32)(i / 20), Name, E[3], E[2], E[4]);
    }
  }

  Print (L"%a: imem %s: %u of 10 load-info slots used\n", S->Tag, When, (UINT32)Used);
}

STATIC
VOID
EFIAPI
KickAop (
  IN VOID  *Context
  )
{
  MemoryFence ();
  *(volatile UINT32 *)IPCC_SEND = 0;
  MemoryFence ();
}

// AOSS "load_state <name> on" (Linux qcom_q6v5_pas does it before PAS). Polled: 1 ms steps, 1 s per phase.
STATIC
VOID
QmpLoadState (
  IN CONST RUAN_SUBSYS  *S
  )
{
  CHAR8    Msg[64];
  QcomQmp  Q;
  int      St = QcomQmpIdle;
  int      Rc;
  UINTN    Ms;

  qcom_qmp_init (&Q, (volatile uint32_t *)AOSS_QMP, 0x400, KickAop, NULL);
  for (Ms = 0; Ms < 1000; Ms++) {
    St = qcom_qmp_step (&Q);
    if ((St == QcomQmpOpen) || (St < 0)) {
      break;
    }

    MemoryFence ();
    gBS->Stall (1000);
  }

  Print (L"%a: qmp open state %d after %u ms (4 = open)\n", S->Tag, St, (UINT32)Ms);
  if (St != QcomQmpOpen) {
    return;
  }

  AsciiSPrint (Msg, sizeof (Msg), "{class: image, res: load_state, name: %a, val: on}", S->Qmp);
  Rc = qcom_qmp_send (&Q, Msg);
  for (Ms = 0; Ms < 1000 && Rc == QcomQmpSending; Ms++) {
    gBS->Stall (1000);
    Rc = qcom_qmp_step (&Q);
  }

  if (Rc == QcomQmpSending) {
    qcom_qmp_abandon (&Q);
  }

  Print (L"%a: qmp load_state %a on: state %d after %u ms (4 = AOP took it, 5 = not taken)\n", S->Tag, S->Qmp, Rc, (UINT32)Ms);
}

// Mu's PartitionDxe installs PartitionInfo but not Qualcomm's partition record, so PILDxe's label match (GetBlkIOHandles 0x6d10,
// name at record +0x38) never hits. Install the record on the one GPT partition called Label only: TzDxe and the logfs log writer
// also look partitions up by label and must keep failing.
STATIC
EFI_HANDLE
PartRecordAdd (
  IN CONST CHAR16  *Label
  )
{
  EFI_HANDLE                   *H    = NULL, Found = NULL;
  UINTN                        N     = 0, Hits = 0;
  EFI_PARTITION_INFO_PROTOCOL  *Info = NULL, *FoundInfo = NULL;
  VOID                         *Old;
  EFI_STATUS                   Status;

  Status = gBS->LocateHandleBuffer (ByProtocol, &mPartInfoGuid, NULL, &N, &H);
  for (UINTN i = 0; !EFI_ERROR (Status) && i < N; i++) {
    if (!EFI_ERROR (gBS->HandleProtocol (H[i], &mPartInfoGuid, (VOID **)&Info)) && (Info->Type == PARTITION_TYPE_GPT) &&
        (StrnCmp (Info->Info.Gpt.PartitionName, Label, 36) == 0))
    {
      Hits++;
      Found     = H[i];
      FoundInfo = Info;
    }
  }

  if (H != NULL) {
    FreePool (H);
  }

  Print (L"%a: partition '%s': %u match(es) among %u partitions\n", mTag, Label, (UINT32)Hits, (UINT32)N);
  if (Hits != 1) {
    return NULL;
  }

  if (!EFI_ERROR (gBS->HandleProtocol (Found, &mPartRecordGuid, &Old))) {
    Print (L"%a: partition record already on '%s'\n", mTag, Label);
    return NULL;
  }

  Status = gBS->InstallProtocolInterface (&Found, &mPartRecordGuid, EFI_NATIVE_INTERFACE, &FoundInfo->Info.Gpt);
  Print (L"%a: partition record on '%s': %r\n", mTag, Label, Status);
  return EFI_ERROR (Status) ? NULL : Found;
}

STATIC
VOID
PartRecordRemove (
  IN EFI_HANDLE  H
  )
{
  VOID  *If;

  if ((H != NULL) && !EFI_ERROR (gBS->HandleProtocol (H, &mPartRecordGuid, &If))) {
    Print (L"%a: partition record removed: %r\n", mTag, gBS->UninstallProtocolInterface (H, &mPartRecordGuid, If));
  }
}

// PILDxe prints its errors through the "SerialPort Lib" shim (SerialPortLibNull in our RELEASE build). Buffer only: PIL_Lock may
// run at raised TPL, so nothing is printed from inside the call.
STATIC CHAR8  mPilText[4096];
STATIC UINTN  mPilLen;

STATIC UINTN  mPilShown;  // bytes of mPilText already printed live

// Buffered always; each completed line is also printed at once when the caller runs at TPL_NOTIFY or below (ConOut is allowed
// there), so a hang inside PILDxe leaves its last messages on the panel (wpss2 hung in ProcessPilImage with only buffered text).
STATIC
UINTN
EFIAPI
PilSioWrite (
  IN UINT8  *Buf,
  IN UINTN  N
  )
{
  EFI_TPL  Tpl;

  for (UINTN i = 0; i < N && mPilLen + 1 < sizeof (mPilText); i++) {
    mPilText[mPilLen++] = (CHAR8)Buf[i];
  }

  Tpl = gBS->RaiseTPL (TPL_HIGH_LEVEL);
  gBS->RestoreTPL (Tpl);
  while (Tpl <= TPL_NOTIFY) {
    UINTN  E = mPilShown;
    CHAR8  Line[160];

    while ((E < mPilLen) && (mPilText[E] != '\n')) {
      E++;
    }

    if (E >= mPilLen) {
      break;
    }

    if (E > mPilShown) {
      UINTN  L = MIN (E - mPilShown, sizeof (Line) - 1);

      CopyMem (Line, &mPilText[mPilShown], L);
      Line[L] = 0;
      if ((L > 0) && (Line[L - 1] == '\r')) {
        Line[L - 1] = 0;
      }

      if (Tpl < TPL_CALLBACK) {
        EFI_TPL  Old = gBS->RaiseTPL (TPL_CALLBACK);  // the PilWatch timer must not interleave with this line in the RAM log

        Print (L"%a: pil live| %a\n", mTag, Line);
        gBS->RestoreTPL (Old);
      } else {
        Print (L"%a: pil live| %a\n", mTag, Line);
      }
    }

    mPilShown = E + 1;
  }

  return N;
}

STATIC
UINTN
EFIAPI
PilSioNop (
  VOID
  )
{
  return 0;
}

// EFI_SERIAL_PORT_LIBRARY: Version, Read, Write, Poll, Drain, Flush, Control, SetAttributes
STATIC VOID  *mPilSio[8] = {
  (VOID *)0x10001, (VOID *)PilSioNop, (VOID *)PilSioWrite, (VOID *)PilSioNop, (VOID *)PilSioNop, (VOID *)PilSioNop, (VOID *)PilSioNop,
  (VOID *)PilSioNop
};

STATIC
VOID **
PilSioSlot (
  IN RUAN_PIL_PROTOCOL  *Pil
  )
{
  UINTN  Base = (UINTN)Pil->ProcessPilImage - PIL_OFF_LOAD;

  if (((UINTN)Pil != Base + PIL_OFF_PROTO) || (AsciiStrCmp ((CONST CHAR8 *)(Base + PIL_OFF_NAME), "PILDxe") != 0)) {
    Print (L"%a: PILDxe layout unknown: its own messages stay hidden\n", mTag);
    return NULL;
  }

  return (VOID **)(Base + PIL_OFF_SIO);
}

STATIC
VOID
LogPilText (
  VOID
  )
{
  UINTN  S = 0, Lines = 0;

  mPilText[mPilLen] = 0;
  for (UINTN i = 0; i <= mPilLen; i++) {
    if ((mPilText[i] == '\n') || (mPilText[i] == '\r') || (mPilText[i] == 0)) {
      mPilText[i] = 0;
      if (i > S) {
        Print (L"%a: pil| %a\n", mTag, &mPilText[S]);
        Lines++;
      }

      S = i + 1;
    }
  }

  Print (L"%a: pil| %u line(s) from PILDxe\n", mTag, (UINT32)Lines);
}

// Runs only while ProcessPilImage has not returned (and only if PILDxe leaves the TPL below TPL_CALLBACK): shows on the panel how long
// the call has taken and whether the remote already reports ready, so a hang photo tells "waiting on a running DSP" from "stuck before".
STATIC CONST RUAN_SUBSYS  *mWatchS;
STATIC UINT64             mWatchT0;

STATIC
VOID
EFIAPI
PilWatch (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  UINT32  Value = 0, Entries = 0;
  INTN    Rc    = SlaveKernel (mWatchS, &Value, &Entries);

  Print (L"%a: still in ProcessPilImage t+%u ms: smp2p rc %d slave-kernel 0x%x, %u B PILDxe text\n", mWatchS->Tag,
         (UINT32)(NowMs () - mWatchT0), Rc, Rc == 0 ? Value : 0, (UINT32)mPilLen);
}

// Boot one remote processor through PILDxe (uefipil.cfg section S->Cfg) and log every step. Returns TRUE if PILDxe said Success.
// Unused since adsp3 (PILDxe hung for the WPSS; AdspBootRun now uses PasBoot), kept for reference.
STATIC
BOOLEAN
__attribute__ ((unused))
SubsysBoot (
  IN CONST RUAN_SUBSYS  *S
  )
{
  QCOM_SCM_PROTOCOL  *Scm = NULL;
  RUAN_PIL_PROTOCOL  *Pil = NULL;
  EFI_STATUS         Status;
  UINT64             T0, T1;
  UINT32             Value = 0, Entries = 0, Last = 0xFFFFFFFF;
  INTN               Rc, LastRc = 1;

  EFI_HANDLE         Part;
  VOID               **Sio, *SavedSio = NULL;
  EFI_EVENT          Watch;

  mTag = S->Tag;
  Print (L"%a: start (modem_a record + PILDxe text; PILDxe %s, PAS id %u)\n", S->Tag, S->Cfg, S->Pas);
  Status = gBS->LocateProtocol (&gQcomScmProtocolGuid, NULL, (VOID **)&Scm);
  Print (L"%a: scm protocol %r rev 0x%lx\n", S->Tag, Status, EFI_ERROR (Status) ? 0 : Scm->Revision);
  if (EFI_ERROR (Status)) {
    Scm = NULL;
  }

  Status = gBS->LocateProtocol (&mPilGuid, NULL, (VOID **)&Pil);
  Print (L"%a: pil protocol %r rev 0x%lx\n", S->Tag, Status, EFI_ERROR (Status) ? 0 : Pil->Revision);

  LogSmp2p (S, L"before");
  LogGlink (S, L"before");
  LogImem (S, L"before");
  // PILDxe appends from its own slot counter and never reads these 200 B; on ruan they hold SRAM power-on noise (E1). Zero them so
  // "imem after" shows only PILDxe's record (Windows qcpil clears them again, wifi-port.md section 10.1).
  for (UINTN i = 0; i < IMEM_LOAD_SIZE; i += 4) {
    *(volatile UINT32 *)(IMEM_LOAD_INFO + i) = 0;
  }

  LogImem (S, L"cleared");
  ScmPas (S, Scm, 0x07, L"is_supported");
  ScmPas (S, Scm, 0x1A, L"query(before)");

  QmpLoadState (S);
  if (S->Pas == 6) {
    Print (L"wpss: not done in E1: RPMh cx/mx proxy votes, WCN VRMs, WL_EN gpio36 (PILProxyDxe has no WPSS proxy)\n");
  }

  if (EFI_ERROR (Status) || (Pil->Revision != 0x10003) || (Pil->ProcessPilImage == NULL)) {
    Print (L"%a: PIL protocol missing or unknown revision: no load\n", S->Tag);
    return FALSE;
  }

  Part = PartRecordAdd (L"modem_a");
  Sio  = PilSioSlot (Pil);
  if (Sio != NULL) {
    SavedSio = *Sio;
    *Sio     = mPilSio;
  }

  Print (L"%a: ProcessPilImage(%s) ...\n", S->Tag, S->Cfg);  // on the panel too: a SoC reset here loses the RAM log
  mPilLen = mPilShown = 0;
  mWatchS = S;
  mWatchT0 = T0 = NowMs ();
  Watch  = NULL;
  if (!EFI_ERROR (gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, PilWatch, NULL, &Watch))) {
    gBS->SetTimer (Watch, TimerPeriodic, 30000000);  // every 3 s while PILDxe has not returned
  }

  Status = Pil->ProcessPilImage ((CHAR16 *)S->Cfg);
  T1     = NowMs ();
  if (Watch != NULL) {
    gBS->CloseEvent (Watch);
  }
  if (Sio != NULL) {
    *Sio = SavedSio;  // RuanTest's memory goes away before Windows; PILDxe must not keep a pointer into it
  }

  PartRecordRemove (Part);
  Print (L"%a: ProcessPilImage(%s) = %r in %u ms\n", S->Tag, S->Cfg, Status, (UINT32)(T1 - T0));
  LogPilText ();

  LogImem (S, L"after");
  ScmPas (S, Scm, 0x1A, L"query(after)");

  // ready normally follows auth_and_reset within ~1 s; log every change of the remote's slave-kernel entry
  T0 = NowMs ();
  do {
    Rc = SlaveKernel (S, &Value, &Entries);
    if ((Rc != LastRc) || ((Rc == 0) && (Value != Last))) {
      Print (L"%a: smp2p t+%u ms: rc %d slave-kernel 0x%x\n", S->Tag, (UINT32)(NowMs () - T0), Rc, Rc == 0 ? Value : 0);
      LastRc = Rc;
      Last   = Value;
    }

    gBS->Stall (10000);
  } while (NowMs () - T0 < S->WaitMs);

  LogSmp2p (S, L"end");
  LogGlink (S, L"end");
  ScmPas (S, Scm, 0x1A, L"query(end)");
  return !EFI_ERROR (Status);
}

// ---- wpss4: the iPadOS WPSS start without PILDxe ----
// Order = WpssProbe.cpp start() (WL_EN and the SMP2P out item before PAS) with the WCN VRMs (RuanWifi.cpp voteVrms, which iPadOS sent
// after WPSS ready) moved before PAS. Each step prints "wpss[N] ..." before it runs and its result after: a hang leaves its step on
// the panel. Deviations, all for a polled UEFI with interrupts: no IPCC RECV_ENABLE (SMP2P is polled from SMEM), no TCSR mutex for the
// SMEM alloc (0x1F43000 is not in MemoryMapLib; the apps<->WPSS partition has no other writer while the WPSS is off), RPMh at
// TPL_HIGH_LEVEL with IRQ_ENABLE restored; no PAS shutdown / unvote on failure (RuanTest resets the SoC right after).
#define RSC_DRV2       ((UINTN)0x17A20000)  // ruan-live.dts rsc@17a00000 drv-2, tcs-offset 0xd00, TCS 0-2 active
#define RSC_TCS        0xD00U
#define CMD_DB         ((UINTN)0x80860000)  // aop_cmd_db_region, inside MemoryMapLib "AOP" (uncached)
#define CMD_DB_SIZE    0x20000U
#define TLMM_WL_EN     ((UINTN)0x0F100000 + 36 * 0x1000)  // bt_wcn6750 qcom,wl-reset-gpio = <&tlmm 0x24>
#define IPCC_WPSS_P2P  ((0x18U << 16) | 2)  // IPCC client WPSS 0x18, signal SMP2P 2
#define SMP2P_OUT      616
#define ITEM_CRASH     626

STATIC CONST struct {
  CONST CHAR8    *Name;
  UINT32         Mv;
} mVrms[] = {
  { "smpb7", 880 }, { "smpe8", 1872 }, { "smpb8", 1256 }, { "smpb9", 2200 }, { "ldob22", 1800 }
};

STATIC EFI_FILE_PROTOCOL  *mPiece[QCOM_MDT_MAX_SEGMENTS];  // wpss.bNN, NULL = no piece
STATIC QcomMdtSplit       mSplit;
STATIC QcomMdtImage       mMdt;

STATIC
VOID
Ring (
  IN UINT32  Id
  )
{
  MemoryFence ();
  *(volatile UINT32 *)(IPCC_SEND) = Id;
  MemoryFence ();
}

// One active request on TCS Tcs as RuanTouch.c rpmh_write: wait for the TCS to be idle, IRQ_STATUS only follows with the TCS's
// IRQ_ENABLE bit set (set for the request, restored after), poll it up to 100 ms, then return the TCS to idle. Interrupts masked
// throughout, so even if the UEFI had the DRV2 GIC line (SPI 5) enabled it cannot fire. 0 done, -16 TCS busy, -22 args, -60 timeout.
STATIC
INTN
RpmhSend (
  IN  UINT32        Tcs,
  IN  CONST UINT32  *Addr,
  IN  CONST UINT32  *Val,
  IN  UINT32        Count,
  OUT UINT32        *Us
  )
{
  volatile UINT32  *R = (volatile UINT32 *)(RSC_DRV2 + RSC_TCS);
  QcomRscLayout    L  = qcom_rsc_layout (*(volatile UINT32 *)RSC_DRV2);
  UINT32           Status = (L.tcs_stride * Tcs + L.status) / 4;
  QcomRpmhWrite    W[16];
  UINT32           N, i, IrqEn, t;
  BOOLEAN          Done;
  EFI_TPL          Tpl;

  *Us = 0;
  N   = qcom_rpmh_active_request (&L, Tcs, Addr, Val, Count, W, 16);
  if (N == 0) {
    return -22;
  }

  Tpl = gBS->RaiseTPL (TPL_HIGH_LEVEL);
  for (t = 0; t < 1000 && R[Status] == 0; t++) {
    gBS->Stall (100);
  }

  if (R[Status] == 0) {
    gBS->RestoreTPL (Tpl);
    return -16;
  }

  IrqEn = R[0];
  R[0]  = IrqEn | (1U << Tcs);
  for (i = 0; i < N; i++) {
    R[W[i].offset / 4] = W[i].value;
    __asm__ volatile ("dsb sy" ::: "memory");
  }

  for (t = 0; t < 10000 && !(R[L.irq_status / 4] & (1U << Tcs)); t++) {
    gBS->Stall (10);
  }

  Done = (R[L.irq_status / 4] & (1U << Tcs)) != 0;
  N    = qcom_rpmh_finish (&L, Tcs, W, 16);
  for (i = 0; i < N; i++) {
    R[W[i].offset / 4] = W[i].value;
  }

  R[0] = IrqEn;
  __asm__ volatile ("dsb sy" ::: "memory");
  gBS->RestoreTPL (Tpl);
  *Us = t * 10;
  return Done ? 0 : -60;
}

// Secure call in the PIL service, raw SMC as RuanWifiWpss.cpp scm(): x0 fn, x1 arginfo, x2-x4 args, x6 session; resumed while the
// monitor answers INTERRUPTED (x0 1, x6 = its session), retried on EBUSY. TRUE = x0 0 and x1 0 (Linux/iPadOS success).
// wpss6: raw SMC (as iPadOS) again. wpss4: init_image returned INTERRUPTED on every resume; wpss5 via ScmDxe hung in the same call.
// Theory: a level-triggered SPI stays pending (nothing in UEFI clears it), so TZ yields to the normal world on every resume. Around the
// PAS calls we log every enabled+pending SPI, disable exactly those at the GICv3 distributor (0x17200000), and re-enable them afterwards.
#define RUAN_GICD          0x17200000UL
#define GICD_ISENABLER(n)  (RUAN_GICD + 0x100 + 4 * (n))
#define GICD_ICENABLER(n)  (RUAN_GICD + 0x180 + 4 * (n))
#define GICD_ISPENDR(n)    (RUAN_GICD + 0x200 + 4 * (n))
STATIC UINT32  mGicMasked[32];

STATIC
VOID
GicQuiet (
  IN BOOLEAN  Mask
  )
{
  UINT32  N = 0;

  for (UINTN i = 1; i < 32; i++) {  // SPIs 32..1023
    if (Mask) {
      UINT32  En = MmioRead32 (GICD_ISENABLER (i)), Pend = MmioRead32 (GICD_ISPENDR (i));

      mGicMasked[i] = En & Pend;
      for (UINT32 b = 0; b < 32; b++) {
        if (mGicMasked[i] & (1U << b)) {
          Print (L"wpss: gic SPI %u (intid %u) enabled+pending -> masked\n", (UINT32)(i * 32 + b - 32), (UINT32)(i * 32 + b));
          N++;
        }
      }

      if (mGicMasked[i] != 0) {
        MmioWrite32 (GICD_ICENABLER (i), mGicMasked[i]);
      }
    } else if (mGicMasked[i] != 0) {
      MmioWrite32 (GICD_ISENABLER (i), mGicMasked[i]);
      N++;
    }
  }

  Print (L"wpss: gic %a: %u\n", Mask ? "masked pending SPIs" : "re-enabled groups", N);
}

STATIC
BOOLEAN
Scm (
  IN  UINT32  Cmd,
  IN  UINT32  ArgInfo,
  IN  UINT64  A,
  IN  UINT64  B,
  IN  UINT64  C,
  OUT INT64   *X0,
  OUT UINT64  *X1
  )
{
  ARM_SMC_ARGS  Args;
  UINT64        Fn, Session;
  UINTN         Resumes = 0, Busy;

  for (Busy = 0; Busy < 20; Busy++) {
    Fn      = qcom_scm_fn (QCOM_SCM_SVC_PIL, Cmd);
    Session = 0;
    for (Resumes = 0; ; Resumes++) {
      ZeroMem (&Args, sizeof (Args));
      Args.Arg0 = Fn;
      Args.Arg1 = ArgInfo;
      Args.Arg2 = A;
      Args.Arg3 = B;
      Args.Arg4 = C;
      Args.Arg6 = Session;
      ArmCallSmc (&Args);
      if (((INT64)Args.Arg0 != QCOM_SCM_INTERRUPTED) || (Resumes >= 20000)) {
        break;
      }

      Fn      = QCOM_SCM_INTERRUPTED;
      Session = Args.Arg6;
      if ((Resumes % 1000) == 999) {
        gBS->Stall (1000);  // let the normal world take whatever interrupt TZ yielded for
      }
    }

    if ((INT64)Args.Arg0 != QCOM_SCM_V2_EBUSY) {
      break;
    }

    gBS->Stall (30000);
  }

  Print (L"wpss: smc cmd 0x%x: resumes %u busy %u x0 %ld x1 0x%lx\n", Cmd, (UINT32)Resumes, (UINT32)Busy, (INT64)Args.Arg0, Args.Arg1);
  *X0 = (INT64)Args.Arg0;
  *X1 = Args.Arg1;
  return Args.Arg0 == 0 && Args.Arg1 == 0;
}

STATIC
int
PieceRead (
  void      *Ctx,
  unsigned  I,
  uint64_t  Off,
  void      *To,
  size_t    Len
  )
{
  UINTN  N = Len;

  if ((I >= QCOM_MDT_MAX_SEGMENTS) || (mPiece[I] == NULL) || EFI_ERROR (mPiece[I]->SetPosition (mPiece[I], Off)) ||
      EFI_ERROR (mPiece[I]->Read (mPiece[I], &N, To)) || (N != Len))
  {
    return -1;
  }

  return 0;
}

// The split image (wpss.b00 .. .bNN) read as the joined .mbn, as asteroids AdspFirmware.c does.
STATIC
int
ImageRead (
  void      *Ctx,
  uint64_t  Off,
  void      *To,
  size_t    Len
  )
{
  return qcom_mdt_split_read (&mSplit, PieceRead, NULL, Off, To, Len);
}

// modem_a (the one GPT partition with that name) mounted through UEFI's FAT, S->Dir opened read-only. FAT writes nothing on
// read-only opens (EnhancedFatDxe marks a file dirty only on write).
STATIC
EFI_FILE_PROTOCOL *
OpenFwDir (
  IN CONST RUAN_SUBSYS  *S
  )
{
  EFI_HANDLE                       *H = NULL, Found = NULL;
  UINTN                            N  = 0, Hits = 0;
  EFI_PARTITION_INFO_PROTOCOL      *Info;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root = NULL, *Dir = NULL;
  EFI_STATUS                       Status;

  Status = gBS->LocateHandleBuffer (ByProtocol, &mPartInfoGuid, NULL, &N, &H);
  for (UINTN i = 0; !EFI_ERROR (Status) && i < N; i++) {
    if (!EFI_ERROR (gBS->HandleProtocol (H[i], &mPartInfoGuid, (VOID **)&Info)) && (Info->Type == PARTITION_TYPE_GPT) &&
        (StrnCmp (Info->Info.Gpt.PartitionName, L"modem_a", 36) == 0))
    {
      Hits++;
      Found = H[i];
    }
  }

  if (H != NULL) {
    FreePool (H);
  }

  Print (L"%a[4a] modem_a: %u match(es) of %u partitions\n", S->Tag, (UINT32)Hits, (UINT32)N);
  if (Hits != 1) {
    return NULL;
  }

  Status = gBS->HandleProtocol (Found, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs);
  if (EFI_ERROR (Status)) {
    Print (L"%a[4a] connect FAT on modem_a: %r\n", S->Tag, gBS->ConnectController (Found, NULL, NULL, TRUE));
    Status = gBS->HandleProtocol (Found, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs);
  }

  if (!EFI_ERROR (Status)) {
    Status = Fs->OpenVolume (Fs, &Root);
  }

  if (!EFI_ERROR (Status)) {
    Status = Root->Open (Root, &Dir, (CHAR16 *)S->Dir, EFI_FILE_MODE_READ, 0);
  }

  Print (L"%a[4a] open modem_a:%s: %r\n", S->Tag, S->Dir, Status);
  return EFI_ERROR (Status) ? NULL : Dir;
}

// NAME.b00 (ELF + program headers) gives the piece layout; every piece with bytes must open. Then the joined image is parsed.
STATIC
INTN
OpenFirmware (
  IN CONST RUAN_SUBSYS  *S
  )
{
  EFI_FILE_PROTOCOL  *Dir = OpenFwDir (S);
  CHAR16             Name[16];
  UINT8              *Hdr;
  UINTN              N = SIZE_64KB;
  int                Rc;

  if (Dir == NULL) {
    return -1;
  }

  ZeroMem (mPiece, sizeof (mPiece));
  Hdr = AllocatePool (SIZE_64KB);
  UnicodeSPrint (Name, sizeof (Name), L"%s.b00", S->File);
  if ((Hdr == NULL) || EFI_ERROR (Dir->Open (Dir, &mPiece[0], Name, EFI_FILE_MODE_READ, 0)) ||
      EFI_ERROR (mPiece[0]->Read (mPiece[0], &N, Hdr)))
  {
    Print (L"%a[4a] %s: cannot read\n", S->Tag, Name);
    return -2;
  }

  Rc = qcom_mdt_split (&mSplit, Hdr, N);
  FreePool (Hdr);
  Print (L"%a[4a] %s %u B: split rc %d, %u headers, joined %lu B\n", S->Tag, Name, (UINT32)N, Rc, mSplit.count, mSplit.size);
  if (Rc != 0) {
    return -3;
  }

  for (UINT32 i = 1; i < mSplit.count; i++) {
    if (mSplit.piece[i].size == 0) {
      continue;
    }

    UnicodeSPrint (Name, sizeof (Name), L"%s.b%02u", S->File, i);
    if (EFI_ERROR (Dir->Open (Dir, &mPiece[i], Name, EFI_FILE_MODE_READ, 0))) {
      Print (L"%a[4a] %s missing\n", S->Tag, Name);
      return -4;
    }
  }

  Rc = qcom_mdt_parse (&mMdt, mSplit.size, ImageRead, NULL);
  Print (L"%a[4a] parse rc %d: %u phdrs, hash #%d, load 0x%lx-0x%lx, relocatable %u, metadata %lu B\n", S->Tag, Rc, mMdt.count, mMdt.hash,
         mMdt.min_address, mMdt.max_address, mMdt.relocatable, Rc == 0 ? qcom_mdt_metadata_size (&mMdt) : 0);
  return Rc == 0 ? 0 : -5;
}

STATIC
VOID
CleanToPoc (
  IN VOID   *Start,
  IN UINTN  Len
  )
{
  UINT64  Ctr;
  UINTN   Line;

  __asm__ volatile ("mrs %0, ctr_el0" : "=r" (Ctr));
  Line = (UINTN)4 << ((Ctr >> 16) & 15);
  for (UINTN a = (UINTN)Start & ~(Line - 1); a < (UINTN)Start + Len; a += Line) {
    __asm__ volatile ("dc civac, %0" : : "r" (a) : "memory");
  }

  __asm__ volatile ("dsb sy" ::: "memory");
}

// Step 4: PAS S->Pas in Linux's order (RuanWifiWpss.cpp pasBoot, ruan-wifi-order 0): init_image(metadata), mem_setup (relocatable
// images), segments into the carveout, auth_and_reset. 0 or the failing sub-step (-1 .. -6). Every segment is placed (relocatable:
// base + paddr - min_address, never at p_paddr) before the first SMC, so a layout that does not fit changes no TZ state.
STATIC
INTN
PasBoot (
  IN CONST RUAN_SUBSYS  *S
  )
{
  EFI_PHYSICAL_ADDRESS  Meta = 0xFFFFFFFF;  // contiguous, below 4 GiB; left allocated (TZ may still read it)
  UINT64                Bytes, X1, At, Span, Chunk = 0;
  INT64                 X0;
  BOOLEAN               Ok;
  UINT64                T0;
  VOID                  *Bounce;
  int                   Rc;

  if (OpenFirmware (S) != 0) {
    return -1;
  }

  for (UINT32 i = 0; i < mMdt.count; i++) {
    if (mMdt.segment[i].load && (qcom_mdt_place (&mMdt, i, S->Base, S->Size, &At) != 0)) {
      Print (L"%a[4a] segment %u (0x%lx +0x%lx) outside the carveout 0x%lx +0x%lx: no PAS\n", S->Tag, i, mMdt.segment[i].address,
             mMdt.segment[i].memory_size, S->Base, S->Size);
      return -1;
    }
  }

  Bytes = qcom_mdt_metadata_size (&mMdt);
  if (EFI_ERROR (gBS->AllocatePages (AllocateMaxAddress, EfiBootServicesData, EFI_SIZE_TO_PAGES (Bytes), &Meta)) ||
      (qcom_mdt_metadata (&mMdt, ImageRead, NULL, (UINT8 *)(UINTN)Meta, Bytes) != 0))
  {
    Print (L"%a[4a] metadata: no memory or read error\n", S->Tag);
    return -2;
  }

  CleanToPoc ((VOID *)(UINTN)Meta, Bytes);

  Print (L"%a[4b] SMC 0x%08x init_image(pas %u, meta 0x%lx, %lu B) ...\n", S->Tag, qcom_scm_fn (QCOM_SCM_SVC_PIL, QCOM_SCM_PAS_INIT_IMAGE),
         S->Pas, Meta, Bytes);
  GicQuiet (TRUE);
  Ok = Scm (QCOM_SCM_PAS_INIT_IMAGE, qcom_scm_args (2, QCOM_SCM_VAL, QCOM_SCM_RW, 0), S->Pas, Meta, 0, &X0, &X1);
  Print (L"%a[4b] init_image: x0 %ld x1 0x%lx %a\n", S->Tag, X0, X1, Ok ? "OK" : "FAIL");
  if (!Ok) {
    return -3;
  }

  Span = qcom_mdt_span (&mMdt);
  if (mMdt.relocatable) {
    Print (L"%a[4c] SMC 0x%08x mem_setup(pas %u, 0x%lx, 0x%lx) ...\n", S->Tag, qcom_scm_fn (QCOM_SCM_SVC_PIL, QCOM_SCM_PAS_MEM_SETUP),
           S->Pas, S->Base, Span);
    Ok = Scm (QCOM_SCM_PAS_MEM_SETUP, qcom_scm_args (3, 0, 0, 0), S->Pas, S->Base, Span, &X0, &X1);
    Print (L"%a[4c] mem_setup: x0 %ld x1 0x%lx %a\n", S->Tag, X0, X1, Ok ? "OK" : "FAIL");
    if (!Ok) {
      return -4;
    }
  } else {
    Print (L"%a[4c] mem_setup skipped: image not relocatable\n", S->Tag);
  }

  // through a 256 KiB bounce buffer as RuanWifiWpss.cpp loadSegments: only the CPU writes the carveout (no UFS DMA into it after mem_setup)
  Print (L"%a[4d] copy segments to 0x%lx (+0x%lx) ...\n", S->Tag, S->Base, S->Size);
  T0     = NowMs ();
  Bounce = AllocatePool (SIZE_256KB);
  if (Bounce == NULL) {
    return -5;
  }

  for (UINT32 i = 0; i < mMdt.count; i++) {
    CONST QcomMdtSegment  *G = &mMdt.segment[i];

    if (!G->load) {
      continue;
    }

    Rc = qcom_mdt_place (&mMdt, i, S->Base, S->Size, &At);
    for (UINT64 Done = 0; Rc == 0 && Done < G->file_size; Done += Chunk) {
      Chunk = MIN (G->file_size - Done, SIZE_256KB);
      Rc    = ImageRead (NULL, G->file_offset + Done, Bounce, Chunk);
      if (Rc == 0) {
        CopyMem ((VOID *)(UINTN)(S->Base + At + Done), Bounce, Chunk);
      }
    }

    if (Rc != 0) {
      Print (L"%a[4d] segment %u (0x%lx, %lu B): place/read rc %d\n", S->Tag, i, G->address, G->file_size, Rc);
      return -5;
    }

    SetMem ((VOID *)(UINTN)(S->Base + At + G->file_size), G->memory_size - G->file_size, 0);
  }

  FreePool (Bounce);

  __asm__ volatile ("dsb sy" ::: "memory");
  Print (L"%a[4d] segments copied in %u ms\n", S->Tag, (UINT32)(NowMs () - T0));

  Print (L"%a[4e] SMC 0x%08x auth_and_reset(pas %u) ...\n", S->Tag, qcom_scm_fn (QCOM_SCM_SVC_PIL, QCOM_SCM_PAS_AUTH_AND_RESET), S->Pas);
  Ok = Scm (QCOM_SCM_PAS_AUTH_AND_RESET, qcom_scm_args (1, 0, 0, 0), S->Pas, 0, 0, &X0, &X1);
  Print (L"%a[4e] auth_and_reset: x0 %ld x1 0x%lx %a\n", S->Tag, X0, X1, Ok ? "OK" : "FAIL");
  GicQuiet (FALSE);
  return Ok ? 0 : -6;
}

// WpssProbe.cpp readCrashReason: SMEM item 626 in the apps<->WPSS partition, else the global one.
STATIC
VOID
LogCrash (
  IN QcomSmem                 *Smem,
  IN CONST QcomSmemPartition  *Part
  )
{
  QcomSmemPartition  Global;
  uint32_t           Off = 0, Size = 0;
  CHAR8              Text[100];
  UINTN              n;

  if (((qcom_smem_find (Smem, Part, ITEM_CRASH, &Off, &Size) != 0) || (Size == 0)) &&
      ((qcom_smem_partition (Smem, QCOM_SMEM_HOST_GLOBAL, QCOM_SMEM_HOST_GLOBAL, &Global) != 0) ||
       (qcom_smem_find (Smem, &Global, ITEM_CRASH, &Off, &Size) != 0) || (Size == 0)))
  {
    Print (L"wpss[6] no crash reason (item %u)\n", ITEM_CRASH);
    return;
  }

  for (n = 0; n < sizeof (Text) - 1 && n < Size; n++) {
    Text[n] = (CHAR8)Smem->base[Off + n];
    if (Text[n] == 0) {
      break;
    }

    if ((Text[n] < 32) || (Text[n] > 126)) {
      Text[n] = '.';
    }
  }

  Text[n] = 0;
  Print (L"wpss[6] crash: %a\n", Text);
}

VOID
WifiWpssRun (
  VOID
  )
{
  QcomSmem           Smem = { (volatile uint8_t *)SMEM_BASE, SMEM_SIZE };
  QcomSmemPartition  Part;
  QcomSmp2p          P2p;
  QcomRpmhResource   Cx, Mx, Vrm;
  uint8_t            *Db;
  volatile UINT32    *Pin = (volatile UINT32 *)TLMM_WL_EN;
  UINT32             Addr[2], Val[2], Us, Value = 0, Changed = 0, Last = 0xFFFFFFFF;
  uint32_t           Off, Size;
  INTN               Rc;
  UINT64             T0   = 0;
  CONST CHAR8        *Fail = NULL;

  Print (L"wpss: wpss6 = iPadOS rbu185u WPSS start, raw PAS SMC with pending SPIs masked, no PILDxe. Step lines print BEFORE they run.\n");
  LogSmp2p (&mWpss, L"before");

  // 1: AOSS QMP load_state (E1's QmpLoadState, which worked: state 4)
  Print (L"wpss[1] AOSS QMP load_state wpss on ...\n");
  QmpLoadState (&mWpss);

  // 2: RPMh, cmd-db copied out first (32-bit reads, as RuanWifiWpss.cpp readCmdDb)
  Print (L"wpss[2] cmd-db 0x%lx copy, RSC DRV2 id 0x%08x ...\n", (UINT64)CMD_DB, *(volatile UINT32 *)RSC_DRV2);
  Db = AllocatePool (CMD_DB_SIZE);
  if (Db == NULL) {
    Fail = "2 no memory";
    goto Done;
  }

  for (UINTN i = 0; i < CMD_DB_SIZE; i += 4) {
    *(UINT32 *)(Db + i) = *(volatile UINT32 *)(CMD_DB + i);
  }

  Rc = qcom_cmd_db_find (Db, CMD_DB_SIZE, "cx.lvl", &Cx);
  if (Rc == 0) {
    Rc = qcom_cmd_db_find (Db, CMD_DB_SIZE, "mx.lvl", &Mx);
  }

  if ((Rc == 0) && ((qcom_rpmh_level_index (&Cx, 384, &Val[0]) != 0) || (qcom_rpmh_level_index (&Mx, 384, &Val[1]) != 0))) {
    Rc = -4;
  }

  Print (L"wpss[2a] cmd-db rc %d: cx.lvl 0x%x idx %u, mx.lvl 0x%x idx %u (level 384)\n", Rc, Rc ? 0 : Cx.address, Rc ? 0 : Val[0],
         Rc ? 0 : Mx.address, Rc ? 0 : Val[1]);
  if (Rc != 0) {
    Fail = "2a cmd-db";
    goto Done;
  }

  Addr[0] = Cx.address;
  Addr[1] = Mx.address;
  Print (L"wpss[2a] RPMh TCS1 vote cx/mx ...\n");
  Rc = RpmhSend (1, Addr, Val, 2, &Us);
  Print (L"wpss[2a] cx/mx vote: rc %d in %u us\n", Rc, Us);
  if (Rc != 0) {
    Fail = "2a cx/mx vote";
    goto Done;
  }

  for (UINTN i = 0; i < ARRAY_SIZE (mVrms); i++) {
    UINT32  Mode = 7, On = 1;  // HPM, mV, enable: the three writes RuanWifi.cpp voteVrms sends per rail
    INTN    R1, R2 = 1, R3 = 1;

    if (qcom_cmd_db_find (Db, CMD_DB_SIZE, mVrms[i].Name, &Vrm) != 0) {
      Print (L"wpss[2b] %a: not in cmd-db, skipped\n", mVrms[i].Name);
      continue;
    }

    Print (L"wpss[2b] RPMh TCS2 %a (0x%x) mode 7, %u mV, on ...\n", mVrms[i].Name, Vrm.address, mVrms[i].Mv);
    Addr[0] = Vrm.address + 8;
    R1      = RpmhSend (2, Addr, &Mode, 1, &Us);
    Addr[0] = Vrm.address;
    if (R1 == 0) {
      R2 = RpmhSend (2, Addr, &mVrms[i].Mv, 1, &Us);
    }

    Addr[0] = Vrm.address + 4;
    if (R2 == 0) {
      R3 = RpmhSend (2, Addr, &On, 1, &Us);
    }

    Print (L"wpss[2b] %a: rc %d/%d/%d\n", mVrms[i].Name, R1, R2, R3);
  }

  // 3: WL_EN (WpssProbe.cpp wlanEnable): level first, then GPIO function + output enable
  Print (L"wpss[3] WL_EN gpio36 high: cfg/io before 0x%x/0x%x ...\n", Pin[0], Pin[1]);
  Pin[1] = 2;
  Pin[0] = 1U << 9;
  __asm__ volatile ("dsb sy" ::: "memory");
  gBS->Stall (50000);
  Print (L"wpss[3] WL_EN after: cfg/io 0x%x/0x%x\n", Pin[0], Pin[1]);

  // 5 (before PAS, as start() does): SMEM apps<->WPSS partition, our SMP2P out item 616 with the four entries, one doorbell
  Print (L"wpss[5] SMEM partition apps<->13, alloc item %u (%u B) ...\n", SMP2P_OUT, QCOM_SMP2P_ITEM_BYTES);
  Rc = qcom_smem_partition (&Smem, QCOM_SMEM_HOST_APPS, 13, &Part);
  if (Rc == 0) {
    Rc = qcom_smem_alloc (&Smem, &Part, SMP2P_OUT, QCOM_SMP2P_ITEM_BYTES);
    Rc = (Rc == QcomSmemExists) ? 0 : Rc;
  }

  if (Rc == 0) {
    Rc = qcom_smem_find (&Smem, &Part, SMP2P_OUT, &Off, &Size);
  }

  Print (L"wpss[5] SMEM rc %d, item %u at +0x%x size %u\n", Rc, SMP2P_OUT, Rc ? 0 : Off, Rc ? 0 : Size);
  if (Rc != 0) {
    Fail = "5 SMEM";
    goto Done;
  }

  qcom_smp2p_init_out (&P2p, (volatile uint32_t *)(SMEM_BASE + Off), 0, 13);
  qcom_smp2p_add_entry (&P2p, "master-kernel");
  qcom_smp2p_add_entry (&P2p, "wlan");
  qcom_smp2p_add_entry (&P2p, "wlan_soc_wake");
  qcom_smp2p_add_entry (&P2p, "wlan_ep_power_save");
  Ring (IPCC_WPSS_P2P);
  Print (L"wpss[5] SMP2P out 616: 4 entries, doorbell 0x%x rung\n", IPCC_WPSS_P2P);

  // 4: PAS 6
  Rc = PasBoot (&mWpss);
  GicQuiet (FALSE);  // also after an early PAS failure (the USB log window must get its interrupts back)
  if (Rc != 0) {
    Fail = "4 PAS";
    goto Done;
  }

  // 6: SMP2P in 617 (the WPSS makes it), "slave-kernel" ready (bit 1) or fatal (bit 0), 5 s as start()
  Print (L"wpss[6] wait for SMP2P in 617 slave-kernel ready (5 s) ...\n");
  T0 = NowMs ();
  do {
    if ((P2p.in == NULL) && (qcom_smem_find (&Smem, &Part, 617, &Off, &Size) == 0)) {
      P2p.in = (volatile uint32_t *)(SMEM_BASE + Off);
      Print (L"wpss[6] t+%u ms: item 617 appeared (%u B)\n", (UINT32)(NowMs () - T0), Size);
    }

    if ((P2p.in != NULL) && (qcom_smp2p_service (&P2p, "slave-kernel", &Value, &Changed) != 0)) {
      Ring (IPCC_WPSS_P2P);  // features agreed / restart ack: tell the WPSS
    }

    if ((P2p.in != NULL) && (Value != Last)) {
      Print (L"wpss[6] t+%u ms: slave-kernel 0x%x (fatal %u ready %u handover %u)\n", (UINT32)(NowMs () - T0), Value, Value & 1,
             (Value >> 1) & 1, (Value >> 2) & 1);
      Last = Value;
    }

    if (Value & 3) {
      break;
    }

    gBS->Stall (5000);
  } while (NowMs () - T0 < 5000);

  if (Value & 1) {
    LogCrash (&Smem, &Part);
    Fail = "6 WPSS fatal";
  } else if (!(Value & 2)) {
    Fail = (P2p.in == NULL) ? "6 no item 617 in 5 s" : "6 no ready bit in 5 s";
  }

  LogGlink (&mWpss, L"end");

Done:
  if (Fail == NULL) {
    Print (L"wpss: RESULT PASS: WPSS ready in %u ms\n", (UINT32)(NowMs () - T0));
  } else {
    Print (L"wpss: RESULT FAIL at step %a\n", Fail);
  }

  Print (L"wpss: wpss4 done\n");
}

// ---- ADSP (PAS 1): research/adsp-route.md milestone A1, adsp3 = the wpss4 raw-SMC path ----
// modem_a \image\adsp.bNN or \image\adsp2.bNN (both link at 0x87300000, relocated into adsp_region 0x9A200000/0x2900000, inside
// MemoryMapLib "PIL Reserved" like the WPSS carveout). Which image: the same rule as
// ruan's QcomChargerDxeLA ChargerLibTarget_LoadChargerFW (0x10374: ChipInfo GetChipId == 0x24F -> "full_adsp" cfg with "2" appended
// to its ImagePath, else ProcessPilImage(L"FULL_ADSP")). Android decides by the qfprom adsp_variant fuse instead (DT adsp-loader); the
// fuse is not read here. ruan-live.dts remoteproc-adsp: smp2p-adsp remote-pid 2, items 443 in / 429 out; GLINK edge "lpass".
STATIC CONST RUAN_SUBSYS  mAdsp  = { "adsp", L"FULL_ADSP", "adsp", 1, 2, 443, 12000, L"\\image", L"adsp", 0x9A200000, 0x2900000 };
STATIC CONST RUAN_SUBSYS  mAdsp2 = { "adsp", L"FULL_ADSP2", "adsp", 1, 2, 443, 12000, L"\\image", L"adsp2", 0x9A200000, 0x2900000 };
STATIC EFI_GUID           mChipInfoGuid = { 0xB0760469, 0x970C, 0x487A, { 0xA4, 0xB5, 0x28, 0xDB, 0x7B, 0x45, 0xCE, 0xF1 } };  // ChipInfo.dll

typedef struct {
  UINT64        Revision;
  EFI_STATUS    (EFIAPI *GetChipVersion)(VOID *This, UINT32 *Version);
  EFI_STATUS    (EFIAPI *GetRawChipVersion)(VOID *This, UINT32 *Version);
  EFI_STATUS    (EFIAPI *GetChipId)(VOID *This, UINT32 *Id);  // +0x18, as QcomChargerDxeLA 0x10318 calls it
} RUAN_CHIPINFO_PROTOCOL;

// Steps as WifiWpssRun minus the WPSS-only ones (VRMs, WL_EN, SMP2P out item: adsp-route.md 3 says never create item 429 in UEFI).
// Proxy vote: remoteproc-adsp cx-supply/mx-supply = lcx.lvl/lmx.lvl level 384 (ruan-live.dts), which PILProxyDxe would have voted.
// No PAS shutdown or unvote on failure. TRUE = auth_and_reset OK and the ADSP's slave-kernel ready bit seen within WaitMs.
BOOLEAN
AdspBootRun (
  VOID
  )
{
  RUAN_CHIPINFO_PROTOCOL  *Ci = NULL;
  UINT32                  Id  = 0;
  EFI_STATUS              Status;
  CONST RUAN_SUBSYS       *S;
  QcomRpmhResource        Lcx, Lmx;
  uint8_t                 *Db;
  UINT32                  Addr[2], Val[2], Us, Value = 0, Entries = 0, Last = 0xFFFFFFFF;
  INTN                    Rc, LastRc = 1;
  UINT64                  T0;

  Status = gBS->LocateProtocol (&mChipInfoGuid, NULL, (VOID **)&Ci);
  if (!EFI_ERROR (Status)) {
    Status = Ci->GetChipId (Ci, &Id);
  }

#ifndef RUAN_ADSP_FORCE
#define RUAN_ADSP_FORCE  0  // 0 = ChargerLib's chip-id rule, 1 = always adsp, 2 = always adsp2 (the -alt images)
#endif
  Print (L"adsp: chip id %r 0x%x -> rule says %s, force %d\n", Status, Id, Id == 0x24F ? L"adsp2" : L"adsp", RUAN_ADSP_FORCE);
  S = (RUAN_ADSP_FORCE == 2 || (RUAN_ADSP_FORCE == 0 && Id == 0x24F)) ? &mAdsp2 : &mAdsp;
  Print (L"adsp: adsp3 raw PAS %u, %s\\%s.bNN -> 0x%lx +0x%lx, no PILDxe. Step lines print BEFORE they run.\n", S->Pas, S->Dir, S->File,
         S->Base, S->Size);
  LogSmp2p (S, L"before");
  LogGlink (S, L"before");

  Print (L"adsp[1] AOSS QMP load_state adsp on ...\n");
  QmpLoadState (S);

  // 2: lcx/lmx 384 on TCS1 as wpss[2a] votes cx/mx; without it TZ/LPASS may sit at retention (0x10) during PAS
  Db = AllocatePool (CMD_DB_SIZE);
  if (Db == NULL) {
    Print (L"adsp[2] no memory for cmd-db: no PAS\n");
    return FALSE;
  }

  for (UINTN i = 0; i < CMD_DB_SIZE; i += 4) {
    *(UINT32 *)(Db + i) = *(volatile UINT32 *)(CMD_DB + i);
  }

  Rc = qcom_cmd_db_find (Db, CMD_DB_SIZE, "lcx.lvl", &Lcx);
  if (Rc == 0) {
    Rc = qcom_cmd_db_find (Db, CMD_DB_SIZE, "lmx.lvl", &Lmx);
  }

  if ((Rc == 0) && ((qcom_rpmh_level_index (&Lcx, 384, &Val[0]) != 0) || (qcom_rpmh_level_index (&Lmx, 384, &Val[1]) != 0))) {
    Rc = -4;
  }

  Print (L"adsp[2] cmd-db rc %d: lcx.lvl 0x%x idx %u, lmx.lvl 0x%x idx %u (level 384)\n", Rc, Rc ? 0 : Lcx.address, Rc ? 0 : Val[0],
         Rc ? 0 : Lmx.address, Rc ? 0 : Val[1]);
  if (Rc == 0) {
    Addr[0] = Lcx.address;
    Addr[1] = Lmx.address;
    Print (L"adsp[2] RPMh TCS1 vote lcx/lmx ...\n");
    Rc = RpmhSend (1, Addr, Val, 2, &Us);
    Print (L"adsp[2] lcx/lmx vote: rc %d in %u us\n", Rc, Us);
  }

  FreePool (Db);
  if (Rc != 0) {
    Print (L"adsp: RESULT FAIL at step 2 lcx/lmx vote: no PAS\n");
    return FALSE;
  }

  // 4: PAS 1. mGicMasked still holds the WPSS run's set: clear it so the GicQuiet (FALSE) below only undoes our own mask
  ZeroMem (mGicMasked, sizeof (mGicMasked));
  Rc = PasBoot (S);
  GicQuiet (FALSE);  // PasBoot's -3/-4/-5 returns leave the SPIs masked
  if (Rc != 0) {
    Print (L"adsp: RESULT FAIL at step 4 PAS (rc %d)\n", Rc);
    return FALSE;
  }

  // 6: the ADSP's own SMP2P item 443 "slave-kernel" (read only), bounded by S->WaitMs
  Print (L"adsp[6] wait for SMP2P in %u slave-kernel ready (%u ms) ...\n", S->Smp2pIn, S->WaitMs);
  T0 = NowMs ();
  do {
    Rc = SlaveKernel (S, &Value, &Entries);
    if ((Rc != LastRc) || ((Rc == 0) && (Value != Last))) {
      Print (L"adsp[6] t+%u ms: rc %d slave-kernel 0x%x\n", (UINT32)(NowMs () - T0), Rc, Rc == 0 ? Value : 0);
      LastRc = Rc;
      Last   = Value;
    }

    if ((Rc == 0) && (Value & 3)) {
      break;
    }

    gBS->Stall (10000);
  } while (NowMs () - T0 < S->WaitMs);

  LogSmp2p (S, L"end");
  LogGlink (S, L"end");
  if ((Rc == 0) && (Value & 2) && !(Value & 1)) {
    Print (L"adsp: RESULT PASS: ADSP ready in %u ms\n", (UINT32)(NowMs () - T0));
    return TRUE;
  }

  Print (L"adsp: RESULT FAIL at step 6 (%a)\n", (Rc == 0 && (Value & 1)) ? "ADSP fatal" : "no ready bit in time");
  return FALSE;
}

// ---- W3: the WLAN DMA streams in pass-through (research/wifi-port.md section 10) ----
// ruan-live.dts 26320: qcom,wcn6750 iommus <&apps_smmu 0x1c00 0x1> = streams 0x1c00 and 0x1c01. qcwlan7280 with enableSMMU=0
// hands the chip physical addresses, so both streams must reach RAM untranslated (the iPadOS RuanWifi.cpp setupSmmu sequence).
// Gunyah traps this SMMU and emulates each access from the syndrome: one plain LDR/STR per access, never a writeback form
// (asteroids got SErrors from "ldr w9, [x8], #4"), hence inline asm instead of MmioRead32 that LTO could fold into a loop.
#define APPS_SMMU  ((UINTN)0x15000000)  // MemoryMapLib "SMMU", device

STATIC
uint32_t
SmmuRd (
  VOID      *Ctx,
  unsigned  Off
  )
{
  uint32_t  V;

  __asm__ volatile ("ldr %w0, [%1]" : "=r" (V) : "r" ((UINTN)Ctx + Off) : "memory");
  return V;
}

STATIC
VOID
SmmuWr (
  VOID      *Ctx,
  unsigned  Off,
  uint32_t  V
  )
{
  __asm__ volatile ("str %w0, [%1]\n\tdsb sy" : : "r" (V), "r" ((UINTN)Ctx + Off) : "memory");
}

STATIC
VOID
SmmuLogWlan (
  IN CONST CHAR16  *When
  )
{
  UINT32  Count = SmmuRd ((VOID *)APPS_SMMU, 0x20) & 255, i, Smr, Mask;

  for (i = 0; i < Count && i < 128; i++) {
    Smr  = SmmuRd ((VOID *)APPS_SMMU, 0x800 + 4 * i);
    Mask = (Smr >> 16) & 0x7fff;
    if ((Smr & 0x80000000u) && (((Smr ^ 0x1c00) & 0xffff & ~(Mask | 1)) == 0)) {
      Print (L"wifi-smmu %s: smr[%u]=%08x s2cr=%08x\n", When, i, Smr, SmmuRd ((VOID *)APPS_SMMU, 0xc00 + 4 * i));
    }
  }
}

VOID
WifiSmmuBypass (
  VOID
  )
{
  STATIC CONST uint16_t  Streams[2] = { 0x1c00, 0x1c01 };
  struct smmu_io         Io         = { (VOID *)APPS_SMMU, SmmuRd, SmmuWr };
  struct smmu_plan       Plan;
  CONST CHAR8            *Err;
  UINT32                 i, Old, Bank = 0xffffffffu;

  Print (L"wifi-smmu: idr0 %08x idr1 %08x idr2 %08x\n", SmmuRd (Io.ctx, 0x20), SmmuRd (Io.ctx, 0x24), SmmuRd (Io.ctx, 0x28));
  SmmuLogWlan (L"before");
  for (i = 0; i < 2; i++) {
    Plan = smmu_plan_bypass (&Io, Streams[i], 0, 1ull << 36);  // qcwlan DmaAddressWidth default 36 bits
    Err  = Plan.error ? Plan.error : smmu_configure_bypass (&Io, &Plan, Streams[i]);
    if (Err == NULL) {
      Bank = Plan.bank;
    } else if ((Bank != 0xffffffffu) && (Plan.slot != 0xffffffffu) && (AsciiStrCmp (Err, "conflicting stream mapping") == 0) &&
               (SmmuRd (Io.ctx, 0x800 + 4 * Plan.slot) == (0x80000000u | Streams[i])))
    {
      // as RuanWifi.cpp: an exact boot-loader mapping of this stream is pointed at the pass-through bank instead
      Old = SmmuRd (Io.ctx, 0xc00 + 4 * Plan.slot);
      SmmuWr (Io.ctx, 0xc00 + 4 * Plan.slot, Bank);
      Err = (SmmuRd (Io.ctx, 0xc00 + 4 * Plan.slot) == Bank) ? NULL : "redirect readback";
      Print (L"wifi-smmu: stream %x smr[%u] s2cr %08x -> bank %u\n", Streams[i], Plan.slot, Old, Bank);
    }

    Print (L"wifi-smmu: stream %x slot %u bank %u reuse %d ready %d: %a\n", Streams[i], Plan.slot, Plan.bank, Plan.reuse,
           Plan.bank_ready, Err == NULL ? "ok" : Err);
  }

  SmmuLogWlan (L"after");
}

// ADSP stage 1 (research/audio-plan.md section 3): msm-audio-ion iommus <&apps_smmu 0x1801 0x0>, smmu-sid-mask 0xf. Only the exact
// stream 0x1801 goes to the pass-through bank: a masked SMR could overlap boot-loader entries (SMR conflict = global fault).
// shortcut: mask 0xF (0x1800-0x180F) not covered; widen only if stage 3 shows SMMU faults on other audio SIDs.
VOID
AdspSmmuBypass (
  VOID
  )
{
  struct smmu_io    Io   = { (VOID *)APPS_SMMU, SmmuRd, SmmuWr };
  struct smmu_plan  Plan = smmu_plan_bypass (&Io, 0x1801, 0, 1ull << 36);
  CONST CHAR8       *Err = Plan.error ? Plan.error : smmu_configure_bypass (&Io, &Plan, 0x1801);

  Print (L"adsp-smmu: stream 1801 slot %u bank %u reuse %d ready %d: %a\n", Plan.slot, Plan.bank, Plan.reuse, Plan.bank_ready,
         Err == NULL ? "ok" : Err);
}
