#include <Guid/FileInfo.h>
#include <Guid/GlobalVariable.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/ScsiPassThruExt.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/UfsDeviceConfig.h>
#include <Protocol/UfsHostController.h>
#include "ShengBootGuard.h"
#define SHARKY_UEFI_TYPES 1
#include "SharkyBootMenu.h"
#include "SharkyBootConfig.h"
#include "SharkySlotCore.h"
#if defined(__has_include)
#if __has_include("ShengTouchUefi.h")
#include "ShengTouchUefi.h"
#else
#include "../../../../../../winuefi/Include/ShengTouchUefi.h"
#endif
#else
#include "ShengTouchUefi.h"
#endif

/* 4-arg ARM SMCCC 1.1 SMC helper for Qualcomm SCM (SDI disable + TCSR dload clear) */
STATIC UINT64 __attribute__((noinline))
ShengSmcCall4 (
  IN  UINT64  Fid,
  IN  UINT64  Arg1,
  IN  UINT64  Arg2,
  IN  UINT64  Arg3,
  OUT UINT64 *OutR1 OPTIONAL
  )
{
  register UINT64 X0 __asm__("x0") = Fid;
  register UINT64 X1 __asm__("x1") = Arg1;
  register UINT64 X2 __asm__("x2") = Arg2;
  register UINT64 X3 __asm__("x3") = Arg3;
  register UINT64 X4 __asm__("x4") = 0;
  register UINT64 X5 __asm__("x5") = 0;
  register UINT64 X6 __asm__("x6") = 0;
  register UINT64 X7 __asm__("x7") = 0;
  __asm__ volatile (
    "dsb sy\n\tsmc #0"
    : "+r"(X0), "+r"(X1), "+r"(X2), "+r"(X3), "+r"(X4), "+r"(X5), "+r"(X6), "+r"(X7)
    :
    : "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory"
    );
  if (OutR1 != NULL) {
    *OutR1 = X1;
  }
  return X0;
}

/* Disable Qualcomm SM8550 SDI (System Debug Image) & clear TCSR_BOOT_MISC_DETECT (0x01FD9000)
 * download cookie before issuing a warm/watchdog reset.
 * Matches mainline Linux drivers/firmware/qcom/qcom_scm.c + sm8550.dtsi (&tcsr 0x19000 = 0x01FD9000):
 * without disabling SDI, warm reset / WDT reset on HyperOS 3 traps in SDI/ramdump black-screen hang! */
STATIC VOID
ShengClearDloadAndSdi (VOID)
{
  UINT64 R1_64 = 0, R1_32 = 0, R1 = 0;
  /* QCOM_SCM_SVC_INFO (0x06), QCOM_SCM_INFO_IS_CALL_AVAIL (0x01) -> 0x0601 */
  UINT64 R0_64 = ShengSmcCall4 (0xC2000601ULL, 1ULL, 0x02000601ULL, 0ULL, &R1_64);
  UINT64 R0_32 = ShengSmcCall4 (0x82000601ULL, 1ULL, 0x02000601ULL, 0ULL, &R1_32);
  UINT64 ScmBase;
  if (R0_64 == 0ULL && R1_64 == 1ULL) {
    ScmBase = 0xC2000000ULL;
  } else if (R0_32 == 0ULL && R1_32 == 1ULL) {
    ScmBase = 0x82000000ULL;
  } else {
    ScmBase = 0xC2000000ULL;
  }

  /* 1. QCOM_SCM_SVC_BOOT (0x01) | QCOM_SCM_BOOT_SDI_CONFIG (0x09): disable_wdog_debug=1, disable_sdi=0 */
  (VOID)ShengSmcCall4 (ScmBase | 0x0109ULL, 2ULL, 1ULL, 0ULL, &R1);
  /* 2. QCOM_SCM_SVC_IO (0x05) | QCOM_SCM_IO_WRITE (0x02): clear SM8550 TCSR_BOOT_MISC_DETECT (0x01FD9000) */
  (VOID)ShengSmcCall4 (ScmBase | 0x0502ULL, 2ULL, 0x01FD9000ULL, 0ULL, &R1);
  /* 3. Legacy QCOM_SCM_BOOT_SET_DLOAD_MODE (0x10): args[0]=0x10, args[1]=0 */
  (VOID)ShengSmcCall4 (ScmBase | 0x0110ULL, 2ULL, 0x10ULL, 0ULL, &R1);
}

/* Write standard Android Bootloader Control Block (BCB) to LUN 0 misc (LBA 1024).
 * Command goes into offset 0..31; optional StatusTag goes into offset 32..63.
 * Works safely on HyperOS 1, 2, and 3 without touching PMIC SDAM (which triggers
 * 9008 EDL on HyperOS 3 if written with 0x04). */
STATIC EFI_STATUS
ShengWriteMiscBcbEx (IN CONST CHAR8 *Command, IN CONST CHAR8 *StatusTag)
{
  EFI_STATUS  Status;
  UINTN       HandleCount = 0;
  EFI_HANDLE  *Handles = NULL;

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &HandleCount, &Handles);
  if (EFI_ERROR (Status) || Handles == NULL) {
    return Status;
  }

  EFI_STATUS WriteStatus = EFI_NOT_FOUND;
  for (UINTN I = 0; I < HandleCount; I++) {
    EFI_BLOCK_IO_PROTOCOL *BlkIo = NULL;
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo)) ||
        BlkIo == NULL || BlkIo->Media == NULL || !BlkIo->Media->MediaPresent) {
      continue;
    }
    /* LUN 0 whole-disk handle: raw disk (not logical partition), 4096B blocks, >40 GiB */
    if (!BlkIo->Media->LogicalPartition &&
        BlkIo->Media->BlockSize == 4096 &&
        BlkIo->Media->LastBlock > 10000000ULL) {
      UINT8 *Buf = AllocateZeroPool (4096);
      if (Buf != NULL) {
        if (Command != NULL) {
          UINTN CmdLen = AsciiStrLen (Command);
          if (CmdLen > 31) CmdLen = 31;
          CopyMem (Buf, Command, CmdLen);
        }
        if (StatusTag != NULL) {
          UINTN StLen = AsciiStrLen (StatusTag);
          if (StLen > 31) StLen = 31;
          CopyMem (Buf + 32, StatusTag, StLen);
        }
        WriteStatus = BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, 1024ULL, 4096, Buf);
        if (!EFI_ERROR (WriteStatus)) {
          BlkIo->FlushBlocks (BlkIo);
        }
        FreePool (Buf);
      }
      break;
    }
  }
  FreePool (Handles);
  return WriteStatus;
}

/* Write 2-block (8192B) misc BCB to LUN 0 misc (LBA 1024 + LBA 1025), preserving LBA 1026 (SHENG_VER:). */
STATIC EFI_STATUS
ShengWriteMiscBcb2Blocks (IN CONST CHAR8 *Command, IN CONST CHAR8 *StatusTag, IN CONST CHAR8 *Lba1Tag)
{
  EFI_STATUS  Status;
  UINTN       HandleCount = 0;
  EFI_HANDLE  *Handles = NULL;

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &HandleCount, &Handles);
  if (EFI_ERROR (Status) || Handles == NULL) {
    return Status;
  }

  EFI_STATUS WriteStatus = EFI_NOT_FOUND;
  for (UINTN I = 0; I < HandleCount; I++) {
    EFI_BLOCK_IO_PROTOCOL *BlkIo = NULL;
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo)) ||
        BlkIo == NULL || BlkIo->Media == NULL || !BlkIo->Media->MediaPresent) {
      continue;
    }
    if (!BlkIo->Media->LogicalPartition &&
        BlkIo->Media->BlockSize == 4096 &&
        BlkIo->Media->LastBlock > 10000000ULL) {
      UINT8 *Buf = AllocateZeroPool (8192);
      if (Buf != NULL) {
        if (Command != NULL) {
          UINTN CmdLen = AsciiStrLen (Command);
          if (CmdLen > 31) CmdLen = 31;
          CopyMem (Buf, Command, CmdLen);
        }
        if (StatusTag != NULL) {
          UINTN StLen = AsciiStrLen (StatusTag);
          if (StLen > 31) StLen = 31;
          CopyMem (Buf + 32, StatusTag, StLen);
        }
        if (Lba1Tag != NULL && Lba1Tag[0] != '\0') {
          UINTN TagLen = AsciiStrLen (Lba1Tag);
          if (TagLen > 31) TagLen = 31;
          CopyMem (Buf + 4096, Lba1Tag, TagLen);
        }
        WriteStatus = BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, 1024ULL, 8192, Buf);
        if (!EFI_ERROR (WriteStatus)) {
          BlkIo->FlushBlocks (BlkIo);
        }
        FreePool (Buf);
      }
      break;
    }
  }
  FreePool (Handles);
  return WriteStatus;
}

STATIC EFI_STATUS
ShengWriteMiscBcb (IN CONST CHAR8 *Command)
{
  return ShengWriteMiscBcbEx (Command, "");
}

/* Read standard Android BCB command[32] and status[32] from LUN 0 misc (LBA 1024). */
STATIC BOOLEAN
ShengReadMiscBcb (OUT CHAR8 *CmdOut, IN UINTN CmdCap, OUT CHAR8 *StatusOut, IN UINTN StatusCap)
{
  if (CmdOut != NULL && CmdCap > 0) CmdOut[0] = '\0';
  if (StatusOut != NULL && StatusCap > 0) StatusOut[0] = '\0';

  UINTN       HandleCount = 0;
  EFI_HANDLE  *Handles = NULL;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &HandleCount, &Handles)) ||
      Handles == NULL) {
    return FALSE;
  }

  BOOLEAN Ok = FALSE;
  for (UINTN I = 0; I < HandleCount; I++) {
    EFI_BLOCK_IO_PROTOCOL *BlkIo = NULL;
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo)) ||
        BlkIo == NULL || BlkIo->Media == NULL || !BlkIo->Media->MediaPresent) {
      continue;
    }
    if (!BlkIo->Media->LogicalPartition &&
        BlkIo->Media->BlockSize == 4096 &&
        BlkIo->Media->LastBlock > 10000000ULL) {
      UINT8 *Buf = AllocateZeroPool (4096);
      if (Buf != NULL) {
        if (!EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, 1024ULL, 4096, Buf))) {
          if (CmdOut != NULL && CmdCap > 1) {
            UINTN N = (CmdCap - 1 < 31) ? (CmdCap - 1) : 31;
            CopyMem (CmdOut, Buf, N);
            CmdOut[N] = '\0';
          }
          if (StatusOut != NULL && StatusCap > 1) {
            UINTN N = (StatusCap - 1 < 31) ? (StatusCap - 1) : 31;
            CopyMem (StatusOut, Buf + 32, N);
            StatusOut[N] = '\0';
          }
          Ok = TRUE;
        }
        FreePool (Buf);
      }
      break;
    }
  }
  FreePool (Handles);
  return Ok;
}

STATIC VOID
ShengSetPmicRebootReason (IN UINT8 Reason)
{
  struct br_arbiter Arbiter = {
    (volatile uint32_t *)(UINTN)0x0C400000ULL,
    (volatile uint32_t *)(UINTN)0x0C42D000ULL,
    0
  };
  struct br_found Found;
  if (br_find (&Arbiter, &Found) == 0 && Found.owner == Arbiter.ee) {
    uint8_t Before = 0, After = 0;
    int Rc = br_set_reboot_reason (
               (volatile uint32_t *)(UINTN)0x0C440000ULL,
               (volatile uint32_t *)(UINTN)0x0C500000ULL,
               &Arbiter, Found.apid, Reason, &Before, &After
               );
    DEBUG ((DEBUG_ERROR, "[REBOOT] SDAM0 0x71:0x48 apid=%d reason=%u rc=%d (0x%02x->0x%02x)\n",
            Found.apid, (UINT32)Reason, Rc, (UINT32)Before, (UINT32)After));
  }
}

STATIC VOID
ShengBcbReboot (IN CONST CHAR8 *Command)
{
  BOOLEAN IsOta = SharkyStrCaseEq (Command, "boot-ota");
  BOOLEAN IsRec = SharkyStrCaseEq (Command, "boot-recovery");
  if (IsOta) {
    /* LBA 0: boot-recovery + SHKY_REC_DONE; LBA 1: SHENG_OTA_GO (triggers 3K HyperOS OTA center) */
    (VOID)ShengWriteMiscBcb2Blocks ("boot-recovery", "SHKY_REC_DONE", "SHENG_OTA_GO");
  } else if (IsRec) {
    /* LBA 0: boot-recovery + SHKY_REC_DONE; LBA 1: cleared so sheng_dispatch enters Rec OS 77 cleanly */
    (VOID)ShengWriteMiscBcb2Blocks ("boot-recovery", "SHKY_REC_DONE", "");
  } else {
    (VOID)ShengWriteMiscBcb (Command);
  }
  if (SharkyStrCaseEq (Command, "bootonce-bootloader")) {
    /* Hardware-verified on HyperOS 3 OS3.0.303.0: abl_a ignores misc "bootonce-bootloader"
     * and enters Fastboot cleanly in 4s via PMK8550 SDAM0 0x71:0x48 mode-bootloader (2)
     * + ClearDloadAndSdi + cold PSCI_SYSTEM_RESET (identical to Linux /bin/rebootbl). */
    ShengSetPmicRebootReason (BR_REBOOT_BOOTLOADER);
  } else if (IsRec || IsOta) {
    /* GKI v4 recovery_a has KERNEL_SZ=0 and boots with boot_a's kernel;
     * write one-shot SDAM2 "SHKY" magic so BootShim.Dualboot.S chains to the Linux kernel
     * (and clears "SHKY" immediately so rebooting from Recovery returns to Sharky Boot Menu). */
    struct br_arbiter Arbiter = {
      (volatile uint32_t *)(UINTN)0x0C400000ULL,
      (volatile uint32_t *)(UINTN)0x0C42D000ULL,
      0
    };
    struct br_found Found;
    if (br_find_ppid (&Arbiter, BR_SDAM2_PPID, &Found) == 0 && Found.owner == Arbiter.ee) {
      uint32_t After = 0;
      (VOID)br_set_dualboot_magic (
              (volatile uint32_t *)(UINTN)0x0C440000ULL,
              (volatile uint32_t *)(UINTN)0x0C500000ULL,
              &Arbiter, Found.apid, BR_DUALBOOT_MAGIC, &After
              );
    }
    ShengSetPmicRebootReason (BR_REBOOT_RECOVERY);
  } else {
    ShengSetPmicRebootReason (BR_REBOOT_NORMAL);
  }
  ShengClearDloadAndSdi ();
  ShengWatchdogCall (0x84000009ULL, 0, 0); /* PSCI SYSTEM_RESET */
  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
}

/* Single-slot multi-OS cold-reset-proof reboot into a target kernel in the SAME active slot:
 *   1. Write 4-byte one-shot magic ("SHKY" = HyperOS, "SHKM" = embedded UniXNU macOS) to
 *      PMK8550 SDAM2 (PPID=0x085, bytes 0x70..0x73) via SPMI Arbiter v7 and verify readback.
 *      Hardware-verified 100% survival across cold PSCI_SYSTEM_RESET (zero DRAM loss,
 *      zero PSCI_SYSTEM_RESET2 warm-reset hang!).
 *   2. Clear SDAM0 0x71:0x48 reboot-reason (normal boot) and misc BCB ("").
 *   3. Disable SDI + clear TCSR_BOOT_MISC_DETECT (0x01FD9000) and issue cold PSCI_SYSTEM_RESET. */
STATIC VOID
ShengWarmRebootWithSdam2Magic (IN UINT32 Magic, IN CONST CHAR8 *Tag)
{
  struct br_arbiter Arbiter = {
    (volatile uint32_t *)(UINTN)0x0C400000ULL,
    (volatile uint32_t *)(UINTN)0x0C42D000ULL,
    0
  };
  struct br_found Found;
  if (br_find_ppid (&Arbiter, BR_SDAM2_PPID, &Found) == 0 && Found.owner == Arbiter.ee) {
    uint32_t After = 0;
    int Rc = br_set_dualboot_magic (
               (volatile uint32_t *)(UINTN)0x0C440000ULL,
               (volatile uint32_t *)(UINTN)0x0C500000ULL,
               &Arbiter, Found.apid, Magic, &After
               );
    DEBUG ((DEBUG_ERROR, "[%a] SDAM2 0x85:0x70 apid=%d rc=%d magic=0x%08x\n",
            Tag, Found.apid, Rc, After));
  } else {
    DEBUG ((DEBUG_ERROR, "[%a] ERR: PMK8550 SDAM2 (PPID=0x085) not found!\n", Tag));
  }

  ShengSetPmicRebootReason (BR_REBOOT_NORMAL);
  (VOID)ShengWriteMiscBcb ("");
  ShengClearDloadAndSdi ();
  ShengWatchdogCall (0x84000009ULL, 0, 0); /* Cold PSCI 0.2 SYSTEM_RESET */
  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
}

STATIC VOID
ShengWarmRebootToHyperOs (VOID)
{
  ShengWarmRebootWithSdam2Magic (BR_DUALBOOT_MAGIC, "HYPEROS");
}

STATIC VOID
ShengWarmRebootToMacOs (VOID)
{
  ShengWarmRebootWithSdam2Magic (BR_MACOS_MAGIC, "MACOS");
}

/* Pre-boot safety net for Windows 11 26H2 partmgr.sys pelba bug:
 * Repairs any raw 4K-sector UFS LUN whose Primary GPT Header (LBA 1) has
 * PartitionEntryLBA != 2 while the valid partition array sits at LBA 2. */
