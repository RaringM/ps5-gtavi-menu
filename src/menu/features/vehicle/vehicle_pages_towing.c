// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Vehicle > Towing: builds the pages of what can tow or carry what, and Hitch a Trailer.

#include "vehicle_pages_towing.h"
#include "menu/ui/menu_catalog.h"

#include "generated/catalog_towing.h"
#include "menu/core/worker_access.h"
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/mod_shop/mod_shop_pages_parts.h"  // GTAVI_PARTS_FROM_TOW_HITCH: Fit a Tow Hitch opens Parts on that slot
#include "menu/features/teleport/teleport_pages_places.h"  // distances in the chosen units
#include "menu/features/vehicle/vehicle.h"
#include "menu/ui/menu_detail.h"
#include "menu/ui/menu_format.h"
#include "menu/ui/menu_scene.h"  // GTAVI_SCENE_DESC

// Pages, by level: 0 = Towing (the vehicle you drive), 1 and 2 = a peer's own list. Level 2's peers
// do not open further. All Carriers opens level 1.
#define TOW_LEVELS 3
#define TOW_RING 4  // a provider row is valid until the next row() call on its page
#define TOW_NAME 40
#define TOW_LABEL 56  // a heading: "Tows: Needs Ambient Style Towing Gooseneck"
#define TOW_NOTE 24
#define TOW_DESC GTAVI_SCENE_DESC  // a hitch row can carry two notes after its text
// Fixed rows (bit 30 clear: never a link row's id)
#define TOW_ID_BASE GTAVI_ID_RANGE(0x00c40000u, 0x00c4ffffu, "a towing row")
#define TOW_ID_SUBJECT (TOW_ID_BASE + 0x10u)  // + level
#define TOW_ID_NOTHING (TOW_ID_BASE + 0x20u)  // + level
#define TOW_ID_CARRIERS (TOW_ID_BASE + 0x30u)
// Level 0's towing rows before All Carriers: Trailer, Tow Hitch, [Hitch Your Trailer], Detach
// Trailer, Hitch a Trailer, [Fit a Tow Hitch] (tow_fixed: the bracketed rows only when they apply).
#define TOW_FIXED_MAX 7

typedef struct {
  uint64_t model;   // the model this list is for (0 = none yet: on foot or not read)
  int32_t index;    // its gtavi_tow_models index, -1 = the data names no such model
  uint32_t groups;  // (relation, recipe) groups among its links
  uint16_t start[GTAVI_TOW_GROUPS_MAX + 1];  // absolute link index of each group; [groups] = end
  char title[TOW_NAME];
} tow_subject;

typedef struct {
  gtavi_menu_item item;
  char label[TOW_LABEL];
  char note[TOW_NOTE];
  char desc[TOW_DESC];
} tow_slot;

static tow_subject s_tow_subject[TOW_LEVELS];
static tow_slot s_tow_ring[TOW_LEVELS + 2][TOW_RING];  // then All Carriers', then Hitch's
static uint32_t s_tow_ring_next[TOW_LEVELS + 2];
static int32_t s_tow_level_of[TOW_LEVELS] = {0, 1,
                                             2};  // bound to each subject row: value = its level
static uint8_t
    s_tow_carriers[GTAVI_TOW_CARRIER_COUNT];  // model indices by key (built on first use)
static uint32_t s_tow_carrier_count;

// --- Small text helpers (freestanding: no libc). ---

