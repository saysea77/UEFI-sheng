// SPDX-License-Identifier: MIT
// SharkyBootMenu.h — Portable, zero-float, zero-heap full-screen 32-bit GOP
// Glass + Embedded Wallpaper + Smooth Animation renderer for System OS77
// (Xiaomi Pad 6S Pro / SM8550, 3048x2032 native).
//
// Features:
//   - Embedded 1524x1016 Baseline JPEG wallpaper (SharkyBootWallpaper.h) decoded via
//     SharkyJpegDec.h and 2x2 bilinear upscaled to 3048x2032 with subtle edge vignette.
//   - Real 2-pass separable Box Blur frosted-glass cache for:
//       * Top-right device info pill ("Xiaomi Pad 6S Pro  |  XX GB")
//       * Bottom-left OS picker card with animated sliding glass highlight bar
//       * Bottom-right circular gear button with radial fan-out Fastboot & Recovery pills
//   - 4x supersampled 8-bit anti-aliased mono icons (SharkyBootMenuIcons.h) & Inter Display font.
//   - Fast dirty-rect updates (<5 ms/frame) for 60fps-class highlight slide & radial fan animations.
//   - Touch hit-test API (SharkyMenuHitTest) + full hardware key fallback.
#ifndef SHARKY_BOOT_MENU_H
#define SHARKY_BOOT_MENU_H

#include "SharkyBootMenuFont.h"
#include "SharkyBootMenuIcons.h"
#if defined(__has_include)
#if __has_include("SharkyJpegDec.h")
#include "SharkyJpegDec.h"
#else
#include "../../../../../../winuefi/Include/SharkyJpegDec.h"
#endif
#if __has_include("SharkyBootWallpaper.h")
#include "SharkyBootWallpaper.h"
#else
#include "../../../../../../winuefi/Include/SharkyBootWallpaper.h"
#endif
#else
#include "SharkyJpegDec.h"
#include "SharkyBootWallpaper.h"
#endif

#define SHARKY_MENU_ITEM_COUNT  2u
#define SHARKY_MENU_MAX_ITEMS   8u
#define SHARKY_MENU_LABEL_MAX   48u
#define SHARKY_MENU_REF_HEIGHT  2032u

/* Hit-test return codes (>=0 is OS card index 0..ItemCount-1) */
#define SHARKY_HIT_NONE         (-1)
#define SHARKY_HIT_GEAR         (-2)
#define SHARKY_HIT_FASTBOOT     (-3)
#define SHARKY_HIT_RECOVERY     (-4)
#define SHARKY_HIT_OTA          (-5)

/* Palette (0x00RRGGBB) */
#define SHARKY_COL_CANVAS       0x0B0D14u
#define SHARKY_COL_TITLE        0xFFFFFFu
#define SHARKY_COL_GLASS_DARK   0x10121Cu
#define SHARKY_COL_GLASS_PILL   0x121620u
#define SHARKY_COL_WHITE        0xFFFFFFu

typedef enum {
  SharkyPixelBgrx = 0, /* EFI PixelBlueGreenRedReserved8BitPerColor: LE 0x00RRGGBB */
  SharkyPixelRgbx = 1  /* EFI PixelRedGreenBlueReserved8BitPerColor: LE 0x00BBGGRR */
} SHARKY_PIXEL_FORMAT;

typedef struct {
  sharky_u32         *Pixels;
  sharky_u32          Width;
  sharky_u32          Height;
  sharky_u32          Stride; /* PixelsPerScanLine (>= Width) */
  SHARKY_PIXEL_FORMAT Format;
} SHARKY_FB;

typedef struct {
  sharky_i32 X;
  sharky_i32 Y;
  sharky_i32 W;
  sharky_i32 H;
} SHARKY_RECT;

typedef struct {
  sharky_u32  ScaleNum;
  sharky_u32  ScaleDen;
  sharky_u32  ItemCount;
  char        Labels[SHARKY_MENU_MAX_ITEMS][SHARKY_MENU_LABEL_MAX];
  char        PillText[48];
  SHARKY_RECT TitleRect;
  SHARKY_RECT PillRect;
  SHARKY_RECT CardContainer;
  SHARKY_RECT CardRect[SHARKY_MENU_MAX_ITEMS];
  SHARKY_RECT CardsBounds;
  SHARKY_RECT GearRect;
  SHARKY_RECT FanOtaRect;
  SHARKY_RECT FanFastbootRect;
  SHARKY_RECT FanRecoveryRect;
  SHARKY_RECT FanDirtyBounds;
  sharky_i32  ContainerRadius256;
  sharky_i32  RowRadius256;
  sharky_i32  BorderWidth256;
  sharky_i32  PadX;
  sharky_i32  PadY;
  sharky_i32  RowH;
  sharky_i32  RowGap;
  sharky_i32  IconSize;
  sharky_i32  FanIconSize;
  sharky_i32  ChevronSize;
  sharky_i32  GearIconSize;
  sharky_i32  TextInsetX;
  sharky_i32  TextRightPad;
} SHARKY_MENU_LAYOUT;

/* Glass wallpaper + localized blur cache (caller supplies buffers; zero internal malloc). */
typedef struct {
  sharky_u32         *BgPixels;    /* Width * Height packed in Format */
  sharky_u32         *BlurPixels;  /* Width * Height packed in Format (blurred over glass regions) */
  sharky_u32          Width;
  sharky_u32          Height;
  SHARKY_PIXEL_FORMAT Format;
  sharky_u32          Ready;
} SHARKY_GLASS_CTX;

static inline void
SharkyCopyLabel (char *Dst, sharky_u32 DstCap, const char *Src)
{
  if (Dst == NULL || DstCap == 0u) { return; }
  sharky_u32 i = 0u;
  if (Src != NULL) {
    while (Src[i] != '\0' && i + 1u < DstCap) {
      sharky_u8 Ch = (sharky_u8)Src[i];
      Dst[i] = (Ch >= SHARKY_FONT_ASCII_FIRST && Ch <= SHARKY_FONT_ASCII_LAST) ? (char)Ch : ' ';
      i++;
    }
  }
  Dst[i] = '\0';
}

static inline sharky_u32
SharkyPackRgb (SHARKY_PIXEL_FORMAT Fmt, sharky_u8 R, sharky_u8 G, sharky_u8 B)
{
  if (Fmt == SharkyPixelRgbx) {
    return ((sharky_u32)B << 16) | ((sharky_u32)G << 8) | (sharky_u32)R;
  }
  return ((sharky_u32)R << 16) | ((sharky_u32)G << 8) | (sharky_u32)B;
}

static inline sharky_u32
SharkyPackHex (SHARKY_PIXEL_FORMAT Fmt, sharky_u32 RgbHex)
{
  return SharkyPackRgb (
           Fmt,
           (sharky_u8)((RgbHex >> 16) & 0xFFu),
           (sharky_u8)((RgbHex >> 8) & 0xFFu),
           (sharky_u8)(RgbHex & 0xFFu)
           );
}

static inline void
SharkyUnpackPixel (SHARKY_PIXEL_FORMAT Fmt, sharky_u32 Px, sharky_u8 *R, sharky_u8 *G, sharky_u8 *B)
{
  if (Fmt == SharkyPixelRgbx) {
    *R = (sharky_u8)(Px & 0xFFu);
    *G = (sharky_u8)((Px >> 8) & 0xFFu);
    *B = (sharky_u8)((Px >> 16) & 0xFFu);
  } else {
    *R = (sharky_u8)((Px >> 16) & 0xFFu);
    *G = (sharky_u8)((Px >> 8) & 0xFFu);
    *B = (sharky_u8)(Px & 0xFFu);
  }
}

static inline sharky_u32
SharkyBlendRgb (SHARKY_PIXEL_FORMAT Fmt, sharky_u32 BgPx, sharky_u32 FgHex, sharky_u32 Alpha255)
{
  if (Alpha255 == 0u) { return BgPx; }
  if (Alpha255 >= 255u) { return SharkyPackHex (Fmt, FgHex); }
  sharky_u8 Br, Bg, Bb;
  SharkyUnpackPixel (Fmt, BgPx, &Br, &Bg, &Bb);
  sharky_u32 Fr = (FgHex >> 16) & 0xFFu;
  sharky_u32 Fg = (FgHex >> 8) & 0xFFu;
  sharky_u32 Fb = FgHex & 0xFFu;
  sharky_u32 Inv = 255u - Alpha255;
  sharky_u8 Or = (sharky_u8)((Fr * Alpha255 + (sharky_u32)Br * Inv + 127u) / 255u);
  sharky_u8 Og = (sharky_u8)((Fg * Alpha255 + (sharky_u32)Bg * Inv + 127u) / 255u);
  sharky_u8 Ob = (sharky_u8)((Fb * Alpha255 + (sharky_u32)Bb * Inv + 127u) / 255u);
  return SharkyPackRgb (Fmt, Or, Og, Ob);
}

static inline sharky_u32
SharkyBlendPx (SHARKY_PIXEL_FORMAT Fmt, sharky_u32 BgPx, sharky_u32 FgPx, sharky_u32 Alpha255)
{
  if (Alpha255 == 0u) { return BgPx; }
  if (Alpha255 >= 255u) { return FgPx; }
  sharky_u8 Br, Bg, Bb, Fr, Fg, Fb;
  SharkyUnpackPixel (Fmt, BgPx, &Br, &Bg, &Bb);
  SharkyUnpackPixel (Fmt, FgPx, &Fr, &Fg, &Fb);
  sharky_u32 Inv = 255u - Alpha255;
  sharky_u8 Or = (sharky_u8)(((sharky_u32)Fr * Alpha255 + (sharky_u32)Br * Inv + 127u) / 255u);
  sharky_u8 Og = (sharky_u8)(((sharky_u32)Fg * Alpha255 + (sharky_u32)Bg * Inv + 127u) / 255u);
  sharky_u8 Ob = (sharky_u8)(((sharky_u32)Fb * Alpha255 + (sharky_u32)Bb * Inv + 127u) / 255u);
  return SharkyPackRgb (Fmt, Or, Og, Ob);
}

static inline sharky_u64
SharkyISqrt64 (sharky_u64 N)
{
  sharky_u64 Res = 0u;
  sharky_u64 Bit = 1ULL << 62;
  while (Bit > N) { Bit >>= 2; }
  while (Bit != 0u) {
    if (N >= Res + Bit) {
      N -= Res + Bit;
      Res = (Res >> 1) + Bit;
    } else {
      Res >>= 1;
    }
    Bit >>= 2;
  }
  return Res;
}

static inline sharky_i32
SharkyScaleI32 (sharky_i32 Val, sharky_u32 Num, sharky_u32 Den)
{
  if (Num == Den) { return Val; }
  sharky_i64 Prod = (sharky_i64)Val * (sharky_i64)Num;
  if (Prod >= 0) {
    return (sharky_i32)((Prod + (sharky_i64)(Den / 2u)) / (sharky_i64)Den);
  }
  return (sharky_i32)((Prod - (sharky_i64)(Den / 2u)) / (sharky_i64)Den);
}

static inline sharky_i32
SharkyClampCov255 (sharky_i64 Dist256)
{
  sharky_i64 Cov = 128 - Dist256;
  if (Cov <= 0)   { return 0; }
  if (Cov >= 256) { return 255; }
  return (sharky_i32)((Cov * 255 + 128) >> 8);
}

static inline sharky_i64
SharkyRoundedRectSdf256 (
  sharky_i32 Px,
  sharky_i32 Py,
  sharky_i64 Cx256,
  sharky_i64 Cy256,
  sharky_i64 Hx256,
  sharky_i64 Hy256,
  sharky_i64 R256
  )
{
  sharky_i64 X256 = ((sharky_i64)Px << 8) + 128;
  sharky_i64 Y256 = ((sharky_i64)Py << 8) + 128;
  sharky_i64 Dx = X256 - Cx256;
  sharky_i64 Dy = Y256 - Cy256;
  if (Dx < 0) { Dx = -Dx; }
  if (Dy < 0) { Dy = -Dy; }
  sharky_i64 Qx = Dx - (Hx256 - R256);
  sharky_i64 Qy = Dy - (Hy256 - R256);
  if (Qx > 0 && Qy > 0) {
    sharky_u64 Sq = (sharky_u64)Qx * (sharky_u64)Qx + (sharky_u64)Qy * (sharky_u64)Qy;
    return (sharky_i64)SharkyISqrt64 (Sq) - R256;
  }
  return ((Qx > Qy) ? Qx : Qy) - R256;
}

/* ---------- Typography & Mono Icon Helpers ---------- */

static inline void
SharkyDecodeRleStream (
  const sharky_u8 *Data,
  sharky_u32       DataSize,
  sharky_u32       RowOffset,
  sharky_u32       Width,
  sharky_u8       *OutRow
  )
{
  for (sharky_u32 i = 0u; i < Width; i++) { OutRow[i] = 0u; }
  sharky_u32 Pos = RowOffset;
  sharky_u32 X = 0u;
  while (X < Width && Pos < DataSize) {
    sharky_u8 Ctrl = Data[Pos++];
    if ((Ctrl & 0x80u) != 0u) {
      sharky_u32 Cnt = (sharky_u32)(Ctrl & 0x7Fu) + 1u;
      if (Pos >= DataSize) { break; }
      sharky_u8 Val = Data[Pos++];
      if (X + Cnt > Width) { Cnt = Width - X; }
      for (sharky_u32 k = 0u; k < Cnt; k++) { OutRow[X++] = Val; }
    } else {
      sharky_u32 Cnt = (sharky_u32)Ctrl + 1u;
      if (Pos + Cnt > DataSize) { Cnt = DataSize - Pos; }
      if (X + Cnt > Width) { Cnt = Width - X; }
      for (sharky_u32 k = 0u; k < Cnt; k++) { OutRow[X++] = Data[Pos++]; }
    }
  }
}

static inline void
SharkyDecodeRleRow (const SHARKY_GLYPH_RUN *Glyph, sharky_u32 RowIdx, sharky_u8 *OutRow)
{
  if (RowIdx >= Glyph->Height) {
    for (sharky_u32 i = 0u; i < Glyph->Width; i++) { OutRow[i] = 0u; }
    return;
  }
  SharkyDecodeRleStream (Glyph->Data, Glyph->DataSize, Glyph->RowOffsets[RowIdx], Glyph->Width, OutRow);
}

