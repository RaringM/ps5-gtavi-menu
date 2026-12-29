// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The movie the game's own HUD is drawn in, which is where the menu draws too.
//
// The game keeps one window object for its main HUD, at a fixed address, and loads the main layout
// into it. While that layout is shown the window points at its movie. The game may make a new movie
// later; the window stays and points at the new one, or at none in between. So the movie is one
// read away, and the rest is making sure: every check below has to hold, or there is no answer.
//
// All reading goes through `read`, so the loader and the host tool
// (devtools/live/read_gtavi_hud_movie.py) run this same code.

// Reads `len` bytes of the game at `addr` into `out`; 0 when all of them were read.
typedef int (*gtavi_hud_read_fn)(void* user, uint64_t addr, void* out, size_t len);

enum {
  GTAVI_HUD_CHECK_WINDOW,  // the window carries the main HUD's id
  GTAVI_HUD_CHECK_LAYOUT,  // the main layout is one of the window's
  GTAVI_HUD_CHECK_CLASS,   // what the window points at is a movie object
  GTAVI_HUD_CHECK_FILE,    // the movie was made from the file "hud"
  GTAVI_HUD_CHECKS
};

typedef struct {
  uint64_t addr;  // where `value` was read; 0 when an earlier pointer led nowhere
  uint64_t expected;
  uint64_t value;
  int was_read;
  int ok;
} gtavi_hud_check;

typedef struct {
  uint64_t window;
  uint64_t movie;         // what the window points at, good or not
  uint32_t layout_count;  // layouts the window lists
  gtavi_hud_check check[GTAVI_HUD_CHECKS];
} gtavi_hud_movie_report;

// The HUD movie object, or 0 when any check fails. Every check is made and reported either way.
uint64_t gtavi_hud_movie_find(gtavi_hud_read_fn read, void* user, gtavi_hud_movie_report* rep);

// One line: the movie with everything that was checked, or the first check that failed with what
// was expected and what was read.
void gtavi_hud_movie_describe(const gtavi_hud_movie_report* rep, char* out, size_t cap);

// What check `i` looks at, in a few words.
const char* gtavi_hud_check_name(int i);

#ifdef __cplusplus
}
#endif