static int tow_strcmp(const char* a, const char* b) {
  while (*a && *a == *b) {
    ++a;
    ++b;
  }
  return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

// A readable fallback from the key alone, as the vehicle catalog's: "trailerboats1" ->
// "Trailerboats 1".
static void tow_fallback(char* out, int cap, const char* key) {
  int n = 0;
  for (int i = 0; key[i] && n < cap - 2; ++i) {
    char c = key[i];
    const int digit = c >= '0' && c <= '9';
    if (digit && i > 0 && n > 0 && ((key[i - 1] | 0x20) >= 'a' && (key[i - 1] | 0x20) <= 'z')) {
      int rest = i;  // a space only before a trailing run of digits
      while (key[rest] >= '0' && key[rest] <= '9') {
        ++rest;
      }
      if (!key[rest]) {
        out[n++] = ' ';
      }
    }
    if (i == 0 && c >= 'a' && c <= 'z') {
      c = (char)(c - 'a' + 'A');
    }
    out[n++] = c;
  }
  out[n] = 0;
}

// The display name of a model: the game's name (the vehicle catalog's for a listed vehicle, else
// the game's text for joaat(key)), else the fallback from the key, else "Unlisted model".
static void tow_name(void* user, uint64_t model, int32_t k, char* out, int cap) {
  const char* t = gtavi_vehicle_model_name(user, model);
  if (!t && k >= 0) {
    t = gtavi_worker_label_text((gtavi_worker_mem*)user,
                                gtavi_joaat(gtavi_tow_key((uint32_t)k), ~0u));
  }
  if (t) {
    gtavi_str_copy(out, cap, t);
  } else if (k >= 0) {
    tow_fallback(out, cap, gtavi_tow_key((uint32_t)k));
  } else {
    gtavi_tr_copy(out, cap, "Unlisted model");
  }
}

// --- Links. ---

static uint32_t tow_group_key(uint32_t l) {
  return (uint32_t)(gtavi_tow_links[l].flags & GTAVI_TOW_CARGO) |
         ((uint32_t)gtavi_tow_links[l].recipe << 8);
}

static uint32_t tow_fnv(uint32_t h, uint64_t v, int bytes) {
  for (int i = 0; i < bytes; ++i) {
    h = (h ^ (uint32_t)((v >> (8 * i)) & 0xffu)) * 16777619u;
  }
  return h;
}

uint32_t gtavi_towing_link_id(uint64_t carrier, uint32_t link) {
  if (link >= GTAVI_TOW_LINK_COUNT) {
    return 0;
  }
  const gtavi_tow_link* l = &gtavi_tow_links[link];
  const uint32_t recipe = l->recipe ? gtavi_tow_recipe_keys[l->recipe - 1] : 0;
  uint32_t h = tow_fnv(2166136261u, carrier, 8);
  h = tow_fnv(h, gtavi_tow_models[l->peer], 8);
  h = tow_fnv(h, recipe, 4);
  h = tow_fnv(h, l->flags, 1);
  return (h & 0x3fffffffu) | 0x40000000u;
}

static void tow_bind(tow_subject* s, uint64_t model) {
  s->model = model;
  s->index = gtavi_tow_model_index(model);
  s->groups = 0;
  s->start[0] = 0;
  if (s->index < 0) {
    return;
  }
  const uint32_t a = gtavi_tow_model_links[s->index];
  const uint32_t b = gtavi_tow_model_links[s->index + 1];
  uint32_t end = b;
  for (uint32_t l = a; l < b; ++l) {
    if (l == a || tow_group_key(l) != tow_group_key(l - 1)) {
      if (s->groups == GTAVI_TOW_GROUPS_MAX) {
        end = l;  // never with the shipped data (the generator caps groups); listed short, not
                  // mislabeled
        break;
      }
      s->start[s->groups++] = (uint16_t)l;
    }
  }
  s->start[s->groups] = (uint16_t)end;
}

// What model k lists: distinct peers it tows and carries, and the distinct recipes its rows need.
typedef struct {
  uint32_t tows, carries, setups;
} tow_counts;
static tow_counts tow_count_links(int32_t k) {
  tow_counts c = {0, 0, 0};
  if (k < 0 || (uint32_t)k >= GTAVI_TOW_MODEL_COUNT) {
    return c;
  }
  uint32_t seen[2][8] = {{0}};  // peers by relation (a peer index is one byte)
  uint32_t recipes[8] = {0};    // recipes (one byte too)
  for (uint32_t l = gtavi_tow_model_links[k]; l < gtavi_tow_model_links[k + 1]; ++l) {
    const gtavi_tow_link* t = &gtavi_tow_links[l];
    const int cargo = (t->flags & GTAVI_TOW_CARGO) != 0;
    uint32_t* w = &seen[cargo][t->peer >> 5];
    if (!(*w & (1u << (t->peer & 31u)))) {
      *w |= 1u << (t->peer & 31u);
      *(cargo ? &c.carries : &c.tows) += 1;
    }
    uint32_t* r = &recipes[t->recipe >> 5];
    if (t->recipe && !(*r & (1u << (t->recipe & 31u)))) {
      *r |= 1u << (t->recipe & 31u);
      c.setups++;
    }
  }
  return c;
}

static void tow_counts_text(gtavi_writer* w, const tow_counts* c) {
  const gtavi_arg a[2] = {GTAVI_ARG_INT((int32_t)c->tows), GTAVI_ARG_INT((int32_t)c->carries)};
  if (c->tows) {
    gtavi_put_fmt(w, c->carries ? "Tows {0}, carries {1}" : "Tows {0}", a, 2);
  } else if (c->carries) {
    gtavi_put_fmt(w, "Carries {0}", a + 1, 1);
  }
}

// "0, 2" from a link's position bits, after `plural` ("Positions "), or `singular` for one
// position.
static void tow_positions(gtavi_writer* w, uint32_t bits, const char* plural,
                          const char* singular) {
  bits &= GTAVI_TOW_POSITIONS;
  gtavi_put(w, (bits & (bits - 1u)) ? plural : singular);
  int first = 1;
  for (uint32_t i = 0; i < 7; ++i) {
    if (bits & (1u << i)) {
      gtavi_put(w, first ? "" : ", ");
      gtavi_put_uint(w, i, 0);
      first = 0;
    }
  }
}

static const gtavi_tow_link* tow_link_of(const gtavi_menu_item* it) {
  const uintptr_t p = it ? (uintptr_t)it->data : 0;
  const uintptr_t a = (uintptr_t)gtavi_tow_links;
  if (p < a || p >= (uintptr_t)(gtavi_tow_links + GTAVI_TOW_LINK_COUNT) ||
      (p - a) % sizeof(gtavi_tow_link)) {
    return 0;
  }
  return (const gtavi_tow_link*)p;
}
// The model a row opens: a link row's peer, or an All Carriers row's carrier.
static uint64_t tow_from_model(const gtavi_menu_item* from) {
  const gtavi_tow_link* l = tow_link_of(from);
  if (l) {
    return gtavi_tow_models[l->peer];
  }
  const uintptr_t p = from ? (uintptr_t)from->data : 0;
  const uintptr_t a = (uintptr_t)gtavi_tow_models;
  if (p >= a && p < (uintptr_t)(gtavi_tow_models + GTAVI_TOW_MODEL_COUNT) && !((p - a) % 8u)) {
    return *(const uint64_t*)p;
  }
  return 0;
}
// The carrier (model index) a link belongs to: the last model whose first link is at or before it
// (a model without links shares its start with the next one, so the last of equals owns it).
static int32_t tow_carrier_of(const gtavi_tow_link* l) {
  const uint32_t at = (uint32_t)(l - gtavi_tow_links);
  uint32_t lo = 0, hi = GTAVI_TOW_MODEL_COUNT + 1;  // the end sentinel is above every link
  while (lo < hi) {
    const uint32_t mid = lo + (hi - lo) / 2;
    if (gtavi_tow_model_links[mid] <= at) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return (int32_t)lo - 1;
}

// --- Cards. ---

// A model's own list: its key, what it tows and carries, and how many setups those rows need.
static void tow_model_card(gtavi_detail* d, uint64_t model, int32_t k, void* user) {
  char v[TOW_NAME];
  tow_name(user, model, k, v, sizeof(v));
  gtavi_detail_text(d, v, "Towing data", 0);
  if (k >= 0) {
    gtavi_detail_field_add(d, "Model", gtavi_tow_key((uint32_t)k));
  }
  const tow_counts c = tow_count_links(k);
  if (!c.tows && !c.carries) {
    gtavi_detail_text(d, 0, 0, "The game's towing data lists no trailer or load for this model.");
    return;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, v, (int)sizeof(v));
  gtavi_put_uint(&w, c.tows, 0);
  if (c.tows) {
    gtavi_detail_field_add(d, "Tows", v);
  } else {
    gtavi_detail_word_add(d, "Tows", "None listed");
  }
  gtavi_writer_init(&w, v, (int)sizeof(v));
  gtavi_put_uint(&w, c.carries, 0);
  if (c.carries) {
    gtavi_detail_field_add(d, "Carries", v);
  } else {
    gtavi_detail_word_add(d, "Carries", "None listed");
  }
  gtavi_writer_init(&w, v, (int)sizeof(v));
  gtavi_put_uint(&w, c.setups, 0);
  if (c.setups) {
    gtavi_detail_field_add(d, "Setups needed", v);
  } else {
    gtavi_detail_word_add(d, "Setups needed", "None");
  }
  gtavi_detail_text(d, 0, 0,
                    c.setups ? "Rows under \"needs\" are listed for one setup of this model only. "
                               "The menu cannot read which setup a car has."
                             : "Every row is listed for this model with any setup.");
}

static int tow_subject_detail(const gtavi_menu_item* it, gtavi_detail* d, void* user) {
  const int32_t level = it && it->value ? *it->value : 0;
  const tow_subject* s = &s_tow_subject[level >= 0 && level < TOW_LEVELS ? level : 0];
  if (!s->model) {
    return 0;
  }
  tow_model_card(d, s->model, s->index, user);
  return 1;
}

static int tow_carrier_detail(const gtavi_menu_item* it, gtavi_detail* d, void* user) {
  const uint64_t model = tow_from_model(it);
  if (!model) {
    return 0;
  }
  tow_model_card(d, model, gtavi_tow_model_index(model), user);
  return 1;
}

static int tow_link_detail(const gtavi_menu_item* it, gtavi_detail* d, void* user) {
  const gtavi_tow_link* l = tow_link_of(it);
  const int32_t carrier = l ? tow_carrier_of(l) : -1;
  if (carrier < 0) {
    return 0;
  }
  const int cargo = (l->flags & GTAVI_TOW_CARGO) != 0;
  char name[TOW_NAME];
  char sub[GTAVI_DETAIL_SUBTITLE];
  char v[GTAVI_DETAIL_VALUE];
  tow_name(user, gtavi_tow_models[carrier], carrier, name, sizeof(name));
  gtavi_writer w;
  gtavi_writer_init(&w, sub, (int)sizeof(sub));
  const gtavi_arg by[1] = {GTAVI_ARG_TEXT(name)};
  gtavi_put_fmt(&w, cargo ? "Carried by {0}" : "Towed by {0}", by, 1);
  tow_name(user, gtavi_tow_models[l->peer], l->peer, name, sizeof(name));
  gtavi_detail_text(d, name, sub, 0);
  if (l->recipe) {
    gtavi_detail_field_add(d, "Setup", gtavi_tow_recipe_name(l->recipe));
  } else {
    gtavi_detail_word_add(d, "Setup", "Any");
  }
  if (l->recipe) {
    gtavi_writer_init(&w, v, (int)sizeof(v));
    gtavi_put_hex(&w, gtavi_tow_recipe_keys[l->recipe - 1], 8, 0);
    gtavi_detail_field_add(d, "Recipe key", v);
  }
  if (cargo) {
    gtavi_writer_init(&w, v, (int)sizeof(v));
    tow_positions(&w, l->flags, "", "");
    gtavi_detail_field_add(d, "Positions", v);
  }
  gtavi_detail_field_add(d, "Model", gtavi_tow_key(l->peer));
  const tow_counts c = tow_count_links(l->peer);
  if (c.tows || c.carries) {
    gtavi_writer_init(&w, v, (int)sizeof(v));
    tow_counts_text(&w, &c);
    gtavi_detail_field_add(d, "Its own list", v);
  }
  gtavi_detail_text(d, 0, 0,
                    l->recipe ? "Listed only for this setup of the carrier. The menu cannot read "
                                "which setup a car has, so it may not fit yours."
                              : "Listed for the carrier with any setup, from the game's data.");
  return 1;
}

// --- The subject row (first on every level). ---

static int tow_subject_text(int32_t level, char* buf, int cap, void* user) {
  const tow_subject* s = &s_tow_subject[level >= 0 && level < TOW_LEVELS ? level : 0];
  if (!s->model) {
    return gtavi_tr_copy(buf, cap, gtavi_need_vehicle(user) ? "None" : "Being read");
  }
  tow_name(user, s->model, s->index, buf, cap);
  int n = 0;
  while (buf[n]) {
    ++n;
  }
  return n;
}
static const char* tow_root_unavailable(void* user) {
  return (!s_tow_subject[0].model && gtavi_need_vehicle(user))
             ? "Not in a vehicle. All Carriers works on foot"
             : 0;
}

static const gtavi_menu_item k_tow_subject_rows[TOW_LEVELS] = {
    {GTAVI_INFO_F("Vehicle", &s_tow_level_of[0], tow_subject_text), .id = TOW_ID_SUBJECT,
     .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN, .unavailable = tow_root_unavailable,
     .detail = tow_subject_detail,
     .desc = "The vehicle you are in; the list follows it, from the game's towing data."},
    {GTAVI_INFO_F("Model", &s_tow_level_of[1], tow_subject_text), .id = TOW_ID_SUBJECT + 1,
     .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN, .detail = tow_subject_detail,
     .desc = "The model this list is for. Its card counts what the game lists for it."},
    {GTAVI_INFO_F("Model", &s_tow_level_of[2], tow_subject_text), .id = TOW_ID_SUBJECT + 2,
     .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN, .detail = tow_subject_detail,
     .desc = "The model this list is for. Its card counts what the game lists for it."},
};
#define TOW_NOTHING_ROW(level)                                                                \
  {GTAVI_INFO_F("Nothing Listed", 0, 0), .id = TOW_ID_NOTHING + (level),                      \
   .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,                                        \
   .desc =                                                                                    \
       "The game's towing data lists no trailer or load for this model. Some can be carried " \
       "by others: see All Carriers."}
static const gtavi_menu_item k_tow_nothing_rows[TOW_LEVELS] = {
    TOW_NOTHING_ROW(0), TOW_NOTHING_ROW(1), TOW_NOTHING_ROW(2)};

// --- Level pages. ---

static gtavi_menu_page
    s_tow_level_pages[TOW_LEVELS];  // [0] unused: the Towing page is gtavi_towing_page
static const gtavi_menu_page s_tow_carriers_page;

static gtavi_menu_item* tow_slot_item(int ring, char** label, char** note, char** desc) {
  tow_slot* s = &s_tow_ring[ring][s_tow_ring_next[ring]++ % TOW_RING];
  gtavi_menu_item* it = &s->item;
  // Field by field (freestanding: no memset of a struct).
  it->kind = GTAVI_ITEM_INFO;
  it->label = s->label;
  it->desc = 0;
  it->flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM;  // a model's name; a heading clears it
  it->value = 0;
  it->child = 0;
  it->on_change = 0;
  it->id = 0;
  it->note = 0;
  it->data = 0;
  it->detail = 0;
  it->value_text = 0;
  it->op = 0;
  it->verb = 0;
  it->unavailable = 0;
  s->label[0] = s->note[0] = s->desc[0] = 0;
  *label = s->label;
  *note = s->note;
  *desc = s->desc;
  return it;
}

static const gtavi_menu_item* tow_section_row(int level, uint32_t first_link) {
  char *label, *note, *desc;
  gtavi_menu_item* it = tow_slot_item(level, &label, &note, &desc);
  const gtavi_tow_link* l = &gtavi_tow_links[first_link];
  it->kind = GTAVI_ITEM_SECTION;
  it->flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM;
  const int cargo = (l->flags & GTAVI_TOW_CARGO) != 0;
  gtavi_writer w;
  gtavi_writer_init(&w, label, GTAVI_SCENE_LABEL);
  if (l->recipe) {
    char setup[GTAVI_SCENE_LABEL - 12];
    gtavi_str_copy(setup, cargo ? (int)sizeof(setup) - 3 : (int)sizeof(setup),
                   gtavi_tow_recipe_name(l->recipe));
    const gtavi_arg name = gtavi_arg_raw(setup, GTAVI_RAW_DISPLAY_NAME);
    gtavi_put_fmt(&w, cargo ? "Carries: Needs {0}" : "Tows: Needs {0}", &name, 1);
  } else {
    gtavi_put_fmt(&w, cargo ? "Carries: Any Setup" : "Tows: Any Setup", 0, 0);
  }
  return it;
}

static const gtavi_menu_item* tow_link_row(int level, uint32_t link, void* user) {
  const tow_subject* s = &s_tow_subject[level];
  const gtavi_tow_link* l = &gtavi_tow_links[link];
  char *label, *note, *desc;
  gtavi_menu_item* it = tow_slot_item(level, &label, &note, &desc);
  tow_name(user, gtavi_tow_models[l->peer], l->peer, label, TOW_NAME);
  it->id = gtavi_towing_link_id(s->model, link);
  it->data = l;
  it->detail = tow_link_detail;
  const int opens = level + 1 < TOW_LEVELS && gtavi_tow_link_count(l->peer);
  if (opens) {
    it->kind = GTAVI_ITEM_SUBMENU;
    it->child = &s_tow_level_pages[level + 1];
  } else {
    it->flags |= GTAVI_ITEM_SELECTABLE;
  }
  const int cargo = (l->flags & GTAVI_TOW_CARGO) != 0;
  char body[192], setup[65];
  gtavi_str_copy(setup, sizeof(setup), l->recipe ? gtavi_tow_recipe_name(l->recipe) : "");
  const gtavi_arg recipe = gtavi_arg_raw(setup, GTAVI_RAW_DISPLAY_NAME);
  gtavi_writer w;
  gtavi_writer_init(&w, body, sizeof(body));
  if (cargo) {
    char positions[20], short_positions[TOW_NOTE - 9];
    const uint32_t bits = l->flags & GTAVI_TOW_POSITIONS;
    const int multiple = (bits & (bits - 1u)) != 0;
    gtavi_writer n;
    gtavi_writer_init(&n, positions, sizeof(positions));
    tow_positions(&n, bits, "", "");
    gtavi_str_copy(short_positions, (int)sizeof(short_positions) - multiple, positions);
    const gtavi_arg hint = gtavi_arg_raw(short_positions, GTAVI_RAW_NUMBER_TEXT);
    gtavi_writer_init(&n, note, TOW_NOTE);
    gtavi_put_fmt(&n, multiple ? "Positions {0}" : "Position {0}", &hint, 1);
    it->note = note;
    const gtavi_arg args[] = {gtavi_arg_raw(positions, GTAVI_RAW_NUMBER_TEXT), recipe};
    if (l->recipe) {
      gtavi_put_fmt(&w, multiple ? "Carried at positions {0}, only with the {1} setup. The menu "
                                   "cannot read a car's setup, so it may not fit."
                                 : "Carried at position {0}, only with the {1} setup. The menu "
                                   "cannot read a car's setup, so it may not fit.",
                    args, 2);
    } else {
      gtavi_put_fmt(&w, multiple ? "Carried at positions {0} with any setup."
                                 : "Carried at position {0} with any setup.",
                    args, 1);
    }
  } else if (l->recipe) {
    gtavi_put_fmt(&w, "Its hitch tows this, only with the {0} setup. The menu cannot read "
                      "a car's setup, so it may not fit.", &recipe, 1);
  } else {
    gtavi_put_fmt(&w, "Its hitch tows this with any setup.", 0, 0);
  }
  const gtavi_arg description = gtavi_arg_raw(body, GTAVI_RAW_RESOLVED_TEXT);
  gtavi_writer_init(&w, desc, TOW_DESC);
  if (opens) {
    const tow_counts c = tow_count_links(l->peer);
    gtavi_put_fmt(&w, c.tows && c.carries ? "{0} Cross: what it tows and carries."
                   : c.carries         ? "{0} Cross: what it carries."
                                       : "{0} Cross: what it tows.",
                  &description, 1);
  } else {
    gtavi_put_fmt(&w, "Information only. {0}", &description, 1);
  }
  it->desc = desc;
  return it;
}

// --- Hitch a Trailer (worker GTAVI_TRL_*): the vehicle in use's hitch peers, one
// row per trailer model (a model listed in several groups appears once), each "spawn behind and
// hitch". The Trailer row reads what is hitched now; Detach Trailer lives on the Towing page.

#define TOW_HITCH_ID_SALT 0x9e3779b9u
static uint64_t s_hitch_model;                       // the towing vehicle the list was built for
static uint8_t s_hitch_peer[GTAVI_TOW_MODEL_COUNT];  // gtavi_tow_models indices, in data order
static uint8_t s_hitch_any[GTAVI_TOW_MODEL_COUNT];   // 1 when listed with any setup
static uint32_t s_hitch_count;
static int32_t s_hitch_zero;  // the Trailer row's bound value (the text reads the worker)
static char s_hitch_trailer[TOW_NAME];

static void hitch_bind(uint64_t model) {
  s_hitch_model = model;
  s_hitch_count = 0;
  const int32_t k = gtavi_tow_model_index(model);
  if (k < 0) {
    return;
  }
  for (uint32_t i = gtavi_tow_model_links[k]; i < gtavi_tow_model_links[k + 1]; ++i) {
    const gtavi_tow_link* l = &gtavi_tow_links[i];
    if (l->flags & GTAVI_TOW_CARGO) {
      continue;  // a load on the bed is a different operation: not hitched here
    }
    uint32_t j = 0;
    while (j < s_hitch_count && s_hitch_peer[j] != l->peer) {
      ++j;
    }
    if (j == s_hitch_count) {
      s_hitch_peer[s_hitch_count] = l->peer;
      s_hitch_any[s_hitch_count++] = 0;
    }
    s_hitch_any[j] |= l->recipe == 0;
  }
}

static uint32_t hitch_row_id(uint64_t carrier, uint64_t peer) {
  uint32_t h = tow_fnv(2166136261u ^ TOW_HITCH_ID_SALT, carrier, 8);
  return (tow_fnv(h, peer, 8) & 0x3fffffffu) | 0x40000000u;
}

static int trailer_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  uint64_t model = 0;
  const int32_t r = gtavi_trailer_reading(user, &model);
  if (r < 0) {
    return gtavi_tr_copy(buf, cap, gtavi_need_vehicle(user) ? "-" : "Being read");
  }
  if (r == 0) {
    return gtavi_tr_copy(buf, cap, "None");
  }
  if (!model) {
    return gtavi_tr_copy(buf, cap, "Hitched");
  }
  tow_name(user, model, gtavi_tow_model_index(model), s_hitch_trailer, TOW_NAME);
  return gtavi_str_copy(buf, cap, s_hitch_trailer);
}
static void detach_press(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_trailer_detach_request(user);
}
static void hitch_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  gtavi_trailer_hitch_op(user, it ? it->id : 0, out);
}

