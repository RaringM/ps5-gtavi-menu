// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Vehicle > Paint: the palette browser by hue family, and the pickers that show one family per row.

#include "mod_shop_pages_paint_palette.h"
#include "menu/ui/menu_catalog.h"

#include "generated/catalog_paint.h"
#include "generated/catalog_paint_names.h"
#include "menu/core/worker_access.h"
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/ui/menu_format.h"

// Without baked text, an unavailable game name falls back to a number or Default.
#if GTAVI_GAME_TEXT_BAKED
#include "generated/catalog_paint_names_text.h"
#else
static const char* const gtavi_paint_colour_names[GTAVI_PAINT_COLOUR_NAME_COUNT] = {0};
static const char* const gtavi_paint_type_names[GTAVI_PAINT_NAME_COUNT] = {0};
static const char* const gtavi_rim_finish_names[GTAVI_RIM_FINISH_NAME_COUNT] = {0};
#endif

// --- Families (pure). ----------------------------------------------------------------------------

static const char* const k_family_names[GTAVI_PAINT_FAM_COUNT] = {
    "Whites", "Grays & Silvers", "Blacks", "Reds",  "Pinks",   "Oranges",
    "Browns", "Yellows & Golds", "Greens", "Blues", "Purples",
};

const char* gtavi_paint_family_name(int family) {
  return (family >= 0 && family < GTAVI_PAINT_FAM_COUNT) ? k_family_names[family] : "";
}

// Hue in degrees (0..359) of a colour with max > min.
static int pal_hue(int r, int g, int b, int max, int delta) {
  int h;
  if (max == r) {
    h = 60 * (g - b) / delta;
  } else if (max == g) {
    h = 120 + 60 * (b - r) / delta;
  } else {
    h = 240 + 60 * (r - g) / delta;
  }
  return h < 0 ? h + 360 : h;
}

int gtavi_paint_family(uint32_t rgb) {
  const int r = (int)((rgb >> 16) & 0xffu), g = (int)((rgb >> 8) & 0xffu), b = (int)(rgb & 0xffu);
  const int max = r > g ? (r > b ? r : b) : (g > b ? g : b);
  const int min = r < g ? (r < b ? r : b) : (g < b ? g : b);
  const int delta = max - min;
  const int sat = max ? delta * 255 / max : 0;  // HSV saturation 0..255
  if (max < 48) {
    return GTAVI_PAINT_FAM_BLACK;  // very dark, whatever the hue
  }
  if (sat < 40 || delta < 18) {  // neutral
    return max >= 215 ? GTAVI_PAINT_FAM_WHITE
                      : (max < 72 ? GTAVI_PAINT_FAM_BLACK : GTAVI_PAINT_FAM_GREY);
  }
  const int h = pal_hue(r, g, b, max, delta);
  if (h >= 15 && h < 50 && (max < 160 || sat < 110)) {
    return GTAVI_PAINT_FAM_BROWN;  // dark or muted oranges: browns, tans, beiges
  }
  if (h < 15 || h >= 345) {
    return (sat < 130 && max > 180) ? GTAVI_PAINT_FAM_PINK : GTAVI_PAINT_FAM_RED;
  }
  if (h < 40) {
    return GTAVI_PAINT_FAM_ORANGE;
  }
  if (h < 70) {
    return GTAVI_PAINT_FAM_YELLOW;
  }
  if (h < 170) {
    return GTAVI_PAINT_FAM_GREEN;
  }
  if (h < 255) {
    return GTAVI_PAINT_FAM_BLUE;
  }
  if (h < 290) {
    return GTAVI_PAINT_FAM_PURPLE;
  }
  return GTAVI_PAINT_FAM_PINK;
}

// Order inside a family: chromatic families by hue, then light to dark; neutrals light to dark.
static int32_t pal_key(uint32_t rgb, int family) {
  const int r = (int)((rgb >> 16) & 0xffu), g = (int)((rgb >> 8) & 0xffu), b = (int)(rgb & 0xffu);
  const int max = r > g ? (r > b ? r : b) : (g > b ? g : b);
  const int min = r < g ? (r < b ? r : b) : (g < b ? g : b);
  const int neutral = family == GTAVI_PAINT_FAM_WHITE || family == GTAVI_PAINT_FAM_GREY ||
                      family == GTAVI_PAINT_FAM_BLACK;
  int h = (!neutral && max > min) ? pal_hue(r, g, b, max, max - min) : 0;
  if (family == GTAVI_PAINT_FAM_RED || family == GTAVI_PAINT_FAM_PINK) {
    h = (h + 60) % 360;  // keep the reds that wrap past 0 degrees together
  }
  return (int32_t)h * 256 + (255 - max);
}

// --- The catalogs. -------------------------------------------------------------------------------

#define PAL_N GTAVI_PAINT_COLOUR_COUNT
#define PAL_LABEL 17  // the longest game name (16) or "Color 250", + NUL
_Static_assert(PAL_LABEL > GTAVI_PAINT_COLOUR_NAME_MAX && PAL_LABEL > 9, "every label fits whole");
_Static_assert(GTAVI_PAINT_COLOUR_NAME_COUNT == PAL_N, "a name slot for every colour");
_Static_assert(PAL_N <= 256, "sorted palette indices fit in one byte");

static gtavi_catalog_entry s_entries[PAL_N];  // sorted by category (family) once grouped
static uint8_t s_pal_entry[PAL_N];            // palette index -> sorted index in s_entries
static gtavi_catalog_category s_cats[GTAVI_PAINT_FAM_COUNT];
static char s_strings[PAL_N * PAL_LABEL];  // colour N - 1's label at offset (N - 1) * PAL_LABEL
static int s_init;                         // entries and labels filled (palette order)
static int s_grouped;                      // families built (once; the palette is fixed)
static const gtavi_catalog_category k_all = {"All Colors", 0, 0, 0, PAL_N};

int gtavi_paint_colour_label(int32_t i, char* buf, int cap) {
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  if (i < 0 || i >= (int32_t)PAL_N) {
    return 0;
  }
  if (gtavi_paint_colour_names[i]) {
    gtavi_put(&w, gtavi_paint_colour_names[i]);
  } else {
    gtavi_put_tr(&w, "Color ");
    gtavi_put_uint(&w, (uint32_t)i + 1u, 0);
  }
  return w.len;
}

// Also the pinnable palettes' prepare: a stored pin is looked up before any paint page is opened.
static void pal_init(void) {
  if (s_init) {
    return;
  }
  for (uint32_t i = 0; i < PAL_N; ++i) {
    gtavi_paint_colour_label((int32_t)i, &s_strings[i * PAL_LABEL], PAL_LABEL);
    const uint32_t n = i + 1;
    s_entries[i].id = n;
    s_entries[i].label_hash = n;  // label_text resolves it (and so initializes on first use)
    s_entries[i].label = i * PAL_LABEL;
    s_entries[i].category = 0;
    s_entries[i].flags = 0;
  }
  s_init = 1;
}

// A game name in a buffer: whole, or cut on a character with an ellipsis (a Spanish finish runs to
// 62 bytes). The presenter then cuts what is too wide for its row.
static int pal_copy_fit(char* buf, int cap, const char* s) {
  int n = 0;
  while (s[n]) {
    ++n;
  }
  if (n < cap || cap < 4) {
    return gtavi_str_copy(buf, cap, s);
  }
  n = gtavi_str_copy(buf, cap - 3, s);
  while (n > 0 && buf[n - 1] == ' ') {
    --n;
  }
  buf[n++] = (char)0xe2;
  buf[n++] = (char)0x80;
  buf[n++] = (char)0xa6;
  buf[n] = 0;
  return n;
}
// Colour i's name: the game's, else its slot in s_strings (the baked or numbered name).
static const char* pal_name(int32_t i, void* user) {
  const char* game = gtavi_paint_game_name(user, gtavi_paint_colour_keys[i]);
  return game ? game : &s_strings[i * PAL_LABEL];
}
#define PAL_NAME(i, user) pal_name(i, user)
int gtavi_paint_colour_text(int32_t i, char* buf, int cap, void* user) {
  const char* game =
      i >= 0 && i < (int32_t)PAL_N ? gtavi_paint_game_name(user, gtavi_paint_colour_keys[i]) : 0;
  return game && cap > 0 ? pal_copy_fit(buf, cap, game) : gtavi_paint_colour_label(i, buf, cap);
}

