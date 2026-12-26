#include <Uefi.h>
#include <Library/UefiDriverEntryPoint.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Guid/EventGroup.h>
#include "../../Include/ShengBootGuard.h"

/* Suppress stock Silicium/Mu EDKII_PLATFORM_LOGO_PROTOCOL (53cd299f-2bc1-40c0-8c07-23f64fdb30e0)
 * so the old UEFI logo never flashes before our crisp white Apple splash + System OS 77 menu. */
STATIC CONST EFI_GUID mPlatformLogoGuid = {
  0x53cd299f, 0x2bc1, 0x40c0, { 0x8c, 0x07, 0x23, 0xf6, 0x4f, 0xdb, 0x30, 0xe0 }
};

typedef EFI_STATUS (EFIAPI *SHENG_LOGO_GET_IMAGE)(
  IN     VOID   *This,
  IN OUT UINT32 *Instance,
  OUT    VOID   *Image,
  OUT    VOID   *Attribute,
  OUT    INTN   *OffsetX,
  OUT    INTN   *OffsetY
  );

typedef struct {
  SHENG_LOGO_GET_IMAGE GetImage;
} SHENG_PLATFORM_LOGO_PROTOCOL;

STATIC VOID *mLogoNotifyReg = NULL;
STATIC EFI_EVENT mLogoNotifyEvt = NULL;

STATIC EFI_STATUS EFIAPI
ShengSuppressLogoGetImage (
  IN     VOID   *This,
  IN OUT UINT32 *Instance,
  OUT    VOID   *Image,
  OUT    VOID   *Attribute,
  OUT    INTN   *OffsetX,
  OUT    INTN   *OffsetY
  )
{
  (VOID)This;
  (VOID)Instance;
  (VOID)Image;
  (VOID)Attribute;
  (VOID)OffsetX;
  (VOID)OffsetY;
  return EFI_NOT_FOUND;
}

STATIC VOID EFIAPI
ShengOnPlatformLogoInstalled (
  IN EFI_EVENT Event,
  IN VOID     *Context
  )
{
  (VOID)Event;
  (VOID)Context;
  EFI_GUID Guid = mPlatformLogoGuid;
  UINTN Count = 0;
  EFI_HANDLE *Handles = NULL;
  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &Guid, NULL, &Count, &Handles)) && Handles != NULL) {
    for (UINTN i = 0; i < Count; i++) {
      SHENG_PLATFORM_LOGO_PROTOCOL *Logo = NULL;
      if (!EFI_ERROR (gBS->HandleProtocol (Handles[i], &Guid, (VOID **)&Logo)) && Logo != NULL) {
        Logo->GetImage = ShengSuppressLogoGetImage;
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
  /* Hook any existing or future EDKII_PLATFORM_LOGO_PROTOCOL to suppress the legacy Silicium boot icon. */
  ShengOnPlatformLogoInstalled (NULL, NULL);
  if (!EFI_ERROR (gBS->CreateEvent (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, ShengOnPlatformLogoInstalled, NULL, &mLogoNotifyEvt))) {
    EFI_GUID Guid = mPlatformLogoGuid;
    (VOID)gBS->RegisterProtocolNotify (&Guid, mLogoNotifyEvt, &mLogoNotifyReg);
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