static const gtavi_menu_item k_tow_trailer_row = {
    GTAVI_INFO_F("Trailer", &s_hitch_zero, trailer_text), .id = TOW_ID_BASE + 0x40u,
    .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN, .unavailable = gtavi_need_vehicle,
    .desc = "The trailer hitched to the vehicle you are in, as the game reports it."};
static const gtavi_menu_item k_tow_detach_row = {
    GTAVI_ACTION_F("Detach Trailer", detach_press),
    .id = TOW_ID_BASE + 0x41u,
    .verb = "Detach",
    .flags = GTAVI_ITEM_EXPERIMENTAL,
    .unavailable = gtavi_trailer_detach_unavailable,
    .op = gtavi_trailer_detach_op,
    .desc =
        "Unhitches the trailer from the vehicle you are in. Done once the game reports it "
        "free; the trailer stays where it is."};

static int32_t hitch_count(void* user) {
  const uint64_t now = gtavi_vehicle_model(user);
  if (now != s_hitch_model) {
    hitch_bind(now);
  }
  return 1 + (int32_t)s_hitch_count;
}

static void hitch_press(int row, int32_t value, void* user) {
  (void)value;
  const int32_t i = row - 1;
  if (i < 0 || (uint32_t)i >= s_hitch_count || gtavi_vehicle_model(user) != s_hitch_model) {
    return;  // the list moved under the press (another vehicle): nothing is sent
  }
  const uint64_t peer = gtavi_tow_models[s_hitch_peer[i]];
  gtavi_trailer_hitch_request(user, peer, hitch_row_id(s_hitch_model, peer));
}

