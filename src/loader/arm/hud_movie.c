// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "hud_movie.h"

#include "target/target.h"

#include <stdio.h>
#include <string.h>

// More layouts than any window holds: a larger count is not a layout list.
#define MAX_LAYOUTS 256u

static const char* const k_names[GTAVI_HUD_CHECKS] = {"window id", "main layout", "movie class",
                                                      "movie file"};

const char* gtavi_hud_check_name(int i) {
  return i >= 0 && i < GTAVI_HUD_CHECKS ? k_names[i] : "?";
}

typedef struct {
  gtavi_hud_read_fn read;
  void* user;
} reader;

static int read_at(const reader* r, uint64_t addr, void* out, size_t len) {
  return addr && r->read(r->user, addr, out, len) == 0;
}

static uint64_t pointer_at(const reader* r, uint64_t addr) {
  uint64_t v = 0;
  return read_at(r, addr, &v, sizeof(v)) ? v : 0;
}

static int check(const reader* r, gtavi_hud_check* c, uint64_t addr, size_t len) {
  c->addr = addr;
  c->was_read = read_at(r, addr, &c->value, len);
  c->ok = c->was_read && c->value == c->expected;
  return c->ok;
}

// Looks for the main layout in the window's list. The report shows its entry, or the first one when
// it is not there.
static void check_layout(const reader* r, gtavi_hud_movie_report* rep) {
  gtavi_hud_check* c = &rep->check[GTAVI_HUD_CHECK_LAYOUT];
  if (!read_at(r, rep->window + GTAVI_HUD_WINDOW_LAYOUT_COUNT_OFF, &rep->layout_count,
               sizeof(rep->layout_count)) ||
      rep->layout_count == 0 || rep->layout_count > MAX_LAYOUTS) {
    return;
  }
  const uint64_t list = pointer_at(r, rep->window + GTAVI_HUD_WINDOW_LAYOUTS_OFF);
  if (!list) {
    return;
  }
  for (uint32_t i = 0; i < rep->layout_count; ++i) {
    gtavi_hud_check entry = {.expected = c->expected};
    if (check(r, &entry, list + (uint64_t)i * GTAVI_HUD_LAYOUT_STRIDE, sizeof(uint32_t)) ||
        i == 0) {
      *c = entry;
    }
    if (entry.ok) {
      return;
    }
  }
}

uint64_t gtavi_hud_movie_find(gtavi_hud_read_fn read, void* user, gtavi_hud_movie_report* rep) {
  const reader r = {read, user};
  memset(rep, 0, sizeof(*rep));
  rep->window = GTAVI_HUD_WINDOW_LIVE;
  gtavi_hud_check* c = rep->check;
  c[GTAVI_HUD_CHECK_WINDOW].expected = GTAVI_HUD_WINDOW_ID;
  c[GTAVI_HUD_CHECK_LAYOUT].expected = GTAVI_HUD_LAYOUT_MAIN;
  c[GTAVI_HUD_CHECK_CLASS].expected = GTAVI_HUD_MOVIE_VTABLE_LIVE;
  c[GTAVI_HUD_CHECK_FILE].expected = GTAVI_HUD_MOVIE_FILE_HUD;

  check(&r, &c[GTAVI_HUD_CHECK_WINDOW], rep->window + GTAVI_HUD_WINDOW_ID_OFF, sizeof(uint32_t));
  check_layout(&r, rep);
  rep->movie = pointer_at(&r, rep->window + GTAVI_HUD_WINDOW_MOVIE_OFF);
  if (rep->movie) {
    check(&r, &c[GTAVI_HUD_CHECK_CLASS], rep->movie, sizeof(uint64_t));
    check(&r, &c[GTAVI_HUD_CHECK_FILE], pointer_at(&r, rep->movie + GTAVI_MOVIE_FILE_OFF),
          sizeof(uint32_t));
  }
  for (int i = 0; i < GTAVI_HUD_CHECKS; ++i) {
    if (!c[i].ok) {
      return 0;
    }
  }
  return rep->movie;
}

void gtavi_hud_movie_describe(const gtavi_hud_movie_report* rep, char* out, size_t cap) {
  const gtavi_hud_check* c = rep->check;
  const unsigned long long window = rep->window;
  int bad = 0;
  while (bad < GTAVI_HUD_CHECKS && c[bad].ok) {
    ++bad;
  }
  if (bad == GTAVI_HUD_CHECKS) {
    snprintf(out, cap, "hud: movie %#llx in window %#llx (id %#llx, layout %#llx, file %#llx)",
             (unsigned long long)rep->movie, window,
             (unsigned long long)c[GTAVI_HUD_CHECK_WINDOW].value,
             (unsigned long long)c[GTAVI_HUD_CHECK_LAYOUT].value,
             (unsigned long long)c[GTAVI_HUD_CHECK_FILE].value);
  } else if (bad == GTAVI_HUD_CHECK_CLASS && !rep->movie) {
    snprintf(out, cap, "hud: refused, window %#llx has no movie", window);
  } else if (!c[bad].was_read) {
    snprintf(out, cap,
             "hud: refused, %s of window %#llx not readable (at %#llx, expected %#llx, %u layouts, "
             "movie %#llx)",
             k_names[bad], window, (unsigned long long)c[bad].addr,
             (unsigned long long)c[bad].expected, rep->layout_count,
             (unsigned long long)rep->movie);
  } else {
    snprintf(out, cap,
             "hud: refused, %s of window %#llx is %#llx at %#llx, expected %#llx (%u layouts, "
             "movie %#llx)",
             k_names[bad], window, (unsigned long long)c[bad].value,
             (unsigned long long)c[bad].addr, (unsigned long long)c[bad].expected,
             rep->layout_count, (unsigned long long)rep->movie);
  }
}
