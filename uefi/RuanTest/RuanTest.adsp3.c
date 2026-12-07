// RuanTest: RAM-boot test runner for the ruan Windows bring-up.
// 1. Runs a few UEFI Shell commands, records all console text + a framebuffer screenshot in RAM.
// 2. USB session: LUN 0 = that log, read-only; LUN 1 = an empty RAM "push" disk the PC may write a GPT/FAT boot image into.
//    UFS is never assigned to USB. The PC ends a push by writing "RUANGO01 size=<bytes>" into the push disk's last block.
// 3. If a push arrived: the image becomes a RAM block device, its FAT partition is mounted and \EFI\BOOT\BOOTAA64.EFI starts
//    (the PMIC "bootloader" mark is set first, so any later reset lands in fastboot). If that returns, the log is served again.
// 4. PMIC "bootloader" mark + reset -> fastboot.
// Ruan Control (windows/RUAN-CONTROL.md): \ruan\ruan.cfg on the Windows ESP (read-only) + a Volume/Power boot menu pick the path.
// Log disk layout (512-byte blocks): LBA0 = ASCII header "RUANLOG1 ...", then the log (LOG_CAP bytes), then BGRX pixels.
#include <Uefi.h>
#include <Library/ArmSmcLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/EFIClock.h>
#include <Protocol/EFIUsbMsd.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/HiiFont.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>

#include "BootResetCore.h"
#include "TouchFw.h"
#include "TouchGpi.h"
#include "UsbOtgPmic.h"
#include "RuanCfg.h"
#include "WifiWpss.h"
#include <Protocol/AcpiTable.h>
#include "RuanDbg2.h"

#ifndef RUAN_ADSP_BOOT
#define RUAN_ADSP_BOOT  2  // 2 = ADSP stage 1: start the ADSP (PAS 1) after the WPSS for the Windows entries, then boot on
#endif
#ifndef RUAN_WIFI_WPSS
#define RUAN_WIFI_WPSS  2  // 2 = E2a: start WPSS (wpss6 code) after the menu picks Windows, then boot on; 1 only in the E1 Wi-Fi build (out/uefi-wpss.img): start the WPSS via PILDxe, log, back to fastboot
#endif

#define BLOCK_SIZE     512
#define LOG_CAP        (4 * 1024 * 1024)
#define PUSH_CAP       (1536ULL * 1024 * 1024)  // RAM for a pushed boot image (WinPE boot.wim fits)
#define USB_WINDOW_S   120                      // first session: log + push
#define LOG_WINDOW_S   90                       // after a failed boot: log only
#ifndef RUAN_DPU_DUMP
#define RUAN_DPU_DUMP  0  // 1 only in the uefi-dpudump build: read-only DPU register dump, USB log, then fastboot (no menu, no Windows)
#endif

// Shell command lines (argv[0] is the image name); each runs in a fresh Shell that exits afterwards
STATIC CONST CHAR16 *mCommands[] = {
  L"Shell.efi -nomap -noversion -exit acpiview -l",
};

STATIC EFI_GUID mShellFile   = { 0x7C04A583, 0x9E3E, 0x4F1C, { 0xAD, 0x65, 0xE0, 0x52, 0x68, 0xD0, 0xB4, 0xD1 } };
STATIC EFI_GUID mRamDiskPath = { 0x2F6A3B10, 0x5C1E, 0x4D7A, { 0x9B, 0x21, 0x6E, 0x0C, 0x4A, 0x55, 0x31, 0x8D } };

STATIC UINT8           *mDisk;      // log disk image
STATIC UINTN            mDiskSize;
STATIC CHAR8           *mLog;       // = mDisk + BLOCK_SIZE
STATIC UINTN            mLogLen;
STATIC EFI_TEXT_STRING  mOrigOutputString;
STATIC UINT8           *mPush;      // push disk (PUSH_CAP bytes) or NULL
STATIC UINT64           mPushSize;  // bytes the PC announced
STATIC BOOLEAN          mFastbootOnly;  // PC wrote "RUANFB01" into the push disk's last block: boot nothing
STATIC volatile BOOLEAN mActivity;  // set by every USB read/write; keeps the USB window open while the PC works
STATIC RUAN_CFG         mCfg = RUAN_CFG_DEFAULTS;
STATIC BOOLEAN          mUsbHost;   // menu choice: switch dwc3 to host before Windows

STATIC
EFI_STATUS
EFIAPI
HookOutputString (IN EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This, IN CHAR16 *String)
{
  for (CHAR16 *S = String; *S != 0 && mLogLen < LOG_CAP; S++) {
    mLog[mLogLen++] = (*S < 0x80) ? (CHAR8)*S : '?';
  }

  return mOrigOutputString (This, String);
}

// ---- RAM block devices ----
typedef struct {
  EFI_BLOCK_IO_PROTOCOL BlkIo;  // first, so This casts back
  EFI_BLOCK_IO_MEDIA    Media;
  UINT8                *Data;
} RAM_DISK;

STATIC RAM_DISK mLogDisk, mPushDisk, mBootDisk;

STATIC EFI_STATUS EFIAPI BlkReset (IN EFI_BLOCK_IO_PROTOCOL *This, IN BOOLEAN Ext) { return EFI_SUCCESS; }
STATIC EFI_STATUS EFIAPI BlkFlush (IN EFI_BLOCK_IO_PROTOCOL *This) { return EFI_SUCCESS; }