STATIC VOID
ShengRepairAllUfsGptHeaders (VOID)
{
  UINTN       HandleCount = 0;
  EFI_HANDLE  *Handles = NULL;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &HandleCount, &Handles)) ||
      Handles == NULL) {
    return;
  }
  UINT8 *Buf = AllocateZeroPool (6U * 4096U);
  if (Buf == NULL) {
    FreePool (Handles);
    return;
  }
  for (UINTN I = 0; I < HandleCount; I++) {
    EFI_BLOCK_IO_PROTOCOL *BlkIo = NULL;
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo)) ||
        BlkIo == NULL || BlkIo->Media == NULL || !BlkIo->Media->MediaPresent ||
        BlkIo->Media->LogicalPartition || BlkIo->Media->BlockSize != 4096 ||
        BlkIo->Media->LastBlock < 32ULL) {
      continue;
    }
    if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, 0ULL, 6U * 4096U, Buf))) {
      continue;
    }
    UINT8 *Hdr = Buf + 4096U;
    if (CompareMem (Hdr, "EFI PART", 8) != 0) {
      continue;
    }
    UINT32 Hsz   = *(UINT32 *)(Hdr + 12);
    UINT64 Pelba = *(UINT64 *)(Hdr + 72);
    UINT32 Npe   = *(UINT32 *)(Hdr + 80);
    UINT32 Pesz  = *(UINT32 *)(Hdr + 84);
    UINT32 Pecrc = *(UINT32 *)(Hdr + 88);
    if (Hsz != 92U || Pesz != 128U || Npe == 0U || Npe > 128U || (Npe * Pesz) > 4U * 4096U) {
      continue;
    }
    UINT32 Crc2 = 0;
    if (Pelba != 2ULL && !EFI_ERROR (gBS->CalculateCrc32 (Buf + 2U * 4096U, Npe * Pesz, &Crc2)) && Crc2 == Pecrc) {
      *(UINT64 *)(Hdr + 72) = 2ULL;
      *(UINT32 *)(Hdr + 16) = 0U;
      UINT32 NewHcrc = 0;
      if (!EFI_ERROR (gBS->CalculateCrc32 (Hdr, 92U, &NewHcrc))) {
        *(UINT32 *)(Hdr + 16) = NewHcrc;
        if (!EFI_ERROR (BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, 1ULL, 4096U, Hdr))) {
          BlkIo->FlushBlocks (BlkIo);
          DEBUG ((DEBUG_ERROR, "[GPT-GUARD] UEFI fixed LUN handle[%u] pelba %llu->2 hcrc=0x%08x\n",
                  (UINT32)I, Pelba, NewHcrc));
        }
      }
    }
  }
  FreePool (Buf);
  FreePool (Handles);
}

/* Locate active UEFI Graphics Output Protocol (GOP). */
STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL *
ShengLocateGop (VOID)
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop = NULL;
  if (gST != NULL && gST->ConsoleOutHandle != NULL) {
    if (!EFI_ERROR (gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID **)&Gop)) &&
        Gop != NULL && Gop->Mode != NULL && Gop->Mode->Info != NULL) {
      return Gop;
    }
    Gop = NULL;
  }
  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop)) &&
      Gop != NULL && Gop->Mode != NULL && Gop->Mode->Info != NULL) {
    return Gop;
  }
  return NULL;
}

/* Completely hide/clear the entire display to pure solid black (0x00000000)
 * before booting Windows/Linux or rebooting to HyperOS. */
STATIC VOID
ShengClearScreenToBlack (IN EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop)
{
  if (Gop == NULL) {
    Gop = ShengLocateGop ();
  }

  if (Gop != NULL && Gop->Mode != NULL && Gop->Mode->Info != NULL) {
    UINT32 Width  = Gop->Mode->Info->HorizontalResolution;
    UINT32 Height = Gop->Mode->Info->VerticalResolution;
    UINT32 Stride = Gop->Mode->Info->PixelsPerScanLine;
    if (Stride < Width) {
      Stride = Width;
    }

    if (Gop->Mode->FrameBufferBase != 0 && Gop->Mode->FrameBufferSize > 0 &&
        Gop->Mode->Info->PixelFormat != PixelBltOnly) {
      UINTN ExpectedBytes = (UINTN)Height * (UINTN)Stride * sizeof (UINT32);
      if (Gop->Mode->FrameBufferSize >= ExpectedBytes && ExpectedBytes > 0) {
        SHARKY_FB DirectFb;
        DirectFb.Pixels = (UINT32 *)(UINTN)Gop->Mode->FrameBufferBase;
        DirectFb.Width  = Width;
        DirectFb.Height = Height;
        DirectFb.Stride = Stride;
        DirectFb.Format = SharkyPixelBgrx;
        SharkyMenuClearFramebuffer (&DirectFb);
      } else {
        ZeroMem ((VOID *)(UINTN)Gop->Mode->FrameBufferBase, (UINTN)Gop->Mode->FrameBufferSize);
      }
      WriteBackDataCacheRange ((VOID *)(UINTN)Gop->Mode->FrameBufferBase, (UINTN)Gop->Mode->FrameBufferSize);
    }

    if (Width > 0 && Height > 0 && Gop->Blt != NULL) {
      EFI_GRAPHICS_OUTPUT_BLT_PIXEL BlackPixel;
      ZeroMem (&BlackPixel, sizeof (BlackPixel));
      (VOID)Gop->Blt (
                   Gop,
                   &BlackPixel,
                   EfiBltVideoFill,
                   0,
                   0,
                   0,
                   0,
                   Width,
                   Height,
                   0
                   );
    }
  }

  if (gST != NULL && gST->ConOut != NULL) {
    gST->ConOut->EnableCursor (gST->ConOut, FALSE);
    gST->ConOut->SetAttribute (gST->ConOut, EFI_LIGHTGRAY | EFI_BACKGROUND_BLACK);
    gST->ConOut->ClearScreen (gST->ConOut);
  }
}

/* Flush either direct GOP framebuffer region or PixelBltOnly backing buffer to display. */
STATIC VOID
ShengPresentMenu (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop,
  IN CONST SHARKY_FB              *Fb,
  IN BOOLEAN                       UseBltOnly,
  IN CONST SHARKY_RECT            *DirtyRect OPTIONAL
  )
{
  if (Gop == NULL || Fb == NULL || Fb->Pixels == NULL) {
    return;
  }
  INT32 X0 = 0;
  INT32 Y0 = 0;
  INT32 W  = (INT32)Fb->Width;
  INT32 H  = (INT32)Fb->Height;
  if (DirtyRect != NULL) {
    X0 = (DirtyRect->X < 0) ? 0 : DirtyRect->X;
    Y0 = (DirtyRect->Y < 0) ? 0 : DirtyRect->Y;
    INT32 X1 = DirtyRect->X + DirtyRect->W;
    INT32 Y1 = DirtyRect->Y + DirtyRect->H;
    if (X1 > (INT32)Fb->Width)  { X1 = (INT32)Fb->Width; }
    if (Y1 > (INT32)Fb->Height) { Y1 = (INT32)Fb->Height; }
    W = X1 - X0;
    H = Y1 - Y0;
    if (W <= 0 || H <= 0) {
      return;
    }
  }

  if (UseBltOnly) {
    if (Gop->Blt != NULL) {
      (VOID)Gop->Blt (
                   Gop,
                   (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)Fb->Pixels,
                   EfiBltBufferToVideo,
                   (UINTN)X0,
                   (UINTN)Y0,
                   (UINTN)X0,
                   (UINTN)Y0,
                   (UINTN)W,
                   (UINTN)H,
                   (UINTN)Fb->Stride * sizeof (UINT32)
                   );
    }
  } else {
    UINT32 *HwFb = (UINT32 *)(UINTN)Gop->Mode->FrameBufferBase;
    if (HwFb != NULL && Fb->Pixels != HwFb) {
      UINTN RowBytes = (UINTN)W * sizeof (UINT32);
      for (INT32 Row = 0; Row < H; Row++) {
        UINTN Off = (UINTN)(Y0 + Row) * (UINTN)Fb->Stride + (UINTN)X0;
        CopyMem (HwFb + Off, Fb->Pixels + Off, RowBytes);
      }
      UINT8 *StartAddr = (UINT8 *)(HwFb + (UINTN)Y0 * (UINTN)Fb->Stride);
      UINTN  FlushBytes = (UINTN)H * (UINTN)Fb->Stride * sizeof (UINT32);
      WriteBackDataCacheRange (StartAddr, FlushBytes);
    } else {
      UINT8 *StartAddr = (UINT8 *)(Fb->Pixels + (UINTN)Y0 * (UINTN)Fb->Stride);
      UINTN  FlushBytes = (UINTN)H * (UINTN)Fb->Stride * sizeof (UINT32);
      WriteBackDataCacheRange (StartAddr, FlushBytes);
    }
  }
}

/* Switch UFS hardware attribute bBootLunEn (AttrId 0x00) to Boot LU A (1 = xbl_a on LUN1)
 * or Boot LU B (2 = xbl_b on LUN2) via EFI_UFS_DEVICE_CONFIG_PROTOCOL, matching Qualcomm
 * ABL / bootctrl / qbootctl ufs_set_boot_lun() 1:1. */
STATIC EFI_STATUS
ShengSetUfsBootLun (IN SHARKY_SLOT TargetSlot)
{
  EFI_STATUS  Status;
  UINTN       HandleCount = 0;
  EFI_HANDLE  *Handles = NULL;
  UINT32      TargetVal = (TargetSlot == SharkySlotA) ? 1U : 2U;

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiUfsDeviceConfigProtocolGuid, NULL, &HandleCount, &Handles);
  if (EFI_ERROR (Status) || Handles == NULL || HandleCount == 0) {
    DEBUG ((DEBUG_ERROR, "[HYPEROS] UfsDeviceConfigProtocol not found (%r); cannot switch bBootLunEn\n", Status));
    return EFI_NOT_FOUND;
  }

  EFI_STATUS Result = EFI_NOT_FOUND;
  for (UINTN I = 0; I < HandleCount; I++) {
    EFI_UFS_DEVICE_CONFIG_PROTOCOL *UfsCfg = NULL;
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiUfsDeviceConfigProtocolGuid, (VOID **)&UfsCfg)) ||
        UfsCfg == NULL || UfsCfg->RwUfsAttribute == NULL) {
      continue;
    }
    UINT32 CurVal = 0U;
    UINT32 Sz = sizeof (UINT32);
    EFI_STATUS RdSt = UfsCfg->RwUfsAttribute (UfsCfg, TRUE, 0x00, 0, 0, (UINT8 *)&CurVal, &Sz);

    UINT32 WrVal = TargetVal;
    Sz = sizeof (UINT32);
    EFI_STATUS WrSt = UfsCfg->RwUfsAttribute (UfsCfg, FALSE, 0x00, 0, 0, (UINT8 *)&WrVal, &Sz);

    UINT32 VerifyVal = 0U;
    Sz = sizeof (UINT32);
    EFI_STATUS VfSt = UfsCfg->RwUfsAttribute (UfsCfg, TRUE, 0x00, 0, 0, (UINT8 *)&VerifyVal, &Sz);

    DEBUG ((DEBUG_ERROR, "[HYPEROS] UFS bBootLunEn: %u(%r) -> %u(%r) verify=%u(%r)\n",
            CurVal, RdSt, TargetVal, WrSt, VerifyVal, VfSt));
    Result = (!EFI_ERROR (WrSt) && (!EFI_ERROR (VfSt) ? (VerifyVal == TargetVal) : TRUE))
               ? EFI_SUCCESS
               : (EFI_ERROR (WrSt) ? WrSt : EFI_DEVICE_ERROR);
    break;
  }

  FreePool (Handles);
  return Result;
}

/* Switch ALL raw 4K UFS LUNs + UFS hardware bBootLunEn (1=A, 2=B) to TargetSlot
 * using 1:1 Qualcomm SM8550 ABL / bootctrl PartitionTypeGUID + A/B attribute semantics. */
STATIC VOID
ShengSwitchActiveSlotAllLuns (
  IN EFI_HANDLE  *Handles,
  IN UINTN        HandleCount,
  IN SHARKY_SLOT  TargetSlot
  )
{
  if (Handles == NULL || HandleCount == 0 || (TargetSlot != SharkySlotA && TargetSlot != SharkySlotB)) {
    return;
  }
  UINTN  EntriesBufSz = (UINTN)SHARKY_GPT_MAX_ENTRIES * (UINTN)SHARKY_GPT_ENTRY_SIZE;
  UINT8 *PrimHdr = AllocateZeroPool (SHARKY_GPT_SECTOR_SIZE);
  UINT8 *BakHdr  = AllocateZeroPool (SHARKY_GPT_SECTOR_SIZE);
  UINT8 *Entries = AllocateZeroPool (EntriesBufSz);
  if (PrimHdr != NULL && BakHdr != NULL && Entries != NULL) {
    for (UINTN I = 0; I < HandleCount; I++) {
      EFI_BLOCK_IO_PROTOCOL *BlkIo = NULL;
      if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo)) ||
          BlkIo == NULL || BlkIo->Media == NULL || !BlkIo->Media->MediaPresent ||
          BlkIo->Media->LogicalPartition || BlkIo->Media->BlockSize != SHARKY_GPT_SECTOR_SIZE ||
          BlkIo->Media->LastBlock < 32ULL) {
        continue;
      }
      if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, 1ULL, SHARKY_GPT_SECTOR_SIZE, PrimHdr))) {
        continue;
      }
      UINT32 Hsz = 0, Npe = 0;
      UINT64 AltLba = 0, Pelba = 0;
      if (!SharkyValidateGptPrimary (PrimHdr, NULL, &Hsz, &Npe, &AltLba, &Pelba)) {
        continue;
      }
      UINT64 EntryBlocks = (((UINT64)Npe * SHARKY_GPT_ENTRY_SIZE) + (SHARKY_GPT_SECTOR_SIZE - 1ULL)) / SHARKY_GPT_SECTOR_SIZE;
      UINTN  EntryBytes  = (UINTN)(EntryBlocks * SHARKY_GPT_SECTOR_SIZE);
      if (Pelba < 2ULL || Pelba + EntryBlocks > BlkIo->Media->LastBlock || EntryBytes > EntriesBufSz) {
        continue;
      }
      if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, Pelba, EntryBytes, Entries))) {
        continue;
      }
      if (!SharkyValidateGptPrimary (PrimHdr, Entries, &Hsz, &Npe, &AltLba, &Pelba)) {
        continue;
      }

      BOOLEAN BakValid = FALSE;
      UINT64  BakPelba = 0ULL;
      if (AltLba > Pelba + EntryBlocks && AltLba <= BlkIo->Media->LastBlock &&
          !EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, AltLba, SHARKY_GPT_SECTOR_SIZE, BakHdr))) {
        if (SharkyValidateGptBackup (BakHdr, AltLba, Pelba, EntryBlocks, Npe, &BakPelba)) {
          BakValid = TRUE;
        }
      }

      UINT32 Modified = SharkySwitchGptLunSlotInPlace (
                          PrimHdr,
                          Entries,
                          Npe,
                          BakValid ? BakHdr : NULL,
                          TargetSlot
                          );
      if (Modified == 0U) {
        continue;
      }

      (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, Pelba, EntryBytes, Entries);
      (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, 1ULL, SHARKY_GPT_SECTOR_SIZE, PrimHdr);
      if (BakValid) {
        (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, BakPelba, EntryBytes, Entries);
        (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, AltLba, SHARKY_GPT_SECTOR_SIZE, BakHdr);
      }
      BlkIo->FlushBlocks (BlkIo);
    }
    (VOID)ShengSetUfsBootLun (TargetSlot);
  }
  if (PrimHdr != NULL) { FreePool (PrimHdr); }
  if (BakHdr != NULL)  { FreePool (BakHdr); }
  if (Entries != NULL) { FreePool (Entries); }
}

/* Complete legacy dual-slot -> single-slot migration automatically if active slot holds
 * standalone UEFI-sheng and inactive slot has just been patched to Single-Slot Dualboot. */
