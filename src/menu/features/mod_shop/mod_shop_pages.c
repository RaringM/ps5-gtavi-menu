// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Vehicle > Mod Shop and its Paint pages: the rows, their cards and their availability.

#include "menu/features/mod_shop/mod_shop_pages.h"
#include "generated/catalog_paint.h"
#include "generated/catalog_vehicles.h"
#include "menu/core/worker_access.h"
#include "menu/features/menu_pages.h"
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/mod_shop/mod_shop_pages_builds.h"
#include "menu/features/mod_shop/mod_shop_pages_paint_palette.h"
#include "menu/features/mod_shop/mod_shop_pages_parts.h"
#include "menu/features/spawning/spawning_pages.h"
#include "menu/features/teleport/teleport_pages.h"
#include "menu/features/vehicle/vehicle.h"
#include "menu/ui/menu_catalog.h"

static int saved_builds_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const uint32_t n = m && gtavi_prefs_of(m)->build_count <= GTAVI_PREFS_BUILDS
                         ? gtavi_prefs_of(m)->build_count
                         : 0;
  return saved_count_text(n, buf, cap);
}

// Vehicle > Paint: primary and secondary paint from the game's palette (catalog_paint.c). A row
// proposes a palette index with Left/Right and paints on Cross. The card shows the colour the game
// reports for that index, read through the worker and so a tick later. Zone 0 = paint1 (primary),
// zone 1 = paint2 (secondary).
static const char* paint_rows_prepare(const gtavi_menu_item* it, void* user) {
  (void)it;
  gtavi_paint_palette_prepare(user);
  return 0;  // the static description
}
static const char* paint_warning_help(const gtavi_menu_item* it, void* user) {
  if (it->id == 0x040f) {
    return "Paint can stay on your car after a save. "
           "Choose colors, finishes and materials or restore the original paint.";
  }
  if (it->id == 0x4308) {
    gtavi_paint_palette_prepare(user);
    return "Paint can stay on your car after a save. Apply one color to the body and trim. "
           "Pick the roof materials separately in Panel Paint.";
  }
  if (it->id == 0x4309) {
    return "Paint can stay on your car after a save. "
           "Use one shop finish for the body and trim.";
  }
  return 0;
}
static void paint_op_primary(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_paint_op(user, 0, out);
}
static void paint_op_secondary(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_paint_op(user, 1, out);
}
static void paint_op_body(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_paint_op(user, GTAVI_PAINT_KIND_BODY_COLOUR, out);
}
static void paint_op_accent(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_paint_op(user, GTAVI_PAINT_KIND_ACCENT_COLOUR, out);
}
static void paint_op_restore(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_paint_op(user, GTAVI_PAINT_KIND_RESTORE, out);
}
// The colour the car has now in each zone, on its row: a chip and the colour's game name (the
// palette's own name), from the worker's sampled gtavi_paint_current_index. Unread: a hollow "being
// read" chip and no text, never a guess; no car to read: an empty chip.
static uint32_t paint_zone_swatch(const gtavi_menu_item* it, void* user) {
  if (gtavi_need_paint(user)) {
    return GTAVI_COLOR_UNKNOWN;  // no car to read (on foot, not the driver): nothing to show
  }
  const int32_t zone = it->id == 0x430a   ? 4
                       : it->id == 0x4308 ? 2
                       : it->id == 0x4302 ? 1
                                          : 0;
  const int32_t i = gtavi_paint_current_index(user, zone);
  if (i < 0) {
    return zone == 2 ? GTAVI_COLOR_UNKNOWN : GTAVI_COLOR_PENDING;
  }
  return gtavi_paint_palette_color(user, i);
}
static int paint_zone_text(int32_t zone, char* buf, int cap, void* user) {
  const int32_t pv = gtavi_paint_preview_state(user, zone, 0, 0, 0);
  if (pv == GTAVI_PPV_ENDING || pv == GTAVI_PPV_REVERT) {
    return gtavi_tr_copy(buf, cap, "Putting back the color");
  }
  if (pv == GTAVI_PPV_UNRESOLVED) {
    return gtavi_tr_copy(buf, cap, "The previewed color may still be on the car");
  }
  const int32_t i = gtavi_paint_current_index(user, zone);
  if (i < 0) {
    buf[0] = 0;
    return 0;
  }
  return gtavi_paint_colour_text(i, buf, cap, user);
}
static int paint_primary_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return paint_zone_text(0, buf, cap, user);
}
static int paint_secondary_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return paint_zone_text(1, buf, cap, user);
}
static int paint_body_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return paint_zone_text(2, buf, cap, user);
}
static int paint_accent_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return paint_zone_text(4, buf, cap, user);
}
// Vehicle > Mod Shop > Respray > Primary / Secondary Finish and Material. One page in two modes,
// chosen by the row that opened it: Finish lists the pure finishes (Default first); Material lists
// None, which installs Default and so takes the material off, then the material overrides.
//
// First what the game's own shop offers, then other finishes with a name, then those without one
// (tagged BETA: nobody has checked how they look). The finish the car has now is marked Current;
// None is, while no material is on; unread means no mark. A material that covers the colour or
// takes no second coat says so on its row and in its description (catalog_paint.h kinds).
//
// Cross installs, one paint change at a time. The worker knows only the finish index, so after
// installing Default the Material page's None row shows that request too. Entry ids: the base +
// (zone << 8) + finish index.
#define PAINT_FINISH_ID \
  GTAVI_ID_RANGE(0x43100000u, 0x4310ffffu, "a paint finish, by zone and index")
