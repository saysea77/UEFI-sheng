// SPDX-License-Identifier: MIT
// SharkyBootMenu.h — Portable, zero-float, zero-heap full-screen 32-bit GOP
// framebuffer renderer for WinSheng (Xiaomi Pad 6S Pro / SM8550, 3048x2032 native).
//
// Features:
//   - Solid matte dark obsidian aesthetic (#0B0D12), ZERO gradients anywhere.
//   - Analytical Q24.8 fixed-point Signed Distance Field (SDF) rounded cards
//     with razor-crisp subpixel anti-aliased borders and left accent pill.
//   - Retina 8-bit anti-aliased Inter Display typography (SharkyBootMenuFont.h):
//       * Pre-kerned Inter SemiBold title ("Sharky Boot Menu")
//       * Full printable ASCII (0x20..0x7E) Inter Medium atlas + 654 FreeType
//         kerning pairs for rendering ANY dynamically discovered OS label with
//         exact optical cap-height centering and automatic "..." truncation.
//   - Exact 1:1 native fast path at 3048x2032 / 2032x3048 and 2D bilinear
//     scaling for any arbitrary resolution / aspect ratio.
//   - Supports 1..6 dynamic OS cards plus optional 3px bottom accent hairline
//     during the auto-boot countdown (vanishing immediately on keypress).
//   - Full-screen pure-black framebuffer clear (0x00000000) across entire Stride*Height.
#ifndef SHARKY_BOOT_MENU_H
#define SHARKY_BOOT_MENU_H

#include "SharkyBootMenuFont.h"
#include "SharkyBootMenuIcons.h"

#define SHARKY_MENU_ITEM_COUNT  2u  /* Legacy default count */
#define SHARKY_MENU_MAX_ITEMS   6u  /* Dynamic multi-OS capacity (1..6 cards) */
#define SHARKY_MENU_LABEL_MAX   48u /* Null-terminated ASCII display label buffer */
#define SHARKY_MENU_REF_HEIGHT  2032u

/* Exact Apple-style pure-black picker palette (0x00RRGGBB) */
#define SHARKY_COL_CANVAS       0x000000u
#define SHARKY_COL_TITLE        0xF5F5F7u
#define SHARKY_COL_CARD_SEL_BG  0x1C1C1Eu
#define SHARKY_COL_CARD_SEL_BD  0x3A3A3Cu
#define SHARKY_COL_CARD_SEL_TX  0xF5F5F7u
#define SHARKY_COL_CARD_UNS_BG  0x000000u
#define SHARKY_COL_CARD_UNS_BD  0x000000u
#define SHARKY_COL_CARD_UNS_TX  0x8E8E93u
#define SHARKY_COL_ACCENT       0xF5F5F7u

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
  SHARKY_RECT TitleRect;
  SHARKY_RECT CardRect[SHARKY_MENU_MAX_ITEMS];
  SHARKY_RECT CardsBounds;
  sharky_i32  CardRadius256;
  sharky_i32  BorderWidth256;
  sharky_i32  PillInsetX;
  sharky_i32  PillWidth;
  sharky_i32  PillHeight;
  sharky_i32  TextInsetX;
  sharky_i32  TextRightPad;
  sharky_i32  HairlineHeight;
} SHARKY_MENU_LAYOUT;