static const char* pal_label_text(uint32_t hash, void* user) {
  pal_init();
  return (hash >= 1 && hash <= PAL_N) ? pal_name((int32_t)hash - 1, user) : 0;
}

static int32_t pal_index(const gtavi_catalog_entry* e) {
  return (e && e->id >= 1 && e->id <= PAL_N) ? (int32_t)e->id - 1 : -1;
}

static uint32_t pal_color(const gtavi_catalog_entry* e, void* user) {
  pal_init();
  return gtavi_paint_palette_color(user, pal_index(e));
}

static const char* pal_unavailable(const gtavi_catalog_entry* e, void* user) {
  (void)e;
  return gtavi_need_paint(user);
}

static int pal_detail(const gtavi_catalog_entry* e, gtavi_detail* d, void* user, int32_t zone) {
  const int32_t i = pal_index(e);
  if (i < 0) {
    return 0;
  }
  const uint32_t c = gtavi_paint_palette_color(user, i);
  char place[16];  // "37 of 250"
  gtavi_writer w;
  gtavi_writer_init(&w, place, (int)sizeof(place));
  const gtavi_arg a[1] = {GTAVI_ARG_INT(i + 1)};
  gtavi_put_fmt(&w, "{0} of 250", a, 1);
  const char* paints = zone == 4   ? "Roof & trim"
                       : zone == 3 ? "Rims"
                       : zone == 2 ? "Whole car"
                       : zone      ? "Trim (secondary)"
                                   : "Body (primary)";
  const int32_t now = gtavi_paint_current_index(user, zone);
  const char* on_car = now < 0 ? 0 : now == i ? "This color" : "Another color";
  if (c & (GTAVI_COLOR_PENDING | GTAVI_COLOR_UNKNOWN)) {
    gtavi_detail_field_add(d, "Palette", place);
    gtavi_detail_word_add(d, "Paints", paints);
    if (c & GTAVI_COLOR_PENDING) {
      d->state = GTAVI_DETAIL_LOADING;
      gtavi_detail_text(d, 0, 0, "Reading the color from the game.");
    } else {
      gtavi_detail_text(d, 0, 0, "The game reports no color for this entry.");
    }
    return 1;
  }
  char hex[8];
  gtavi_writer_init(&w, hex, (int)sizeof(hex));
  gtavi_put(&w, "#");
  gtavi_put_hex(&w, c & 0xffffffu, 6, 1);
  gtavi_detail_text(d, 0, gtavi_paint_family_name(gtavi_paint_family(c)), 0);
  gtavi_detail_swatch_add(d, c);
  gtavi_detail_field_add(d, "Color", hex);
  gtavi_detail_field_add(d, "Palette", place);
  gtavi_detail_word_add(d, "Paints", paints);
  if (on_car) {
    gtavi_detail_word_add(d, "Installed", on_car);
  }
  return 1;
}
static int pal_detail_primary(const gtavi_catalog_entry* e, gtavi_detail* d, void* user) {
  return pal_detail(e, d, user, 0);
}
static int pal_detail_secondary(const gtavi_catalog_entry* e, gtavi_detail* d, void* user) {
  return pal_detail(e, d, user, 1);
}
static int pal_detail_body(const gtavi_catalog_entry* e, gtavi_detail* d, void* user) {
  return pal_detail(e, d, user, 2);
}
static int pal_detail_rim(const gtavi_catalog_entry* e, gtavi_detail* d, void* user) {
  return pal_detail(e, d, user, 3);
}
static int pal_detail_accent(const gtavi_catalog_entry* e, gtavi_detail* d, void* user) {
  return pal_detail(e, d, user, 4);
}

// "Current": the colour the car being driven has now in this zone, as the worker last read it
// (gtavi_paint_current_index: -1 while unread or off the palette, then no entry is marked, never
// a guess). It moves when a paint lands (the worker reads again after every paint result), so
// the proposed colour (the row's PENDING) and the applied one stay apart.
static int pal_current(const gtavi_catalog_entry* e, void* user, int32_t zone) {
  const int32_t i = pal_index(e);
  return i >= 0 && gtavi_paint_current_index(user, zone) == i;
}
// A family's chip: its middle colour (the family is sorted by lightness), so the families page
// reads as colour, not only as names. Before the families exist, no chip.
static uint32_t pal_family_color(const gtavi_catalog_category* c, void* user) {
  if (!s_grouped || !c || !c->count) {
    return GTAVI_COLOR_UNKNOWN;
  }
  return gtavi_paint_palette_color(user, pal_index(&s_entries[c->first + c->count / 2]));
}

static int pal_marked_primary(const gtavi_catalog_entry* e, void* user) {
  return pal_current(e, user, 0);
}
static int pal_marked_secondary(const gtavi_catalog_entry* e, void* user) {
  return pal_current(e, user, 1);
}
static int pal_marked_body(const gtavi_catalog_entry* e, void* user) {
  return pal_current(e, user, 2);
}
static int pal_marked_rim(const gtavi_catalog_entry* e, void* user) {
  return pal_current(e, user, 3);
}
static int pal_marked_accent(const gtavi_catalog_entry* e, void* user) {
  return pal_current(e, user, 4);
}

static void pal_activate_body(const gtavi_catalog_entry* e, void* user) {
  if (pal_index(e) >= 0) {
    gtavi_feature_paint_body(0, pal_index(e), user);
  }
}
static const char* pal_body_reason(int32_t i, void* user) {
  const char* why = gtavi_need_body_respray(user);
  if (why) {
    return why;
  }
  return i < 0 || !gtavi_paint_body_colour_tokens[i] ? "This color has no whole-car swatch" : 0;
}

static const char* pal_unavailable_body(const gtavi_catalog_entry* e, void* user) {
  return pal_body_reason(pal_index(e), user);
}

static void pal_activate_rim(const gtavi_catalog_entry* e, void* user) {
  if (pal_index(e) >= 0) {
    gtavi_feature_paint_rim(0, pal_index(e), user);
  }
}
static const char* pal_rim_reason(int32_t i, void* user) {
  const char* why = gtavi_need_rim_respray(user);
  if (why) {
    return why;
  }
  return i < 0 || !gtavi_rim_paint_tokens[i].parent ? "This color has no matching rim swatch" : 0;
}
static const char* pal_unavailable_rim(const gtavi_catalog_entry* e, void* user) {
  return pal_rim_reason(pal_index(e), user);
}

static void pal_activate_primary(const gtavi_catalog_entry* e, void* user) {
  if (pal_index(e) >= 0) {
    gtavi_feature_paint_primary(0, pal_index(e), user);
  }
}
static void pal_activate_secondary(const gtavi_catalog_entry* e, void* user) {
  if (pal_index(e) >= 0) {
    gtavi_feature_paint_secondary(0, pal_index(e), user);
  }
}
static void pal_activate_accent(const gtavi_catalog_entry* e, void* user) {
  if (pal_index(e) >= 0) {
    gtavi_feature_paint_accent(0, pal_index(e), user);
  }
}