static inline void
SharkyDrawGlyphRunAlpha (
  const SHARKY_FB        *Fb,
  const SHARKY_GLYPH_RUN *Glyph,
  sharky_i32              DstX,
  sharky_i32              DstY,
  sharky_u32              ScaleNum,
  sharky_u32              ScaleDen,
  sharky_u32              FgHex,
  sharky_u32              AlphaScale255
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || Glyph == NULL || Glyph->Width == 0u || Glyph->Height == 0u) { return; }
  if (Glyph->Width > SHARKY_FONT_MAX_RUN_WIDTH || AlphaScale255 == 0u) { return; }

  if (ScaleNum == ScaleDen) {
    sharky_u8 RowBuf[SHARKY_FONT_MAX_RUN_WIDTH];
    sharky_i32 Sw = (sharky_i32)Glyph->Width;
    sharky_i32 Sh = (sharky_i32)Glyph->Height;
    sharky_i32 Y0 = (DstY < 0) ? -DstY : 0;
    sharky_i32 Y1 = Sh;
    if (DstY + Y1 > (sharky_i32)Fb->Height) { Y1 = (sharky_i32)Fb->Height - DstY; }
    sharky_i32 X0 = (DstX < 0) ? -DstX : 0;
    sharky_i32 X1 = Sw;
    if (DstX + X1 > (sharky_i32)Fb->Width) { X1 = (sharky_i32)Fb->Width - DstX; }
    if (X0 >= X1 || Y0 >= Y1) { return; }
    for (sharky_i32 Sy = Y0; Sy < Y1; Sy++) {
      SharkyDecodeRleRow (Glyph, (sharky_u32)Sy, RowBuf);
      sharky_u32 *DstRow = Fb->Pixels + (sharky_usize)(DstY + Sy) * (sharky_usize)Fb->Stride + DstX;
      for (sharky_i32 Sx = X0; Sx < X1; Sx++) {
        sharky_u32 A = ((sharky_u32)RowBuf[Sx] * AlphaScale255 + 127u) / 255u;
        if (A != 0u) {
          DstRow[Sx] = SharkyBlendRgb (Fb->Format, DstRow[Sx], FgHex, A);
        }
      }
    }
    return;
  }

  sharky_i32 DstW = SharkyScaleI32 ((sharky_i32)Glyph->Width,  ScaleNum, ScaleDen);
  sharky_i32 DstH = SharkyScaleI32 ((sharky_i32)Glyph->Height, ScaleNum, ScaleDen);
  if (DstW <= 0 || DstH <= 0) { return; }
  sharky_u8 Row0[SHARKY_FONT_MAX_RUN_WIDTH];
  sharky_u8 Row1[SHARKY_FONT_MAX_RUN_WIDTH];
  sharky_u32 Cached0 = 0xFFFFFFFFu, Cached1 = 0xFFFFFFFFu;
  sharky_i32 Dy0 = (DstY < 0) ? -DstY : 0;
  sharky_i32 Dy1 = DstH;
  if (DstY + Dy1 > (sharky_i32)Fb->Height) { Dy1 = (sharky_i32)Fb->Height - DstY; }
  sharky_i32 Dx0 = (DstX < 0) ? -DstX : 0;
  sharky_i32 Dx1 = DstW;
  if (DstX + Dx1 > (sharky_i32)Fb->Width) { Dx1 = (sharky_i32)Fb->Width - DstX; }
  if (Dx0 >= Dx1 || Dy0 >= Dy1) { return; }

  sharky_u32 SrcW = Glyph->Width, SrcH = Glyph->Height;
  for (sharky_i32 Dy = Dy0; Dy < Dy1; Dy++) {
    sharky_i64 Sy256 = ((((sharky_i64)Dy * 2 + 1) * (sharky_i64)SrcH * 128) / (sharky_i64)DstH) - 128;
    if (Sy256 < 0) { Sy256 = 0; }
    sharky_u32 Sy0 = (sharky_u32)(Sy256 >> 8);
    if (Sy0 >= SrcH) { Sy0 = SrcH - 1u; }
    sharky_u32 Sy1 = (Sy0 + 1u < SrcH) ? (Sy0 + 1u) : (SrcH - 1u);
    sharky_u32 Fy = (sharky_u32)(Sy256 & 0xFF);
    if (Cached0 != Sy0) { SharkyDecodeRleRow (Glyph, Sy0, Row0); Cached0 = Sy0; }
    if (Cached1 != Sy1) {
      if (Sy1 == Sy0) { for (sharky_u32 i = 0u; i < SrcW; i++) { Row1[i] = Row0[i]; } }
      else { SharkyDecodeRleRow (Glyph, Sy1, Row1); }
      Cached1 = Sy1;
    }
    sharky_u32 *DstRow = Fb->Pixels + (sharky_usize)(DstY + Dy) * (sharky_usize)Fb->Stride + DstX;
    for (sharky_i32 Dx = Dx0; Dx < Dx1; Dx++) {
      sharky_i64 Sx256 = ((((sharky_i64)Dx * 2 + 1) * (sharky_i64)SrcW * 128) / (sharky_i64)DstW) - 128;
      if (Sx256 < 0) { Sx256 = 0; }
      sharky_u32 Sx0 = (sharky_u32)(Sx256 >> 8);
      if (Sx0 >= SrcW) { Sx0 = SrcW - 1u; }
      sharky_u32 Sx1 = (Sx0 + 1u < SrcW) ? (Sx0 + 1u) : (SrcW - 1u);
      sharky_u32 Fx = (sharky_u32)(Sx256 & 0xFF);
      sharky_u32 Top = Row0[Sx0] * (256u - Fx) + Row0[Sx1] * Fx;
      sharky_u32 Bot = Row1[Sx0] * (256u - Fx) + Row1[Sx1] * Fx;
      sharky_u32 A   = (Top * (256u - Fy) + Bot * Fy + 32768u) >> 16;
      A = (A * AlphaScale255 + 127u) / 255u;
      if (A > 255u) { A = 255u; }
      if (A != 0u) { DstRow[Dx] = SharkyBlendRgb (Fb->Format, DstRow[Dx], FgHex, A); }
    }
  }
}

static inline sharky_i32
SharkyLookupKern256 (sharky_u8 Left, sharky_u8 Right)
{
  if (SHARKY_FONT_KERN_COUNT == 0u) { return 0; }
  sharky_u16 Key = (sharky_u16)(((sharky_u16)Left << 8) | (sharky_u16)Right);
  sharky_u32 Lo = 0u, Hi = SHARKY_FONT_KERN_COUNT;
  while (Lo < Hi) {
    sharky_u32 Mid = Lo + ((Hi - Lo) >> 1);
    sharky_u16 Val = gSharkyItemKerns[Mid].Pair;
    if (Val == Key) { return (sharky_i32)gSharkyItemKerns[Mid].Kern256; }
    if (Val < Key) { Lo = Mid + 1u; } else { Hi = Mid; }
  }
  return 0;
}

static inline const SHARKY_ASCII_GLYPH *
SharkyAsciiGlyph (sharky_u8 Ch)
{
  if (Ch < SHARKY_FONT_ASCII_FIRST || Ch > SHARKY_FONT_ASCII_LAST) { Ch = (sharky_u8)'?'; }
  return &gSharkyItemGlyphs[Ch - SHARKY_FONT_ASCII_FIRST];
}

static inline sharky_i32
SharkyMeasureAscii256 (const char *Text, sharky_u32 Len)
{
  sharky_i32 Total256 = 0;
  sharky_u8 Prev = 0u;
  for (sharky_u32 i = 0u; i < Len && Text[i] != '\0'; i++) {
    sharky_u8 Ch = (sharky_u8)Text[i];
    if (Ch < SHARKY_FONT_ASCII_FIRST || Ch > SHARKY_FONT_ASCII_LAST) { Ch = (sharky_u8)'?'; }
    if (Prev != 0u) { Total256 += SharkyLookupKern256 (Prev, Ch); }
    Total256 += (sharky_i32)SharkyAsciiGlyph (Ch)->Advance256;
    Prev = Ch;
  }
  return Total256;
}

static inline void
SharkyDrawAsciiGlyphAlpha (
  const SHARKY_FB          *Fb,
  const SHARKY_ASCII_GLYPH *G,
  sharky_i32                DstX,
  sharky_i32                DstY,
  sharky_u32                ScaleNum,
  sharky_u32                ScaleDen,
  sharky_u32                FgHex,
  sharky_u32                AlphaScale255
  )
{
  if (G == NULL || G->Width == 0u || G->Height == 0u || G->Width > SHARKY_FONT_MAX_GLYPH_W || AlphaScale255 == 0u) {
    return;
  }
  const sharky_u8  *Data    = gSharkyItemRleData + G->DataOffset;
  const sharky_u32 *RowOffs = gSharkyItemRowOffsets + G->RowOffIdx;

  if (ScaleNum == ScaleDen) {
    sharky_u8 RowBuf[SHARKY_FONT_MAX_GLYPH_W];
    sharky_i32 Sw = (sharky_i32)G->Width, Sh = (sharky_i32)G->Height;
    sharky_i32 Y0 = (DstY < 0) ? -DstY : 0;
    sharky_i32 Y1 = Sh;
    if (DstY + Y1 > (sharky_i32)Fb->Height) { Y1 = (sharky_i32)Fb->Height - DstY; }
    sharky_i32 X0 = (DstX < 0) ? -DstX : 0;
    sharky_i32 X1 = Sw;
    if (DstX + X1 > (sharky_i32)Fb->Width) { X1 = (sharky_i32)Fb->Width - DstX; }
    if (X0 >= X1 || Y0 >= Y1) { return; }
    for (sharky_i32 Sy = Y0; Sy < Y1; Sy++) {
      SharkyDecodeRleStream (Data, G->DataSize, RowOffs[Sy], G->Width, RowBuf);
      sharky_u32 *DstRow = Fb->Pixels + (sharky_usize)(DstY + Sy) * (sharky_usize)Fb->Stride + DstX;
      for (sharky_i32 Sx = X0; Sx < X1; Sx++) {
        sharky_u32 A = ((sharky_u32)RowBuf[Sx] * AlphaScale255 + 127u) / 255u;
        if (A != 0u) { DstRow[Sx] = SharkyBlendRgb (Fb->Format, DstRow[Sx], FgHex, A); }
      }
    }
    return;
  }

  sharky_i32 DstW = SharkyScaleI32 ((sharky_i32)G->Width,  ScaleNum, ScaleDen);
  sharky_i32 DstH = SharkyScaleI32 ((sharky_i32)G->Height, ScaleNum, ScaleDen);
  if (DstW <= 0 || DstH <= 0) { return; }
  sharky_u8 Row0[SHARKY_FONT_MAX_GLYPH_W], Row1[SHARKY_FONT_MAX_GLYPH_W];
  sharky_u32 Cached0 = 0xFFFFFFFFu, Cached1 = 0xFFFFFFFFu;
  sharky_i32 Dy0 = (DstY < 0) ? -DstY : 0;
  sharky_i32 Dy1 = DstH;
  if (DstY + Dy1 > (sharky_i32)Fb->Height) { Dy1 = (sharky_i32)Fb->Height - DstY; }
  sharky_i32 Dx0 = (DstX < 0) ? -DstX : 0;
  sharky_i32 Dx1 = DstW;
  if (DstX + Dx1 > (sharky_i32)Fb->Width) { Dx1 = (sharky_i32)Fb->Width - DstX; }
  if (Dx0 >= Dx1 || Dy0 >= Dy1) { return; }

  sharky_u32 SrcW = G->Width, SrcH = G->Height;
  for (sharky_i32 Dy = Dy0; Dy < Dy1; Dy++) {
    sharky_i64 Sy256 = ((((sharky_i64)Dy * 2 + 1) * (sharky_i64)SrcH * 128) / (sharky_i64)DstH) - 128;
    if (Sy256 < 0) { Sy256 = 0; }
    sharky_u32 Sy0 = (sharky_u32)(Sy256 >> 8);
    if (Sy0 >= SrcH) { Sy0 = SrcH - 1u; }
    sharky_u32 Sy1 = (Sy0 + 1u < SrcH) ? (Sy0 + 1u) : (SrcH - 1u);
    sharky_u32 Fy = (sharky_u32)(Sy256 & 0xFF);
    if (Cached0 != Sy0) { SharkyDecodeRleStream (Data, G->DataSize, RowOffs[Sy0], SrcW, Row0); Cached0 = Sy0; }
    if (Cached1 != Sy1) {
      if (Sy1 == Sy0) { for (sharky_u32 i = 0u; i < SrcW; i++) { Row1[i] = Row0[i]; } }
      else { SharkyDecodeRleStream (Data, G->DataSize, RowOffs[Sy1], SrcW, Row1); }
      Cached1 = Sy1;
    }
    sharky_u32 *DstRow = Fb->Pixels + (sharky_usize)(DstY + Dy) * (sharky_usize)Fb->Stride + DstX;
    for (sharky_i32 Dx = Dx0; Dx < Dx1; Dx++) {
      sharky_i64 Sx256 = ((((sharky_i64)Dx * 2 + 1) * (sharky_i64)SrcW * 128) / (sharky_i64)DstW) - 128;
      if (Sx256 < 0) { Sx256 = 0; }
      sharky_u32 Sx0 = (sharky_u32)(Sx256 >> 8);
      if (Sx0 >= SrcW) { Sx0 = SrcW - 1u; }
      sharky_u32 Sx1 = (Sx0 + 1u < SrcW) ? (Sx0 + 1u) : (SrcW - 1u);
      sharky_u32 Fx = (sharky_u32)(Sx256 & 0xFF);
      sharky_u32 Top = Row0[Sx0] * (256u - Fx) + Row0[Sx1] * Fx;
      sharky_u32 Bot = Row1[Sx0] * (256u - Fx) + Row1[Sx1] * Fx;
      sharky_u32 A   = (Top * (256u - Fy) + Bot * Fy + 32768u) >> 16;
      A = (A * AlphaScale255 + 127u) / 255u;
      if (A > 255u) { A = 255u; }
      if (A != 0u) { DstRow[Dx] = SharkyBlendRgb (Fb->Format, DstRow[Dx], FgHex, A); }
    }
  }
}

static inline void
SharkyDrawAsciiStringAlpha (
  const SHARKY_FB *Fb,
  const char      *Text,
  sharky_i32       DstX,
  sharky_i32       CenterY,
  sharky_i32       MaxW,
  sharky_u32       ScaleNum,
  sharky_u32       ScaleDen,
  sharky_u32       FgHex,
  sharky_u32       AlphaScale255
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || Text == NULL || Text[0] == '\0' || MaxW <= 0 || AlphaScale255 == 0u) {
    return;
  }
  char RenderBuf[SHARKY_MENU_LABEL_MAX + 4u];
  sharky_u32 Len = 0u;
  while (Text[Len] != '\0' && Len < SHARKY_MENU_LABEL_MAX - 1u) {
    RenderBuf[Len] = Text[Len];
    Len++;
  }
  RenderBuf[Len] = '\0';

  sharky_i32 MaxSrc256 = (ScaleNum > 0u)
                           ? (sharky_i32)(((sharky_i64)MaxW * (sharky_i64)ScaleDen * 256) / (sharky_i64)ScaleNum)
                           : (MaxW * 256);
  if (SharkyMeasureAscii256 (RenderBuf, Len) > MaxSrc256) {
    sharky_i32 Ellipsis256 = SharkyMeasureAscii256 ("...", 3u);
    sharky_u32 FitLen = Len;
    while (FitLen > 0u && SharkyMeasureAscii256 (RenderBuf, FitLen) + Ellipsis256 > MaxSrc256) { FitLen--; }
    while (FitLen > 0u && RenderBuf[FitLen - 1u] == ' ') { FitLen--; }
    RenderBuf[FitLen + 0u] = '.';
    RenderBuf[FitLen + 1u] = '.';
    RenderBuf[FitLen + 2u] = '.';
    RenderBuf[FitLen + 3u] = '\0';
    Len = FitLen + 3u;
  }

  sharky_i32 Pen256 = 0;
  sharky_u8 Prev = 0u;
  for (sharky_u32 i = 0u; i < Len; i++) {
    sharky_u8 Ch = (sharky_u8)RenderBuf[i];
    if (Ch < SHARKY_FONT_ASCII_FIRST || Ch > SHARKY_FONT_ASCII_LAST) { Ch = (sharky_u8)'?'; }
    if (Prev != 0u) { Pen256 += SharkyLookupKern256 (Prev, Ch); }
    const SHARKY_ASCII_GLYPH *G = SharkyAsciiGlyph (Ch);
    if (G->Width > 0u && G->Height > 0u) {
      sharky_i32 SrcX256 = Pen256 + ((sharky_i32)G->BearingX << 8);
      sharky_i32 Gx = DstX + ((SharkyScaleI32 (SrcX256, ScaleNum, ScaleDen) + 128) >> 8);
      sharky_i32 Gy = CenterY + SharkyScaleI32 ((sharky_i32)G->BearingY, ScaleNum, ScaleDen);
      SharkyDrawAsciiGlyphAlpha (Fb, G, Gx, Gy, ScaleNum, ScaleDen, FgHex, AlphaScale255);
    }
    Pen256 += (sharky_i32)G->Advance256;
    Prev = Ch;
  }
}