static inline void
SharkyCopyLabel (char *Dst, sharky_u32 DstCap, const char *Src)
{
  if (Dst == NULL || DstCap == 0u) {
    return;
  }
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
  sharky_u8 R = (sharky_u8)((RgbHex >> 16) & 0xFFu);
  sharky_u8 G = (sharky_u8)((RgbHex >> 8) & 0xFFu);
  sharky_u8 B = (sharky_u8)(RgbHex & 0xFFu);
  return SharkyPackRgb (Fmt, R, G, B);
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
  if (Alpha255 == 0u) {
    return BgPx;
  }
  if (Alpha255 >= 255u) {
    return SharkyPackHex (Fmt, FgHex);
  }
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

/* Exact integer floor square root for 64-bit unsigned values (zero float deps). */
static inline sharky_u64
SharkyISqrt64 (sharky_u64 N)
{
  sharky_u64 Res = 0u;
  sharky_u64 Bit = 1ULL << 62;
  while (Bit > N) {
    Bit >>= 2;
  }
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
  if (Num == Den) {
    return Val;
  }
  sharky_i64 Prod = (sharky_i64)Val * (sharky_i64)Num;
  if (Prod >= 0) {
    return (sharky_i32)((Prod + (sharky_i64)(Den / 2u)) / (sharky_i64)Den);
  }
  return (sharky_i32)((Prod - (sharky_i64)(Den / 2u)) / (sharky_i64)Den);
}

static inline sharky_i32
SharkyClampCov255 (sharky_i64 Dist256)
{
  /* Smooth 1-pixel anti-aliasing ramp over [-128, +128] in Q24.8 subpixel units. */
  sharky_i64 Cov = 128 - Dist256;
  if (Cov <= 0) {
    return 0;
  }
  if (Cov >= 256) {
    return 255;
  }
  return (sharky_i32)((Cov * 255 + 128) >> 8);
}

/* Exact analytical rounded-rectangle signed distance at pixel center (Px, Py),
 * returned in Q24.8 units (256 = 1.0 pixel; negative inside, positive outside). */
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

static inline void
SharkyComputeLayoutDynamic (
  sharky_u32        Width,
  sharky_u32        Height,
  sharky_u32        ItemCount,
  const char *const *Labels,
  SHARKY_MENU_LAYOUT *Out
  )
{
  if (ItemCount == 0u) {
    ItemCount = 1u;
  }
  if (ItemCount > SHARKY_MENU_MAX_ITEMS) {
    ItemCount = SHARKY_MENU_MAX_ITEMS;
  }
  Out->ItemCount = ItemCount;
  for (sharky_u32 i = 0u; i < SHARKY_MENU_MAX_ITEMS; i++) {
    if (Labels != NULL && i < ItemCount && Labels[i] != NULL && Labels[i][0] != '\0') {
      SharkyCopyLabel (Out->Labels[i], SHARKY_MENU_LABEL_MAX, Labels[i]);
    } else {
      Out->Labels[i][0] = '\0';
    }
    Out->CardRect[i].X = 0;
    Out->CardRect[i].Y = 0;
    Out->CardRect[i].W = 0;
    Out->CardRect[i].H = 0;
  }

  sharky_u32 MinDim = (Width < Height) ? Width : Height;
  sharky_u32 ScaleNum = MinDim;
  sharky_u32 ScaleDen = SHARKY_MENU_REF_HEIGHT;

  /* Apple-style horizontal card row sized to fit 1..6 cards cleanly */
  sharky_u32 RefCardW   = (ItemCount >= 6u) ? 330u : ((ItemCount >= 5u) ? 380u : 420u);
  sharky_u32 RefCardH   = (ItemCount >= 6u) ? 390u : ((ItemCount >= 5u) ? 430u : 460u);
  sharky_u32 RefCardGap = (ItemCount >= 6u) ? 40u  : ((ItemCount >= 5u) ? 56u  : 72u);
  sharky_u32 RefRowW    = ItemCount * RefCardW + (ItemCount - 1u) * RefCardGap;
  sharky_u32 RefMaxW    = ((sharky_u32)gSharkyGlyphTitle.Width > RefRowW)
                            ? (sharky_u32)gSharkyGlyphTitle.Width
                            : RefRowW;

  /* Guarantee title and horizontal card row fit with generous side margins. */
  if (Width > 0u && RefMaxW > 0u) {
    sharky_u64 MaxScaleNum = ((sharky_u64)Width * 88u * ScaleDen) / (100u * (sharky_u64)RefMaxW);
    if (MaxScaleNum < (sharky_u64)ScaleNum) {
      ScaleNum = (sharky_u32)MaxScaleNum;
    }
  }
  /* Guarantee vertical fit (title + generous gap + card row). */
  sharky_u32 RefTitleGap = 150u;
  sharky_u32 RefTotalH   = (sharky_u32)gSharkyGlyphTitle.Height + RefTitleGap + RefCardH;
  if (Height > 0u && RefTotalH > 0u) {
    sharky_u64 MaxScaleV = ((sharky_u64)Height * 80u * ScaleDen) / (100u * (sharky_u64)RefTotalH);
    if (MaxScaleV < (sharky_u64)ScaleNum) {
      ScaleNum = (sharky_u32)MaxScaleV;
    }
  }
  if (ScaleNum < 256u) {
    ScaleNum = 256u;
  }

  Out->ScaleNum = ScaleNum;
  Out->ScaleDen = ScaleDen;

  sharky_i32 TitleW   = SharkyScaleI32 ((sharky_i32)gSharkyGlyphTitle.Width,  ScaleNum, ScaleDen);
  sharky_i32 TitleH   = SharkyScaleI32 ((sharky_i32)gSharkyGlyphTitle.Height, ScaleNum, ScaleDen);
  sharky_i32 TitleGap = SharkyScaleI32 ((sharky_i32)RefTitleGap, ScaleNum, ScaleDen);
  sharky_i32 CardW    = SharkyScaleI32 ((sharky_i32)RefCardW, ScaleNum, ScaleDen);
  sharky_i32 CardH    = SharkyScaleI32 ((sharky_i32)RefCardH, ScaleNum, ScaleDen);
  sharky_i32 CardGap  = SharkyScaleI32 ((sharky_i32)RefCardGap, ScaleNum, ScaleDen);

  if (TitleW < 1)  { TitleW = 1; }
  if (TitleH < 1)  { TitleH = 1; }
  if (CardW < 48)  { CardW = 48; }
  if (CardH < 64)  { CardH = 64; }
  if (CardGap < 6) { CardGap = 6; }

  sharky_i32 RowW   = (sharky_i32)ItemCount * CardW + (sharky_i32)(ItemCount - 1u) * CardGap;
  sharky_i32 TotalH = TitleH + TitleGap + CardH;
  /* Subtle upward optical centering so icons sit gracefully centered on 3:2 tablet panel */
  sharky_i32 OpticalNudge = SharkyScaleI32 (36, ScaleNum, ScaleDen);
  sharky_i32 TopY = ((sharky_i32)Height - TotalH) / 2 - OpticalNudge;
  if (TopY < 20) {
    TopY = ((sharky_i32)Height - TotalH) / 2;
    if (TopY < 0) { TopY = 0; }
  }

  Out->TitleRect.X = ((sharky_i32)Width - TitleW) / 2;
  Out->TitleRect.Y = TopY;
  Out->TitleRect.W = TitleW;
  Out->TitleRect.H = TitleH;

  sharky_i32 RowX0 = ((sharky_i32)Width - RowW) / 2;
  sharky_i32 RowY  = TopY + TitleH + TitleGap;

  for (sharky_u32 i = 0u; i < ItemCount; i++) {
    Out->CardRect[i].X = RowX0 + (sharky_i32)i * (CardW + CardGap);
    Out->CardRect[i].Y = RowY;
    Out->CardRect[i].W = CardW;
    Out->CardRect[i].H = CardH;
  }

  Out->CardsBounds.X = (RowX0 > 4) ? (RowX0 - 4) : 0;
  Out->CardsBounds.Y = (RowY > 4) ? (RowY - 4) : 0;
  Out->CardsBounds.W = RowW + 8;
  Out->CardsBounds.H = CardH + 8;

  Out->CardRadius256  = SharkyScaleI32 (36 * 256, ScaleNum, ScaleDen);
  Out->BorderWidth256 = SharkyScaleI32 (2 * 256,  ScaleNum, ScaleDen);
  if (Out->BorderWidth256 < 256) {
    Out->BorderWidth256 = 256; /* Crisp 1px border on low-res screens */
  }
  Out->PillInsetX     = SharkyScaleI32 (40, ScaleNum, ScaleDen);
  Out->PillWidth      = 0;
  Out->PillHeight     = 0;
  Out->TextInsetX     = SharkyScaleI32 (20, ScaleNum, ScaleDen);
  Out->TextRightPad   = SharkyScaleI32 (20, ScaleNum, ScaleDen);
  Out->HairlineHeight = SharkyScaleI32 (4,  ScaleNum, ScaleDen);
  if (Out->HairlineHeight < 2) { Out->HairlineHeight = 2; }
}

static inline void
SharkyComputeLayout (sharky_u32 Width, sharky_u32 Height, SHARKY_MENU_LAYOUT *Out)
{
  static const char *const DefaultLabels[2] = { "Windows", "HyperOS" };
  SharkyComputeLayoutDynamic (Width, Height, 2u, DefaultLabels, Out);
}

/* Fill a clipped rectangle with a solid color. */
static inline void
SharkyFillRectSolid (const SHARKY_FB *Fb, sharky_i32 X, sharky_i32 Y, sharky_i32 W, sharky_i32 H, sharky_u32 RgbHex)
{
  if (Fb == NULL || Fb->Pixels == NULL || W <= 0 || H <= 0) {
    return;
  }
  sharky_i32 X0 = (X < 0) ? 0 : X;
  sharky_i32 Y0 = (Y < 0) ? 0 : Y;
  sharky_i32 X1 = X + W;
  sharky_i32 Y1 = Y + H;
  if (X1 > (sharky_i32)Fb->Width)  { X1 = (sharky_i32)Fb->Width; }
  if (Y1 > (sharky_i32)Fb->Height) { Y1 = (sharky_i32)Fb->Height; }
  if (X0 >= X1 || Y0 >= Y1) {
    return;
  }
  sharky_u32 Px = SharkyPackHex (Fb->Format, RgbHex);
  for (sharky_i32 Py = Y0; Py < Y1; Py++) {
    sharky_u32 *Row = Fb->Pixels + (sharky_usize)Py * (sharky_usize)Fb->Stride;
    for (sharky_i32 P = X0; P < X1; P++) {
      Row[P] = Px;
    }
  }
}

/* Decode a single scanline of a PackBits RLE stream into OutRow[0..Width-1]. */
static inline void
SharkyDecodeRleStream (
  const sharky_u8 *Data,
  sharky_u32       DataSize,
  sharky_u32       RowOffset,
  sharky_u32       Width,
  sharky_u8       *OutRow
  )
{
  for (sharky_u32 i = 0u; i < Width; i++) {
    OutRow[i] = 0u;
  }
  sharky_u32 Pos = RowOffset;
  sharky_u32 X = 0u;
  while (X < Width && Pos < DataSize) {
    sharky_u8 Ctrl = Data[Pos++];
    if ((Ctrl & 0x80u) != 0u) {
      sharky_u32 Cnt = (sharky_u32)(Ctrl & 0x7Fu) + 1u;
      if (Pos >= DataSize) {
        break;
      }
      sharky_u8 Val = Data[Pos++];
      if (X + Cnt > Width) {
        Cnt = Width - X;
      }
      for (sharky_u32 k = 0u; k < Cnt; k++) {
        OutRow[X++] = Val;
      }
    } else {
      sharky_u32 Cnt = (sharky_u32)Ctrl + 1u;
      if (Pos + Cnt > DataSize) {
        Cnt = DataSize - Pos;
      }
      if (X + Cnt > Width) {
        Cnt = Width - X;
      }
      for (sharky_u32 k = 0u; k < Cnt; k++) {
        OutRow[X++] = Data[Pos++];
      }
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

/* Composite an anti-aliased glyph run onto the framebuffer (used for pre-kerned title). */
static inline void
SharkyDrawGlyphRun (
  const SHARKY_FB        *Fb,
  const SHARKY_GLYPH_RUN *Glyph,
  sharky_i32              DstX,
  sharky_i32              DstY,
  sharky_u32              ScaleNum,
  sharky_u32              ScaleDen,
  sharky_u32              FgHex
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || Glyph == NULL || Glyph->Width == 0u || Glyph->Height == 0u) {
    return;
  }
  if (Glyph->Width > SHARKY_FONT_MAX_RUN_WIDTH) {
    return;
  }

  /* Fast 1:1 native path (exact zero-blur rasterized Inter Display at 3048x2032 / 2032x3048) */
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
    if (X0 >= X1 || Y0 >= Y1) {
      return;
    }

    for (sharky_i32 Sy = Y0; Sy < Y1; Sy++) {
      SharkyDecodeRleRow (Glyph, (sharky_u32)Sy, RowBuf);
      sharky_u32 *DstRow = Fb->Pixels + (sharky_usize)(DstY + Sy) * (sharky_usize)Fb->Stride + DstX;
      for (sharky_i32 Sx = X0; Sx < X1; Sx++) {
        sharky_u8 A = RowBuf[Sx];
        if (A != 0u) {
          DstRow[Sx] = SharkyBlendRgb (Fb->Format, DstRow[Sx], FgHex, (sharky_u32)A);
        }
      }
    }
    return;
  }

  /* Scaled bilinear path for arbitrary resolutions (e.g. 1920x1080, 1280x720) */
  sharky_i32 DstW = SharkyScaleI32 ((sharky_i32)Glyph->Width,  ScaleNum, ScaleDen);
  sharky_i32 DstH = SharkyScaleI32 ((sharky_i32)Glyph->Height, ScaleNum, ScaleDen);
  if (DstW <= 0 || DstH <= 0) {
    return;
  }
  sharky_u8 Row0[SHARKY_FONT_MAX_RUN_WIDTH];
  sharky_u8 Row1[SHARKY_FONT_MAX_RUN_WIDTH];
  sharky_u32 Cached0 = 0xFFFFFFFFu;
  sharky_u32 Cached1 = 0xFFFFFFFFu;

  sharky_i32 Dy0 = (DstY < 0) ? -DstY : 0;
  sharky_i32 Dy1 = DstH;
  if (DstY + Dy1 > (sharky_i32)Fb->Height) { Dy1 = (sharky_i32)Fb->Height - DstY; }
  sharky_i32 Dx0 = (DstX < 0) ? -DstX : 0;
  sharky_i32 Dx1 = DstW;
  if (DstX + Dx1 > (sharky_i32)Fb->Width) { Dx1 = (sharky_i32)Fb->Width - DstX; }
  if (Dx0 >= Dx1 || Dy0 >= Dy1) {
    return;
  }

  sharky_u32 SrcW = Glyph->Width;
  sharky_u32 SrcH = Glyph->Height;
  for (sharky_i32 Dy = Dy0; Dy < Dy1; Dy++) {
    sharky_i64 Sy256 = ((((sharky_i64)Dy * 2 + 1) * (sharky_i64)SrcH * 128) / (sharky_i64)DstH) - 128;
    if (Sy256 < 0) { Sy256 = 0; }
    sharky_u32 Sy0 = (sharky_u32)(Sy256 >> 8);
    if (Sy0 >= SrcH) { Sy0 = SrcH - 1u; }
    sharky_u32 Sy1 = (Sy0 + 1u < SrcH) ? (Sy0 + 1u) : (SrcH - 1u);
    sharky_u32 Fy = (sharky_u32)(Sy256 & 0xFF);

    if (Cached0 != Sy0) {
      SharkyDecodeRleRow (Glyph, Sy0, Row0);
      Cached0 = Sy0;
    }
    if (Cached1 != Sy1) {
      if (Sy1 == Sy0) {
        for (sharky_u32 i = 0u; i < SrcW; i++) { Row1[i] = Row0[i]; }
      } else {
        SharkyDecodeRleRow (Glyph, Sy1, Row1);
      }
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

      sharky_u32 A00 = Row0[Sx0];
      sharky_u32 A10 = Row0[Sx1];
      sharky_u32 A01 = Row1[Sx0];
      sharky_u32 A11 = Row1[Sx1];
      sharky_u32 Top = A00 * (256u - Fx) + A10 * Fx;
      sharky_u32 Bot = A01 * (256u - Fx) + A11 * Fx;
      sharky_u32 A   = (Top * (256u - Fy) + Bot * Fy + 32768u) >> 16;
      if (A != 0u) {
        if (A > 255u) { A = 255u; }
        DstRow[Dx] = SharkyBlendRgb (Fb->Format, DstRow[Dx], FgHex, A);
      }
    }
  }
}

/* Binary search Inter kerning pair table (Q8.8 pixels). */
static inline sharky_i32
SharkyLookupKern256 (sharky_u8 Left, sharky_u8 Right)
{
  if (SHARKY_FONT_KERN_COUNT == 0u) {
    return 0;
  }
  sharky_u16 Key = (sharky_u16)(((sharky_u16)Left << 8) | (sharky_u16)Right);
  sharky_u32 Lo = 0u;
  sharky_u32 Hi = SHARKY_FONT_KERN_COUNT;
  while (Lo < Hi) {
    sharky_u32 Mid = Lo + ((Hi - Lo) >> 1);
    sharky_u16 Val = gSharkyItemKerns[Mid].Pair;
    if (Val == Key) {
      return (sharky_i32)gSharkyItemKerns[Mid].Kern256;
    }
    if (Val < Key) {
      Lo = Mid + 1u;
    } else {
      Hi = Mid;
    }
  }
  return 0;
}

static inline const SHARKY_ASCII_GLYPH *
SharkyAsciiGlyph (sharky_u8 Ch)
{
  if (Ch < SHARKY_FONT_ASCII_FIRST || Ch > SHARKY_FONT_ASCII_LAST) {
    Ch = (sharky_u8)'?';
  }
  return &gSharkyItemGlyphs[Ch - SHARKY_FONT_ASCII_FIRST];
}

/* Composite one Inter ASCII glyph at (DstX, DstY) using exact 1:1 native or bilinear scaling. */
static inline void
SharkyDrawAsciiGlyph (
  const SHARKY_FB          *Fb,
  const SHARKY_ASCII_GLYPH *G,
  sharky_i32                DstX,
  sharky_i32                DstY,
  sharky_u32                ScaleNum,
  sharky_u32                ScaleDen,
  sharky_u32                FgHex
  )
{
  if (G == NULL || G->Width == 0u || G->Height == 0u || G->Width > SHARKY_FONT_MAX_GLYPH_W) {
    return;
  }
  const sharky_u8  *Data    = gSharkyItemRleData + G->DataOffset;
  const sharky_u32 *RowOffs = gSharkyItemRowOffsets + G->RowOffIdx;

  if (ScaleNum == ScaleDen) {
    sharky_u8 RowBuf[SHARKY_FONT_MAX_GLYPH_W];
    sharky_i32 Sw = (sharky_i32)G->Width;
    sharky_i32 Sh = (sharky_i32)G->Height;
    sharky_i32 Y0 = (DstY < 0) ? -DstY : 0;
    sharky_i32 Y1 = Sh;
    if (DstY + Y1 > (sharky_i32)Fb->Height) { Y1 = (sharky_i32)Fb->Height - DstY; }
    sharky_i32 X0 = (DstX < 0) ? -DstX : 0;
    sharky_i32 X1 = Sw;
    if (DstX + X1 > (sharky_i32)Fb->Width) { X1 = (sharky_i32)Fb->Width - DstX; }
    if (X0 >= X1 || Y0 >= Y1) {
      return;
    }
    for (sharky_i32 Sy = Y0; Sy < Y1; Sy++) {
      SharkyDecodeRleStream (Data, G->DataSize, RowOffs[Sy], G->Width, RowBuf);
      sharky_u32 *DstRow = Fb->Pixels + (sharky_usize)(DstY + Sy) * (sharky_usize)Fb->Stride + DstX;
      for (sharky_i32 Sx = X0; Sx < X1; Sx++) {
        sharky_u8 A = RowBuf[Sx];
        if (A != 0u) {
          DstRow[Sx] = SharkyBlendRgb (Fb->Format, DstRow[Sx], FgHex, (sharky_u32)A);
        }
      }
    }
    return;
  }

  sharky_i32 DstW = SharkyScaleI32 ((sharky_i32)G->Width,  ScaleNum, ScaleDen);
  sharky_i32 DstH = SharkyScaleI32 ((sharky_i32)G->Height, ScaleNum, ScaleDen);
  if (DstW <= 0 || DstH <= 0) {
    return;
  }
  sharky_u8 Row0[SHARKY_FONT_MAX_GLYPH_W];
  sharky_u8 Row1[SHARKY_FONT_MAX_GLYPH_W];
  sharky_u32 Cached0 = 0xFFFFFFFFu;
  sharky_u32 Cached1 = 0xFFFFFFFFu;

  sharky_i32 Dy0 = (DstY < 0) ? -DstY : 0;
  sharky_i32 Dy1 = DstH;
  if (DstY + Dy1 > (sharky_i32)Fb->Height) { Dy1 = (sharky_i32)Fb->Height - DstY; }
  sharky_i32 Dx0 = (DstX < 0) ? -DstX : 0;
  sharky_i32 Dx1 = DstW;
  if (DstX + Dx1 > (sharky_i32)Fb->Width) { Dx1 = (sharky_i32)Fb->Width - DstX; }
  if (Dx0 >= Dx1 || Dy0 >= Dy1) {
    return;
  }

  sharky_u32 SrcW = G->Width;
  sharky_u32 SrcH = G->Height;
  for (sharky_i32 Dy = Dy0; Dy < Dy1; Dy++) {
    sharky_i64 Sy256 = ((((sharky_i64)Dy * 2 + 1) * (sharky_i64)SrcH * 128) / (sharky_i64)DstH) - 128;
    if (Sy256 < 0) { Sy256 = 0; }
    sharky_u32 Sy0 = (sharky_u32)(Sy256 >> 8);
    if (Sy0 >= SrcH) { Sy0 = SrcH - 1u; }
    sharky_u32 Sy1 = (Sy0 + 1u < SrcH) ? (Sy0 + 1u) : (SrcH - 1u);
    sharky_u32 Fy = (sharky_u32)(Sy256 & 0xFF);

    if (Cached0 != Sy0) {
      SharkyDecodeRleStream (Data, G->DataSize, RowOffs[Sy0], SrcW, Row0);
      Cached0 = Sy0;
    }
    if (Cached1 != Sy1) {
      if (Sy1 == Sy0) {
        for (sharky_u32 i = 0u; i < SrcW; i++) { Row1[i] = Row0[i]; }
      } else {
        SharkyDecodeRleStream (Data, G->DataSize, RowOffs[Sy1], SrcW, Row1);
      }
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

      sharky_u32 A00 = Row0[Sx0];
      sharky_u32 A10 = Row0[Sx1];
      sharky_u32 A01 = Row1[Sx0];
      sharky_u32 A11 = Row1[Sx1];
      sharky_u32 Top = A00 * (256u - Fx) + A10 * Fx;
      sharky_u32 Bot = A01 * (256u - Fx) + A11 * Fx;
      sharky_u32 A   = (Top * (256u - Fy) + Bot * Fy + 32768u) >> 16;
      if (A != 0u) {
        if (A > 255u) { A = 255u; }
        DstRow[Dx] = SharkyBlendRgb (Fb->Format, DstRow[Dx], FgHex, A);
      }
    }
  }
}

/* Measure unscaled Inter ASCII string advance width in Q8.8 fixed-point pixels. */
static inline sharky_i32
SharkyMeasureAscii256 (const char *Text, sharky_u32 Len)
{
  sharky_i32 Total256 = 0;
  sharky_u8 Prev = 0u;
  for (sharky_u32 i = 0u; i < Len && Text[i] != '\0'; i++) {
    sharky_u8 Ch = (sharky_u8)Text[i];
    if (Ch < SHARKY_FONT_ASCII_FIRST || Ch > SHARKY_FONT_ASCII_LAST) {
      Ch = (sharky_u8)'?';
    }
    if (Prev != 0u) {
      Total256 += SharkyLookupKern256 (Prev, Ch);
    }
    Total256 += (sharky_i32)SharkyAsciiGlyph (Ch)->Advance256;
    Prev = Ch;
  }
  return Total256;
}

/* Draw any dynamic ASCII string in Inter Medium, optically centered on CenterY,
 * with native FreeType kerning and automatic "..." ellipsis truncation if > MaxW. */
static inline void
SharkyDrawAsciiString (
  const SHARKY_FB *Fb,
  const char      *Text,
  sharky_i32       DstX,
  sharky_i32       CenterY,
  sharky_i32       MaxW,
  sharky_u32       ScaleNum,
  sharky_u32       ScaleDen,
  sharky_u32       FgHex
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || Text == NULL || Text[0] == '\0' || MaxW <= 0) {
    return;
  }

  /* Copy into bounded scratch buffer and apply "..." truncation if exceeding MaxW */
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
    while (FitLen > 0u && SharkyMeasureAscii256 (RenderBuf, FitLen) + Ellipsis256 > MaxSrc256) {
      FitLen--;
    }
    /* Trim trailing space before ellipsis for clean visual rhythm */
    while (FitLen > 0u && RenderBuf[FitLen - 1u] == ' ') {
      FitLen--;
    }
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
    if (Ch < SHARKY_FONT_ASCII_FIRST || Ch > SHARKY_FONT_ASCII_LAST) {
      Ch = (sharky_u8)'?';
    }
    if (Prev != 0u) {
      Pen256 += SharkyLookupKern256 (Prev, Ch);
    }
    const SHARKY_ASCII_GLYPH *G = SharkyAsciiGlyph (Ch);
    if (G->Width > 0u && G->Height > 0u) {
      sharky_i32 SrcX256 = Pen256 + ((sharky_i32)G->BearingX << 8);
      sharky_i32 Gx = DstX + ((SharkyScaleI32 (SrcX256, ScaleNum, ScaleDen) + 128) >> 8);
      sharky_i32 Gy = CenterY + SharkyScaleI32 ((sharky_i32)G->BearingY, ScaleNum, ScaleDen);
      SharkyDrawAsciiGlyph (Fb, G, Gx, Gy, ScaleNum, ScaleDen, FgHex);
    }
    Pen256 += (sharky_i32)G->Advance256;
    Prev = Ch;
  }
}