// The zone's paint state, for the colour it was requested with (the request is per zone). A
// previewed colour that Cross keeps is no request, but is in flight like one.
static void pal_index_op(int32_t i, gtavi_op_state* out, void* user, int32_t kind) {
  if (i < 0) {
    return;
  }
  if (gtavi_paint_preview_kept(user, kind) == i) {
    out->status = GTAVI_STATUS_PENDING;
  } else if (gtavi_paint_last_index(user, kind) == i) {
    gtavi_paint_op(user, kind, out);
  }
}
static void pal_op(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user, int32_t kind) {
  pal_index_op(pal_index(e), out, user, kind);
}
static void pal_op_primary(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user) {
  pal_op(e, out, user, 0);
}
static void pal_op_secondary(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user) {
  pal_op(e, out, user, 1);
}
static void pal_op_accent(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user) {
  pal_op(e, out, user, GTAVI_PAINT_KIND_ACCENT_COLOUR);
}

// On the Quick Wheel a pinned colour needs the car read, as the open menu reads it for Favorites.
#define PAL_PIN_FLAGS (GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_PAINT)

gtavi_catalog gtavi_paint_palette_primary = {.title = "Primary Color",
                                             .categories = &k_all,
                                             .category_count = 1,
                                             .entries = s_entries,
                                             .entry_count = PAL_N,
                                             .activate = pal_activate_primary,
                                             .unavailable = pal_unavailable,
                                             .verb = "Paint",
                                             .page_id = 0x4310,
                                             .label_text = pal_label_text,
                                             .detail = pal_detail_primary,
                                             .category_hint = "Family",
                                             .strings = s_strings,
                                             .op = pal_op_primary,
                                             .marked = pal_marked_primary,
                                             .marked_note = "Current",
                                             .category_color = pal_family_color,
                                             .color = pal_color,
                                             .no_letters = 1,
                                             .prepare = pal_init,
                                             .pin_flags = PAL_PIN_FLAGS};
gtavi_catalog gtavi_paint_palette_secondary = {.title = "Secondary Color",
                                               .categories = &k_all,
                                               .category_count = 1,
                                               .entries = s_entries,
                                               .entry_count = PAL_N,
                                               .activate = pal_activate_secondary,
                                               .unavailable = pal_unavailable,
                                               .verb = "Paint",
                                               .page_id = 0x4320,
                                               .label_text = pal_label_text,
                                               .detail = pal_detail_secondary,
                                               .category_hint = "Family",
                                               .strings = s_strings,
                                               .op = pal_op_secondary,
                                               .marked = pal_marked_secondary,
                                               .marked_note = "Current",
                                               .category_color = pal_family_color,
                                               .color = pal_color,
                                               .no_letters = 1,
                                               .prepare = pal_init,
                                               .pin_flags = PAL_PIN_FLAGS};

gtavi_catalog gtavi_paint_palette_body = {.title = "Whole-Car Color",
                                         .categories = &k_all,
                                         .category_count = 1,
                                         .entries = s_entries,
                                         .entry_count = PAL_N,
                                         .activate = pal_activate_body,
                                         .unavailable = pal_unavailable_body,
                                         .verb = "Paint",
                                         .page_id = 0x4370,
                                         .label_text = pal_label_text,
                                         .detail = pal_detail_body,
                                         .category_hint = "Family",
                                         .strings = s_strings,
                                         .marked = pal_marked_body,
                                         .marked_note = "Current",
                                         .category_color = pal_family_color,
                                         .color = pal_color,
                                         .no_letters = 1,
                                         .no_pin = 1,
                                         .keep_recent = 1};

gtavi_catalog gtavi_paint_palette_rim = {.title = "Rim Color",
                                        .categories = &k_all,
                                        .category_count = 1,
                                        .entries = s_entries,
                                        .entry_count = PAL_N,
                                        .activate = pal_activate_rim,
                                        .unavailable = pal_unavailable_rim,
                                        .verb = "Paint",
                                        .page_id = 0x4390,
                                        .label_text = pal_label_text,
                                        .detail = pal_detail_rim,
                                        .category_hint = "Family",
                                        .strings = s_strings,
                                        .marked = pal_marked_rim,
                                        .marked_note = "Current",
                                        .category_color = pal_family_color,
                                        .color = pal_color,
                                        .no_letters = 1,
                                        .no_pin = 1,
                                        .keep_recent = 1};

gtavi_catalog gtavi_paint_palette_accent = {.title = "Roof & Trim Color",
                                            .categories = &k_all,
                                            .category_count = 1,
                                            .entries = s_entries,
                                            .entry_count = PAL_N,
                                            .activate = pal_activate_accent,
                                            .unavailable = pal_unavailable,
                                            .verb = "Paint",
                                            .page_id = 0x4710,
                                            .label_text = pal_label_text,
                                            .detail = pal_detail_accent,
                                            .category_hint = "Family",
                                            .strings = s_strings,
                                            .op = pal_op_accent,
                                            .marked = pal_marked_accent,
                                            .marked_note = "Current",
                                            .category_color = pal_family_color,
                                            .color = pal_color,
                                            .no_letters = 1,
                                            .no_pin = 1,
                                            .keep_recent = 1,
                                            .pin_flags = PAL_PIN_FLAGS};

// Group the palette into families once every colour is read: entries sorted by family (in the
// families' order) and inside each by pal_key; empty families are left out. Colours the game has
// none for go with the greys.
void gtavi_paint_palette_prepare(void* user) {
  pal_init();
  if (s_grouped || !gtavi_paint_palette_ready(user)) {
    return;  // (asking also starts the reads)
  }
  int32_t fam[PAL_N], key[PAL_N];
  uint32_t count[GTAVI_PAINT_FAM_COUNT] = {0};
  for (uint32_t i = 0; i < PAL_N; ++i) {
    const uint32_t c = gtavi_paint_palette_color(user, (int32_t)i);
    const int known = !(c & (GTAVI_COLOR_PENDING | GTAVI_COLOR_UNKNOWN));
    fam[i] = known ? gtavi_paint_family(c) : GTAVI_PAINT_FAM_GREY;
    key[i] = known ? pal_key(c, fam[i]) : 0x7fffffff;
    count[fam[i]]++;
  }
  // Insertion sort of the palette indices by (family, key, index): 250 entries, once.
  uint32_t order[PAL_N];
  for (uint32_t i = 0; i < PAL_N; ++i) {
    uint32_t j = i;
    while (j > 0 && (fam[order[j - 1]] > fam[i] ||
                     (fam[order[j - 1]] == fam[i] && key[order[j - 1]] > key[i]))) {
      order[j] = order[j - 1];
      --j;
    }
    order[j] = i;
  }
  uint32_t ncat = 0, first = 0;
  for (int f = 0; f < GTAVI_PAINT_FAM_COUNT; ++f) {
    if (!count[f]) {
      continue;
    }
    s_cats[ncat].name = k_family_names[f];
    s_cats[ncat].icon = 0;
    s_cats[ncat].flags = 0;
    s_cats[ncat].first = first;
    s_cats[ncat].count = count[f];
    for (uint32_t k = first; k < first + count[f]; ++k) {
      const uint32_t i = order[k];
      s_entries[k].id = i + 1;
      s_entries[k].label_hash = i + 1;
      s_entries[k].label = i * PAL_LABEL;
      s_entries[k].category = (uint16_t)ncat;
      s_entries[k].flags = 0;
      s_pal_entry[i] = (uint8_t)k;
    }
    first += count[f];
    ncat++;
  }
  gtavi_paint_palette_primary.categories = s_cats;
  gtavi_paint_palette_primary.category_count = ncat;
  gtavi_paint_palette_secondary.categories = s_cats;
  gtavi_paint_palette_secondary.category_count = ncat;
  gtavi_paint_palette_body.categories = s_cats;
  gtavi_paint_palette_body.category_count = ncat;
  gtavi_paint_palette_rim.categories = s_cats;
  gtavi_paint_palette_rim.category_count = ncat;
  gtavi_paint_palette_accent.categories = s_cats;
  gtavi_paint_palette_accent.category_count = ncat;
  s_grouped = 1;
}