STATIC
EFI_STATUS
BlkCheck (IN RAM_DISK *Disk, IN EFI_LBA Lba, IN UINTN Size, IN VOID *Buffer)
{
  if (Buffer == NULL || Size % BLOCK_SIZE) {
    return EFI_INVALID_PARAMETER;
  }

  if (Lba > Disk->Media.LastBlock || Size > (Disk->Media.LastBlock + 1 - Lba) * BLOCK_SIZE) {
    return EFI_INVALID_PARAMETER;
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
BlkRead (IN EFI_BLOCK_IO_PROTOCOL *This, IN UINT32 MediaId, IN EFI_LBA Lba, IN UINTN Size, OUT VOID *Buffer)
{
  RAM_DISK   *Disk   = (RAM_DISK *)This;
  EFI_STATUS  Status = BlkCheck (Disk, Lba, Size, Buffer);

  if (!EFI_ERROR (Status)) {
    CopyMem (Buffer, Disk->Data + Lba * BLOCK_SIZE, Size);
    mActivity = TRUE;
  }

  return Status;
}

STATIC
EFI_STATUS
EFIAPI
BlkWrite (IN EFI_BLOCK_IO_PROTOCOL *This, IN UINT32 MediaId, IN EFI_LBA Lba, IN UINTN Size, IN VOID *Buffer)
{
  RAM_DISK   *Disk = (RAM_DISK *)This;
  EFI_STATUS  Status;

  if (Disk->Media.ReadOnly) {
    return EFI_WRITE_PROTECTED;
  }

  Status = BlkCheck (Disk, Lba, Size, Buffer);
  if (!EFI_ERROR (Status)) {
    CopyMem (Disk->Data + Lba * BLOCK_SIZE, Buffer, Size);  // RAM only
    mActivity = TRUE;
  }

  return Status;
}

STATIC
VOID
RamDiskInit (OUT RAM_DISK *Disk, IN UINT8 *Data, IN UINT64 Size, IN BOOLEAN ReadOnly)
{
  ZeroMem (Disk, sizeof (*Disk));
  Disk->BlkIo.Revision     = EFI_BLOCK_IO_PROTOCOL_REVISION;
  Disk->BlkIo.Media        = &Disk->Media;
  Disk->BlkIo.Reset        = BlkReset;
  Disk->BlkIo.ReadBlocks   = BlkRead;
  Disk->BlkIo.WriteBlocks  = BlkWrite;
  Disk->BlkIo.FlushBlocks  = BlkFlush;
  Disk->Media.MediaPresent = TRUE;
  Disk->Media.ReadOnly     = ReadOnly;
  Disk->Media.BlockSize    = BLOCK_SIZE;
  Disk->Media.LastBlock    = Size / BLOCK_SIZE - 1;
  Disk->Data               = Data;
}

// ---- UFS LUs exposed READ-ONLY (backup): reads pass through, every write is refused here ----
#ifndef RUAN_INSTALL_WRITE
#define RUAN_INSTALL_WRITE  0  // 1 only in the install build: LU0 accepts writes to its GPT areas and the unixnu/esp/win range
#endif

#ifndef RUAN_GPT_WRITE
#define RUAN_GPT_WRITE  0  // 1 only in the GPT-errata build: LU1..7 accept writes to GPT areas (outside [FirstUsable, LastUsable])
#endif

typedef struct {
  EFI_BLOCK_IO_PROTOCOL  BlkIo;  // first, so This casts back
  EFI_BLOCK_IO_MEDIA     Media;
  EFI_BLOCK_IO_PROTOCOL *Real;
  UINT32                 Lu;
  UINT64                 FirstUsable;  // from the LU's primary GPT header at boot; 0 = no GPT seen -> no writes
  UINT64                 LastUsable;
  UINT64                 DataLo;       // LU0 only: span of the partitions named unixnu/esp/win (0 = none)
  UINT64                 DataHi;
} UFS_RO;

STATIC UFS_RO           mUfs[8];
STATIC UINTN            mUfsCount;

STATIC
EFI_STATUS
EFIAPI
UfsRead (IN EFI_BLOCK_IO_PROTOCOL *This, IN UINT32 MediaId, IN EFI_LBA Lba, IN UINTN Size, OUT VOID *Buffer)
{
  UFS_RO *U = (UFS_RO *)This;

  mActivity = TRUE;
  return U->Real->ReadBlocks (U->Real, U->Real->Media->MediaId, Lba, Size, Buffer);
}

STATIC
EFI_STATUS
EFIAPI
UfsWrite (IN EFI_BLOCK_IO_PROTOCOL *This, IN UINT32 MediaId, IN EFI_LBA Lba, IN UINTN Size, IN VOID *Buffer)
{
  UFS_RO *U = (UFS_RO *)This;
  UINT64  Bs = U->Real->Media->BlockSize;
  UINT64  Last;

  BOOLEAN Allowed;

  if (U->FirstUsable == 0 || Size == 0 || Size % Bs || (U->Lu == 0 ? !RUAN_INSTALL_WRITE : !RUAN_GPT_WRITE)) {
    return EFI_WRITE_PROTECTED;
  }

  // GPT areas: [0, FirstUsable) or (LastUsable, end]. LU0 (install build) also the unixnu/esp/win data span, nothing else.
  Last    = Lba + Size / Bs - 1;
  Allowed = (Last < U->FirstUsable) || (Lba > U->LastUsable && Last <= U->Real->Media->LastBlock);
  if (U->Lu == 0 && U->DataHi != 0 && Lba >= U->DataLo && Last <= U->DataHi) {
    Allowed = TRUE;
  }

  if (!Allowed) {
    Print (L"GPTWRITE refused LU%u LBA %Lu-%Lu\n", U->Lu, Lba, Last);
    return EFI_WRITE_PROTECTED;
  }

  mActivity = TRUE;
  if (Size / Bs <= 8) {
    Print (L"GPTWRITE LU%u LBA %Lu-%Lu\n", U->Lu, Lba, Last);  // GPT blocks; bulk data writes stay quiet
  }

  return U->Real->WriteBlocks (U->Real, U->Real->Media->MediaId, Lba, Size, Buffer);
}

STATIC
VOID
FindUfs (VOID)
{
  STATIC EFI_GUID Lu[8] = {
    { 0x860845C1, 0xBE09, 0x4355, { 0x8B, 0xC1, 0x30, 0xD6, 0x4F, 0xF8, 0xE6, 0x3A } },
    { 0x8D90D477, 0x39A3, 0x4A38, { 0xAB, 0x9E, 0x58, 0x6F, 0xF6, 0x9E, 0xD0, 0x51 } },
    { 0xEDF85868, 0x87EC, 0x4F77, { 0x9C, 0xDA, 0x5F, 0x10, 0xDF, 0x2F, 0xE6, 0x01 } },
    { 0x1AE69024, 0x8AEB, 0x4DF8, { 0xBC, 0x98, 0x00, 0x32, 0xDB, 0xDF, 0x50, 0x24 } },
    { 0xD33F1985, 0xF107, 0x4A85, { 0xBE, 0x38, 0x68, 0xDC, 0x7A, 0xD3, 0x2C, 0xEA } },
    { 0x4BA1D05F, 0x088E, 0x483F, { 0xA9, 0x7E, 0xB1, 0x9B, 0x9C, 0xCF, 0x59, 0xB0 } },
    { 0x4ACF98F6, 0x26FA, 0x44D2, { 0x81, 0x32, 0x28, 0x2F, 0x2D, 0x19, 0xA4, 0xC5 } },
    { 0x8598155F, 0x34DE, 0x415C, { 0x8B, 0x55, 0x84, 0x3E, 0x33, 0x22, 0xD3, 0x6F } },
  };
  struct {
    VENDOR_DEVICE_PATH       Ven;
    EFI_DEVICE_PATH_PROTOCOL End;
  } Path;

  for (UINT32 i = 0; i < 8; i++) {
    EFI_DEVICE_PATH_PROTOCOL *Dp = (EFI_DEVICE_PATH_PROTOCOL *)&Path;
    EFI_HANDLE                H;
    EFI_BLOCK_IO_PROTOCOL    *B;

    ZeroMem (&Path, sizeof (Path));
    Path.Ven.Header.Type    = HARDWARE_DEVICE_PATH;
    Path.Ven.Header.SubType = HW_VENDOR_DP;
    SetDevicePathNodeLength (&Path.Ven.Header, sizeof (VENDOR_DEVICE_PATH));
    CopyGuid (&Path.Ven.Guid, &Lu[i]);
    SetDevicePathEndNode (&Path.End);

    // whole-LU handle only: the match must consume the full path and must not be a partition
    if (EFI_ERROR (gBS->LocateDevicePath (&gEfiBlockIoProtocolGuid, &Dp, &H)) || !IsDevicePathEnd (Dp) ||
        EFI_ERROR (gBS->HandleProtocol (H, &gEfiBlockIoProtocolGuid, (VOID **)&B)) || B->Media->LogicalPartition) {
      continue;
    }

    UFS_RO *U = &mUfs[mUfsCount++];
    ZeroMem (U, sizeof (*U));
    CopyMem (&U->Media, B->Media, sizeof (U->Media));
    U->Media.ReadOnly      = TRUE;
    U->BlkIo.Revision      = EFI_BLOCK_IO_PROTOCOL_REVISION;
    U->BlkIo.Media         = &U->Media;
    U->BlkIo.Reset         = BlkReset;
    U->BlkIo.ReadBlocks    = UfsRead;
    U->BlkIo.WriteBlocks   = UfsWrite;
    U->BlkIo.FlushBlocks   = BlkFlush;
    U->Real                = B;
    U->Lu                  = i;
    U->Media.ReadOnly      = !((RUAN_GPT_WRITE && i != 0) || (RUAN_INSTALL_WRITE && i == 0));

    // usable range from the primary GPT header (LBA 1)
    UINT8 *Hdr = AllocatePool (B->Media->BlockSize);
    if (Hdr != NULL && !EFI_ERROR (B->ReadBlocks (B, B->Media->MediaId, 1, B->Media->BlockSize, Hdr)) &&
        CompareMem (Hdr, "EFI PART", 8) == 0) {
      U->FirstUsable = *(UINT64 *)(Hdr + 40);
      U->LastUsable  = *(UINT64 *)(Hdr + 48);

      // LU0: find the Windows/macOS span by partition name in the live entries
      UINT64 EntLba = *(UINT64 *)(Hdr + 72);
      UINT32 Count  = *(UINT32 *)(Hdr + 80), EntSize = *(UINT32 *)(Hdr + 84);
      UINTN  Bytes  = ALIGN_VALUE ((UINTN)Count * EntSize, B->Media->BlockSize);
      UINT8 *Ent    = (i == 0 && EntSize >= 128 && Count <= 256) ? AllocatePool (Bytes) : NULL;
      if (Ent != NULL && !EFI_ERROR (B->ReadBlocks (B, B->Media->MediaId, EntLba, Bytes, Ent))) {
        for (UINT32 e = 0; e < Count; e++) {
          CONST CHAR16 *Name = (CONST CHAR16 *)(Ent + e * EntSize + 56);
          UINT64        Lo   = *(UINT64 *)(Ent + e * EntSize + 32), Hi = *(UINT64 *)(Ent + e * EntSize + 40);
          if ((StrCmp (Name, L"unixnu") == 0 || StrCmp (Name, L"esp") == 0 || StrCmp (Name, L"win") == 0 || StrCmp (Name, L"stage") == 0) &&
              Lo >= U->FirstUsable && Hi <= U->LastUsable && Lo <= Hi) {
            U->DataLo = (U->DataLo == 0 || Lo < U->DataLo) ? Lo : U->DataLo;
            U->DataHi = (Hi > U->DataHi) ? Hi : U->DataHi;
          }
        }
      }

      if (Ent != NULL) {
        FreePool (Ent);
      }
    }

    if (Hdr != NULL) {
      FreePool (Hdr);
    }
    Print (L"UFSMAP lu=%u lun=%u blocks=%Lu bs=%u usable=%Lu-%Lu gptwrite=%u data=%Lu-%Lu\n", i, (UINT32)(mUfsCount + 1),
           B->Media->LastBlock + 1, B->Media->BlockSize, U->FirstUsable, U->LastUsable, (UINT32)!U->Media.ReadOnly, U->DataLo, U->DataHi);
  }
}

// ---- steps ----
STATIC VOID EFIAPI DummyNotify (IN EFI_EVENT Event, IN VOID *Context) {}

STATIC
VOID
RunShell (IN EFI_HANDLE ImageHandle, IN EFI_LOADED_IMAGE_PROTOCOL *Self, IN CONST CHAR16 *CmdLine)
{
  MEDIA_FW_VOL_FILEPATH_DEVICE_PATH  Node;
  EFI_DEVICE_PATH_PROTOCOL          *Path;
  EFI_HANDLE                         Shell = NULL;
  EFI_LOADED_IMAGE_PROTOCOL         *ShellImage;
  EFI_STATUS                         Status;

  EfiInitializeFwVolDevicepathNode (&Node, &mShellFile);
  Path   = AppendDevicePathNode (DevicePathFromHandle (Self->DeviceHandle), (EFI_DEVICE_PATH_PROTOCOL *)&Node);
  Status = gBS->LoadImage (FALSE, ImageHandle, Path, NULL, 0, &Shell);
  if (Path != NULL) {
    FreePool (Path);
  }

  if (EFI_ERROR (Status)) {
    Print (L"RuanTest: LoadImage Shell failed: %r\n", Status);
    return;
  }

  gBS->HandleProtocol (Shell, &gEfiLoadedImageProtocolGuid, (VOID **)&ShellImage);
  ShellImage->LoadOptions     = (VOID *)CmdLine;
  ShellImage->LoadOptionsSize = (UINT32)StrSize (CmdLine);

  Print (L"\n===== RuanTest: %s =====\n", CmdLine);
  Status = gBS->StartImage (Shell, NULL, NULL);
  Print (L"\n===== RuanTest: exit %r =====\n", Status);
}

STATIC
UINTN
Screenshot (OUT UINT32 *Width, OUT UINT32 *Height)
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;
  UINT8                        *Fb = mDisk + BLOCK_SIZE + LOG_CAP;

  *Width = *Height = 0;
  if (EFI_ERROR (gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID **)&Gop)) &&
      EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop))) {
    return 0;
  }

  *Width  = Gop->Mode->Info->HorizontalResolution;
  *Height = Gop->Mode->Info->VerticalResolution;
  if ((UINTN)*Width * *Height * 4 > mDiskSize - BLOCK_SIZE - LOG_CAP) {
    *Width = *Height = 0;
    return 0;
  }

  Gop->Blt (Gop, (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)Fb, EfiBltVideoToBltBuffer, 0, 0, 0, 0, *Width, *Height, 0);
  return (UINTN)*Width * *Height * 4;
}

// Snapshot log + screen into the log disk header (call before each USB session)
STATIC
VOID
SealLog (VOID)
{
  UINT32 W, H;
  UINTN  FbSize = Screenshot (&W, &H);

  ZeroMem (mDisk, BLOCK_SIZE);
  AsciiSPrint ((CHAR8 *)mDisk, BLOCK_SIZE, "RUANLOG1 log_off=%u log_len=%u fb_off=%u fb_len=%u w=%u h=%u fmt=BGRX\n",
               BLOCK_SIZE, (UINT32)mLogLen, BLOCK_SIZE + LOG_CAP, (UINT32)FbSize, W, H);
}