/* Case-insensitive ASCII substring helper for automatic OS icon selection. */
static inline sharky_u32
SharkyLabelHasCi (const char *Hay, const char *Needle)
{
  if (Hay == NULL || Needle == NULL || Needle[0] == '\0') { return 0u; }
  for (sharky_u32 i = 0u; Hay[i] != '\0'; i++) {
    sharky_u32 j = 0u;
    while (Needle[j] != '\0' && Hay[i + j] != '\0') {
      char A = Hay[i + j];
      char B = Needle[j];
      if (A >= 'A' && A <= 'Z') { A = (char)(A + 32); }
      if (B >= 'A' && B <= 'Z') { B = (char)(B + 32); }
      if (A != B) { break; }
      j++;
    }
    if (Needle[j] == '\0') { return 1u; }
  }
  return 0u;
}

typedef enum {
  SharkyIconWindows = 0,
  SharkyIconMacos   = 1,
  SharkyIconAndroid = 2,
  SharkyIconRecovery = 3,
  SharkyIconFastboot = 4,
  SharkyIconLinux   = 5
} SHARKY_ICON_KIND;

static inline SHARKY_ICON_KIND
SharkyClassifyIcon (const char *Label)
{
  if (SharkyLabelHasCi (Label, "win"))      { return SharkyIconWindows; }
  if (SharkyLabelHasCi (Label, "mac"))      { return SharkyIconMacos; }
  if (SharkyLabelHasCi (Label, "hyper") ||
      SharkyLabelHasCi (Label, "android"))  { return SharkyIconAndroid; }
  if (SharkyLabelHasCi (Label, "recovery")) { return SharkyIconRecovery; }
  if (SharkyLabelHasCi (Label, "fastboot")) { return SharkyIconFastboot; }
  return SharkyIconLinux;
}

