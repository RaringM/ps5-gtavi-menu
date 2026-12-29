// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/ui/menu_filter.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The hook on the controller. The game's import slot for scePadReadState points here, so each time
// the game reads the pad this runs the original read, publishes the buttons as they are for the
// worker, and lets the pad filter decide which of them the game may see (menu_filter.h).
//
// Its configuration is one global that the loader fills, and the original is called through a
// stored pointer. Only this hook writes the buttons and only the worker's tick reads them, so no
// lock is needed.

typedef struct {
  uint64_t orig;             // original scePadReadState, called through (0 => refuse)
  uint32_t* published;       // publish the pre-filter button word here (worker reads it; may be 0)
  const int32_t* open_flag;  // menu-open flag the filter consults (0 => always closed)
  gtavi_pad_filter filter;   // suppression state (suppress_mask, toggle_mask, latched)
  uint32_t buttons_off;      // byte offset of the 32-bit button word within the pad data struct

  // Whether the worker is alive. While the game is paused the script thread stops, so the worker
  // takes no menu input, yet the menu stays "open". If *heartbeat (the worker's tick count) has not
  // moved over stall_reads pad reads in a row, the menu counts as not open and the buttons go to
  // the game, so the pause menu stays usable. When the worker ticks again, they are hidden again.
  // heartbeat 0 or stall_reads 0 turns this off.
  const volatile uint32_t* heartbeat;
  uint32_t stall_reads;
  uint32_t last_beat;        // hook state: heartbeat at the previous read
  uint32_t same_beat_reads;  // hook state: consecutive reads with an unchanged heartbeat
  uint32_t stalls;           // telemetry: reads passed through because the worker was stalled

  // Quick Wheel open flag (menu state .wheel): the menu owns the same buttons while the wheel is
  // shown as while the list is (0 => no wheel). ORed with open_flag before the stall rule.
  const int32_t* wheel_flag;

  // Sticks and triggers for No-Clip. Each read publishes left stick x, y and L2, R2 as one word (x
  // | y << 8 | l2 << 16 | r2 << 24) to *published_analog (0 = not published), from analog_off (the
  // left stick) and triggers_off. While *noclip_flag is set, with the menu open or closed, the
  // buttons in noclip_mask are hidden from the game and its L2/R2 read 0, so the triggers neither
  // aim nor fire.
  uint32_t* published_analog;
  uint32_t analog_off;
  uint32_t triggers_off;
  const int32_t* noclip_flag;
  uint32_t noclip_mask;

  // Raw bytes for the input readout. Each read copies raw_len bytes of the pad data from raw_off to
  // published_raw as the console returned them, before anything is hidden, and adds 1 to
  // *published_raw_seq before and after the copy (odd = a copy is running). Either pointer 0 or
  // raw_len 0 = not published. The loader keeps the window inside the pad data.
  uint8_t* published_raw;
  uint32_t* published_raw_seq;
  uint32_t raw_off;
  uint32_t raw_len;

  // The Circle press that leaves No-Clip stays hidden from the game until it is released, so that
  // it does nothing there. *noclip_exits counts those presses (0 = none is kept). When No-Clip
  // ended without counting the press, as when the character is lost, the press is given back. The
  // rest is the hook's own state: the press, the pad it is on and the count before it.
  const uint32_t* noclip_exits;
  uint32_t exits_before;
  uint32_t circle_kept;
  int32_t circle_handle;
} gtavi_pad_hook_ctx;

// The single global the hook reads; the arming loader resolves its address and writes config.
extern gtavi_pad_hook_ctx gtavi_pad_hook_ctx_g;

// Replacement for scePadReadState(handle, data); matches the (int, void*) ABI. Returns the
// original call's return value (and leaves the buffer untouched on error / null data).
int gtavi_pad_hook(int handle, void* data);

#ifdef __cplusplus
}
#endif