#define PAINT_FINISH_NONE 0xffu  // the Material page's None row (installs Default)
#define PAINT_FINISH_MORE 0xfeu  // the More row: what the shop does not offer, one step in
static int32_t s_fin_zone;
static uint32_t s_fin_car;
static int32_t s_fin_entry;
static int s_fin_browsed;
static int s_fin_materials;                          // the page lists materials (else finishes)
static uint8_t s_fin_order[GTAVI_PAINT_TYPE_COUNT];  // finishes, then materials -> finish index
static int32_t s_fin_npure = -1;                     // pure finishes (Default first) in s_fin_order
static int32_t s_fin_nshop[2];  // the shop's own: Default and its finishes; its materials
static uint8_t s_fin_body_order[GTAVI_PAINT_TYPE_COUNT];
static int32_t s_fin_nbody;
// Where finish `i` goes in its list: Default, what the shop offers, other keyed ones, the unkeyed.
static GTAVI_OUTLINE int paint_finish_rank(int32_t i) {
  return (gtavi_paint_type_kinds[i] & GTAVI_PAINT_TYPE_F_DEFAULT) ? 0
         : gtavi_paint_finish_in_shop(i)                          ? 1
         : gtavi_paint_finish_named(i)                            ? 2
                                                                  : 3;
}
static void paint_finish_order(void) {
  if (s_fin_npure >= 0) {
    return;
  }
  for (int rank = 0; rank <= 1; ++rank) {
    for (int i = 0; i < GTAVI_PAINT_TYPE_COUNT; ++i) {
      if (paint_finish_rank(i) == rank && gtavi_paint_body_finish_tokens[i]) {
        s_fin_body_order[s_fin_nbody++] = (uint8_t)i;
      }
    }
  }
  int n = 0;
  for (int materials = 0; materials < 2; ++materials) {
    if (materials) {
      s_fin_npure = n;
    }
    for (int rank = 0; rank < 4; ++rank) {
      for (int i = 0; i < GTAVI_PAINT_TYPE_COUNT; ++i) {
        const int m = !!(gtavi_paint_type_kinds[i] & GTAVI_PAINT_TYPE_F_MATERIAL);
        if (m == materials && paint_finish_rank(i) == rank) {
          s_fin_order[n++] = (uint8_t)i;
          s_fin_nshop[materials] += rank <= 1;
        }
      }
    }
  }
}
// The shop's own first (Default, or None, then what the stock shop offers); everything else is
// one step in, under More (the default view: what the stock shop offers for that car).
static int32_t paint_finish_rest(void) {
  paint_finish_order();
  return s_fin_materials ? GTAVI_PAINT_TYPE_COUNT - s_fin_npure - s_fin_nshop[1]
                         : s_fin_npure - s_fin_nshop[0];
}
static int32_t paint_finish_count(void* user) {
  (void)user;
  paint_finish_order();
  if (s_fin_zone == 4) {
    return GTAVI_PAINT_RIM_FINISH_COUNT;
  }
  if (s_fin_zone == 2) {
    return s_fin_nbody;
  }
  return (s_fin_materials ? 1 + s_fin_nshop[1] : s_fin_nshop[0]) + (paint_finish_rest() > 0);
}
static int32_t paint_finish_more_count(void* user) {
  (void)user;
  return paint_finish_rest();
}
// Row `r`'s finish index on the page (None installs Default), -2 for the More row, -1 out of range.
static int32_t paint_finish_of_row(int32_t r, int more) {
  if (r < 0 || r >= (more ? paint_finish_more_count(0) : paint_finish_count(0))) {
    return -1;
  }
  if (s_fin_zone == 4) {
    return r;
  }
  if (s_fin_zone == 2) {
    return s_fin_body_order[r];
  }
  const int32_t first = s_fin_materials ? s_fin_npure : 0;  // where the list starts in s_fin_order
  const int32_t shop = s_fin_nshop[s_fin_materials];
  if (more) {
    return s_fin_order[first + shop + r];
  }
  if (s_fin_materials && r == 0) {
    return GTAVI_PAINT_TYPE_DEFAULT_INDEX;
  }
  const int32_t k = r - s_fin_materials;
  return k < shop ? s_fin_order[first + k] : -2;
}
static int32_t paint_finish_of(const gtavi_menu_item* it) {
  const uint32_t base = PAINT_FINISH_ID + ((uint32_t)s_fin_zone << 8);
  if (it && it->id == base + PAINT_FINISH_NONE) {
    return GTAVI_PAINT_TYPE_DEFAULT_INDEX;
  }
  return it && it->id >= base && it->id < base + GTAVI_PAINT_TYPE_COUNT ? (int32_t)(it->id - base)
                                                                        : -1;
}
static int paint_is_material(int32_t i) {
  return i >= 0 && i < GTAVI_PAINT_TYPE_COUNT &&
         (gtavi_paint_type_kinds[i] & GTAVI_PAINT_TYPE_F_MATERIAL);
}
// The Finish rows' value: the pure finish the car has now, or "Material" while a material takes
// its place; the Material rows': the material, or "None". Nothing while unread.
static int paint_finish_zone_text(int32_t zone, int materials, char* buf, int cap, void* user) {
  const int32_t i = gtavi_paint_finish_current_index(user, zone);
  if (i < 0 || i >= GTAVI_PAINT_TYPE_COUNT) {
    buf[0] = 0;
    return 0;
  }
  if (paint_is_material(i) != materials) {
    return gtavi_tr_copy(buf, cap, materials ? "None" : "Material");
  }
  return gtavi_paint_finish_name(i, buf, cap, user);
}
static int paint_finish_primary_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return paint_finish_zone_text(0, 0, buf, cap, user);
}
static int paint_finish_secondary_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return paint_finish_zone_text(1, 0, buf, cap, user);
}
static int paint_finish_body_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return paint_finish_zone_text(2, 0, buf, cap, user);
}
static int paint_finish_accent_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return paint_finish_zone_text(3, 0, buf, cap, user);
}
static int paint_material_primary_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return paint_finish_zone_text(0, 1, buf, cap, user);
}
static int paint_material_secondary_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return paint_finish_zone_text(1, 1, buf, cap, user);
}
static int paint_material_accent_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return paint_finish_zone_text(3, 1, buf, cap, user);
}
// The opening row picks the zone and the mode: 0x4304/05/0b Finish, 0x4306/07/0c Material,
// 0x4309 Whole-Car Finish, 0x4431 Rim Finish.
static void paint_finish_open(const gtavi_menu_item* from, void* user) {
  const uint32_t id = from ? from->id : 0x4304u;
  s_fin_entry = -1;
  if ((id & 0xffu) == PAINT_FINISH_MORE) {
    return;  // inherit zone and mode from the parent
  }
  if (id == 0x4431) {
    gtavi_paint_refresh_on_open(from, user);
  }
  s_fin_zone = id == 0x4431                 ? 4
               : id == 0x430b || id == 0x430c ? 3
               : id == 0x4309               ? 2
                                            : id == 0x4305 || id == 0x4307;
  s_fin_materials = id == 0x4306 || id == 0x4307 || id == 0x430c;
}
static void paint_finish_install_from(int row, int32_t i, void* user) {
  if (i < 0) {
    return;
  }
  if (s_fin_zone == 4) {
    gtavi_feature_paint_rim_finish(row, i, user);
  } else if (s_fin_zone == 3) {
    gtavi_feature_paint_finish_accent(row, i, user);
  } else if (s_fin_zone == 2) {
    gtavi_feature_paint_finish_body(row, i, user);
  } else if (s_fin_zone) {
    gtavi_feature_paint_finish_secondary(row, i, user);
  } else {
    gtavi_feature_paint_finish_primary(row, i, user);
  }
}
static void paint_finish_install(int row, int32_t value, void* user) {
  (void)value;
  paint_finish_install_from(row, paint_finish_of_row(row, 0), user);
}
static void paint_finish_more_install(int row, int32_t value, void* user) {
  (void)value;
  paint_finish_install_from(row, paint_finish_of_row(row, 1), user);
}
static int32_t paint_finish_kind(void) {
  return s_fin_zone == 4   ? GTAVI_PAINT_KIND_RIM_FINISH
         : s_fin_zone == 3 ? GTAVI_PAINT_KIND_ACCENT_FINISH
         : s_fin_zone == 2 ? GTAVI_PAINT_KIND_BODY_FINISH
                           : GTAVI_PAINT_KIND_FINISH + s_fin_zone;
}
static void paint_finish_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const int32_t i = paint_finish_of(it);
  if (i >= 0 && gtavi_paint_last_finish_index(user, s_fin_zone) == i) {
    gtavi_paint_op(user, paint_finish_kind(), out);
  }
}
// The worker takes one paint change at a time (a request while one runs is dropped), so every
// other row waits with a reason while any colour, finish or restore is in flight.
static const char* paint_finish_reason(const gtavi_menu_item* it, void* user) {
  const char* blocked = gtavi_paint_preview_block(user, s_fin_zone);
  if (blocked) {
    return blocked;
  }
  static const int32_t kinds[] = {0,
                                  1,
                                  GTAVI_PAINT_KIND_RESTORE,
                                  GTAVI_PAINT_KIND_FINISH,
                                  GTAVI_PAINT_KIND_FINISH + 1,
                                  GTAVI_PAINT_KIND_BODY_COLOUR,
                                  GTAVI_PAINT_KIND_BODY_FINISH,
                                  GTAVI_PAINT_KIND_RIM_COLOUR,
                                  GTAVI_PAINT_KIND_RIM_FINISH,
                                  GTAVI_PAINT_KIND_ACCENT_COLOUR,
                                  GTAVI_PAINT_KIND_ACCENT_FINISH};
  for (unsigned k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k) {
    gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
    gtavi_paint_op(user, kinds[k], &o);
    if (gtavi_op_busy(o.status) &&
        !(kinds[k] == paint_finish_kind() &&
          gtavi_paint_last_finish_index(user, s_fin_zone) == paint_finish_of(it))) {
      return "Another paint change is being installed. Wait for it to finish";
    }
  }
  return 0;
}
static const char* paint_finish_desc(uint8_t f) {
  if (!(f & GTAVI_PAINT_TYPE_F_MATERIAL)) {
    return "A paint finish over the color. Cross installs it.";
  }
  if ((f & GTAVI_PAINT_TYPE_F_NO_COLOUR) && (f & GTAVI_PAINT_TYPE_F_NO_LAYER)) {
    return "A material in place of the paint. Per the game data it covers the color and takes no "
           "second coat.";
  }
  if (f & GTAVI_PAINT_TYPE_F_NO_COLOUR) {
    return "A material in place of the paint. Per the game data it covers the color.";
  }
  return "A material that changes how the paint looks. Cross installs it.";
}
#define FIN_ROW                                                                                \
  {GTAVI_ACTION_F("", paint_finish_install), .flags = GTAVI_ITEM_NO_PIN,    .verb = "Install", \
   .unavailable = gtavi_need_paint,          .reason = paint_finish_reason, .op = paint_finish_op}