/* Blend an anti-aliased rounded box inside a target framebuffer region (zero heap, zero float). */
static inline void
SharkyDrawAaRoundedBox (
  const SHARKY_FB *Fb,
  sharky_i32       X,
  sharky_i32       Y,
  sharky_i32       W,
  sharky_i32       H,
  sharky_i64       Rad256,
  sharky_u32       FillHex
  )
{
  if (W <= 0 || H <= 0) { return; }
  sharky_i64 Cx256 = ((sharky_i64)X * 2 + (sharky_i64)W) << 7;
  sharky_i64 Cy256 = ((sharky_i64)Y * 2 + (sharky_i64)H) << 7;
  sharky_i64 Hx256 = (sharky_i64)W << 7;
  sharky_i64 Hy256 = (sharky_i64)H << 7;
  sharky_i32 X0 = (X - 2 < 0) ? 0 : (X - 2);
  sharky_i32 Y0 = (Y - 2 < 0) ? 0 : (Y - 2);
  sharky_i32 X1 = (X + W + 2 > (sharky_i32)Fb->Width)  ? (sharky_i32)Fb->Width  : (X + W + 2);
  sharky_i32 Y1 = (Y + H + 2 > (sharky_i32)Fb->Height) ? (sharky_i32)Fb->Height : (Y + H + 2);
  for (sharky_i32 Py = Y0; Py < Y1; Py++) {
    sharky_u32 *Row = Fb->Pixels + (sharky_usize)Py * (sharky_usize)Fb->Stride;
    for (sharky_i32 Px = X0; Px < X1; Px++) {
      sharky_i32 Cov = SharkyClampCov255 (SharkyRoundedRectSdf256 (Px, Py, Cx256, Cy256, Hx256, Hy256, Rad256));
      if (Cov > 0) {
        Row[Px] = SharkyBlendRgb (Fb->Format, Row[Px], FillHex, (sharky_u32)Cov);
      }
    }
  }
}