// Push complete when the last block of the push disk holds "RUANGO01 size=<bytes>"
STATIC
BOOLEAN
PushDone (VOID)
{
  CONST CHAR8 *Go = (CONST CHAR8 *)mPush + PUSH_CAP - BLOCK_SIZE;
  UINT64       Size = 0;

  if (mPush != NULL && CompareMem (Go, "RUANFB01", 8) == 0) {
    mFastbootOnly = TRUE;
    return TRUE;
  }

  if (mPush == NULL || CompareMem (Go, "RUANGO01 size=", 14) != 0) {
    return FALSE;
  }

  for (CONST CHAR8 *P = Go + 14; *P >= '0' && *P <= '9'; P++) {
    Size = Size * 10 + (*P - '0');
  }

  if (Size < 1024 * 1024 || Size > PUSH_CAP - BLOCK_SIZE || Size % BLOCK_SIZE) {
    return FALSE;
  }

  mPushSize = Size;
  return TRUE;
}

// QcomPkg only signals this from BDS OnDemandConInConnect, which an auto-boot never reaches: start the controller here.
// Needed before the USB MSD session and before the host switch (with pc_window=0 there is no session first).
STATIC
VOID
UsbInitOnce (VOID)
{
  STATIC BOOLEAN Done;
  EFI_EVENT      Init;

  if (Done) {
    return;
  }

  Done = TRUE;
  if (!EFI_ERROR (gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, DummyNotify, NULL, &gUsbControllerInitGuid, &Init))) {
    gBS->SignalEvent (Init);
    gBS->CloseEvent (Init);
  }

  gBS->Stall (1000000);
}

STATIC
VOID
ServeUsb (IN BOOLEAN WithPush, IN UINTN Seconds)
{
  EFI_USB_MSD_PROTOCOL *Msd;
  EFI_EVENT             Window;
  EFI_STATUS            Status;

  UsbInitOnce ();
  Status = gBS->LocateProtocol (&gEfiUsbMsdProtocolGuid, NULL, (VOID **)&Msd);
  if (EFI_ERROR (Status)) {
    Print (L"RuanTest: no USB MSD protocol: %r\n", Status);
    return;
  }

  // Clear every LUN first: only RAM disks may ever be exposed, never UFS
  for (UINT32 i = 0; i < 32; i++) {
    if (EFI_ERROR (Msd->AssignBlkIoHandle (Msd, NULL, i))) {
      break;
    }
  }

  Status = Msd->AssignBlkIoHandle (Msd, &mLogDisk.BlkIo, 0);
  if (!EFI_ERROR (Status) && WithPush) {
    Status = Msd->AssignBlkIoHandle (Msd, &mPushDisk.BlkIo, 1);
  }

  if (EFI_ERROR (Status)) {
    Print (L"RuanTest: assign RAM disks failed: %r\n", Status);
    return;
  }

  for (UINTN i = 0; WithPush && i < mUfsCount; i++) {
    if (EFI_ERROR (Msd->AssignBlkIoHandle (Msd, &mUfs[i].BlkIo, (UINT32)(i + 2)))) {
      Print (L"RuanTest: UFS LU%u not exposed (no free LUN)\n", mUfs[i].Lu);
      break;
    }
  }

  Status = Msd->StartDevice (Msd);
  if (EFI_ERROR (Status)) {
    Print (L"RuanTest: USB start failed: %r\n", Status);
    Msd->AssignBlkIoHandle (Msd, NULL, 0);
    return;
  }

  Print (L"RuanTest: USB up for %u s (LUN0 log%s)\n", Seconds, WithPush ? L", LUN1 push" : L"");
  gBS->CreateEvent (EVT_TIMER, TPL_CALLBACK, NULL, NULL, &Window);
  gBS->SetTimer (Window, TimerRelative, (UINT64)Seconds * 10000000);
  mActivity = FALSE;
  for (;;) {
    if (gBS->CheckEvent (Window) != EFI_NOT_READY) {
      if (!mActivity) {
        break;
      }

      mActivity = FALSE;  // the PC is still reading: 30 s more
      gBS->SetTimer (Window, TimerRelative, 30ULL * 10000000);
    }

    Msd->EventHandler (Msd);
    if (WithPush && PushDone ()) {
      // let the CSW of the final WRITE go out before detaching
      for (UINTN i = 0; i < 2000; i++) {
        Msd->EventHandler (Msd);
      }
      break;
    }
  }

  gBS->CloseEvent (Window);
  Msd->StopDevice (Msd);
  for (UINT32 i = 0; i < 2 + mUfsCount; i++) {
    Msd->AssignBlkIoHandle (Msd, NULL, i);
  }
}

STATIC
VOID
MarkBootloader (VOID)
{
  // SPMI windows from ruan-live.dts spmi@c42d000, EE 0 (same as the BDS backstop timer)
  struct br_arbiter Arb = { (volatile uint32_t *)0x0C400000, (volatile uint32_t *)0x0C42D000, 0 };
  struct br_found   Found;
  UINT8             Before = 0, After = 0;
  int               Rc = br_find (&Arb, &Found);

  if (Rc == 0 && Found.owner == Arb.ee) {
    Rc = br_set_bootloader ((volatile uint32_t *)0x0C440000, (volatile uint32_t *)0x0C500000, &Arb, Found.apid, &Before, &After);
  }

  Print (L"RuanTest: bootloader mark rc=%d (%02x -> %02x)\n", Rc, Before, After);
}

// Gunyah's virtual watchdog for this VM is petted only by UEFI and Android's gh_virt_wdt; Windows never pets it, so it bites
// ~30 s into a busy WinPE. Same calls as macOS/unixnu-ruan/package/BootReset.c (Linux gunyah_wdt / gh_virt_wdt.ko):
// SMCCC vendor-hyp 0x86000005 control (2 = disable), 0x86000008 set time (bite: x1 0xffff, x2 ms; bark: x1 ms, x2 0xffff), 0x86000007 ping.
STATIC
UINTN
GhCall (IN UINTN Fn, IN UINTN A1, IN UINTN A2)
{
  ARM_SMC_ARGS Args;

  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = Fn;
  Args.Arg1 = A1;
  Args.Arg2 = A2;
  ArmCallSmc (&Args);
  return Args.Arg0;
}

STATIC
VOID
GunyahWdtOff (VOID)
{
  INTN Dis  = (INTN)GhCall (0x86000005, 2, 0);
  INTN Bite = (INTN)GhCall (0x86000008, 0xffff, 300000);
  INTN Bark = (INTN)GhCall (0x86000008, 300000, 0xffff);
  INTN Ping = (INTN)GhCall (0x86000007, 0, 0);

  Print (L"RuanTest: gunyah wdt disable=%d bite300s=%d bark300s=%d ping=%d\n", Dis, Bite, Bark, Ping);
}

// Qualcomm QCOM_USB_CONFIG_PROTOCOL as installed by ruan's UsbConfigDxe.efi (GUID e722b03f, template .data 0x131e8,
// Revision 0x00010005; StartController 0x1538 / StopController 0x1580 forward (Core, Mode)). Same method as uke's UkeGunyahWdtDxe.
typedef EFI_STATUS (EFIAPI *RUAN_USB_CTRL_FN)(VOID *This, UINT32 CoreNum, UINT32 ModeType);

typedef struct {
  UINT32              Revision;
  VOID                *Fn[9];  // GetCoreBaseAddr .. ExitUsbLibServices
  RUAN_USB_CTRL_FN    StartController;
  RUAN_USB_CTRL_FN    StopController;
} RUAN_USB_CONFIG;

STATIC_ASSERT (OFFSET_OF (RUAN_USB_CONFIG, StartController) == 0x50, "UsbConfig StartController offset");
STATIC_ASSERT (OFFSET_OF (RUAN_USB_CONFIG, StopController) == 0x58, "UsbConfig StopController offset");

// EFI_USB_PWR_CTRL_PROTOCOL as installed by ruan's UsbPwrCtrlDxe.efi (GUID e07df17e, .data 0x80e8, Revision 0x00010001 =
// QcomPkg EFIUsbPwrCtrl.h v1.1: 11 functions, no SetPortEn). windows/research/usb-vbus.md.
typedef struct {
  UINT32    NumOfPorts;
  UINT8     *PortIndexes;
} RUAN_USB_PWR_HWINFO;

typedef struct {
  UINT64        Revision;
  EFI_STATUS    (EFIAPI *GetHwInfo)(RUAN_USB_PWR_HWINFO *Info);
  EFI_STATUS    (EFIAPI *GetVbusDetectStatus)(UINT8 Port, BOOLEAN *On);
  EFI_STATUS    (EFIAPI *GetVbusSrcOkStatus)(UINT8 Port, BOOLEAN *On);
  VOID          *Fn[6];  // GetHsUsbChgPortType .. SetSourcePower
  EFI_STATUS    (EFIAPI *SetVbusSourceEn)(UINT8 Port, BOOLEAN On);
  VOID          *SetVconnEn;
} RUAN_USB_PWR_CTRL;

STATIC_ASSERT (OFFSET_OF (RUAN_USB_PWR_CTRL, SetVbusSourceEn) == 0x50, "UsbPwrCtrl SetVbusSourceEn offset");

// Turns on 5 V VBUS on Type-C port 0 before host mode. UsbConfigDxe does the same SetVbusSourceEn (0, TRUE) only on its own
// path (core field 0x80 == 5), and UsbPwrCtrlDxe answers "Success" without touching hardware for port backend types 1/3.
// Read-only status afterwards shows whether anything happened. Failures only print.
STATIC
VOID
UsbVbusOn (
  VOID
  )
{
  STATIC EFI_GUID      PwrGuid = { 0xe07df17e, 0xe79e, 0x4150, { 0x93, 0x78, 0x50, 0x62, 0x3a, 0x14, 0x99, 0x4a } };
  RUAN_USB_PWR_CTRL    *Pwr;
  RUAN_USB_PWR_HWINFO  Hw = { 0, NULL };
  BOOLEAN              Det = FALSE, SrcOk = FALSE;
  EFI_STATUS           S, SDet, SOk;

  if (EFI_ERROR (gBS->LocateProtocol (&PwrGuid, NULL, (VOID **)&Pwr))) {
    Print (L"RuanTest: usb vbus: no UsbPwrCtrl protocol, skipped\n");
    return;
  }

  S = Pwr->GetHwInfo (&Hw);
  Print (L"RuanTest: usb vbus: UsbPwrCtrl rev %lx hwinfo=%r ports=%u idx0=%u\n", Pwr->Revision, S, Hw.NumOfPorts,
         Hw.PortIndexes != NULL ? Hw.PortIndexes[0] : 0xFF);
  if (Pwr->Revision < 0x00010001) {
    return;  // older table layout, SetVbusSourceEn may sit elsewhere
  }

  S = Pwr->SetVbusSourceEn (0, TRUE);
  gBS->Stall (100000);
  SDet = Pwr->GetVbusDetectStatus (0, &Det);
  SOk  = Pwr->GetVbusSrcOkStatus (0, &SrcOk);
  Print (L"RuanTest: usb vbus: SetVbusSourceEn(0,1)=%r detect=%r/%u srcok=%r/%u\n", S, SDet, Det, SOk, SrcOk);
}