STATIC VOID
ShengAutoMigrateLegacyToDualbootSlot (VOID)
{
  UINTN       HandleCount = 0;
  EFI_HANDLE  *Handles = NULL;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &HandleCount, &Handles)) ||
      Handles == NULL || HandleCount == 0) {
    return;
  }

  UINTN  EntriesBufSz = (UINTN)SHARKY_GPT_MAX_ENTRIES * (UINTN)SHARKY_GPT_ENTRY_SIZE;
  UINT8 *PrimHdr    = AllocateZeroPool (SHARKY_GPT_SECTOR_SIZE);
  UINT8 *BootHdrBuf = AllocateZeroPool (2U * SHARKY_GPT_SECTOR_SIZE);
  UINT8 *Entries    = AllocateZeroPool (EntriesBufSz);
  SHARKY_SLOT MigrateTarget = SharkySlotNone;

  if (PrimHdr != NULL && BootHdrBuf != NULL && Entries != NULL) {
    for (UINTN I = 0; I < HandleCount; I++) {
      EFI_BLOCK_IO_PROTOCOL *BlkIo = NULL;
      if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo)) ||
          BlkIo == NULL || BlkIo->Media == NULL || !BlkIo->Media->MediaPresent ||
          BlkIo->Media->LogicalPartition || BlkIo->Media->BlockSize != SHARKY_GPT_SECTOR_SIZE ||
          BlkIo->Media->LastBlock < 32ULL) {
        continue;
      }
      if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, 1ULL, SHARKY_GPT_SECTOR_SIZE, PrimHdr))) {
        continue;
      }
      UINT32 Hsz = 0, Npe = 0;
      UINT64 AltLba = 0, Pelba = 0;
      if (!SharkyValidateGptPrimary (PrimHdr, NULL, &Hsz, &Npe, &AltLba, &Pelba)) {
        continue;
      }
      UINT64 EntryBlocks = (((UINT64)Npe * SHARKY_GPT_ENTRY_SIZE) + (SHARKY_GPT_SECTOR_SIZE - 1ULL)) / SHARKY_GPT_SECTOR_SIZE;
      if (Pelba < 2ULL || Pelba + EntryBlocks > BlkIo->Media->LastBlock ||
          EntryBlocks * SHARKY_GPT_SECTOR_SIZE > EntriesBufSz) {
        continue;
      }
      if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, Pelba, (UINTN)(EntryBlocks * SHARKY_GPT_SECTOR_SIZE), Entries))) {
        continue;
      }
      if (!SharkyValidateGptPrimary (PrimHdr, Entries, &Hsz, &Npe, &AltLba, &Pelba)) {
        continue;
      }
      SHARKY_GPT_BOOT_INFO BootA, BootB;
      if (!SharkyFindBootAbEntries (Entries, Npe, &BootA, &BootB)) {
        continue;
      }
      SHARKY_SLOT ActiveSlot = SharkyDetectActiveSlot (BootA.Attributes, BootB.Attributes);
      SHARKY_BOOTIMG_KIND KindA = SharkyBootImgUnknown;
      SHARKY_BOOTIMG_KIND KindB = SharkyBootImgUnknown;
      if (BootA.StartLba > 0ULL && BootA.StartLba + 1ULL <= BlkIo->Media->LastBlock &&
          !EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, BootA.StartLba, 2U * SHARKY_GPT_SECTOR_SIZE, BootHdrBuf))) {
        KindA = SharkyClassifyBootImage (BootHdrBuf, BootHdrBuf + SHARKY_GPT_SECTOR_SIZE);
      }
      if (BootB.StartLba > 0ULL && BootB.StartLba + 1ULL <= BlkIo->Media->LastBlock &&
          !EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, BootB.StartLba, 2U * SHARKY_GPT_SECTOR_SIZE, BootHdrBuf))) {
        KindB = SharkyClassifyBootImage (BootHdrBuf, BootHdrBuf + SHARKY_GPT_SECTOR_SIZE);
      }
      MigrateTarget = SharkyShouldAutoMigrateToDualbootSlot (ActiveSlot, KindA, KindB);
      break;
    }
  }

  if (PrimHdr != NULL)    { FreePool (PrimHdr); }
  if (BootHdrBuf != NULL) { FreePool (BootHdrBuf); }
  if (Entries != NULL)    { FreePool (Entries); }

  if (MigrateTarget == SharkySlotA || MigrateTarget == SharkySlotB) {
    DEBUG ((DEBUG_ERROR, "[MIGRATE] Legacy UEFI active + Single-Slot Dualboot on slot_%a -> switching active slot & rebooting!\n",
            (MigrateTarget == SharkySlotA) ? "a" : "b"));
    ShengClearScreenToBlack (NULL);
    ShengSwitchActiveSlotAllLuns (Handles, HandleCount, MigrateTarget);
    FreePool (Handles);
    ShengBcbReboot ("");
    for (;;) { gBS->Stall (1000000); }
  }
  FreePool (Handles);
}

/* Probe UFS LUN 4 boot_a / boot_b to determine HyperOS/Android availability, header os_version,
 * and whether the active slot embeds single-slot UniXNU macOS ("MC01"). */
STATIC VOID
ShengProbeAndroidSlot (
  OUT SHARKY_SWITCH_DECISION *OutDecision,
  OUT UINT32                 *OutOsVersion,
  OUT BOOLEAN                *OutEmbeddedMacOs
  )
{
  if (OutDecision != NULL)      { *OutDecision      = SharkySwitchNoAction; }
  if (OutOsVersion != NULL)     { *OutOsVersion     = 0U; }
  if (OutEmbeddedMacOs != NULL) { *OutEmbeddedMacOs = FALSE; }

  UINTN       HandleCount = 0;
  EFI_HANDLE  *Handles = NULL;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &HandleCount, &Handles)) ||
      Handles == NULL || HandleCount == 0) {
    return;
  }

  UINTN  EntriesBufSz = (UINTN)SHARKY_GPT_MAX_ENTRIES * (UINTN)SHARKY_GPT_ENTRY_SIZE;
  UINT8 *PrimHdr    = AllocateZeroPool (SHARKY_GPT_SECTOR_SIZE);
  UINT8 *BootHdrA   = AllocateZeroPool (2U * SHARKY_GPT_SECTOR_SIZE);
  UINT8 *BootHdrB   = AllocateZeroPool (2U * SHARKY_GPT_SECTOR_SIZE);
  UINT8 *Entries    = AllocateZeroPool (EntriesBufSz);

  if (PrimHdr != NULL && BootHdrA != NULL && BootHdrB != NULL && Entries != NULL) {
    for (UINTN I = 0; I < HandleCount; I++) {
      EFI_BLOCK_IO_PROTOCOL *BlkIo = NULL;
      if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo)) ||
          BlkIo == NULL || BlkIo->Media == NULL || !BlkIo->Media->MediaPresent ||
          BlkIo->Media->LogicalPartition || BlkIo->Media->BlockSize != SHARKY_GPT_SECTOR_SIZE ||
          BlkIo->Media->LastBlock < 32ULL) {
        continue;
      }
      if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, 1ULL, SHARKY_GPT_SECTOR_SIZE, PrimHdr))) {
        continue;
      }
      UINT32 Hsz = 0, Npe = 0;
      UINT64 AltLba = 0, Pelba = 0;
      if (!SharkyValidateGptPrimary (PrimHdr, NULL, &Hsz, &Npe, &AltLba, &Pelba)) {
        continue;
      }
      UINT64 EntryBlocks = (((UINT64)Npe * SHARKY_GPT_ENTRY_SIZE) + (SHARKY_GPT_SECTOR_SIZE - 1ULL)) / SHARKY_GPT_SECTOR_SIZE;
      if (Pelba < 2ULL || Pelba + EntryBlocks > BlkIo->Media->LastBlock ||
          EntryBlocks * SHARKY_GPT_SECTOR_SIZE > EntriesBufSz) {
        continue;
      }
      if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, Pelba, (UINTN)(EntryBlocks * SHARKY_GPT_SECTOR_SIZE), Entries))) {
        continue;
      }
      if (!SharkyValidateGptPrimary (PrimHdr, Entries, &Hsz, &Npe, &AltLba, &Pelba)) {
        continue;
      }
      SHARKY_GPT_BOOT_INFO BootA, BootB;
      if (!SharkyFindBootAbEntries (Entries, Npe, &BootA, &BootB)) {
        continue;
      }
      SHARKY_SLOT ActiveSlot = SharkyDetectActiveSlot (BootA.Attributes, BootB.Attributes);
      SHARKY_BOOTIMG_KIND KindA = SharkyBootImgUnknown;
      SHARKY_BOOTIMG_KIND KindB = SharkyBootImgUnknown;
      UINT32 OsVerA = 0U, OsVerB = 0U;

      if (BootA.StartLba > 0ULL && BootA.StartLba + 1ULL <= BlkIo->Media->LastBlock &&
          !EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, BootA.StartLba, 2U * SHARKY_GPT_SECTOR_SIZE, BootHdrA))) {
        KindA  = SharkyClassifyBootImage (BootHdrA, BootHdrA + SHARKY_GPT_SECTOR_SIZE);
        OsVerA = SharkyReadLe32 (BootHdrA + 16U);
      }
      if (BootB.StartLba > 0ULL && BootB.StartLba + 1ULL <= BlkIo->Media->LastBlock &&
          !EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, BootB.StartLba, 2U * SHARKY_GPT_SECTOR_SIZE, BootHdrB))) {
        KindB  = SharkyClassifyBootImage (BootHdrB, BootHdrB + SHARKY_GPT_SECTOR_SIZE);
        OsVerB = SharkyReadLe32 (BootHdrB + 16U);
      }

      SHARKY_SWITCH_DECISION Dec = SharkyDecideHyperOsSlotSwitch (ActiveSlot, KindA, KindB);
      if (OutDecision != NULL) { *OutDecision = Dec; }
      if (OutEmbeddedMacOs != NULL) {
        const UINT8 *ActPage1 = (ActiveSlot == SharkySlotA)
                                  ? (BootHdrA + SHARKY_GPT_SECTOR_SIZE)
                                  : (BootHdrB + SHARKY_GPT_SECTOR_SIZE);
        *OutEmbeddedMacOs = (SharkyKernelPageHasEmbeddedMacOs (ActPage1) != 0U) ? TRUE : FALSE;
      }
      if (OutOsVersion != NULL) {
        if (Dec == SharkySwitchToSlotA || (ActiveSlot == SharkySlotA && (Dec == SharkySwitchWarmDualboot || Dec == SharkySwitchAlreadyHyperOs))) {
          *OutOsVersion = OsVerA;
        } else if (Dec == SharkySwitchToSlotB || (ActiveSlot == SharkySlotB && (Dec == SharkySwitchWarmDualboot || Dec == SharkySwitchAlreadyHyperOs))) {
          *OutOsVersion = OsVerB;
        }
      }
      break;
    }
  }

  if (PrimHdr != NULL)  { FreePool (PrimHdr); }
  if (BootHdrA != NULL) { FreePool (BootHdrA); }
  if (BootHdrB != NULL) { FreePool (BootHdrB); }
  if (Entries != NULL)  { FreePool (Entries); }
  FreePool (Handles);
}

/* Reliable HyperOS boot:
 *   - Single-slot BootShim.Dualboot -> dual Bank-0 cookies + SDI disable + Gunyah VIRT_WDT warm reset
 *   - Legacy dual-slot fallback -> 1:1 Qualcomm ABL GPT TypeGUID/Attr swap + UFS bBootLunEn + cold reset */
STATIC VOID
ShengBootHyperOs (VOID)
{
  UINTN       HandleCount = 0;
  EFI_HANDLE  *Handles = NULL;
  BOOLEAN     UseWarmDualboot = FALSE;

  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &HandleCount, &Handles)) &&
      Handles != NULL && HandleCount > 0) {
    UINTN  EntriesBufSz = (UINTN)SHARKY_GPT_MAX_ENTRIES * (UINTN)SHARKY_GPT_ENTRY_SIZE;
    UINT8 *PrimHdr    = AllocateZeroPool (SHARKY_GPT_SECTOR_SIZE);
    UINT8 *BakHdr     = AllocateZeroPool (SHARKY_GPT_SECTOR_SIZE);
    UINT8 *BootHdrBuf = AllocateZeroPool (2U * SHARKY_GPT_SECTOR_SIZE);
    UINT8 *Entries    = AllocateZeroPool (EntriesBufSz);

    if (PrimHdr != NULL && BakHdr != NULL && BootHdrBuf != NULL && Entries != NULL) {
      SHARKY_SWITCH_DECISION Decision = SharkySwitchNoAction;

      for (UINTN I = 0; I < HandleCount; I++) {
        EFI_BLOCK_IO_PROTOCOL *BlkIo = NULL;
        if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo)) ||
            BlkIo == NULL || BlkIo->Media == NULL || !BlkIo->Media->MediaPresent ||
            BlkIo->Media->LogicalPartition || BlkIo->Media->BlockSize != SHARKY_GPT_SECTOR_SIZE ||
            BlkIo->Media->LastBlock < 32ULL) {
          continue;
        }
        if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, 1ULL, SHARKY_GPT_SECTOR_SIZE, PrimHdr))) {
          continue;
        }
        UINT32 Hsz = 0, Npe = 0;
        UINT64 AltLba = 0, Pelba = 0;
        if (!SharkyValidateGptPrimary (PrimHdr, NULL, &Hsz, &Npe, &AltLba, &Pelba)) {
          continue;
        }
        UINT64 EntryBlocks = (((UINT64)Npe * SHARKY_GPT_ENTRY_SIZE) + (SHARKY_GPT_SECTOR_SIZE - 1ULL)) / SHARKY_GPT_SECTOR_SIZE;
        if (Pelba < 2ULL || Pelba + EntryBlocks > BlkIo->Media->LastBlock ||
            EntryBlocks * SHARKY_GPT_SECTOR_SIZE > EntriesBufSz) {
          continue;
        }
        if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, Pelba, (UINTN)(EntryBlocks * SHARKY_GPT_SECTOR_SIZE), Entries))) {
          continue;
        }
        if (!SharkyValidateGptPrimary (PrimHdr, Entries, &Hsz, &Npe, &AltLba, &Pelba)) {
          continue;
        }
        SHARKY_GPT_BOOT_INFO BootA, BootB;
        if (!SharkyFindBootAbEntries (Entries, Npe, &BootA, &BootB)) {
          continue;
        }
        SHARKY_SLOT ActiveSlot = SharkyDetectActiveSlot (BootA.Attributes, BootB.Attributes);
        SHARKY_BOOTIMG_KIND KindA = SharkyBootImgUnknown;
        SHARKY_BOOTIMG_KIND KindB = SharkyBootImgUnknown;

        if (BootA.StartLba > 0ULL && BootA.StartLba + 1ULL <= BlkIo->Media->LastBlock &&
            !EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, BootA.StartLba, 2U * SHARKY_GPT_SECTOR_SIZE, BootHdrBuf))) {
          KindA = SharkyClassifyBootImage (BootHdrBuf, BootHdrBuf + SHARKY_GPT_SECTOR_SIZE);
        }
        if (BootB.StartLba > 0ULL && BootB.StartLba + 1ULL <= BlkIo->Media->LastBlock &&
            !EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, BootB.StartLba, 2U * SHARKY_GPT_SECTOR_SIZE, BootHdrBuf))) {
          KindB = SharkyClassifyBootImage (BootHdrBuf, BootHdrBuf + SHARKY_GPT_SECTOR_SIZE);
        }

        Decision = SharkyDecideHyperOsSlotSwitch (ActiveSlot, KindA, KindB);
        DEBUG ((DEBUG_ERROR, "[HYPEROS] LUN[%u] active=%a boot_a=%u boot_b=%u decision=%u\n",
                (UINT32)I, (ActiveSlot == SharkySlotA) ? "a" : "b", (UINT32)KindA, (UINT32)KindB, (UINT32)Decision));
        break;
      }

      if (Decision == SharkySwitchWarmDualboot) {
        UseWarmDualboot = TRUE;
      } else if (Decision == SharkySwitchToSlotA || Decision == SharkySwitchToSlotB) {
        SHARKY_SLOT TargetSlot = (Decision == SharkySwitchToSlotA) ? SharkySlotA : SharkySlotB;
        for (UINTN I = 0; I < HandleCount; I++) {
          EFI_BLOCK_IO_PROTOCOL *BlkIo = NULL;
          if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo)) ||
              BlkIo == NULL || BlkIo->Media == NULL || !BlkIo->Media->MediaPresent ||
              BlkIo->Media->LogicalPartition || BlkIo->Media->BlockSize != SHARKY_GPT_SECTOR_SIZE ||
              BlkIo->Media->LastBlock < 32ULL) {
            continue;
          }
          if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, 1ULL, SHARKY_GPT_SECTOR_SIZE, PrimHdr))) {
            continue;
          }
          UINT32 Hsz = 0, Npe = 0;
          UINT64 AltLba = 0, Pelba = 0;
          if (!SharkyValidateGptPrimary (PrimHdr, NULL, &Hsz, &Npe, &AltLba, &Pelba)) {
            continue;
          }
          UINT64 EntryBlocks = (((UINT64)Npe * SHARKY_GPT_ENTRY_SIZE) + (SHARKY_GPT_SECTOR_SIZE - 1ULL)) / SHARKY_GPT_SECTOR_SIZE;
          UINTN  EntryBytes  = (UINTN)(EntryBlocks * SHARKY_GPT_SECTOR_SIZE);
          if (Pelba < 2ULL || Pelba + EntryBlocks > BlkIo->Media->LastBlock || EntryBytes > EntriesBufSz) {
            continue;
          }
          if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, Pelba, EntryBytes, Entries))) {
            continue;
          }
          if (!SharkyValidateGptPrimary (PrimHdr, Entries, &Hsz, &Npe, &AltLba, &Pelba)) {
            continue;
          }

          BOOLEAN BakValid = FALSE;
          UINT64  BakPelba = 0ULL;
          if (AltLba > Pelba + EntryBlocks && AltLba <= BlkIo->Media->LastBlock &&
              !EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, AltLba, SHARKY_GPT_SECTOR_SIZE, BakHdr))) {
            if (SharkyValidateGptBackup (BakHdr, AltLba, Pelba, EntryBlocks, Npe, &BakPelba)) {
              BakValid = TRUE;
            }
          }

          UINT32 Modified = SharkySwitchGptLunSlotInPlace (
                              PrimHdr,
                              Entries,
                              Npe,
                              BakValid ? BakHdr : NULL,
                              TargetSlot
                              );
          if (Modified == 0U) {
            continue;
          }

          (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, Pelba, EntryBytes, Entries);
          (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, 1ULL, SHARKY_GPT_SECTOR_SIZE, PrimHdr);
          if (BakValid) {
            (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, BakPelba, EntryBytes, Entries);
            (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, AltLba, SHARKY_GPT_SECTOR_SIZE, BakHdr);
          }
          BlkIo->FlushBlocks (BlkIo);
        }
        (VOID)ShengSetUfsBootLun (TargetSlot);
      }
    }

    if (PrimHdr != NULL)    { FreePool (PrimHdr); }
    if (BakHdr != NULL)     { FreePool (BakHdr); }
    if (BootHdrBuf != NULL) { FreePool (BootHdrBuf); }
    if (Entries != NULL)    { FreePool (Entries); }
    FreePool (Handles);
  }

  if (UseWarmDualboot) {
    ShengWarmRebootToHyperOs ();
  } else {
    ShengBcbReboot ("");
  }
  for (;;) {
    gBS->Stall (1000000);
  }
}