/* Blend an anti-aliased circle or ring (RingThickness <= 0 => filled circle). */
static inline void
SharkyDrawAaCircle (
  const SHARKY_FB *Fb,
  sharky_i32       Cx,
  sharky_i32       Cy,
  sharky_i32       R,
  sharky_i32       RingThickness,
  sharky_u32       FillHex
  )
{
  if (R <= 0) { return; }
  sharky_i64 Cx256 = ((sharky_i64)Cx << 8) + 128;
  sharky_i64 Cy256 = ((sharky_i64)Cy << 8) + 128;
  sharky_i64 R256  = (sharky_i64)R << 8;
  sharky_i64 InR256 = (RingThickness > 0 && RingThickness < R) ? ((sharky_i64)(R - RingThickness) << 8) : 0;
  sharky_i32 X0 = (Cx - R - 2 < 0) ? 0 : (Cx - R - 2);
  sharky_i32 Y0 = (Cy - R - 2 < 0) ? 0 : (Cy - R - 2);
  sharky_i32 X1 = (Cx + R + 2 > (sharky_i32)Fb->Width)  ? (sharky_i32)Fb->Width  : (Cx + R + 2);
  sharky_i32 Y1 = (Cy + R + 2 > (sharky_i32)Fb->Height) ? (sharky_i32)Fb->Height : (Cy + R + 2);
  for (sharky_i32 Py = Y0; Py < Y1; Py++) {
    sharky_u32 *Row = Fb->Pixels + (sharky_usize)Py * (sharky_usize)Fb->Stride;
    sharky_i64 Dy = (((sharky_i64)Py << 8) + 128) - Cy256;
    for (sharky_i32 Px = X0; Px < X1; Px++) {
      sharky_i64 Dx = (((sharky_i64)Px << 8) + 128) - Cx256;
      sharky_i64 Dist = (sharky_i64)SharkyISqrt64 ((sharky_u64)(Dx * Dx) + (sharky_u64)(Dy * Dy));
      sharky_i32 Cov = SharkyClampCov255 (Dist - R256);
      if (Cov > 0 && RingThickness > 0 && RingThickness < R) {
        sharky_i32 InCov = SharkyClampCov255 (Dist - InR256);
        Cov = (Cov * (255 - InCov) + 127) / 255;
      }
      if (Cov > 0) {
        Row[Px] = SharkyBlendRgb (Fb->Format, Row[Px], FillHex, (sharky_u32)Cov);
      }
    }
  }
}

