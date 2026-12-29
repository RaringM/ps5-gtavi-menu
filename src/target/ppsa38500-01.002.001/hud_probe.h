// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/present/sf_api.h"

#include <stdint.h>

// The S2/S3 HUD probe's code (hud_probe.c): compiled into the probe programs' own worker only. A
// build that does not say leaves it out, as the shipped menu does.
#ifndef GTAVI_WITH_HUD_PROBE
#define GTAVI_WITH_HUD_PROBE 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

// Two tests of drawing in the game's HUD movie, called from the HUD hook (hud_hook.c, presenter ==
// 0, probe set). The first, S2, takes ONE text field of ours through create, show, change,
// removeChild and release, and records every engine result:
//
//   F0                 find root; root.numChildren (before); create flash.text.TextField
//                      (it worked if the out value has the type of an object); embedFonts,
//                      selectable, htmlText, frame; addChild;
//                      root.numChildren (after add); textWidth
//   F0 + move_frames   y += move_dy (a visible change)
//   F0 + remove_frames removeChild; root.numChildren (after remove); release the TextField and
//   (or on release)    root handles; state DONE
//
// It runs only while the game holds the movie for drawing, once per frame, on a movie that passed
// the sanity check. A failure sets a negative state that names the step, and the probe stops; an
// object already added is still removed and released.

enum {
  GTAVI_PROBE_IDLE = 0,
  GTAVI_PROBE_SHOWN = 1,
  GTAVI_PROBE_MOVED = 2,
  GTAVI_PROBE_DONE = 3,
  // Failures: -(step). The element (if added) is removed and released first.
  GTAVI_PROBE_E_ROOT = -1,
  GTAVI_PROBE_E_CREATE = -2,
  GTAVI_PROBE_E_ADD = -3,
  GTAVI_PROBE_E_MOVE = -4,
  GTAVI_PROBE_E_REMOVE = -5,
  GTAVI_PROBE_E_RELEASE = -6,
  GTAVI_PROBE_E_MOVIE = -7,  // movie changed, held until the engine unlinks our handles
};

typedef struct {
  // --- Configuration (loader). ---
  uint32_t move_frames;    // frames after F0 to move the element (0 = never)
  uint32_t remove_frames;  // frames after F0 to remove it (0 = only when released)
  int32_t move_dy;         // stage px to move by (e.g. 200)

  // --- Requests (worker). ---
  volatile int32_t release;  // remove and release now (the worker's release_all)

  // --- Telemetry (hook writes). ---
  volatile int32_t state;    // GTAVI_PROBE_*
  volatile int32_t held;     // the element exists in the movie (feeds GTAVI_HELD_SCALEFORM)
  volatile uint32_t frame0;  // frame of creation
  volatile uint32_t frame_moved;
  volatile uint32_t frame_removed;
  volatile uint32_t root_type;        // out-value type of find("root")
  volatile uint32_t tf_type;          // out-value type of create
  volatile uint64_t tf_value;         // its payload (object pointer)
  volatile int32_t children_before;   // root.numChildren before addChild (valid if its ok_bit)
  volatile int32_t children_added;    // ... after addChild
  volatile int32_t children_removed;  // ... after removeChild
  volatile int32_t text_width;        // textWidth after setting the text (-1 = unread)
  volatile uint32_t ok_bits;          // engine call results, one bit per step (see hud_probe.c)
  volatile uint32_t releases;         // managed handles released
  volatile uint32_t calls;            // probe ticks

  // --- Internal (hook thread). ---
  gtavi_sf sf;
  gtavi_sf_value root;
  gtavi_sf_value tf;
  void* movie;

  // --- The second test, S3, the layout (mode 3; appended so the S2 layout above is unchanged). ---
  int32_t mode;           // 0/2 = the S2 single TextField; 3 = the S3 layout probe
  int32_t verify_unlink;  // 1 = check each released value's list neighbours no longer point at it
  volatile int32_t stage_w;  // root.stage.stageWidth / stageHeight (valid if its s3 bit)
  volatile int32_t stage_h;
  volatile int32_t root_x100;  // root.x, root.y, root.scaleX, root.scaleY, x100
  volatile int32_t root_y100;
  volatile int32_t root_sx100;
  volatile int32_t root_sy100;
  volatile int32_t root_w;  // root.width / root.height
  volatile int32_t root_h;
  volatile uint32_t s3_bits;         // S3 step results (see hud_probe.c)
  volatile uint32_t unlink_checked;  // releases whose neighbours were checked
  volatile uint32_t unlink_ok;       // ... and found no longer pointing at the value
  gtavi_sf_value stage;
  gtavi_sf_value frame, frame_gfx;    // outline around the stage edges (coordinate check)
  gtavi_sf_value marker, marker_gfx;  // translucent square over the minimap corner (z-order)
  gtavi_sf_value panel, panel_gfx;    // rounded panel at the menu position (tf is its text)
} gtavi_hud_probe;

// S3 layout probe (mode 3): reads the stage size and the root transform; draws a pink outline 24 px
// inside the stage edges, a translucent pink square over the bottom-left (minimap) corner, and a
// rounded Vice panel with "GTAVI S3" at the menu position (top right); moves the panel by move_dy
// at move_frames; removes and releases everything at remove_frames or on release (0 = on release
// only, the way taken when the menu is removed). Coordinates are converted from stage to root space
// with the measured root transform. With verify_unlink, every release checks the movie's value
// list: the neighbours recorded before release must no longer point at the released value.

// One probe step for this frame. `movie` is the validated HUD movie (0 = missing); `sf` carries
// the engine entry points (its movie is set here). Returns the state.
int32_t gtavi_hud_probe_tick(gtavi_hud_probe* pr, const gtavi_sf* fns, void* movie, uint32_t frame);

#ifdef __cplusplus
}
#endif
