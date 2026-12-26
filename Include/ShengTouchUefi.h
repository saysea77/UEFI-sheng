// SPDX-License-Identifier: MIT
// ShengTouchUefi.h — Bare-metal polled NT36532E SPI4 touch controller bring-up for Xiaomi Pad 6S Pro (sheng) UEFI Boot Menu.
// Uses QcomGeniSpi (SE DMA over SMMU bypass SID 0xA3) + ShengNovatekTouch (NvtProtocol + NvtTouchCore).
// Any hardware/init failure degrades silently so volume/power hardware keys always remain 100% functional.
#ifndef SHENG_TOUCH_UEFI_H
#define SHENG_TOUCH_UEFI_H

#include "ShengTouchShim.h"
#include "Touch/TouchBoard.h"
#include "Touch/GeniSpi.h"
#include "Touch/NvtProtocol.h"
#include "Touch/NvtTouchCore.h"
#include "ShengTouchFw.h"

/* Single-translation-unit inclusion inside PlatformBootManagerLib (avoids .inf extra source churn). */
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wsign-conversion"
#pragma clang diagnostic ignored "-Wconversion"
#pragma clang diagnostic ignored "-Wshadow"
#endif
#include "Touch/GeniSpi.c"
#include "Touch/NvtProtocol.c"
#include "Touch/NvtTouchCore.c"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#define SHENG_TOUCH_DMA_BYTES   (64u * 1024u)

typedef struct {
  BOOLEAN                Ready;
  struct geni_spi        Spi;
  struct nvt_bus         Bus;
  struct nvt_chip        Chip;
  struct nvt_touch_core *Core;
  EFI_PHYSICAL_ADDRESS   DmaPhys;
  UINTN                  DmaPages;
  UINT8                 *TxBuf;
  UINT8                 *RxBuf;
  UINT8                 *FrameBuf;
  INT16                 *MatrixBuf;
  UINT32                 LastCounter;
  BOOLEAN                FingerDown;
  INT32                  DownX;
  INT32                  DownY;
  INT32                  LastX;
  INT32                  LastY;
  INT64                  SumX;
  INT64                  SumY;
  UINT32                 DownFrames;
  UINT32                 MissCount;
  UINT32                 ScreenW;
  UINT32                 ScreenH;
} SHENG_TOUCH_CTX;

STATIC UINT32
ShengTouchRd32 (VOID *Ctx, UINT32 Reg)
{
  UINTN Base = (UINTN)Ctx;
  return *(volatile UINT32 *)(Base + (UINTN)Reg);
}

STATIC VOID
ShengTouchWr32 (VOID *Ctx, UINT32 Reg, UINT32 Val)
{
  UINTN Base = (UINTN)Ctx;
  *(volatile UINT32 *)(Base + (UINTN)Reg) = Val;
  __asm__ volatile ("dsb sy" ::: "memory");
}

STATIC VOID
ShengTouchDelayUs (VOID *Ctx, UINT32 Us)
{
  (VOID)Ctx;
  if (Us == 0U) { Us = 1U; }
  gBS->Stall ((UINTN)Us);
}

STATIC VOID
ShengTouchDelayMs (VOID *Ctx, UINT32 Ms)
{
  (VOID)Ctx;
  if (Ms > 0U) {
    gBS->Stall ((UINTN)Ms * 1000U);
  }
}

STATIC VOID
ShengTouchDmaClean (VOID *Ctx, VOID *Virt, size_t Len)
{
  (VOID)Ctx;
  if (Virt != NULL && Len > 0U) {
    WriteBackDataCacheRange (Virt, (UINTN)Len);
  }
}

STATIC VOID
ShengTouchDmaCleanInval (VOID *Ctx, VOID *Virt, size_t Len)
{
  (VOID)Ctx;
  if (Virt != NULL && Len > 0U) {
    WriteBackInvalidateDataCacheRange (Virt, (UINTN)Len);
  }
}