#define USB_HOST_MODE_XHCI  1
#define USB_DEVICE_MODE_SS  4
#define DWC3_GCTL           0x0A60C110  // dwc3@a600000 + 0xc110 (UsbConfigDxe uses the same 0xc110)
#define DWC3_GSTS           0x0A60C118  // offsets: Linux drivers/usb/dwc3/core.h
#define DWC3_GUSB2PHYCFG    0x0A60C200
#define DWC3_DCTL           0x0A60C704
#define XHCI_BASE           0x0A600000  // xHCI capability registers (CAPLENGTH in the low byte)
#define RD(a)               (*(volatile UINT32 *)(UINTN)(a))

// Every root port + the xHCI Supported Protocol caps (which ports are USB2/USB3). xHCI 1.1: HCSPARAMS1 0x04 (MaxPorts 31:24),
// HCCPARAMS1 0x10 (xECP 31:16, dwords), PORTSCn = op base + 0x400 + 0x10 * (n - 1). Reads only.
STATIC
VOID
UsbDiag (IN CONST CHAR16 *When)
{
  UINT32 CapLen = RD (XHCI_BASE) & 0xFF, MaxPorts = RD (XHCI_BASE + 0x04) >> 24, Ecp = (RD (XHCI_BASE + 0x10) >> 16) * 4, Phy, P;

  Phy = RD (DWC3_GUSB2PHYCFG);
  Print (L"RuanTest: usb diag %s: CAPLENGTH 0x%02x MaxPorts %u GUSB2PHYCFG %08x (SUSPHY %u) DCTL %08x GSTS %08x\n", When, CapLen,
         MaxPorts, Phy, (Phy >> 6) & 1, RD (DWC3_DCTL), RD (DWC3_GSTS));
  if (CapLen < 0x20 || CapLen > 0x80) {
    CapLen = 0x20;  // shortcut: a nonsense CAPLENGTH falls back to the dwc3 value 0x20
  }

  for (UINT32 n = 1; n <= MaxPorts && n <= 8; n++) {
    P = RD (XHCI_BASE + CapLen + 0x400 + 0x10 * (n - 1));
    Print (L"RuanTest: usb diag %s: PORTSC%u %08x (CCS %u PED %u PLS %u PP %u speed %u)\n", When, n, P, P & 1, (P >> 1) & 1,
           (P >> 5) & 0xF, (P >> 9) & 1, (P >> 10) & 0xF);
  }

  // Supported Protocol caps (ID 2): USB major rev, first port, port count. The cap list stays inside the 1 MiB dwc3 window.
  for (UINT32 i = 0; Ecp != 0 && Ecp < 0x10000 && i < 16; i++) {
    UINT32 D0 = RD (XHCI_BASE + Ecp);

    if ((D0 & 0xFF) == 2) {
      UINT32 D2 = RD (XHCI_BASE + Ecp + 8);
      Print (L"RuanTest: usb diag %s: protocol USB%u.%u ports %u-%u\n", When, D0 >> 24, (D0 >> 16) & 0xFF, D2 & 0xFF,
             (D2 & 0xFF) + ((D2 >> 8) & 0xFF) - 1);
    }

    Ecp = ((D0 >> 8) & 0xFF) ? Ecp + ((D0 >> 8) & 0xFF) * 4 : 0;
  }
}

// Host = TRUE: core 0 from device to xHCI host + GCTL PrtCapDir = host, for Windows' PNP0D10. FALSE: back to device mode.
// Any failure only prints: Windows still boots, just without USB host. Returns TRUE if a switch was attempted (undo it later).
STATIC
BOOLEAN
UsbHostSwitch (IN BOOLEAN Host)
{
  STATIC EFI_GUID  UsbConfigGuid = { 0xe722b03f, 0xb250, 0x42ce, { 0x8e, 0xbd, 0x5b, 0xd5, 0x18, 0x12, 0xd0, 0x37 } };
  RUAN_USB_CONFIG  *Cfg;
  EFI_STATUS       Stop, Start;
  UINT32           Before, After;
  EFI_TPL          Old;

  UsbInitOnce ();
  if (EFI_ERROR (gBS->LocateProtocol (&UsbConfigGuid, NULL, (VOID **)&Cfg)) || Cfg->Revision != 0x00010005 ||
      Cfg->StartController == NULL || Cfg->StopController == NULL) {
    Print (L"RuanTest: usb host: no UsbConfig protocol rev 0x10005, skipped\n");
    return FALSE;
  }

  if (Host) {
    UsbVbusOn ();
    PmicOtgOn ();  // after SetVbusSourceEn: PM7250B OTG registers over SPMI (read-only unless RUAN_OTG_WRITE)
  }

  Stop  = Cfg->StopController (Cfg, 0, Host ? USB_DEVICE_MODE_SS : USB_HOST_MODE_XHCI);
  Start = Cfg->StartController (Cfg, 0, Host ? USB_HOST_MODE_XHCI : USB_DEVICE_MODE_SS);
  Print (L"RuanTest: usb %s: stop=%r start=%r\n", Host ? L"host" : L"device", Stop, Start);
  if (!Host || EFI_ERROR (Start)) {
    return TRUE;  // touch the dwc3 registers only when StartController said the core is up (clocked)
  }

  // uefi-ctl.img hung in the 7 s hold after the diag, with boot-services timer callbacks live against the host-mode core.
  // At TPL_NOTIFY none of them (USB device stack, keypad) runs until bootmgfw starts. No ConnectController after the switch,
  // so no UEFI USB host driver is ever bound to the controller.
  Old    = gBS->RaiseTPL (TPL_NOTIFY);
  Before = *(volatile UINT32 *)DWC3_GCTL;
  if (Before != 0xFFFFFFFF) {
    *(volatile UINT32 *)DWC3_GCTL = (Before & ~(3U << 12)) | (1U << 12);
    __asm__ volatile ("dsb sy" ::: "memory");
  }

  After = *(volatile UINT32 *)DWC3_GCTL;
  Print (L"RuanTest: usb host: GCTL %08x -> %08x (PrtCapDir %u)\n", Before, After, (After >> 12) & 3);

  // Diagnostics (windows/research/usb-diagnosis.md): read-only, right after the switch and 3 s later (powered hub plugged in first).
  UsbDiag (L"t+0");
  gBS->Stall (3000000);
  UsbDiag (L"t+3s");
  gBS->Stall (3000000);  // camera: bootmgfw clears the panel, and host mode has no USB log
  Print (L"RuanTest: usb host: hold done\n");  // missing on the panel = hang in the switch/diag/hold
  gBS->RestoreTPL (Old);
  return TRUE;
}

#ifndef RUAN_TOUCH_PROBE
#define RUAN_TOUCH_PROBE  1
#endif

#if RUAN_TOUCH_PROBE
// Touch probe: NT36532 on QUP wrapper 1 SE3 (spi@a8c000, CS0). Enables the QUP clocks + pin mux and leaves them on for a
// PEP-less polled Windows driver, then reads the chip ID over GENI SPI (FIFO mode, polling). Register layout = Linux
// qcom-geni-se.h / spi-geni-qcom.c and the pipa nt36532spi.c driver; TLMM layout = msm pinctrl-parrot.h (REG_BASE 0x100000).
#define SE3          0x00A8C000UL
#define TLMM_CTL(n)  (0x0F100000UL + 0x1000UL * (n))
#define TLMM_IO(n)   (TLMM_CTL (n) + 4)
#define WR(a, v)     (*(volatile UINT32 *)(UINTN)(a) = (v))

#define GENI_FORCE_DEFAULT_REG   0x020
#define GENI_OUTPUT_CTRL         0x024
#define GENI_CGC_CTRL            0x028
#define GENI_STATUS              0x040
#define GENI_SER_M_CLK_CFG       0x048
#define GENI_SER_S_CLK_CFG       0x04C
#define GENI_IF_DISABLE_RO       0x064
#define GENI_FW_REVISION_RO      0x068
#define GENI_CLK_SEL             0x07C
#define SE_SPI_CPHA              0x224
#define SE_SPI_LOOPBACK          0x22C
#define SE_SPI_CPOL              0x230
#define SE_SPI_DEMUX_OUTPUT_INV  0x24C
#define SE_SPI_DEMUX_SEL         0x250
#define SE_GENI_BYTE_GRAN        0x254
#define SE_GENI_DMA_MODE_EN      0x258
#define SE_SPI_TRANS_CFG         0x25C
#define SE_GENI_TX_PACKING_CFG0  0x260
#define SE_GENI_TX_PACKING_CFG1  0x264
#define SE_SPI_WORD_LEN          0x268
#define SE_SPI_TX_TRANS_LEN      0x26C
#define SE_SPI_RX_TRANS_LEN      0x270
#define SE_SPI_PRE_POST_CMD_DLY  0x274
#define SE_GENI_RX_PACKING_CFG0  0x284
#define SE_GENI_RX_PACKING_CFG1  0x288
#define SE_GENI_M_CMD0           0x600
#define SE_GENI_M_CMD_CTRL_REG   0x604
#define SE_GENI_M_IRQ_STATUS     0x610
#define SE_GENI_M_IRQ_EN         0x614
#define SE_GENI_M_IRQ_CLEAR      0x618
#define SE_GENI_S_IRQ_CLEAR      0x648
#define SE_GENI_TX_FIFOn         0x700
#define SE_GENI_RX_FIFOn         0x780
#define SE_GENI_TX_FIFO_STATUS   0x800
#define SE_GENI_RX_FIFO_STATUS   0x804
#define SE_GENI_RX_WATERMARK_REG 0x810
#define SE_GENI_RX_RFR_WATERMARK_REG 0x814
#define SE_DMA_TX_IRQ_CLR        0xC44
#define SE_DMA_RX_IRQ_CLR        0xD44
#define SE_GSI_EVENT_EN          0xE18
#define SE_HW_PARAM_0            0xE24
#define SE_DMA_GENERAL_CFG       0xE30