static const gtavi_menu_item* hitch_row(int32_t i, void* user) {
  if (i <= 0 || (uint32_t)(i - 1) >= s_hitch_count) {
    return &k_tow_trailer_row;
  }
  const uint32_t j = (uint32_t)(i - 1);
  char *label, *note, *desc;
  gtavi_menu_item* it = tow_slot_item(TOW_LEVELS + 1, &label, &note, &desc);
  const uint64_t peer = gtavi_tow_models[s_hitch_peer[j]];
  tow_name(user, peer, s_hitch_peer[j], label, TOW_NAME);
  it->kind = GTAVI_ITEM_ACTION;
  it->on_change = hitch_press;
  it->op = hitch_op;
  it->verb = "Hitch";
  it->id = hitch_row_id(s_hitch_model, peer);
  it->flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM;
  it->unavailable = gtavi_trailer_hitch_unavailable;
  gtavi_writer w;
  gtavi_writer_init(&w, desc, TOW_DESC);
  gtavi_put_tr(&w, "Spawns this trailer behind you. Done when the game reports it hitched.");
  if (!s_hitch_any[j]) {
    gtavi_put(&w, " ");
    gtavi_put_tr(&w, "With a different setup it may not hitch.");
  }
  uint32_t token = 0;
  if (gtavi_trailer_equipment(user, &token) == 0) {
    gtavi_put(&w, " ");
    gtavi_put_tr(&w, "No tow hitch is fitted. Go back to Fit a Tow Hitch.");
  }
  it->desc = desc;
  return it;
}