// --- The colour picker ---
// One row per family. Left/Right moves through its colours as a proposal, drawn as the row's chip
// and a strip of neighbours on the card; Cross applies it through the palette catalog, with the
// same checks, request, state and Recent list as the browser. A row's value is the entry's index in
// s_entries, within its family's part, so the text and the card know the colour without knowing the
// row.

static int32_t s_pick_zone;                           // the zone the open picker paints
static int32_t s_pick_val[5][GTAVI_PAINT_FAM_COUNT];  // proposed entry per zone and family
static uint8_t s_pick_seeded[5];
static uint32_t s_pick_car_gen[5];    // sampled car generation per zone
static int32_t s_pick_last_now[5];    // last seen installed index + 1 (0 = none)
static uint8_t s_pick_waiting_fresh;  // 1 while genuinely waiting on fresh car/now read
static uint8_t s_pick_stay_quiet;     // 1 after car switch while open until player acts
static uint8_t s_pick_browsed;        // 1 once the player moved or pressed Cross
static int32_t s_pick_entry_sel;      // selection at entry / last auto-sync
static int32_t s_pick_entry_val;      // proposal value at s_pick_entry_sel
static gtavi_menu_item s_pick_ring[4];                // provider rows (menu_item.h contract)
static unsigned s_pick_next;
static const gtavi_menu_item k_pick_loading = {
    .kind = GTAVI_ITEM_INFO,
    .label = "Reading the game's colors",
    .flags = GTAVI_ITEM_SELECTABLE,
    .desc = "The families appear once all 250 colors are read (about a second)."};

static gtavi_catalog* pick_cat(void) {
  return s_pick_zone == 4   ? &gtavi_paint_palette_accent
         : s_pick_zone == 3 ? &gtavi_paint_palette_rim
         : s_pick_zone == 2 ? &gtavi_paint_palette_body
         : s_pick_zone      ? &gtavi_paint_palette_secondary
                            : &gtavi_paint_palette_primary;
}
static int32_t pick_kind(void) {
  return s_pick_zone == 4   ? GTAVI_PAINT_KIND_ACCENT_COLOUR
         : s_pick_zone == 3 ? GTAVI_PAINT_KIND_RIM_COLOUR
         : s_pick_zone == 2 ? GTAVI_PAINT_KIND_BODY_COLOUR
                            : s_pick_zone;
}
static const char* pick_zone_label(void) {
  return s_pick_zone == 4   ? "Roof & trim"
         : s_pick_zone == 3 ? "Rims"
         : s_pick_zone == 2 ? "Whole car"
         : s_pick_zone      ? "Trim (secondary)"
                            : "Body (primary)";
}
static int32_t pick_entry(const gtavi_menu_item* it) {
  return (it && it->value && *it->value >= 0 && *it->value < (int32_t)PAL_N) ? *it->value : -1;
}
// Recent colours: a first row when there are any (the zone's Recent list, kept between sessions).
// Its value counts into a copy taken when the page opens, because applying a colour moves it to the
// front of the list and the row must not shift under the player.
#define PICK_RECENT 8
static int32_t s_rec[PICK_RECENT];  // palette indices, most recent first
static int32_t s_rec_n;
static int32_t s_rec_val;
static uint32_t pick_recent_id(void) {
  return pick_cat()->page_id + 0x3fu;
}
static int pick_is_recent(const gtavi_menu_item* it) {
  return it && it->value == &s_rec_val;
}
static void pick_recent_snapshot(void) {
  uint32_t pg[GTAVI_CATALOG_RECENT_TOTAL], id[GTAVI_CATALOG_RECENT_TOTAL];
  const int n = gtavi_catalog_recent_export(pg, id, GTAVI_CATALOG_RECENT_TOTAL);
  s_rec_n = 0;
  for (int k = 0; k < n && s_rec_n < PICK_RECENT; ++k) {
    if (pg[k] == pick_cat()->page_id && id[k] >= 1 && id[k] <= PAL_N) {
      s_rec[s_rec_n++] = (int32_t)id[k] - 1;
    }
  }
  s_rec_val = 0;
}
static int32_t pick_index(const gtavi_menu_item* it) {
  if (pick_is_recent(it)) {
    return (s_rec_val >= 0 && s_rec_val < s_rec_n) ? s_rec[s_rec_val] : -1;
  }
  const int32_t k = pick_entry(it);
  return k < 0 ? -1 : pal_index(&s_entries[k]);
}

static const gtavi_menu_page* pick_page_of(int32_t z) {
  return z == 4   ? &gtavi_paint_picker_accent
         : z == 3 ? &gtavi_paint_picker_rim
         : z == 2 ? &gtavi_paint_picker_body
         : z      ? &gtavi_paint_picker_secondary
                  : &gtavi_paint_picker_primary;
}
static int32_t pick_recent_shown(void);
static int32_t pick_row_value(int32_t z, int32_t row) {
  const int32_t r = row - pick_recent_shown();
  if (r < 0) {
    return s_rec_val;
  }
  const uint32_t ncat = gtavi_paint_palette_primary.category_count;
  return (uint32_t)r < ncat ? s_pick_val[z][r] : -1;
}
static void pick_seed_middles(int32_t z) {
  const uint32_t ncat = gtavi_paint_palette_primary.category_count;
  for (uint32_t f = 0; f < ncat; ++f) {
    s_pick_val[z][f] = (int32_t)(s_cats[f].first + s_cats[f].count / 2);
  }
  s_pick_seeded[z] = 1;
}
static int32_t pick_apply_now(int32_t z, int32_t now) {
  if (!s_grouped || now < 0 || now >= (int32_t)PAL_N) {
    return -1;
  }
  const int32_t k = (int32_t)s_pal_entry[now];
  const int32_t fam = (int32_t)s_entries[k].category;
  s_pick_val[z][fam] = k;
  s_pick_last_now[z] = now + 1;
  return fam;
}
// An unknown shade has no safe passive preview. An explicit move can still propose one.
static int pick_waiting(void* user, int32_t z, int32_t now) {
  return now < 0 && (gtavi_paint_preview_enabled(user) || !gtavi_paint_current_sampled(user, z));
}
static int32_t pick_current_family(void* user) {
  const int32_t now = gtavi_paint_current_index(user, s_pick_zone);
  if (!s_grouped || now < 0 || now >= (int32_t)PAL_N) {
    return -1;
  }
  return (int32_t)s_entries[s_pal_entry[now]].category;
}
// Reuse the picker's remembered place in place so returning to a new car or externally repainted
// shade lands on Current without consuming memo_next slots and evicting unrelated pages.
static void pick_set_memo(void* user, const gtavi_menu_page* pg, uint32_t from_id, int32_t row) {
  gtavi_menu_core* core = user ? gtavi_core_of(user) : 0;
  if (!core || !pg) {
    return;
  }
  gtavi_menu_state* st = &core->state;
  for (int i = 0; i < GTAVI_MENU_MEMO; ++i) {
    if (st->memo[i].page == pg && (!from_id || st->memo[i].from == from_id)) {
      st->memo[i].selected = row;
      st->memo[i].scroll = 0;
      st->memo[i].row_id = 0;
    }
  }
}
static int32_t pick_expected_sel(void* user, const gtavi_menu_page* pg, uint32_t from_id) {
  gtavi_menu_core* core = user ? gtavi_core_of(user) : 0;
  const int32_t total = (int32_t)gtavi_paint_palette_primary.category_count + pick_recent_shown();
  if (!core || !pg || total <= 0) {
    return 0;
  }
  const gtavi_menu_state* st = &core->state;
  for (int i = 0; i < GTAVI_MENU_MEMO; ++i) {
    const gtavi_menu_memo* m = &st->memo[i];
    if (m->page == pg && m->from == from_id) {
      int32_t sel = m->selected < 0 ? 0 : (m->selected >= total ? total - 1 : m->selected);
      if (m->row_id) {
        const uint32_t rec_id = pick_recent_id();
        const uint32_t fam_base = pick_cat()->page_id + 0x40u;
        const int32_t off = pick_recent_shown();
        if (m->row_id == rec_id && off) {
          sel = 0;
        } else if (m->row_id >= fam_base &&
                   m->row_id - fam_base < gtavi_paint_palette_primary.category_count) {
          sel = (int32_t)(m->row_id - fam_base) + off;
        }
      }
      return sel;
    }
  }
  const int32_t f = pick_current_family(user);
  return f < 0 ? 0 : f + pick_recent_shown();
}
static void pick_note_entry(int32_t z, int32_t sel) {
  s_pick_entry_sel = sel;
  s_pick_entry_val = pick_row_value(z, sel);
}
static int pick_check_browsed(const gtavi_menu_state* st, int32_t z) {
  if (s_pick_browsed || !s_grouped || !st || !st->open || st->depth < 1 ||
      st->depth > GTAVI_MENU_MAX_DEPTH) {
    return s_pick_browsed;
  }
  const gtavi_menu_level* lv = &st->stack[st->depth - 1];
  if (lv->page != pick_page_of(z) || s_pick_entry_sel < 0) {
    return s_pick_browsed;
  }
  if (lv->selected != s_pick_entry_sel || pick_row_value(z, lv->selected) != s_pick_entry_val) {
    s_pick_browsed = 1;
  }
  return s_pick_browsed;
}
static void pick_land_car(void* user, int32_t z, const gtavi_menu_page* pg, uint32_t from_id,
                          uint32_t gen, int32_t now, int32_t* sel_out) {
  pick_seed_middles(z);
  s_pick_last_now[z] = 0;
  if (gen != 0) {
    s_pick_car_gen[z] = gen;
  }
  int32_t target = 0;
  if (now >= 0) {
    target = pick_apply_now(z, now) + pick_recent_shown();
  }
  s_pick_waiting_fresh = pick_waiting(user, z, now);
  if (sel_out) {
    *sel_out = target;
  }
  pick_set_memo(user, pg, from_id, target);
  pick_note_entry(z, target);
}