#define M_CMD_DONE      BIT0
#define M_CMD_ERR_MASK  0x3EU          // overrun, illegal, failure, cancel, abort
#define M_RX_FIFO_WM    BIT26
#define M_RX_FIFO_LAST  BIT27
#define M_TX_FIFO_WM    BIT30
#define SPI_TX_ONLY     1U
#define SPI_FULL_DUPLEX 3U
#define XFER_SPINS      200000U        // x 1 us stall: ~0.2 s worst case per transfer

STATIC UINT32 mFifoDepth = 16;

STATIC
EFI_STATUS
GeniXfer (IN CONST UINT8 *Tx, OUT UINT8 *Rx OPTIONAL, IN UINT32 Len)
{
  UINT32 Words = (Len + 3) / 4, TxW = 0, Got = 0, St = 0;

  WR (SE3 + SE_GENI_M_IRQ_CLEAR, 0xFFFFFFFF);
  WR (SE3 + SE_SPI_TX_TRANS_LEN, Len);
  WR (SE3 + SE_SPI_RX_TRANS_LEN, Rx != NULL ? Len : 0);
  WR (SE3 + SE_GENI_M_CMD0, (Rx != NULL ? SPI_FULL_DUPLEX : SPI_TX_ONLY) << 27);
  for (UINT32 Spin = 0; Spin < XFER_SPINS; Spin++) {
    while (TxW < Words && (RD (SE3 + SE_GENI_TX_FIFO_STATUS) & 0x0FFFFFFF) < mFifoDepth - 1) {
      UINT32 W = 0;
      for (UINT32 b = 0; b < 4 && TxW * 4 + b < Len; b++) {
        W |= (UINT32)Tx[TxW * 4 + b] << (8 * b);
      }

      WR (SE3 + SE_GENI_TX_FIFOn, W);
      TxW++;
    }

    St = RD (SE3 + SE_GENI_M_IRQ_STATUS);
    if (Rx != NULL) {
      UINT32 Wc = RD (SE3 + SE_GENI_RX_FIFO_STATUS) & 0x01FFFFFF;
      for (UINT32 k = 0; k < Wc && k < 64; k++) {
        UINT32 W = RD (SE3 + SE_GENI_RX_FIFOn);
        for (UINT32 b = 0; b < 4 && Got < Len; b++, Got++) {
          Rx[Got] = (UINT8)(W >> (8 * b));
        }
      }

      if (St & (M_RX_FIFO_WM | M_RX_FIFO_LAST)) {
        WR (SE3 + SE_GENI_M_IRQ_CLEAR, St & (M_RX_FIFO_WM | M_RX_FIFO_LAST));
      }
    }

    if (St & M_TX_FIFO_WM) {
      WR (SE3 + SE_GENI_M_IRQ_CLEAR, M_TX_FIFO_WM);
    }

    if (St & M_CMD_ERR_MASK) {
      Print (L"touch: xfer error m_irq=%08x len=%u\n", St, Len);
      WR (SE3 + SE_GENI_M_IRQ_CLEAR, 0xFFFFFFFF);
      return EFI_DEVICE_ERROR;
    }

    if ((St & M_CMD_DONE) && TxW >= Words && (Rx == NULL || Got >= Len)) {
      WR (SE3 + SE_GENI_M_IRQ_CLEAR, 0xFFFFFFFF);
      return EFI_SUCCESS;
    }

    gBS->Stall (1);
  }

  Print (L"touch: xfer timeout len=%u txw=%u got=%u m_irq=%08x rxst=%08x txst=%08x status=%08x\n", Len, TxW, Got, St,
         RD (SE3 + SE_GENI_RX_FIFO_STATUS), RD (SE3 + SE_GENI_TX_FIFO_STATUS), RD (SE3 + GENI_STATUS));
  WR (SE3 + SE_GENI_M_CMD_CTRL_REG, BIT2);  // cancel
  gBS->Stall (100);
  WR (SE3 + SE_GENI_M_IRQ_CLEAR, 0xFFFFFFFF);
  return EFI_TIMEOUT;
}

// Novatek SPI (Linux nt36xxx_spi / pipa): page = 0xFF|W, addr[22:15], addr[14:7]; read = (addr & 0x7F), dummy, data...
STATIC
EFI_STATUS
NvtRead (IN UINT32 Addr, OUT UINT8 *Out, IN UINT32 N)
{
  UINT8      Page[3] = { 0xFF, (UINT8)(Addr >> 15), (UINT8)(Addr >> 7) };
  UINT8      Tx[16]  = { (UINT8)(Addr & 0x7F) }, Rx[16] = { 0 };
  EFI_STATUS Status;

  ASSERT (N + 2 <= sizeof (Tx));
  Status = GeniXfer (Page, NULL, sizeof (Page));
  if (!EFI_ERROR (Status)) {
    Status = GeniXfer (Tx, Rx, N + 2);
    CopyMem (Out, Rx + 2, N);
  }

  return Status;
}

STATIC
VOID
TouchProbe (VOID)
{
  STATIC CONST CHAR8 *Clocks[] = {
    "gcc_qupv3_wrap_1_m_ahb_clk", "gcc_qupv3_wrap_1_s_ahb_clk", "gcc_qupv3_wrap1_core_2x_clk",
    "gcc_qupv3_wrap1_core_clk", "gcc_qupv3_wrap1_s3_clk",  // s3 last: its Id is used for the rate below
  };
  EFI_CLOCK_PROTOCOL *Clk;
  UINTN               Id = 0;
  UINT32              Hz = 0, Fw, Proto, IfDis, Hw0, Div, Cfg[4], Idx = 7;
  UINT8               Chip[7] = { 0 };
  EFI_STATUS          Status;

  Print (L"touch: probe start (SE3 0x%x, NT36532 CS0)\n", SE3);

  // 1. clocks
  Status = gBS->LocateProtocol (&gEfiClockProtocolGuid, NULL, (VOID **)&Clk);
  if (EFI_ERROR (Status)) {
    Print (L"touch: no clock protocol: %r\n", Status);
    return;
  }

  Print (L"touch: clock protocol version 0x%Lx\n", Clk->Version);
  for (UINTN i = 0; i < ARRAY_SIZE (Clocks); i++) {
    Status = Clk->GetClockID (Clk, Clocks[i], &Id);
    if (!EFI_ERROR (Status)) {
      Status = Clk->EnableClock (Clk, Id);
    }

    Print (L"touch: clk %a id=%u enable=%r\n", Clocks[i], Id, Status);
    if (EFI_ERROR (Status)) {
      return;  // an unclocked SE register access would hang the bus
    }
  }

  Status = Clk->SetClockFreqHz (Clk, Id, 19200000, EFI_CLOCK_FREQUENCY_HZ_CLOSEST, &Hz);
  Print (L"touch: s3 set 19.2 MHz: %r result=%u\n", Status, Hz);
  Hz = 0;
  Status = Clk->GetClockFreqHz (Clk, Id, &Hz);
  Print (L"touch: s3 rate %r %u Hz\n", Status, Hz);

  // 2. pins: gpio10-13 = qup1_se3_l0..l3 (func 1), 6 mA (drv 2), no pull; gpio54 = GPIO input, pull-up
  for (UINT32 n = 10; n <= 13; n++) {
    UINT32 Old = RD (TLMM_CTL (n));
    WR (TLMM_CTL (n), (Old & ~0x3FFU) | (1U << 2) | (2U << 6));
    Print (L"touch: gpio%u ctl %08x -> %08x\n", n, Old, RD (TLMM_CTL (n)));
  }

  {
    UINT32 Old = RD (TLMM_CTL (54));
    WR (TLMM_CTL (54), (Old & ~(0xFU << 2 | BIT9 | 3U)) | 3U);
    Print (L"touch: gpio54 ctl %08x -> %08x in=%u\n", Old, RD (TLMM_CTL (54)), RD (TLMM_IO (54)) & 1);
  }

  // 3. SE firmware
  Fw    = RD (SE3 + GENI_FW_REVISION_RO);
  Proto = (Fw >> 8) & 0xFF;
  IfDis = RD (SE3 + GENI_IF_DISABLE_RO);
  Hw0   = RD (SE3 + SE_HW_PARAM_0);
  Print (L"touch: SE fw_rev=%08x proto=%u (1=SPI) if_disable=%08x hw_param0=%08x status=%08x m_clk=%08x clk_sel=%08x dma_mode=%08x\n",
         Fw, Proto, IfDis, Hw0, RD (SE3 + GENI_STATUS), RD (SE3 + GENI_SER_M_CLK_CFG), RD (SE3 + GENI_CLK_SEL),
         RD (SE3 + SE_GENI_DMA_MODE_EN));
  if (Proto != 1) {
    Print (L"touch: SE3 has no SPI firmware loaded, stop (firmware load not attempted)\n");
    return;
  }

  // TouchSeFifoEnable() faults on ruan (SE_FIFO_IF_DISABLE is protected): not called. Bit-bang/GPI below instead.
  if (IfDis & BIT0) {
    { UINT8 Id[7]; Print (L"touch: gpi/bitbang chip id -> %r\n", TouchGpiReadChipId (Id, sizeof Id)); }
    Print (L"touch: SE3 FIFO interface disabled (GSI-only), FIFO polling impossible, stop\n");
    return;
  }

  if (((Hw0 >> 16) & 0x3F) >= 4) {
    mFifoDepth = (Hw0 >> 16) & 0x3F;
  }

  // 4. GENI init (geni_se_io_init + FIFO mode + SPI mode 0 / 8-bit / CS0), same sequence as pipa GeniInit
  WR (SE3 + GENI_CGC_CTRL, RD (SE3 + GENI_CGC_CTRL) | 0x7F);
  WR (SE3 + SE_DMA_GENERAL_CFG, RD (SE3 + SE_DMA_GENERAL_CFG) | 0xF);
  WR (SE3 + GENI_OUTPUT_CTRL, 0x7F);
  WR (SE3 + GENI_FORCE_DEFAULT_REG, 1);
  WR (SE3 + SE_GENI_M_IRQ_CLEAR, 0xFFFFFFFF);
  WR (SE3 + SE_GENI_S_IRQ_CLEAR, 0xFFFFFFFF);
  WR (SE3 + SE_DMA_TX_IRQ_CLR, 0xFFFFFFFF);
  WR (SE3 + SE_DMA_RX_IRQ_CLR, 0xFFFFFFFF);
  WR (SE3 + SE_GENI_RX_WATERMARK_REG, 1);
  WR (SE3 + SE_GENI_RX_RFR_WATERMARK_REG, mFifoDepth - 2);
  WR (SE3 + SE_GSI_EVENT_EN, 0);
  WR (SE3 + SE_GENI_DMA_MODE_EN, RD (SE3 + SE_GENI_DMA_MODE_EN) & ~BIT0);
  // SE_IRQ_EN (the GIC line) is left alone: UEFI polls, it does not take SPI 388
  WR (SE3 + SE_GENI_M_IRQ_EN, RD (SE3 + SE_GENI_M_IRQ_EN) | M_CMD_DONE | M_CMD_ERR_MASK | M_RX_FIFO_WM | M_RX_FIFO_LAST | M_TX_FIFO_WM);
  WR (SE3 + SE_SPI_LOOPBACK, 0);
  WR (SE3 + SE_SPI_DEMUX_SEL, 0);
  WR (SE3 + SE_SPI_DEMUX_OUTPUT_INV, 0);
  WR (SE3 + SE_SPI_CPHA, 0);
  WR (SE3 + SE_SPI_CPOL, 0);
  WR (SE3 + SE_SPI_WORD_LEN, 8 - 4);
  WR (SE3 + SE_SPI_TRANS_CFG, RD (SE3 + SE_SPI_TRANS_CFG) & ~BIT1);  // CS held for the whole transfer
  WR (SE3 + SE_SPI_PRE_POST_CMD_DLY, 0);
  for (UINT32 i = 0; i < 4; i++) {  // geni_se_config_packing (bpw 8, 4 words, MSB first)
    Cfg[i] = (Idx << 5) | BIT4 | (7U << 1);
    Idx    = (i + 1) * 8 + 7;
  }

  Cfg[3] |= 1;
  WR (SE3 + SE_GENI_TX_PACKING_CFG0, Cfg[0] | (Cfg[1] << 10));
  WR (SE3 + SE_GENI_TX_PACKING_CFG1, Cfg[2] | (Cfg[3] << 10));
  WR (SE3 + SE_GENI_RX_PACKING_CFG0, Cfg[0] | (Cfg[1] << 10));
  WR (SE3 + SE_GENI_RX_PACKING_CFG1, Cfg[2] | (Cfg[3] << 10));
  WR (SE3 + SE_GENI_BYTE_GRAN, 0);
  // SCLK <= 9.6 MHz (DT spi-max-frequency); unknown/zero rate -> divider 2 as pipa (19.2 MHz XO / 2)
  Div = (Hz == 0) ? 2 : (Hz + 9600000 - 1) / 9600000;
  Div = (Div == 0) ? 1 : (Div > 0xFFF ? 0xFFF : Div);
  WR (SE3 + GENI_CLK_SEL, 0);
  WR (SE3 + GENI_SER_M_CLK_CFG, (Div << 4) | 1);
  WR (SE3 + GENI_SER_S_CLK_CFG, (Div << 4) | 1);
  Print (L"touch: GENI init done fifo_depth=%u div=%u (~%u Hz) m_clk=%08x word_len=%08x trans_cfg=%08x\n", mFifoDepth, Div,
         Hz / Div, RD (SE3 + GENI_SER_M_CLK_CFG), RD (SE3 + SE_SPI_WORD_LEN), RD (SE3 + SE_SPI_TRANS_CFG));

  // 5. NT36532 chip ID: 7 bytes at 0x1FB104 (pipa), bytes 3..5 = 32 65 03. No chip reset, no writes besides the page select.
  Status = NvtRead (0x1FB104, Chip, sizeof (Chip));
  Print (L"touch: chip id @1FB104 %r: %02x %02x %02x %02x %02x %02x %02x -> %s\n", Status, Chip[0], Chip[1], Chip[2], Chip[3],
         Chip[4], Chip[5], Chip[6],
         (!EFI_ERROR (Status) && Chip[3] == 0x32 && Chip[4] == 0x65 && Chip[5] == 0x03) ? L"NT36532 OK" : L"no match");
  Print (L"touch: probe end (clocks and pins left on)\n");
}
#endif

