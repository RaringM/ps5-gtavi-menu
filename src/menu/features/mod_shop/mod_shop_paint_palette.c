// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Worker unit, Vehicle > Mod Shop, paint: what the paint pages show of the palette. The colours of
// its swatches, read from the game, and the colour and finish entries the car's rims have or the
// last request asked for. The page is mod_shop_pages_paint_palette.c.

#include "menu/core/worker_internal.h"

#include "generated/catalog_paint.h"
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/mod_shop/mod_shop_pages_paint_palette.h"

#include "menu/core/worker_catalog_link.h"

// The paint tokens bind weakly, as in mod_shop_paint.c.
#pragma weak gtavi_paint_tokens
#pragma weak gtavi_rim_paint_categories
#pragma weak gtavi_rim_paint_tokens
#pragma weak gtavi_rim_finish_categories
#pragma weak gtavi_rim_finish_tokens
// So do the palettes: a host test may link the unit without their pages.
#pragma weak gtavi_paint_palette_primary
#pragma weak gtavi_paint_palette_secondary
#pragma weak gtavi_paint_palette_accent
#pragma weak gtavi_paint_palette_body
#pragma weak gtavi_paint_palette_rim

static __attribute__((noinline)) uint32_t gtavi_paint_read_rgb(gtavi_worker_mem* m,
                                                               uint32_t token, int* ok) {
  m->paint_rgb_out[0] = 0;
  m->paint_rgb_out[1] = 0;
  m->paint_rgb_out[2] = 0;
  m->world_call.args[0] = token;
  m->world_call.args[1] = (uint64_t)(uintptr_t)&m->paint_rgb_out[0];
  m->world_call.args[2] = (uint64_t)(uintptr_t)&m->paint_rgb_out[1];
  m->world_call.args[3] = (uint64_t)(uintptr_t)&m->paint_rgb_out[2];
  *ok = gtavi_ret_bool(gtavi_invoke(m, GTAVI_N_VEH_PAINT_RGB, 4, GTAVI_PLAIN));
  m->paint_rgb_reads++;
  uint32_t rgb = 0;
  for (int c = 0; c < 3; ++c) {
    const int32_t v = (int32_t)(uint32_t)m->paint_rgb_out[c];
    rgb = (rgb << 8) | (uint32_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
  }
  return rgb;
}

// Swatch reads: one colour native call per tick at most, only for an index a card asked for.
GTAVI_SHARED void gtavi_paint_rgb_tick(gtavi_worker_mem* m) {
  if (!m->core.state.open || !GTAVI_NAT(m, VEH_PAINT_RGB) || !gtavi_paint_catalog()) {
    return;
  }
  for (int32_t z = 0; z < GTAVI_PAINT_ZONES; ++z) {
    const int32_t want = m->paint_rgb_want[z];
    if (want <= 0 || want > GTAVI_PAINT_COLOUR_COUNT || want == m->paint_rgb_index[z]) {
      continue;
    }
    int ok;
    const uint32_t rgb = gtavi_paint_read_rgb(m, gtavi_paint_tokens[z][want - 1], &ok);
    m->paint_rgb[z] = rgb;
    m->paint_rgb_ok[z] = ok ? 1 : 2;
    m->paint_rgb_index[z] = want;
    return;
  }
  // The palette browser's colours: a few entries a tick until all 250 are read.
  for (uint32_t n = 0; m->paint_pal_want && n < GTAVI_PAINT_PAL_PER_TICK &&
                       m->paint_pal_count < GTAVI_PAINT_COLOUR_COUNT;
       ++n) {
    while (m->paint_pal_next < GTAVI_PAINT_COLOUR_COUNT && m->paint_pal[m->paint_pal_next]) {
      ++m->paint_pal_next;
    }
    if (m->paint_pal_next >= GTAVI_PAINT_COLOUR_COUNT) {
      break;
    }
    const uint32_t i = m->paint_pal_next++;
    int ok;
    const uint32_t rgb = gtavi_paint_read_rgb(m, gtavi_paint_tokens[0][i], &ok);
    m->paint_pal[i] = ok ? (GTAVI_PAINT_PAL_OK | rgb) : GTAVI_PAINT_PAL_NONE;
    m->paint_pal_count++;
  }
}

_Static_assert(GTAVI_PAINT_PAL_N == GTAVI_PAINT_COLOUR_COUNT, "palette cache size");

int gtavi_paint_palette_ready(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return 0;
  }
  m->paint_pal_want = 1;
  return m->paint_pal_count >= GTAVI_PAINT_COLOUR_COUNT;
}