/* Decode PackBits-encoded 8-bit mono icon (max 64x64 = 4096 bytes) onto stack buffer and composite with bilinear scaling. */
static inline void
SharkyDrawMonoIcon (
  const SHARKY_FB        *Fb,
  const SHARKY_MONO_ICON *Icon,
  sharky_i32              IcCx,
  sharky_i32              IcCy,
  sharky_i32              Size,
  sharky_u32              FgHex,
  sharky_u32              AlphaScale255
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || Icon == NULL || Size <= 0 || AlphaScale255 == 0u) { return; }
  if (Icon->Width == 0u || Icon->Height == 0u || Icon->Width > 64u || Icon->Height > 64u) { return; }

  sharky_u8 Mask[64u * 64u];
  sharky_u32 Total = (sharky_u32)Icon->Width * (sharky_u32)Icon->Height;
  SharkyDecodeRleStream (Icon->Data, Icon->DataSize, 0u, Total, Mask);

  sharky_i32 DstX = IcCx - Size / 2;
  sharky_i32 DstY = IcCy - Size / 2;
  sharky_i32 Dy0 = (DstY < 0) ? -DstY : 0;
  sharky_i32 Dy1 = Size;
  if (DstY + Dy1 > (sharky_i32)Fb->Height) { Dy1 = (sharky_i32)Fb->Height - DstY; }
  sharky_i32 Dx0 = (DstX < 0) ? -DstX : 0;
  sharky_i32 Dx1 = Size;
  if (DstX + Dx1 > (sharky_i32)Fb->Width) { Dx1 = (sharky_i32)Fb->Width - DstX; }
  if (Dx0 >= Dx1 || Dy0 >= Dy1) { return; }

  sharky_u32 SrcW = Icon->Width, SrcH = Icon->Height;
  for (sharky_i32 Dy = Dy0; Dy < Dy1; Dy++) {
    sharky_i64 Sy256 = ((((sharky_i64)Dy * 2 + 1) * (sharky_i64)SrcH * 128) / (sharky_i64)Size) - 128;
    if (Sy256 < 0) { Sy256 = 0; }
    sharky_u32 Sy0 = (sharky_u32)(Sy256 >> 8);
    if (Sy0 >= SrcH) { Sy0 = SrcH - 1u; }
    sharky_u32 Sy1 = (Sy0 + 1u < SrcH) ? (Sy0 + 1u) : (SrcH - 1u);
    sharky_u32 Fy = (sharky_u32)(Sy256 & 0xFF);
    const sharky_u8 *R0 = Mask + Sy0 * SrcW;
    const sharky_u8 *R1 = Mask + Sy1 * SrcW;
    sharky_u32 *DstRow = Fb->Pixels + (sharky_usize)(DstY + Dy) * (sharky_usize)Fb->Stride + DstX;
    for (sharky_i32 Dx = Dx0; Dx < Dx1; Dx++) {
      sharky_i64 Sx256 = ((((sharky_i64)Dx * 2 + 1) * (sharky_i64)SrcW * 128) / (sharky_i64)Size) - 128;
      if (Sx256 < 0) { Sx256 = 0; }
      sharky_u32 Sx0 = (sharky_u32)(Sx256 >> 8);
      if (Sx0 >= SrcW) { Sx0 = SrcW - 1u; }
      sharky_u32 Sx1 = (Sx0 + 1u < SrcW) ? (Sx0 + 1u) : (SrcW - 1u);
      sharky_u32 Fx = (sharky_u32)(Sx256 & 0xFF);
      sharky_u32 Top = R0[Sx0] * (256u - Fx) + R0[Sx1] * Fx;
      sharky_u32 Bot = R1[Sx0] * (256u - Fx) + R1[Sx1] * Fx;
      sharky_u32 A   = (Top * (256u - Fy) + Bot * Fy + 32768u) >> 16;
      A = (A * AlphaScale255 + 127u) / 255u;
      if (A > 255u) { A = 255u; }
      if (A != 0u) { DstRow[Dx] = SharkyBlendRgb (Fb->Format, DstRow[Dx], FgHex, A); }
    }
  }
}

static inline sharky_u32
SharkyLabelHasCi (const char *Hay, const char *Needle)
{
  if (Hay == NULL || Needle == NULL || Needle[0] == '\0') { return 0u; }
  for (sharky_u32 i = 0u; Hay[i] != '\0'; i++) {
    sharky_u32 j = 0u;
    while (Needle[j] != '\0' && Hay[i + j] != '\0') {
      char A = Hay[i + j], B = Needle[j];
      if (A >= 'A' && A <= 'Z') { A = (char)(A + 32); }
      if (B >= 'A' && B <= 'Z') { B = (char)(B + 32); }
      if (A != B) { break; }
      j++;
    }
    if (Needle[j] == '\0') { return 1u; }
  }
  return 0u;
}

static inline const SHARKY_MONO_ICON *
SharkySelectMonoIcon (const char *Label)
{
  if (SharkyLabelHasCi (Label, "win"))      { return &gSharkyMonoIconWindows; }
  if (SharkyLabelHasCi (Label, "mac"))      { return &gSharkyMonoIconMacos; }
  if (SharkyLabelHasCi (Label, "hyper") ||
      SharkyLabelHasCi (Label, "android"))  { return &gSharkyMonoIconAndroid; }
  if (SharkyLabelHasCi (Label, "recovery")) { return &gSharkyMonoIconRecovery; }
  if (SharkyLabelHasCi (Label, "fastboot")) { return &gSharkyMonoIconFastboot; }
  return &gSharkyMonoIconLinux;
}