static gtavi_menu_item s_fin_ring[4] = {FIN_ROW, FIN_ROW, FIN_ROW, FIN_ROW};
static char s_fin_label[4][GTAVI_SCENE_LABEL];
static char s_fin_desc[4][200];
static unsigned s_fin_next;
static const gtavi_menu_page g_paint_finish_more_page;
static const gtavi_menu_page g_paint_material_more_page;
static gtavi_menu_item s_fin_more_row = {GTAVI_SUBMENU_F("", &g_paint_finish_more_page),
                                         .flags = GTAVI_ITEM_NO_PIN};
static char s_fin_more_note[12];
static const gtavi_menu_item* paint_finish_build_row(int32_t r, int more, void* user) {
  const int32_t i = paint_finish_of_row(r, more);
  const unsigned k = s_fin_next++ & 3u;
  gtavi_menu_item* it = &s_fin_ring[k];
  const uint32_t base = PAINT_FINISH_ID + ((uint32_t)s_fin_zone << 8);
  const int32_t now = gtavi_paint_finish_current_index(user, s_fin_zone);
  int32_t on;
  const int showing =
      gtavi_finish_preview_state(user, s_fin_zone, &on) == GTAVI_PPV_ON && on == i && now != i;
  it->on_change = more ? paint_finish_more_install : paint_finish_install;
  it->unavailable = s_fin_zone == 4   ? gtavi_need_rim_respray
                    : s_fin_zone == 2 ? gtavi_need_body_respray
                                      : gtavi_need_paint;
  if (s_fin_zone == 4) {
    if (i < 0 || i >= GTAVI_PAINT_RIM_FINISH_COUNT) {
      return it;
    }
    gtavi_rim_finish_name(i, s_fin_label[k], GTAVI_SCENE_LABEL, user);
    it->label = s_fin_label[k];
    it->id = base + (uint32_t)i;
    it->note = now == i ? "Current" : 0;
    it->flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM;
    it->desc = "Applies one shop finish to all paintable areas of the rims.";
    return it;
  }
  if (i == -2) {  // More: the finish on the car marks it when it is in there
    gtavi_menu_item* m = &s_fin_more_row;
    m->label = s_fin_materials ? "More Materials" : "More Finishes";
    m->child = s_fin_materials ? &g_paint_material_more_page : &g_paint_finish_more_page;
    m->id = base + PAINT_FINISH_MORE;
    int in_more = 0;
    const int32_t first = (s_fin_materials ? s_fin_npure : 0) + s_fin_nshop[s_fin_materials];
    for (int32_t j = 0; j < paint_finish_rest(); ++j) {
      in_more |= s_fin_order[first + j] == now;
    }
    gtavi_format_opts plain = {0};
    gtavi_format_number(s_fin_more_note, (int)sizeof(s_fin_more_note), paint_finish_rest(),
                        GTAVI_FMT_INT, 0, 0, &plain);
    m->note = in_more ? "Current" : s_fin_more_note;
    m->desc = s_fin_materials
                  ? "Materials the game's shop does not offer. How they look is not checked."
                  : "Finishes the game's shop does not offer. How they look is not checked.";
    return m;
  }
  if (!more && s_fin_materials && r == 0) {  // None: the paint's own finish back (Default)
    it->label = "None";
    it->id = base + PAINT_FINISH_NONE;
    it->flags = GTAVI_ITEM_NO_PIN;
    it->note = showing ? "Preview only" : now >= 0 && !paint_is_material(now) ? "Current" : 0;
    it->desc =
        "No material: installs the Default finish. If a material covered the color, use Restore "
        "Original Paint to bring it back.";
    return it;
  }
  if (i < 0) {
    return it;  // out of range (count bounds every caller)
  }
  const uint8_t f = gtavi_paint_type_kinds[i];
  gtavi_paint_finish_name(i, s_fin_label[k], GTAVI_SCENE_LABEL, user);
  it->label = s_fin_label[k];
  it->id = base + (uint32_t)i;
  it->note = showing                              ? "Preview only"
             : now == i                           ? "Current"
             : (f & GTAVI_PAINT_TYPE_F_NO_COLOUR) ? "Covers color"
             : (f & GTAVI_PAINT_TYPE_F_NO_LAYER)  ? "No 2nd coat"
                                                  : 0;
  // What the material does is in the description too; which finish is on is a state cue and stays.
  it->flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM |
              (it->note && now != i ? GTAVI_ITEM_NOTE_YIELDS : 0u);
  it->desc = paint_finish_desc(f);
  if (paint_finish_rank(i) >= 2) {  // not offered by the shop
    it->flags |= GTAVI_ITEM_EXPERIMENTAL;
    gtavi_writer w;
    gtavi_writer_init(&w, s_fin_desc[k], (int)sizeof(s_fin_desc[k]));
    gtavi_put_tr(&w, "The game's shop does not offer this; how it looks is not checked. ");
    gtavi_put_tr(&w, it->desc);
    it->desc = s_fin_desc[k];
  }
  return it;
}
static const gtavi_menu_item* paint_finish_row(int32_t r, void* user) {
  return paint_finish_build_row(r, 0, user);
}
static const gtavi_menu_item* paint_finish_more_row(int32_t r, void* user) {
  return paint_finish_build_row(r, 1, user);
}
// First visit lands on the finish/material on the car now (or More when it lives in there, or None
// on Material while a pure finish is on; unknown/mixed starts at row 0). A remembered row wins.
static int32_t paint_finish_first_row_in(int more, void* user) {
  const int32_t now = gtavi_paint_finish_current_index(user, s_fin_zone);
  if (now < 0) {
    return 0;
  }
  const int split = s_fin_zone != 2 && s_fin_zone != 4;
  if (!more && split && s_fin_materials && !paint_is_material(now)) {
    return 0;
  }
  const int32_t n = more ? paint_finish_more_count(user) : paint_finish_count(user);
  int32_t more_row = -1;
  for (int32_t r = 0; r < n; ++r) {
    const int32_t i = paint_finish_of_row(r, more);
    if (i == now && !(!more && split && s_fin_materials && r == 0)) {
      return r;
    }
    if (i == -2) {
      more_row = r;
    }
  }
  if (!more && more_row >= 0) {
    const int32_t m = paint_finish_more_count(user);
    for (int32_t r = 0; r < m; ++r) {
      if (paint_finish_of_row(r, 1) == now) {
        return more_row;
      }
    }
  }
  return 0;
}
static int32_t paint_finish_first_row(void* user) {
  return paint_finish_first_row_in(0, user);
}
static int32_t paint_finish_more_first_row(void* user) {
  return paint_finish_first_row_in(1, user);
}
static const gtavi_menu_page g_paint_finish_page = {.title = "Finish",
                                                    .id = 0x4350,
                                                    .crumb = "Finish",
                                                    .on_open = paint_finish_open,
                                                    .count = paint_finish_count,
                                                    .row = paint_finish_row,
                                                    .first_row = paint_finish_first_row};