/* Decode one row (0..Sprite->Height-1) of a (cnt, pal_idx, alpha) RLE sprite into OutRgb/OutA. */
static inline void
SharkyDecodeSpriteRow (
  const SHARKY_ICON_SPRITE *S,
  sharky_u32                TargetRow,
  sharky_u32               *OutRgb,
  sharky_u8                *OutA
  )
{
  sharky_u32 W = S->Width;
  sharky_u32 TargetStart = TargetRow * W;
  sharky_u32 TargetEnd   = TargetStart + W;
  for (sharky_u32 i = 0u; i < W; i++) { OutRgb[i] = 0u; OutA[i] = 0u; }

  sharky_u32 PixIdx = 0u;
  sharky_u32 Pos = 0u;
  while (Pos + 2u < S->DataSize && PixIdx < TargetEnd) {
    sharky_u32 Cnt   = S->Data[Pos++];
    sharky_u32 PalIx = S->Data[Pos++];
    sharky_u8  Alpha = S->Data[Pos++];
    sharky_u32 RunEnd = PixIdx + Cnt;
    if (RunEnd > TargetStart) {
      sharky_u32 Rgb = (PalIx < S->PalCount) ? S->Palette[PalIx] : 0u;
      sharky_u32 S0 = (PixIdx > TargetStart) ? PixIdx : TargetStart;
      sharky_u32 S1 = (RunEnd < TargetEnd)   ? RunEnd : TargetEnd;
      for (sharky_u32 k = S0; k < S1; k++) {
        OutRgb[k - TargetStart] = Rgb;
        OutA[k - TargetStart]   = Alpha;
      }
    }
    PixIdx = RunEnd;
  }
}

/* Draw a custom RLE-indexed RGBA icon sprite centered at (IcCx, IcCy) scaled to Size x Size.
 * Uses 2-row bilinear sampling (~3.2 KB stack), zero heap, zero float, razor-smooth edges. */
static inline void
SharkyDrawIconSprite (
  const SHARKY_FB          *Fb,
  const SHARKY_ICON_SPRITE *S,
  sharky_i32                IcCx,
  sharky_i32                IcCy,
  sharky_i32                Size
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || S == NULL || S->Width == 0u || S->Height == 0u || S->Width > 256u || Size <= 0) {
    return;
  }
  sharky_i32 DstX = IcCx - Size / 2;
  sharky_i32 DstY = IcCy - Size / 2;
  sharky_i32 Dy0 = (DstY < 0) ? -DstY : 0;
  sharky_i32 Dy1 = Size;
  if (DstY + Dy1 > (sharky_i32)Fb->Height) { Dy1 = (sharky_i32)Fb->Height - DstY; }
  sharky_i32 Dx0 = (DstX < 0) ? -DstX : 0;
  sharky_i32 Dx1 = Size;
  if (DstX + Dx1 > (sharky_i32)Fb->Width) { Dx1 = (sharky_i32)Fb->Width - DstX; }
  if (Dx0 >= Dx1 || Dy0 >= Dy1) { return; }

  sharky_u32 RowRgb0[256];
  sharky_u8  RowA0[256];
  sharky_u32 RowRgb1[256];
  sharky_u8  RowA1[256];
  sharky_u32 Cached0 = 0xFFFFFFFFu;
  sharky_u32 Cached1 = 0xFFFFFFFFu;
  sharky_u32 SrcW = S->Width;
  sharky_u32 SrcH = S->Height;

  for (sharky_i32 Dy = Dy0; Dy < Dy1; Dy++) {
    sharky_i64 Sy256 = ((((sharky_i64)Dy * 2 + 1) * (sharky_i64)SrcH * 128) / (sharky_i64)Size) - 128;
    if (Sy256 < 0) { Sy256 = 0; }
    sharky_u32 Sy0 = (sharky_u32)(Sy256 >> 8);
    if (Sy0 >= SrcH) { Sy0 = SrcH - 1u; }
    sharky_u32 Sy1 = (Sy0 + 1u < SrcH) ? (Sy0 + 1u) : (SrcH - 1u);
    sharky_u32 Fy = (sharky_u32)(Sy256 & 0xFF);

    if (Cached0 != Sy0) {
      SharkyDecodeSpriteRow (S, Sy0, RowRgb0, RowA0);
      Cached0 = Sy0;
    }
    if (Cached1 != Sy1) {
      if (Sy1 == Sy0) {
        for (sharky_u32 i = 0u; i < SrcW; i++) { RowRgb1[i] = RowRgb0[i]; RowA1[i] = RowA0[i]; }
      } else {
        SharkyDecodeSpriteRow (S, Sy1, RowRgb1, RowA1);
      }
      Cached1 = Sy1;
    }

    sharky_u32 *DstRow = Fb->Pixels + (sharky_usize)(DstY + Dy) * (sharky_usize)Fb->Stride + DstX;
    for (sharky_i32 Dx = Dx0; Dx < Dx1; Dx++) {
      sharky_i64 Sx256 = ((((sharky_i64)Dx * 2 + 1) * (sharky_i64)SrcW * 128) / (sharky_i64)Size) - 128;
      if (Sx256 < 0) { Sx256 = 0; }
      sharky_u32 Sx0 = (sharky_u32)(Sx256 >> 8);
      if (Sx0 >= SrcW) { Sx0 = SrcW - 1u; }
      sharky_u32 Sx1 = (Sx0 + 1u < SrcW) ? (Sx0 + 1u) : (SrcW - 1u);
      sharky_u32 Fx = (sharky_u32)(Sx256 & 0xFF);

      sharky_u32 W00 = (256u - Fx) * (256u - Fy);
      sharky_u32 W10 = Fx * (256u - Fy);
      sharky_u32 W01 = (256u - Fx) * Fy;
      sharky_u32 W11 = Fx * Fy;

      sharky_u32 A = (RowA0[Sx0] * W00 + RowA0[Sx1] * W10 + RowA1[Sx0] * W01 + RowA1[Sx1] * W11 + 32768u) >> 16;
      if (A == 0u) { continue; }
      if (A > 255u) { A = 255u; }

      sharky_u32 C00 = RowRgb0[Sx0], C10 = RowRgb0[Sx1], C01 = RowRgb1[Sx0], C11 = RowRgb1[Sx1];
      sharky_u32 R = (((C00 >> 16) & 0xFFu) * W00 + ((C10 >> 16) & 0xFFu) * W10 +
                      ((C01 >> 16) & 0xFFu) * W01 + ((C11 >> 16) & 0xFFu) * W11 + 32768u) >> 16;
      sharky_u32 G = (((C00 >> 8) & 0xFFu)  * W00 + ((C10 >> 8) & 0xFFu)  * W10 +
                      ((C01 >> 8) & 0xFFu)  * W01 + ((C11 >> 8) & 0xFFu)  * W11 + 32768u) >> 16;
      sharky_u32 B = ((C00 & 0xFFu)         * W00 + (C10 & 0xFFu)         * W10 +
                      (C01 & 0xFFu)         * W01 + (C11 & 0xFFu)         * W11 + 32768u) >> 16;
      DstRow[Dx] = SharkyBlendRgb (Fb->Format, DstRow[Dx], (R << 16) | (G << 8) | B, A);
    }
  }
}