/* Pre-rendered 8-bit antialiased PackBits RLE Chinese glyph run: 安装与更新 (190x37) */
static const sharky_u8 gSharkyOtaLabelRle[2947] = {
  0x8Fu, 0x00u, 0x05u, 0x08u, 0x36u, 0x69u, 0x9Cu, 0xCEu, 0x9Au, 0x98u, 0x00u, 0x00u, 0x04u, 0x83u, 0xFFu, 0x00u,
  0xC4u, 0x87u, 0x00u, 0x00u, 0x40u, 0x83u, 0xFFu, 0x00u, 0xB0u, 0x8Eu, 0x00u, 0x00u, 0x3Cu, 0x84u, 0xFFu, 0x00u,
  0x66u, 0xC5u, 0x00u, 0x05u, 0x1Fu, 0x4Fu, 0x7Eu, 0xADu, 0xDCu, 0x6Fu, 0x92u, 0x00u, 0x05u, 0x13u, 0x65u, 0xBBu,
  0x7Fu, 0x00u, 0x00u, 0x8Eu, 0x00u, 0x01u, 0x74u, 0xFBu, 0x83u, 0xFFu, 0x01u, 0xF1u, 0x08u, 0x91u, 0x00u, 0x02u,
  0x12u, 0xBAu, 0x70u, 0x82u, 0x00u, 0x00u, 0x04u, 0x83u, 0xFFu, 0x00u, 0xC4u, 0x87u, 0x00u, 0x00u, 0x40u, 0x83u,
  0xFFu, 0x00u, 0xB0u, 0x8Eu, 0x00u, 0x00u, 0x4Bu, 0x84u, 0xFFu, 0x00u, 0x55u, 0x99u, 0x00u, 0x00u, 0xB4u, 0xA1u,
  0xFFu, 0x00u, 0xB4u, 0x87u, 0x00u, 0x00u, 0x9Du, 0x83u, 0xFFu, 0x00u, 0xD3u, 0x8Eu, 0x00u, 0x09u, 0x16u, 0x4Bu,
  0x8Bu, 0xCCu, 0xFDu, 0xFFu, 0xFFu, 0xEAu, 0x07u, 0x00u, 0x8Eu, 0x00u, 0x00u, 0x32u, 0x85u, 0xFFu, 0x00u, 0x54u,
  0x90u, 0x00u, 0x07u, 0x28u, 0xDBu, 0xFFu, 0xFFu, 0xA5u, 0x09u, 0x00u, 0x04u, 0x83u, 0xFFu, 0x00u, 0xC4u, 0x87u,
  0x00u, 0x00u, 0x40u, 0x83u, 0xFFu, 0x00u, 0xB0u, 0x8Eu, 0x00u, 0x00u, 0x5Au, 0x84u, 0xFFu, 0x00u, 0x44u, 0x99u,
  0x00u, 0x00u, 0xB4u, 0xA1u, 0xFFu, 0x00u, 0xB4u, 0x87u, 0x00u, 0x01u, 0x26u, 0xFDu, 0x83u, 0xFFu, 0x00u, 0x2Eu,
  0x86u, 0x00u, 0x06u, 0x03u, 0x21u, 0x43u, 0x65u, 0x89u, 0xB6u, 0xE6u, 0x87u, 0xFFu, 0x01u, 0x61u, 0x00u, 0x8Fu,
  0x00u, 0x00u, 0xD3u, 0x84u, 0xFFu, 0x00u, 0xAEu, 0x8Fu, 0x00u, 0x01u, 0x34u, 0xF0u, 0x83u, 0xFFu, 0x02u, 0xCBu,
  0x1Bu, 0x04u, 0x83u, 0xFFu, 0x00u, 0xC4u, 0x87u, 0x00u, 0x00u, 0x40u, 0x83u, 0xFFu, 0x00u, 0xB0u, 0x8Eu, 0x00u,
  0x00u, 0x69u, 0x84u, 0xFFu, 0x00u, 0x34u, 0x99u, 0x00u, 0x00u, 0xB4u, 0xA1u, 0xFFu, 0x03u, 0xB4u, 0x00u, 0x00u,
  0x84u, 0x90u, 0xFFu, 0x02u, 0x98u, 0x00u, 0x78u, 0x8Du, 0xFFu, 0x01u, 0xD0u, 0x00u, 0x02u, 0x00u, 0x00u, 0xE4u,
  0xA0u, 0xFFu, 0x04u, 0x08u, 0x00u, 0x00u, 0x06u, 0xA5u, 0x84u, 0xFFu, 0x01u, 0xE6u, 0x35u, 0x83u, 0xFFu, 0x01u,
  0xC4u, 0x4Cu, 0x93u, 0xFFu, 0x00u, 0xB4u, 0x86u, 0x00u, 0x00u, 0x78u, 0x9Cu, 0xFFu, 0x03u, 0x70u, 0x00u, 0x00u,
  0xB4u, 0xA1u, 0xFFu, 0x03u, 0xB4u, 0x00u, 0x00u, 0x84u, 0x90u, 0xFFu, 0x02u, 0x98u, 0x00u, 0x78u, 0x8Eu, 0xFFu,
  0x00u, 0x35u, 0x02u, 0x00u, 0x00u, 0xE4u, 0xA0u, 0xFFu, 0x00u, 0x08u, 0x82u, 0x00u, 0x01u, 0x01u, 0x93u, 0x83u,
  0xFFu, 0x01u, 0xCAu, 0x1Au, 0x83u, 0xFFu, 0x01u, 0xC4u, 0x4Cu, 0x93u, 0xFFu, 0x00u, 0xB4u, 0x86u, 0x00u, 0x00u,
  0x87u, 0x9Cu, 0xFFu, 0x03u, 0x70u, 0x00u, 0x00u, 0x21u, 0x8Du, 0x30u, 0x00u, 0x8Eu, 0x83u, 0xFFu, 0x00u, 0xBBu,
  0x8Du, 0x30u, 0x03u, 0x21u, 0x00u, 0x00u, 0x84u, 0x90u, 0xFFu, 0x02u, 0x98u, 0x00u, 0x78u, 0x8Au, 0xFFu, 0x04u,
  0xD8u, 0x97u, 0x57u, 0x17u, 0x00u, 0x02u, 0x00u, 0x00u, 0xE4u, 0xA0u, 0xFFu, 0x00u, 0x08u, 0x84u, 0x00u, 0x05u,
  0x86u, 0xFFu, 0xFFu, 0xB1u, 0x0Au, 0x04u, 0x83u, 0xFFu, 0x01u, 0xC4u, 0x4Cu, 0x93u, 0xFFu, 0x00u, 0xB4u, 0x86u,
  0x00u, 0x00u, 0x96u, 0x9Cu, 0xFFu, 0x00u, 0x70u, 0x90u, 0x00u, 0x00u, 0x74u, 0x83u, 0xFFu, 0x00u, 0xACu, 0x90u,
  0x00u, 0x00u, 0x84u, 0x90u, 0xFFu, 0x02u, 0x98u, 0x00u, 0x78u, 0x83u, 0xFFu, 0x06u, 0xFEu, 0xE2u, 0xBCu, 0x95u,
  0x6Eu, 0x47u, 0x17u, 0x84u, 0x00u, 0x02u, 0x00u, 0x00u, 0xE4u, 0xA0u, 0xFFu, 0x00u, 0x08u, 0x85u, 0x00u, 0x04u,
  0x80u, 0x94u, 0x02u, 0x00u, 0x19u, 0x83u, 0xFFu, 0x01u, 0xC4u, 0x4Cu, 0x93u, 0xFFu, 0x00u, 0xB4u, 0x86u, 0x00u,
  0x00u, 0xA5u, 0x9Cu, 0xFFu, 0x00u, 0x70u, 0x84u, 0x00u, 0x00u, 0xD8u, 0x9Cu, 0xFFu, 0x00u, 0x10u, 0x83u, 0x00u,
  0x06u, 0x14u, 0x28u, 0x28u, 0x2Au, 0x73u, 0xDBu, 0xB3u, 0x84u, 0x28u, 0x08u, 0x78u, 0xF4u, 0xA1u, 0x45u, 0x28u,
  0x28u, 0x17u, 0x00u, 0x78u, 0x83u, 0xFFu, 0x00u, 0x6Du, 0x8Au, 0x00u, 0x02u, 0x00u, 0x00u, 0xE4u, 0x83u, 0xFFu,
  0x00u, 0xCEu, 0x95u, 0x9Cu, 0x00u, 0xBEu, 0x84u, 0xFFu, 0x00u, 0x08u, 0x86u, 0x00u, 0x03u, 0x07u, 0x53u, 0xB2u,
  0xFBu, 0x83u, 0xFFu, 0x01u, 0xC4u, 0x09u, 0x86u, 0x20u, 0x00u, 0x58u, 0x83u, 0xFFu, 0x00u, 0xBAu, 0x86u, 0x20u,
  0x00u, 0x16u, 0x86u, 0x00u, 0x00u, 0xB4u, 0x83u, 0xFFu, 0x00u, 0xFBu, 0x97u, 0xDCu, 0x00u, 0x60u, 0x84u, 0x00u,
  0x00u, 0xD8u, 0x9Cu, 0xFFu, 0x00u, 0x10u, 0x85u, 0x00u, 0x05u, 0x61u, 0xE1u, 0xFFu, 0xFFu, 0xFDu, 0x38u, 0x82u,
  0x00u, 0x09u, 0x0Eu, 0xE3u, 0xFFu, 0xFFu, 0xFEu, 0xBEu, 0x2Bu, 0x00u, 0x00u, 0x78u, 0x83u, 0xFFu, 0x00u, 0x6Cu,
  0x8Au, 0x00u, 0x02u, 0x00u, 0x00u, 0xE4u, 0x83u, 0xFFu, 0x00u, 0x80u, 0x84u, 0x00u, 0x04u, 0x01u, 0xCEu, 0xB0u,
  0x6Du, 0x2Au, 0x8Bu, 0x00u, 0x00u, 0x58u, 0x84u, 0xFFu, 0x00u, 0x08u, 0x83u, 0x00u, 0x03u, 0x02u, 0x3Fu, 0x97u,
  0xEEu, 0x86u, 0xFFu, 0x00u, 0xC4u, 0x87u, 0x00u, 0x00u, 0x40u, 0x83u, 0xFFu, 0x00u, 0xB0u, 0x8Eu, 0x00u, 0x00u,
  0xC3u, 0x83u, 0xFFu, 0x00u, 0xD5u, 0x9Du, 0x00u, 0x00u, 0xD8u, 0x9Cu, 0xFFu, 0x00u, 0x10u, 0x85u, 0x00u, 0x01u,
  0x3Bu, 0xFDu, 0x82u, 0xFFu, 0x04u, 0xD2u, 0x03u, 0x00u, 0x00u, 0x9Bu, 0x83u, 0xFFu, 0x04u, 0xC4u, 0x05u, 0x00u,
  0x00u, 0x78u, 0x83u, 0xFFu, 0x00u, 0x6Cu, 0x8Au, 0x00u, 0x02u, 0x00u, 0x00u, 0xE4u, 0x83u, 0xFFu, 0x00u, 0x80u,
  0x84u, 0x00u, 0x00u, 0x47u, 0x83u, 0xFFu, 0x02u, 0xE7u, 0xA4u, 0x17u, 0x88u, 0x00u, 0x00u, 0x58u, 0x84u, 0xFFu,
  0x05u, 0x08u, 0x00u, 0x01u, 0x3Cu, 0x93u, 0xE6u, 0x89u, 0xFFu, 0x00u, 0xC4u, 0x87u, 0x00u, 0x00u, 0x40u, 0x83u,
  0xFFu, 0x00u, 0xB0u, 0x8Eu, 0x00u, 0x00u, 0xD2u, 0x83u, 0xFFu, 0x00u, 0xC4u, 0x9Du, 0x00u, 0x00u, 0xD8u, 0x83u,
  0xFFu, 0x00u, 0xF9u, 0x85u, 0xF8u, 0x00u, 0xFBu, 0x83u, 0xFFu, 0x00u, 0xFDu, 0x86u, 0xF8u, 0x84u, 0xFFu, 0x00u,
  0x10u, 0x86u, 0x00u, 0x00u, 0x88u, 0x83u, 0xFFu, 0x02u, 0x6Cu, 0x00u, 0x4Bu, 0x83u, 0xFFu, 0x01u, 0xE5u, 0x18u,
  0x82u, 0x00u, 0x00u, 0x78u, 0x83u, 0xFFu, 0x00u, 0x6Cu, 0x8Au, 0x00u, 0x02u, 0x00u, 0x00u, 0xE4u, 0x83u, 0xFFu,
  0x00u, 0x80u, 0x84u, 0x00u, 0x00u, 0xAFu, 0x84u, 0xFFu, 0x01u, 0xD3u, 0x01u, 0x88u, 0x00u, 0x00u, 0x58u, 0x84u,
  0xFFu, 0x02u, 0x08u, 0x00u, 0x57u, 0x8Cu, 0xFFu, 0x02u, 0xC4u, 0x00u, 0x58u, 0x91u, 0xFFu, 0x00u, 0xD8u, 0x87u,
  0x00u, 0x00u, 0xE1u, 0x83u, 0xFFu, 0x00u, 0xB4u, 0x9Du, 0x00u, 0x00u, 0xD8u, 0x83u, 0xFFu, 0x00u, 0x20u, 0x85u,
  0x00u, 0x00u, 0x74u, 0x83u, 0xFFu, 0x00u, 0xACu, 0x86u, 0x00u, 0x00u, 0xE8u, 0x83u, 0xFFu, 0x00u, 0x10u, 0x82u,
  0x00u, 0x00u, 0x30u, 0x92u, 0xFFu, 0x01u, 0x68u, 0x78u, 0x8Eu, 0xFFu, 0x00u, 0x68u, 0x8Bu, 0x00u, 0x01u, 0x1Au,
  0xFBu, 0x84u, 0xFFu, 0x00u, 0x57u, 0x91u, 0x00u, 0x01u, 0x0Fu, 0xFAu, 0x86u, 0xFFu, 0x00u, 0xFDu, 0x83u, 0xFFu,
  0x02u, 0xC4u, 0x00u, 0x58u, 0x91u, 0xFFu, 0x00u, 0xD8u, 0x87u, 0x00u, 0x00u, 0xF0u, 0x83u, 0xFFu, 0x00u, 0xA4u,
  0x9Du, 0x00u, 0x00u, 0xD8u, 0x83u, 0xFFu, 0x00u, 0x20u, 0x85u, 0x00u, 0x00u, 0x74u, 0x83u, 0xFFu, 0x00u, 0xACu,
  0x86u, 0x00u, 0x00u, 0xE8u, 0x83u, 0xFFu, 0x00u, 0x10u, 0x82u, 0x00u, 0x00u, 0x30u, 0x92u, 0xFFu, 0x01u, 0x68u,
  0x78u, 0x8Eu, 0xFFu, 0x00u, 0x68u, 0x8Bu, 0x00u, 0x00u, 0x7Du, 0x84u, 0xFFu, 0x01u, 0xD6u, 0x02u, 0x92u, 0x00u,
  0x00u, 0xB8u, 0x84u, 0xFFu, 0x02u, 0xDFu, 0x7Du, 0x1Fu, 0x83u, 0xFFu, 0x02u, 0xC4u, 0x00u, 0x58u, 0x91u, 0xFFu,
  0x00u, 0xD8u, 0x86u, 0x00u, 0x01u, 0x01u, 0xFDu, 0x9Au, 0xFFu, 0x00u, 0xA2u, 0x86u, 0x00u, 0x00u, 0xD8u, 0x9Cu,
  0xFFu, 0x00u, 0x10u, 0x82u, 0x00u, 0x00u, 0x30u, 0x92u, 0xFFu, 0x01u, 0x68u, 0x78u, 0x8Eu, 0xFFu, 0x00u, 0x68u,
  0x8Au, 0x00u, 0x01u, 0x02u, 0xE1u, 0x84u, 0xFFu, 0x00u, 0x5Bu, 0x93u, 0x00u, 0x08u, 0x67u, 0xFFu, 0xFFu, 0xF9u,
  0xAAu, 0x45u, 0x01u, 0x00u, 0x04u, 0x83u, 0xFFu, 0x02u, 0xC4u, 0x00u, 0x58u, 0x91u, 0xFFu, 0x00u, 0xD8u, 0x86u,
  0x00u, 0x00u, 0x0Fu, 0x9Bu, 0xFFu, 0x00u, 0x98u, 0x86u, 0x00u, 0x00u, 0xD8u, 0x9Cu, 0xFFu, 0x00u, 0x10u, 0x82u,
  0x00u, 0x00u, 0x30u, 0x92u, 0xFFu, 0x01u, 0x68u, 0x78u, 0x8Eu, 0xFFu, 0x00u, 0x68u, 0x00u, 0x54u, 0xA3u, 0xFFu,
  0x05u, 0x60u, 0x00u, 0x17u, 0xD3u, 0x72u, 0x14u, 0x83u, 0x00u, 0x00u, 0x04u, 0x83u, 0xFFu, 0x02u, 0xC4u, 0x00u,
  0x0Bu, 0x91u, 0x20u, 0x00u, 0x1Bu, 0x86u, 0x00u, 0x00u, 0x1Eu, 0x9Bu, 0xFFu, 0x00u, 0x8Eu, 0x86u, 0x00u, 0x00u,
  0xD8u, 0x9Cu, 0xFFu, 0x00u, 0x10u, 0x82u, 0x00u, 0x00u, 0x07u, 0x86u, 0x28u, 0x00u, 0xABu, 0x83u, 0xFFu, 0x00u,
  0x57u, 0x85u, 0x28u, 0x01u, 0x10u, 0x78u, 0x83u, 0xFFu, 0x03u, 0xEBu, 0xDCu, 0xDCu, 0xE7u, 0x83u, 0xFFu, 0x03u,
  0xF1u, 0xDCu, 0xDCu, 0x59u, 0x00u, 0x54u, 0xA3u, 0xFFu, 0x00u, 0x60u, 0x8Fu, 0x00u, 0x05u, 0x4Cu, 0x82u, 0xA3u,
  0xC3u, 0xE4u, 0x80u, 0x94u, 0x00u, 0x00u, 0x2Du, 0x9Bu, 0xFFu, 0x00u, 0x83u, 0x86u, 0x00u, 0x00u, 0xD8u, 0x83u,
  0xFFu, 0x00u, 0xAFu, 0x85u, 0xA4u, 0x00u, 0xCDu, 0x83u, 0xFFu, 0x00u, 0xE1u, 0x86u, 0xA4u, 0x00u, 0xF7u, 0x83u,
  0xFFu, 0x00u, 0x10u, 0x8Au, 0x00u, 0x00u, 0x9Cu, 0x83u, 0xFFu, 0x00u, 0x38u, 0x86u, 0x00u, 0x00u, 0x78u, 0x83u,
  0xFFu, 0x03u, 0x6Cu, 0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0x00u, 0x54u, 0xA3u, 0xFFu,
  0x00u, 0x60u, 0x8Fu, 0x00u, 0x00u, 0x7Bu, 0x83u, 0xFFu, 0x00u, 0xDBu, 0x94u, 0x00u, 0x00u, 0x2Du, 0x95u, 0xC8u,
  0x00u, 0xCFu, 0x84u, 0xFFu, 0x00u, 0x79u, 0x86u, 0x00u, 0x00u, 0xD8u, 0x83u, 0xFFu, 0x00u, 0x20u, 0x85u, 0x00u,
  0x00u, 0x74u, 0x83u, 0xFFu, 0x00u, 0xACu, 0x86u, 0x00u, 0x00u, 0xE8u, 0x83u, 0xFFu, 0x00u, 0x10u, 0x83u, 0x00u,
  0x00u, 0x98u, 0x90u, 0xFFu, 0x02u, 0xC0u, 0x00u, 0x78u, 0x83u, 0xFFu, 0x03u, 0x6Cu, 0x00u, 0x00u, 0x50u, 0x83u,
  0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0x00u, 0x54u, 0xA3u, 0xFFu, 0x01u, 0x60u, 0x38u, 0xA3u, 0xFFu, 0x00u, 0x30u,
  0x9Bu, 0x00u, 0x00u, 0x25u, 0x84u, 0xFFu, 0x00u, 0x6Fu, 0x86u, 0x00u, 0x00u, 0xD8u, 0x83u, 0xFFu, 0x00u, 0x20u,
  0x85u, 0x00u, 0x00u, 0x74u, 0x83u, 0xFFu, 0x00u, 0xACu, 0x86u, 0x00u, 0x00u, 0xE8u, 0x83u, 0xFFu, 0x00u, 0x10u,
  0x83u, 0x00u, 0x00u, 0x98u, 0x90u, 0xFFu, 0x02u, 0xC0u, 0x00u, 0x78u, 0x83u, 0xFFu, 0x03u, 0x68u, 0x00u, 0x00u,
  0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0x00u, 0x38u, 0x87u, 0xACu, 0x00u, 0xDEu, 0x84u, 0xFFu, 0x00u,
  0xC8u, 0x87u, 0xACu, 0x00u, 0xCFu, 0x84u, 0xFFu, 0x00u, 0xD9u, 0x85u, 0xACu, 0x01u, 0x40u, 0x38u, 0xA3u, 0xFFu,
  0x00u, 0x30u, 0x9Bu, 0x00u, 0x00u, 0x2Au, 0x84u, 0xFFu, 0x00u, 0x65u, 0x86u, 0x00u, 0x00u, 0xD8u, 0x9Cu, 0xFFu,
  0x00u, 0x10u, 0x83u, 0x00u, 0x00u, 0x98u, 0x90u, 0xFFu, 0x02u, 0xC0u, 0x00u, 0x7Au, 0x83u, 0xFFu, 0x03u, 0x60u,
  0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0x87u, 0x00u, 0x01u, 0x18u, 0xEFu, 0x83u, 0xFFu,
  0x01u, 0xE4u, 0x0Cu, 0x87u, 0x00u, 0x00u, 0xBCu, 0x84u, 0xFFu, 0x00u, 0x42u, 0x86u, 0x00u, 0x00u, 0x38u, 0xA3u,
  0xFFu, 0x00u, 0x30u, 0x9Bu, 0x00u, 0x00u, 0x31u, 0x84u, 0xFFu, 0x00u, 0x5Au, 0x86u, 0x00u, 0x00u, 0xD8u, 0x9Cu,
  0xFFu, 0x00u, 0x10u, 0x83u, 0x00u, 0x00u, 0x98u, 0x90u, 0xFFu, 0x02u, 0xC0u, 0x00u, 0x85u, 0x83u, 0xFFu, 0x03u,
  0x59u, 0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0x87u, 0x00u, 0x00u, 0xADu, 0x84u, 0xFFu,
  0x00u, 0x58u, 0x87u, 0x00u, 0x00u, 0x39u, 0x84u, 0xFFu, 0x00u, 0xD7u, 0x87u, 0x00u, 0x00u, 0x38u, 0xA3u, 0xFFu,
  0x00u, 0x30u, 0x9Bu, 0x00u, 0x00u, 0x38u, 0x84u, 0xFFu, 0x00u, 0x50u, 0x86u, 0x00u, 0x00u, 0xD8u, 0x9Cu, 0xFFu,
  0x00u, 0x10u, 0x83u, 0x00u, 0x02u, 0x17u, 0x28u, 0x42u, 0x83u, 0x28u, 0x00u, 0xABu, 0x83u, 0xFFu, 0x08u, 0x57u,
  0x28u, 0x28u, 0x3Au, 0x28u, 0x28u, 0x1Eu, 0x00u, 0x90u, 0x83u, 0xFFu, 0x03u, 0x49u, 0x00u, 0x00u, 0x50u, 0x83u,
  0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0x86u, 0x00u, 0x00u, 0x51u, 0x84u, 0xFFu, 0x00u, 0xB9u, 0x87u, 0x00u, 0x01u,
  0x04u, 0xD1u, 0x84u, 0xFFu, 0x00u, 0x5Au, 0x87u, 0x00u, 0x00u, 0x07u, 0x8Au, 0x20u, 0x01u, 0x53u, 0xDAu, 0x86u,
  0xFFu, 0x01u, 0xFEu, 0x5Cu, 0x86u, 0x20u, 0x02u, 0x3Eu, 0xC2u, 0xA1u, 0x83u, 0x20u, 0x02u, 0x06u, 0x00u, 0xECu,
  0x97u, 0xFFu, 0x02u, 0x74u, 0x00u, 0x41u, 0x84u, 0xFFu, 0x00u, 0x46u, 0x86u, 0x00u, 0x00u, 0xD1u, 0x82u, 0xF8u,
  0x01u, 0xF9u, 0xFFu, 0x85u, 0xF8u, 0x00u, 0xFCu, 0x83u, 0xFFu, 0x00u, 0xFCu, 0x86u, 0xF8u, 0x84u, 0xFFu, 0x00u,
  0x10u, 0x85u, 0x00u, 0x05u, 0xE2u, 0xE0u, 0x8Fu, 0x3Du, 0x02u, 0x9Cu, 0x83u, 0xFFu, 0x04u, 0x38u, 0x06u, 0x73u,
  0xEFu, 0x5Bu, 0x82u, 0x00u, 0x00u, 0xABu, 0x83u, 0xFFu, 0x03u, 0x33u, 0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u,
  0x98u, 0x82u, 0x00u, 0x85u, 0x00u, 0x01u, 0x0Fu, 0xE5u, 0x84u, 0xFFu, 0x01u, 0x9Du, 0x30u, 0x86u, 0x00u, 0x00u,
  0x91u, 0x84u, 0xFFu, 0x01u, 0xCDu, 0x01u, 0x91u, 0x00u, 0x02u, 0x23u, 0xA3u, 0xFEu, 0x83u, 0xFFu, 0x01u, 0xE5u,
  0xF0u, 0x82u, 0xFFu, 0x01u, 0xE9u, 0x1Eu, 0x83u, 0x00u, 0x05u, 0x1Cu, 0x94u, 0xF8u, 0xFFu, 0xFEu, 0x43u, 0x84u,
  0x00u, 0x00u, 0xECu, 0x97u, 0xFFu, 0x02u, 0x74u, 0x00u, 0x4Bu, 0x84u, 0xFFu, 0x00u, 0x3Cu, 0x89u, 0x00u, 0x04u,
  0x1Cu, 0xBFu, 0xFFu, 0x9Du, 0x06u, 0x83u, 0x00u, 0x00u, 0xB5u, 0x83u, 0xFFu, 0x00u, 0x81u, 0x86u, 0x00u, 0x00u,
  0xE8u, 0x83u, 0xFFu, 0x00u, 0x10u, 0x84u, 0x00u, 0x00u, 0x32u, 0x83u, 0xFFu, 0x01u, 0x5Au, 0x9Cu, 0x83u, 0xFFu,
  0x08u, 0x79u, 0xDDu, 0xFFu, 0xFFu, 0xE0u, 0x06u, 0x00u, 0x00u, 0xCCu, 0x83u, 0xFFu, 0x03u, 0x1Bu, 0x00u, 0x00u,
  0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0x85u, 0x00u, 0x00u, 0x9Au, 0x87u, 0xFFu, 0x06u, 0xDFu, 0x8Fu,
  0x3Eu, 0x03u, 0x00u, 0x00u, 0x76u, 0x84u, 0xFFu, 0x01u, 0xFAu, 0x34u, 0x90u, 0x00u, 0x02u, 0x38u, 0xACu, 0xFDu,
  0x84u, 0xFFu, 0x02u, 0xB5u, 0x15u, 0x64u, 0x83u, 0xFFu, 0x05u, 0xDBu, 0x1Eu, 0x00u, 0x28u, 0x9Cu, 0xF9u, 0x83u,
  0xFFu, 0x01u, 0xE5u, 0x14u, 0x83u, 0x00u, 0x00u, 0xECu, 0x97u, 0xFFu, 0x02u, 0x74u, 0x00u, 0x56u, 0x84u, 0xFFu,
  0x00u, 0x31u, 0x88u, 0x00u, 0x01u, 0x53u, 0xEEu, 0x82u, 0xFFu, 0x05u, 0xC4u, 0x16u, 0x00u, 0x00u, 0x02u, 0xEFu,
  0x83u, 0xFFu, 0x00u, 0x57u, 0x86u, 0x00u, 0x00u, 0xE8u, 0x83u, 0xFFu, 0x00u, 0x10u, 0x84u, 0x00u, 0x00u, 0x86u,
  0x82u, 0xFFu, 0x02u, 0xFBu, 0x11u, 0x9Cu, 0x83u, 0xFFu, 0x01u, 0x6Fu, 0xFEu, 0x82u, 0xFFu, 0x03u, 0x6Bu, 0x00u,
  0x06u, 0xF6u, 0x82u, 0xFFu, 0x04u, 0xF6u, 0x01u, 0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u, 0x00u,
  0x85u, 0x00u, 0x02u, 0x5Du, 0xBDu, 0xFEu, 0x88u, 0xFFu, 0x02u, 0xEBu, 0x9Du, 0x9Eu, 0x85u, 0xFFu, 0x00u, 0x77u,
  0x8Eu, 0x00u, 0x02u, 0x13u, 0x6Bu, 0xCAu, 0x85u, 0xFFu, 0x01u, 0xEFu, 0x60u, 0x82u, 0x00u, 0x00u, 0xBBu, 0x83u,
  0xFFu, 0x02u, 0xE1u, 0xB5u, 0xFEu, 0x86u, 0xFFu, 0x00u, 0x80u, 0x83u, 0x00u, 0x00u, 0xECu, 0x97u, 0xFFu, 0x02u,
  0x74u, 0x00u, 0x64u, 0x84u, 0xFFu, 0x00u, 0x27u, 0x88u, 0x00u, 0x01u, 0x44u, 0xF5u, 0x83u, 0xFFu, 0x03u, 0xEDu,
  0x6Cu, 0x03u, 0x57u, 0x84u, 0xFFu, 0x00u, 0x2Cu, 0x90u, 0x00u, 0x01u, 0x01u, 0xE0u, 0x82u, 0xFFu, 0x02u, 0xBDu,
  0x00u, 0x9Cu, 0x83u, 0xFFu, 0x01u, 0x38u, 0xA2u, 0x82u, 0xFFu, 0x02u, 0xE2u, 0x05u, 0x39u, 0x83u, 0xFFu, 0x00u,
  0xD0u, 0x82u, 0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0x87u, 0x00u, 0x02u, 0x1Du, 0x7Au,
  0xD9u, 0x8Eu, 0xFFu, 0x01u, 0xA0u, 0x01u, 0x8Bu, 0x00u, 0x03u, 0x14u, 0x5Eu, 0xAFu, 0xF9u, 0x87u, 0xFFu, 0x00u,
  0xA8u, 0x83u, 0x00u, 0x01u, 0x1Du, 0xE7u, 0x89u, 0xFFu, 0x02u, 0xE0u, 0x85u, 0x26u, 0x84u, 0x00u, 0x00u, 0xCAu,
  0x97u, 0xDCu, 0x02u, 0x63u, 0x00u, 0x76u, 0x84u, 0xFFu, 0x00u, 0x1Du, 0x89u, 0x00u, 0x01u, 0x3Bu, 0xF1u, 0x84u,
  0xFFu, 0x01u, 0xD4u, 0xDEu, 0x83u, 0xFFu, 0x01u, 0xDBu, 0x01u, 0x90u, 0x00u, 0x00u, 0x41u, 0x83u, 0xFFu, 0x02u,
  0x6Bu, 0x00u, 0x9Cu, 0x83u, 0xFFu, 0x02u, 0x38u, 0x1Bu, 0xF7u, 0x82u, 0xFFu, 0x01u, 0x5Cu, 0x87u, 0x83u, 0xFFu,
  0x00u, 0xA1u, 0x82u, 0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0x8Au, 0x00u, 0x02u, 0x3Du,
  0xA0u, 0xF5u, 0x8Au, 0xFFu, 0x01u, 0xEFu, 0x37u, 0x8Au, 0x00u, 0x02u, 0x33u, 0xC3u, 0xFCu, 0x8Au, 0xFFu, 0x00u,
  0xA8u, 0x84u, 0x00u, 0x01u, 0x35u, 0xF6u, 0x86u, 0xFFu, 0x02u, 0xB4u, 0x3Du, 0x01u, 0xA1u, 0x00u, 0x00u, 0x8Eu,
  0x84u, 0xFFu, 0x00u, 0x12u, 0x8Au, 0x00u, 0x01u, 0x2Au, 0xD8u, 0x89u, 0xFFu, 0x00u, 0x79u, 0x91u, 0x00u, 0x00u,
  0xACu, 0x82u, 0xFFu, 0x03u, 0xF9u, 0x13u, 0x00u, 0x9Cu, 0x83u, 0xFFu, 0x07u, 0x38u, 0x00u, 0x91u, 0xFFu, 0xFFu,
  0xB6u, 0x4Au, 0xE2u, 0x83u, 0xFFu, 0x00u, 0x66u, 0x82u, 0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u,
  0x00u, 0x8Cu, 0x00u, 0x01u, 0x2Fu, 0xCDu, 0x8Bu, 0xFFu, 0x02u, 0xD9u, 0x7Fu, 0x25u, 0x87u, 0x00u, 0x01u, 0x0Au,
  0xE4u, 0x86u, 0xFFu, 0x00u, 0xFBu, 0x83u, 0xFFu, 0x00u, 0xA8u, 0x83u, 0x00u, 0x02u, 0x08u, 0x3Eu, 0xB8u, 0x86u,
  0xFFu, 0x03u, 0xFBu, 0xA8u, 0x46u, 0x03u, 0x9Fu, 0x00u, 0x01u, 0x01u, 0xD4u, 0x83u, 0xFFu, 0x01u, 0xFAu, 0x01u,
  0x8Bu, 0x00u, 0x01u, 0x0Du, 0xB0u, 0x88u, 0xFFu, 0x04u, 0xC7u, 0x88u, 0x54u, 0x21u, 0x01u, 0x8Cu, 0x00u, 0x01u,
  0x1Eu, 0xFBu, 0x82u, 0xFFu, 0x03u, 0xAAu, 0x00u, 0x00u, 0xA5u, 0x83u, 0xFFu, 0x06u, 0x38u, 0x00u, 0x19u, 0xC7u,
  0x44u, 0x00u, 0xC2u, 0x84u, 0xFFu, 0x00u, 0x27u, 0x82u, 0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u,
  0x00u, 0x88u, 0x00u, 0x03u, 0x1Eu, 0x57u, 0x91u, 0xD5u, 0x90u, 0xFFu, 0x02u, 0xCAu, 0x70u, 0x18u, 0x85u, 0x00u,
  0x00u, 0x5Cu, 0x84u, 0xFFu, 0x02u, 0xF2u, 0x89u, 0x3Bu, 0x83u, 0xFFu, 0x09u, 0xA9u, 0x25u, 0x59u, 0x8Fu, 0xC8u,
  0xF9u, 0xFFu, 0xFFu, 0xB2u, 0xEDu, 0x87u, 0xFFu, 0x03u, 0xEAu, 0x9Fu, 0x57u, 0x16u, 0x9Bu, 0x00u, 0x01u, 0x25u,
  0xA7u, 0x84u, 0xFFu, 0x00u, 0xE0u, 0x8Au, 0x00u, 0x03u, 0x08u, 0x44u, 0x99u, 0xEFu, 0x8Cu, 0xFFu, 0x0Eu, 0xF8u,
  0xD8u, 0xB6u, 0x95u, 0x7Cu, 0x67u, 0x53u, 0x3Eu, 0x2Cu, 0x22u, 0x19u, 0x10u, 0x07u, 0x00u, 0x95u, 0x83u, 0xFFu,
  0x03u, 0x56u, 0x04u, 0x26u, 0xEAu, 0x83u, 0xFFu, 0x00u, 0x38u, 0x83u, 0x00u, 0x00u, 0x52u, 0x84u, 0xFFu, 0x00u,
  0xD7u, 0x83u, 0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0x82u, 0x00u, 0x05u, 0x17u, 0x38u,
  0x61u, 0x8Du, 0xB9u, 0xE6u, 0x96u, 0xFFu, 0x03u, 0xFCu, 0xBBu, 0x61u, 0x0Eu, 0x82u, 0x00u, 0x08u, 0x02u, 0xD6u,
  0xFFu, 0xFFu, 0xE4u, 0x7Bu, 0x10u, 0x00u, 0x5Cu, 0x8Bu, 0xFFu, 0x02u, 0x58u, 0x1Du, 0xC3u, 0x8Au, 0xFFu, 0x01u,
  0xDBu, 0x25u, 0x8Fu, 0x00u, 0x09u, 0x2Bu, 0xFAu, 0xF4u, 0xEDu, 0xE7u, 0xE1u, 0xDAu, 0xD4u, 0xD6u, 0xEBu, 0x86u,
  0xFFu, 0x00u, 0xA6u, 0x85u, 0x00u, 0x05u, 0x01u, 0x1Eu, 0x4Fu, 0x84u, 0xBBu, 0xF6u, 0x9Bu, 0xFFu, 0x07u, 0xF3u,
  0x18u, 0x47u, 0xB5u, 0xFEu, 0xFFu, 0xC3u, 0xFEu, 0x86u, 0xFFu, 0x00u, 0x31u, 0x82u, 0x00u, 0x01u, 0x15u, 0xE8u,
  0x84u, 0xFFu, 0x00u, 0x82u, 0x83u, 0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0x02u, 0x20u,
  0xD3u, 0xF5u, 0x8Fu, 0xFFu, 0x04u, 0xDAu, 0x67u, 0x4Fu, 0xB2u, 0xFBu, 0x8Au, 0xFFu, 0x01u, 0xF7u, 0x26u, 0x82u,
  0x00u, 0x07u, 0x5Au, 0xBFu, 0x53u, 0x04u, 0x00u, 0x00u, 0x1Fu, 0xE5u, 0x8Bu, 0xFFu, 0x04u, 0x40u, 0x00u, 0x02u,
  0x61u, 0xE5u, 0x88u, 0xFFu, 0x00u, 0x8Fu, 0x91u, 0x00u, 0x00u, 0xE8u, 0x8Eu, 0xFFu, 0x00u, 0x52u, 0x83u, 0x00u,
  0x02u, 0x22u, 0xCBu, 0xF4u, 0x8Cu, 0xFFu, 0x00u, 0xFBu, 0x92u, 0xFFu, 0x00u, 0x7Bu, 0x82u, 0x00u, 0x03u, 0x2Au,
  0xACu, 0x48u, 0xD9u, 0x86u, 0xFFu, 0x04u, 0x15u, 0x00u, 0x00u, 0x09u, 0xC5u, 0x84u, 0xFFu, 0x01u, 0xFCu, 0x1Fu,
  0x83u, 0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0x01u, 0x00u, 0xA5u, 0x8Du, 0xFFu, 0x03u,
  0xF4u, 0xA7u, 0x44u, 0x01u, 0x82u, 0x00u, 0x02u, 0x18u, 0x77u, 0xD8u, 0x88u, 0xFFu, 0x00u, 0xAEu, 0x89u, 0x00u,
  0x00u, 0x6Au, 0x8Cu, 0xFFu, 0x00u, 0x31u, 0x82u, 0x00u, 0x02u, 0x0Bu, 0x7Bu, 0xE7u, 0x85u, 0xFFu, 0x01u, 0xC8u,
  0x05u, 0x91u, 0x00u, 0x00u, 0xA7u, 0x8Du, 0xFFu, 0x01u, 0xC8u, 0x01u, 0x84u, 0x00u, 0x00u, 0x84u, 0x8Bu, 0xFFu,
  0x05u, 0xC6u, 0x41u, 0x12u, 0x6Bu, 0xBEu, 0xFBu, 0x8Eu, 0xFFu, 0x01u, 0xE2u, 0x09u, 0x85u, 0x00u, 0x00u, 0xA7u,
  0x85u, 0xFFu, 0x00u, 0xC6u, 0x82u, 0x00u, 0x01u, 0x13u, 0xC5u, 0x84u, 0xFFu, 0x00u, 0xABu, 0x84u, 0x00u, 0x00u,
  0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0x02u, 0x00u, 0x1Du, 0xF7u, 0x89u, 0xFFu, 0x03u, 0xE9u, 0xA1u,
  0x54u, 0x0Au, 0x88u, 0x00u, 0x02u, 0x3Bu, 0x9Eu, 0xF3u, 0x84u, 0xFFu, 0x01u, 0xF9u, 0x24u, 0x89u, 0x00u, 0x01u,
  0x03u, 0xCFu, 0x87u, 0xFFu, 0x04u, 0xF0u, 0xC3u, 0x97u, 0x6Cu, 0x0Du, 0x84u, 0x00u, 0x02u, 0x06u, 0x5Du, 0xC9u,
  0x82u, 0xFFu, 0x01u, 0xF2u, 0x22u, 0x92u, 0x00u, 0x00u, 0x6Bu, 0x8Cu, 0xFFu, 0x01u, 0xD1u, 0x17u, 0x85u, 0x00u,
  0x01u, 0x02u, 0xB9u, 0x87u, 0xFFu, 0x02u, 0xF5u, 0xA3u, 0x3Bu, 0x84u, 0x00u, 0x04u, 0x0Fu, 0x4Cu, 0x89u, 0xBEu,
  0xEEu, 0x8Au, 0xFFu, 0x00u, 0x5Bu, 0x86u, 0x00u, 0x00u, 0x88u, 0x84u, 0xFFu, 0x01u, 0xEBu, 0x2Fu, 0x83u, 0x00u,
  0x01u, 0x07u, 0xA4u, 0x82u, 0xFFu, 0x01u, 0xFBu, 0x29u, 0x84u, 0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u, 0x98u,
  0x82u, 0x00u, 0x02u, 0x00u, 0x00u, 0x88u, 0x85u, 0xFFu, 0x04u, 0xE2u, 0xAAu, 0x6Eu, 0x2Du, 0x01u, 0x8Du, 0x00u,
  0x02u, 0x0Cu, 0x63u, 0xC5u, 0x82u, 0xFFu, 0x00u, 0x8Cu, 0x8Bu, 0x00u, 0x08u, 0x3Au, 0xFEu, 0xFFu, 0xFFu, 0xFAu,
  0xC5u, 0x8Bu, 0x54u, 0x21u, 0x8Cu, 0x00u, 0x03u, 0x24u, 0x7Bu, 0xD2u, 0x61u, 0x93u, 0x00u, 0x00u, 0x32u, 0x8Au,
  0xFFu, 0x02u, 0xD9u, 0x71u, 0x05u, 0x87u, 0x00u, 0x01u, 0x15u, 0xE6u, 0x83u, 0xFFu, 0x03u, 0xEDu, 0xA7u, 0x58u,
  0x0Cu, 0x8Bu, 0x00u, 0x0Bu, 0x1Au, 0x42u, 0x66u, 0x85u, 0xA2u, 0xBCu, 0xD2u, 0xE6u, 0xF6u, 0xFFu, 0xCAu, 0x01u,
  0x86u, 0x00u, 0x06u, 0x4Fu, 0xB6u, 0xB1u, 0xA7u, 0x93u, 0x67u, 0x10u, 0x86u, 0x00u, 0x03u, 0x89u, 0xFFu, 0xFFu,
  0x92u, 0x85u, 0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0x08u, 0x00u, 0x00u, 0x11u, 0xE3u,
  0xCEu, 0xA5u, 0x78u, 0x49u, 0x17u, 0x95u, 0x00u, 0x03u, 0x27u, 0x8Au, 0xD3u, 0x10u, 0x8Cu, 0x00u, 0x03u, 0x98u,
  0xA7u, 0x4Fu, 0x0Bu, 0xA8u, 0x00u, 0x00u, 0x04u, 0x87u, 0x60u, 0x02u, 0x58u, 0x46u, 0x1Au, 0x8Bu, 0x00u, 0x05u,
  0x46u, 0xE7u, 0xB0u, 0x74u, 0x34u, 0x02u, 0x97u, 0x00u, 0x01u, 0x05u, 0x08u, 0x96u, 0x00u, 0x02u, 0x78u, 0xD6u,
  0x0Au, 0x85u, 0x00u, 0x00u, 0x50u, 0x83u, 0xFFu, 0x00u, 0x98u, 0x82u, 0x00u, 0xFFu, 0x00u, 0xACu, 0x00u, 0x00u,
  0x0Eu, 0x8Fu, 0x00u,
};
static const sharky_u32 gSharkyOtaLabelRowOffs[37] = {
  0u, 51u, 120u, 191u, 252u, 306u, 373u, 437u, 506u, 594u, 680u, 778u,
  860u, 933u, 992u, 1052u, 1124u, 1196u, 1269u, 1335u, 1401u, 1466u, 1541u, 1651u,
  1767u, 1888u, 1995u, 2092u, 2177u, 2273u, 2379u, 2478u, 2570u, 2663u, 2770u, 2875u,
  2939u,
};
static const SHARKY_GLYPH_RUN gSharkyGlyphOtaLabel = {
  190u, 37u, 4736, 2947u, gSharkyOtaLabelRowOffs, gSharkyOtaLabelRle
};