uint32_t gtavi_paint_palette_color(void* user, int32_t index) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || index < 0 || index >= GTAVI_PAINT_COLOUR_COUNT || !GTAVI_NAT(m, VEH_PAINT_RGB) ||
      !gtavi_paint_catalog()) {
    return GTAVI_COLOR_UNKNOWN;
  }
  const uint32_t e = m->paint_pal[index];
  if (!e) {
    m->paint_pal_want = 1;
    return GTAVI_COLOR_PENDING;
  }
  return (e & GTAVI_PAINT_PAL_OK) ? (e & 0xffffffu) : GTAVI_COLOR_UNKNOWN;
}

// Nothing can refuse this colour before its first write any more: a pressed one is recent now, in
// the palette it was pressed in.
GTAVI_SHARED void gtavi_paint_used(const gtavi_worker_mem* m, int32_t kind, int32_t index) {
  if (!GTAVI_CATALOG_LINKED || !gtavi_paint_pressed(m)) {
    return;
  }
  const gtavi_catalog* c = kind == 0                                ? &gtavi_paint_palette_primary
                           : kind == 1                              ? &gtavi_paint_palette_secondary
                           : kind == GTAVI_PAINT_KIND_ACCENT_COLOUR ? &gtavi_paint_palette_accent
                           : kind == GTAVI_PAINT_KIND_BODY_COLOUR   ? &gtavi_paint_palette_body
                                                                    : &gtavi_paint_palette_rim;
  gtavi_catalog_recent_used(c, (uint32_t)index + 1u);
}

static int gtavi_paint_zone_result_live(const gtavi_worker_mem* m) {
  const int applied =
      m->paint_result == GTAVI_PAINT_R_DONE || m->paint_result == GTAVI_PAINT_R_LAYER_FAILED;
  return m->paint_result != GTAVI_PAINT_R_NONE && (!applied || gtavi_paint_receipt_current(m));
}

int32_t gtavi_paint_last_index(void* user, int32_t kind) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (m && (kind == GTAVI_PAINT_KIND_BODY_COLOUR || kind == GTAVI_PAINT_KIND_RIM_COLOUR)) {
    const int32_t req = kind == GTAVI_PAINT_KIND_BODY_COLOUR ? GTAVI_PAINT_REQ_BODY_COLOUR
                                                             : GTAVI_PAINT_REQ_RIM_COLOUR;
    const int current =
        m->paint_kind == kind && (m->paint_bundle_held || m->paint_result != GTAVI_PAINT_R_DONE ||
                                  gtavi_paint_receipt_current(m));
    return m->paint_request == req || current ? m->paint_req_index : -1;
  }
  if (m && kind == GTAVI_PAINT_KIND_ACCENT_COLOUR) {
    const int ran = m->paint_kind == GTAVI_PAINT_KIND_ACCENT_COLOUR &&
                    (m->paint_state != GTAVI_PAINT_IDLE || gtavi_paint_zone_result_live(m));
    const int waiting = m->paint_request == GTAVI_PAINT_REQ_SET && m->paint_req_zone == 3;
    return waiting || ran ? m->paint_req_index : -1;
  }
  const int pv = m && m->paint_kind >= GTAVI_PAINT_KIND_PREVIEW &&
                 m->paint_kind <= GTAVI_PAINT_KIND_PV_BACK + 1;
  const int32_t last = pv ? m->paint_pv_prev_kind : m ? m->paint_kind : -1;
  const int32_t req_zone = pv ? m->paint_pv_prev_req[0] : m ? m->paint_req_zone : -1;
  const int32_t req_index = pv ? m->paint_pv_prev_req[1] : m ? m->paint_req_index : -1;
  const int ran = m && last == kind &&
                  ((!pv && m->paint_state != GTAVI_PAINT_IDLE) || gtavi_paint_zone_result_live(m));
  return (m && req_zone == kind && (m->paint_request == GTAVI_PAINT_REQ_SET || ran)) ? req_index
                                                                                     : -1;
}

