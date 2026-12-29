// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Worker unit, Vehicle > Mod Shop, parts: what a save reads of the recorded categories the car's
// lists do not name. Contracts in mod_shop_parts_unlisted.h.

#include "menu/features/mod_shop/mod_shop_parts_unlisted.h"

static int32_t s_vp_unlisted_read[GTAVI_VPARTS_MAX_SLOTS];  // the pass's reading, by record index

int gtavi_vparts_next_unlisted(void* user, uint32_t* i, uint32_t* cat) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const gtavi_vparts_stock* r = gtavi_vp_rec(m);
  for (; r && *i < r->n; ++*i) {
    *cat = r->cat[*i];
    if (gtavi_vp_find_cat(m, *cat) == m->vp_ncat && !gtavi_paint_cat_part(*cat, 0, 0)) {
      return 1;
    }
  }
  return 0;
}

GTAVI_SHARED int gtavi_vp_read_unlisted(gtavi_worker_mem* m, uint32_t before, uint64_t started) {
  uint32_t i = m->vp_rf_next - m->vp_ncat, cat = 0;  // the pass goes on after the walked categories
  int more;
  while ((more = gtavi_vparts_next_unlisted(m, &i, &cat)) &&
         gtavi_vp_rb_room(m, m->vp_readbacks - before, started)) {
    s_vp_unlisted_read[i++] = gtavi_vp_readback(m, m->vp_veh, cat);
  }
  m->vp_rf_next = m->vp_ncat + i;
  return !more;
}

// The next of them from *i on that a save takes. Before a pass has read this list, only the record
// can say so.
static int gtavi_vp_next_taken(gtavi_worker_mem* m, uint32_t* i, uint32_t* cat) {
  const gtavi_vparts_stock* r = gtavi_vp_rec(m);
  const int read = m->vp_rf_tick && m->vp_rf_gen == m->vp_gen;
  for (; gtavi_vparts_next_unlisted(m, i, cat); ++*i) {
    if (r->tok[*i] || (read && s_vp_unlisted_read[*i])) {
      return 1;
    }
  }
  return 0;
}

GTAVI_SHARED uint32_t gtavi_vp_unlisted_taken(gtavi_worker_mem* m) {
  uint32_t n = 0, cat = 0;
  for (uint32_t i = 0; gtavi_vp_next_taken(m, &i, &cat); ++i) {
    ++n;
  }
  return n;
}

GTAVI_SHARED int gtavi_vp_capture_unlisted(gtavi_worker_mem* m, gtavi_vparts_choice* out, int n,
                                           int max) {
  uint32_t cat = 0;
  for (uint32_t i = 0; n < max && gtavi_vp_next_taken(m, &i, &cat); ++i) {
    out[n++] = gtavi_vp_choice(cat, s_vp_unlisted_read[i]);
  }
  return n;
}