/* ---------- Layout Computation (Luo Boot inspired: Top-Left Title, Top-Right Pill, Bottom-Left Glass Card, Bottom-Right Gear + Radial Fan) ---------- */

static inline void
SharkyFormatDevicePill (sharky_u32 RamGb, char *Out, sharky_u32 Cap)
{
  if (Out == NULL || Cap < 32u) { return; }
  const char *Pfx = "Xiaomi Pad 6S Pro  |  ";
  sharky_u32 p = 0u;
  while (Pfx[p] != '\0' && p + 8u < Cap) { Out[p] = Pfx[p]; p++; }
  if (RamGb >= 10u) { Out[p++] = (char)('0' + (RamGb / 10u) % 10u); }
  Out[p++] = (char)('0' + (RamGb % 10u));
  Out[p++] = ' '; Out[p++] = 'G'; Out[p++] = 'B'; Out[p] = '\0';
}

static inline void
SharkyComputeLayoutEx (
  sharky_u32         Width,
  sharky_u32         Height,
  sharky_u32         ItemCount,
  const char *const *Labels,
  sharky_u32         RamGb,
  SHARKY_MENU_LAYOUT *Out
  )
{
  if (ItemCount == 0u) { ItemCount = 1u; }
  if (ItemCount > SHARKY_MENU_MAX_ITEMS) { ItemCount = SHARKY_MENU_MAX_ITEMS; }
  Out->ItemCount = ItemCount;
  for (sharky_u32 i = 0u; i < SHARKY_MENU_MAX_ITEMS; i++) {
    if (Labels != NULL && i < ItemCount && Labels[i] != NULL && Labels[i][0] != '\0') {
      SharkyCopyLabel (Out->Labels[i], SHARKY_MENU_LABEL_MAX, Labels[i]);
    } else {
      Out->Labels[i][0] = '\0';
    }
    Out->CardRect[i].X = 0; Out->CardRect[i].Y = 0; Out->CardRect[i].W = 0; Out->CardRect[i].H = 0;
  }
  SharkyFormatDevicePill ((RamGb >= 4u && RamGb <= 64u) ? RamGb : 12u, Out->PillText, sizeof (Out->PillText));

  sharky_u32 MinDim = (Width < Height) ? Width : Height;
  sharky_u32 ScaleNum = MinDim;
  sharky_u32 ScaleDen = SHARKY_MENU_REF_HEIGHT;
  if (ScaleNum < 256u) { ScaleNum = 256u; }
  Out->ScaleNum = ScaleNum;
  Out->ScaleDen = ScaleDen;

  sharky_i32 MarginX = SharkyScaleI32 (110, ScaleNum, ScaleDen);
  sharky_i32 MarginY = SharkyScaleI32 (110, ScaleNum, ScaleDen);

  /* 1. Top-left brand title: System OS 77 (1.18x larger, lowered to Y=242, right-inset X=188) */
  sharky_u32 TitleScaleNum = (ScaleNum * 118u) / 100u;
  sharky_i32 TitleW = SharkyScaleI32 ((sharky_i32)gSharkyGlyphTitle.Width,  TitleScaleNum, ScaleDen);
  sharky_i32 TitleH = SharkyScaleI32 ((sharky_i32)gSharkyGlyphTitle.Height, TitleScaleNum, ScaleDen);
  if (TitleW < 1) { TitleW = 1; }
  if (TitleH < 1) { TitleH = 1; }
  Out->TitleRect.X = SharkyScaleI32 (188, ScaleNum, ScaleDen);
  Out->TitleRect.Y = SharkyScaleI32 (242, ScaleNum, ScaleDen);
  Out->TitleRect.W = TitleW;
  Out->TitleRect.H = TitleH;

  /* 2. Top-right device info glass pill (closer to top-right corner, generous width so never truncates) */
  sharky_u32 PillLen = 0u;
  while (Out->PillText[PillLen] != '\0') { PillLen++; }
  sharky_u32 PillFontNum = (ScaleNum * 76u) / 100u;
  sharky_i32 PillTextW = (SharkyScaleI32 (SharkyMeasureAscii256 (Out->PillText, PillLen), PillFontNum, ScaleDen) + 255) >> 8;
  sharky_i32 PillPadX  = SharkyScaleI32 (44, ScaleNum, ScaleDen);
  sharky_i32 PillExtra = SharkyScaleI32 (48, ScaleNum, ScaleDen);
  sharky_i32 PillH     = SharkyScaleI32 (86, ScaleNum, ScaleDen);
  sharky_i32 PillW     = PillTextW + 2 * PillPadX + PillExtra;
  sharky_i32 PillMarginR = SharkyScaleI32 (76, ScaleNum, ScaleDen);
  Out->PillRect.W = PillW;
  Out->PillRect.H = PillH;
  Out->PillRect.X = (sharky_i32)Width - PillMarginR - PillW;
  Out->PillRect.Y = SharkyScaleI32 (84, ScaleNum, ScaleDen);

  /* 3. Bottom-left glass OS container card */
  sharky_i32 PadX   = SharkyScaleI32 (24, ScaleNum, ScaleDen);
  sharky_i32 PadY   = SharkyScaleI32 (24, ScaleNum, ScaleDen);
  sharky_i32 RowH   = SharkyScaleI32 (122, ScaleNum, ScaleDen);
  sharky_i32 RowGap = SharkyScaleI32 (14, ScaleNum, ScaleDen);
  sharky_i32 CardW  = SharkyScaleI32 (880, ScaleNum, ScaleDen);
  if (CardW > (sharky_i32)Width - 2 * MarginX) { CardW = (sharky_i32)Width - 2 * MarginX; }
  sharky_i32 CardH  = 2 * PadY + (sharky_i32)ItemCount * RowH + (sharky_i32)(ItemCount - 1u) * RowGap;
  sharky_i32 CardX0 = MarginX;
  sharky_i32 CardY0 = (sharky_i32)Height - MarginY - CardH;
  if (CardY0 < Out->TitleRect.Y + Out->TitleRect.H + 24) {
    CardY0 = Out->TitleRect.Y + Out->TitleRect.H + 24;
  }

  Out->CardContainer.X = CardX0;
  Out->CardContainer.Y = CardY0;
  Out->CardContainer.W = CardW;
  Out->CardContainer.H = CardH;

  for (sharky_u32 i = 0u; i < ItemCount; i++) {
    Out->CardRect[i].X = CardX0 + PadX;
    Out->CardRect[i].Y = CardY0 + PadY + (sharky_i32)i * (RowH + RowGap);
    Out->CardRect[i].W = CardW - 2 * PadX;
    Out->CardRect[i].H = RowH;
  }

  Out->CardsBounds.X = (CardX0 > 6) ? (CardX0 - 6) : 0;
  Out->CardsBounds.Y = (CardY0 > 6) ? (CardY0 - 6) : 0;
  Out->CardsBounds.W = CardW + 12;
  Out->CardsBounds.H = CardH + 12;

  /* 4. Bottom-right circular gear button + 3 radial fan-out pills (安装与更新, Fastboot, Rec OS 77) */
  sharky_i32 GearD = SharkyScaleI32 (124, ScaleNum, ScaleDen);
  Out->GearRect.W = GearD;
  Out->GearRect.H = GearD;
  Out->GearRect.X = (sharky_i32)Width  - MarginX - GearD;
  Out->GearRect.Y = (sharky_i32)Height - MarginY - GearD;

  sharky_i32 FanW = SharkyScaleI32 (330, ScaleNum, ScaleDen);
  sharky_i32 FanH = SharkyScaleI32 (104, ScaleNum, ScaleDen);
  Out->FanOtaRect.X = (sharky_i32)Width - MarginX - FanW;
  Out->FanOtaRect.Y = Out->GearRect.Y - SharkyScaleI32 (284, ScaleNum, ScaleDen);
  Out->FanOtaRect.W = FanW;
  Out->FanOtaRect.H = FanH;

  Out->FanFastbootRect.X = (sharky_i32)Width - MarginX - FanW;
  Out->FanFastbootRect.Y = Out->GearRect.Y - SharkyScaleI32 (152, ScaleNum, ScaleDen);
  Out->FanFastbootRect.W = FanW;
  Out->FanFastbootRect.H = FanH;

  Out->FanRecoveryRect.X = Out->GearRect.X - FanW - SharkyScaleI32 (38, ScaleNum, ScaleDen);
  Out->FanRecoveryRect.Y = Out->GearRect.Y + (GearD - FanH) / 2;
  Out->FanRecoveryRect.W = FanW;
  Out->FanRecoveryRect.H = FanH;

  sharky_i32 Fx0 = Out->FanRecoveryRect.X - 8;
  sharky_i32 Fy0 = Out->FanOtaRect.Y - 8;
  sharky_i32 Fx1 = Out->GearRect.X + Out->GearRect.W + 8;
  sharky_i32 Fy1 = Out->GearRect.Y + Out->GearRect.H + 8;
  if (Fx0 < 0) { Fx0 = 0; }
  if (Fy0 < 0) { Fy0 = 0; }
  if (Fx1 > (sharky_i32)Width)  { Fx1 = (sharky_i32)Width; }
  if (Fy1 > (sharky_i32)Height) { Fy1 = (sharky_i32)Height; }
  Out->FanDirtyBounds.X = Fx0;
  Out->FanDirtyBounds.Y = Fy0;
  Out->FanDirtyBounds.W = Fx1 - Fx0;
  Out->FanDirtyBounds.H = Fy1 - Fy0;

  Out->ContainerRadius256 = SharkyScaleI32 (46 * 256, ScaleNum, ScaleDen);
  Out->RowRadius256       = SharkyScaleI32 (30 * 256, ScaleNum, ScaleDen);
  Out->BorderWidth256     = SharkyScaleI32 (3 * 256,  ScaleNum, ScaleDen);
  if (Out->BorderWidth256 < 256) { Out->BorderWidth256 = 256; }
  Out->PadX         = PadX;
  Out->PadY         = PadY;
  Out->RowH         = RowH;
  Out->RowGap       = RowGap;
  Out->IconSize     = SharkyScaleI32 (62, ScaleNum, ScaleDen);
  Out->FanIconSize  = SharkyScaleI32 (48, ScaleNum, ScaleDen);
  Out->ChevronSize  = SharkyScaleI32 (44, ScaleNum, ScaleDen);
  Out->GearIconSize = SharkyScaleI32 (62, ScaleNum, ScaleDen);
  Out->TextInsetX   = SharkyScaleI32 (126, ScaleNum, ScaleDen);
  Out->TextRightPad = SharkyScaleI32 (96, ScaleNum, ScaleDen);
}