STATIC VOID
ShengTouchDmaInval (VOID *Ctx, VOID *Virt, size_t Len)
{
  (VOID)Ctx;
  if (Virt != NULL && Len > 0U) {
    InvalidateDataCacheRange (Virt, (UINTN)Len);
  }
}

STATIC int
ShengTouchBusXfer (VOID *Ctx, CONST UINT8 *Tx, UINT8 *Rx, size_t Len)
{
  SHENG_TOUCH_CTX *T = (SHENG_TOUCH_CTX *)Ctx;
  return geni_spi_transfer (&T->Spi, Tx, Rx, Len, 0);
}

STATIC VOID
ShengTouchStop (IN OUT SHENG_TOUCH_CTX *T)
{
  if (T == NULL) { return; }
  T->Ready = FALSE;
  if (T->DmaPhys != 0 && T->DmaPages > 0) {
    gBS->FreePages (T->DmaPhys, T->DmaPages);
    T->DmaPhys = 0;
    T->DmaPages = 0;
  }
  if (T->Core != NULL)      { FreePool (T->Core);      T->Core = NULL; }
  if (T->TxBuf != NULL)     { FreePool (T->TxBuf);     T->TxBuf = NULL; }
  if (T->RxBuf != NULL)     { FreePool (T->RxBuf);     T->RxBuf = NULL; }
  if (T->FrameBuf != NULL)  { FreePool (T->FrameBuf);  T->FrameBuf = NULL; }
  if (T->MatrixBuf != NULL) { FreePool (T->MatrixBuf); T->MatrixBuf = NULL; }
}