/* Auto-refresh active UEFI/Dualboot slot GPT attributes (tries_remaining=7, successful=1)
 * before booting Windows/Linux so ABL never marks the active slot unbootable after 7 boots. */
STATIC VOID
ShengRefreshActiveSlotABootAttrs (VOID)
{
  UINTN       HandleCount = 0;
  EFI_HANDLE  *Handles = NULL;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &HandleCount, &Handles)) ||
      Handles == NULL || HandleCount == 0) {
    return;
  }

  UINTN  EntriesBufSz = (UINTN)SHARKY_GPT_MAX_ENTRIES * (UINTN)SHARKY_GPT_ENTRY_SIZE;
  UINT8 *PrimHdr    = AllocateZeroPool (SHARKY_GPT_SECTOR_SIZE);
  UINT8 *BakHdr     = AllocateZeroPool (SHARKY_GPT_SECTOR_SIZE);
  UINT8 *BootHdrBuf = AllocateZeroPool (2U * SHARKY_GPT_SECTOR_SIZE);
  UINT8 *Entries    = AllocateZeroPool (EntriesBufSz);

  if (PrimHdr != NULL && BakHdr != NULL && BootHdrBuf != NULL && Entries != NULL) {
    BOOLEAN NeedRefresh = FALSE;
    SHARKY_SLOT RefreshSlot = SharkySlotNone;

    for (UINTN I = 0; I < HandleCount; I++) {
      EFI_BLOCK_IO_PROTOCOL *BlkIo = NULL;
      if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo)) ||
          BlkIo == NULL || BlkIo->Media == NULL || !BlkIo->Media->MediaPresent ||
          BlkIo->Media->LogicalPartition || BlkIo->Media->BlockSize != SHARKY_GPT_SECTOR_SIZE ||
          BlkIo->Media->LastBlock < 32ULL) {
        continue;
      }
      if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, 1ULL, SHARKY_GPT_SECTOR_SIZE, PrimHdr))) {
        continue;
      }
      UINT32 Hsz = 0, Npe = 0;
      UINT64 AltLba = 0, Pelba = 0;
      if (!SharkyValidateGptPrimary (PrimHdr, NULL, &Hsz, &Npe, &AltLba, &Pelba)) {
        continue;
      }
      UINT64 EntryBlocks = (((UINT64)Npe * SHARKY_GPT_ENTRY_SIZE) + (SHARKY_GPT_SECTOR_SIZE - 1ULL)) / SHARKY_GPT_SECTOR_SIZE;
      UINTN  EntryBytes  = (UINTN)(EntryBlocks * SHARKY_GPT_SECTOR_SIZE);
      if (Pelba < 2ULL || Pelba + EntryBlocks > BlkIo->Media->LastBlock || EntryBytes > EntriesBufSz) {
        continue;
      }
      if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, Pelba, EntryBytes, Entries))) {
        continue;
      }
      if (!SharkyValidateGptPrimary (PrimHdr, Entries, &Hsz, &Npe, &AltLba, &Pelba)) {
        continue;
      }
      SHARKY_GPT_BOOT_INFO BootA, BootB;
      if (!SharkyFindBootAbEntries (Entries, Npe, &BootA, &BootB)) {
        continue;
      }
      SHARKY_SLOT ActiveSlot = SharkyDetectActiveSlot (BootA.Attributes, BootB.Attributes);
      SHARKY_GPT_BOOT_INFO *ActiveBoot = (ActiveSlot == SharkySlotB) ? &BootB : &BootA;
      SHARKY_BOOTIMG_KIND ActiveKind = SharkyBootImgUnknown;
      if (ActiveBoot->StartLba > 0ULL && ActiveBoot->StartLba + 1ULL <= BlkIo->Media->LastBlock &&
          !EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, ActiveBoot->StartLba, 2U * SHARKY_GPT_SECTOR_SIZE, BootHdrBuf))) {
        ActiveKind = SharkyClassifyBootImage (BootHdrBuf, BootHdrBuf + SHARKY_GPT_SECTOR_SIZE);
      }
      if (SharkyShouldRefreshActiveUefiSlot (ActiveSlot, ActiveBoot->Attributes, ActiveKind)) {
        NeedRefresh = TRUE;
        RefreshSlot = ActiveSlot;
      }
      break;
    }

    if (NeedRefresh && (RefreshSlot == SharkySlotA || RefreshSlot == SharkySlotB)) {
      for (UINTN I = 0; I < HandleCount; I++) {
        EFI_BLOCK_IO_PROTOCOL *BlkIo = NULL;
        if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo)) ||
            BlkIo == NULL || BlkIo->Media == NULL || !BlkIo->Media->MediaPresent ||
            BlkIo->Media->LogicalPartition || BlkIo->Media->BlockSize != SHARKY_GPT_SECTOR_SIZE ||
            BlkIo->Media->LastBlock < 32ULL) {
          continue;
        }
        if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, 1ULL, SHARKY_GPT_SECTOR_SIZE, PrimHdr))) {
          continue;
        }
        UINT32 Hsz = 0, Npe = 0;
        UINT64 AltLba = 0, Pelba = 0;
        if (!SharkyValidateGptPrimary (PrimHdr, NULL, &Hsz, &Npe, &AltLba, &Pelba)) {
          continue;
        }
        UINT64 EntryBlocks = (((UINT64)Npe * SHARKY_GPT_ENTRY_SIZE) + (SHARKY_GPT_SECTOR_SIZE - 1ULL)) / SHARKY_GPT_SECTOR_SIZE;
        UINTN  EntryBytes  = (UINTN)(EntryBlocks * SHARKY_GPT_SECTOR_SIZE);
        if (Pelba < 2ULL || Pelba + EntryBlocks > BlkIo->Media->LastBlock || EntryBytes > EntriesBufSz) {
          continue;
        }
        if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, Pelba, EntryBytes, Entries))) {
          continue;
        }
        if (!SharkyValidateGptPrimary (PrimHdr, Entries, &Hsz, &Npe, &AltLba, &Pelba)) {
          continue;
        }

        BOOLEAN BakValid = FALSE;
        UINT64  BakPelba = 0ULL;
        if (AltLba > Pelba + EntryBlocks && AltLba <= BlkIo->Media->LastBlock &&
            !EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, AltLba, SHARKY_GPT_SECTOR_SIZE, BakHdr))) {
          if (SharkyValidateGptBackup (BakHdr, AltLba, Pelba, EntryBlocks, Npe, &BakPelba)) {
            BakValid = TRUE;
          }
        }

        UINT32 Modified = SharkyRefreshSlotGptLunInPlace (
                            PrimHdr,
                            Entries,
                            Npe,
                            BakValid ? BakHdr : NULL,
                            RefreshSlot
                            );
        if (Modified == 0U) {
          continue;
        }

        (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, Pelba, EntryBytes, Entries);
        (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, 1ULL, SHARKY_GPT_SECTOR_SIZE, PrimHdr);
        if (BakValid) {
          (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, BakPelba, EntryBytes, Entries);
          (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, AltLba, SHARKY_GPT_SECTOR_SIZE, BakHdr);
        }
        BlkIo->FlushBlocks (BlkIo);
      }
    }
  }

  if (PrimHdr != NULL)    { FreePool (PrimHdr); }
  if (BakHdr != NULL)     { FreePool (BakHdr); }
  if (BootHdrBuf != NULL) { FreePool (BootHdrBuf); }
  if (Entries != NULL)    { FreePool (Entries); }
  FreePool (Handles);
}

STATIC BOOLEAN
ShengPollKey (OUT EFI_INPUT_KEY *Key)
{
  UINTN HandleCount = 0;
  EFI_HANDLE *Handles = NULL;
  if (gST->ConIn != NULL && !EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, Key))) {
    return TRUE;
  }
  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleTextInProtocolGuid, NULL, &HandleCount, &Handles))) {
    BOOLEAN Got = FALSE;
    for (UINTN I = 0; I < HandleCount && !Got; I++) {
      EFI_SIMPLE_TEXT_INPUT_PROTOCOL *In = NULL;
      if (!EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiSimpleTextInProtocolGuid, (VOID **)&In))) {
        if (!EFI_ERROR (In->ReadKeyStroke (In, Key))) {
          Got = TRUE;
        }
      }
    }
    FreePool (Handles);
    return Got;
  }
  return FALSE;
}

/* ---------- Dynamic Multi-OS Discovery ---------- */

typedef enum {
  SharkyActionEfi      = 0,
  SharkyActionHyperOs  = 1,
  SharkyActionFastboot = 2,
  SharkyActionRecovery = 3,
  SharkyActionMacOs    = 4,
  SharkyActionOta      = 5
} SHARKY_ENTRY_ACTION;

/* Detect whether the GPT "linux" partition (macOS UniXNU root) exists on any 4K UFS LUN. */
STATIC BOOLEAN
ShengProbeMacOsSlot (VOID)
{
  UINTN       HandleCount = 0;
  EFI_HANDLE *Handles = NULL;
  BOOLEAN     Found = FALSE;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &HandleCount, &Handles)) ||
      Handles == NULL || HandleCount == 0) {
    return FALSE;
  }
  UINTN  EntriesBufSz = (UINTN)SHARKY_GPT_MAX_ENTRIES * (UINTN)SHARKY_GPT_ENTRY_SIZE;
  UINT8 *PrimHdr = AllocateZeroPool (SHARKY_GPT_SECTOR_SIZE);
  UINT8 *Entries = AllocateZeroPool (EntriesBufSz);
  if (PrimHdr != NULL && Entries != NULL) {
    for (UINTN I = 0; I < HandleCount && !Found; I++) {
      EFI_BLOCK_IO_PROTOCOL *BlkIo = NULL;
      if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo)) ||
          BlkIo == NULL || BlkIo->Media == NULL || !BlkIo->Media->MediaPresent ||
          BlkIo->Media->LogicalPartition || BlkIo->Media->BlockSize != SHARKY_GPT_SECTOR_SIZE ||
          BlkIo->Media->LastBlock < 32ULL) {
        continue;
      }
      if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, 1ULL, SHARKY_GPT_SECTOR_SIZE, PrimHdr))) {
        continue;
      }
      UINT32 Hsz = 0, Npe = 0;
      UINT64 AltLba = 0, Pelba = 0;
      if (!SharkyValidateGptPrimary (PrimHdr, NULL, &Hsz, &Npe, &AltLba, &Pelba)) {
        continue;
      }
      UINT64 EntryBlocks = (((UINT64)Npe * SHARKY_GPT_ENTRY_SIZE) + (SHARKY_GPT_SECTOR_SIZE - 1ULL)) / SHARKY_GPT_SECTOR_SIZE;
      UINTN  EntryBytes  = (UINTN)(EntryBlocks * SHARKY_GPT_SECTOR_SIZE);
      if (Pelba < 2ULL || Pelba + EntryBlocks > BlkIo->Media->LastBlock || EntryBytes > EntriesBufSz) {
        continue;
      }
      if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, Pelba, EntryBytes, Entries))) {
        continue;
      }
      for (UINT32 E = 0; E < Npe; E++) {
        const UINT8 *Ent = Entries + (UINTN)E * SHARKY_GPT_ENTRY_SIZE;
        /* UTF-16LE partition name starts at offset 56: check exact "linux\0" */
        if (Ent[56] == 'l' && Ent[57] == 0 &&
            Ent[58] == 'i' && Ent[59] == 0 &&
            Ent[60] == 'n' && Ent[61] == 0 &&
            Ent[62] == 'u' && Ent[63] == 0 &&
            Ent[64] == 'x' && Ent[65] == 0 &&
            Ent[66] == 0   && Ent[67] == 0) {
          Found = TRUE;
          break;
        }
      }
    }
  }
  if (PrimHdr != NULL) { FreePool (PrimHdr); }
  if (Entries != NULL) { FreePool (Entries); }
  FreePool (Handles);
  return Found;
}

typedef struct {
  SHARKY_ENTRY_ACTION Action;
  CHAR8               Label[SHARKY_MENU_LABEL_MAX];
  EFI_HANDLE          FsHandle;
  UINT32              FsIndex;
  CHAR16              EfiPath[SHARKY_CFG_PATH_CAP];
  CHAR8               EfiPathAscii[SHARKY_CFG_PATH_CAP];
} SHARKY_MENU_ITEM;

typedef struct {
  CHAR8 Label[SHARKY_MENU_LABEL_MAX];
  CHAR8 EfiPath[SHARKY_CFG_PATH_CAP];
} SHARKY_NVRAM_HINT;

STATIC VOID
ShengUtf16ToAscii (IN CONST CHAR16 *Src, OUT CHAR8 *Dst, IN UINTN DstCap)
{
  if (Dst == NULL || DstCap == 0) { return; }
  UINTN I = 0;
  if (Src != NULL) {
    while (Src[I] != L'\0' && I + 1 < DstCap) {
      CHAR16 Ch = Src[I];
      Dst[I] = (Ch >= 0x20 && Ch <= 0x7E) ? (CHAR8)Ch : '?';
      I++;
    }
  }
  Dst[I] = '\0';
}

STATIC VOID
ShengAsciiToUtf16 (IN CONST CHAR8 *Src, OUT CHAR16 *Dst, IN UINTN DstCap)
{
  if (Dst == NULL || DstCap == 0) { return; }
  UINTN I = 0;
  if (Src != NULL) {
    while (Src[I] != '\0' && I + 1 < DstCap) {
      Dst[I] = (CHAR16)(UINT8)Src[I];
      I++;
    }
  }
  Dst[I] = L'\0';
}

STATIC BOOLEAN
ShengFileExistsOnRoot (IN EFI_FILE_PROTOCOL *Root, IN CONST CHAR16 *Path)
{
  EFI_FILE_PROTOCOL *File = NULL;
  if (Root == NULL || Path == NULL || Path[0] == L'\0') { return FALSE; }
  if (!EFI_ERROR (Root->Open (Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0))) {
    File->Close (File);
    return TRUE;
  }
  return FALSE;
}

STATIC UINTN
ShengReadSmallFile (IN EFI_FILE_PROTOCOL *Root, IN CONST CHAR16 *Path, OUT UINT8 *Buf, IN UINTN MaxBytes)
{
  EFI_FILE_PROTOCOL *File = NULL;
  if (Root == NULL || Path == NULL || Buf == NULL || MaxBytes == 0) { return 0; }
  if (EFI_ERROR (Root->Open (Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0))) {
    return 0;
  }
  UINTN ReadSz = MaxBytes;
  EFI_STATUS St = File->Read (File, &ReadSz, Buf);
  File->Close (File);
  return EFI_ERROR (St) ? 0 : ReadSz;
}

/* Read UEFI NVRAM BootOrder + Boot#### descriptions & file paths as dynamic label hints. */
STATIC UINT32
ShengLoadNvramBootHints (OUT SHARKY_NVRAM_HINT *Hints, IN UINT32 MaxHints)
{
  if (Hints == NULL || MaxHints == 0 || gRT == NULL) { return 0U; }
  UINT16 BootOrder[32];
  UINTN  OrderSz = sizeof (BootOrder);
  if (EFI_ERROR (gRT->GetVariable (L"BootOrder", &gEfiGlobalVariableGuid, NULL, &OrderSz, BootOrder))) {
    return 0U;
  }
  UINTN OrderCount = OrderSz / sizeof (UINT16);
  UINT32 Found = 0U;
  UINT8 *OptBuf = AllocatePool (2048);
  if (OptBuf == NULL) { return 0U; }

  for (UINTN I = 0; I < OrderCount && Found < MaxHints; I++) {
    CHAR16 VarName[16];
    UnicodeSPrint (VarName, sizeof (VarName), L"Boot%04X", BootOrder[I]);
    UINTN OptSz = 2048;
    if (EFI_ERROR (gRT->GetVariable (VarName, &gEfiGlobalVariableGuid, NULL, &OptSz, OptBuf)) || OptSz < 10) {
      continue;
    }
    UINT16 FpLen = *(UINT16 *)(OptBuf + 4);
    CONST CHAR16 *Desc = (CONST CHAR16 *)(OptBuf + 6);
    UINTN DescChars = 0;
    while ((6 + (DescChars + 1) * 2) <= OptSz && Desc[DescChars] != L'\0') {
      DescChars++;
    }
    UINTN DpOff = 6 + (DescChars + 1) * 2;
    if (DescChars == 0 || DpOff + FpLen > OptSz) {
      continue;
    }
    /* Walk EFI_DEVICE_PATH nodes looking for MEDIA_FILEPATH_DP (Type=4, SubType=4) */
    UINTN Pos = DpOff;
    UINTN End = DpOff + FpLen;
    while (Pos + 4 <= End) {
      UINT8  Type = OptBuf[Pos + 0];
      UINT8  Sub  = OptBuf[Pos + 1];
      UINT16 Len  = *(UINT16 *)(OptBuf + Pos + 2);
      if (Len < 4 || Pos + Len > End || Type == 0x7F) {
        break;
      }
      if (Type == 4 && Sub == 4 && Len > 6) {
        ShengUtf16ToAscii (Desc, Hints[Found].Label, sizeof (Hints[Found].Label));
        ShengUtf16ToAscii ((CONST CHAR16 *)(OptBuf + Pos + 4), Hints[Found].EfiPath, sizeof (Hints[Found].EfiPath));
        if (Hints[Found].Label[0] != '\0' && Hints[Found].EfiPath[0] != '\0') {
          Found++;
        }
        break;
      }
      Pos += Len;
    }
  }
  FreePool (OptBuf);
  return Found;
}