// The colour's name, or "Current" for the colour the car has now (the card's title names it; the
// long form collides with the row's arrows and chip).
static int pick_colour_text(int32_t i, char* buf, int cap, void* user) {
  if (i < 0 || i >= (int32_t)PAL_N || cap < PAL_LABEL) {
    buf[0] = 0;
    return 0;
  }
  if (gtavi_paint_current_index(user, s_pick_zone) == i) {
    return gtavi_tr_copy(buf, cap, "Current");
  }
  const char* s = PAL_NAME(i, user);
  return pal_copy_fit(buf, cap, s);
}
static int pick_value_text(int32_t v, char* buf, int cap, void* user) {
  return pick_colour_text((v >= 0 && v < (int32_t)PAL_N) ? pal_index(&s_entries[v]) : -1, buf, cap,
                          user);
}
static int pick_recent_text(int32_t v, char* buf, int cap, void* user) {
  return pick_colour_text((v >= 0 && v < s_rec_n) ? s_rec[v] : -1, buf, cap, user);
}
static uint32_t pick_swatch(const gtavi_menu_item* it, void* user) {
  const int32_t i = pick_index(it);
  return i < 0 ? GTAVI_COLOR_UNKNOWN : gtavi_paint_palette_color(user, i);
}
// The zone's request shows on the row only while it proposes the colour that was requested.
static void pick_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  pal_index_op(pick_index(it), out, user, pick_kind());
}
// One paint at a time per zone: another colour waits until the one in flight lands.
static const char* pick_reason(const gtavi_menu_item* it, void* user) {
  // The worker may have sampled a different car since this row was drawn. Cross
  // precedes idle selection settlement and must not apply the previous car's proposal.
  const uint32_t gen = gtavi_paint_car_generation(user);
  if (!gen || gen != s_pick_car_gen[s_pick_zone]) {
    return "Reading the vehicle";
  }
  gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  gtavi_paint_op(user, pick_kind(), &o);
  const int32_t i = pick_index(it);
  if (s_pick_zone == 3) {
    return pal_rim_reason(i, user);
  }
  if (s_pick_zone == 2) {
    return pal_body_reason(i, user);
  }
  const char* blocked = gtavi_paint_preview_block(user, s_pick_zone);
  if (blocked && gtavi_paint_preview_state(user, s_pick_zone, 0, 0, 0) != GTAVI_PPV_UNRESOLVED) {
    return blocked;
  }
  return (gtavi_op_busy(o.status) && gtavi_paint_last_index(user, pick_kind()) != i)
             ? "Another color is being applied. Wait for it to finish"
             : 0;
}
static void pick_apply(int row, int32_t v, void* user) {
  (void)row;
  if (v >= 0 && v < (int32_t)PAL_N) {
    s_pick_browsed = 1;
    gtavi_catalog_activate(pick_cat()->page_id, s_entries[v].id, user);
  }
}
static void pick_recent_apply(int row, int32_t v, void* user) {
  (void)row;
  if (v >= 0 && v < s_rec_n) {
    s_pick_browsed = 1;
    gtavi_catalog_activate(pick_cat()->page_id, (uint32_t)s_rec[v] + 1u, user);
  }
}
static const char* pick_describe(const gtavi_menu_item* it, void* user) {
  const int32_t i = pick_index(it);
  if (s_pick_zone == 4) {
    return "Left/Right browses the family; the car keeps its color. Cross applies it to the roof "
           "and trim.";
  }
  if (s_pick_zone == 3) {
    return "Choose one color for the paintable areas of the rims. The rim layout controls where it shows.";
  }
  if (s_pick_zone == 2) {
    return "Choose a color for the body and trim. Roof materials are under Panel Paint.";
  }
  const int pv = gtavi_paint_preview_enabled(user) != 0;
  if (i >= 0 && gtavi_paint_current_index(user, s_pick_zone) == i) {
    return pv ? "This is the color on your car now. Left/Right tries the family's colors on the "
                "car."
              : "This is the color on your car now. Left/Right browses the family.";
  }
  if (pv) {
    return "Left/Right tries the family's colors on the car; Cross keeps one. Leaving puts back "
           "the "
           "color it had.";
  }
  return s_pick_zone ? "Left/Right browses the family; the car keeps its color. Cross applies it "
                       "to the trim."
                     : "Left/Right browses the family; the car keeps its color. Cross applies it "
                       "to the body.";
}

// "This color" on a card: the player's own change first, then a preview's, then the car's.
static const char* pick_state(void* user, int32_t i, int32_t now) {
  gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  if (gtavi_paint_last_index(user, pick_kind()) == i) {
    gtavi_paint_op(user, pick_kind(), &o);
  }
  int32_t on = -1;
  const int pv = gtavi_paint_preview_state(user, s_pick_zone, &on, 0, 0) == GTAVI_PPV_ON;
  return gtavi_op_busy(o.status)                                  ? "Being installed"
         : pv && on == i && now != i                              ? "Previewing"
         : pv && gtavi_paint_preview_sent(user, s_pick_zone) == i ? "Being shown"
         : now == i || ((s_pick_zone == 2 || s_pick_zone == 3) && o.status == GTAVI_STATUS_DONE)
             ? "Installed"
         : o.status == GTAVI_STATUS_FAILED                        ? "Not installed (failed)"
                                                                  : "Preview only";
}