static inline void
SharkyComputeLayoutDynamic (
  sharky_u32         Width,
  sharky_u32         Height,
  sharky_u32         ItemCount,
  const char *const *Labels,
  SHARKY_MENU_LAYOUT *Out
  )
{
  SharkyComputeLayoutEx (Width, Height, ItemCount, Labels, 12u, Out);
}

/* ---------- Wallpaper Decode + Localized 2-Pass Box Blur Cache ---------- */

static inline void
SharkyBoxBlurRegion (
  const sharky_u32   *Src,
  sharky_u32         *Dst,
  sharky_u32          W,
  sharky_u32          H,
  SHARKY_PIXEL_FORMAT Fmt,
  const SHARKY_RECT  *Rect,
  sharky_i32          Radius
  )
{
  if (Src == NULL || Dst == NULL || Rect == NULL || Rect->W <= 0 || Rect->H <= 0 || Radius <= 0) { return; }
  sharky_i32 X0 = Rect->X - Radius; if (X0 < 0) { X0 = 0; }
  sharky_i32 Y0 = Rect->Y - Radius; if (Y0 < 0) { Y0 = 0; }
  sharky_i32 X1 = Rect->X + Rect->W + Radius; if (X1 > (sharky_i32)W) { X1 = (sharky_i32)W; }
  sharky_i32 Y1 = Rect->Y + Rect->H + Radius; if (Y1 > (sharky_i32)H) { Y1 = (sharky_i32)H; }
  if (X0 >= X1 || Y0 >= Y1) { return; }

  /* Horizontal pass: Src -> Dst */
  sharky_u32 Win = (sharky_u32)(2 * Radius + 1);
  for (sharky_i32 y = Y0; y < Y1; y++) {
    const sharky_u32 *SRow = Src + (sharky_usize)y * (sharky_usize)W;
    sharky_u32       *DRow = Dst + (sharky_usize)y * (sharky_usize)W;
    sharky_u32 SumR = 0u, SumG = 0u, SumB = 0u;
    for (sharky_i32 k = -Radius; k <= Radius; k++) {
      sharky_i32 sx = X0 + k;
      if (sx < 0) { sx = 0; }
      if (sx >= (sharky_i32)W) { sx = (sharky_i32)W - 1; }
      sharky_u8 r, g, b;
      SharkyUnpackPixel (Fmt, SRow[sx], &r, &g, &b);
      SumR += r; SumG += g; SumB += b;
    }
    for (sharky_i32 x = X0; x < X1; x++) {
      DRow[x] = SharkyPackRgb (Fmt, (sharky_u8)(SumR / Win), (sharky_u8)(SumG / Win), (sharky_u8)(SumB / Win));
      sharky_i32 OldX = x - Radius; if (OldX < 0) { OldX = 0; }
      sharky_i32 NewX = x + Radius + 1; if (NewX >= (sharky_i32)W) { NewX = (sharky_i32)W - 1; }
      sharky_u8 r0, g0, b0, r1, g1, b1;
      SharkyUnpackPixel (Fmt, SRow[OldX], &r0, &g0, &b0);
      SharkyUnpackPixel (Fmt, SRow[NewX], &r1, &g1, &b1);
      SumR = SumR + r1 - r0;
      SumG = SumG + g1 - g0;
      SumB = SumB + b1 - b0;
    }
  }

  /* Vertical pass in-place using small column ring (zero heap) */
  sharky_i32 Ry0 = (Rect->Y < 0) ? 0 : Rect->Y;
  sharky_i32 Ry1 = Rect->Y + Rect->H; if (Ry1 > (sharky_i32)H) { Ry1 = (sharky_i32)H; }
  sharky_i32 Rx0 = (Rect->X < 0) ? 0 : Rect->X;
  sharky_i32 Rx1 = Rect->X + Rect->W; if (Rx1 > (sharky_i32)W) { Rx1 = (sharky_i32)W; }
  for (sharky_i32 x = Rx0; x < Rx1; x++) {
    sharky_u32 SumR = 0u, SumG = 0u, SumB = 0u;
    sharky_u32 Ring[64];
    sharky_i32 Rad = (Radius > 28) ? 28 : Radius;
    sharky_u32 VWin = (sharky_u32)(2 * Rad + 1);
    for (sharky_i32 k = -Rad; k <= Rad; k++) {
      sharky_i32 sy = Ry0 + k;
      if (sy < 0) { sy = 0; }
      if (sy >= (sharky_i32)H) { sy = (sharky_i32)H - 1; }
      sharky_u32 px = Dst[(sharky_usize)sy * (sharky_usize)W + (sharky_usize)x];
      if (k <= 0) { Ring[(k + Rad) & 63] = px; }
      sharky_u8 r, g, b;
      SharkyUnpackPixel (Fmt, px, &r, &g, &b);
      SumR += r; SumG += g; SumB += b;
    }
    sharky_i32 RingPos = Rad;
    for (sharky_i32 y = Ry0; y < Ry1; y++) {
      sharky_u32 OldPx = Ring[(RingPos - Rad) & 63];
      sharky_u32 CurPx = Dst[(sharky_usize)y * (sharky_usize)W + (sharky_usize)x];
      Ring[RingPos & 63] = CurPx;
      RingPos++;
      Dst[(sharky_usize)y * (sharky_usize)W + (sharky_usize)x] =
        SharkyPackRgb (Fmt, (sharky_u8)(SumR / VWin), (sharky_u8)(SumG / VWin), (sharky_u8)(SumB / VWin));
      sharky_i32 NewY = y + Rad + 1; if (NewY >= (sharky_i32)H) { NewY = (sharky_i32)H - 1; }
      sharky_u32 NewPx = Dst[(sharky_usize)NewY * (sharky_usize)W + (sharky_usize)x];
      sharky_u8 r0, g0, b0, r1, g1, b1;
      SharkyUnpackPixel (Fmt, OldPx, &r0, &g0, &b0);
      SharkyUnpackPixel (Fmt, NewPx, &r1, &g1, &b1);
      SumR = SumR + r1 - r0;
      SumG = SumG + g1 - g0;
      SumB = SumB + b1 - b0;
    }
  }
}