STATIC CONST CHAR8 *
ShengFindNvramLabelForPath (IN CONST SHARKY_NVRAM_HINT *Hints, IN UINT32 HintCount, IN CONST CHAR8 *EfiPath)
{
  for (UINT32 I = 0; I < HintCount; I++) {
    CONST CHAR8 *Hp = Hints[I].EfiPath;
    CONST CHAR8 *Ep = EfiPath;
    if (Hp[0] == '\\') { Hp++; }
    if (Ep[0] == '\\') { Ep++; }
    if (SharkyStrCaseEq (Hp, Ep)) {
      return Hints[I].Label;
    }
  }
  return NULL;
}

STATIC BOOLEAN
ShengHasEfiPathAlready (IN CONST SHARKY_MENU_ITEM *Items, IN UINT32 Count, IN CONST CHAR8 *EfiPath)
{
  CONST CHAR8 *Ep = (EfiPath[0] == '\\') ? (EfiPath + 1) : EfiPath;
  for (UINT32 I = 0; I < Count; I++) {
    if (Items[I].Action != SharkyActionEfi) { continue; }
    CONST CHAR8 *Ip = (Items[I].EfiPathAscii[0] == '\\') ? (Items[I].EfiPathAscii + 1) : Items[I].EfiPathAscii;
    if (SharkyStrCaseEq (Ip, Ep)) {
      return TRUE;
    }
  }
  return FALSE;
}

STATIC VOID
ShengAddEfiEntry (
  IN OUT SHARKY_MENU_ITEM *Items,
  IN OUT UINT32           *Count,
  IN     UINT32            MaxItems,
  IN     EFI_HANDLE        FsHandle,
  IN     UINT32            FsIndex,
  IN     CONST CHAR8      *Label,
  IN     CONST CHAR8      *EfiPathAscii
  )
{
  if (*Count >= MaxItems || Label == NULL || Label[0] == '\0' || EfiPathAscii == NULL || EfiPathAscii[0] == '\0') {
    return;
  }
  if (ShengHasEfiPathAlready (Items, *Count, EfiPathAscii)) {
    return;
  }
  SHARKY_MENU_ITEM *It = &Items[*Count];
  ZeroMem (It, sizeof (*It));
  It->Action   = SharkyActionEfi;
  It->FsHandle = FsHandle;
  It->FsIndex  = FsIndex;
  SharkyCopyLabel (It->Label, sizeof (It->Label), Label);
  SharkyStrCopy (It->EfiPathAscii, sizeof (It->EfiPathAscii), EfiPathAscii);
  ShengAsciiToUtf16 (EfiPathAscii, It->EfiPath, SHARKY_CFG_PATH_CAP);
  (*Count)++;
}

/* Score candidate .efi binary names inside \EFI\<Vendor>\ (higher = better primary bootloader). */
STATIC UINT32
ShengScoreEfiBinary (IN CONST CHAR8 *Name)
{
  if (!SharkyStrEndsWithCase (Name, ".efi")) { return 0U; }
  /* Skip helper/fallback/memory-test utilities */
  if (SharkyStrCaseEq (Name, "fbaa64.efi") || SharkyStrCaseEq (Name, "mmaa64.efi") ||
      SharkyStrCaseContains (Name, "memtest") || SharkyStrCaseContains (Name, "bootmgr")) {
    return 0U;
  }
  if (SharkyStrCaseEq (Name, "bootmgfw.efi"))         { return 100U; }
  if (SharkyStrCaseEq (Name, "shimaa64.efi"))         { return 90U; }
  if (SharkyStrCaseEq (Name, "grubaa64.efi"))         { return 85U; }
  if (SharkyStrCaseEq (Name, "systemd-bootaa64.efi")) { return 80U; }
  if (SharkyStrCaseEq (Name, "refind_aa64.efi"))      { return 75U; }
  if (SharkyStrCaseEq (Name, "bootaa64.efi"))         { return 70U; }
  if (SharkyStrCaseContains (Name, "grub"))           { return 60U; }
  if (SharkyStrCaseContains (Name, "shim"))           { return 55U; }
  return 20U;
}

/* Find the best primary .efi file inside an open directory handle. */
STATIC BOOLEAN
ShengFindBestEfiInDir (IN EFI_FILE_PROTOCOL *Dir, OUT CHAR8 *OutFileName, IN UINT32 Cap)
{
  if (Dir == NULL || OutFileName == NULL || Cap == 0) { return FALSE; }
  OutFileName[0] = '\0';
  UINT32 BestScore = 0U;
  UINTN  InfoCap = 512;
  UINT8 *InfoBuf = AllocatePool (InfoCap);
  if (InfoBuf == NULL) { return FALSE; }

  for (UINT32 Guard = 0; Guard < 64U; Guard++) {
    UINTN Sz = InfoCap;
    EFI_STATUS St = Dir->Read (Dir, &Sz, InfoBuf);
    if (EFI_ERROR (St) || Sz == 0) { break; }
    EFI_FILE_INFO *Info = (EFI_FILE_INFO *)InfoBuf;
    if ((Info->Attribute & EFI_FILE_DIRECTORY) != 0) { continue; }
    CHAR8 Name[64];
    ShengUtf16ToAscii (Info->FileName, Name, sizeof (Name));
    UINT32 Score = ShengScoreEfiBinary (Name);
    if (Score > BestScore) {
      BestScore = Score;
      SharkyStrCopy (OutFileName, Cap, Name);
    }
  }
  FreePool (InfoBuf);
  return (BestScore > 0U);
}

/* Detect installed RAM capacity in GiB for top-right device info pill (8 / 12 / 16 GB). */
STATIC UINT32
ShengDetectRamGb (VOID)
{
  UINTN MapSize = 0, MapKey = 0, DescSize = 0;
  UINT32 DescVer = 0;
  UINT64 TotalBytes = 0;
  if (gBS->GetMemoryMap (&MapSize, NULL, &MapKey, &DescSize, &DescVer) == EFI_BUFFER_TOO_SMALL && MapSize > 0) {
    MapSize += 4096U;
    EFI_MEMORY_DESCRIPTOR *Map = AllocatePool (MapSize);
    if (Map != NULL) {
      if (!EFI_ERROR (gBS->GetMemoryMap (&MapSize, Map, &MapKey, &DescSize, &DescVer)) && DescSize > 0) {
        UINTN Count = MapSize / DescSize;
        for (UINTN i = 0; i < Count; i++) {
          EFI_MEMORY_DESCRIPTOR *D = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Map + i * DescSize);
          if (D->PhysicalStart >= 0x80000000ULL && D->NumberOfPages < (32ULL << 18) &&
              (D->Type == EfiConventionalMemory || D->Type == EfiBootServicesCode ||
               D->Type == EfiBootServicesData   || D->Type == EfiLoaderCode ||
               D->Type == EfiLoaderData)) {
            TotalBytes += D->NumberOfPages * 4096ULL;
          }
        }
      }
      FreePool (Map);
    }
  }
  /* 12 GiB tablets expose ~10.8..11.9 GiB usable RAM; 16 GiB tablets expose ~14.5..15.9 GiB. */
  UINT64 TotalMib = TotalBytes >> 20;
  DEBUG ((DEBUG_ERROR, "[RAM] usable=%Lu MiB\n", TotalMib));
  if (TotalMib >= 13800ULL) { return 16U; }
  if (TotalMib >= 9200ULL)  { return 12U; }
  if (TotalMib >= 5500ULL)  { return 8U; }
#if defined(SHENG_16GB_MEMORY_MAP)
  return 16U;
#elif defined(SHENG_12GB_MEMORY_MAP)
  return 12U;
#else
  return 8U;
#endif
}

/* Read ARM64 hardware generic timer in microseconds for jitter-free 60fps animation pacing. */
STATIC UINT64
ShengNowUs (VOID)
{
  UINT64 Freq = 0, Cnt = 0;
  __asm__ volatile ("mrs %0, cntfrq_el0" : "=r"(Freq));
  __asm__ volatile ("isb\n\tmrs %0, cntpct_el0" : "=r"(Cnt));
  if (Freq == 0ULL) { Freq = 19200000ULL; }
  return (Cnt * 1000000ULL) / Freq;
}

/* Silky ease-out quintic in 0..256 fixed point: 1 - (1 - t)^5 for ultra-smooth deceleration. */
STATIC UINT32
ShengEaseOut256 (UINT32 T256)
{
  if (T256 >= 256U) { return 256U; }
  UINT64 Inv = (UINT64)(256U - T256);
  UINT64 Sq  = (Inv * Inv) >> 8;
  UINT64 P4  = (Sq * Sq) >> 8;
  UINT64 P5  = (P4 * Inv) >> 8;
  return (P5 >= 256ULL) ? 0U : (UINT32)(256ULL - P5);
}

/* Pre-decoded System OS 77 wallpaper buffer shared between early splash and boot menu */
STATIC UINT32              *gShengPreBgBuf = NULL;
STATIC UINT32               gShengPreBgW   = 0U;
STATIC UINT32               gShengPreBgH   = 0U;
STATIC SHARKY_PIXEL_FORMAT  gShengPreBgFmt = SharkyPixelBgrx;

/* Full-screen GOP System OS77 Glass Boot Menu with embedded wallpaper, sliding highlight,
 * radial fan-out Fastboot/Recovery gear menu, NT36532E touch + hardware key dual input. */
