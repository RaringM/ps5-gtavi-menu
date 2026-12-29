// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Reads of game memory at an address found at run time. A wrong address would crash the game, so
// each is checked first.

#include "menu/core/worker_internal.h"

// --- A pointer is read only when it is inside the user range, an object pointer only when it is
// also 8-aligned. ---

// size bytes from p lie inside the user range (no wrap).
GTAVI_SHARED int gtavi_rd_range(uint64_t p, uint64_t size) {
  return p >= 0x10000u && p + size > p && p + size <= 0x0000800000000000ull;
}

// An object pointer a read may dereference: in range and 8-aligned.
GTAVI_SHARED int gtavi_rd_ptr(uint64_t p, uint64_t size) {
  return gtavi_rd_range(p, size) && (p & 7u) == 0;
}

GTAVI_SHARED uint64_t gtavi_rd64(uint64_t p) {
  return *(const volatile uint64_t*)(uintptr_t)p;
}

GTAVI_SHARED uint32_t gtavi_rd32(uint64_t p) {
  return *(const volatile uint32_t*)(uintptr_t)p;
}

GTAVI_SHARED uint32_t gtavi_rd16(uint64_t p) {
  return *(const volatile uint16_t*)(uintptr_t)p;
}

GTAVI_SHARED uint32_t gtavi_rd8(uint64_t p) {
  return *(const volatile uint8_t*)(uintptr_t)p;
}

// A load with its test: 0, and nothing read, when p is outside the user range or not aligned for
// what is read.
GTAVI_SHARED int gtavi_rd8_at(uint64_t p, uint32_t* v) {
  if (!gtavi_rd_range(p, 1)) {
    return 0;
  }
  *v = gtavi_rd8(p);
  return 1;
}

GTAVI_SHARED int gtavi_rd16_at(uint64_t p, uint32_t* v) {
  if (!gtavi_rd_range(p, 2) || (p & 1u)) {
    return 0;
  }
  *v = gtavi_rd16(p);
  return 1;
}

GTAVI_SHARED int gtavi_rd32_at(uint64_t p, uint32_t* v) {
  if (!gtavi_rd_range(p, 4) || (p & 3u)) {
    return 0;
  }
  *v = gtavi_rd32(p);
  return 1;
}

GTAVI_SHARED int gtavi_rd64_at(uint64_t p, uint64_t* v) {
  if (!gtavi_rd_ptr(p, 8)) {
    return 0;
  }
  *v = gtavi_rd64(p);
  return 1;
}
