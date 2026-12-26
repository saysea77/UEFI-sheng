#include <Uefi.h>
#include <Library/UefiDriverEntryPoint.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/GraphicsOutput.h>
#include <Guid/EventGroup.h>
#include "../../Include/ShengBootGuard.h"

/* Suppress Project Mu DisplayBootGraphic(BG_SYSTEM_LOGO) ("UN" / Silicium BootLogo.bmp)
 * by guarding GOP->Blt until ShengTryBootFromAllFs() takes over and draws the crisp
 * 3K System OS 77 wallpaper directly. Zero frames of legacy logo, zero black flash. */
STATIC EFI_GUID mGopProtoGuid = {
  0x9042a9de, 0x23dc, 0x4a38, { 0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a }
};

STATIC EFI_GUID mShengGopGuardGuid = {
  0x77c0ffee, 0x54e9, 0x4b00, { 0x88, 0x77, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06 }
};

#define SHENG_MAX_GUARDED_GOPS 4U

typedef struct {
  UINT32                           Count;
  BOOLEAN                          Armed;
  EFI_GRAPHICS_OUTPUT_PROTOCOL    *Gops[SHENG_MAX_GUARDED_GOPS];
  EFI_GRAPHICS_OUTPUT_PROTOCOL_BLT OrigBlts[SHENG_MAX_GUARDED_GOPS];
} SHENG_GOP_GUARD;

STATIC SHENG_GOP_GUARD mGopGuard = { 0U, TRUE, { NULL }, { NULL } };
STATIC VOID           *mGopNotifyReg = NULL;
STATIC EFI_EVENT       mGopNotifyEvt = NULL;
STATIC EFI_HANDLE      mGopGuardHandle = NULL;

STATIC EFI_STATUS EFIAPI
ShengGuardedGopBlt (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL      *This,
  IN OUT EFI_GRAPHICS_OUTPUT_BLT_PIXEL *BltBuffer OPTIONAL,
  IN EFI_GRAPHICS_OUTPUT_BLT_OPERATION  BltOperation,
  IN UINTN                              SourceX,
  IN UINTN                              SourceY,
  IN UINTN                              DestinationX,
  IN UINTN                              DestinationY,
  IN UINTN                              Width,
  IN UINTN                              Height,
  IN UINTN                              Delta OPTIONAL
  )
{
  if (mGopGuard.Armed &&
      (BltOperation == EfiBltBufferToVideo || BltOperation == EfiBltVideoFill)) {
    return EFI_SUCCESS;
  }
  for (UINT32 i = 0U; i < mGopGuard.Count; i++) {
    if (mGopGuard.Gops[i] == This && mGopGuard.OrigBlts[i] != NULL) {
      return mGopGuard.OrigBlts[i] (
               This, BltBuffer, BltOperation,
               SourceX, SourceY, DestinationX, DestinationY,
               Width, Height, Delta
             );
    }
  }
  return EFI_SUCCESS;
}

STATIC VOID EFIAPI
ShengOnGopInstalled (
  IN EFI_EVENT Event,
  IN VOID     *Context
  )
{
  (VOID)Event;
  (VOID)Context;
  if (!mGopGuard.Armed) {
    return;
  }
  UINTN Count = 0;
  EFI_HANDLE *Handles = NULL;
  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &mGopProtoGuid, NULL, &Count, &Handles)) && Handles != NULL) {
    for (UINTN i = 0; i < Count; i++) {
      EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop = NULL;
      if (!EFI_ERROR (gBS->HandleProtocol (Handles[i], &mGopProtoGuid, (VOID **)&Gop)) &&
          Gop != NULL && Gop->Blt != NULL && Gop->Blt != ShengGuardedGopBlt) {
        if (mGopGuard.Count < SHENG_MAX_GUARDED_GOPS) {
          mGopGuard.Gops[mGopGuard.Count]     = Gop;
          mGopGuard.OrigBlts[mGopGuard.Count] = Gop->Blt;
          mGopGuard.Count++;
          Gop->Blt = ShengGuardedGopBlt;
        }
      }
    }
    gBS->FreePool (Handles);
  }
}

#if defined(SHENG_FASTBOOT_TEST_BUILD)
STATIC EFI_EVENT mExitBootEvt = NULL;

STATIC VOID ArmTestWatchdog (VOID) {
  /* Arm generous 900s (15-minute) Gunyah hardware watchdog in TEST builds ONLY so
   * slow WinPE DISM Apply-Image + Add-Driver completes comfortably while any true
   * pre-EBS Recovery hang, boot-spinner hang, or OS freeze is STILL GUARANTEED to
   * reset straight back to fastboot (misc BCB bootonce-bootloader is armed in
   * ShengAutoBoot.c).
   * Daily builds remain untouched (no BR_WDT_DISABLE / BR_WDT_ENABLE calls).
   * Cascade down cleanly if Gunyah caps SET_TIME below 900s. */
  if (ShengWatchdogCall (BR_WDT_SET_TIME, 895000U, 900000U) != 0) {
    if (ShengWatchdogCall (BR_WDT_SET_TIME, 595000U, 600000U) != 0) {
      if (ShengWatchdogCall (BR_WDT_SET_TIME, 475000U, 480000U) != 0) {
        ShengWatchdogCall (BR_WDT_SET_TIME, 355000U, 360000U);
      }
    }
  }
  ShengWatchdogCall (BR_WDT_CONTROL, BR_WDT_ENABLE, 0);
  ShengWatchdogCall (BR_WDT_PING, 0, 0);
}

STATIC VOID EFIAPI OnExitBootServices (EFI_EVENT Event, VOID *Context) {
  (VOID)Event;
  (VOID)Context;
  /* Refresh full 900s window right as Windows / WinPE takes over hardware. */
  ArmTestWatchdog ();
}
#endif

EFI_STATUS EFIAPI ShengBootGuardDxeEntry (EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
  (VOID)ImageHandle;
  (VOID)SystemTable;
  /* Install private GOP guard protocol so ShengAutoBoot.c can restore original GOP->Blt on entry,
   * and hook GOP->Blt now & on future GOP installs to block DisplayBootGraphic(BG_SYSTEM_LOGO). */
  (VOID)gBS->InstallProtocolInterface (&mGopGuardHandle, &mShengGopGuardGuid, EFI_NATIVE_INTERFACE, &mGopGuard);
  ShengOnGopInstalled (NULL, NULL);
  if (!EFI_ERROR (gBS->CreateEvent (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, ShengOnGopInstalled, NULL, &mGopNotifyEvt))) {
    (VOID)gBS->RegisterProtocolNotify (&mGopProtoGuid, mGopNotifyEvt, &mGopNotifyReg);
  }
#if defined(SHENG_FASTBOOT_TEST_BUILD)
  /* Arm ONCE at ExitBootServices (never double-call BR_WDT_SET_TIME while already enabled).
   * Pre-EBS StartImage() returns are caught immediately in ShengAutoBoot.c via ShengBcbReboot(). */
  (VOID)gBS->CreateEventEx (
               EVT_NOTIFY_SIGNAL,
               TPL_CALLBACK,
               OnExitBootServices,
               NULL,
               &gEfiEventExitBootServicesGuid,
               &mExitBootEvt
             );
#endif
  return EFI_SUCCESS;
}