// The rest, one step in: the zone and the mode stay as the page above set them.
static const gtavi_menu_page g_paint_finish_more_page = {.title = "More Finishes",
                                                         .id = 0x4352,
                                                         .on_open = paint_finish_open,
                                                         .crumb = "More",
                                                         .count = paint_finish_more_count,
                                                         .row = paint_finish_more_row,
                                                         .first_row = paint_finish_more_first_row};
static const gtavi_menu_page g_paint_material_more_page = {
    .title = "More Materials",
    .id = 0x4353,
    .on_open = paint_finish_open,
    .crumb = "More",
    .count = paint_finish_more_count,
    .row = paint_finish_more_row,
    .first_row = paint_finish_more_first_row};
static const gtavi_menu_page g_paint_material_page = {.title = "Material",
                                                      .id = 0x4351,
                                                      .crumb = "Material",
                                                      .on_open = paint_finish_open,
                                                      .count = paint_finish_count,
                                                      .row = paint_finish_row,
                                                      .first_row = paint_finish_first_row};
static const gtavi_menu_page g_paint_body_finish_page = {.title = "Whole-Car Finish",
                                                         .id = 0x4354,
                                                         .crumb = "Finish",
                                                         .on_open = paint_finish_open,
                                                         .count = paint_finish_count,
                                                         .row = paint_finish_row,
                                                         .first_row = paint_finish_first_row};
const gtavi_menu_page gtavi_paint_rim_finish_page = {.title = "Rim Finish",
                                                     .id = 0x4355,
                                                     .crumb = "Rim Finish",
                                                     .on_open = paint_finish_open,
                                                     .count = paint_finish_count,
                                                     .row = paint_finish_row,
                                                     .first_row = paint_finish_first_row};