STATIC BOOLEAN
ShengTouchStart (IN OUT SHENG_TOUCH_CTX *T, IN UINT32 ScreenW, IN UINT32 ScreenH)
{
  if (T == NULL) { return FALSE; }
  ZeroMem (T, sizeof (*T));
  T->ScreenW     = (ScreenW > 0U) ? ScreenW : 3048U;
  T->ScreenH     = (ScreenH > 0U) ? ScreenH : 2032U;
  T->LastCounter = 0xFFFFFFFFU;

  /* 1. Vote GPLL0 + QUPv3 Wrap1 SE4 clocks (GCC @ 0x00100000 is mapped in MemoryMapLib) */
  VOID *Gcc = (VOID *)(UINTN)TB_GCC_BASE;
  ShengTouchWr32 (Gcc, TB_GCC_GPLL0_ENABLE, ShengTouchRd32 (Gcc, TB_GCC_GPLL0_ENABLE) | 1U);
  for (UINT32 i = 0; i < 5000U && !(ShengTouchRd32 (Gcc, TB_GCC_GPLL0_MODE) & (1U << 31)); i++) {
    gBS->Stall (10);
  }
  ShengTouchWr32 (Gcc, TB_GCC_VOTE_ENABLE, ShengTouchRd32 (Gcc, TB_GCC_VOTE_ENABLE) | TB_VOTE_ALL);

  BOOLEAN ClkOk = FALSE;
  for (UINT32 i = 0; i < 2000U && !ClkOk; i++) {
    UINT32 mAhb = ShengTouchRd32 (Gcc, TB_HALT_M_AHB);
    UINT32 sAhb = ShengTouchRd32 (Gcc, TB_HALT_S_AHB);
    UINT32 core = ShengTouchRd32 (Gcc, TB_HALT_CORE);
    UINT32 c2x  = ShengTouchRd32 (Gcc, TB_HALT_CORE_2X);
    UINT32 s4   = ShengTouchRd32 (Gcc, TB_HALT_S4);
    if ((!(mAhb & TB_CBCR_CLK_OFF) || (mAhb & 2U)) &&
        (!(sAhb & TB_CBCR_CLK_OFF) || (sAhb & 2U)) &&
        !(core & TB_CBCR_CLK_OFF) &&
        !(c2x  & TB_CBCR_CLK_OFF) &&
        !(s4   & TB_CBCR_CLK_OFF)) {
      ClkOk = TRUE;
    } else {
      gBS->Stall (10);
    }
  }
  if (!ClkOk) {
    DEBUG ((DEBUG_ERROR, "[TCH] GCC QUP1 SE4 clock vote timeout\n"));
    return FALSE;
  }

  /* Read DFS frequency levels for S4 */
  UINT64 LevelHz[TB_DFS_LEVELS];
  for (UINT32 l = 0; l < TB_DFS_LEVELS; l++) {
    UINT32 Cfg = ShengTouchRd32 (Gcc, TB_S4_RCG + TB_RCG_PERF_CFG (l));
    UINT32 M   = ShengTouchRd32 (Gcc, TB_S4_RCG + TB_RCG_PERF_M (l));
    UINT32 N   = ShengTouchRd32 (Gcc, TB_S4_RCG + TB_RCG_PERF_N (l));
    LevelHz[l] = tb_dfs_level_hz (Cfg, M, N);
  }

  /* 2. Configure TLMM GPIO44..47 for QUP1 SE4 SPI (TLMM @ 0x0F100000 is mapped) */
  VOID *Tlmm = (VOID *)(UINTN)TB_TLMM_BASE;
  UINT32 PinCfg = tb_pin_cfg (TB_FUNC_QUP1_SE4, TB_DRIVE_6MA);
  for (UINT32 g = 0; g < 4U; g++) {
    ShengTouchWr32 (Tlmm, tb_tlmm_ctl (TB_GPIO_SPI_MISO + g), PinCfg);
  }

  /* 3. Bind GENI SPI4 SE (0x00A90000) + Wrapper (0x00AC0000) */
  T->Spi.se.ctx      = (VOID *)(UINTN)TB_SE_BASE;
  T->Spi.se.rd       = ShengTouchRd32;
  T->Spi.se.wr       = ShengTouchWr32;
  T->Spi.se.delay_us = ShengTouchDelayUs;
  T->Spi.wrapper.ctx = (VOID *)(UINTN)TB_QUP_WRAPPER_BASE;
  T->Spi.wrapper.rd  = ShengTouchRd32;
  T->Spi.wrapper.wr  = ShengTouchWr32;
  T->Spi.wrapper.delay_us = ShengTouchDelayUs;
  T->Spi.poll_limit  = 300000U;
  T->Spi.poll_only   = 2;

  int Rc = geni_spi_read_info (&T->Spi);
  if (Rc != 0) {
    DEBUG ((DEBUG_ERROR, "[TCH] geni_spi_read_info failed rc=%d\n", Rc));
    return FALSE;
  }

  /* 4. Allocate <4 GiB physically contiguous 128 KiB DMA buffer (SMMU SID 0xA3 is already bypassed in PlatformInitialize) */
  if (T->Spi.info.fifo_disabled) {
    EFI_PHYSICAL_ADDRESS MaxAddr = 0xFFFFFFFFULL;
    T->DmaPages = EFI_SIZE_TO_PAGES (2U * SHENG_TOUCH_DMA_BYTES);
    if (EFI_ERROR (gBS->AllocatePages (AllocateMaxAddress, EfiBootServicesData, T->DmaPages, &MaxAddr))) {
      T->DmaPages = 0;
      DEBUG ((DEBUG_ERROR, "[TCH] DMA buffer alloc failed\n"));
      return FALSE;
    }
    T->DmaPhys = MaxAddr;
    UINT8 *DmaVirt = (UINT8 *)(UINTN)T->DmaPhys;
    ZeroMem (DmaVirt, 2U * SHENG_TOUCH_DMA_BYTES);
    WriteBackInvalidateDataCacheRange (DmaVirt, 2U * SHENG_TOUCH_DMA_BYTES);

    T->Spi.use_dma         = 1;
    T->Spi.dma.ctx         = NULL;
    T->Spi.dma.clean       = ShengTouchDmaClean;
    T->Spi.dma.clean_inval = ShengTouchDmaCleanInval;
    T->Spi.dma.inval       = ShengTouchDmaInval;
    T->Spi.dma.tx_virt     = DmaVirt;
    T->Spi.dma.rx_virt     = DmaVirt + SHENG_TOUCH_DMA_BYTES;
    T->Spi.dma.tx_phys     = (UINT64)T->DmaPhys;
    T->Spi.dma.rx_phys     = (UINT64)T->DmaPhys + SHENG_TOUCH_DMA_BYTES;
    T->Spi.dma.size        = SHENG_TOUCH_DMA_BYTES;
  }

  Rc = geni_spi_init (&T->Spi);
  if (Rc != 0) {
    DEBUG ((DEBUG_ERROR, "[TCH] geni_spi_init failed rc=%d\n", Rc));
    ShengTouchStop (T);
    return FALSE;
  }

  struct tb_clock_choice Choice;
  ZeroMem (&Choice, sizeof (Choice));
  if (tb_choose_clock (LevelHz, TB_DFS_LEVELS, T->Spi.oversampling, TB_SPI_DEFAULT_HZ, &Choice) != 0) {
    DEBUG ((DEBUG_ERROR, "[TCH] tb_choose_clock failed\n"));
    ShengTouchStop (T);
    return FALSE;
  }
  Rc = geni_spi_set_clock (&T->Spi, TB_SPI_DEFAULT_HZ, (UINT32)Choice.sclk_hz, Choice.level);
  if (Rc != 0 || geni_spi_setup (&T->Spi, TB_SPI_MODE, 0U) != 0) {
    DEBUG ((DEBUG_ERROR, "[TCH] geni_spi clock/setup failed rc=%d\n", Rc));
    ShengTouchStop (T);
    return FALSE;
  }

  /* 5. Allocate working buffers for NT36532E protocol & THP matrix */
  T->TxBuf     = AllocatePool (NVT_TRANSFER_LEN + 8U);
  T->RxBuf     = AllocatePool (NVT_READ_MAX + 2U);
  T->FrameBuf  = AllocatePool (NVT_THP_FRAME_LEN);
  T->MatrixBuf = AllocatePool (NVT_NODES * sizeof (INT16));
  T->Core      = AllocatePool (sizeof (struct nvt_touch_core));
  if (T->TxBuf == NULL || T->RxBuf == NULL || T->FrameBuf == NULL || T->MatrixBuf == NULL || T->Core == NULL) {
    ShengTouchStop (T);
    return FALSE;
  }

  T->Bus.ctx      = T;
  T->Bus.xfer     = ShengTouchBusXfer;
  T->Bus.delay_ms = ShengTouchDelayMs;
  ZeroMem (&T->Chip, sizeof (T->Chip));
  T->Chip.bus     = &T->Bus;
  T->Chip.scratch = T->TxBuf;
  T->Chip.rxbuf   = T->RxBuf;

  /* 6. Identify NT36532E chip */
  Rc = nvt_identify (&T->Chip);
  if (Rc != 0) {
    DEBUG ((DEBUG_ERROR, "[TCH] nvt_identify failed rc=%d id=%02x%02x%02x\n",
            Rc, T->Chip.id[0], T->Chip.id[1], T->Chip.id[2]));
    ShengTouchStop (T);
    return FALSE;
  }

  /* 7. Parse & host-download embedded NT36532E firmware (~120 ms @ 19.2 MHz) */
  struct nvt_fw Fw;
  ZeroMem (&Fw, sizeof (Fw));
  Rc = nvt_fw_parse (&Fw, gShengTouchFw, SHENG_TOUCH_FW_BYTES);
  if (Rc != 0) {
    DEBUG ((DEBUG_ERROR, "[TCH] nvt_fw_parse failed rc=%d\n", Rc));
    ShengTouchStop (T);
    return FALSE;
  }
  T->Chip.reset_retries = 40U;
  Rc = nvt_download_firmware (&T->Chip, &Fw);
  if (Rc != 0) {
    DEBUG ((DEBUG_ERROR, "[TCH] nvt_download_firmware failed rc=%d stage=%u\n", Rc, T->Chip.dl_stage));
    ShengTouchStop (T);
    return FALSE;
  }

  struct nvt_fw_info FwInfo;
  ZeroMem (&FwInfo, sizeof (FwInfo));
  Rc = nvt_start_scanning (&T->Chip, &FwInfo);
  if (Rc != 0 && Rc != NVT_ERR_FW) {
    DEBUG ((DEBUG_ERROR, "[TCH] nvt_start_scanning failed rc=%d\n", Rc));
    ShengTouchStop (T);
    return FALSE;
  }

  nvt_touch_reset (T->Core);
  T->Ready = TRUE;

  /* Pre-warm NT36532E 72-frame startup baseline immediately (~250ms) so touch is
   * 100% responsive from the very first tap the moment the menu appears. */
  for (UINT32 Warm = 0U; Warm < 180U; Warm++) {
    UINT8 Pk[NVT_THP_PEEK_LEN];
    if (nvt_peek_frame_header (&T->Chip, Pk) == 0 && nvt_peek_valid (Pk)) {
      UINT32 Counter = nvt_peek_counter (Pk);
      if (Counter != T->LastCounter) {
        UINT32 PeekType = nvt_peek_type (Pk);
        if ((PeekType == 2U || PeekType == 4U) && nvt_peek_data_type (Pk) != NVT_DATA_TYPE_AUX) {
          if (nvt_read_frame (&T->Chip, T->FrameBuf) == 0 && nvt_frame_header_valid (T->FrameBuf)) {
            T->LastCounter = nvt_frame_counter (T->FrameBuf);
            nvt_frame_matrix (T->FrameBuf, T->MatrixBuf);
            struct nvt_contact WarmContacts[4];
            int Wc = nvt_touch_process (T->Core, T->MatrixBuf, nvt_frame_type (T->FrameBuf), WarmContacts, 4);
            if (Wc >= 0) {
              break;
            }
          }
        } else {
          T->LastCounter = Counter;
        }
      }
    }
    gBS->Stall (1500);
  }

  DEBUG ((DEBUG_ERROR, "[TCH] NT36532E ready! pid=0x%04x fw=0x%02x clk=%uHz\n",
          FwInfo.pid, FwInfo.fw_ver, (UINT32)Choice.actual_hz));
  return TRUE;
}

