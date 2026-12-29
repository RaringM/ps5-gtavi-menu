// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// Where the menu's working state lives. gtavi_worker_mem, the frame gate and the input slot sit at
// a fixed, page-aligned offset at the top of the region the loader mapped, never in game data. (The
// address 0x0e020000 is no free space, even when it reads as zero: it lies inside a game vertex
// array.)
//
//   region_base                                          region_base + region_size
//   | code part | relocated data (grows up) ...  free  | mem | gate | input | pad |
//                                                       ^ region_base + GTAVI_MEM_HOME_OFF(size)
//
// For a given build the offset is constant, so tools find the block from the region's base, which
// the loader's log line LAYOUT and its arm record both name. The relocated data must end at or
// below the block, or the loader refuses before it writes to the region.

#include "worker_core.h"

#include <stddef.h>

#define GTAVI_MEM_HOME_ALIGN 0x4000u  // one PS5 page (GTAVI_ARM_MMAP_PAGE_SIZE)
// The gate (8 B, the thunk uses the low 4) follows the block, then the input slot (4 B + 4 pad).
#define GTAVI_MEM_HOME_GATE_OFF ((sizeof(gtavi_worker_mem) + 7u) & ~(size_t)7u)
#define GTAVI_MEM_HOME_INPUT_OFF (GTAVI_MEM_HOME_GATE_OFF + 8u)
#define GTAVI_MEM_HOME_USED (GTAVI_MEM_HOME_INPUT_OFF + 8u)
// The span the block reserves at the top of the region, rounded up to whole pages.
#define GTAVI_MEM_HOME_SPAN \
  ((GTAVI_MEM_HOME_USED + (GTAVI_MEM_HOME_ALIGN - 1u)) & ~(size_t)(GTAVI_MEM_HOME_ALIGN - 1u))
// Offset of gtavi_worker_mem from the region base.
#define GTAVI_MEM_HOME_OFF(region_size) ((size_t)(region_size) - GTAVI_MEM_HOME_SPAN)