STATIC
VOID
RebootToFastboot (VOID)
{
  MarkBootloader ();
  Print (L"RuanTest: restarting\n");
  gBS->Stall (5000000);  // 5 s to read the last panel line (camera relay)
  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
}

STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL_SET_MODE mGopSetMode;

// Installed while the DPU scales: a later mode change (bootmgr) gets the 1:1 scanout back first, else the panel would show
// the new mode through the old crop.
STATIC
EFI_STATUS
EFIAPI
ScaledSetMode (IN EFI_GRAPHICS_OUTPUT_PROTOCOL *This, IN UINT32 ModeNumber)
{
  if (ModeNumber != This->Mode->Mode) {
    // DpuRestore (); uefi-wpss copy
  }

  return mGopSetMode (This, ModeNumber);
}

// display=<W>x<H>: pick the matching GOP mode (SimpleFbDxe: centred window, black border). Late, because the UEFI
// text console keeps its old geometry and any later lines are clipped to the window.
// scale=1: then let the DPU stretch that window to the whole panel (DpuScale.c); any surprise leaves the letterbox.
STATIC
VOID
SetDisplayMode (VOID)
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL         *Gop;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Info;
  UINTN                                 Size;

  if (mCfg.DisplayW == 0 || EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop))) {
    return;
  }

  for (UINT32 i = 0; i < Gop->Mode->MaxMode; i++) {
    if (EFI_ERROR (Gop->QueryMode (Gop, i, &Size, &Info))) {
      continue;
    }

    BOOLEAN Match = Info->HorizontalResolution == mCfg.DisplayW && Info->VerticalResolution == mCfg.DisplayH;

    FreePool (Info);
    if (Match) {
      EFI_STATUS Status = Gop->SetMode (Gop, i);

      Print (L"RuanTest: display %ux%u = GOP mode %u: %r\n", mCfg.DisplayW, mCfg.DisplayH, i, Status);
      if (!EFI_ERROR (Status) && mCfg.Scale) {
        Status = EFI_UNSUPPORTED;  // uefi-wpss copy: DpuScale (display agent WIP) left out
        Print (L"RuanTest: display scale %ux%u -> panel: %r%s\n", mCfg.DisplayW, mCfg.DisplayH, Status,
               EFI_ERROR (Status) ? L" (letterbox)" : L"");
        if (!EFI_ERROR (Status)) {
          mGopSetMode  = Gop->SetMode;
          Gop->SetMode = ScaledSetMode;
        }

        gBS->Stall (3000000);  // 3 s to read the result on the panel (camera): Windows clears it, and no USB log follows
      }

      return;
    }
  }

  Print (L"RuanTest: display %ux%u: no such GOP mode (%u modes), staying native\n", mCfg.DisplayW, mCfg.DisplayH, Gop->Mode->MaxMode);
}

// PC link entry only: KDNET over USB-EEM needs a DBG2 entry for the dwc3 (research/usb-pc-link.md 5, busparams:1 = entry 1).
// Installed at run time so the host entry boots without it (with DBG2 the debugger would own USB0 for the whole boot).
STATIC
VOID
InstallPcLinkDbg2 (VOID)
{
  EFI_ACPI_TABLE_PROTOCOL  *Acpi;
  UINTN                    Key;
  EFI_STATUS               S;

  S = gBS->LocateProtocol (&gEfiAcpiTableProtocolGuid, NULL, (VOID **)&Acpi);
  if (!EFI_ERROR (S)) {
    S = Acpi->InstallAcpiTable (Acpi, (VOID *)mRuanDbg2, sizeof (mRuanDbg2), &Key);
  }

  Print (L"RuanTest: pc link: DBG2 (USB0 KDNET-EEM, %u bytes) %r\n", (UINT32)sizeof (mRuanDbg2), S);
}

// Right before StartImage of a Windows loader. Once winload exits boot services nothing here runs any more, so the PMIC mark
// (fastboot_on_reset=1) is what sends a later bugcheck/watchdog reset to fastboot. Returns TRUE if USB was switched to host.
STATIC
BOOLEAN
PrepareWindows (VOID)
{
  BOOLEAN HostOn = FALSE;

  if (mCfg.FastbootOnReset) {
    MarkBootloader ();
  } else {
    Print (L"RuanTest: no bootloader mark (fastboot_on_reset=0): a reset boots normally\n");
  }

  GunyahWdtOff ();
  SetDisplayMode ();  // before the host switch: that stays the last step (uefi-ctl2 fix)
  if (mUsbHost) {
    HostOn = UsbHostSwitch (TRUE);  // last step before StartImage, as in uefi-usb.img (which booted)
  }

  return HostOn;
}