// The card: the proposed colour, a strip of its neighbours in the family (the proposal outlined,
// the colour on the car checked), its place, what the car has now and what Cross would do.
#define PICK_STRIP GTAVI_DETAIL_SWATCHES
static int pick_recent_detail(const gtavi_menu_item* it, gtavi_detail* d, void* user);
_Static_assert(GTAVI_PAINT_NAME_COUNT == GTAVI_PAINT_TYPE_COUNT, "a name slot for every finish");
int gtavi_paint_finish_in_shop(int32_t i) {
  return i >= 0 && i < GTAVI_PAINT_TYPE_COUNT && gtavi_paint_type_in_shop[i];
}
GTAVI_OUTLINE int gtavi_paint_finish_named(int32_t i) {
  return i >= 0 && i < GTAVI_PAINT_TYPE_COUNT &&
         (gtavi_paint_type_keys[i] || gtavi_paint_type_names[i]);
}
int gtavi_paint_finish_name(int32_t i, char* buf, int cap, void* user) {
  if (cap <= 0) {
    return 0;
  }
  buf[0] = 0;
  if (i < 0 || i >= GTAVI_PAINT_TYPE_COUNT) {
    return 0;
  }
  const uint8_t f = gtavi_paint_type_kinds[i];
  const char* game = gtavi_paint_game_name(user, gtavi_paint_type_keys[i]);
  if (game) {
    return pal_copy_fit(buf, cap, game);
  }
  if (gtavi_paint_type_names[i]) {
    return gtavi_str_copy(buf, cap, gtavi_paint_type_names[i]);
  }
  if (f & GTAVI_PAINT_TYPE_F_DEFAULT) {
    return gtavi_tr_copy(buf, cap, "Default");
  }
  const uint8_t group = f & (GTAVI_PAINT_TYPE_F_MATERIAL | GTAVI_PAINT_TYPE_F_DEFAULT);
  uint32_t n = 0;
  // Keep the unnamed finishes first in each numbering, even without game text.
  // Keyed finishes keep their own numbers while their labels are unavailable.
  const int keyed = gtavi_paint_finish_named(i);
  for (int32_t j = 0; j < GTAVI_PAINT_TYPE_COUNT; ++j) {
    const int named = gtavi_paint_finish_named(j);
    n += (named == keyed ? j <= i : !named) &&
         (gtavi_paint_type_kinds[j] & (GTAVI_PAINT_TYPE_F_MATERIAL | GTAVI_PAINT_TYPE_F_DEFAULT)) ==
             group;
  }
  const int k =
      gtavi_tr_copy(buf, cap, (f & GTAVI_PAINT_TYPE_F_MATERIAL) ? "Material " : "Finish ");
  if (cap - k < 11) {  // room for any uint32_t and the terminator
    return k;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf + k, cap - k);
  gtavi_put_uint(&w, n, 0);
  return k + w.len;
}
int gtavi_rim_finish_name(int32_t i, char* buf, int cap, void* user) {
  if (!buf || cap <= 0) {
    return 0;
  }
  buf[0] = 0;
  if (i < 0 || i >= GTAVI_RIM_FINISH_NAME_COUNT) {
    return 0;
  }
  const char* game = gtavi_paint_game_name(user, gtavi_rim_finish_text_keys[i]);
  if (game) {
    return pal_copy_fit(buf, cap, game);
  }
  if (gtavi_rim_finish_names[i]) {
    return gtavi_str_copy(buf, cap, gtavi_rim_finish_names[i]);
  }
  const int k = gtavi_tr_copy(buf, cap, "Finish ");
  if (cap - k < 11) {
    return k;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf + k, cap - k);
  gtavi_put_uint(&w, (uint32_t)i + 1u, 0);
  return k + w.len;
}
// The colour cards' Finish field: the zone's finish now, by name (nothing while unread). Returns
// whether that finish covers the colour (a material the game data marks NO_COLOUR), so the card can
// say the car shows the finish rather than the colour.
static int pick_finish_field(gtavi_detail* d, void* user) {
  if (s_pick_zone == 3) {
    const int32_t rf = gtavi_paint_finish_current_index(user, 4);
    if (rf < 0 || rf >= GTAVI_RIM_FINISH_NAME_COUNT) {
      return 0;
    }
    char name[GTAVI_DETAIL_VALUE];
    gtavi_rim_finish_name(rf, name, (int)sizeof(name), user);
    gtavi_detail_field_add(d, "Finish", name);
    return 0;
  }
  const int32_t fzone = s_pick_zone == 4 ? 3 : s_pick_zone;
  const int32_t f = gtavi_paint_finish_current_index(user, fzone);
  if (f < 0 || f >= GTAVI_PAINT_TYPE_COUNT) {
    return 0;
  }
  char name[GTAVI_DETAIL_VALUE];
  gtavi_paint_finish_name(f, name, (int)sizeof(name), user);
  gtavi_detail_field_add(d, "Finish", name);
  return !!(gtavi_paint_type_kinds[f] & GTAVI_PAINT_TYPE_F_NO_COLOUR);
}
static void pick_installed(gtavi_detail* d, void* user, int32_t now) {
  if (now >= 0) {
    gtavi_detail_field_add(d, "Installed", PAL_NAME(now, user));
  } else if (s_pick_zone < 2) {
    if (gtavi_need_paint(user)) {
      gtavi_detail_word_add(d, "Installed", "No car to read");
    } else if (gtavi_paint_current_sampled(user, s_pick_zone)) {
      gtavi_detail_word_add(d, "Installed", "Unknown color");
    } else {
      gtavi_detail_word_add(d, "Installed", "Being read");
    }
  }
}
static int pick_detail(const gtavi_menu_item* it, gtavi_detail* d, void* user) {
  if (pick_is_recent(it)) {
    return pick_recent_detail(it, d, user);
  }
  const int32_t k = pick_entry(it);
  if (k < 0) {
    return 0;
  }
  const gtavi_catalog_category* fam = &s_cats[s_entries[k].category];
  const int32_t i = pal_index(&s_entries[k]);
  const int32_t now = gtavi_paint_current_index(user, s_pick_zone);
  const char* zone = pick_zone_label();
  char sub[GTAVI_DETAIL_SUBTITLE];
  int n = 0;
  for (const char* c = fam->name; *c && n < (int)sizeof(sub) - 1; ++c) {
    sub[n++] = *c;
  }
  sub[n] = 0;
  gtavi_detail_text(d, PAL_NAME(i, user), sub, 0);
  // Neighbours: centred on the proposal, shifted at the family's ends.
  const int32_t first = (int32_t)fam->first, count = (int32_t)fam->count;
  int32_t lo = k - PICK_STRIP / 2;
  lo = lo + PICK_STRIP > first + count ? first + count - PICK_STRIP : lo;
  lo = lo < first ? first : lo;
  for (int32_t j = lo; j < first + count && d->swatch_count < PICK_STRIP; ++j) {
    const int32_t pj = pal_index(&s_entries[j]);
    if (j == k) {
      d->swatch_sel = (uint8_t)(d->swatch_count + 1);
    }
    if (pj == now) {
      d->swatch_mark |= (uint8_t)(1u << d->swatch_count);
    }
    gtavi_detail_swatch_add(d, gtavi_paint_palette_color(user, pj));
  }
  char place[24];  // "4 of 23"
  gtavi_writer w;
  gtavi_writer_init(&w, place, (int)sizeof(place));
  const gtavi_arg a[2] = {GTAVI_ARG_INT((int32_t)(k - first) + 1), GTAVI_ARG_INT((int32_t)count)};
  gtavi_put_fmt(&w, "{0} of {1}", a, 2);
  gtavi_detail_field_add(d, "In this family", place);
  gtavi_detail_word_add(d, "Paints", zone);
  pick_installed(d, user, now);
  gtavi_detail_word_add(d, "This color", pick_state(user, i, now));
  int32_t on = -1, back = -1;
  const int32_t pv = gtavi_paint_preview_state(user, s_pick_zone, &on, &back, 0);
  char said[GTAVI_DETAIL_BODY];
  const char* line;
  const int finish_covers = pick_finish_field(d, user);
  if (s_pick_zone == 3) {
    line = "Cross applies this color to the rims. The layout controls where it shows.";
  } else if (finish_covers) {  // a material that covers the colour
    line = now == i ? "Installed, but the finish covers the color: the car shows the finish. "
                      "Change the finish to see it."
                    : "The finish covers the color: Cross installs it, but the car shows the "
                      "finish until you change it.";
  } else if (pv == GTAVI_PPV_ON && now != i && on == i) {
    // The colour that goes back is named (it is what Installed shows while a preview is on).
    char* w = said;
    char* const end = said + sizeof said - 2;
    for (const char* c = gtavi_tr("On the car as a preview: Cross keeps it, leaving puts back ");
         *c && w < end; ++c) {
      *w++ = *c;
    }
    for (const char* c = back >= 0 ? PAL_NAME(back, user) : gtavi_tr("the color it had");
         *c && w < end; ++c) {
      *w++ = *c;
    }
    *w++ = '.';
    *w = 0;
    line = said;
  } else if (pv == GTAVI_PPV_ON && now != i) {  // on its way, or not confirmed: say neither
    line = "Cross installs this color. Leaving the list keeps the installed one.";
  } else if (pv == GTAVI_PPV_ENDING || pv == GTAVI_PPV_REVERT) {
    line = "Putting back the color";
  } else if (pv == GTAVI_PPV_UNRESOLVED) {
    line = "The previewed color may still be on the car";
  } else {
    line = now == i ? "The game reports this color installed. The finish and other paint layers "
                      "can still change how the car looks."
                    : "Only this card shows it: the car is repainted when you press Cross.";
  }
  gtavi_detail_text(d, 0, 0, line);
  return 1;
}