/* Draw crisp OS icon centered at (IcCx, IcCy) using user-supplied sprites from C:\图标. */
static inline void
SharkyDrawOsIcon (
  const SHARKY_FB *Fb,
  SHARKY_ICON_KIND Kind,
  sharky_i32       IcCx,
  sharky_i32       IcCy,
  sharky_i32       Size
  )
{
  const SHARKY_ICON_SPRITE *Sprite = NULL;
  switch (Kind) {
    case SharkyIconWindows:  Sprite = &gSharkyIconWindows;  break;
    case SharkyIconMacos:    Sprite = &gSharkyIconMacos;    break;
    case SharkyIconAndroid:  Sprite = &gSharkyIconAndroid;  break;
    case SharkyIconRecovery: Sprite = &gSharkyIconRecovery; break;
    case SharkyIconFastboot: Sprite = &gSharkyIconFastboot; break;
    default:                 Sprite = NULL;                 break;
  }
  if (Sprite != NULL) {
    SharkyDrawIconSprite (Fb, Sprite, IcCx, IcCy, Size);
    return;
  }
  /* Fallback vector icon for unrecognized Linux entries */
  sharky_i32 X = IcCx - Size / 2;
  sharky_i32 Y = IcCy - Size / 2;
  sharky_i64 Rad256 = ((sharky_i64)Size * 256 * 24) / 100;
  SharkyDrawAaRoundedBox (Fb, X, Y, Size, Size, Rad256, 0x334155u);
  sharky_i32 BarH = Size / 16;
  if (BarH < 2) { BarH = 2; }
  SharkyDrawAaRoundedBox (Fb, IcCx - Size / 4, IcCy - Size / 8, Size / 4, BarH, (sharky_i64)BarH << 7, 0xE2E8F0u);
  SharkyDrawAaRoundedBox (Fb, IcCx, IcCy + Size / 10, Size / 4, BarH, (sharky_i64)BarH << 7, 0x38BDF8u);
}

/* Draw one Apple-style pure-black picker tile: rounded #1C1C1E + 1px #3A3A3C focus box,
 * centered crisp vector squircle icon, and optically centered label below. */
static inline void
SharkyDrawCard (
  const SHARKY_FB          *Fb,
  const SHARKY_MENU_LAYOUT *L,
  sharky_u32                Index,
  sharky_u32                IsSelected,
  sharky_u32                ProgressPermille
  )
{
  const SHARKY_RECT *R = &L->CardRect[Index];
  sharky_u32 BgHex = IsSelected ? SHARKY_COL_CARD_SEL_BG : SHARKY_COL_CARD_UNS_BG;
  sharky_u32 BdHex = IsSelected ? SHARKY_COL_CARD_SEL_BD : SHARKY_COL_CARD_UNS_BD;
  sharky_u32 TxHex = IsSelected ? SHARKY_COL_CARD_SEL_TX : SHARKY_COL_CARD_UNS_TX;
  sharky_u32 CanvasPx = SharkyPackHex (Fb->Format, SHARKY_COL_CANVAS);

  sharky_i64 Cx256 = ((sharky_i64)R->X * 2 + (sharky_i64)R->W) << 7;
  sharky_i64 Cy256 = ((sharky_i64)R->Y * 2 + (sharky_i64)R->H) << 7;
  sharky_i64 Hx256 = (sharky_i64)R->W << 7;
  sharky_i64 Hy256 = (sharky_i64)R->H << 7;
  sharky_i64 Rad256 = L->CardRadius256;
  sharky_i64 Bw256  = L->BorderWidth256;

  /* Optional thin bottom countdown hairline (only when caller explicitly passes > 0) */
  if (ProgressPermille > 1000u) { ProgressPermille = 1000u; }
  sharky_i32 HairInsetX = L->PillInsetX;
  sharky_i32 HairMaxW   = R->W - 2 * HairInsetX;
  if (HairMaxW < 0) { HairMaxW = 0; }
  sharky_i32 HairW = (sharky_i32)(((sharky_i64)HairMaxW * (sharky_i64)ProgressPermille + 500) / 1000);
  sharky_u32 ShowHair = (IsSelected && ProgressPermille > 0u && HairW >= L->HairlineHeight) ? 1u : 0u;
  sharky_i32 HairGapBot = SharkyScaleI32 (14, L->ScaleNum, L->ScaleDen);
  if (HairGapBot < 4) { HairGapBot = 4; }
  sharky_i32 HairY1 = R->Y + R->H - HairGapBot;
  sharky_i32 HairY0 = HairY1 - L->HairlineHeight;
  sharky_i32 HairX0 = R->X + HairInsetX;
  sharky_i64 HairCx256  = ((sharky_i64)HairX0 * 2 + (sharky_i64)HairW) << 7;
  sharky_i64 HairCy256  = ((sharky_i64)HairY0 * 2 + (sharky_i64)L->HairlineHeight) << 7;
  sharky_i64 HairHx256  = (sharky_i64)HairW << 7;
  sharky_i64 HairHy256  = (sharky_i64)L->HairlineHeight << 7;
  sharky_i64 HairRad256 = HairHy256;

  sharky_i32 Y0 = (R->Y - 2 < 0) ? 0 : (R->Y - 2);
  sharky_i32 Y1 = (R->Y + R->H + 2 > (sharky_i32)Fb->Height) ? (sharky_i32)Fb->Height : (R->Y + R->H + 2);
  sharky_i32 X0 = (R->X - 2 < 0) ? 0 : (R->X - 2);
  sharky_i32 X1 = (R->X + R->W + 2 > (sharky_i32)Fb->Width)  ? (sharky_i32)Fb->Width  : (R->X + R->W + 2);

  /* Clear card tile area cleanly to pure black (supports dirty-rect deselection) */
  if (!IsSelected) {
    SharkyFillRectSolid (Fb, X0, Y0, X1 - X0, Y1 - Y0, SHARKY_COL_CANVAS);
  } else {
    sharky_i32 RadPxCeil = (sharky_i32)((Rad256 + Bw256 + 511) >> 8);
    sharky_i32 FastY0 = R->Y + RadPxCeil;
    sharky_i32 FastY1 = R->Y + R->H - RadPxCeil;
    sharky_i32 FastX0 = R->X + RadPxCeil;
    sharky_i32 FastX1 = R->X + R->W - RadPxCeil;
    sharky_u32 BgPx = SharkyPackHex (Fb->Format, BgHex);

    for (sharky_i32 Py = Y0; Py < Y1; Py++) {
      sharky_u32 *Row = Fb->Pixels + (sharky_usize)Py * (sharky_usize)Fb->Stride;
      sharky_u32 InFastY = (Py >= FastY0 && Py < FastY1 && (!ShowHair || Py < (HairY0 - 2))) ? 1u : 0u;
      for (sharky_i32 Px = X0; Px < X1; Px++) {
        if (InFastY && Px >= FastX0 && Px < FastX1) {
          Row[Px] = BgPx;
          continue;
        }
        sharky_i64 D = SharkyRoundedRectSdf256 (Px, Py, Cx256, Cy256, Hx256, Hy256, Rad256);
        sharky_i32 OuterCov = SharkyClampCov255 (D);
        if (OuterCov == 0) {
          Row[Px] = CanvasPx;
          continue;
        }
        sharky_u32 Col = SharkyBlendRgb (Fb->Format, CanvasPx, BdHex, (sharky_u32)OuterCov);
        sharky_i32 InnerCov = SharkyClampCov255 (D + Bw256);
        if (InnerCov > 0) {
          Col = SharkyBlendRgb (Fb->Format, Col, BgHex, (sharky_u32)InnerCov);
          if (ShowHair && Py >= (HairY0 - 2) && Py < (HairY1 + 2) && Px >= (HairX0 - 2) && Px < (HairX0 + HairW + 2)) {
            sharky_i64 Hd = SharkyRoundedRectSdf256 (Px, Py, HairCx256, HairCy256, HairHx256, HairHy256, HairRad256);
            sharky_i32 HairCov = SharkyClampCov255 (Hd);
            if (HairCov > 0) {
              sharky_u32 EffCov = ((sharky_u32)HairCov * (sharky_u32)InnerCov + 127u) / 255u;
              Col = SharkyBlendRgb (Fb->Format, Col, SHARKY_COL_ACCENT, EffCov);
            }
          }
        }
        Row[Px] = Col;
      }
    }
  }

  /* Draw centered vector squircle OS icon in upper portion of card */
  sharky_i32 IconSize = (R->W * 54) / 100;
  if (IconSize < 24) { IconSize = 24; }
  sharky_i32 IconCx = R->X + R->W / 2;
  sharky_i32 IconCy = R->Y + (R->H * 39) / 100;
  SharkyDrawOsIcon (Fb, SharkyClassifyIcon (L->Labels[Index]), IconCx, IconCy, IconSize);

  /* Draw centered Inter Medium label below icon (no bottom hint text) */
  sharky_i32 MaxTextW = R->W - L->TextInsetX - L->TextRightPad;
  sharky_u32 LabelLen = 0u;
  while (L->Labels[Index][LabelLen] != '\0') { LabelLen++; }
  sharky_i32 TextW = (SharkyScaleI32 (SharkyMeasureAscii256 (L->Labels[Index], LabelLen), L->ScaleNum, L->ScaleDen) + 128) >> 8;
  if (TextW > MaxTextW) { TextW = MaxTextW; }
  sharky_i32 TextX   = R->X + (R->W - TextW) / 2;
  sharky_i32 CenterY = R->Y + (R->H * 80) / 100;
  SharkyDrawAsciiString (Fb, L->Labels[Index], TextX, CenterY, MaxTextW, L->ScaleNum, L->ScaleDen, TxHex);
}

