// SPDX-License-Identifier: MIT
// SharkyJpegDec.h — Minimal, self-contained, zero-float, zero-malloc Baseline JPEG decoder
// (SOF0, 8-bit 1/3 components, 4:4:4 / 4:2:2 / 4:2:0, integer LLM IDCT) for UEFI GOP boot menu.
#ifndef SHARKY_JPEG_DEC_H
#define SHARKY_JPEG_DEC_H

#ifndef SHARKY_TYPES_DEFINED
#define SHARKY_TYPES_DEFINED
#if defined(SHARKY_UEFI_TYPES)
typedef UINT8   sharky_u8;
typedef UINT16  sharky_u16;
typedef UINT32  sharky_u32;
typedef UINT64  sharky_u64;
typedef INT16   sharky_i16;
typedef INT32   sharky_i32;
typedef INT64   sharky_i64;
typedef UINTN   sharky_usize;
#else
#include <stdint.h>
#include <stddef.h>
typedef uint8_t  sharky_u8;
typedef uint16_t sharky_u16;
typedef uint32_t sharky_u32;
typedef uint64_t sharky_u64;
typedef int16_t  sharky_i16;
typedef int32_t  sharky_i32;
typedef int64_t  sharky_i64;
typedef size_t   sharky_usize;
#endif
#endif

typedef struct {
  sharky_u8  Bits[16];
  sharky_u8  Vals[256];
  sharky_u16 MaxCode[17];
  sharky_i32 ValOffset[17];
  sharky_u8  FastSym[256];
  sharky_u8  FastLen[256];
} SHARKY_JPG_HUFF;

typedef struct {
  sharky_u8  Id;
  sharky_u8  H;
  sharky_u8  V;
  sharky_u8  QIdx;
  sharky_u8  DcIdx;
  sharky_u8  AcIdx;
  sharky_i32 DcPred;
} SHARKY_JPG_COMP;

typedef struct {
  const sharky_u8 *Data;
  sharky_usize     Size;
  sharky_usize     Pos;
  sharky_u32       BitBuf;
  sharky_i32       BitCnt;
  sharky_u32       Width;
  sharky_u32       Height;
  sharky_u8        NumComp;
  sharky_u8        MaxH;
  sharky_u8        MaxV;
  sharky_u16       RestartInterval;
  sharky_u16       QTab[4][64];
  SHARKY_JPG_HUFF  HuffDc[4];
  SHARKY_JPG_HUFF  HuffAc[4];
  SHARKY_JPG_COMP  Comp[3];
  sharky_i32       Error;
} SHARKY_JPG_DEC;

static const sharky_u8 gSharkyJpgZigZag[64] = {
   0,  1,  8, 16,  9,  2,  3, 10,
  17, 24, 32, 25, 18, 11,  4,  5,
  12, 19, 26, 33, 40, 48, 41, 34,
  27, 20, 13,  6,  7, 14, 21, 28,
  35, 42, 49, 56, 57, 50, 43, 36,
  29, 22, 15, 23, 30, 37, 44, 51,
  58, 59, 52, 45, 38, 31, 39, 46,
  53, 60, 61, 54, 47, 55, 62, 63
};

static inline sharky_u16
SharkyJpgBe16 (const sharky_u8 *P)
{
  return (sharky_u16)(((sharky_u16)P[0] << 8) | (sharky_u16)P[1]);
}

static inline sharky_u8
SharkyJpgClamp8 (sharky_i32 V)
{
  if (V < 0)   { return 0u; }
  if (V > 255) { return 255u; }
  return (sharky_u8)V;
}

static inline void
SharkyJpgBuildHuff (SHARKY_JPG_HUFF *H)
{
  for (sharky_u32 i = 0u; i < 256u; i++) {
    H->FastLen[i] = 0u;
    H->FastSym[i] = 0u;
  }
  sharky_u32 Code = 0u;
  sharky_i32 K = 0;
  for (sharky_u32 Len = 1u; Len <= 16u; Len++) {
    sharky_u32 Cnt = H->Bits[Len - 1u];
    H->ValOffset[Len] = K - (sharky_i32)Code;
    for (sharky_u32 j = 0u; j < Cnt; j++) {
      if (Len <= 8u) {
        sharky_u32 Shift = 8u - Len;
        sharky_u32 Base = Code << Shift;
        sharky_u32 Rep  = 1u << Shift;
        sharky_u8  Sym  = H->Vals[K];
        for (sharky_u32 r = 0u; r < Rep; r++) {
          H->FastSym[Base + r] = Sym;
          H->FastLen[Base + r] = (sharky_u8)Len;
        }
      }
      Code++;
      K++;
    }
    H->MaxCode[Len] = (sharky_u16)Code;
    Code <<= 1;
  }
}

