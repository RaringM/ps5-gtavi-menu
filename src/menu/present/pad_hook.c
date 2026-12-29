// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Runs at every read of the controller by the game (pad_hook.h).

#include "pad_hook.h"

#include "platform/worker_platform.h"

// Filled by the arming loader (it resolves this global's relocated address and writes config).
gtavi_pad_hook_ctx gtavi_pad_hook_ctx_g;

typedef int (*gtavi_scepad_read_fn)(int handle, void* data);

int gtavi_pad_hook(int handle, void* data) {
  gtavi_pad_hook_ctx* c = &gtavi_pad_hook_ctx_g;
  gtavi_scepad_read_fn orig = (gtavi_scepad_read_fn)(uintptr_t)c->orig;
  const int ret = orig ? orig(handle, data) : -1;
  if (ret < 0 || !data) {
    if (handle == c->circle_handle) {
      c->circle_kept = 0;  // the pad is lost: what it reports next is a new press
    }
    return ret;  // nothing read (or no buffer): do not touch it
  }

  uint32_t* btn = (uint32_t*)((uint8_t*)data + c->buttons_off);
  const uint32_t phys = *btn;
  if (c->published) {
    *c->published = phys;  // pre-filter: the worker sees the real buttons
  }
  int open = ((c->open_flag && *c->open_flag) || (c->wheel_flag && *c->wheel_flag)) ? 1 : 0;
  int stalled = 0;  // the worker is not ticking (paused): nothing it owns should eat input
  if (c->heartbeat && c->stall_reads) {
    const uint32_t beat = *c->heartbeat;
    if (beat == c->last_beat) {
      if (c->same_beat_reads < c->stall_reads) {
        c->same_beat_reads++;
      }
    } else {
      c->last_beat = beat;
      c->same_beat_reads = 0;
    }
    stalled = c->same_beat_reads >= c->stall_reads;
    if (open && stalled) {
      open = 0;  // paused (worker not ticking): nothing consumes menu input, let the game have it
      c->stalls++;
    }
  }
  uint8_t* const stick = (uint8_t*)data + c->analog_off;
  uint8_t* const trig = (uint8_t*)data + c->triggers_off;
  if (c->published_analog) {
    *c->published_analog = (uint32_t)stick[0] | ((uint32_t)stick[1] << 8) |
                           ((uint32_t)trig[0] << 16) | ((uint32_t)trig[1] << 24);
  }
  if (c->published_raw && c->published_raw_seq && c->raw_len) {
    // Byte by byte through volatile pointers: the freestanding blob has no memcpy.
    volatile uint32_t* const seq = (volatile uint32_t*)c->published_raw_seq;
    volatile const uint8_t* const src = (volatile const uint8_t*)data + c->raw_off;
    volatile uint8_t* const dst = (volatile uint8_t*)c->published_raw;
    *seq = *seq + 1;
    for (uint32_t i = 0; i < c->raw_len; ++i) {
      dst[i] = src[i];
    }
    *seq = *seq + 1;
  }
  uint32_t seen = gtavi_pad_filter_apply(&c->filter, phys, open);  // what the game may see
  const int taken = !stalled && c->noclip_flag && *c->noclip_flag && c->published_analog;
  if (taken) {
    // No-Clip owns them, menu open or closed: no aiming, firing or game action. Not while paused:
    // the pause menu needs Circle and the triggers, and No-Clip cannot use them until the worker
    // ticks again.
    seen &= ~c->noclip_mask;
    if (c->noclip_exits && !c->circle_kept && (phys & GTAVI_PAD_CIRCLE)) {
      c->circle_kept = GTAVI_PAD_CIRCLE;
      c->circle_handle = handle;
      c->exits_before = *c->noclip_exits;
    }
    trig[0] = 0;
    trig[1] = 0;
  }
  if (c->circle_kept && handle == c->circle_handle) {
    if (stalled || !(phys & GTAVI_PAD_CIRCLE) || (!taken && *c->noclip_exits == c->exits_before)) {
      c->circle_kept = 0;
    }
    seen &= ~c->circle_kept;
  }
  *btn = seen;
  return ret;
}