// Mount the pushed GPT/FAT image and start its \EFI\BOOT\BOOTAA64.EFI
STATIC
VOID
BootPushed (IN EFI_HANDLE ImageHandle)
{
  struct {
    VENDOR_DEVICE_PATH       Ven;
    EFI_DEVICE_PATH_PROTOCOL End;
  }                          *Path;
  EFI_HANDLE                  Disk = NULL, Boot = NULL;
  EFI_HANDLE                 *Fs;
  UINTN                       FsCount;
  EFI_DEVICE_PATH_PROTOCOL   *FilePath;
  EFI_STATUS                  Status;
  BOOLEAN                     HostOn;

  Path = AllocateZeroPool (sizeof (*Path));
  Path->Ven.Header.Type    = HARDWARE_DEVICE_PATH;
  Path->Ven.Header.SubType = HW_VENDOR_DP;
  SetDevicePathNodeLength (&Path->Ven.Header, sizeof (VENDOR_DEVICE_PATH));
  CopyGuid (&Path->Ven.Guid, &mRamDiskPath);
  SetDevicePathEndNode (&Path->End);

  RamDiskInit (&mBootDisk, mPush, mPushSize, FALSE);
  Status = gBS->InstallMultipleProtocolInterfaces (&Disk, &gEfiBlockIoProtocolGuid, &mBootDisk.BlkIo,
                                                   &gEfiDevicePathProtocolGuid, Path, NULL);
  if (EFI_ERROR (Status)) {
    Print (L"RuanTest: install RAM disk failed: %r\n", Status);
    return;
  }

  gBS->ConnectController (Disk, NULL, NULL, TRUE);

  // Find the file system that sits on our RAM disk (its device path starts with our vendor node)
  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &FsCount, &Fs);
  for (UINTN i = 0; !EFI_ERROR (Status) && i < FsCount; i++) {
    EFI_DEVICE_PATH_PROTOCOL *P = DevicePathFromHandle (Fs[i]);
    if (P != NULL && CompareMem (P, Path, sizeof (VENDOR_DEVICE_PATH)) == 0) {
      Boot = Fs[i];
      break;
    }
  }

  if (Boot == NULL) {
    Print (L"RuanTest: no FAT file system on the pushed image (%r)\n", Status);
    return;
  }

  FilePath = FileDevicePath (Boot, L"\\EFI\\BOOT\\BOOTAA64.EFI");
  Status   = gBS->LoadImage (FALSE, ImageHandle, FilePath, NULL, 0, &Disk);
  if (EFI_ERROR (Status)) {
    Print (L"RuanTest: LoadImage BOOTAA64.EFI failed: %r\n", Status);
    return;
  }

  HostOn = PrepareWindows ();
  Print (L"RuanTest: starting BOOTAA64.EFI from the %Lu-byte RAM image\n", mPushSize);
  Status = gBS->StartImage (Disk, NULL, NULL);
  Print (L"RuanTest: BOOTAA64.EFI returned %r\n", Status);
  if (HostOn) {
    UsbHostSwitch (FALSE);  // device mode again for the log window
  }
}

// The Windows ESP on UFS (LU0 entry 22 "esp", 2026-12-03), found by our partition GUID; NULL if not mounted
STATIC
EFI_HANDLE
FindEsp (VOID)
{
  STATIC EFI_GUID             EspGuid = { 0xBA4E4483, 0x4AB9, 0x4A8B, { 0xAB, 0x1B, 0xAA, 0xEE, 0xA6, 0x88, 0xEE, 0x9C } };
  EFI_HANDLE                 *Fs, Esp = NULL;
  UINTN                       Count;

  gBS->ConnectController (NULL, NULL, NULL, TRUE);  // harmless if already connected; makes UFS partitions + FAT appear
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &Count, &Fs))) {
    return NULL;
  }

  for (UINTN i = 0; Esp == NULL && i < Count; i++) {
    for (EFI_DEVICE_PATH_PROTOCOL *N = DevicePathFromHandle (Fs[i]); N != NULL && !IsDevicePathEnd (N); N = NextDevicePathNode (N)) {
      if (DevicePathType (N) == MEDIA_DEVICE_PATH && DevicePathSubType (N) == MEDIA_HARDDRIVE_DP &&
          ((HARDDRIVE_DEVICE_PATH *)N)->SignatureType == SIGNATURE_TYPE_GUID &&
          CompareGuid ((EFI_GUID *)((HARDDRIVE_DEVICE_PATH *)N)->Signature, &EspGuid)) {
        Esp = Fs[i];
        break;
      }
    }
  }

  FreePool (Fs);
  return Esp;
}

// Windows installed on UFS: start bootmgfw.efi from the ESP
STATIC
VOID
BootEsp (IN EFI_HANDLE ImageHandle)
{
  EFI_HANDLE                  Boot = FindEsp (), Img = NULL;
  EFI_STATUS                  Status;
  BOOLEAN                     HostOn;

  if (Boot == NULL) {
    Print (L"RuanTest: no ESP with our GUID on UFS\n");
    return;
  }

  Status = gBS->LoadImage (FALSE, ImageHandle, FileDevicePath (Boot, L"\\EFI\\Microsoft\\Boot\\bootmgfw.efi"), NULL, 0, &Img);
  if (EFI_ERROR (Status)) {
    Print (L"RuanTest: LoadImage bootmgfw.efi failed: %r\n", Status);
    return;
  }

  HostOn = PrepareWindows ();
  Print (L"RuanTest: starting Windows from UFS\n");
  Status = gBS->StartImage (Img, NULL, NULL);
  Print (L"RuanTest: bootmgfw.efi returned %r\n", Status);
  if (HostOn) {
    UsbHostSwitch (FALSE);  // device mode again for the log window
  }
}

// \ruan\ruan.cfg from the ESP, opened read-only (FAT writes nothing back for a file that was only read). Missing = defaults.
STATIC
VOID
LoadCfg (VOID)
{
  STATIC CHAR8                     Buf[4096];  // shortcut: longer files are cut at 4 KiB, plenty for 5 keys
  EFI_HANDLE                       Esp = FindEsp ();
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Sfs;
  EFI_FILE_PROTOCOL               *Root, *File;
  UINTN                            Len    = sizeof (Buf);
  EFI_STATUS                       Status = EFI_NOT_FOUND;
  INTN                             Bad    = 0;

  if (Esp != NULL && !EFI_ERROR (gBS->HandleProtocol (Esp, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Sfs)) &&
      !EFI_ERROR (Sfs->OpenVolume (Sfs, &Root))) {
    Status = Root->Open (Root, &File, L"\\ruan\\ruan.cfg", EFI_FILE_MODE_READ, 0);
    if (!EFI_ERROR (Status)) {
      Status = File->Read (File, &Len, Buf);
      File->Close (File);
    }

    Root->Close (Root);
  }

  if (Esp == NULL) {
    Print (L"RuanTest: cfg: no ESP with our GUID mounted, defaults\n");
  } else if (!EFI_ERROR (Status)) {
    Bad = CfgParse (Buf, Len, &mCfg);
  }

  mCfg.UsbHost = FALSE;  // user 2026-12-04: one USB cable to the PC only -> "USB debug: PC link" (KDNET-EEM) is the default entry
  Print (L"RuanTest: cfg %s%r, %d bad line(s): usb=%s menu_timeout=%u pc_window=%u touch_probe=%u fastboot_on_reset=%u display=%ux%u scale=%u\n",
         Bad < 0 ? L"UTF-16 file ignored (save as UTF-8/ANSI), " : L"", Status, Bad < 0 ? 0 : Bad, mCfg.UsbHost ? L"host" : L"device",
         mCfg.MenuTimeout, mCfg.PcWindow, (UINT32)mCfg.TouchProbe, (UINT32)mCfg.FastbootOnReset, mCfg.DisplayW, mCfg.DisplayH,
         (UINT32)mCfg.Scale);
}

// ---- Ruan Control boot menu ----
enum { MENU_WIN_HOST, MENU_WIN_DEBUG, MENU_PC_LINK, MENU_FASTBOOT, MENU_COUNT };

STATIC CONST CHAR16 *mMenu[MENU_COUNT] = {
  L"Windows (USB host: keyboard/Ethernet)",
  L"Windows (USB debug: PC link)",
  L"PC link only (logs/push, no boot)",
  L"Restart to fastboot",
};

#define MENU_COLS  46  // widest line (footer/entries + marker) in glyphs

// One line of text with the system font, each glyph pixel drawn as an S x S block (GraphicsConsole glyphs are a fixed 8x19)
STATIC
VOID
DrawBig (IN EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop, IN EFI_HII_FONT_PROTOCOL *Font, IN UINTN Y, IN UINTN S, IN CONST CHAR16 *Text,
         IN BOOLEAN Selected)
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Fg = { 0xFF, 0xFF, 0xFF, 0 }, Bg = { 0, 0, 0, 0 }, *Line;
  EFI_IMAGE_OUTPUT              *Space = NULL, *G;
  UINTN                          W = Gop->Mode->Info->HorizontalResolution, H = EFI_GLYPH_HEIGHT * S, X = EFI_GLYPH_WIDTH * S;

  if (Selected) {
    Bg.Blue = 0xB0;
    Bg.Green = 0x60;  // blue bar
  }

  if (Y + H > Gop->Mode->Info->VerticalResolution || (Line = AllocatePool (W * H * sizeof (*Line))) == NULL) {
    return;
  }

  for (UINTN i = 0; i < W * H; i++) {
    Line[i] = Bg;
  }

  // the space glyph's pixel = the font's background colour; anything else is ink
  if (!EFI_ERROR (Font->GetGlyph (Font, L' ', NULL, &Space, NULL)) && Space != NULL && Space->Width * Space->Height > 0) {
    for (CONST CHAR16 *C = Text; *C != 0; C++) {
      G = NULL;
      Font->GetGlyph (Font, *C, NULL, &G, NULL);  // unknown glyphs come back as a placeholder image with a warning
      if (G == NULL) {
        continue;
      }

      for (UINTN gy = 0; gy < G->Height && gy < EFI_GLYPH_HEIGHT; gy++) {
        for (UINTN gx = 0; gx < G->Width; gx++) {
          if (CompareMem (&G->Image.Bitmap[gy * G->Width + gx], Space->Image.Bitmap, 3) == 0) {
            continue;
          }

          for (UINTN dy = 0; dy < S; dy++) {
            for (UINTN dx = 0; dx < S && X + gx * S + dx < W; dx++) {
              Line[(gy * S + dy) * W + X + gx * S + dx] = Fg;
            }
          }
        }
      }

      X += G->Width * S;
      if (G->Image.Bitmap != NULL) {
        FreePool (G->Image.Bitmap);
      }

      FreePool (G);
    }
  }

  Gop->Blt (Gop, Line, EfiBltBufferToVideo, 0, 0, 0, Y, W, H, 0);
  if (Space != NULL) {
    if (Space->Image.Bitmap != NULL) {
      FreePool (Space->Image.Bitmap);
    }

    FreePool (Space);
  }

  FreePool (Line);
}

// Next key from any text input: the ConSplitter and the keypad handle itself, in case ConIn was never wired to it
STATIC
BOOLEAN
ReadAnyKey (IN EFI_HANDLE *In, IN UINTN InCount, OUT EFI_INPUT_KEY *Key)
{
  EFI_SIMPLE_TEXT_INPUT_PROTOCOL *Ti;

  for (UINTN i = 0; i < InCount; i++) {
    if (!EFI_ERROR (gBS->HandleProtocol (In[i], &gEfiSimpleTextInProtocolGuid, (VOID **)&Ti)) &&
        !EFI_ERROR (Ti->ReadKeyStroke (Ti, Key))) {
      return TRUE;
    }
  }

  return gST->ConIn != NULL && !EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, Key));
}