int32_t gtavi_paint_finish_target(const gtavi_menu_state* st, int32_t* zone) {
  if (!st->open || !st->depth || st->depth > GTAVI_MENU_MAX_DEPTH || st->wheel ||
      st->confirm != GTAVI_CONFIRM_NONE || s_fin_zone < 0 || s_fin_zone >= GTAVI_PAINT_ZONES) {
    return -1;
  }
  const gtavi_menu_level* top = &st->stack[st->depth - 1];
  const int more =
      top->page == &g_paint_finish_more_page || top->page == &g_paint_material_more_page;
  if (!more && top->page != &g_paint_finish_page && top->page != &g_paint_material_page) {
    return -1;
  }
  // The menu can restore a remembered row after on_open. Only browsing on this car proposes it.
  const uint32_t car = gtavi_paint_car_generation(st->user);
  if (!car || car != s_fin_car || s_fin_entry < 0) {
    s_fin_browsed = 0;
    s_fin_car = car;
    s_fin_entry = top->selected;
  }
  if (top->selected != s_fin_entry) {
    s_fin_browsed = 1;
  }
  const int32_t i = paint_finish_of_row(top->selected, more);
  if (i < 0) {
    return -1;
  }
  *zone = s_fin_zone;
  return car && s_fin_browsed ? i : -1;
}

static const gtavi_menu_item k_paint_items[] = {
    {GTAVI_SUBMENU_F("Primary Color", &gtavi_paint_picker_primary), .id = 0x4301,
     .unavailable = gtavi_need_paint, .op = paint_op_primary, .describe = paint_rows_prepare,
     .swatch = paint_zone_swatch, .value_text = paint_primary_text,
     .desc = "The body color: browse the game's 250 colors by family, then apply one."},
    {GTAVI_SUBMENU_F("Secondary Color", &gtavi_paint_picker_secondary), .id = 0x4302,
     .unavailable = gtavi_need_paint, .op = paint_op_secondary, .describe = paint_rows_prepare,
     .swatch = paint_zone_swatch, .value_text = paint_secondary_text,
     .desc = "The trim color: browse the game's 250 colors by family, then apply one."},
    {GTAVI_SUBMENU_F("Whole-Car Color", &gtavi_paint_picker_body), .id = 0x4308,
     .flags = GTAVI_ITEM_WARNING, .unavailable = gtavi_need_body_respray,
     .swatch = paint_zone_swatch, .value_text = paint_body_text, .op = paint_op_body,
     .describe = paint_warning_help, .desc = "Paint can stay on your car after a save."},
    {GTAVI_SUBMENU_F("Whole-Car Finish", &g_paint_body_finish_page), .id = 0x4309,
     .flags = GTAVI_ITEM_WARNING, .unavailable = gtavi_need_body_respray,
     .value_text = paint_finish_body_text, .describe = paint_warning_help,
     .desc = "Paint can stay on your car after a save."},
    {GTAVI_SUBMENU_F("Primary Finish", &g_paint_finish_page), .id = 0x4304,
     .unavailable = gtavi_need_paint, .value_text = paint_finish_primary_text,
     .desc = "The body's paint finish: shop finishes first, with more choices one step in."},
    {GTAVI_SUBMENU_F("Secondary Finish", &g_paint_finish_page), .id = 0x4305,
     .unavailable = gtavi_need_paint, .value_text = paint_finish_secondary_text,
     .desc = "The trim's paint finish: shop finishes first, with more choices one step in."},
    {GTAVI_SUBMENU_F("Primary Material", &g_paint_material_page), .id = 0x4306,
     .unavailable = gtavi_need_paint,
     .value_text = paint_material_primary_text,
     .desc = "A material in place of the body's finish: shop materials first, plus None and More "
             "Materials."},
    {GTAVI_SUBMENU_F("Secondary Material", &g_paint_material_page), .id = 0x4307,
     .flags = GTAVI_ITEM_EXPERIMENTAL, .unavailable = gtavi_need_paint,
     .value_text = paint_material_secondary_text,
     .desc = "A material in place of the trim's finish: shop materials first, plus None and More "
             "Materials."},
    {GTAVI_SUBMENU_F("Roof & Trim Color", &gtavi_paint_picker_accent), .id = 0x430a,
     .unavailable = gtavi_need_paint, .op = paint_op_accent, .describe = paint_rows_prepare,
     .swatch = paint_zone_swatch, .value_text = paint_accent_text,
     .desc =
         "The roof and accent trim color: 250 colors by family. On most cars it shows only with a "
         "roof material that takes paint (Panel Paint > Roof)."},
    {GTAVI_SUBMENU_F("Roof & Trim Finish", &g_paint_finish_page), .id = 0x430b,
     .unavailable = gtavi_need_paint, .value_text = paint_finish_accent_text,
     .desc =
         "The roof and accent trim finish: shop finishes first, with more choices one step in."},
    {GTAVI_SUBMENU_F("Roof & Trim Material", &g_paint_material_page), .id = 0x430c,
     .unavailable = gtavi_need_paint,
     .value_text = paint_material_accent_text,
     .desc = "A material in place of the roof and trim finish: shop materials first, plus None and "
             "More Materials."},
    {GTAVI_ACTION_F("Restore Original Paint", gtavi_feature_paint_restore), .id = 0x4303,
     .verb = "Restore", .unavailable = gtavi_need_paint_restore, .op = paint_op_restore,
     .desc = "Puts back the original paint recorded for this vehicle. Use Restore As Found for "
             "fitted parts."},
};
static const gtavi_menu_page g_paint_page = {GTAVI_PAGE_F("Respray", k_paint_items), .id = 0x4300,
                                             .on_open = gtavi_paint_refresh_on_open,
                                             .crumb = "Respray"};