static const gtavi_menu_page s_tow_hitch_page = {.title = "Hitch a Trailer",
                                                 .crumb = "Hitch a Trailer",
                                                 .id = GTAVI_TRL_HITCH_PAGE_ID,
                                                 .count = hitch_count,
                                                 .row = hitch_row};
static const gtavi_menu_item k_tow_hitch_row = {
    GTAVI_SUBMENU_F("Hitch a Trailer", &s_tow_hitch_page), .id = TOW_ID_BASE + 0x42u,
    .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN, .unavailable = gtavi_need_vehicle,
    .desc = "Trailers the game lists for the vehicle you are in: spawn one behind you, hitched."};

// Tow Hitch: the towing part the worker reads on the vehicle in use (a reading, not a gate: 081
// read a trailer attached on a truck without one once it stopped). The item has no name table yet.
static int32_t s_tow_zero;
static int equipment_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  uint32_t token = 0;
  const int32_t e = gtavi_trailer_equipment(user, &token);
  return gtavi_tr_copy(buf, cap, e > 0 ? "Fitted" : (e == 0 ? "None" : "\xe2\x80\x94"));
}
static const gtavi_menu_item k_tow_equipment_row = {
    GTAVI_INFO_F("Tow Hitch", &s_tow_zero, equipment_text), .id = TOW_ID_BASE + 0x44u,
    .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN, .unavailable = gtavi_need_vehicle,
    .desc =
        "Whether a towing part is fitted to the vehicle you are in. Trailers may not hitch "
        "without one; \xe2\x80\x94 means not read yet."};