/* Decode embedded wallpaper into BgBuf with subtle legibility vignette. */
static inline void
SharkyGlassDecodeWallpaper (
  sharky_u32         *BgBuf,
  sharky_u32          W,
  sharky_u32          H,
  SHARKY_PIXEL_FORMAT Format,
  sharky_u8          *JpgRgbTmp /* >= SHARKY_WALLPAPER_WIDTH * SHARKY_WALLPAPER_HEIGHT * 3 */
  )
{
  if (BgBuf == NULL || W == 0u || H == 0u) { return; }

  sharky_u32 JpgOk = 0u;
  if (JpgRgbTmp != NULL) {
    JpgOk = SharkyJpegDecodeRgb24 (
              gSharkyWallpaperJpeg,
              SHARKY_WALLPAPER_BYTES,
              JpgRgbTmp,
              SHARKY_WALLPAPER_WIDTH,
              SHARKY_WALLPAPER_HEIGHT
              );
  }

  sharky_u32 TopVigH = (H * 14u) / 100u;
  sharky_u32 BotVigH = (H * 26u) / 100u;
  sharky_u32 BotVigY0 = (H > BotVigH) ? (H - BotVigH) : 0u;

  if (JpgOk) {
    sharky_u32 Sw = SHARKY_WALLPAPER_WIDTH;
    sharky_u32 Sh = SHARKY_WALLPAPER_HEIGHT;
    for (sharky_u32 y = 0u; y < H; y++) {
      sharky_u32 Sy256 = (sharky_u32)(((sharky_u64)y * (sharky_u64)(Sh - 1u) * 256u) / (H > 1u ? (H - 1u) : 1u));
      sharky_u32 Sy0 = Sy256 >> 8;
      sharky_u32 Sy1 = (Sy0 + 1u < Sh) ? (Sy0 + 1u) : (Sh - 1u);
      sharky_u32 Fy  = Sy256 & 0xFFu;
      const sharky_u8 *Row0 = JpgRgbTmp + (sharky_usize)Sy0 * (sharky_usize)Sw * 3u;
      const sharky_u8 *Row1 = JpgRgbTmp + (sharky_usize)Sy1 * (sharky_usize)Sw * 3u;
      sharky_u32 *DstRow = BgBuf + (sharky_usize)y * (sharky_usize)W;

      /* Precompute subtle top & bottom vignette alpha */
      sharky_u32 VigA = 0u;
      if (y < TopVigH && TopVigH > 0u) {
        VigA = (66u * (TopVigH - y)) / TopVigH;
      } else if (y >= BotVigY0 && BotVigH > 0u) {
        VigA = (84u * (y - BotVigY0)) / BotVigH;
      }

      for (sharky_u32 x = 0u; x < W; x++) {
        sharky_u32 Sx256 = (sharky_u32)(((sharky_u64)x * (sharky_u64)(Sw - 1u) * 256u) / (W > 1u ? (W - 1u) : 1u));
        sharky_u32 Sx0 = Sx256 >> 8;
        sharky_u32 Sx1 = (Sx0 + 1u < Sw) ? (Sx0 + 1u) : (Sw - 1u);
        sharky_u32 Fx  = Sx256 & 0xFFu;
        sharky_u32 W00 = (256u - Fx) * (256u - Fy);
        sharky_u32 W10 = Fx * (256u - Fy);
        sharky_u32 W01 = (256u - Fx) * Fy;
        sharky_u32 W11 = Fx * Fy;
        const sharky_u8 *P00 = Row0 + Sx0 * 3u;
        const sharky_u8 *P10 = Row0 + Sx1 * 3u;
        const sharky_u8 *P01 = Row1 + Sx0 * 3u;
        const sharky_u8 *P11 = Row1 + Sx1 * 3u;
        sharky_u32 R = (P00[0] * W00 + P10[0] * W10 + P01[0] * W01 + P11[0] * W11 + 32768u) >> 16;
        sharky_u32 G = (P00[1] * W00 + P10[1] * W10 + P01[1] * W01 + P11[1] * W11 + 32768u) >> 16;
        sharky_u32 B = (P00[2] * W00 + P10[2] * W10 + P01[2] * W01 + P11[2] * W11 + 32768u) >> 16;
        sharky_u32 Px = SharkyPackRgb (Format, (sharky_u8)R, (sharky_u8)G, (sharky_u8)B);
        if (VigA > 0u) { Px = SharkyBlendRgb (Format, Px, 0x080A10u, VigA); }
        DstRow[x] = Px;
      }
    }
  } else {
    /* Graceful dark gradient fallback if JPEG buffer wasn't supplied */
    for (sharky_u32 y = 0u; y < H; y++) {
      sharky_u32 t = (H > 1u) ? ((y * 255u) / (H - 1u)) : 0u;
      sharky_u8 R = (sharky_u8)(12u + (t * 14u) / 255u);
      sharky_u8 G = (sharky_u8)(14u + (t * 10u) / 255u);
      sharky_u8 B = (sharky_u8)(22u + (t * 18u) / 255u);
      sharky_u32 Px = SharkyPackRgb (Format, R, G, B);
      sharky_u32 *DstRow = BgBuf + (sharky_usize)y * (sharky_usize)W;
      for (sharky_u32 x = 0u; x < W; x++) { DstRow[x] = Px; }
    }
  }
}

/* Pre-blur glass regions using an already-decoded BgBuf. */
static inline void
SharkyGlassPrepareFromBg (
  SHARKY_GLASS_CTX         *Ctx,
  const SHARKY_FB          *Fb,
  const SHARKY_MENU_LAYOUT *L,
  sharky_u32               *BgBuf,
  sharky_u32               *BlurBuf
  )
{
  if (Ctx == NULL || Fb == NULL || L == NULL || BgBuf == NULL) { return; }
  Ctx->BgPixels   = BgBuf;
  Ctx->BlurPixels = (BlurBuf != NULL) ? BlurBuf : BgBuf;
  Ctx->Width      = Fb->Width;
  Ctx->Height     = Fb->Height;
  Ctx->Format     = Fb->Format;
  Ctx->Ready      = 0u;

  /* Localized frosted glass blur over the 3 glass regions only (fast!) */
  if (BlurBuf != NULL) {
    sharky_i32 BlurRad = SharkyScaleI32 (18, L->ScaleNum, L->ScaleDen);
    if (BlurRad < 4)  { BlurRad = 4; }
    if (BlurRad > 24) { BlurRad = 24; }
    SharkyBoxBlurRegion (BgBuf, BlurBuf, Fb->Width, Fb->Height, Fb->Format, &L->PillRect,       BlurRad);
    SharkyBoxBlurRegion (BgBuf, BlurBuf, Fb->Width, Fb->Height, Fb->Format, &L->CardsBounds,    BlurRad);
    SharkyBoxBlurRegion (BgBuf, BlurBuf, Fb->Width, Fb->Height, Fb->Format, &L->FanDirtyBounds, BlurRad);
  }
  Ctx->Ready = 1u;
}

/* Decode embedded wallpaper into BgBuf, apply subtle legibility vignette, and pre-blur glass regions into BlurBuf. */
static inline void
SharkyGlassPrepare (
  SHARKY_GLASS_CTX         *Ctx,
  const SHARKY_FB          *Fb,
  const SHARKY_MENU_LAYOUT *L,
  sharky_u32               *BgBuf,
  sharky_u32               *BlurBuf,
  sharky_u8                *JpgRgbTmp /* >= SHARKY_WALLPAPER_WIDTH * SHARKY_WALLPAPER_HEIGHT * 3 */
  )
{
  if (Ctx == NULL || Fb == NULL || L == NULL || BgBuf == NULL) { return; }
  SharkyGlassDecodeWallpaper (BgBuf, Fb->Width, Fb->Height, Fb->Format, JpgRgbTmp);
  SharkyGlassPrepareFromBg (Ctx, Fb, L, BgBuf, BlurBuf);
}

/* ---------- Frosted Glass Primitive ---------- */

static inline void
SharkyCopyBgRegion (const SHARKY_FB *Fb, const SHARKY_GLASS_CTX *Ctx, const SHARKY_RECT *R)
{
  if (Fb == NULL || Fb->Pixels == NULL || Ctx == NULL || !Ctx->Ready || R == NULL) { return; }
  sharky_i32 X0 = (R->X < 0) ? 0 : R->X;
  sharky_i32 Y0 = (R->Y < 0) ? 0 : R->Y;
  sharky_i32 X1 = R->X + R->W; if (X1 > (sharky_i32)Fb->Width)  { X1 = (sharky_i32)Fb->Width; }
  sharky_i32 Y1 = R->Y + R->H; if (Y1 > (sharky_i32)Fb->Height) { Y1 = (sharky_i32)Fb->Height; }
  for (sharky_i32 y = Y0; y < Y1; y++) {
    const sharky_u32 *Src = Ctx->BgPixels + (sharky_usize)y * (sharky_usize)Ctx->Width + (sharky_usize)X0;
    sharky_u32       *Dst = Fb->Pixels    + (sharky_usize)y * (sharky_usize)Fb->Stride + (sharky_usize)X0;
    for (sharky_i32 i = 0; i < (X1 - X0); i++) { Dst[i] = Src[i]; }
  }
}

/* Composite an anti-aliased frosted-glass rounded rectangle using Ctx->BlurPixels (or current FB). */
static inline void
SharkyDrawGlassRoundedRect (
  const SHARKY_FB        *Fb,
  const SHARKY_GLASS_CTX *Ctx,
  sharky_i32              X,
  sharky_i32              Y,
  sharky_i32              W,
  sharky_i32              H,
  sharky_i64              Rad256,
  sharky_i64              Bw256,
  sharky_u32              TintHex,
  sharky_u32              TintAlpha255,
  sharky_u32              BorderHex,
  sharky_u32              BorderAlpha255,
  sharky_u32              UseBlurBackdrop,
  sharky_u32              MasterAlpha255
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || W <= 0 || H <= 0 || MasterAlpha255 == 0u) { return; }
  sharky_i64 Cx256 = ((sharky_i64)X * 2 + (sharky_i64)W) << 7;
  sharky_i64 Cy256 = ((sharky_i64)Y * 2 + (sharky_i64)H) << 7;
  sharky_i64 Hx256 = (sharky_i64)W << 7;
  sharky_i64 Hy256 = (sharky_i64)H << 7;
  sharky_i32 X0 = (X - 2 < 0) ? 0 : (X - 2);
  sharky_i32 Y0 = (Y - 2 < 0) ? 0 : (Y - 2);
  sharky_i32 X1 = X + W + 2; if (X1 > (sharky_i32)Fb->Width)  { X1 = (sharky_i32)Fb->Width; }
  sharky_i32 Y1 = Y + H + 2; if (Y1 > (sharky_i32)Fb->Height) { Y1 = (sharky_i32)Fb->Height; }

  sharky_u32 EffTintA   = (TintAlpha255   * MasterAlpha255 + 127u) / 255u;
  sharky_u32 EffBorderA = (BorderAlpha255 * MasterAlpha255 + 127u) / 255u;
  sharky_u32 HasBlur    = (UseBlurBackdrop && Ctx != NULL && Ctx->Ready && Ctx->BlurPixels != NULL) ? 1u : 0u;

  /* Fast interior bounds: skip SDF + ISqrt64 for the 85%+ flat interior pixels (~6x faster animations!) */
  sharky_i32 RadPx = (sharky_i32)((Rad256 + 255) >> 8);
  sharky_i32 BwPx  = (sharky_i32)((Bw256 + 255) >> 8);
  sharky_i32 Inset = RadPx + BwPx + 2;
  sharky_i32 FastX0 = X + Inset;
  sharky_i32 FastX1 = X + W - Inset;
  sharky_i32 FastY0 = Y + BwPx + 2;
  sharky_i32 FastY1 = Y + H - BwPx - 2;
  sharky_u32 CanFastX = (FastX0 < FastX1 && FastY0 < FastY1) ? 1u : 0u;

  for (sharky_i32 Py = Y0; Py < Y1; Py++) {
    sharky_u32 *DstRow = Fb->Pixels + (sharky_usize)Py * (sharky_usize)Fb->Stride;
    const sharky_u32 *BlurRow = HasBlur ? (Ctx->BlurPixels + (sharky_usize)Py * (sharky_usize)Ctx->Width) : NULL;
    sharky_u32 InFastY = (CanFastX && Py >= FastY0 && Py < FastY1) ? 1u : 0u;
    for (sharky_i32 Px = X0; Px < X1; Px++) {
      if (InFastY && Px >= FastX0 && Px < FastX1) {
        sharky_u32 OrigPx = DstRow[Px];
        sharky_u32 BasePx = HasBlur ? BlurRow[Px] : OrigPx;
        sharky_u32 FillPx = SharkyBlendRgb (Fb->Format, BasePx, TintHex, EffTintA);
        DstRow[Px] = (MasterAlpha255 >= 255u) ? FillPx : SharkyBlendPx (Fb->Format, OrigPx, FillPx, MasterAlpha255);
        continue;
      }
      sharky_i64 D = SharkyRoundedRectSdf256 (Px, Py, Cx256, Cy256, Hx256, Hy256, Rad256);
      sharky_i32 OuterCov = SharkyClampCov255 (D);
      if (OuterCov == 0) { continue; }
      sharky_u32 OrigPx = DstRow[Px];
      sharky_u32 BasePx = HasBlur ? BlurRow[Px] : OrigPx;
      sharky_u32 FillPx = SharkyBlendRgb (Fb->Format, BasePx, TintHex, EffTintA);
      sharky_i32 InnerCov = SharkyClampCov255 (D + Bw256);
      sharky_u32 BorderCov = (sharky_u32)(OuterCov - InnerCov);
      sharky_u32 ResPx = FillPx;
      if (BorderCov > 0u && EffBorderA > 0u) {
        sharky_u32 Ba = (EffBorderA * BorderCov + 127u) / 255u;
        ResPx = SharkyBlendRgb (Fb->Format, FillPx, BorderHex, Ba);
      }
      sharky_u32 FinalCov = ((sharky_u32)OuterCov * MasterAlpha255 + 127u) / 255u;
      DstRow[Px] = SharkyBlendPx (Fb->Format, OrigPx, ResPx, FinalCov);
    }
  }
}

/* ---------- High-Level Glass Renderers (Full + Fast Dirty-Rect Animations) ---------- */

/* Render bottom-left OS glass card with smooth cross-fading text/chevron and optional press pulse. */
static inline void
SharkyGlassRenderCardAreaEx (
  const SHARKY_FB          *Fb,
  const SHARKY_GLASS_CTX   *Ctx,
  const SHARKY_MENU_LAYOUT *L,
  sharky_i32                Selected,      /* 0..ItemCount-1, or -1 if focus is on gear/fan */
  sharky_i32                PrevSelected,  /* previous row during slide transition */
  sharky_u32                Trans256,      /* 0..256 slide progress from PrevSelected -> Selected */
  sharky_i32                HighlightY256, /* Q24.8 Y of sliding highlight bar; <0 => snap to Selected */
  sharky_u32                PressPulse255, /* 0..255 bright tactile confirmation pulse on Selected */
  sharky_u32                MasterAlpha255
  )
{
  if (Fb == NULL || L == NULL || L->ItemCount == 0u) { return; }
  if (Trans256 > 256u) { Trans256 = 256u; }
  if (PressPulse255 > 255u) { PressPulse255 = 255u; }
  SharkyCopyBgRegion (Fb, Ctx, &L->CardsBounds);

  /* Container frosted glass card (ultra-transparent liquid glass base, ~20% dark tint) */
  SharkyDrawGlassRoundedRect (
    Fb, Ctx,
    L->CardContainer.X, L->CardContainer.Y, L->CardContainer.W, L->CardContainer.H,
    L->ContainerRadius256, L->BorderWidth256,
    SHARKY_COL_GLASS_DARK, 52u,
    SHARKY_COL_WHITE, 78u,
    1u, MasterAlpha255
    );

  /* Sliding selection glass pill (brighter on press confirmation pulse) */
  if (Selected >= 0 && (sharky_u32)Selected < L->ItemCount) {
    sharky_i32 Hy = (HighlightY256 >= 0) ? ((HighlightY256 + 128) >> 8) : L->CardRect[Selected].Y;
    sharky_u32 PillFillA = 36u + ((PressPulse255 * 44u) / 255u);
    sharky_u32 PillBdrA  = 122u + ((PressPulse255 * 88u) / 255u);
    SharkyDrawGlassRoundedRect (
      Fb, Ctx,
      L->CardRect[0].X, Hy, L->CardRect[0].W, L->RowH,
      L->RowRadius256, L->BorderWidth256,
      SHARKY_COL_WHITE, PillFillA,
      SHARKY_COL_WHITE, PillBdrA,
      0u, MasterAlpha255
      );
  }

  /* Rows: mono icon + label + smoothly cross-faded right chevron */
  sharky_i32 IconOffX = SharkyScaleI32 (34, L->ScaleNum, L->ScaleDen);
  sharky_i32 ChevPadR = SharkyScaleI32 (34, L->ScaleNum, L->ScaleDen);
  for (sharky_u32 i = 0u; i < L->ItemCount; i++) {
    const SHARKY_RECT *R = &L->CardRect[i];
    sharky_u32 SelWeight = 0u;
    if (Selected == (sharky_i32)i && PrevSelected == (sharky_i32)i) {
      SelWeight = 256u;
    } else if (Selected == (sharky_i32)i) {
      SelWeight = Trans256;
    } else if (PrevSelected == (sharky_i32)i) {
      SelWeight = 256u - Trans256;
    }
    sharky_u32 BaseA = 192u + ((SelWeight * 60u) >> 8);
    sharky_u32 A = (BaseA * MasterAlpha255 + 127u) / 255u;
    sharky_i32 Cy = R->Y + R->H / 2;

    const SHARKY_MONO_ICON *Ic = SharkySelectMonoIcon (L->Labels[i]);
    SharkyDrawMonoIcon (Fb, Ic, R->X + IconOffX + L->IconSize / 2, Cy, L->IconSize, SHARKY_COL_WHITE, A);

    sharky_i32 MaxTextW = R->W - L->TextInsetX - L->TextRightPad;
    SharkyDrawAsciiStringAlpha (
      Fb, L->Labels[i],
      R->X + L->TextInsetX, Cy, MaxTextW,
      L->ScaleNum, L->ScaleDen,
      SHARKY_COL_WHITE, A
      );

    if (SelWeight > 8u) {
      sharky_i32 ChevCx = R->X + R->W - ChevPadR - L->ChevronSize / 2;
      sharky_u32 Ca = (((236u * SelWeight) >> 8) * MasterAlpha255 + 127u) / 255u;
      if (Ca > 0u) {
        SharkyDrawMonoIcon (Fb, &gSharkyMonoIconChevron, ChevCx, Cy, L->ChevronSize, SHARKY_COL_WHITE, Ca);
      }
    }
  }
}