static inline void
SharkyJpgFillBits (SHARKY_JPG_DEC *D)
{
  while (D->BitCnt <= 24) {
    if (D->Pos >= D->Size) {
      D->BitBuf <<= 8;
      D->BitCnt += 8;
      continue;
    }
    sharky_u8 B = D->Data[D->Pos++];
    if (B == 0xFFu) {
      if (D->Pos < D->Size) {
        sharky_u8 N = D->Data[D->Pos];
        if (N == 0x00u) {
          D->Pos++;
        } else {
          /* Hit marker (e.g. RSTn or EOI): back up and stuff zeros */
          D->Pos--;
          B = 0u;
        }
      }
    }
    D->BitBuf = (D->BitBuf << 8) | (sharky_u32)B;
    D->BitCnt += 8;
  }
}

static inline sharky_u32
SharkyJpgGetBits (SHARKY_JPG_DEC *D, sharky_i32 N)
{
  if (N <= 0) { return 0u; }
  if (D->BitCnt < N) {
    SharkyJpgFillBits (D);
  }
  D->BitCnt -= N;
  return (D->BitBuf >> (sharky_u32)D->BitCnt) & ((1u << (sharky_u32)N) - 1u);
}

static inline sharky_i32
SharkyJpgExtend (sharky_u32 V, sharky_i32 N)
{
  if (N <= 0) { return 0; }
  sharky_u32 Half = 1u << (sharky_u32)(N - 1);
  if (V < Half) {
    return (sharky_i32)V - (sharky_i32)((1u << (sharky_u32)N) - 1u);
  }
  return (sharky_i32)V;
}

static inline sharky_u8
SharkyJpgDecodeHuff (SHARKY_JPG_DEC *D, const SHARKY_JPG_HUFF *H)
{
  if (D->BitCnt < 16) {
    SharkyJpgFillBits (D);
  }
  sharky_u32 Top8 = (D->BitBuf >> (sharky_u32)(D->BitCnt - 8)) & 0xFFu;
  sharky_u8 Flen = H->FastLen[Top8];
  if (Flen != 0u) {
    D->BitCnt -= (sharky_i32)Flen;
    return H->FastSym[Top8];
  }
  sharky_u32 Code = 0u;
  for (sharky_u32 Len = 1u; Len <= 16u; Len++) {
    Code = (Code << 1) | SharkyJpgGetBits (D, 1);
    if (Code < (sharky_u32)H->MaxCode[Len]) {
      sharky_i32 Idx = (sharky_i32)Code + H->ValOffset[Len];
      if (Idx >= 0 && Idx < 256) {
        return H->Vals[Idx];
      }
      D->Error = 1;
      return 0u;
    }
  }
  D->Error = 1;
  return 0u;
}