// Hitch Your Trailer: the trailer the menu spawned, unhitched nearby. Shown while the worker
// tracks it (or while its own operation reports), so a press never spawns a second one.
static char s_tow_ours_note[16];
static void rehitch_press(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_trailer_rehitch_request(user);
}
static const char* rehitch_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  static char text[192];
  char reach[16];
  gtavi_writer w;
  gtavi_writer_init(&w, reach, (int)sizeof(reach));
  gtavi_put_distance(&w, GTAVI_TRL_REACH_M, gtavi_units_imperial(user));
  const gtavi_arg distance = gtavi_arg_raw(reach, GTAVI_RAW_NUMBER_TEXT);
  gtavi_writer_init(&w, text, (int)sizeof(text));
  gtavi_put_fmt(&w,
                "Back up to within about {0} of your trailer. Reuses it instead of spawning "
                "another. Done when the game reports it on your hitch.",
                &distance, 1);
  return text;
}
static gtavi_menu_item s_tow_rehitch_row = {GTAVI_ACTION_F("Hitch Your Trailer", rehitch_press),
                                            .id = TOW_ID_BASE + 0x45u,
                                            .verb = "Hitch",
                                            .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN,
                                            .unavailable = gtavi_trailer_rehitch_unavailable,
                                            .op = gtavi_trailer_rehitch_op,
                                            .note = s_tow_ours_note,
                                            .describe = rehitch_describe};