/* Backward-compatible wrapper */
static inline void
SharkyGlassRenderCardArea (
  const SHARKY_FB          *Fb,
  const SHARKY_GLASS_CTX   *Ctx,
  const SHARKY_MENU_LAYOUT *L,
  sharky_i32                Selected,
  sharky_i32                HighlightY256,
  sharky_u32                MasterAlpha255
  )
{
  SharkyGlassRenderCardAreaEx (Fb, Ctx, L, Selected, Selected, 256u, HighlightY256, 0u, MasterAlpha255);
}

/* Render bottom-right gear button + radial fan-out Fastboot & Recovery glass pills.
 * FanProgress256: 0 = collapsed (gear only), 256 = fully expanded.
 * GearFocused: 1 when keyboard/volume cursor is on gear button.
 * FanSelected: 0 = none, 1 = Fastboot highlighted, 2 = Recovery highlighted. */
static inline void
SharkyGlassRenderFanArea (
  const SHARKY_FB          *Fb,
  const SHARKY_GLASS_CTX   *Ctx,
  const SHARKY_MENU_LAYOUT *L,
  sharky_u32                FanProgress256,
  sharky_u32                GearFocused,
  sharky_u32                FanSelected,
  sharky_u32                MasterAlpha255
  )
{
  if (Fb == NULL || L == NULL) { return; }
  if (FanProgress256 > 256u) { FanProgress256 = 256u; }
  SharkyCopyBgRegion (Fb, Ctx, &L->FanDirtyBounds);

  sharky_i32 GearCx = L->GearRect.X + L->GearRect.W / 2;
  sharky_i32 GearCy = L->GearRect.Y + L->GearRect.H / 2;

  /* 1. Radial fan-out pills when FanProgress256 > 0 (smooth quadratic fade + gentle scale bloom 86%->100%) */
  if (FanProgress256 > 0u) {
    sharky_u32 QuadP    = (FanProgress256 * FanProgress256) >> 8;
    sharky_u32 FanAlpha = ((QuadP * 255u) >> 8);
    FanAlpha = (FanAlpha * MasterAlpha255 + 127u) / 255u;
    sharky_u32 Scale256 = 220u + ((36u * FanProgress256) >> 8); /* 0.86 -> 1.00 */
    sharky_u32 PillFontNum = (L->ScaleNum * 78u) / 100u;
    sharky_i32 FanIconOffX = SharkyScaleI32 (30, L->ScaleNum, L->ScaleDen);
    sharky_i32 FanTextOffX = SharkyScaleI32 (96, L->ScaleNum, L->ScaleDen);

    const SHARKY_RECT *Targets[3] = { &L->FanFastbootRect, &L->FanRecoveryRect, &L->FanOtaRect };
    const char        *Names[3]   = { "Fastboot", "Rec OS 77", NULL };
    const SHARKY_MONO_ICON *Ics[3]= { &gSharkyMonoIconFastboot, &gSharkyMonoIconRecovery, &gSharkyMonoIconGear };

    for (sharky_u32 k = 0u; k < 3u; k++) {
      const SHARKY_RECT *T = Targets[k];
      sharky_i32 TargetCx = T->X + T->W / 2;
      sharky_i32 TargetCy = T->Y + T->H / 2;
      /* Interpolate pill center from gear center -> target radial position */
      sharky_i32 CurCx = GearCx + (sharky_i32)(((sharky_i64)(TargetCx - GearCx) * (sharky_i64)FanProgress256) >> 8);
      sharky_i32 CurCy = GearCy + (sharky_i32)(((sharky_i64)(TargetCy - GearCy) * (sharky_i64)FanProgress256) >> 8);
      sharky_i32 CurW  = (sharky_i32)(((sharky_i64)T->W * (sharky_i64)Scale256 + 128) >> 8);
      sharky_i32 CurH  = (sharky_i32)(((sharky_i64)T->H * (sharky_i64)Scale256 + 128) >> 8);
      sharky_i32 CurX  = CurCx - CurW / 2;
      sharky_i32 CurY  = CurCy - CurH / 2;
      sharky_i64 Rad256 = ((sharky_i64)CurH << 7);

      sharky_u32 IsHl = (FanSelected == (k + 1u)) ? 1u : 0u;
      SharkyDrawGlassRoundedRect (
        Fb, Ctx,
        CurX, CurY, CurW, CurH,
        Rad256, L->BorderWidth256,
        IsHl ? SHARKY_COL_WHITE : SHARKY_COL_GLASS_PILL,
        IsHl ? 52u : 56u,
        SHARKY_COL_WHITE,
        IsHl ? 156u : 84u,
        1u, FanAlpha
        );

      if (FanAlpha > 20u) {
        sharky_u32 ContentA = ((IsHl ? 255u : 228u) * FanAlpha + 127u) / 255u;
        sharky_i32 DrawX0 = CurCx - T->W / 2;
        SharkyDrawMonoIcon (Fb, Ics[k], DrawX0 + FanIconOffX + L->FanIconSize / 2, CurCy, L->FanIconSize, SHARKY_COL_WHITE, ContentA);
        if (Names[k] != NULL) {
          SharkyDrawAsciiStringAlpha (
            Fb, Names[k],
            DrawX0 + FanTextOffX, CurCy, T->W - FanTextOffX - 16,
            PillFontNum, L->ScaleDen,
            SHARKY_COL_WHITE, ContentA
            );
        } else {
          sharky_i32 OtaH = SharkyScaleI32 ((sharky_i32)gSharkyGlyphOtaLabel.Height, L->ScaleNum, L->ScaleDen);
          SharkyDrawGlyphRunAlpha (
            Fb, &gSharkyGlyphOtaLabel,
            DrawX0 + FanTextOffX, CurCy - OtaH / 2,
            L->ScaleNum, L->ScaleDen,
            SHARKY_COL_WHITE, ContentA
            );
        }
      }
    }
  }

  /* 2. Circular gear button on top */
  sharky_u32 GearActive = (FanProgress256 > 128u || GearFocused) ? 1u : 0u;
  sharky_i64 GearRad256 = ((sharky_i64)L->GearRect.H << 7);
  SharkyDrawGlassRoundedRect (
    Fb, Ctx,
    L->GearRect.X, L->GearRect.Y, L->GearRect.W, L->GearRect.H,
    GearRad256, L->BorderWidth256,
    GearActive ? SHARKY_COL_WHITE : SHARKY_COL_GLASS_DARK,
    GearActive ? 48u : 56u,
    SHARKY_COL_WHITE,
    GearActive ? 156u : 82u,
    1u, MasterAlpha255
    );
  SharkyDrawMonoIcon (
    Fb, &gSharkyMonoIconGear,
    GearCx, GearCy, L->GearIconSize,
    SHARKY_COL_WHITE,
    ((GearActive ? 255u : 235u) * MasterAlpha255 + 127u) / 255u
    );
}

/* Full-screen render: wallpaper + top-left System OS 77 + top-right device pill + bottom-left OS card + bottom-right gear/fan. */
static inline void
SharkyGlassRenderFull (
  const SHARKY_FB          *Fb,
  const SHARKY_GLASS_CTX   *Ctx,
  const SHARKY_MENU_LAYOUT *L,
  sharky_i32                Selected,
  sharky_i32                HighlightY256,
  sharky_u32                FanProgress256,
  sharky_u32                GearFocused,
  sharky_u32                FanSelected,
  sharky_u32                MasterAlpha255
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || L == NULL) { return; }

  /* 1. Copy full-screen wallpaper background */
  SHARKY_RECT Full = { 0, 0, (sharky_i32)Fb->Width, (sharky_i32)Fb->Height };
  if (Ctx != NULL && Ctx->Ready) {
    SharkyCopyBgRegion (Fb, Ctx, &Full);
  } else {
    sharky_u32 Px = SharkyPackHex (Fb->Format, SHARKY_COL_CANVAS);
    for (sharky_u32 y = 0u; y < Fb->Height; y++) {
      sharky_u32 *Row = Fb->Pixels + (sharky_usize)y * (sharky_usize)Fb->Stride;
      for (sharky_u32 x = 0u; x < Fb->Width; x++) { Row[x] = Px; }
    }
  }

  /* 2. Top-left brand title ("System OS 77") with subtle drop shadow (1.18x larger) */
  sharky_u32 TitleScaleNum = (L->ScaleNum * 118u) / 100u;
  sharky_i32 ShOff = SharkyScaleI32 (4, L->ScaleNum, L->ScaleDen);
  if (ShOff < 1) { ShOff = 1; }
  SharkyDrawGlyphRunAlpha (
    Fb, &gSharkyGlyphTitle,
    L->TitleRect.X + ShOff, L->TitleRect.Y + ShOff,
    TitleScaleNum, L->ScaleDen,
    0x000000u, (124u * MasterAlpha255 + 127u) / 255u
    );
  SharkyDrawGlyphRunAlpha (
    Fb, &gSharkyGlyphTitle,
    L->TitleRect.X, L->TitleRect.Y,
    TitleScaleNum, L->ScaleDen,
    SHARKY_COL_TITLE, MasterAlpha255
    );

  /* 3. Top-right device info glass pill (ultra-transparent glass) */
  sharky_i64 PillRad256 = ((sharky_i64)L->PillRect.H << 7);
  SharkyDrawGlassRoundedRect (
    Fb, Ctx,
    L->PillRect.X, L->PillRect.Y, L->PillRect.W, L->PillRect.H,
    PillRad256, L->BorderWidth256,
    SHARKY_COL_GLASS_PILL, 56u,
    SHARKY_COL_WHITE, 78u,
    1u, MasterAlpha255
    );
  sharky_u32 PillFontNum = (L->ScaleNum * 76u) / 100u;
  sharky_u32 PillLen = 0u;
  while (L->PillText[PillLen] != '\0') { PillLen++; }
  sharky_i32 PillDrawW = (SharkyScaleI32 (SharkyMeasureAscii256 (L->PillText, PillLen), PillFontNum, L->ScaleDen) + 128) >> 8;
  sharky_i32 PillTextX = L->PillRect.X + (L->PillRect.W - PillDrawW) / 2;
  if (PillTextX < L->PillRect.X + 16) { PillTextX = L->PillRect.X + 16; }
  SharkyDrawAsciiStringAlpha (
    Fb, L->PillText,
    PillTextX,
    L->PillRect.Y + L->PillRect.H / 2,
    L->PillRect.W - 24,
    PillFontNum, L->ScaleDen,
    0xF2F5FAu, (238u * MasterAlpha255 + 127u) / 255u
    );

  /* 4. Bottom-left OS glass card */
  SharkyGlassRenderCardArea (Fb, Ctx, L, Selected, HighlightY256, MasterAlpha255);

  /* 5. Bottom-right gear & radial fan */
  SharkyGlassRenderFanArea (Fb, Ctx, L, FanProgress256, GearFocused, FanSelected, MasterAlpha255);
}

/* ---------- Touch Hit-Test ---------- */

static inline sharky_u32
SharkyPointInRect (const SHARKY_RECT *R, sharky_i32 X, sharky_i32 Y, sharky_i32 Pad)
{
  return (X >= R->X - Pad && X < R->X + R->W + Pad &&
          Y >= R->Y - Pad && Y < R->Y + R->H + Pad) ? 1u : 0u;
}

static inline sharky_i32
SharkyMenuHitTest (
  const SHARKY_MENU_LAYOUT *L,
  sharky_i32                X,
  sharky_i32                Y,
  sharky_u32                FanOpen
  )
{
  if (L == NULL) { return SHARKY_HIT_NONE; }
  sharky_i32 GearPad = SharkyScaleI32 (28, L->ScaleNum, L->ScaleDen);
  sharky_i32 FanPad  = SharkyScaleI32 (24, L->ScaleNum, L->ScaleDen);
  sharky_i32 CardPadX = SharkyScaleI32 (24, L->ScaleNum, L->ScaleDen);
  sharky_i32 CardPadY = (L->RowGap > 2) ? (L->RowGap / 2 - 1) : 2;
  if (SharkyPointInRect (&L->GearRect, X, Y, GearPad)) {
    return SHARKY_HIT_GEAR;
  }
  if (FanOpen) {
    if (SharkyPointInRect (&L->FanOtaRect, X, Y, FanPad))      { return SHARKY_HIT_OTA; }
    if (SharkyPointInRect (&L->FanFastbootRect, X, Y, FanPad)) { return SHARKY_HIT_FASTBOOT; }
    if (SharkyPointInRect (&L->FanRecoveryRect, X, Y, FanPad)) { return SHARKY_HIT_RECOVERY; }
  }
  for (sharky_u32 i = 0u; i < L->ItemCount; i++) {
    const SHARKY_RECT *R = &L->CardRect[i];
    if (X >= R->X - CardPadX && X < R->X + R->W + CardPadX &&
        Y >= R->Y - CardPadY && Y < R->Y + R->H + CardPadY) {
      return (sharky_i32)i;
    }
  }
  return SHARKY_HIT_NONE;
}

/* Clear the ENTIRE framebuffer (including any scanline stride padding) to pure solid black (0x00000000). */
static inline void
SharkyMenuClearFramebuffer (const SHARKY_FB *Fb)
{
  if (Fb == NULL || Fb->Pixels == NULL || Fb->Height == 0u || Fb->Stride == 0u) { return; }
  sharky_usize TotalPixels = (sharky_usize)Fb->Height * (sharky_usize)Fb->Stride;
  for (sharky_usize i = 0u; i < TotalPixels; i++) { Fb->Pixels[i] = 0x00000000u; }
}

/* Backward-compatible wrappers for host tests */
static inline void
SharkyMenuRenderDynamic (
  const SHARKY_FB    *Fb,
  sharky_u32          ItemCount,
  const char *const  *Labels,
  sharky_u32          Selected,
  sharky_u32          ProgressPermille,
  SHARKY_MENU_LAYOUT *OutLayout
  )
{
  (void)ProgressPermille;
  SHARKY_MENU_LAYOUT Local;
  SHARKY_MENU_LAYOUT *L = (OutLayout != NULL) ? OutLayout : &Local;
  SharkyComputeLayoutDynamic (Fb->Width, Fb->Height, ItemCount, Labels, L);
  SharkyGlassRenderFull (Fb, NULL, L, (sharky_i32)Selected, -1, 0u, 0u, 0u, 255u);
}

static inline void
SharkyMenuRenderFull (
  const SHARKY_FB    *Fb,
  sharky_u32          Selected,
  sharky_u32          ProgressPermille,
  SHARKY_MENU_LAYOUT *OutLayout
  )
{
  static const char *const DefaultLabels[2] = { "Windows 11", "HyperOS" };
  SharkyMenuRenderDynamic (Fb, 2u, DefaultLabels, Selected, ProgressPermille, OutLayout);
}

#endif /* SHARKY_BOOT_MENU_H */