// Vehicle > Mod Shop's first row: the vehicle it acts on, by name, and a card of what can be done
// to it here and now, with the saved builds of its model. Each line asks the operation's own check,
// so the card and the rows below never disagree. On foot the row is unavailable and points at what
// still works (Saved Builds).
static uint32_t workshop_builds_for(const gtavi_worker_mem* m, uint64_t model, int incomplete) {
  uint32_t n = 0;
  const uint32_t total =
      gtavi_prefs_of(m)->build_count <= GTAVI_PREFS_BUILDS ? gtavi_prefs_of(m)->build_count : 0;
  for (uint32_t i = 0; model && i < total; ++i) {
    const gtavi_saved_build* b = &gtavi_prefs_of(m)->builds[i];
    n += b->model == model && (!incomplete || gtavi_prefs_build_incomplete(b));
  }
  return n;
}
static const char* workshop_unavailable(void* user) {
  return gtavi_need_vehicle(user)
             ? "Not in a vehicle. Get in one to paint or fit parts; Saved Builds works on foot"
             : 0;
}
static int workshop_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  const uint64_t model = gtavi_vehicle_model(user);
  const char* name = model ? gtavi_vehicle_model_name(user, model) : 0;
  return name && model ? gtavi_str_copy(buf, cap, name)
                       : gtavi_tr_copy(buf, cap, !model ? "Being read" : "Unlisted model");
}
static const char* workshop_short(const char* why) {
  return why ? why : "Ready";
}
static int workshop_detail(const gtavi_menu_item* it, gtavi_detail* d, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || gtavi_need_vehicle(user)) {
    return 0;
  }
  const uint64_t model = gtavi_vehicle_model(user);
  const char* name = model ? gtavi_vehicle_model_name(user, model) : 0;
  gtavi_detail_text(d,
                    name    ? name
                    : model ? gtavi_tr("Unlisted model")
                            : gtavi_tr("Your vehicle"),
                    "The vehicle you are in", 0);
  // The card's pages: the model's picture if this build can draw it, then what works on it, then,
  // for a model that Spawn Vehicle lists, that card's ratings, specifications and facts.
  const int pictured = model && gtavi_vehicle_card_pictured(user, model);
  int32_t li = -1;
  for (uint32_t k = 0; model && k < GTAVI_VEHICLE_COUNT; ++k) {
    if (gtavi_vehicle_models[k] == model) {
      li = (int32_t)k;
      break;
    }
  }
  const uint16_t* rr = li >= 0 ? gtavi_vehicle_ratings[li] : 0;
  const int rated = rr && (rr[0] | rr[1] | rr[2] | rr[3]) != 0;
  const int model_pages = li < 0 ? 0 : (rated ? 2 : 1) + spawn_has_specs(li);
  const int page = gtavi_detail_pages(d, 1 + pictured + model_pages);
  if (page == 0 && pictured) {
    gtavi_vehicle_card_picture(d, model, user);
    return 1;
  }
  if (page > pictured) {  // the model pages: ratings, specifications, facts
    spawn_card_sub(li, user);
    spawn_card_body(d, li, spawn_text_page(li, rated, page - pictured - 1), 0, user);
    return 1;
  }
  const char* paint = gtavi_need_paint(user);
  const char* parts = gtavi_vparts_unavailable(user);
  const int build_only = gtavi_str_eq(parts, GTAVI_REASON_NOT_IN_BUILD);
  // The Parts field can cut a reason short. Give it the full width of the card below.
  const int parts_reason = parts && !build_only;
  gtavi_detail_word_add(d, "Paint", workshop_short(paint));
  gtavi_detail_word_add(d, "Parts", parts_reason ? "Not available" : workshop_short(parts));
  const char* tracker = gtavi_need_tracker(user);
  gtavi_detail_word_add(d, "Tracker", tracker ? workshop_short(tracker) : "Can be removed");
  if (gtavi_veh_in_mission(user)) {
    gtavi_detail_word_add(d, "Mission", "May affect the mission");
  }
  char v[GTAVI_DETAIL_VALUE];
  const uint32_t mine = workshop_builds_for(m, model, 0);
  if (!model) {
    gtavi_detail_word_add(d, "Saved builds", "Model being read");
  } else if (!mine) {
    gtavi_detail_word_add(d, "Saved builds", "None for this model");
  } else {
    gtavi_writer w;
    gtavi_writer_init(&w, v, (int)sizeof(v));
    const gtavi_arg a[1] = {GTAVI_ARG_INT((int32_t)mine)};
    gtavi_put_fmt(&w, "{0} for this model", a, 1);
    gtavi_detail_field_add(d, "Saved builds", v);
  }
  const int presets = model ? gtavi_factory_count(user, model) : 0;
  if (presets > 0) {
    gtavi_writer w;
    gtavi_writer_init(&w, v, (int)sizeof(v));
    gtavi_put_int(&w, presets);
    gtavi_detail_field_add(d, "Factory presets", v);
  }
  gtavi_detail_text(d, 0, 0,
                    parts_reason ? parts
                    : paint      ? (gtavi_str_eq(paint, GTAVI_REASON_NOT_IN_BUILD) ? 0 : paint)
                    : build_only
                        ? "Respray and Saved Builds work here; parts are not in this build."
                        : "Paint, parts and saved builds all apply to this vehicle.");
  return 1;
}
// Saved Builds says how many are for the vehicle you are in (the page lists all of them).
static char s_builds_desc[96];
static const char* saved_builds_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const uint64_t model = m && !gtavi_need_vehicle(user) ? gtavi_vehicle_model(user) : 0;
  const uint32_t mine = model ? workshop_builds_for(m, model, 0) : 0;
  if (!mine || workshop_builds_for(m, model, 1)) {
    return 0;  // none, or one that cannot be applied or spawned
  }
  gtavi_writer w;
  gtavi_writer_init(&w, s_builds_desc, (int)sizeof(s_builds_desc));
  const gtavi_arg a[1] = {GTAVI_ARG_INT((int32_t)mine)};
  gtavi_put_fmt(&w,
                mine == 1 ? "{0} of your builds is for this model. Apply it or spawn it."
                          : "{0} of your builds are for this model. Apply one or spawn it.",
                a, 1);
  return s_builds_desc;
}