/* Drain pending touch frames after an animation so rapid consecutive taps never stick or drop. */
STATIC VOID
ShengTouchDrain (IN OUT SHENG_TOUCH_CTX *T)
{
  if (T == NULL || !T->Ready) { return; }
  for (UINT32 i = 0U; i < 4U; i++) {
    UINT8 Pk[NVT_THP_PEEK_LEN];
    if (nvt_peek_frame_header (&T->Chip, Pk) != 0 || !nvt_peek_valid (Pk)) { break; }
    UINT32 Counter = nvt_peek_counter (Pk);
    if (Counter == T->LastCounter) { break; }
    UINT32 PeekType = nvt_peek_type (Pk);
    if ((PeekType == 2U || PeekType == 4U) && nvt_peek_data_type (Pk) != NVT_DATA_TYPE_AUX) {
      if (nvt_read_frame (&T->Chip, T->FrameBuf) == 0 && nvt_frame_header_valid (T->FrameBuf)) {
        T->LastCounter = nvt_frame_counter (T->FrameBuf);
        nvt_frame_matrix (T->FrameBuf, T->MatrixBuf);
        struct nvt_contact Tmp[4];
        int Cnt = nvt_touch_process (T->Core, T->MatrixBuf, nvt_frame_type (T->FrameBuf), Tmp, 4);
        if (Cnt == 0) {
          T->FingerDown = FALSE;
          T->DownFrames = 0U;
          T->MissCount  = 0U;
        }
      }
    } else {
      T->LastCounter = Counter;
    }
  }
}