/* Integer 1D/2D 8x8 IDCT (classic Loeffler-Ligtenberg-Moschytz / stbi fixed-point 12-bit). */
#define SHARKY_F2F(x)  ((sharky_i32)(x))
static inline void
SharkyJpgIdct8x8 (const sharky_i16 Coeff[64], sharky_u8 Out[64])
{
  sharky_i32 Tmp[64];
  /* Columns */
  for (sharky_i32 i = 0; i < 8; i++) {
    if (Coeff[i + 8] == 0 && Coeff[i + 16] == 0 && Coeff[i + 24] == 0 &&
        Coeff[i + 32] == 0 && Coeff[i + 40] == 0 && Coeff[i + 48] == 0 && Coeff[i + 56] == 0) {
      sharky_i32 Dc = (sharky_i32)Coeff[i] << 2;
      Tmp[i +  0] = Dc; Tmp[i +  8] = Dc; Tmp[i + 16] = Dc; Tmp[i + 24] = Dc;
      Tmp[i + 32] = Dc; Tmp[i + 40] = Dc; Tmp[i + 48] = Dc; Tmp[i + 56] = Dc;
      continue;
    }
    sharky_i32 s0 = Coeff[i +  0], s1 = Coeff[i +  8], s2 = Coeff[i + 16], s3 = Coeff[i + 24];
    sharky_i32 s4 = Coeff[i + 32], s5 = Coeff[i + 40], s6 = Coeff[i + 48], s7 = Coeff[i + 56];

    sharky_i32 p2 = s2, p3 = s6;
    sharky_i32 p1 = (p2 + p3) * 2217;        /* 0.5411961 * 4096 */
    sharky_i32 t2 = p1 + p3 * (-7567);       /* -1.847759065 * 4096 */
    sharky_i32 t3 = p1 + p2 * 3135;          /* 0.765366865 * 4096 */
    p2 = s0; p3 = s4;
    sharky_i32 t0 = (p2 + p3) << 12;
    sharky_i32 t1 = (p2 - p3) << 12;
    sharky_i32 x0 = t0 + t3 + 512;
    sharky_i32 x3 = t0 - t3 + 512;
    sharky_i32 x1 = t1 + t2 + 512;
    sharky_i32 x2 = t1 - t2 + 512;

    t0 = s7; t1 = s5; t2 = s3; t3 = s1;
    p3 = t0 + t2;
    sharky_i32 p4 = t1 + t3;
    p1 = t0 + t3;
    p2 = t1 + t2;
    sharky_i32 p5 = (p3 + p4) * 4816;        /* 1.175875602 * 4096 */
    t0 = t0 * 1223;                          /* 0.298631336 * 4096 */
    t1 = t1 * 8410;                          /* 2.053119869 * 4096 */
    t2 = t2 * 12586;                         /* 3.072711026 * 4096 */
    t3 = t3 * 6149;                          /* 1.501321110 * 4096 */
    p1 = p5 + p1 * (-3685);                  /* -0.899976223 * 4096 */
    p2 = p5 + p2 * (-10497);                 /* -2.562915447 * 4096 */
    p3 = p3 * (-8034);                       /* -1.961570560 * 4096 */
    p4 = p4 * (-1597);                       /* -0.390180644 * 4096 */
    t3 += p1 + p4;
    t2 += p2 + p3;
    t1 += p2 + p4;
    t0 += p1 + p3;

    Tmp[i +  0] = (x0 + t3) >> 10;
    Tmp[i + 56] = (x0 - t3) >> 10;
    Tmp[i +  8] = (x1 + t2) >> 10;
    Tmp[i + 48] = (x1 - t2) >> 10;
    Tmp[i + 16] = (x2 + t1) >> 10;
    Tmp[i + 40] = (x2 - t1) >> 10;
    Tmp[i + 24] = (x3 + t0) >> 10;
    Tmp[i + 32] = (x3 - t0) >> 10;
  }
  /* Rows */
  for (sharky_i32 r = 0; r < 8; r++) {
    sharky_i32 *R = &Tmp[r * 8];
    sharky_u8  *O = &Out[r * 8];
    sharky_i32 p2 = R[2], p3 = R[6];
    sharky_i32 p1 = (p2 + p3) * 2217;
    sharky_i32 t2 = p1 + p3 * (-7567);
    sharky_i32 t3 = p1 + p2 * 3135;
    sharky_i32 t0 = (R[0] + R[4]) << 12;
    sharky_i32 t1 = (R[0] - R[4]) << 12;
    sharky_i32 x0 = t0 + t3 + 65536 + (128 << 17);
    sharky_i32 x3 = t0 - t3 + 65536 + (128 << 17);
    sharky_i32 x1 = t1 + t2 + 65536 + (128 << 17);
    sharky_i32 x2 = t1 - t2 + 65536 + (128 << 17);

    t0 = R[7]; t1 = R[5]; t2 = R[3]; t3 = R[1];
    p3 = t0 + t2;
    sharky_i32 p4 = t1 + t3;
    p1 = t0 + t3;
    p2 = t1 + t2;
    sharky_i32 p5 = (p3 + p4) * 4816;
    t0 = t0 * 1223;
    t1 = t1 * 8410;
    t2 = t2 * 12586;
    t3 = t3 * 6149;
    p1 = p5 + p1 * (-3685);
    p2 = p5 + p2 * (-10497);
    p3 = p3 * (-8034);
    p4 = p4 * (-1597);
    t3 += p1 + p4;
    t2 += p2 + p3;
    t1 += p2 + p4;
    t0 += p1 + p3;

    O[0] = SharkyJpgClamp8 ((x0 + t3) >> 17);
    O[7] = SharkyJpgClamp8 ((x0 - t3) >> 17);
    O[1] = SharkyJpgClamp8 ((x1 + t2) >> 17);
    O[6] = SharkyJpgClamp8 ((x1 - t2) >> 17);
    O[2] = SharkyJpgClamp8 ((x2 + t1) >> 17);
    O[5] = SharkyJpgClamp8 ((x2 - t1) >> 17);
    O[3] = SharkyJpgClamp8 ((x3 + t0) >> 17);
    O[4] = SharkyJpgClamp8 ((x3 - t0) >> 17);
  }
}