GTAVI_SHARED int32_t gtavi_paint_rim_read_index(gtavi_worker_mem* m, const uint64_t veh[2]) {
  const volatile uintptr_t rim_cats = (uintptr_t)gtavi_rim_paint_categories;
  const volatile uintptr_t rim_toks = (uintptr_t)gtavi_rim_paint_tokens;
  if (!rim_cats || !rim_toks) {
    return -1;
  }
  uint32_t got[GTAVI_PAINT_RIM_ZONE_COUNT][2];
  for (int r = 0; r < GTAVI_PAINT_RIM_ZONE_COUNT; ++r) {
    for (int p = 0; p < 2; ++p) {
      got[r][p] = gtavi_paint_read_part(m, veh, GTAVI_PAINT_RIM_FIRST + r, p);
      if (!got[r][p] || got[r][p] == UINT32_MAX) {
        return -1;
      }
    }
  }
  for (int32_t i = 0; i < GTAVI_PAINT_COLOUR_COUNT; ++i) {
    if (!gtavi_rim_paint_tokens[i].parent) {
      continue;
    }
    int match = 1;
    for (int r = 0; r < GTAVI_PAINT_RIM_ZONE_COUNT; ++r) {
      if (gtavi_rim_paint_tokens[i].children[r][0] != got[r][0] ||
          gtavi_rim_paint_tokens[i].children[r][1] != got[r][1]) {
        match = 0;
        break;
      }
    }
    if (match) {
      return i;
    }
  }
  return -1;
}

GTAVI_SHARED int32_t gtavi_paint_rim_finish_read_index(gtavi_worker_mem* m, const uint64_t veh[2]) {
  const volatile uintptr_t rim_cats = (uintptr_t)gtavi_rim_finish_categories;
  const volatile uintptr_t rim_toks = (uintptr_t)gtavi_rim_finish_tokens;
  if (!rim_cats || !rim_toks) {
    return -1;
  }
  uint32_t got[GTAVI_PAINT_RIM_ZONE_COUNT];
  for (int r = 0; r < GTAVI_PAINT_RIM_ZONE_COUNT; ++r) {
    got[r] = gtavi_paint_read_part(m, veh, GTAVI_PAINT_RIM_FIRST + r, GTAVI_PAINT_PART_FINISH);
    if (!got[r] || got[r] == 0xffffffffu) {
      return -1;
    }
  }
  for (int32_t i = 0; i < GTAVI_PAINT_RIM_FINISH_COUNT; ++i) {
    if (!gtavi_rim_finish_tokens[i].parent) {
      continue;
    }
    int match = 1;
    for (int r = 0; r < GTAVI_PAINT_RIM_ZONE_COUNT; ++r) {
      if (gtavi_rim_finish_tokens[i].children[r] != got[r]) {
        match = 0;
        break;
      }
    }
    if (match) {
      return i;
    }
  }
  return -1;
}

int32_t gtavi_paint_last_finish_index(void* user, int32_t zone) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (m && zone == 2) {
    const int current = m->paint_kind == GTAVI_PAINT_KIND_BODY_FINISH &&
                        (m->paint_bundle_held || m->paint_result != GTAVI_PAINT_R_DONE ||
                         gtavi_paint_receipt_current(m));
    return m->paint_request == GTAVI_PAINT_REQ_BODY_FINISH || current ? m->paint_req_index : -1;
  }
  if (m && zone == 4) {
    const int current = m->paint_kind == GTAVI_PAINT_KIND_RIM_FINISH &&
                        (m->paint_bundle_held || m->paint_result != GTAVI_PAINT_R_DONE ||
                         gtavi_paint_receipt_current(m));
    return m->paint_request == GTAVI_PAINT_REQ_RIM_FINISH || current ? m->paint_req_index : -1;
  }
  const int32_t kind = zone == 3 ? GTAVI_PAINT_KIND_ACCENT_FINISH : GTAVI_PAINT_KIND_FINISH + zone;
  const int ran = m && m->paint_kind == kind &&
                  (m->paint_state != GTAVI_PAINT_IDLE || gtavi_paint_zone_result_live(m));
  const int waiting = m && m->paint_request == GTAVI_PAINT_REQ_FINISH && m->paint_req_zone == zone;
  return waiting || ran ? m->paint_req_index : -1;
}