static int tow_ours_shown(void* user) {
  uint64_t model = 0;
  int32_t dm = -1;
  const int ours = gtavi_trailer_ours(user, &model, &dm);
  if (ours) {
    s_tow_ours_note[0] = 0;
    if (dm >= 0) {
      gtavi_writer w;
      gtavi_writer_init(&w, s_tow_ours_note, (int)sizeof(s_tow_ours_note));
      gtavi_put_distance(&w, dm / 10.0f, gtavi_units_imperial(user));
    }
    return 1;
  }
  gtavi_op_state o;
  gtavi_trailer_rehitch_op(0, &o, user);
  s_tow_ours_note[0] = 0;
  return o.status != GTAVI_STATUS_NONE;  // keep the row while it reports its result
}

// Fit a Tow Hitch: opens Parts on the towing slot, where the user picks and fits the part through
// the ordinary Parts operation (nothing is fitted from here). Shown when the reading says none.
static const char* fit_hitch_unavailable(void* user) {
  const char* v = gtavi_need_vehicle(user);
  if (v) {
    return v;
  }
  const int slot = gtavi_trailer_hitch_slot(user);  // also asks the worker for the parts walk
  if (slot >= 0) {
    return 0;
  }
  if (slot == GTAVI_VPARTS_NOT_READY) {
    return "Reading this vehicle's parts";
  }
  if (slot == GTAVI_VPARTS_UNAVAILABLE) {
    return gtavi_parts_row_unavailable(user);
  }
  return "This vehicle has no tow hitch part";
}
static const gtavi_menu_item k_tow_fit_hitch_row = {
    GTAVI_CATALOG_ITEM_F("Fit a Tow Hitch", &gtavi_parts_catalog), .id = GTAVI_PARTS_FROM_TOW_HITCH,
    .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN, .unavailable = fit_hitch_unavailable,
    .desc =
        "Opens Parts on this vehicle's towing slot: pick a tow hitch and fit it there, then "
        "hitch a trailer."};
_Static_assert(GTAVI_PARTS_FROM_TOW_HITCH == TOW_ID_BASE + 0x43u, "Fit a Tow Hitch's row id");

// Level 0's towing rows as they apply now (the same answer for count and row within a tick: the
// readings move only in the worker's tick).
static int tow_fixed(void* user, const gtavi_menu_item** out) {
  int n = 0;
  uint32_t token = 0;
  out[n++] = &k_tow_trailer_row;
  out[n++] = &k_tow_equipment_row;
  if (tow_ours_shown(user)) {
    out[n++] = &s_tow_rehitch_row;
  }
  out[n++] = &k_tow_detach_row;
  out[n++] = &k_tow_hitch_row;
  if (gtavi_trailer_equipment(user, &token) == 0) {
    out[n++] = &k_tow_fit_hitch_row;
  }
  return n;
}

// Rows of a level: the subject, [All Carriers on level 0], then each group's heading and links, or
// "Nothing Listed" for a known model without links.
static int32_t tow_count(int level, void* user) {
  tow_subject* s = &s_tow_subject[level];
  if (level == 0) {
    // Follow the vehicle you are in while the page is open, so the list does not stay on the truck
    // after you leave it. Rows carry the model in their ids, so a selection never lands on another
    // vehicle's row.
    const uint64_t now = gtavi_vehicle_model(user);
    if (now != s->model) {
      tow_bind(s, now);
    }
  }
  if (level > 0 && s->model) {
    tow_name(user, s->model, s->index, s->title, TOW_NAME);  // the game's name once it resolves
  }
  const gtavi_menu_item* fixed[TOW_FIXED_MAX];
  int32_t n = level == 0 ? 2 + tow_fixed(user, fixed) : 1;
  if (!s->model) {
    return n;
  }
  if (!s->groups) {
    return n + 1;
  }
  return n + (int32_t)s->groups + (int32_t)(s->start[s->groups] - s->start[0]);
}

static const gtavi_menu_item k_tow_carriers_row;
static const gtavi_menu_item* tow_row(int level, int32_t i, void* user) {
  const tow_subject* s = &s_tow_subject[level];
  if (i <= 0) {
    return &k_tow_subject_rows[level];
  }
  i -= 1;
  if (level == 0) {
    const gtavi_menu_item* fixed[TOW_FIXED_MAX];
    const int32_t nf = tow_fixed(user, fixed);
    if (i < nf) {
      return fixed[i];
    }
    if (i == nf) {
      return &k_tow_carriers_row;
    }
    i -= 1 + nf;
  }
  if (!s->model) {
    return &k_tow_subject_rows[level];
  }
  if (!s->groups) {
    return &k_tow_nothing_rows[level];
  }
  for (uint32_t g = 0; g < s->groups; ++g) {
    if (i == 0) {
      return tow_section_row(level, s->start[g]);
    }
    i -= 1;
    const int32_t len = (int32_t)(s->start[g + 1] - s->start[g]);
    if (i < len) {
      return tow_link_row(level, (uint32_t)(s->start[g] + i), user);
    }
    i -= len;
  }
  return &k_tow_subject_rows[level];
}