static inline void
SharkyJpgDecodeBlock (
  SHARKY_JPG_DEC *D,
  SHARKY_JPG_COMP *C,
  sharky_u8 Out[64]
  )
{
  sharky_i16 Coeff[64];
  for (sharky_u32 i = 0u; i < 64u; i++) { Coeff[i] = 0; }

  const sharky_u16 *Q = D->QTab[C->QIdx & 3u];
  sharky_u8 T = SharkyJpgDecodeHuff (D, &D->HuffDc[C->DcIdx & 3u]);
  sharky_i32 Diff = 0;
  if (T > 0u) {
    sharky_u32 Bits = SharkyJpgGetBits (D, (sharky_i32)T);
    Diff = SharkyJpgExtend (Bits, (sharky_i32)T);
  }
  C->DcPred += Diff;
  Coeff[0] = (sharky_i16)(C->DcPred * (sharky_i32)Q[0]);

  sharky_u32 K = 1u;
  const SHARKY_JPG_HUFF *AcH = &D->HuffAc[C->AcIdx & 3u];
  while (K < 64u && !D->Error) {
    sharky_u8 Rs = SharkyJpgDecodeHuff (D, AcH);
    if (Rs == 0x00u) { break; }
    if (Rs == 0xF0u) { K += 16u; continue; }
    sharky_u32 Run = (sharky_u32)(Rs >> 4);
    sharky_i32 Sz  = (sharky_i32)(Rs & 0x0Fu);
    K += Run;
    if (K >= 64u) { break; }
    sharky_u32 Bits = SharkyJpgGetBits (D, Sz);
    sharky_i32 Val  = SharkyJpgExtend (Bits, Sz);
    Coeff[gSharkyJpgZigZag[K]] = (sharky_i16)(Val * (sharky_i32)Q[K]);
    K++;
  }
  SharkyJpgIdct8x8 (Coeff, Out);
}

/* Decode Baseline JPEG directly into 24-bit packed RGB buffer (OutRgb must hold OutW*OutH*3 bytes).
 * Returns 1 on success, 0 on failure. */