// The Recent row's card: the colours in the order picked, the proposal outlined, the colour on the
// car checked, and the same state line as a family's card.
static int pick_recent_detail(const gtavi_menu_item* it, gtavi_detail* d, void* user) {
  const int32_t i = pick_index(it);
  if (i < 0) {
    return 0;
  }
  const int32_t now = gtavi_paint_current_index(user, s_pick_zone);
  gtavi_detail_text(d, PAL_NAME(i, user), "Recent", 0);
  int32_t lo = s_rec_val - PICK_STRIP / 2;
  lo = lo + PICK_STRIP > s_rec_n ? s_rec_n - PICK_STRIP : lo;
  lo = lo < 0 ? 0 : lo;
  for (int32_t j = lo; j < s_rec_n && d->swatch_count < PICK_STRIP; ++j) {
    if (j == s_rec_val) {
      d->swatch_sel = (uint8_t)(d->swatch_count + 1);
    }
    if (s_rec[j] == now) {
      d->swatch_mark |= (uint8_t)(1u << d->swatch_count);
    }
    gtavi_detail_swatch_add(d, gtavi_paint_palette_color(user, s_rec[j]));
  }
  gtavi_detail_word_add(d, "Paints", pick_zone_label());
  pick_installed(d, user, now);
  gtavi_detail_word_add(d, "This color", pick_state(user, i, now));
  gtavi_detail_text(d, 0, 0,
                    pick_finish_field(d, user)
                        ? "Colors you applied here, newest first. The finish covers the color: "
                          "the car shows the finish until you change it."
                        : "Colors you applied here, newest first. Cross applies this one.");
  return 1;
}

static int32_t pick_recent_shown(void) {
  return s_grouped && s_rec_n > 0;
}
static int32_t pick_count(void* user) {
  gtavi_paint_palette_prepare(user);
  // Grouping may complete after entry. Initialize usable rows, but leave Current
  // unconsumed until the selection and proposal can settle together in pick_sync.
  if (s_grouped && !s_pick_seeded[s_pick_zone]) {
    pick_seed_middles(s_pick_zone);
    pick_note_entry(s_pick_zone, 0);
  }
  return s_grouped ? (int32_t)gtavi_paint_palette_primary.category_count + pick_recent_shown() : 1;
}
static const gtavi_menu_item* pick_row(int32_t r, void* user) {
  (void)user;
  if (!s_grouped) {
    return &k_pick_loading;
  }
  gtavi_menu_item* it = &s_pick_ring[s_pick_next++ & 3u];
  if (pick_recent_shown() && r == 0) {
    *it = (gtavi_menu_item){
        .kind = GTAVI_ITEM_ACTION,
        .label = "Recent",
        .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_SAVED_IN(GTAVI_CATALOG_RECENT_FILE),
        .value = &s_rec_val,
        .min = 0,
        .max = s_rec_n - 1,
        .step = 1,
        .on_change = pick_recent_apply,
        .id = pick_recent_id(),
        .verb = "Apply",
        .unavailable = gtavi_need_paint,
        .reason = pick_reason,
        .value_text = pick_recent_text,
        .detail = pick_detail,
        .op = pick_op,
        .swatch = pick_swatch,
        .desc = "Colors you applied here, newest first. Left/Right browses; Cross applies.",
    };
    return it;
  }
  r -= pick_recent_shown();
  const uint32_t ncat = gtavi_paint_palette_primary.category_count;
  const uint32_t f = (uint32_t)r < ncat ? (uint32_t)r : 0;
  *it = (gtavi_menu_item){
      .kind = GTAVI_ITEM_ACTION,
      .label = s_cats[f].name,
      .flags = GTAVI_ITEM_NO_PIN,
      .value = &s_pick_val[s_pick_zone][f],
      .min = (int32_t)s_cats[f].first,
      .max = (int32_t)(s_cats[f].first + s_cats[f].count - 1),
      .step = 1,
      .on_change = pick_apply,
      .id = pick_cat()->page_id + 0x40u + f,
      .verb = "Apply",
      .unavailable = gtavi_need_paint,
      .reason = pick_reason,
      .value_text = pick_value_text,
      .detail = pick_detail,
      .op = pick_op,
      .describe = pick_describe,
      .swatch = pick_swatch,
      .desc =
          "Left/Right browses the family; the car keeps its color. Cross applies it to the "
          "body.",
  };
  return it;
}
static int32_t pick_first_row(void* user) {
  const int32_t f = pick_current_family(user);
  return f < 0 ? 0 : f + pick_recent_shown();  // the car's family, below Recent when shown
}
static void pick_open(int32_t z, const gtavi_menu_item* from, void* user) {
  s_pick_zone = z;
  // A colour preview reads its own opening pair and latches a refused lookup.
  if (z >= GTAVI_PAINT_ZONES || !gtavi_paint_preview_enabled(user)) {
    gtavi_paint_refresh_on_open(from, user);
  }
  pal_init();
  gtavi_paint_palette_prepare(user);
  pick_recent_snapshot();
  s_pick_browsed = 0;
  s_pick_waiting_fresh = 0;
  s_pick_stay_quiet = 0;
  s_pick_entry_sel = -1;
  s_pick_entry_val = -1;
  if (!s_grouped) {
    return;
  }
  const gtavi_menu_page* pg = pick_page_of(z);
  const uint32_t from_id = from ? from->id : 0;
  const uint32_t gen = gtavi_paint_car_generation(user);
  const int32_t now = gtavi_paint_current_index(user, z);
  const int32_t prev_now = s_pick_last_now[z] - 1;
  const int new_car = gen != 0 && s_pick_car_gen[z] != 0 && gen != s_pick_car_gen[z];
  if (!s_pick_seeded[z] || new_car) {
    pick_land_car(user, z, pg, from_id, gen, now, 0);
    return;
  }
  if (gen != 0 && !s_pick_car_gen[z]) {
    s_pick_car_gen[z] = gen;
  }
  if (gen == 0) {
    s_pick_waiting_fresh = 1;
    pick_note_entry(z, pick_expected_sel(user, pg, from_id));
    return;
  }
  if (now >= 0 && now != prev_now) {
    const int32_t target = pick_apply_now(z, now) + pick_recent_shown();
    pick_set_memo(user, pg, from_id, target);
    pick_note_entry(z, target);
    return;
  }
  s_pick_waiting_fresh = pick_waiting(user, z, now);
  pick_note_entry(z, pick_expected_sel(user, pg, from_id));
}
// Idle-step sync (runs once per step when res.action == GTAVI_MENU_ACT_NONE, right before
// settle_selection updates scroll and anchor_note). Always returns 0 (never closes the page).
static int pick_sync(void* user) {
  gtavi_menu_core* core = user ? gtavi_core_of(user) : 0;
  if (!core || !s_grouped || !core->state.open || core->state.depth < 1 ||
      core->state.depth > GTAVI_MENU_MAX_DEPTH) {
    return 0;
  }
  gtavi_menu_state* st = &core->state;
  gtavi_menu_level* lv = &st->stack[st->depth - 1];
  const int32_t z = s_pick_zone;
  const gtavi_menu_page* pg = pick_page_of(z);
  if (lv->page != pg) {
    return 0;
  }
  if (!s_pick_seeded[z]) {
    pick_seed_middles(z);
  }
  if (s_pick_entry_sel < 0) {
    pick_note_entry(z, lv->selected);
  }
  (void)pick_check_browsed(st, z);
  const uint32_t gen = gtavi_paint_car_generation(user);
  const int32_t now = gtavi_paint_current_index(user, z);
  const int32_t prev_now = s_pick_last_now[z] - 1;
  if (gen != 0 && s_pick_car_gen[z] != 0 && gen != s_pick_car_gen[z]) {
    s_pick_browsed = 0;
    s_pick_stay_quiet = 1;  // car switched while open: do not auto-open preview until player acts
    pick_land_car(user, z, pg, lv->from, gen, now, &lv->selected);
    return 0;
  }
  if (gen != 0 && !s_pick_car_gen[z]) {
    s_pick_car_gen[z] = gen;
  }
  if (now >= 0 && now != prev_now) {
    if (!s_pick_browsed) {
      const int32_t target = pick_apply_now(z, now) + pick_recent_shown();
      lv->selected = target;
      pick_set_memo(user, pg, lv->from, target);
      pick_note_entry(z, target);
    } else if (prev_now < 0) {
      // First sample after intentional browsing: preserve that choice on the next visit.
      s_pick_last_now[z] = now + 1;
    }
  }
  s_pick_waiting_fresh = pick_waiting(user, z, now);
  return 0;
}
static void pick_open_primary(const gtavi_menu_item* from, void* user) {
  pick_open(0, from, user);
}
static void pick_open_secondary(const gtavi_menu_item* from, void* user) {
  pick_open(1, from, user);
}
static void pick_open_body(const gtavi_menu_item* from, void* user) {
  pick_open(2, from, user);
}
static void pick_open_rim(const gtavi_menu_item* from, void* user) {
  pick_open(3, from, user);
}
static void pick_open_accent(const gtavi_menu_item* from, void* user) {
  pick_open(4, from, user);
}
const gtavi_menu_page gtavi_paint_picker_accent = {.title = "Roof & Trim Color",
                                                   .crumb = "Roof & Trim",
                                                   .id = 0x43a0,
                                                   .on_open = pick_open_accent,
                                                   .count = pick_count,
                                                   .row = pick_row,
                                                   .first_row = pick_first_row,
                                                   .close_now = pick_sync};
