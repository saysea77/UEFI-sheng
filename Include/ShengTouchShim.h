// SPDX-License-Identifier: MIT
// Minimal C99 stdint/stddef/string shim for compiling QcomGeniSpi + ShengNovatekTouch inside EDK2 UEFI.
#ifndef SHENG_TOUCH_SHIM_H
#define SHENG_TOUCH_SHIM_H

#if defined(SHARKY_UEFI_TYPES)
#include <Uefi.h>
#include <Library/BaseMemoryLib.h>

typedef UINT8   uint8_t;
typedef UINT16  uint16_t;
typedef UINT32  uint32_t;
typedef UINT64  uint64_t;
typedef INT8    int8_t;
typedef INT16   int16_t;
typedef INT32   int32_t;
typedef INT64   int64_t;
typedef UINTN   size_t;
typedef UINTN   uintptr_t;

static inline void *sheng_touch_memcpy (void *Dst, const void *Src, size_t Len) {
  if (Len > 0) { CopyMem (Dst, Src, Len); }
  return Dst;
}
static inline void *sheng_touch_memset (void *Dst, int Val, size_t Len) {
  if (Len > 0) { SetMem (Dst, Len, (UINT8)Val); }
  return Dst;
}
static inline int sheng_touch_memcmp (const void *A, const void *B, size_t Len) {
  return (Len > 0) ? (int)CompareMem (A, B, Len) : 0;
}

#ifndef memcpy
#define memcpy sheng_touch_memcpy
#endif
#ifndef memset
#define memset sheng_touch_memset
#endif
#ifndef memcmp
#define memcmp sheng_touch_memcmp
#endif

#else
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#endif

#endif /* SHENG_TOUCH_SHIM_H */