// Volume Up/Down move, Power (or any other key) selects; no key for menu_timeout s = Default. Any key stops the countdown.
STATIC
UINTN
RunMenu (IN UINTN Default)
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop  = NULL;
  EFI_HII_FONT_PROTOCOL        *Font = NULL;
  EFI_HANDLE                   *In   = NULL;
  EFI_INPUT_KEY                 Key;
  CHAR16                        Text[64];
  UINTN                         Sel = Default, Ticks = mCfg.MenuTimeout * 100, InCount = 0, Cols, Rows, Best = 0, Size = 0, S = 0, Y0 = 0;
  BOOLEAN                       Timed = TRUE, Redraw = TRUE;

  if (mCfg.MenuTimeout == 0) {
    Print (L"RuanTest: menu_timeout=0, no menu: %s\n", mMenu[Default]);
    return Default;
  }

  // largest text mode = full-screen text area, so the small log lines stay at the top, clear of the big menu below
  for (UINTN m = 0; m < (UINTN)gST->ConOut->Mode->MaxMode; m++) {
    if (!EFI_ERROR (gST->ConOut->QueryMode (gST->ConOut, m, &Cols, &Rows)) && Cols * Rows > Size) {
      Size = Cols * Rows;
      Best = m;
    }
  }

  gST->ConOut->SetMode (gST->ConOut, Best);
  gST->ConOut->ClearScreen (gST->ConOut);
  if ((!EFI_ERROR (gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID **)&Gop)) ||
       !EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop))) &&
      !EFI_ERROR (gBS->LocateProtocol (&gEfiHiiFontProtocolGuid, NULL, (VOID **)&Font))) {
    S  = MIN (Gop->Mode->Info->HorizontalResolution / ((MENU_COLS + 2) * EFI_GLYPH_WIDTH),
              Gop->Mode->Info->VerticalResolution / (16 * EFI_GLYPH_HEIGHT));
    S  = MAX (1, MIN (S, 8));
    Y0 = MAX (Gop->Mode->Info->VerticalResolution / 4, 16 * EFI_GLYPH_HEIGHT);
  }

  Print (L"Ruan Control (text mode %u, big text x%u): Vol+/Vol- move, Power selects, default in %u s\n", Best, S, mCfg.MenuTimeout);
  for (UINTN i = 0; i < MENU_COUNT; i++) {
    Print (L"  %u. %s%s\n", i + 1, mMenu[i], i == Default ? L"  (default)" : L"");
  }

  gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleTextInProtocolGuid, NULL, &InCount, &In);
  for (UINTN n = 0; n < 64 && ReadAnyKey (In, InCount, &Key); n++) {
    // drop presses left over from entering fastboot
  }

  for (;;) {
    if (S != 0 && (Redraw || (Timed && Ticks % 100 == 0))) {
      if (Redraw) {
        DrawBig (Gop, Font, Y0, S, L"Ruan Control", FALSE);
        for (UINTN i = 0; i < MENU_COUNT; i++) {
          UnicodeSPrint (Text, sizeof (Text), L"%s %s", i == Sel ? L">" : L" ", mMenu[i]);
          DrawBig (Gop, Font, Y0 + (i + 2) * EFI_GLYPH_HEIGHT * S * 5 / 4, S, Text, i == Sel);
        }
      }

      if (Timed) {
        UnicodeSPrint (Text, sizeof (Text), L"Vol+/Vol-: move  Power: select  (%u s)", (UINT32)((Ticks + 99) / 100));
      } else {
        UnicodeSPrint (Text, sizeof (Text), L"Vol+/Vol-: move  Power: select       ");
      }

      DrawBig (Gop, Font, Y0 + (MENU_COUNT + 3) * EFI_GLYPH_HEIGHT * S * 5 / 4, S, Text, FALSE);
      Redraw = FALSE;
    }

    if (!ReadAnyKey (In, InCount, &Key)) {
      gBS->Stall (10000);
      if (Timed && Ticks-- == 0) {
        Print (L"menu: timeout\n");
        break;
      }

      continue;
    }

    if (Key.ScanCode == SCAN_NULL && Key.UnicodeChar == 0) {
      continue;
    }

    // every key is logged: the first run shows what the Qualcomm keypad sends for Power (expected SCAN_SUSPEND 0x102)
    Print (L"menu: key scan=0x%x char=0x%x\n", Key.ScanCode, Key.UnicodeChar);
    Timed  = FALSE;
    Redraw = TRUE;
    if (Key.ScanCode == SCAN_UP) {
      Sel = (Sel + MENU_COUNT - 1) % MENU_COUNT;
    } else if (Key.ScanCode == SCAN_DOWN) {
      Sel = (Sel + 1) % MENU_COUNT;
    } else {
      break;  // Power (SCAN_SUSPEND / CR); the keypad has no other keys, so anything else selects too
    }
  }

  if (In != NULL) {
    FreePool (In);
  }

  Print (L"menu: %u. %s\n", Sel + 1, mMenu[Sel]);
  return Sel;
}

EFI_STATUS
EFIAPI
RuanTestEntry (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_LOADED_IMAGE_PROTOCOL *Self;
  EFI_PHYSICAL_ADDRESS       PushAddr;
  UINTN                      Choice;

  // BDS arms a 5 min watchdog per boot option; a watchdog reset would boot Android instead of fastboot
  gBS->SetWatchdogTimer (0, 0, 0, NULL);

  mDiskSize = BLOCK_SIZE + LOG_CAP + 1600 * 2560 * 4 + BLOCK_SIZE;
  mDisk     = AllocateZeroPool (mDiskSize);
  if (mDisk == NULL || EFI_ERROR (gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Self))) {
    Print (L"RuanTest: setup failed\n");
    RebootToFastboot ();
  }

  mLog              = (CHAR8 *)mDisk + BLOCK_SIZE;
  mOrigOutputString = gST->ConOut->OutputString;
  gST->ConOut->OutputString = HookOutputString;

  for (UINTN i = 0; i < ARRAY_SIZE (mCommands); i++) {
    RunShell (ImageHandle, Self, mCommands[i]);
  }

#if RUAN_DPU_DUMP
  // DpuDump (); uefi-wpss copy
  RamDiskInit (&mLogDisk, mDisk, mDiskSize, TRUE);
  SealLog ();
  ServeUsb (FALSE, LOG_WINDOW_S);
  RebootToFastboot ();
#endif

  LoadCfg ();
#if RUAN_TOUCH_PROBE
#ifndef RUAN_TOUCH_FORCE
#define RUAN_TOUCH_FORCE  0  // 1 = run the touch probe even without touch_probe=1 in ruan.cfg (test builds)
#endif
  if (mCfg.TouchProbe || RUAN_TOUCH_FORCE) {
    TouchProbe ();
  }
#endif

  if (!EFI_ERROR (gBS->AllocatePages (AllocateAnyPages, EfiBootServicesData, EFI_SIZE_TO_PAGES (PUSH_CAP), &PushAddr))) {
    mPush = (UINT8 *)(UINTN)PushAddr;
    ZeroMem (mPush + PUSH_CAP - BLOCK_SIZE, BLOCK_SIZE);
    RamDiskInit (&mPushDisk, mPush, PUSH_CAP, FALSE);
  } else {
    Print (L"RuanTest: no RAM for the push disk, log only\n");
  }

  GunyahWdtOff ();  // early too, so the SMC results land in the first USB log
  FindUfs ();
  RamDiskInit (&mLogDisk, mDisk, mDiskSize, TRUE);
#if RUAN_WIFI_WPSS == 1
  // E1: no menu, no Windows. The bootloader mark first, so a SoC reset during PAS also lands in fastboot.
  MarkBootloader ();
  WifiWpssRun ();
  SealLog ();
  ServeUsb (FALSE, LOG_WINDOW_S);
  RebootToFastboot ();
#endif
  Choice   = RunMenu (mCfg.UsbHost ? MENU_WIN_HOST : MENU_WIN_DEBUG);
  mUsbHost = (Choice == MENU_WIN_HOST);
  if (Choice == MENU_FASTBOOT) {
    RebootToFastboot ();
  }
#if RUAN_WIFI_WPSS == 2
  if ((Choice == MENU_WIN_HOST) || (Choice == MENU_WIN_DEBUG)) {
    WifiWpssRun ();  // E2a: WPSS left running into Windows (no Wi-Fi drivers installed yet); result also lands in the RAM log
    WifiSmmuBypass ();  // qcwlan enableSMMU=0 sends physical DMA addresses: WLAN streams 0x1C00/0x1C01 to a bypass bank (wifi-reference-diff row 14)
#if RUAN_ADSP_BOOT == 2
    // ADSP stage 1 (research/adsp-stage1.md): PAS 1 via the raw-SMC WPSS path after the WPSS; any failure is only logged and Windows boots on
    Print (L"adsp: stage1 start (after wpss)\n");
    Print (L"adsp: stage1 AdspBootRun = %a\n", AdspBootRun () ? "loaded" : "FAILED, booting Windows anyway");
    AdspSmmuBypass ();
#endif
  }
#endif

  if (Choice == MENU_WIN_DEBUG) {
    InstallPcLinkDbg2 ();
  }

  // PC link before Windows only if pc_window > 0; "PC link only" always gets one
  if (Choice == MENU_PC_LINK || mCfg.PcWindow > 0) {
    Print (L"RuanTest: commands done, log %u bytes\n", (UINT32)mLogLen);
    SealLog ();
    ServeUsb (mPush != NULL, mCfg.PcWindow > 0 ? mCfg.PcWindow : USB_WINDOW_S);
  }

  // a pushed image boots from any entry; the UFS Windows only from a Windows entry
  if (mPushSize != 0 || (Choice != MENU_PC_LINK && !mFastbootOnly)) {
    if (mPushSize != 0) {
      BootPushed (ImageHandle);
    } else {
      BootEsp (ImageHandle);
    }

    SealLog ();
    ServeUsb (FALSE, LOG_WINDOW_S);
  }

  RebootToFastboot ();
  return EFI_SUCCESS;
}
