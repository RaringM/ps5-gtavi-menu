// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "platform/worker_platform.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Frame-cost telemetry in cycles of the counter (gtavi_tsc). Read-only: nothing here changes
// behaviour.

typedef struct {
  uint64_t last;   // cycles of the latest timed call
  uint64_t max;    // most cycles in one call since arm
  uint64_t sum;    // total cycles (mean = sum / count)
  uint32_t count;  // timed calls
  uint32_t over;   // calls above GTAVI_PERF_SLOW_CYCLES
} gtavi_perf;

// About 1 ms at the counter's measured rate (1.59 GHz): a call above this is worth a
// look (a frame is 16.7-33 ms).
#define GTAVI_PERF_SLOW_CYCLES 1600000ull

static inline void gtavi_perf_add(gtavi_perf* p, uint64_t t0, uint64_t t1) {
  const uint64_t c = t1 >= t0 ? t1 - t0 : 0;  // a migrated thread may see a lower count: drop it
  p->last = c;
  p->max = c > p->max ? c : p->max;
  p->sum += c;
  p->count++;
  p->over += c > GTAVI_PERF_SLOW_CYCLES;
}

#ifdef __cplusplus
}
#endif