// Vehicle > Mod Shop: the workshop for the vehicle you drive, in the order and the words of the
// game's own shop (Cosmetics, Bodywork, Performance, Wheels, Interior). Respray first, then one row
// per part group, then every slot at once, saved builds and the tracker. A group the car lacks
// stays in place, unavailable ("This vehicle has none"), so rows never shift when the walk
// finishes. Max Upgrade and Random Paint each run as one batch on the car's parts; each row shows
// only its own run.
static void shop_max_upgrade(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_vparts_max_upgrade(user);
}
static void shop_max_upgrade_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_vparts_origin_op(user, GTAVI_VPB_FROM_MAX_UPGRADE, out);
}
// A slot's name: the game's text for its label key, else the menu's own name for the category.
static const char* shop_slot_name(gtavi_worker_mem* m, uint32_t label, uint32_t cat) {
  const char* slot = label ? gtavi_worker_label_text(m, label) : 0;
  if (slot && slot[0]) {
    return slot;
  }
  const char* fb = gtavi_vparts_category_label(cat);
  return fb && fb[0] ? (gtavi_vparts_category_is_baked(cat) ? fb : gtavi_tr(fb)) : "";
}
static int shop_max_upgrade_detail(const gtavi_menu_item* it, gtavi_detail* d, void* user) {
  (void)it;
  gtavi_max_upgrade_card card;
  _Static_assert(sizeof(card.rows) / sizeof(card.rows[0]) <= GTAVI_DETAIL_FIELDS,
                 "upgrade card fits");
  const int n = gtavi_vparts_max_upgrade_info(user, &card);
  if (n <= 0) {
    return 0;
  }
  if (card.result == GTAVI_VPB_RUNNING) {
    gtavi_detail_text(d, 0, "Applying parts", 0);
  } else if (card.result == GTAVI_VPB_DONE) {
    gtavi_detail_text(d, 0, "Selected upgrades in place", 0);
  } else if (card.result == GTAVI_VPB_CANCELLED) {
    gtavi_detail_text(d, 0, "Canceled", 0);
  } else if (card.result == GTAVI_VPB_INCOMPLETE) {
    gtavi_writer w;
    gtavi_writer_init(&w, d->subtitle, GTAVI_DETAIL_SUBTITLE);
    const gtavi_arg a[2] = {GTAVI_ARG_INT(card.done), GTAVI_ARG_INT(n)};
    gtavi_put_fmt(&w, "Confirmed {0} of {1} steps", a, 2);
    gtavi_detail_text(d, 0, 0, "Apply again to retry what is not in place.");
  } else {
    gtavi_detail_text(d, 0, "Performance",
                      "= already fitted. ~ menu-derived stage. Price doesn't measure performance.");
  }
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const gtavi_max_upgrade_row* rows = card.rows;
  for (int i = 0; i < n; ++i) {
    const char* slot = shop_slot_name(m, rows[i].label_hash, rows[i].cat_hash);
    // The part lookup can evict the slot name from the text ring.
    gtavi_detail_field* f = gtavi_detail_name_add(d, slot, "");
    if (card.result == GTAVI_VPB_NONE) {
      const int keep = rows[i].outcome == GTAVI_VPC_ALREADY;
      const char* part = rows[i].part_label ? gtavi_worker_label_text(m, rows[i].part_label) : 0;
      const char* stage = part && part[0] ? 0 : gtavi_parts_stage_name(rows[i].token);
      if (stage) {
        part = gtavi_tr(stage);
      }
      if (part && part[0]) {
        gtavi_writer w;
        gtavi_writer_init(&w, f->value, GTAVI_DETAIL_VALUE);
        if (keep) gtavi_put(&w, "= ");
        if (stage) gtavi_put(&w, "~");
        gtavi_put(&w, part);
      } else {
        gtavi_detail_word(f, keep ? "Already in place" : "Upgrade");
      }
    } else {
      const char* word = rows[i].outcome == GTAVI_VPC_APPLIED      ? "Changed"
                         : rows[i].outcome == GTAVI_VPC_ALREADY    ? "Already in place"
                         : rows[i].outcome == GTAVI_VPC_FAILED     ? "Failed"
                         : rows[i].outcome == GTAVI_VPC_REFUSED    ? "Refused"
                         : rows[i].outcome == GTAVI_VPC_MISSING    ? "Not on this car"
                         : rows[i].outcome == GTAVI_VPC_UNVERIFIED ? "Not confirmed"
                         : card.result == GTAVI_VPB_RUNNING        ? "Waiting"
                                                                   : "Not tried";
      gtavi_detail_word(f, word);
    }
  }
  return 1;
}
static void shop_random_paint(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_vparts_random_paint(user);
}
static void shop_random_paint_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_vparts_origin_op(user, GTAVI_VPB_FROM_RANDOM_PAINT, out);
}
static void shop_restore_all(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_vparts_restore_all(user);
}
#define SHOP_RESTORE_TEXT 96  // a slot name of game text and the count of the others
static void shop_restore_all_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_vparts_origin_op(user, GTAVI_VPB_FROM_RESTORE_ALL, out);
  uint32_t label = 0;
  int32_t others = 0;
  const uint32_t cat = gtavi_vparts_restore_missed(user, &label, &others);
  if (!cat) {
    return;
  }
  const char* slot = shop_slot_name((gtavi_worker_mem*)user, label, cat);
  if (!slot[0]) {
    return;  // no name to give: the failure's reason stays
  }
  static char text[SHOP_RESTORE_TEXT];
  gtavi_writer w;
  gtavi_writer_init(&w, text, (int)sizeof(text));
  const gtavi_arg a[2] = {GTAVI_ARG_TEXT(slot), GTAVI_ARG_INT(others)};
  gtavi_put_fmt(&w, others ? "Not restored: {0} and {1} more" : "Not restored: {0}", a, 2);
  out->text = text;
}
#define SHOP_GROUP_FLAGS_F(lbl, id_, extra, d)      \
  {GTAVI_CATALOG_ITEM_F(lbl, &gtavi_parts_catalog), \
   .id = (id_),                                     \
   .op = gtavi_parts_row_op,                        \
   .reason = gtavi_parts_shop_reason,               \
   .flags = (extra) | GTAVI_ITEM_WHEEL_VEHICLE,     \
   .desc = (d)}