STATIC UINT32
ShengShowDynamicBootMenu (
  IN CONST SHARKY_MENU_ITEM *Items,
  IN UINT32                  ItemCount,
  IN UINT32                  DefaultIndex,
  IN UINT32                  TimeoutSec,
  IN BOOLEAN                 AutoBootImmediate
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop = ShengLocateGop ();
  if (ItemCount == 0U) {
    ShengClearScreenToBlack (Gop);
    return 0U;
  }
  if (DefaultIndex >= ItemCount) {
    DefaultIndex = 0U;
  }
  if (AutoBootImmediate) {
    if (gShengPreBgBuf != NULL) { FreePool (gShengPreBgBuf); gShengPreBgBuf = NULL; }
    ShengClearScreenToBlack (Gop);
    return DefaultIndex;
  }

  /* Split OS items (displayed in bottom-left glass card) from OTA/Recovery/Fastboot (bottom-right gear radial fan). */
  UINT32 OsIndices[SHARKY_MENU_MAX_ITEMS];
  CONST CHAR8 *OsLabels[SHARKY_MENU_MAX_ITEMS];
  UINT32 OsCount = 0U;
  UINT32 RecoveryIdx = 0xFFFFFFFFU;
  UINT32 FastbootIdx = 0xFFFFFFFFU;
  UINT32 OtaIdx      = 0xFFFFFFFFU;

  for (UINT32 I = 0U; I < ItemCount; I++) {
    if (Items[I].Action == SharkyActionRecovery && RecoveryIdx == 0xFFFFFFFFU) {
      RecoveryIdx = I;
    } else if (Items[I].Action == SharkyActionFastboot && FastbootIdx == 0xFFFFFFFFU) {
      FastbootIdx = I;
    } else if (Items[I].Action == SharkyActionOta && OtaIdx == 0xFFFFFFFFU) {
      OtaIdx = I;
    } else if (OsCount < SHARKY_MENU_MAX_ITEMS) {
      OsIndices[OsCount] = I;
      OsLabels[OsCount]  = Items[I].Label;
      OsCount++;
    }
  }
  if (OsCount == 0U) {
    for (UINT32 I = 0U; I < ItemCount && OsCount < SHARKY_MENU_MAX_ITEMS; I++) {
      OsIndices[OsCount] = I;
      OsLabels[OsCount]  = Items[I].Label;
      OsCount++;
    }
  }

  UINT32 SelectedOs = 0U;
  for (UINT32 I = 0U; I < OsCount; I++) {
    if (OsIndices[I] == DefaultIndex) {
      SelectedOs = I;
      break;
    }
  }

  if (gST != NULL && gST->ConOut != NULL) {
    gST->ConOut->EnableCursor (gST->ConOut, FALSE);
  }

  for (UINTN Drain = 0; Drain < 16; Drain++) {
    EFI_INPUT_KEY Junk;
    if (!ShengPollKey (&Junk)) { break; }
  }

  SHARKY_FB Fb;
  ZeroMem (&Fb, sizeof (Fb));
  BOOLEAN UseGop = FALSE;
  BOOLEAN UseBltOnly = FALSE;
  UINT32 *BltBuf  = NULL;
  UINT32 *BgBuf   = NULL;
  UINT32 *BlurBuf = NULL;

  if (Gop != NULL && Gop->Mode != NULL && Gop->Mode->Info != NULL &&
      Gop->Mode->Info->HorizontalResolution > 0 && Gop->Mode->Info->VerticalResolution > 0) {
    UINT32 Width  = Gop->Mode->Info->HorizontalResolution;
    UINT32 Height = Gop->Mode->Info->VerticalResolution;
    UINT32 Stride = Gop->Mode->Info->PixelsPerScanLine;
    if (Stride < Width) { Stride = Width; }

    BOOLEAN DirectOk = FALSE;
    SHARKY_PIXEL_FORMAT PixFmt = SharkyPixelBgrx;
    if (Gop->Mode->FrameBufferBase != 0 &&
        Gop->Mode->FrameBufferSize >= (UINTN)Height * (UINTN)Stride * sizeof (UINT32)) {
      if (Gop->Mode->Info->PixelFormat == PixelBlueGreenRedReserved8BitPerColor) {
        PixFmt   = SharkyPixelBgrx;
        DirectOk = TRUE;
      } else if (Gop->Mode->Info->PixelFormat == PixelRedGreenBlueReserved8BitPerColor) {
        PixFmt   = SharkyPixelRgbx;
        DirectOk = TRUE;
      } else if (Gop->Mode->Info->PixelFormat == PixelBitMask) {
        if (Gop->Mode->Info->PixelInformation.RedMask == 0x000000FFU &&
            Gop->Mode->Info->PixelInformation.GreenMask == 0x0000FF00U &&
            Gop->Mode->Info->PixelInformation.BlueMask == 0x00FF0000U) {
          PixFmt   = SharkyPixelRgbx;
          DirectOk = TRUE;
        } else if (Gop->Mode->Info->PixelInformation.BlueMask == 0x000000FFU &&
                   Gop->Mode->Info->PixelInformation.GreenMask == 0x0000FF00U &&
                   Gop->Mode->Info->PixelInformation.RedMask == 0x00FF0000U) {
          PixFmt   = SharkyPixelBgrx;
          DirectOk = TRUE;
        }
      }
    }

    if (DirectOk) {
      BltBuf    = AllocatePool ((UINTN)Height * (UINTN)Stride * sizeof (UINT32));
      Fb.Pixels = (BltBuf != NULL) ? BltBuf : (UINT32 *)(UINTN)Gop->Mode->FrameBufferBase;
      Fb.Width  = Width;
      Fb.Height = Height;
      Fb.Stride = Stride;
      Fb.Format = PixFmt;
      UseGop    = TRUE;
    } else if (Gop->Blt != NULL) {
      BltBuf = AllocatePool ((UINTN)Width * (UINTN)Height * sizeof (UINT32));
      if (BltBuf != NULL) {
        Fb.Pixels  = BltBuf;
        Fb.Width   = Width;
        Fb.Height  = Height;
        Fb.Stride  = Width;
        Fb.Format  = SharkyPixelBgrx;
        UseGop     = TRUE;
        UseBltOnly = TRUE;
      }
    }
  }

  SHARKY_MENU_LAYOUT Layout;
  SHARKY_GLASS_CTX   Glass;
  ZeroMem (&Layout, sizeof (Layout));
  ZeroMem (&Glass, sizeof (Glass));

  UINT32  RamGb = ShengDetectRamGb ();
  BOOLEAN Countdown = (TimeoutSec > 0U);
  UINT32  ElapsedSlices = 0U;
  UINT32  TotalSlices = TimeoutSec * 250U; /* ~4ms per poll slice (~240 Hz touch cadence) */

  /* UI Focus & Animation State:
   *   FocusMode: 0 = OS card (SelectedOs), 1 = Gear button, 2 = Fan Fastboot, 3 = Fan Recovery */
  UINT32  FocusMode = 0U;
  BOOLEAN FanOpen   = FALSE;
  UINT32  FanProg   = 0U; /* 0..256 */
  INT32   CurHlY256 = 0;

  if (UseGop) {
    SharkyComputeLayoutEx (Fb.Width, Fb.Height, OsCount, OsLabels, RamGb, &Layout);
    CurHlY256 = Layout.CardRect[SelectedOs].Y << 8;

    UINTN BgBytes = (UINTN)Fb.Width * (UINTN)Fb.Height * sizeof (UINT32);
    BlurBuf = AllocatePool (BgBytes);
    if (gShengPreBgBuf != NULL &&
        gShengPreBgW == Fb.Width &&
        gShengPreBgH == Fb.Height &&
        gShengPreBgFmt == Fb.Format) {
      /* Reuse the exact full-3K wallpaper already displayed during early boot (zero double-decode, seamless fade-in!) */
      BgBuf          = gShengPreBgBuf;
      gShengPreBgBuf = NULL;
      gShengPreBgW   = 0U;
      gShengPreBgH   = 0U;
      SharkyGlassPrepareFromBg (&Glass, &Fb, &Layout, BgBuf, BlurBuf);
    } else {
      if (gShengPreBgBuf != NULL) {
        FreePool (gShengPreBgBuf);
        gShengPreBgBuf = NULL;
      }
      BgBuf = AllocatePool (BgBytes);
      UINT8 *JpgTmp = AllocatePool ((UINTN)SHARKY_WALLPAPER_WIDTH * (UINTN)SHARKY_WALLPAPER_HEIGHT * 3U);
      if (BgBuf != NULL) {
        SharkyGlassPrepare (&Glass, &Fb, &Layout, BgBuf, BlurBuf, JpgTmp);
      }
      if (JpgTmp != NULL) {
        FreePool (JpgTmp);
      }
    }

    /* Smooth 6-frame glass card fade-in directly over the already-displayed wallpaper */
    for (UINT32 Step = 1U; Step <= 6U; Step++) {
      UINT32 Alpha = (Step == 6U) ? 255U : ((Step * 255U) / 6U);
      SharkyGlassRenderFull (&Fb, &Glass, &Layout, (INT32)SelectedOs, CurHlY256, 0U, 0U, 0U, Alpha);
      ShengPresentMenu (Gop, &Fb, UseBltOnly, NULL);
      if (Step < 6U) { gBS->Stall (10000); }
    }
  } else if (gST != NULL && gST->ConOut != NULL) {
    gST->ConOut->ClearScreen (gST->ConOut);
    Print (L"\r\n  System OS 77\r\n\r\n");
    for (UINT32 I = 0U; I < OsCount; I++) {
      Print (L"  %s %a\r\n", (I == SelectedOs) ? L">" : L" ", OsLabels[I]);
    }
  }

  /* Bring up NT36532E bare-metal touch AFTER screen is visible (silent fallback if unavailable) */
  SHENG_TOUCH_CTX Touch;
  ZeroMem (&Touch, sizeof (Touch));
  if (UseGop) {
    (VOID)ShengTouchStart (&Touch, Fb.Width, Fb.Height);
  }

  UINT32 ChosenReturnIdx = OsIndices[SelectedOs];

  for (;;) {
    BOOLEAN NeedAnimateCard = FALSE;
    BOOLEAN NeedAnimateFan  = FALSE;
    UINT32  PrevSelectedOs  = SelectedOs;
    INT32   FromHlY256      = CurHlY256;
    UINT32  FromFanProg     = FanProg;
    BOOLEAN TargetFanOpen   = FanOpen;

    /* 1. Poll bare-metal NT36532E touch tap (drain up to 2 queued frames per tick) */
    INT32 TapX = 0, TapY = 0;
    BOOLEAN GotTap = FALSE;
    if (UseGop && Touch.Ready) {
      for (UINT32 PollTry = 0U; PollTry < 2U && !GotTap; PollTry++) {
        GotTap = ShengTouchPollTap (&Touch, &TapX, &TapY);
      }
    }
    if (GotTap) {
      Countdown = FALSE;
      INT32 Hit = SharkyMenuHitTest (&Layout, TapX, TapY, FanOpen ? 1U : 0U);
      if (Hit >= 0 && (UINT32)Hit < OsCount) {
        if (FanOpen) {
          TargetFanOpen  = FALSE;
          NeedAnimateFan = TRUE;
        }
        if (FocusMode == 0U && SelectedOs == (UINT32)Hit) {
          /* Tactile confirm pulse (3 frames ~28ms) before booting active OS */
          for (UINT32 p = 1U; p <= 3U; p++) {
            SharkyGlassRenderCardAreaEx (&Fb, &Glass, &Layout, (INT32)SelectedOs, (INT32)SelectedOs, 256U, CurHlY256, (p * 255U) / 3U, 255U);
            ShengPresentMenu (Gop, &Fb, UseBltOnly, &Layout.CardsBounds);
            gBS->Stall (9000);
          }
          ChosenReturnIdx = OsIndices[SelectedOs];
          goto chosen;
        }
        SelectedOs      = (UINT32)Hit;
        FocusMode       = 0U;
        NeedAnimateCard = TRUE;
      } else if (Hit == SHARKY_HIT_GEAR) {
        TargetFanOpen  = !FanOpen;
        FocusMode      = TargetFanOpen ? 4U : 0U;
        NeedAnimateFan = TRUE;
      } else if (Hit == SHARKY_HIT_OTA && OtaIdx != 0xFFFFFFFFU) {
        SharkyGlassRenderFanArea (&Fb, &Glass, &Layout, 256U, 0U, 3U, 255U);
        ShengPresentMenu (Gop, &Fb, UseBltOnly, &Layout.FanDirtyBounds);
        gBS->Stall (28000);
        ChosenReturnIdx = OtaIdx;
        goto chosen;
      } else if (Hit == SHARKY_HIT_FASTBOOT && FastbootIdx != 0xFFFFFFFFU) {
        SharkyGlassRenderFanArea (&Fb, &Glass, &Layout, 256U, 0U, 1U, 255U);
        ShengPresentMenu (Gop, &Fb, UseBltOnly, &Layout.FanDirtyBounds);
        gBS->Stall (28000);
        ChosenReturnIdx = FastbootIdx;
        goto chosen;
      } else if (Hit == SHARKY_HIT_RECOVERY && RecoveryIdx != 0xFFFFFFFFU) {
        SharkyGlassRenderFanArea (&Fb, &Glass, &Layout, 256U, 0U, 2U, 255U);
        ShengPresentMenu (Gop, &Fb, UseBltOnly, &Layout.FanDirtyBounds);
        gBS->Stall (28000);
        ChosenReturnIdx = RecoveryIdx;
        goto chosen;
      } else if (Hit == SHARKY_HIT_NONE && FanOpen) {
        TargetFanOpen   = FALSE;
        FocusMode       = 0U;
        NeedAnimateFan  = TRUE;
      }
    }

    /* 2. Poll hardware volume/power keys & external keyboard */
    EFI_INPUT_KEY Key;
    if (ShengPollKey (&Key)) {
      Countdown = FALSE;
      if (Key.ScanCode == SCAN_UP || Key.ScanCode == SCAN_LEFT) {
        if (FanOpen) {
          FocusMode = (FocusMode == 4U) ? 2U : ((FocusMode == 2U) ? 3U : ((FocusMode == 3U) ? 1U : 4U));
          NeedAnimateFan = TRUE;
        } else if (FocusMode == 1U) {
          FocusMode = 0U;
          SelectedOs = OsCount - 1U;
          NeedAnimateCard = TRUE;
          NeedAnimateFan  = TRUE;
        } else if (SelectedOs > 0U) {
          SelectedOs--;
          NeedAnimateCard = TRUE;
        } else {
          FocusMode = 1U;
          NeedAnimateCard = TRUE;
          NeedAnimateFan  = TRUE;
        }
      } else if (Key.ScanCode == SCAN_DOWN || Key.ScanCode == SCAN_RIGHT) {
        if (FanOpen) {
          FocusMode = (FocusMode == 4U) ? 1U : ((FocusMode == 1U) ? 3U : ((FocusMode == 3U) ? 2U : 4U));
          NeedAnimateFan = TRUE;
        } else if (FocusMode == 1U) {
          FocusMode = 0U;
          SelectedOs = 0U;
          NeedAnimateCard = TRUE;
          NeedAnimateFan  = TRUE;
        } else if (SelectedOs + 1U < OsCount) {
          SelectedOs++;
          NeedAnimateCard = TRUE;
        } else {
          FocusMode = 1U;
          NeedAnimateCard = TRUE;
          NeedAnimateFan  = TRUE;
        }
      } else if (Key.ScanCode == SCAN_ESC && FanOpen) {
        TargetFanOpen   = FALSE;
        FocusMode       = 0U;
        NeedAnimateFan  = TRUE;
        NeedAnimateCard = TRUE;
      } else if (Key.UnicodeChar == CHAR_CARRIAGE_RETURN || Key.UnicodeChar == L'\n') {
        if (FocusMode == 0U) {
          ChosenReturnIdx = OsIndices[SelectedOs];
          goto chosen;
        } else if (FocusMode == 1U) {
          TargetFanOpen   = !FanOpen;
          FocusMode       = TargetFanOpen ? 4U : 0U;
          NeedAnimateFan  = TRUE;
          NeedAnimateCard = TRUE;
        } else if (FocusMode == 4U && OtaIdx != 0xFFFFFFFFU) {
          ChosenReturnIdx = OtaIdx;
          goto chosen;
        } else if (FocusMode == 2U && FastbootIdx != 0xFFFFFFFFU) {
          ChosenReturnIdx = FastbootIdx;
          goto chosen;
        } else if (FocusMode == 3U && RecoveryIdx != 0xFFFFFFFFU) {
          ChosenReturnIdx = RecoveryIdx;
          goto chosen;
        }
      }
    }

    /* 3. Silky 120fps-class dirty-rect animations (16 frames, quintic ease-out + cross-fade + fan bloom) */
    if (UseGop && (NeedAnimateCard || NeedAnimateFan)) {
      INT32  TargetHlY256 = Layout.CardRect[SelectedOs].Y << 8;
      UINT32 TargetFanP   = TargetFanOpen ? 256U : 0U;
      UINT32 Frames       = ((FromHlY256 != TargetHlY256) || (FromFanProg != TargetFanP)) ? 16U : 1U;

      for (UINT32 f = 1U; f <= Frames; f++) {
        UINT64 FrameT0 = ShengNowUs ();
        UINT32 T256 = (Frames == 1U) ? 256U : ShengEaseOut256 ((f * 256U) / Frames);
        if (NeedAnimateCard) {
          CurHlY256 = FromHlY256 + (INT32)(((INT64)(TargetHlY256 - FromHlY256) * (INT64)T256) >> 8);
          SharkyGlassRenderCardAreaEx (&Fb, &Glass, &Layout, (INT32)SelectedOs, (INT32)PrevSelectedOs, T256, CurHlY256, 0U, 255U);
          ShengPresentMenu (Gop, &Fb, UseBltOnly, &Layout.CardsBounds);
        }
        if (NeedAnimateFan) {
          FanProg = (UINT32)((INT32)FromFanProg + (INT32)(((INT64)((INT32)TargetFanP - (INT32)FromFanProg) * (INT64)T256) >> 8));
          UINT32 FanSel = (FocusMode == 2U) ? 1U : ((FocusMode == 3U) ? 2U : ((FocusMode == 4U) ? 3U : 0U));
          SharkyGlassRenderFanArea (&Fb, &Glass, &Layout, FanProg, (FocusMode == 1U) ? 1U : 0U, FanSel, 255U);
          ShengPresentMenu (Gop, &Fb, UseBltOnly, &Layout.FanDirtyBounds);
        }
        if (f < Frames) {
          UINT64 ElapsedUs = ShengNowUs () - FrameT0;
          if (ElapsedUs < 8300ULL) {
            gBS->Stall ((UINTN)(8300ULL - ElapsedUs)); /* target ~120fps silky pacing */
          }
        }
      }
      CurHlY256 = TargetHlY256;
      FanOpen   = TargetFanOpen;
      FanProg   = TargetFanP;
      if (Touch.Ready) {
        ShengTouchDrain (&Touch);
      }
    } else if (!UseGop && NeedAnimateCard && gST != NULL && gST->ConOut != NULL) {
      gST->ConOut->ClearScreen (gST->ConOut);
      Print (L"\r\n  System OS 77\r\n\r\n");
      for (UINT32 I = 0U; I < OsCount; I++) {
        Print (L"  %s %a\r\n", (I == SelectedOs) ? L">" : L" ", OsLabels[I]);
      }
    }

    gBS->Stall (4000); /* 4ms (~240 Hz touch poll cadence) */

    if (Countdown) {
      ElapsedSlices++;
      if (ElapsedSlices >= TotalSlices) {
        ChosenReturnIdx = OsIndices[SelectedOs];
        goto chosen;
      }
    }
  }

chosen:
  ShengTouchStop (&Touch);
  if (BlurBuf != NULL) { FreePool (BlurBuf); BlurBuf = NULL; }
  if (BgBuf   != NULL) { FreePool (BgBuf);   BgBuf   = NULL; }
  if (BltBuf  != NULL) { FreePool (BltBuf);  BltBuf  = NULL; }

  ShengClearScreenToBlack (Gop);
  return ChosenReturnIdx;
}

STATIC UINTN
ShengCountProtocol (IN EFI_GUID *Guid)
{
  UINTN       Count = 0;
  EFI_HANDLE  *Handles = NULL;
  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, Guid, NULL, &Count, &Handles))) {
    if (Handles != NULL) { FreePool (Handles); }
    return Count;
  }
  return 0;
}

STATIC VOID
ShengFlushLogs (IN EFI_FILE_PROTOCOL *Root, IN UINT32 FsIdx, IN CONST CHAR16 *BootPath, IN UINTN UfsCount, IN UINTN BlkCount)
{
  EFI_FILE_PROTOCOL *LogFile = NULL;
  if (!EFI_ERROR (Root->Open (Root, &LogFile, L"\\uefi_boot.log",
      EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0))) {
    CHAR8 Msg[192];
    UINTN Len = AsciiSPrint (Msg, sizeof (Msg),
      "ShengUEFI: FS=%u Boot=%s UFS=%u BLK=%u\r\n",
      FsIdx, BootPath, (UINT32)UfsCount, (UINT32)BlkCount);
    LogFile->Write (LogFile, &Len, Msg);
    LogFile->Flush (LogFile);
    LogFile->Close (LogFile);
  }
  volatile UINT32 *LogHdr = (volatile UINT32 *)(UINTN)0xA7605000ULL;
  if (LogHdr[0] == 0x474C4853U && LogHdr[1] > 0U) {
    UINT32 Total = LogHdr[1];
    UINT8 *LogRing = (UINT8 *)(UINTN)0xA7605010ULL;
    UINTN DumpLen = (Total > 0x6FF0U) ? 0x6FF0U : (UINTN)Total;
    UINT8 *Flat = AllocatePool (DumpLen);
    if (Flat != NULL) {
      UINT32 Start = (Total > 0x6FF0U) ? (Total % 0x6FF0U) : 0U;
      for (UINTN k = 0; k < DumpLen; k++) {
        Flat[k] = LogRing[(Start + k) % 0x6FF0U];
      }
      EFI_FILE_PROTOCOL *RingFile = NULL;
      if (!EFI_ERROR (Root->Open (Root, &RingFile, L"\\uefi_ring.log",
          EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0))) {
        UINTN WLen = DumpLen;
        RingFile->Write (RingFile, &WLen, Flat);
        RingFile->Flush (RingFile);
        RingFile->Close (RingFile);
      }
      FreePool (Flat);
    }
  }
}

/* Render the crisp full-resolution System OS 77 wallpaper immediately on UEFI entry
 * (replaces the old Silicium splash while UFS/GPT/OS discovery runs, then seamlessly
 * hands the decoded buffer to ShengShowDynamicBootMenu so glass cards fade in with zero flash). */
STATIC VOID
ShengDrawWallpaperSplash (VOID)
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop = ShengLocateGop ();
  if (Gop == NULL || Gop->Mode == NULL || Gop->Mode->Info == NULL) { return; }
  UINT32 W = Gop->Mode->Info->HorizontalResolution;
  UINT32 H = Gop->Mode->Info->VerticalResolution;
  UINT32 Stride = Gop->Mode->Info->PixelsPerScanLine;
  if (W == 0U || H == 0U) { return; }
  if (Stride < W) { Stride = W; }

  BOOLEAN UseBltOnly = FALSE;
  SHARKY_PIXEL_FORMAT PixFmt = SharkyPixelBgrx;
  if (Gop->Mode->FrameBufferBase != 0 &&
      Gop->Mode->FrameBufferSize >= (UINTN)H * (UINTN)Stride * sizeof (UINT32) &&
      Gop->Mode->Info->PixelFormat != PixelBltOnly) {
    if (Gop->Mode->Info->PixelFormat == PixelRedGreenBlueReserved8BitPerColor) {
      PixFmt = SharkyPixelRgbx;
    } else if (Gop->Mode->Info->PixelFormat == PixelBitMask &&
               Gop->Mode->Info->PixelInformation.RedMask == 0x000000FFU &&
               Gop->Mode->Info->PixelInformation.BlueMask == 0x00FF0000U) {
      PixFmt = SharkyPixelRgbx;
    }
  } else if (Gop->Blt != NULL) {
    UseBltOnly = TRUE;
  } else {
    return;
  }

  UINTN BgBytes = (UINTN)W * (UINTN)H * sizeof (UINT32);
  UINT32 *BgBuf = AllocatePool (BgBytes);
  UINT8  *JpgTmp = AllocatePool ((UINTN)SHARKY_WALLPAPER_WIDTH * (UINTN)SHARKY_WALLPAPER_HEIGHT * 3U);
  if (BgBuf == NULL) {
    if (JpgTmp != NULL) { FreePool (JpgTmp); }
    return;
  }

  SharkyGlassDecodeWallpaper (BgBuf, W, H, PixFmt, JpgTmp);
  if (JpgTmp != NULL) { FreePool (JpgTmp); }

  if (UseBltOnly) {
    SHARKY_FB Fb;
    ZeroMem (&Fb, sizeof (Fb));
    Fb.Pixels = BgBuf;
    Fb.Width  = W;
    Fb.Height = H;
    Fb.Stride = W;
    Fb.Format = PixFmt;
    ShengPresentMenu (Gop, &Fb, TRUE, NULL);
  } else {
    UINT32 *HwFb = (UINT32 *)(UINTN)Gop->Mode->FrameBufferBase;
    if (HwFb != NULL) {
      UINTN RowBytes = (UINTN)W * sizeof (UINT32);
      for (UINT32 Row = 0U; Row < H; Row++) {
        CopyMem (HwFb + (UINTN)Row * (UINTN)Stride, BgBuf + (UINTN)Row * (UINTN)W, RowBytes);
      }
      WriteBackDataCacheRange (HwFb, (UINTN)H * (UINTN)Stride * sizeof (UINT32));
    }
  }

  if (gShengPreBgBuf != NULL) { FreePool (gShengPreBgBuf); }
  gShengPreBgBuf = BgBuf;
  gShengPreBgW   = W;
  gShengPreBgH   = H;
  gShengPreBgFmt = PixFmt;
}