/* Clear the ENTIRE framebuffer (including any scanline stride padding) to pure solid black (0x00000000). */
static inline void
SharkyMenuClearFramebuffer (const SHARKY_FB *Fb)
{
  if (Fb == NULL || Fb->Pixels == NULL || Fb->Height == 0u || Fb->Stride == 0u) {
    return;
  }
  sharky_usize TotalPixels = (sharky_usize)Fb->Height * (sharky_usize)Fb->Stride;
  for (sharky_usize i = 0u; i < TotalPixels; i++) {
    Fb->Pixels[i] = 0x00000000u;
  }
}

/* Render a single option card (fast zero-flicker update when switching selection). */
static inline void
SharkyMenuRenderCard (
  const SHARKY_FB          *Fb,
  const SHARKY_MENU_LAYOUT *L,
  sharky_u32                Index,
  sharky_u32                IsSelected,
  sharky_u32                ProgressPermille
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || L == NULL) {
    return;
  }
  sharky_u32 Count = L->ItemCount;
  if (Count == 0u || Count > SHARKY_MENU_MAX_ITEMS) {
    Count = SHARKY_MENU_ITEM_COUNT;
  }
  if (Index >= Count) {
    return;
  }
  SharkyDrawCard (Fb, L, Index, IsSelected ? 1u : 0u, IsSelected ? ProgressPermille : 0u);
}

/* Render ONLY the option cards (fast dirty-rect update on key press or countdown tick). */
static inline void
SharkyMenuRenderCards (
  const SHARKY_FB          *Fb,
  const SHARKY_MENU_LAYOUT *L,
  sharky_u32                Selected,
  sharky_u32                ProgressPermille
  )
{
  if (Fb == NULL || Fb->Pixels == NULL || L == NULL) {
    return;
  }
  sharky_u32 Count = L->ItemCount;
  if (Count == 0u || Count > SHARKY_MENU_MAX_ITEMS) {
    Count = SHARKY_MENU_ITEM_COUNT;
  }
  if (Selected >= Count) {
    Selected = 0u;
  }
  for (sharky_u32 i = 0u; i < Count; i++) {
    sharky_u32 IsSel = (i == Selected) ? 1u : 0u;
    SharkyDrawCard (Fb, L, i, IsSel, IsSel ? ProgressPermille : 0u);
  }
}

/* Full-screen render of Sharky Boot Menu with arbitrary dynamic ASCII OS labels (1..6 cards). */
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
  if (Fb == NULL || Fb->Pixels == NULL || Fb->Width == 0u || Fb->Height == 0u || Fb->Stride < Fb->Width) {
    return;
  }
  SHARKY_MENU_LAYOUT Local;
  SHARKY_MENU_LAYOUT *L = (OutLayout != NULL) ? OutLayout : &Local;
  SharkyComputeLayoutDynamic (Fb->Width, Fb->Height, ItemCount, Labels, L);

  /* 1. Fill 100% of screen with solid deep matte obsidian (#0B0D12) */
  SharkyFillRectSolid (Fb, 0, 0, (sharky_i32)Fb->Width, (sharky_i32)Fb->Height, SHARKY_COL_CANVAS);

  /* 2. Render crisp Inter SemiBold title: "Sharky Boot Menu" */
  SharkyDrawGlyphRun (
    Fb,
    &gSharkyGlyphTitle,
    L->TitleRect.X,
    L->TitleRect.Y,
    L->ScaleNum,
    L->ScaleDen,
    SHARKY_COL_TITLE
    );

  /* 3. Render selectable dynamic OS cards */
  SharkyMenuRenderCards (Fb, L, Selected, ProgressPermille);
}

/* Backward-compatible 2-item wrapper: "Windows" (0) and "HyperOS" (1). */
static inline void
SharkyMenuRenderFull (
  const SHARKY_FB    *Fb,
  sharky_u32          Selected,
  sharky_u32          ProgressPermille,
  SHARKY_MENU_LAYOUT *OutLayout
  )
{
  static const char *const DefaultLabels[2] = { "Windows", "HyperOS" };
  SharkyMenuRenderDynamic (Fb, 2u, DefaultLabels, Selected, ProgressPermille, OutLayout);
}

#endif /* SHARKY_BOOT_MENU_H */