static void tow_open_root(const gtavi_menu_item* from, void* user) {
  (void)from;
  tow_bind(&s_tow_subject[0], gtavi_vehicle_model(user));
}
static void tow_open(int level, const gtavi_menu_item* from, void* user) {
  tow_subject* s = &s_tow_subject[level];
  tow_bind(s, tow_from_model(from));
  tow_name(user, s->model, s->index, s->title, TOW_NAME);
}
static int32_t tow_count0(void* user) {
  return tow_count(0, user);
}
static int32_t tow_count1(void* user) {
  return tow_count(1, user);
}
static int32_t tow_count2(void* user) {
  return tow_count(2, user);
}
static const gtavi_menu_item* tow_row0(int32_t i, void* user) {
  return tow_row(0, i, user);
}
static const gtavi_menu_item* tow_row1(int32_t i, void* user) {
  return tow_row(1, i, user);
}
static const gtavi_menu_item* tow_row2(int32_t i, void* user) {
  return tow_row(2, i, user);
}
static void tow_open1(const gtavi_menu_item* from, void* user) {
  tow_open(1, from, user);
}
static void tow_open2(const gtavi_menu_item* from, void* user) {
  tow_open(2, from, user);
}

static gtavi_menu_page s_tow_level_pages[TOW_LEVELS] = {
    {.title = "Trailers and Loads"},
    {.title = s_tow_subject[1].title,
     .crumb = s_tow_subject[1].title,
     .flags = GTAVI_PAGE_VERBATIM_TITLE,
     .id = 0x4c10,
     .on_open = tow_open1,
     .count = tow_count1,
     .row = tow_row1},
    {.title = s_tow_subject[2].title,
     .crumb = s_tow_subject[2].title,
     .flags = GTAVI_PAGE_VERBATIM_TITLE,
     .id = 0x4c11,
     .on_open = tow_open2,
     .count = tow_count2,
     .row = tow_row2},
};

const gtavi_menu_page gtavi_towing_page = {.title = "Trailers and Loads",
                                           .crumb = "Trailers and Loads",
                                           .id = 0x4c00,
                                           .on_open = tow_open_root,
                                           .count = tow_count0,
                                           .row = tow_row0};

// --- All Carriers: every model the data lists anything for, by key. ---

static void tow_carriers_init(void) {
  if (s_tow_carrier_count) {
    return;
  }
  for (uint32_t k = 0; k < GTAVI_TOW_MODEL_COUNT && s_tow_carrier_count < GTAVI_TOW_CARRIER_COUNT;
       ++k) {
    if (!gtavi_tow_link_count(k)) {
      continue;
    }
    uint32_t at = s_tow_carrier_count++;
    while (at > 0 && tow_strcmp(gtavi_tow_key(s_tow_carriers[at - 1]), gtavi_tow_key(k)) > 0) {
      s_tow_carriers[at] = s_tow_carriers[at - 1];
      --at;
    }
    s_tow_carriers[at] = (uint8_t)k;
  }
}
static int32_t tow_carriers_count(void* user) {
  (void)user;
  tow_carriers_init();
  return (int32_t)s_tow_carrier_count;
}
static const gtavi_menu_item* tow_carriers_row(int32_t i, void* user) {
  tow_carriers_init();
  char *label, *note, *desc;
  gtavi_menu_item* it = tow_slot_item(TOW_LEVELS, &label, &note, &desc);
  if (i < 0 || (uint32_t)i >= s_tow_carrier_count) {
    return it;  // an empty reading (never asked for: count bounds the rows)
  }
  const uint32_t k = s_tow_carriers[i];
  tow_name(user, gtavi_tow_models[k], (int32_t)k, label, TOW_NAME);
  it->kind = GTAVI_ITEM_SUBMENU;
  it->child = &s_tow_level_pages[1];
  it->data = &gtavi_tow_models[k];
  it->id = (tow_fnv(2166136261u, gtavi_tow_models[k], 8) & 0x3fffffffu) | 0x40000000u;
  it->detail = tow_carrier_detail;
  const tow_counts c = tow_count_links((int32_t)k);
  gtavi_writer w;
  gtavi_writer_init(&w, note, TOW_NOTE);
  tow_counts_text(&w, &c);
  it->note = note;
  gtavi_writer_init(&w, desc, TOW_DESC);
  const gtavi_arg a = gtavi_arg_raw(note, GTAVI_RAW_RESOLVED_TEXT);
  const int one = (c.carries ? c.carries : c.tows) == 1;
  gtavi_put_fmt(&w,
                c.setups ? (one ? "{0} model; some only with one of its setups. Cross for the list."
                                : "{0} models; some only with one of its setups. Cross for the list.")
                         : (one ? "{0} model. Cross for the list."
                                : "{0} models. Cross for the list."),
                &a, 1);
  it->desc = desc;
  return it;
}
static const gtavi_menu_page s_tow_carriers_page = {.title = "All Carriers",
                                                    .crumb = "All Carriers",
                                                    .id = 0x4c01,
                                                    .count = tow_carriers_count,
                                                    .row = tow_carriers_row};
static const gtavi_menu_item k_tow_carriers_row = {
    GTAVI_SUBMENU_F("All Carriers", &s_tow_carriers_page), .id = TOW_ID_CARRIERS,
    .flags = GTAVI_ITEM_NO_PIN,
    .desc =
        "Every model the game's towing data lists trailers or loads for, by name. Works on "
        "foot."};
