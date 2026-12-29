// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// What the injected menu uses of the console, in one header. The menu calls nothing by name: the
// rest of what is the platform's reaches it through fields the loader fills in the worker memory
// (the counter's rate in ui_tsc_per_ms, the system keyboard's functions in sk_fn[], the pad data's
// offsets in the pad hook's context). A second platform supplies this header's definitions,
// selects its own pad header below and fills those fields.

#include "platform/ps5/pad.h"

#include <stdint.h>

// The calling thread's control block (the %fs:0 self-pointer of the x86-64 FreeBSD ABI). The game
// keeps its per-thread state at fixed negative offsets from it; the offsets are the target's.
static inline uint64_t gtavi_thread_base(void) {
  uint64_t base;
  __asm__ volatile("movq %%fs:0, %0" : "=r"(base));
  return base;
}

// The CPU's time-stamp counter. The console allows RDTSCP in user mode (the game itself executes
// it), so reading it from a hook is allowed.
static inline uint64_t gtavi_tsc(void) {
  uint32_t lo, hi, aux;
  __asm__ volatile("rdtscp" : "=a"(lo), "=d"(hi), "=c"(aux));
  (void)aux;
  return ((uint64_t)hi << 32) | lo;
}

// The counter's rate: 1,590 cycles per microsecond, measured on a console from the perf
// calibration pair (TSC against the game timer at time scale 1). Fixed, not live-calibrated: the
// pair follows the time scale and the pause, so it cannot be used while either is in effect. The
// loader puts it in ui_tsc_per_ms.
#define GTAVI_UI_TSC_PER_MS 1590000ull