// A group is tagged BETA until it has been checked on its own.
#define SHOP_GROUP_F(lbl, id_, d) SHOP_GROUP_FLAGS_F(lbl, id_, GTAVI_ITEM_EXPERIMENTAL, d)
#define SHOP_GROUP_QUALIFIED_F(lbl, id_, d) SHOP_GROUP_FLAGS_F(lbl, id_, 0u, d)
// Pinned to the Quick Wheel, these rows need the car and its driver read, as the open menu does.
#define SHOP_PIN_FLAGS (GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_PAINT)
static const gtavi_menu_item k_custom_items[] = {
    {GTAVI_INFO_F("Vehicle", 0, workshop_text), .id = 0x0420, .flags = GTAVI_ITEM_SELECTABLE,
     .unavailable = workshop_unavailable, .detail = workshop_detail,
     .desc = "The vehicle the Mod Shop changes. Its card says what can be done to it now."},
    // The shop rows lock on foot (and for a car they cannot change) like any vehicle row; Saved
    // Builds stays open: its cards and Delete Builds need no car.
    {GTAVI_SUBMENU_F("Respray", &g_paint_page), .id = 0x040f, .flags = GTAVI_ITEM_WARNING,
     .unavailable = gtavi_need_respray_page,
     .swatch = paint_zone_swatch,  // the primary colour now
     .describe = paint_warning_help, .desc = "Paint can stay on your car after a save."},
    SHOP_GROUP_FLAGS_F("Liveries", GTAVI_PARTS_SHOP_LIVERY,
                       GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_WARNING, GTAVI_PARTS_LIVERY_WARNING),
    SHOP_GROUP_QUALIFIED_F("Decals", GTAVI_PARTS_SHOP_STICKERS,
                           "Window decals and the other stickers this vehicle offers."),
    SHOP_GROUP_QUALIFIED_F(
        "Plates", GTAVI_PARTS_SHOP_PLATES,
        "Plate styles, mounts and preset texts this vehicle offers; you cannot type your own. A "
        "preset text replaces the plate's own; Restore As Found cannot bring that back."),
    SHOP_GROUP_QUALIFIED_F(
        "Bodywork", GTAVI_PARTS_SHOP_BODY,
        "Bumpers, hood, spoiler, exhaust and the other body parts this vehicle offers."),
    SHOP_GROUP_QUALIFIED_F("Lights", GTAVI_PARTS_SHOP_LIGHTS,
                           "Headlights, neon and the other light parts."),
    SHOP_GROUP_F("Windows", GTAVI_PARTS_SHOP_WINDOWS, "Window tints this vehicle offers."),
    SHOP_GROUP_QUALIFIED_F("Performance", GTAVI_PARTS_SHOP_PERFORMANCE,
                           "Engine, intakes, brakes, suspension and the other performance parts."),
    SHOP_GROUP_QUALIFIED_F(
        "Wheels", GTAVI_PARTS_SHOP_WHEELS,
        "Rims, tires, rim and caliper paint and the other wheel parts. A rim color "
        "shows only where the rim and its Rim Layout take paint."),
    SHOP_GROUP_QUALIFIED_F(
        "Interior", GTAVI_PARTS_SHOP_INTERIOR,
        "Seats, steering wheel, upholstery paint and the other interior parts this "
        "vehicle offers."),
    SHOP_GROUP_F("Panel Paint", GTAVI_PARTS_SHOP_PANEL_PAINT,
                 "Paint for single panels, the interior, wheels, engine and chassis, where the "
                 "vehicle offers it."),
    SHOP_GROUP_F("Extras", GTAVI_PARTS_SHOP_EXTRAS,
                 "Radio, alarm, cargo and the other utility parts."),
    SHOP_GROUP_F("Condition", GTAVI_PARTS_SHOP_CONDITION, "Dirt and wear parts."),
    SHOP_GROUP_F("Other Parts", GTAVI_PARTS_SHOP_OTHER,
                 "Every slot the groups above do not name, so nothing is hidden."),
    GTAVI_SECTION("Everything"),
    {GTAVI_CATALOG_ITEM_F("All Parts", &gtavi_parts_catalog), .id = GTAVI_PARTS_SHOP_ALL,
     .unavailable = gtavi_parts_row_unavailable, .op = gtavi_parts_row_op,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE,
     .desc =
         "Every slot of the vehicle you drive, under group headings. Cross fits a part; Restore As "
         "Found puts back what the slot had when first seen."},
    {GTAVI_ACTION_F("Max Upgrade", shop_max_upgrade), .id = 0x0421, .verb = "Upgrade",
     .unavailable = gtavi_vparts_max_upgrade_unavailable, .op = shop_max_upgrade_op,
     .detail = shop_max_upgrade_detail, .flags = SHOP_PIN_FLAGS,
     .desc =
         "Picks the highest-priced listed engine, transmission, induction and intake parts, "
         "plus specific aero and Performance Tyres if offered. Price doesn't measure performance."},
    {GTAVI_ACTION_F("Random Paint", shop_random_paint), .id = 0x0422, .verb = "Paint",
     .unavailable = gtavi_vparts_random_paint_unavailable, .op = shop_random_paint_op,
     .flags = SHOP_PIN_FLAGS,
     .desc = "Tries a random color for each of the two zones, primary and secondary. If only one "
             "takes, another press rolls both again."},
    {GTAVI_ACTION_F("Restore As Found", shop_restore_all), .id = 0x0423, .verb = "Restore",
     .unavailable = gtavi_vparts_restore_all_unavailable, .op = shop_restore_all_op,
     .pin_label = "Restore Car", .flags = GTAVI_ITEM_PIN_LABEL | SHOP_PIN_FLAGS,
     .desc = "Checks this car's parts and puts back those first recorded, even after shop changes. "
             "Then restores paint the menu still controls. A color changed by a livery can stay."},
    {GTAVI_SUBMENU_F("Saved Builds", &gtavi_builds_page), .id = 0x0419,
     .value_text = saved_builds_text, .describe = saved_builds_describe,
     .desc = "Save this vehicle's parts and paint, and apply them to the same model later."},
    {GTAVI_ACTION_F("Remove Tracker", gtavi_feature_remove_tracker), .id = 0x0416, .verb = "Remove",
     .unavailable = gtavi_need_tracker, .op = gtavi_tracker_op,
     .flags = GTAVI_ITEM_DESTRUCTIVE | SHOP_PIN_FLAGS,
     .confirm = "Remove the tracker part from this vehicle?",
     .desc = "Removes a fitted tracker part. What the part does in the game is not known yet."},
};
#undef SHOP_GROUP_F
// A first visit opens where the player can act: on Respray in a vehicle, on Saved Builds on foot
// (the only row usable there); a remembered place wins.
static int32_t custom_first_row(void* user) {
  if (!gtavi_need_vehicle(user)) {
    return 1;
  }
  for (int32_t i = 0; i < (int32_t)(sizeof(k_custom_items) / sizeof(k_custom_items[0])); ++i) {
    if (k_custom_items[i].id == 0x0419) {
      return i;
    }
  }
  return 1;
}
GTAVI_SHARED const gtavi_menu_page g_custom_page = {GTAVI_PAGE_F("Mod Shop", k_custom_items),
                                                    .id = 0x4700, .crumb = "Mod Shop",
                                                    .first_row = custom_first_row};