static inline sharky_u32
SharkyJpegDecodeRgb24 (
  const sharky_u8 *JpegData,
  sharky_usize     JpegSize,
  sharky_u8       *OutRgb,
  sharky_u32       ExpectedW,
  sharky_u32       ExpectedH
  )
{
  if (JpegData == NULL || JpegSize < 4u || OutRgb == NULL) { return 0u; }
  if (JpegData[0] != 0xFFu || JpegData[1] != 0xD8u) { return 0u; }

  SHARKY_JPG_DEC D;
  {
    sharky_u8 *Zp = (sharky_u8 *)&D;
    for (sharky_usize i = 0u; i < sizeof (D); i++) { Zp[i] = 0u; }
  }
  D.Data = JpegData;
  D.Size = JpegSize;
  D.Pos  = 2u;

  sharky_u32 FoundSos = 0u;
  while (D.Pos + 2u <= D.Size && !FoundSos) {
    while (D.Pos < D.Size && D.Data[D.Pos] != 0xFFu) { D.Pos++; }
    while (D.Pos < D.Size && D.Data[D.Pos] == 0xFFu) { D.Pos++; }
    if (D.Pos >= D.Size) { return 0u; }
    sharky_u8 Marker = D.Data[D.Pos++];
    if (Marker == 0xD9u) { return 0u; }
    if (Marker == 0x01u || (Marker >= 0xD0u && Marker <= 0xD7u)) { continue; }
    if (D.Pos + 2u > D.Size) { return 0u; }
    sharky_u16 SegLen = SharkyJpgBe16 (D.Data + D.Pos);
    if (SegLen < 2u || D.Pos + SegLen > D.Size) { return 0u; }
    const sharky_u8 *P = D.Data + D.Pos + 2u;
    sharky_u32 Plen = (sharky_u32)SegLen - 2u;
    D.Pos += SegLen;

    if (Marker == 0xDBu) { /* DQT */
      sharky_u32 Off = 0u;
      while (Off < Plen) {
        sharky_u8 Info = P[Off++];
        sharky_u8 Prec = Info >> 4;
        sharky_u8 Idx  = Info & 0x0Fu;
        if (Idx >= 4u) { return 0u; }
        for (sharky_u32 k = 0u; k < 64u; k++) {
          if (Prec == 0u) {
            if (Off >= Plen) { return 0u; }
            D.QTab[Idx][k] = P[Off++];
          } else {
            if (Off + 2u > Plen) { return 0u; }
            D.QTab[Idx][k] = SharkyJpgBe16 (P + Off);
            Off += 2u;
          }
        }
      }
    } else if (Marker == 0xC0u) { /* SOF0 Baseline */
      if (Plen < 6u || P[0] != 8u) { return 0u; }
      D.Height  = SharkyJpgBe16 (P + 1u);
      D.Width   = SharkyJpgBe16 (P + 3u);
      D.NumComp = P[5u];
      if ((D.NumComp != 1u && D.NumComp != 3u) || Plen < 6u + (sharky_u32)D.NumComp * 3u) { return 0u; }
      if (D.Width != ExpectedW || D.Height != ExpectedH) { return 0u; }
      D.MaxH = 1u; D.MaxV = 1u;
      for (sharky_u32 c = 0u; c < D.NumComp; c++) {
        D.Comp[c].Id   = P[6u + c * 3u];
        D.Comp[c].H    = P[7u + c * 3u] >> 4;
        D.Comp[c].V    = P[7u + c * 3u] & 0x0Fu;
        D.Comp[c].QIdx = P[8u + c * 3u];
        if (D.Comp[c].H == 0u || D.Comp[c].H > 2u || D.Comp[c].V == 0u || D.Comp[c].V > 2u) { return 0u; }
        if (D.Comp[c].H > D.MaxH) { D.MaxH = D.Comp[c].H; }
        if (D.Comp[c].V > D.MaxV) { D.MaxV = D.Comp[c].V; }
      }
    } else if (Marker == 0xC4u) { /* DHT */
      sharky_u32 Off = 0u;
      while (Off < Plen) {
        if (Off + 17u > Plen) { return 0u; }
        sharky_u8 Info = P[Off++];
        sharky_u8 Cls  = Info >> 4;
        sharky_u8 Idx  = Info & 0x0Fu;
        if (Idx >= 4u) { return 0u; }
        SHARKY_JPG_HUFF *H = (Cls == 0u) ? &D.HuffDc[Idx] : &D.HuffAc[Idx];
        sharky_u32 Total = 0u;
        for (sharky_u32 k = 0u; k < 16u; k++) {
          H->Bits[k] = P[Off++];
          Total += H->Bits[k];
        }
        if (Total > 256u || Off + Total > Plen) { return 0u; }
        for (sharky_u32 k = 0u; k < Total; k++) {
          H->Vals[k] = P[Off++];
        }
        SharkyJpgBuildHuff (H);
      }
    } else if (Marker == 0xDDu) { /* DRI */
      if (Plen >= 2u) { D.RestartInterval = SharkyJpgBe16 (P); }
    } else if (Marker == 0xDAu) { /* SOS */
      if (Plen < 1u) { return 0u; }
      sharky_u8 Ns = P[0];
      if (Ns != D.NumComp || Plen < 1u + (sharky_u32)Ns * 2u) { return 0u; }
      for (sharky_u32 i = 0u; i < Ns; i++) {
        sharky_u8 Cs = P[1u + i * 2u];
        sharky_u8 TdTa = P[2u + i * 2u];
        for (sharky_u32 c = 0u; c < D.NumComp; c++) {
          if (D.Comp[c].Id == Cs) {
            D.Comp[c].DcIdx = TdTa >> 4;
            D.Comp[c].AcIdx = TdTa & 0x0Fu;
          }
        }
      }
      FoundSos = 1u;
    }
  }

  if (!FoundSos || D.Width == 0u || D.Height == 0u) { return 0u; }

  sharky_u32 McuW = (sharky_u32)D.MaxH * 8u;
  sharky_u32 McuH = (sharky_u32)D.MaxV * 8u;
  sharky_u32 McuCols = (D.Width  + McuW - 1u) / McuW;
  sharky_u32 McuRows = (D.Height + McuH - 1u) / McuH;
  sharky_u32 McuLeft = D.RestartInterval;

  sharky_u8 YBlk[4][64];
  sharky_u8 CbBlk[64];
  sharky_u8 CrBlk[64];

  for (sharky_u32 My = 0u; My < McuRows; My++) {
    for (sharky_u32 Mx = 0u; Mx < McuCols; Mx++) {
      if (D.RestartInterval > 0u && McuLeft == 0u) {
        D.BitCnt = 0;
        D.BitBuf = 0u;
        while (D.Pos + 1u < D.Size && D.Data[D.Pos] != 0xFFu) { D.Pos++; }
        if (D.Pos + 1u < D.Size && D.Data[D.Pos] == 0xFFu &&
            D.Data[D.Pos + 1u] >= 0xD0u && D.Data[D.Pos + 1u] <= 0xD7u) {
          D.Pos += 2u;
        }
        D.Comp[0].DcPred = 0;
        D.Comp[1].DcPred = 0;
        D.Comp[2].DcPred = 0;
        McuLeft = D.RestartInterval;
      }

      sharky_u32 YCount = (sharky_u32)D.Comp[0].H * (sharky_u32)D.Comp[0].V;
      for (sharky_u32 b = 0u; b < YCount; b++) {
        SharkyJpgDecodeBlock (&D, &D.Comp[0], YBlk[b]);
      }
      if (D.NumComp == 3u) {
        SharkyJpgDecodeBlock (&D, &D.Comp[1], CbBlk);
        SharkyJpgDecodeBlock (&D, &D.Comp[2], CrBlk);
      }
      if (D.Error) { return 0u; }

      sharky_u32 BaseX = Mx * McuW;
      sharky_u32 BaseY = My * McuH;
      sharky_u32 HShift = (D.MaxH == 2u && D.Comp[1].H == 1u) ? 1u : 0u;
      sharky_u32 VShift = (D.MaxV == 2u && D.Comp[1].V == 1u) ? 1u : 0u;

      for (sharky_u32 Py = 0u; Py < McuH; Py++) {
        sharky_u32 ImgY = BaseY + Py;
        if (ImgY >= D.Height) { break; }
        sharky_u8 *DstRow = OutRgb + ((sharky_usize)ImgY * (sharky_usize)D.Width + (sharky_usize)BaseX) * 3u;
        sharky_u32 By = Py >> 3;
        sharky_u32 Iy = Py & 7u;
        sharky_u32 Cy = Py >> VShift;
        for (sharky_u32 Px = 0u; Px < McuW; Px++) {
          sharky_u32 ImgX = BaseX + Px;
          if (ImgX >= D.Width) { break; }
          sharky_u32 Bx = Px >> 3;
          sharky_u32 Ix = Px & 7u;
          sharky_u32 BIdx = By * (sharky_u32)D.Comp[0].H + Bx;
          sharky_i32 Yv = (sharky_i32)YBlk[BIdx][Iy * 8u + Ix];
          if (D.NumComp == 1u) {
            DstRow[Px * 3u + 0u] = (sharky_u8)Yv;
            DstRow[Px * 3u + 1u] = (sharky_u8)Yv;
            DstRow[Px * 3u + 2u] = (sharky_u8)Yv;
          } else {
            sharky_u32 Cx = Px >> HShift;
            sharky_i32 Cb = (sharky_i32)CbBlk[Cy * 8u + Cx] - 128;
            sharky_i32 Cr = (sharky_i32)CrBlk[Cy * 8u + Cx] - 128;
            sharky_i32 R = Yv + ((359 * Cr + 128) >> 8);
            sharky_i32 G = Yv - ((88 * Cb + 183 * Cr + 128) >> 8);
            sharky_i32 B = Yv + ((454 * Cb + 128) >> 8);
            DstRow[Px * 3u + 0u] = SharkyJpgClamp8 (R);
            DstRow[Px * 3u + 1u] = SharkyJpgClamp8 (G);
            DstRow[Px * 3u + 2u] = SharkyJpgClamp8 (B);
          }
        }
      }
      if (D.RestartInterval > 0u) { McuLeft--; }
    }
  }
  return 1u;
}

#endif /* SHARKY_JPEG_DEC_H */
