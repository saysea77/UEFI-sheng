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

#ifndef INT8_MIN
#define INT8_MIN    (-128)
#endif
#ifndef INT8_MAX
#define INT8_MAX    (127)
#endif
#ifndef UINT8_MAX
#define UINT8_MAX   (255u)
#endif
#ifndef INT16_MIN
#define INT16_MIN   (-32768)
#endif
#ifndef INT16_MAX
#define INT16_MAX   (32767)
#endif
#ifndef UINT16_MAX
#define UINT16_MAX  (65535u)
#endif
#ifndef INT32_MIN
#define INT32_MIN   (-2147483647 - 1)
#endif
#ifndef INT32_MAX
#define INT32_MAX   (2147483647)
#endif
#ifndef UINT32_MAX
#define UINT32_MAX  (0xFFFFFFFFu)
#endif
#ifndef INT64_MIN
#define INT64_MIN   (-9223372036854775807LL - 1)
#endif
#ifndef INT64_MAX
#define INT64_MAX   (9223372036854775807LL)
#endif
#ifndef UINT64_MAX
#define UINT64_MAX  (0xFFFFFFFFFFFFFFFFULL)
#endif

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