/* Disarm ShengBootGuardDxe's early GOP->Blt logo suppressor and restore original GOP->Blt
 * now that DisplayBootGraphic(BG_SYSTEM_LOGO) has finished and System OS 77 owns the screen. */
STATIC VOID
ShengDisarmGopLogoGuard (VOID)
{
  typedef struct {
    UINT32                           Count;
    BOOLEAN                          Armed;
    EFI_GRAPHICS_OUTPUT_PROTOCOL    *Gops[4U];
    EFI_GRAPHICS_OUTPUT_PROTOCOL_BLT OrigBlts[4U];
  } SHENG_GOP_GUARD_VIEW;

  EFI_GUID GuardGuid = {
    0x77c0ffee, 0x54e9, 0x4b00, { 0x88, 0x77, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06 }
  };
  SHENG_GOP_GUARD_VIEW *Guard = NULL;
  if (!EFI_ERROR (gBS->LocateProtocol (&GuardGuid, NULL, (VOID **)&Guard)) && Guard != NULL) {
    Guard->Armed = FALSE;
    UINT32 N = (Guard->Count > 4U) ? 4U : Guard->Count;
    for (UINT32 i = 0U; i < N; i++) {
      if (Guard->Gops[i] != NULL && Guard->OrigBlts[i] != NULL) {
        Guard->Gops[i]->Blt = Guard->OrigBlts[i];
      }
    }
  }
}

/* Strip ACPI BGRT (Project Silicium OEM BootLogo) after ReadyToBoot so Windows bootmgfw.efi
 * renders the genuine native Windows 11 blue 4-pane logo + spinner animation instead of Si logo. */
typedef struct {
  UINT32 Signature;
  UINT32 Length;
  UINT8  Revision;
  UINT8  Checksum;
  UINT8  OemId[6];
  UINT64 OemTableId;
  UINT32 OemRevision;
  UINT32 CreatorId;
  UINT32 CreatorRevision;
} SHENG_ACPI_HDR;

typedef EFI_STATUS (EFIAPI *SHENG_ACPI_UNINSTALL) (IN VOID *This, IN UINTN TableKey);
typedef struct {
  VOID                 *InstallAcpiTable;
  SHENG_ACPI_UNINSTALL  UninstallAcpiTable;
} SHENG_ACPI_TABLE_PROTO;

typedef EFI_STATUS (EFIAPI *SHENG_ACPI_GET_TABLE) (IN UINTN Index, OUT SHENG_ACPI_HDR **Table, OUT UINT32 *Version, OUT UINTN *TableKey);
typedef struct {
  UINT32                AcpiVersion;
  SHENG_ACPI_GET_TABLE  GetAcpiTable;
} SHENG_ACPI_SDT_PROTO;

STATIC VOID
ShengStripAcpiBgrt (VOID)
{
  STATIC EFI_GUID AcpiTableGuid = { 0xffe06bdd, 0x6107, 0x46a6, { 0x7b, 0xb2, 0x5a, 0x9c, 0x7e, 0xc5, 0x27, 0x5c } };
  STATIC EFI_GUID AcpiSdtGuid   = { 0xeb97088e, 0xcfdf, 0x49c6, { 0xbe, 0x4b, 0xd9, 0x06, 0xa5, 0xb2, 0x0e, 0x86 } };
  SHENG_ACPI_TABLE_PROTO *AcpiTbl = NULL;
  SHENG_ACPI_SDT_PROTO   *AcpiSdt = NULL;
  if (EFI_ERROR (gBS->LocateProtocol (&AcpiTableGuid, NULL, (VOID **)&AcpiTbl)) || AcpiTbl == NULL) { return; }
  if (EFI_ERROR (gBS->LocateProtocol (&AcpiSdtGuid, NULL, (VOID **)&AcpiSdt)) || AcpiSdt == NULL) { return; }
  for (UINTN Pass = 0U; Pass < 4U; Pass++) {
    BOOLEAN Removed = FALSE;
    for (UINTN Idx = 0U; Idx < 64U; Idx++) {
      SHENG_ACPI_HDR *Hdr = NULL;
      UINT32 Ver = 0U;
      UINTN Key = 0U;
      if (EFI_ERROR (AcpiSdt->GetAcpiTable (Idx, &Hdr, &Ver, &Key)) || Hdr == NULL) { break; }
      if (Hdr->Signature == 0x54524742U) { /* 'BGRT' */
        (VOID)AcpiTbl->UninstallAcpiTable (AcpiTbl, Key);
        Removed = TRUE;
        break;
      }
    }
    if (!Removed) { break; }
  }
  /* Clear screen to pure black before handing off to Windows bootmgfw.efi */
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop = NULL;
  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop)) &&
      Gop != NULL && Gop->Mode != NULL && Gop->Mode->Info != NULL && Gop->Blt != NULL) {
    EFI_GRAPHICS_OUTPUT_BLT_PIXEL Black = { 0, 0, 0, 0 };
    (VOID)Gop->Blt (Gop, &Black, EfiBltVideoFill, 0, 0, 0, 0,
                    Gop->Mode->Info->HorizontalResolution, Gop->Mode->Info->VerticalResolution, 0);
  }
}
STATIC VOID
ShengTryBootFromAllFs (VOID)
{
  EFI_STATUS  Status;
  UINTN       UfsHandleCount = 0;
  EFI_HANDLE  *UfsHandles = NULL;
  UINTN       HandleCount = 0;
  EFI_HANDLE  *Handles = NULL;

  ShengDisarmGopLogoGuard ();
  ShengDrawWallpaperSplash ();

  DEBUG ((DEBUG_ERROR, "[WIN] 1. Connecting UFS controller handle only (SID 0x60 preserved)...\n"));
  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEdkiiUfsHostControllerProtocolGuid, NULL, &UfsHandleCount, &UfsHandles))) {
    for (UINTN I = 0; I < UfsHandleCount; I++) {
      Status = gBS->ConnectController (UfsHandles[I], NULL, NULL, TRUE);
      DEBUG ((DEBUG_ERROR, "[WIN] 1b. ConnectController(UFS[%u]) -> %r\n", (UINT32)I, Status));
    }
    FreePool (UfsHandles);
  }

  UINTN UfsCount  = ShengCountProtocol (&gEdkiiUfsHostControllerProtocolGuid);
  UINTN ScsiCount = ShengCountProtocol (&gEfiExtScsiPassThruProtocolGuid);
  UINTN BlkCount  = ShengCountProtocol (&gEfiBlockIoProtocolGuid);
  UINTN FsCount   = ShengCountProtocol (&gEfiSimpleFileSystemProtocolGuid);
  DEBUG ((DEBUG_ERROR, "[WIN] 2. UFS=%u SCSI=%u BLK=%u FS=%u\n",
          (UINT32)UfsCount, (UINT32)ScsiCount, (UINT32)BlkCount, (UINT32)FsCount));

  ShengRepairAllUfsGptHeaders ();
  ShengAutoMigrateLegacyToDualbootSlot ();

  /* Zero-touch Recovery passthrough: if PC tool / Android wrote misc BCB "boot-recovery",
   * skip the System OS 77 boot menu completely and chain straight into Recovery via one-shot SHKY.
   * Loop-proof: first pass writes status="SHKY_REC_DONE"; if Recovery leaves misc dirty on exit,
   * next boot sees SHKY_REC_DONE, clears misc to "", and displays the boot menu normally. */
  {
    CHAR8 MiscCmd[32];
    CHAR8 MiscSt[32];
    if (ShengReadMiscBcb (MiscCmd, sizeof (MiscCmd), MiscSt, sizeof (MiscSt)) &&
        SharkyStrCaseEq (MiscCmd, "boot-recovery")) {
      if (SharkyStrCaseEq (MiscSt, "SHKY_REC_DONE")) {
        DEBUG ((DEBUG_ERROR, "[REC] Consumed previous boot-recovery BCB -> clearing misc and showing menu\n"));
        (VOID)ShengWriteMiscBcb ("");
      } else {
        DEBUG ((DEBUG_ERROR, "[REC] Detected pending boot-recovery BCB -> auto-passthrough to Recovery (skipping menu)\n"));
        ShengBcbReboot ("boot-recovery");
        for (;;) { gBS->Stall (1000000); }
      }
    }
  }

  /* Dynamic OS discovery across all mounted FAT32 volumes + NVRAM + UFS boot slots */
  SHARKY_BOOT_CFG Cfg;
  SharkyInitBootCfg (&Cfg);

  SHARKY_NVRAM_HINT NvHints[16];
  UINT32 NvHintCount = ShengLoadNvramBootHints (NvHints, 16U);

  SHARKY_MENU_ITEM Items[SHARKY_MENU_MAX_ITEMS];
  UINT32 ItemCount = 0U;
  /* Reserve 3 slots at the end for HyperOS/Android + Recovery + Fastboot */
  SHARKY_SWITCH_DECISION AndroidDec = SharkySwitchNoAction;
  UINT32 AndroidOsVer = 0U;
  BOOLEAN HasEmbeddedMacOs = FALSE;
  ShengProbeAndroidSlot (&AndroidDec, &AndroidOsVer, &HasEmbeddedMacOs);
  BOOLEAN HasAndroid = (AndroidDec != SharkySwitchNoAction);
  BOOLEAN HasMacOs   = ShengProbeMacOsSlot ();
  UINT32  ReservedSlots = 3U + (HasAndroid ? 1U : 0U) + (HasMacOs ? 1U : 0U);
  UINT32  MaxEfiItems = (SHARKY_MENU_MAX_ITEMS > ReservedSlots) ? (SHARKY_MENU_MAX_ITEMS - ReservedSlots) : 0U;

  BOOLEAN HasWin11 = FALSE;
  BOOLEAN HasWinPe = FALSE;
  BOOLEAN HasOtherEfi = FALSE;
  EFI_HANDLE WinPeHandle = NULL;
  UINT32     WinPeFsIdx  = 0U;
  CHAR8      BlsSystemdTitle[SHARKY_MENU_LABEL_MAX];
  BlsSystemdTitle[0] = '\0';

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &HandleCount, &Handles);
  if (!EFI_ERROR (Status) && Handles != NULL && HandleCount > 0) {
    /* Pass A: Read optional \sharky-boot.cfg + \loader\entries\*.conf across volumes */
    UINT8 *Scratch = AllocatePool (65536);
    if (Scratch != NULL) {
      for (UINTN I = 0; I < HandleCount; I++) {
        EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;
        EFI_FILE_PROTOCOL *Root = NULL;
        if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))) { continue; }
        if (EFI_ERROR (Fs->OpenVolume (Fs, &Root))) { continue; }

        UINTN CfgSz = ShengReadSmallFile (Root, L"\\sharky-boot.cfg", Scratch, 4096);
        if (CfgSz > 0) {
          SharkyParseBootCfg ((CONST CHAR8 *)Scratch, CfgSz, &Cfg);
        }

        /* Scan Boot Loader Specification \loader\entries\*.conf */
        EFI_FILE_PROTOCOL *EntDir = NULL;
        if (!EFI_ERROR (Root->Open (Root, &EntDir, L"\\loader\\entries", EFI_FILE_MODE_READ, 0))) {
          UINT8 *InfoBuf = AllocatePool (512);
          if (InfoBuf != NULL) {
            for (UINT32 G = 0; G < 32U; G++) {
              UINTN Sz = 512;
              if (EFI_ERROR (EntDir->Read (EntDir, &Sz, InfoBuf)) || Sz == 0) { break; }
              EFI_FILE_INFO *Info = (EFI_FILE_INFO *)InfoBuf;
              if ((Info->Attribute & EFI_FILE_DIRECTORY) != 0) { continue; }
              CHAR8 FName[64];
              ShengUtf16ToAscii (Info->FileName, FName, sizeof (FName));
              if (!SharkyStrEndsWithCase (FName, ".conf")) { continue; }
              CHAR16 ConfPath[128];
              UnicodeSPrint (ConfPath, sizeof (ConfPath), L"\\loader\\entries\\%s", Info->FileName);
              UINTN ConfSz = ShengReadSmallFile (Root, ConfPath, Scratch, 4096);
              if (ConfSz > 0) {
                CHAR8 Title[SHARKY_MENU_LABEL_MAX];
                CHAR8 EfiP[SHARKY_CFG_PATH_CAP];
                SharkyParseBlsEntryConf ((CONST CHAR8 *)Scratch, ConfSz, Title, sizeof (Title), EfiP, sizeof (EfiP));
                if (Title[0] != '\0' && EfiP[0] != '\0') {
                  CHAR16 EfiW[SHARKY_CFG_PATH_CAP];
                  ShengAsciiToUtf16 (EfiP, EfiW, SHARKY_CFG_PATH_CAP);
                  if (ShengFileExistsOnRoot (Root, EfiW)) {
                    ShengAddEfiEntry (Items, &ItemCount, MaxEfiItems, Handles[I], (UINT32)I, Title, EfiP);
                    HasOtherEfi = TRUE;
                  }
                } else if (Title[0] != '\0' && BlsSystemdTitle[0] == '\0') {
                  SharkyStrCopy (BlsSystemdTitle, sizeof (BlsSystemdTitle), Title);
                }
              }
            }
            FreePool (InfoBuf);
          }
          EntDir->Close (EntDir);
        }
        Root->Close (Root);
      }

      /* Pass B: Add verified custom entries from \sharky-boot.cfg */
      for (UINT32 C = 0; C < Cfg.CustomCount && ItemCount < MaxEfiItems; C++) {
        CHAR16 CustomW[SHARKY_CFG_PATH_CAP];
        ShengAsciiToUtf16 (Cfg.Custom[C].EfiPath, CustomW, SHARKY_CFG_PATH_CAP);
        for (UINTN I = 0; I < HandleCount; I++) {
          EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;
          EFI_FILE_PROTOCOL *Root = NULL;
          if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))) { continue; }
          if (EFI_ERROR (Fs->OpenVolume (Fs, &Root))) { continue; }
          BOOLEAN Exists = ShengFileExistsOnRoot (Root, CustomW);
          Root->Close (Root);
          if (Exists) {
            ShengAddEfiEntry (Items, &ItemCount, MaxEfiItems, Handles[I], (UINT32)I, Cfg.Custom[C].Label, Cfg.Custom[C].EfiPath);
            HasOtherEfi = TRUE;
            break;
          }
        }
      }

      /* Pass C: Dynamically enumerate \EFI\<Vendor>\ on every mounted FAT32 volume
       * (Windows first so default index 0 stays natural, then every other OS vendor dynamically) */
      for (UINTN I = 0; I < HandleCount; I++) {
        EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;
        EFI_FILE_PROTOCOL *Root = NULL;
        if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))) { continue; }
        if (EFI_ERROR (Fs->OpenVolume (Fs, &Root))) { continue; }

        if (ShengFileExistsOnRoot (Root, L"\\EFI\\Microsoft\\Boot\\bootmgfw.efi")) {
          HasWin11 = TRUE;
          CHAR8 WinLbl[SHARKY_MENU_LABEL_MAX];
          WinLbl[0] = '\0';
          if (Cfg.WindowsLabel[0] != '\0') {
            SharkyStrCopy (WinLbl, sizeof (WinLbl), Cfg.WindowsLabel);
          } else {
            CONST CHAR8 *Nv = ShengFindNvramLabelForPath (NvHints, NvHintCount, "\\EFI\\Microsoft\\Boot\\bootmgfw.efi");
            if (Nv != NULL && Nv[0] != '\0') {
              SharkyStrCopy (WinLbl, sizeof (WinLbl), Nv);
            } else {
              UINTN BcdSz = ShengReadSmallFile (Root, L"\\EFI\\Microsoft\\Boot\\BCD", Scratch, 65536);
              if (BcdSz == 0 || !SharkyExtractBcdWindowsLabel (Scratch, BcdSz, WinLbl, sizeof (WinLbl))) {
                SharkyStrCopy (WinLbl, sizeof (WinLbl), "Windows");
              }
            }
          }
          ShengAddEfiEntry (Items, &ItemCount, MaxEfiItems, Handles[I], (UINT32)I, WinLbl, "\\EFI\\Microsoft\\Boot\\bootmgfw.efi");
        }

        if (!HasWinPe && ShengFileExistsOnRoot (Root, L"\\EFI\\Boot\\bootaa64.efi")) {
          HasWinPe    = TRUE;
          WinPeHandle = Handles[I];
          WinPeFsIdx  = (UINT32)I;
        }
        Root->Close (Root);
      }

      /* Pass D: Dynamically scan ALL remaining \EFI\<DirName>\ subdirectories */
      for (UINTN I = 0; I < HandleCount && ItemCount < MaxEfiItems; I++) {
        EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;
        EFI_FILE_PROTOCOL *Root = NULL;
        EFI_FILE_PROTOCOL *EfiDir = NULL;
        if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))) { continue; }
        if (EFI_ERROR (Fs->OpenVolume (Fs, &Root))) { continue; }
        if (!EFI_ERROR (Root->Open (Root, &EfiDir, L"\\EFI", EFI_FILE_MODE_READ, 0))) {
          UINT8 *InfoBuf = AllocatePool (512);
          if (InfoBuf != NULL) {
            for (UINT32 G = 0; G < 64U && ItemCount < MaxEfiItems; G++) {
              UINTN Sz = 512;
              if (EFI_ERROR (EfiDir->Read (EfiDir, &Sz, InfoBuf)) || Sz == 0) { break; }
              EFI_FILE_INFO *Info = (EFI_FILE_INFO *)InfoBuf;
              if ((Info->Attribute & EFI_FILE_DIRECTORY) == 0) { continue; }
              CHAR8 DirName[48];
              ShengUtf16ToAscii (Info->FileName, DirName, sizeof (DirName));
              if (DirName[0] == '.' || SharkyStrCaseEq (DirName, "Microsoft") || SharkyStrCaseEq (DirName, "Boot")) {
                continue;
              }
              CHAR16 SubPathW[96];
              UnicodeSPrint (SubPathW, sizeof (SubPathW), L"\\EFI\\%s", Info->FileName);
              EFI_FILE_PROTOCOL *SubDir = NULL;
              if (!EFI_ERROR (Root->Open (Root, &SubDir, SubPathW, EFI_FILE_MODE_READ, 0))) {
                CHAR8 BinName[64];
                if (ShengFindBestEfiInDir (SubDir, BinName, sizeof (BinName))) {
                  CHAR8 FullPathA[SHARKY_CFG_PATH_CAP];
                  AsciiSPrint (FullPathA, sizeof (FullPathA), "\\EFI\\%a\\%a", DirName, BinName);
                  CHAR8 Lbl[SHARKY_MENU_LABEL_MAX];
                  CONST CHAR8 *Nv = ShengFindNvramLabelForPath (NvHints, NvHintCount, FullPathA);
                  if (Nv != NULL && Nv[0] != '\0') {
                    SharkyStrCopy (Lbl, sizeof (Lbl), Nv);
                  } else if (SharkyStrCaseEq (DirName, "systemd") && BlsSystemdTitle[0] != '\0') {
                    SharkyStrCopy (Lbl, sizeof (Lbl), BlsSystemdTitle);
                  } else {
                    SharkyFormatVendorLabel (DirName, Lbl, sizeof (Lbl));
                  }
                  ShengAddEfiEntry (Items, &ItemCount, MaxEfiItems, Handles[I], (UINT32)I, Lbl, FullPathA);
                  HasOtherEfi = TRUE;
                }
                SubDir->Close (SubDir);
              }
            }
            FreePool (InfoBuf);
          }
          EfiDir->Close (EfiDir);
        }
        /* Standalone GRUB inside \EFI\Boot\grubaa64.efi if not already covered */
        if (ItemCount < MaxEfiItems && ShengFileExistsOnRoot (Root, L"\\EFI\\Boot\\grubaa64.efi")) {
          CONST CHAR8 *Nv = ShengFindNvramLabelForPath (NvHints, NvHintCount, "\\EFI\\Boot\\grubaa64.efi");
          ShengAddEfiEntry (Items, &ItemCount, MaxEfiItems, Handles[I], (UINT32)I, (Nv != NULL) ? Nv : "Linux", "\\EFI\\Boot\\grubaa64.efi");
          HasOtherEfi = TRUE;
        }
        Root->Close (Root);
      }

      /* Pass E: If no Windows 11 loader exists but WinPE / EFI fallback exists, add it */
      if (!HasWin11 && HasWinPe && WinPeHandle != NULL && ItemCount < MaxEfiItems) {
        CHAR8 FallbackLbl[SHARKY_MENU_LABEL_MAX];
        SharkyStrCopy (FallbackLbl, sizeof (FallbackLbl), "Windows PE");
        EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;
        EFI_FILE_PROTOCOL *Root = NULL;
        if (!EFI_ERROR (gBS->HandleProtocol (WinPeHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs)) &&
            !EFI_ERROR (Fs->OpenVolume (Fs, &Root))) {
          if (!ShengFileExistsOnRoot (Root, L"\\sources\\boot.wim")) {
            SharkyStrCopy (FallbackLbl, sizeof (FallbackLbl), "EFI Fallback");
          }
          Root->Close (Root);
        }
        ShengAddEfiEntry (Items, &ItemCount, MaxEfiItems, WinPeHandle, WinPeFsIdx, FallbackLbl, "\\EFI\\Boot\\bootaa64.efi");
      }

      FreePool (Scratch);
    }
  }

  /* Add dynamically-detected Android/HyperOS slot entry */
  if (HasAndroid && ItemCount < SHARKY_MENU_MAX_ITEMS) {
    SHARKY_MENU_ITEM *It = &Items[ItemCount++];
    ZeroMem (It, sizeof (*It));
    It->Action = SharkyActionHyperOs;
    if (Cfg.AndroidLabel[0] != '\0') {
      SharkyCopyLabel (It->Label, sizeof (It->Label), Cfg.AndroidLabel);
    } else if (!SharkyFormatAndroidOsVersion (AndroidOsVer, It->Label, sizeof (It->Label))) {
      SharkyCopyLabel (It->Label, sizeof (It->Label), "HyperOS");
    }
  }