const gtavi_menu_page gtavi_paint_picker_rim = {.title = "Rim Color",
                                                .crumb = "Rim Color",
                                                .id = 0x4380,
                                                .on_open = pick_open_rim,
                                                .count = pick_count,
                                                .row = pick_row,
                                                .first_row = pick_first_row,
                                                .close_now = pick_sync};
const gtavi_menu_page gtavi_paint_picker_body = {.title = "Whole-Car Color",
                                                 .crumb = "Whole Car",
                                                 .id = 0x4360,
                                                 .on_open = pick_open_body,
                                                 .count = pick_count,
                                                 .row = pick_row,
                                                 .first_row = pick_first_row,
                                                 .close_now = pick_sync};
const gtavi_menu_page gtavi_paint_picker_primary = {.title = "Primary Color",
                                                    .crumb = "Primary",
                                                    .id = 0x4330,
                                                    .on_open = pick_open_primary,
                                                    .count = pick_count,
                                                    .row = pick_row,
                                                    .first_row = pick_first_row,
                                                    .close_now = pick_sync};
const gtavi_menu_page gtavi_paint_picker_secondary = {.title = "Secondary Color",
                                                      .crumb = "Secondary",
                                                      .id = 0x4340,
                                                      .on_open = pick_open_secondary,
                                                      .count = pick_count,
                                                      .row = pick_row,
                                                      .first_row = pick_first_row,
                                                      .close_now = pick_sync};

// A press belongs to this picker even if a new vehicle sample invalidates its hover.
int32_t gtavi_paint_picker_zone(const gtavi_menu_state* st) {
  if (!st || !st->open || st->depth < 1 || st->depth > GTAVI_MENU_MAX_DEPTH || st->wheel ||
      st->confirm != GTAVI_CONFIRM_NONE || !s_grouped) {
    return -1;
  }
  const gtavi_menu_level* top = &st->stack[st->depth - 1];
  if (top->page == &gtavi_paint_picker_primary) {
    return 0;
  }
  return top->page == &gtavi_paint_picker_secondary ? 1 : -1;
}

// Preview only a proposal belonging to this car. Leaving the picker (including a
// confirmation or Quick Wheel) and an unsettled vehicle switch both end the hover.
int32_t gtavi_paint_picker_target(const gtavi_menu_state* st, int32_t* zone) {
  if (zone) {
    *zone = -1;
  }
  const int32_t z = gtavi_paint_picker_zone(st);
  if (z < 0) {
    return -1;
  }
  int browsed = 0;
  if (st->user) {
    const uint32_t gen = gtavi_paint_car_generation(st->user);
    if (!gen || gen != s_pick_car_gen[z]) {
      return -1;
    }
    browsed = pick_check_browsed(st, z);
    if (!browsed && s_pick_stay_quiet) {
      return -1;
    }
  }
  if (zone) {
    *zone = z;
  }
  if (st->user && !browsed) {
    if (s_pick_waiting_fresh) {
      return -1;
    }
    const int32_t now = gtavi_paint_current_index(st->user, z);
    // The row can still show a colour browsed on an earlier visit. Until the player moves, only the
    // car's own colour is previewed.
    if (gtavi_paint_preview_enabled(st->user)) {
      return now == s_pick_last_now[z] - 1 ? now : -1;
    }
    if (now >= 0 && now != s_pick_last_now[z] - 1) {
      return -1;
    }
  }
  const int32_t r = st->stack[st->depth - 1].selected - pick_recent_shown();
  int32_t i = -1;
  if (r < 0) {
    i = (s_rec_val >= 0 && s_rec_val < s_rec_n) ? s_rec[s_rec_val] : -1;
  } else if ((uint32_t)r < gtavi_paint_palette_primary.category_count) {
    const int32_t k = s_pick_val[z][r];
    i = (k >= 0 && k < (int32_t)PAL_N) ? pal_index(&s_entries[k]) : -1;
  }
  return i;
}