/* Non-blocking single poll step. Returns TRUE with stable screen pixel coords (*OutTapX, *OutTapY) on finger lift (Tap). */
STATIC BOOLEAN
ShengTouchPollTap (IN OUT SHENG_TOUCH_CTX *T, OUT INT32 *OutTapX, OUT INT32 *OutTapY)
{
  if (T == NULL || !T->Ready) { return FALSE; }

  UINT8 Pk[NVT_THP_PEEK_LEN];
  if (nvt_peek_frame_header (&T->Chip, Pk) != 0) { return FALSE; }
  if (!nvt_peek_valid (Pk)) { return FALSE; }

  UINT32 Counter = nvt_peek_counter (Pk);
  if (Counter == T->LastCounter) { return FALSE; }

  UINT32 PeekType = nvt_peek_type (Pk);
  if (PeekType != 2U && PeekType != 4U) {
    T->LastCounter = Counter;
    return FALSE;
  }
  if (nvt_peek_data_type (Pk) == NVT_DATA_TYPE_AUX) {
    T->LastCounter = Counter;
    return FALSE;
  }

  if (nvt_read_frame (&T->Chip, T->FrameBuf) != 0) { return FALSE; }
  if (!nvt_frame_header_valid (T->FrameBuf)) { return FALSE; }
  T->LastCounter = nvt_frame_counter (T->FrameBuf);

  nvt_frame_matrix (T->FrameBuf, T->MatrixBuf);
  struct nvt_contact Contacts[4];
  int Count = nvt_touch_process (T->Core, T->MatrixBuf, nvt_frame_type (T->FrameBuf), Contacts, 4);
  if (Count < 0) {
    return FALSE;
  }

  if (Count > 0) {
    /* Panel orientation verified on sheng: X is direct (0..30479), Y is mirrored (20319 - y). */
    INT32 RawX = Contacts[0].x;
    INT32 RawY = Contacts[0].y;
    if (RawX < 0) { RawX = 0; }
    if (RawX > 30479) { RawX = 30479; }
    if (RawY < 0) { RawY = 0; }
    if (RawY > 20319) { RawY = 20319; }
    INT32 Px = (INT32)(((INT64)RawX * (INT64)T->ScreenW) / 30480);
    INT32 Py = (INT32)(((INT64)(20319 - RawY) * (INT64)T->ScreenH) / 20320);
    T->MissCount = 0U;
    if (!T->FingerDown) {
      T->FingerDown = TRUE;
      T->DownX      = Px;
      T->DownY      = Py;
      T->SumX       = Px;
      T->SumY       = Py;
      T->DownFrames = 1U;
    } else if (T->DownFrames < 3U) {
      /* Average first 3 solid frames to eliminate touch-down edge jitter and lift-off drift */
      T->SumX += Px;
      T->SumY += Py;
      T->DownFrames++;
      T->DownX = (INT32)(T->SumX / (INT64)T->DownFrames);
      T->DownY = (INT32)(T->SumY / (INT64)T->DownFrames);
    }
    T->LastX = Px;
    T->LastY = Py;
    return FALSE;
  }

  /* Finger lifted: require 2 consecutive empty frames (~8ms debounce) to prevent mid-press glitch */
  if (T->FingerDown) {
    T->MissCount++;
    if (T->MissCount < 2U) {
      return FALSE;
    }
    T->FingerDown = FALSE;
    T->MissCount  = 0U;
    T->DownFrames = 0U;
    /* Use stable down centroid (DownX, DownY) so lift-off roll never drifts off target */
    if (OutTapX != NULL) { *OutTapX = T->DownX; }
    if (OutTapY != NULL) { *OutTapY = T->DownY; }
    return TRUE;
  }
  return FALSE;
}

#endif /* SHENG_TOUCH_UEFI_H */