/* Add macOS UniXNU entry before Recovery/Fastboot so all OSes appear first */
  if (HasMacOs && ItemCount < SHARKY_MENU_MAX_ITEMS) {
    SHARKY_MENU_ITEM *It = &Items[ItemCount++];
    ZeroMem (It, sizeof (*It));
    It->Action = SharkyActionMacOs;
    SharkyCopyLabel (It->Label, sizeof (It->Label), "macOS 27.3");
  }

  /* Always provide OTA Install & Update entry in gear fan menu */
  if (ItemCount < SHARKY_MENU_MAX_ITEMS) {
    SHARKY_MENU_ITEM *It = &Items[ItemCount++];
    ZeroMem (It, sizeof (*It));
    It->Action = SharkyActionOta;
    SharkyCopyLabel (It->Label, sizeof (It->Label), "OTA Update");
  }

  /* Always provide Rec OS 77 entry after all OS entries (misc BCB "boot-recovery" + PMK8550 SDAM0=1) */
  if (ItemCount < SHARKY_MENU_MAX_ITEMS) {
    SHARKY_MENU_ITEM *It = &Items[ItemCount++];
    ZeroMem (It, sizeof (*It));
    It->Action = SharkyActionRecovery;
    SharkyCopyLabel (It->Label, sizeof (It->Label), "Rec OS 77");
  }

  /* Always provide safe Fastboot entry (misc BCB "bootonce-bootloader") */
  if (ItemCount < SHARKY_MENU_MAX_ITEMS) {
    SHARKY_MENU_ITEM *It = &Items[ItemCount++];
    ZeroMem (It, sizeof (*It));
    It->Action = SharkyActionFastboot;
    SharkyCopyLabel (It->Label, sizeof (It->Label), (Cfg.FastbootLabel[0] != '\0') ? Cfg.FastbootLabel : "Fastboot");
  }

  /* Always place Android/HyperOS strictly at slot 0: Android -> Windows -> macOS -> Recovery -> Fastboot */
  for (UINT32 I = 1U; I < ItemCount; I++) {
    if (Items[I].Action == SharkyActionHyperOs) {
      SHARKY_MENU_ITEM AndroidItem = Items[I];
      for (UINT32 J = I; J > 0U; J--) { Items[J] = Items[J - 1U]; }
      Items[0] = AndroidItem;
      break;
    }
  }

  /* Resolve optional default= selection from \sharky-boot.cfg */
  UINT32 DefaultIdx = 0U;
  if (Cfg.DefaultMatch[0] != '\0') {
    for (UINT32 I = 0U; I < ItemCount; I++) {
      if (SharkyStrCaseContains (Items[I].Label, Cfg.DefaultMatch)) {
        DefaultIdx = I;
        break;
      }
    }
  }

  /* Preserve unattended WinPE staging fast-path when ONLY WinPE is staged (no Win11/Linux) */
  BOOLEAN AutoWinPeFast = FALSE;
  if (!HasWin11 && HasWinPe && !HasOtherEfi) {
    for (UINT32 I = 0U; I < ItemCount; I++) {
      if (Items[I].Action == SharkyActionEfi) {
        DefaultIdx = I;
        AutoWinPeFast = TRUE;
        break;
      }
    }
  }
  UINT32 ChosenIdx = ShengShowDynamicBootMenu (Items, ItemCount, DefaultIdx, Cfg.TimeoutSec, AutoWinPeFast);
  SHARKY_MENU_ITEM *Chosen = &Items[ChosenIdx];

  if (Chosen->Action == SharkyActionHyperOs) {
    if (Handles != NULL) { FreePool (Handles); }
    ShengBootHyperOs ();
    return;
  }
  if (Chosen->Action == SharkyActionOta) {
    if (Handles != NULL) { FreePool (Handles); }
    ShengBcbReboot ("boot-ota");
    for (;;) { gBS->Stall (1000000); }
  }
  if (Chosen->Action == SharkyActionRecovery) {
    if (Handles != NULL) { FreePool (Handles); }
    ShengBcbReboot ("boot-recovery");
    for (;;) { gBS->Stall (1000000); }
  }
  if (Chosen->Action == SharkyActionMacOs) {
    if (HasEmbeddedMacOs) {
      if (Handles != NULL) { FreePool (Handles); }
      ShengWarmRebootToMacOs ();
      for (;;) { gBS->Stall (1000000); }
    }
    UINTN       BlkCount = 0;
    EFI_HANDLE *BlkHandles = NULL;
    if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &BlkCount, &BlkHandles))) {
      ShengSwitchActiveSlotAllLuns (BlkHandles, BlkCount, SharkySlotB);
      /* One-shot slot B: prio=3 | active=1 | tries=1 | ok=0 | unbootable=0 so next reboot returns to slot A (System OS77) */
      UINTN  EntriesBufSz = (UINTN)SHARKY_GPT_MAX_ENTRIES * (UINTN)SHARKY_GPT_ENTRY_SIZE;
      UINT8 *PrimHdr = AllocateZeroPool (SHARKY_GPT_SECTOR_SIZE);
      UINT8 *BakHdr  = AllocateZeroPool (SHARKY_GPT_SECTOR_SIZE);
      UINT8 *Entries = AllocateZeroPool (EntriesBufSz);
      if (PrimHdr != NULL && BakHdr != NULL && Entries != NULL) {
        for (UINTN I = 0; I < BlkCount; I++) {
          EFI_BLOCK_IO_PROTOCOL *BlkIo = NULL;
          if (EFI_ERROR (gBS->HandleProtocol (BlkHandles[I], &gEfiBlockIoProtocolGuid, (VOID **)&BlkIo)) ||
              BlkIo == NULL || BlkIo->Media == NULL || !BlkIo->Media->MediaPresent ||
              BlkIo->Media->LogicalPartition || BlkIo->Media->BlockSize != SHARKY_GPT_SECTOR_SIZE ||
              BlkIo->Media->LastBlock < 32ULL) {
            continue;
          }
          if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, 1ULL, SHARKY_GPT_SECTOR_SIZE, PrimHdr))) {
            continue;
          }
          UINT32 Hsz = 0, Npe = 0;
          UINT64 AltLba = 0, Pelba = 0;
          if (!SharkyValidateGptPrimary (PrimHdr, NULL, &Hsz, &Npe, &AltLba, &Pelba)) {
            continue;
          }
          UINT64 EntryBlocks = (((UINT64)Npe * SHARKY_GPT_ENTRY_SIZE) + (SHARKY_GPT_SECTOR_SIZE - 1ULL)) / SHARKY_GPT_SECTOR_SIZE;
          UINTN  EntryBytes  = (UINTN)(EntryBlocks * SHARKY_GPT_SECTOR_SIZE);
          if (Pelba < 2ULL || Pelba + EntryBlocks > BlkIo->Media->LastBlock || EntryBytes > EntriesBufSz) {
            continue;
          }
          if (EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, Pelba, EntryBytes, Entries))) {
            continue;
          }
          if (!SharkyValidateGptPrimary (PrimHdr, Entries, &Hsz, &Npe, &AltLba, &Pelba)) {
            continue;
          }
          UINT32 Mod = 0;
          for (UINT32 E = 0; E < Npe; E++) {
            UINT8 *Ent = Entries + (UINTN)E * SHARKY_GPT_ENTRY_SIZE;
            if (SharkyGptEntrySlot (Ent) == SharkySlotB) {
              UINT64 Attr = SharkyReadLe64 (Ent + 48u);
              Attr = (Attr & ~SHARKY_GPT_ATTR_AB_MASK) | 0x000F000000000000ULL;
              SharkyWriteLe64 (Ent + 48u, Attr);
              Mod++;
            }
          }
          if (Mod == 0) {
            continue;
          }
          BOOLEAN BakValid = FALSE;
          UINT64  BakPelba = 0ULL;
          if (AltLba > Pelba + EntryBlocks && AltLba <= BlkIo->Media->LastBlock &&
              !EFI_ERROR (BlkIo->ReadBlocks (BlkIo, BlkIo->Media->MediaId, AltLba, SHARKY_GPT_SECTOR_SIZE, BakHdr))) {
            if (SharkyValidateGptBackup (BakHdr, AltLba, Pelba, EntryBlocks, Npe, &BakPelba)) {
              BakValid = TRUE;
            }
          }
          UINT32 NewPecrc = SharkyCrc32 (Entries, (sharky_usize)Npe * SHARKY_GPT_ENTRY_SIZE);
          SharkyWriteLe32 (PrimHdr + 88u, NewPecrc);
          SharkyWriteLe32 (PrimHdr + 16u, 0u);
          SharkyWriteLe32 (PrimHdr + 16u, SharkyCrc32 (PrimHdr, Hsz));
          (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, Pelba, EntryBytes, Entries);
          (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, 1ULL, SHARKY_GPT_SECTOR_SIZE, PrimHdr);
          if (BakValid) {
            UINT32 BakHsz = SharkyReadLe32 (BakHdr + 12u);
            if (BakHsz >= 92u && BakHsz <= 512u) {
              SharkyWriteLe32 (BakHdr + 88u, NewPecrc);
              SharkyWriteLe32 (BakHdr + 16u, 0u);
              SharkyWriteLe32 (BakHdr + 16u, SharkyCrc32 (BakHdr, BakHsz));
              (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, BakPelba, EntryBytes, Entries);
              (VOID)BlkIo->WriteBlocks (BlkIo, BlkIo->Media->MediaId, AltLba, SHARKY_GPT_SECTOR_SIZE, BakHdr);
            }
          }
          BlkIo->FlushBlocks (BlkIo);
        }
      }
      if (PrimHdr != NULL) { FreePool (PrimHdr); }
      if (BakHdr != NULL)  { FreePool (BakHdr); }
      if (Entries != NULL) { FreePool (Entries); }
      FreePool (BlkHandles);
    }
    if (Handles != NULL) { FreePool (Handles); }
    ShengBcbReboot ("");
    for (;;) { gBS->Stall (1000000); }
  }
  if (Chosen->Action == SharkyActionFastboot) {
    if (Handles != NULL) { FreePool (Handles); }
    ShengBcbReboot ("bootonce-bootloader");
    for (;;) { gBS->Stall (1000000); }
  }

  /* Refresh active UEFI/Dualboot slot tries_remaining=7 & successful=1 before chainloading EFI OS */
  ShengRefreshActiveSlotABootAttrs ();

  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;
  EFI_FILE_PROTOCOL *Root = NULL;
  if (Chosen->FsHandle != NULL &&
      !EFI_ERROR (gBS->HandleProtocol (Chosen->FsHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs)) &&
      !EFI_ERROR (Fs->OpenVolume (Fs, &Root))) {
#if defined(SHENG_FASTBOOT_TEST_BUILD)
    {
      EFI_STATUS BcbSt = ShengWriteMiscBcb ("bootonce-bootloader");
      DEBUG ((DEBUG_ERROR, "[WIN] Test build: wrote misc BCB 'bootonce-bootloader' -> %r\n", BcbSt));
    }
#endif
    ShengFlushLogs (Root, Chosen->FsIndex, Chosen->EfiPath, UfsCount, BlkCount);
    Root->Close (Root);
    EFI_DEVICE_PATH_PROTOCOL *DevPath = FileDevicePath (Chosen->FsHandle, Chosen->EfiPath);
    EFI_HANDLE ImageHandle = NULL;
    DEBUG ((DEBUG_ERROR, "[WIN] 3. Booting '%a' (%s) on FS[%u], ReadyToBoot & LoadImage...\n",
            Chosen->Label, Chosen->EfiPath, Chosen->FsIndex));
    EfiSignalEventReadyToBoot ();
    ShengStripAcpiBgrt ();
    Status = gBS->LoadImage (TRUE, gImageHandle, DevPath, NULL, 0, &ImageHandle);
    DEBUG ((DEBUG_ERROR, "[WIN] 4. LoadImage -> %r\n", Status));
    if (!EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "[WIN] 5. Calling StartImage...\n"));
      Status = gBS->StartImage (ImageHandle, NULL, NULL);
      DEBUG ((DEBUG_ERROR, "[WIN] 6. StartImage returned -> %r\n", Status));
#if defined(SHENG_FASTBOOT_TEST_BUILD)
      ShengBcbReboot ("bootonce-bootloader");
#endif
      gBS->Stall (15000000);
    } else {
      gBS->Stall (15000000);
    }
    if (DevPath != NULL) { FreePool (DevPath); }
  } else {
    DEBUG ((DEBUG_ERROR, "[WIN] ERR: Could not open chosen EFI volume; pausing 15s...\n"));
#if defined(SHENG_FASTBOOT_TEST_BUILD)
    ShengBcbReboot ("bootonce-bootloader");
#endif
    gBS->Stall (15000000);
  }
  if (Handles != NULL) { FreePool (Handles); }
}
