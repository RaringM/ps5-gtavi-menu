// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The pages Vehicle > Spawn Vehicle, with its card and views, and World > Objects.

#include "menu/features/spawning/spawning_pages.h"
#include "generated/catalog_paint.h"
#include "generated/catalog_vehicles.h"
#include "menu/core/worker_access.h"
#include "menu/features/menu_pages.h"
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/mod_shop/mod_shop_pages_builds.h"
#include "menu/features/mod_shop/mod_shop_pages_paint_palette.h"
#include "menu/features/vehicle/vehicle.h"
#include "menu/ui/menu_catalog.h"

// World > Objects: place a prop from a short list ahead of you, then freeze, nudge, turn or delete
// each placed one. A row is keyed by the object's session id, never its table slot, so the page of
// a deleted object locks instead of acting on a later one. The whole page is locked unless the
// build enables it (gtavi_obj_unavailable). Ids: rows 0x0d01..0x0d15, the World row 0x0210, pages
// 0x2200 / 0x2210, rows per object OBJ_ROW_ID + id.
#define OBJ_ROW_ID GTAVI_ID_RANGE(0x00d10000u, 0x00d1ffffu, "a placed object")
static int32_t s_obj_preset;   // the Spawn Object picker
static int32_t s_obj_dir;      // Move: GTAVI_OBJ_DIR_*
static int32_t s_obj_turn;     // Rotate: GTAVI_OBJ_TURN_*
static int32_t s_obj_frozen;   // Freeze as the worker last read it (refreshed per row)
static uint32_t s_obj_id;      // the object whose page is open
static int32_t s_obj_open_preset = -1;
static int32_t s_obj_language;
static char s_obj_placed[24];  // "Placed (2 of 8)"
static char s_obj_title[32];   // open object's own name ("Money Clip 2")
static char s_obj_label[4][28];
static unsigned s_obj_next;
static gtavi_menu_page g_obj_object_page;
static const char* const k_obj_dirs[GTAVI_OBJ_DIRS] = {"Forward", "Back", "Left",
                                                       "Right",   "Up",   "Down"};
static const char* const k_obj_turns[GTAVI_OBJ_TURNS] = {"Left 15", "Right 15", "Left 90",
                                                         "Right 90"};

static int32_t obj_op_kind(uint32_t id) {
  return id == 0x0d01   ? GTAVI_OBJ_OP_SPAWN
         : id == 0x0d02 ? GTAVI_OBJ_OP_DELETE_ALL
         : id == 0x0d12 ? GTAVI_OBJ_OP_FREEZE
         : id == 0x0d13 ? GTAVI_OBJ_OP_MOVE
         : id == 0x0d14 ? GTAVI_OBJ_OP_ROTATE
         : id == 0x0d15 ? GTAVI_OBJ_OP_DELETE
                        : GTAVI_OBJ_OP_NONE;
}
static void obj_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const int32_t kind = obj_op_kind(it->id);
  const int on_page = kind != GTAVI_OBJ_OP_SPAWN && kind != GTAVI_OBJ_OP_DELETE_ALL;
  gtavi_obj_op(user, kind, on_page ? s_obj_id : 0u, out);
}
static void obj_spawn(int row, int32_t v, void* user) {
  (void)row;
  gtavi_obj_spawn(user, v);
}
static void obj_delete_all(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_obj_delete_all(user);
}
static int32_t obj_count_list(void* user) {
  gtavi_obj_info a[GTAVI_OBJ_MAX];
  return gtavi_obj_list(user, a, (int)GTAVI_OBJ_MAX);
}
static const char* obj_none_left(void* user) {
  return obj_count_list(user) > 0 ? 0 : "Nothing placed";
}
static void obj_name(char* out, int cap, const gtavi_obj_info* o) {
  gtavi_writer w;
  gtavi_writer_init(&w, out, cap);
  gtavi_put_tr(&w, (o->preset >= 0 && o->preset < GTAVI_OBJ_PRESETS)
                       ? gtavi_obj_preset_labels[o->preset]
                       : "Object");
  gtavi_put(&w, " ");
  gtavi_put_int(&w, (int32_t)o->id);
}
static const char* obj_note(const gtavi_obj_info* o) {
  return o->unconfirmed ? "Not confirmed" : o->frozen == 1 ? "Frozen" : 0;
}
static const gtavi_menu_item k_obj_section_place = {GTAVI_SECTION_F("Place")};
// A choice row never draws a note, so a preset not yet seen in the game says so in the description.
static const char* obj_spawn_describe(const gtavi_menu_item* it, void* user) {
  (void)user;
  const int32_t p = it->value ? *it->value : -1;
  return (p >= 0 && p < GTAVI_OBJ_PRESETS && !gtavi_obj_preset_seen[p])
             ? "Untried: this prop has not been seen placed in the game yet. The menu keeps track "
               "of it until you delete it."
             : 0;
}
static gtavi_menu_item s_obj_spawn = {
    GTAVI_PARAM_OPTIONS_F("Spawn Object", &s_obj_preset, gtavi_obj_preset_labels, GTAVI_OBJ_PRESETS,
                          obj_spawn),
    .id = 0x0d01,
    .verb = "Place",
    .unavailable = gtavi_obj_spawn_unavailable,
    .op = obj_op,
    .describe = obj_spawn_describe,
    .desc =
        "Places the prop a few steps ahead of you. The menu keeps track of it until you "
        "delete it."};
static gtavi_menu_item s_obj_section_placed = {GTAVI_SECTION_F(s_obj_placed)};
static const gtavi_menu_item k_obj_nothing = {.kind = GTAVI_ITEM_INFO,
                                              .label = "Nothing placed yet",
                                              .flags = GTAVI_ITEM_SELECTABLE,
                                              .id = 0x0d03,
                                              .desc = "Objects you place appear here."};
static const gtavi_menu_item k_obj_delete_all = {
    GTAVI_ACTION_F("Delete All", obj_delete_all),
    .id = 0x0d02,
    .verb = "Delete",
    .flags = GTAVI_ITEM_DESTRUCTIVE,
    .confirm = "Delete every object you placed?",
    .unavailable = obj_none_left,
    .op = obj_op,
    .desc = "Removes every object you placed, and checks each one is gone."};

// --- One object's page.
static int obj_find_open(void* user, gtavi_obj_info* out) {
  return gtavi_obj_find(user, s_obj_id, out);
}
static const char* obj_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_obj_op_unavailable(user, s_obj_id);
}
static int obj_state_value(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  gtavi_obj_info o;
  if (!obj_find_open(user, &o)) {
    return gtavi_tr_copy(buf, cap, "No longer placed");
  }
  const char* state = o.unconfirmed   ? "Delete not confirmed"
                      : o.frozen == 1 ? "Frozen"
                      : o.frozen == 0 ? "Free"
                                      : "Placed";
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  gtavi_put_tr(&w, state);
  if (o.distance >= 0.0f) {  // NaN and negative distances stay unknown, never printed
    gtavi_put(&w, ", ");
    gtavi_put_distance(&w, o.distance, gtavi_units_imperial(user));
  }
  return w.len;
}
static const char* obj_delete_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  gtavi_obj_info o;
  return (obj_find_open(user, &o) && o.unconfirmed)
             ? "A delete was sent but it is still there. Cross to try again."
             : 0;
}
static void obj_freeze_changed(int row, int32_t v, void* user) {
  (void)row;
  gtavi_obj_freeze(user, s_obj_id, v ? 1 : 0);
}
static void obj_move(int row, int32_t v, void* user) {
  (void)row;
  gtavi_obj_move(user, s_obj_id, v);
}
static void obj_rotate(int row, int32_t v, void* user) {
  (void)row;
  gtavi_obj_rotate(user, s_obj_id, v);
}
static void obj_delete(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_obj_delete(user, s_obj_id);
}
static const gtavi_menu_item k_obj_items[] = {
    {GTAVI_INFO_F("State", 0, obj_state_value), .id = 0x0d11, .flags = GTAVI_ITEM_SELECTABLE,
     .desc = "As the game reports it: frozen or free, and how far away it is."},
    {GTAVI_TOGGLE_F("Freeze", &s_obj_frozen, obj_freeze_changed), .id = 0x0d12,
     .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN, .reason = obj_reason, .op = obj_op,
     .holds = GTAVI_HOLDS_WITH_OWNER,
     .target = GTAVI_TARGET_PERSON,  // a property of an object the menu made
     .desc = "On: it stays exactly where it is. Off: it can be knocked over again."},
    {GTAVI_PARAM_OPTIONS_F("Move", &s_obj_dir, k_obj_dirs, GTAVI_OBJ_DIRS, obj_move), .id = 0x0d13,
     .verb = "Move", .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN, .reason = obj_reason,
     .op = obj_op, .desc = "Nudges it half a meter, relative to the way it faces."},
    {GTAVI_PARAM_OPTIONS_F("Rotate", &s_obj_turn, k_obj_turns, GTAVI_OBJ_TURNS, obj_rotate),
     .id = 0x0d14, .verb = "Turn", .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN,
     .reason = obj_reason, .op = obj_op, .desc = "Turns it left or right by the degrees shown."},
    {GTAVI_ACTION_F("Delete", obj_delete), .id = 0x0d15, .verb = "Delete",
     .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN, .reason = obj_reason, .op = obj_op,
     .describe = obj_delete_describe, .desc = "Removes it from the world, and checks it is gone."},
};
static void obj_page_title_sync(void) {
  // IDs and presets stay paired even after deletion. Do not re-list objects to draw the title.
  s_obj_language = gtavi_menu_language;
  if (s_obj_id) {
    const gtavi_obj_info o = {.id = s_obj_id, .preset = s_obj_open_preset};
    obj_name(s_obj_title, (int)sizeof(s_obj_title), &o);
  } else {
    gtavi_tr_copy(s_obj_title, (int)sizeof(s_obj_title), "Object");
  }
  g_obj_object_page.title = s_obj_title;
  g_obj_object_page.crumb = s_obj_title;
}
static void obj_page_open(const gtavi_menu_item* from, void* user) {
  s_obj_id = (from && from->id > OBJ_ROW_ID && from->id < OBJ_ROW_ID + 0x10000u)
                 ? from->id - OBJ_ROW_ID
                 : 0;
  gtavi_obj_info o;
  const int here = obj_find_open(user, &o);
  s_obj_open_preset = here ? o.preset : -1;
  s_obj_frozen = (here && o.frozen == 1) ? 1 : 0;
  if (user && from && (!here || !o.unconfirmed)) {
    gtavi_menu_reset_memo(&gtavi_core_of(user)->state, from, 0x0d15u);
  }
  obj_page_title_sync();
}
static int32_t obj_page_count(void* user) {
  (void)user;
  if (s_obj_language != gtavi_menu_language) {
    obj_page_title_sync();
  }
  return (int32_t)(sizeof(k_obj_items) / sizeof(k_obj_items[0]));
}
static const gtavi_menu_item* obj_page_row(int32_t r, void* user) {
  if (r == 1) {  // Freeze
    gtavi_obj_info o;
    s_obj_frozen = obj_find_open(user, &o) && o.frozen == 1;
  }
  return (r >= 0 && r < obj_page_count(user)) ? &k_obj_items[r] : &k_obj_nothing;
}
static gtavi_menu_page g_obj_object_page = {.title = "Object",
                                            .crumb = "Object",
                                            .flags = GTAVI_PAGE_VERBATIM_TITLE,
                                            .id = 0x2210,
                                            .on_open = obj_page_open,
                                            .count = obj_page_count,
                                            .row = obj_page_row};

// --- The Objects page: Place, then what you placed, then Delete All.
#define OBJ_OBJECT_ROW \
  {GTAVI_SUBMENU_F("", &g_obj_object_page), .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM}
static gtavi_menu_item s_obj_ring[4] = {OBJ_OBJECT_ROW, OBJ_OBJECT_ROW, OBJ_OBJECT_ROW,
                                        OBJ_OBJECT_ROW};
static int32_t obj_count(void* user) {
  const int32_t n = obj_count_list(user);
  return 3 + (n > 0 ? n : 1) + 1;  // section, spawn, section, objects (or one line), Delete All
}
static const gtavi_menu_item* obj_row(int32_t r, void* user) {
  gtavi_obj_info a[GTAVI_OBJ_MAX];
  const int n = gtavi_obj_list(user, a, (int)GTAVI_OBJ_MAX);
  if (r == 0) {
    return &k_obj_section_place;
  }
  if (r == 1) {
    return &s_obj_spawn;
  }
  if (r == 2) {
    gtavi_writer w;
    gtavi_writer_init(&w, s_obj_placed, (int)sizeof(s_obj_placed));
    const gtavi_arg a2[2] = {GTAVI_ARG_INT(n), GTAVI_ARG_INT((int32_t)GTAVI_OBJ_MAX)};
    gtavi_put_fmt(&w, "Placed ({0} of {1})", a2, 2);
    return &s_obj_section_placed;
  }
  const int32_t i = r - 3;
  const int32_t shown = n > 0 ? n : 1;
  if (i >= shown) {
    return &k_obj_delete_all;
  }
  if (n <= 0) {
    return &k_obj_nothing;
  }
  const unsigned k = s_obj_next++ & 3u;
  gtavi_menu_item* it = &s_obj_ring[k];
  obj_name(s_obj_label[k], (int)sizeof(s_obj_label[k]), &a[i]);
  it->label = s_obj_label[k];
  it->id = OBJ_ROW_ID + a[i].id;
  it->note = obj_note(&a[i]);
  it->desc = a[i].unconfirmed
                 ? "A delete was sent but it is still there. Cross to open it and retry Delete."
                 : "Placed by the menu. Cross to freeze, move, turn or delete it.";
  return it;
}
GTAVI_SHARED const gtavi_menu_page g_objects_page = {
    .title = "Objects", .crumb = "Objects", .id = 0x2200, .count = obj_count, .row = obj_row};

// Vehicle > Spawn Vehicle: the generated catalog (catalog_vehicles.c) in the shared browser. A
// build without spawning (spawn_enabled 0) says why on every entry.
static void spawn_activate(const gtavi_catalog_entry* e, void* user) {
  const int listed =
      e && e >= gtavi_vehicle_entries && e < gtavi_vehicle_entries + GTAVI_VEHICLE_COUNT;
  const int32_t ahead = listed ? gtavi_vehicle_spawn_ahead[e - gtavi_vehicle_entries] : 0;
  // A towed entry (trailers and implements) has no seat: Spawn Inside never applies to it.
  const int towed =
      listed && (gtavi_vehicle_flags[e - gtavi_vehicle_entries] & GTAVI_VEHICLE_F_TOWED);
  (towed ? gtavi_spawn_vehicle_entry_unseated : gtavi_spawn_vehicle_entry)(
      (gtavi_worker_mem*)user, gtavi_vehicle_model_of(e), ahead, e ? e->id : 0);
}
// The pressed entry shows the spawn's progress and result (PENDING, LOADING, DONE / PARTIAL /
// FAILED); the runtime cannot cancel a spawn (a submitted request always completes), so there is
// no cancel.
static void spawn_op(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user) {
  gtavi_spawn_op((const gtavi_worker_mem*)user, e ? e->id : 0, out);
}
static const char* spawn_label_text(uint32_t hash, void* user) {
  return gtavi_worker_label_text((gtavi_worker_mem*)user, hash);  // NULL = the generated label
}
static const char* spawn_unavailable(const gtavi_catalog_entry* e, void* user) {
  return gtavi_spawn_entry_unavailable((const gtavi_worker_mem*)user, e ? e->id : 0);
}
// The card shows the game's own road ratings as numbers, with bars relative to the catalog's
// highest value; the data names no units. A Progress fact (class, era, specialist) is shown with
// the game's text where it has one, else a name made from the data; a missing fact is left out,
// never "None".
static const char* const k_fact_names[GTAVI_VEHICLE_FACTS] = {"Class", "Era", "Specialist"};
static const char* spawn_fact(void* user, int32_t i, int k, const char** label, int* is_game) {
  const uint32_t key = gtavi_vehicle_facts[i][k];
  if (!key) {
    return 0;
  }
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const char* game = gtavi_worker_label_text(m, gtavi_vehicle_fact_labels[k]);
  *label = game ? game : k_fact_names[k];
  const char* v = gtavi_worker_label_text(m, key);
  if (is_game) {
    *is_game = v != 0;
  }
  v = v ? v : gtavi_vehicle_fact_fallback(key);
  return v[0] ? v : 0;
}

// Spawn Vehicle's card: the picture slot, the class (with the Progress list's secondary class,
// "Super · Sports"), the era and mod-shop specialist, the game's road ratings as meters, and the
// model key when a field is left (a card holds six).
static char s_spawn_sub[GTAVI_DETAIL_SUBTITLE];
// The class line (class, and the secondary class when it differs) into s_spawn_sub.
GTAVI_SHARED void spawn_card_sub(int32_t i, void* user) {
  const uint32_t c = gtavi_vehicle_entries[i].category;
  const char* cls = c < GTAVI_VEHICLE_CLASS_COUNT ? gtavi_vehicle_classes[c].name : 0;
  const char* label = 0;
  int second_game = 0;
  const char* second = spawn_fact(user, i, 0, &label, &second_game);
  gtavi_writer w;
  gtavi_writer_init(&w, s_spawn_sub, (int)sizeof(s_spawn_sub));
  if (cls) {
    gtavi_put_tr(&w, cls);
  }
  if (second && cls && !gtavi_str_eq(second, cls)) {
    char sec[GTAVI_DETAIL_SUBTITLE];
    if (second_game) {
      gtavi_str_copy(sec, (int)sizeof(sec), second);
    } else {
      gtavi_tr_copy(sec, (int)sizeof(sec), second);
    }
    if (!gtavi_str_eq(sec, s_spawn_sub)) {
      gtavi_put(&w, " \xc2\xb7 ");
      gtavi_put(&w, sec);
      while (w.truncated && w.len > 0 && s_spawn_sub[w.len - 1] == ' ') {
        s_spawn_sub[--w.len] = 0;  // a clipped secondary class can end on a word gap
      }
    }
  }
}
// The Specifications page: mass, and for a vehicle with driven wheels its drive layout and gears.
// These are the model's own handling data, not a measurement of the vehicle in the world. Offered
// only when vehicle i has one of them.
GTAVI_SHARED int spawn_has_specs(int32_t i) {
  const gtavi_vehicle_spec* s = &gtavi_vehicle_specs[i];
  return s->mass_kg || gtavi_vehicle_spec_front_pct(s) >= 0;
}
// The text pages of vehicle i in order, ratings (body page 1, when rated), specifications (2),
// facts (0): the body page for text page k.
GTAVI_SHARED int spawn_text_page(int32_t i, int rated, int k) {
  if (rated && k-- == 0) {
    return 1;
  }
  return spawn_has_specs(i) && k == 0 ? 2 : 0;
}
static void spawn_card_specs(gtavi_detail* d, int32_t i, void* user) {
  const gtavi_vehicle_spec* s = &gtavi_vehicle_specs[i];
  char v[GTAVI_DETAIL_VALUE];
  if (s->mass_kg) {
    const int lb = gtavi_units_imperial(user);
    const uint32_t mass =
        lb ? (uint32_t)(((uint64_t)s->mass_kg * 220462u + 50000u) / 100000u) : s->mass_kg;
    gtavi_format_number(v, (int)sizeof(v), (int32_t)mass, GTAVI_FMT_INT, 0, lb ? "lb" : "kg", 0);
    gtavi_detail_field_add(d, "Mass", v);
  }
  const int32_t front = gtavi_vehicle_spec_front_pct(s);
  if (front < 0) {
    return;  // no wheels row, or no driven wheels: drive and gears say nothing useful
  }
  if (front == 0 || front == 100) {
    gtavi_detail_word_add(d, "Drivetrain", front ? "Front-wheel" : "Rear-wheel");
  } else {
    gtavi_writer w;
    gtavi_writer_init(&w, v, (int)sizeof(v));
    const gtavi_arg a[1] = {GTAVI_ARG_INT(front)};
    gtavi_put_fmt(&w, "All-wheel, {0}% front", a, 1);
    gtavi_detail_field_add(d, "Drivetrain", v);
  }
  const uint32_t forward = s->gears & 0x7fu;
  const int electric = (s->gears & GTAVI_VEHICLE_SPEC_ELECTRIC) != 0;
  if (electric && forward == 1) {
    gtavi_detail_word_add(d, "Gears", "Electric, single speed");
  } else if (forward) {
    gtavi_writer w;
    gtavi_writer_init(&w, v, (int)sizeof(v));
    const gtavi_arg a[1] = {GTAVI_ARG_INT((int32_t)forward)};
    gtavi_put_fmt(&w, electric ? "Electric, {0} forward" : "{0} forward", a, 1);
    gtavi_detail_field_add(d, "Gears", v);
  }
}

static int spawn_detail(const gtavi_catalog_entry* e, gtavi_detail* d, void* user) {
  const int32_t i = gtavi_vehicle_index(e);
  if (i < 0) {
    return 0;
  }
  spawn_card_sub(i, user);
  const uint16_t* r = gtavi_vehicle_ratings[i];
  const int rated = (r[0] | r[1] | r[2] | r[3]) != 0;  // unrated: the game holds a placeholder
  // Where the menu can turn a card's pages: the model's picture first (its request waits for the
  // selection to settle), then the ratings, the specifications, the facts and the model key.
  // Otherwise one page: facts and ratings, and the key if there is room. `page` below is the text
  // view: -1 one page, 0 the facts, 1 the ratings, 2 the specifications.
  const int pictured = gtavi_vehicle_card_pictured(user, gtavi_vehicle_models[i]);
  int page = gtavi_detail_pages(d, (rated ? 2 : 1) + spawn_has_specs(i) + pictured);
  if (pictured && page == 0) {
    gtavi_str_copy(d->subtitle, GTAVI_DETAIL_SUBTITLE, s_spawn_sub);
    gtavi_vehicle_card_picture(d, gtavi_vehicle_models[i], user);
    return 1;
  }
  if (page >= 0) {
    page = spawn_text_page(i, rated, page - pictured);  // ratings, specifications, facts
  }
  spawn_card_body(d, i, page, 1, user);
  return 1;
}
// The Spawn card's text for vehicle i: page -1 everything that fits, 0 the facts and the model key,
// 1 the ratings, 2 the specifications (also the Workshop card's model pages). The subtitle is the
// class line.
GTAVI_SHARED void spawn_card_body(gtavi_detail* d, int32_t i, int page, int spawning, void* user) {
  const uint16_t* r = gtavi_vehicle_ratings[i];
  const int rated = (r[0] | r[1] | r[2] | r[3]) != 0;
  const char* label = 0;
  // Where a spawned vehicle lands is said only on the Spawn Vehicle card, not for the car you are
  // in. The spawner puts every vehicle ahead of you at ground height, so a boat or a towed vehicle
  // (GTAVI_VEHICLE_F_*) gets a line saying so, and that a towed one has no seat.
  const uint8_t flags = gtavi_vehicle_flags[i];
  gtavi_str_copy(d->subtitle, GTAVI_DETAIL_SUBTITLE, s_spawn_sub);
  if (page == 2) {
    gtavi_detail_text(d, 0, 0, "The model's own handling data, not a measurement of this vehicle.");
    spawn_card_specs(d, i, user);
    return;
  }
  gtavi_detail_text(
      d, 0, 0,
      spawning && (flags & GTAVI_VEHICLE_F_WATER)
          ? "A boat: it spawns ahead of you at ground height, on land as well, so stand at the "
            "water's edge. A model not spawned before may still fail."
      : spawning && (flags & GTAVI_VEHICLE_F_TOWED)
          ? "Towed, with no seat to sit in: it spawns ahead of you. A model not spawned before may "
            "still fail."
      : !rated    ? (spawning ? "No road ratings for this vehicle. A model not spawned before may "
                                "still fail."
                              : "No road ratings for this vehicle.")
      : page == 0 ? (spawning ? "The model's facts. A model not spawned before may still fail."
                              : "The model's facts.")
                  : (spawning ? "The game's own road ratings; bars compare with the highest in "
                                "this list. A model not spawned before may still fail."
                              : "The game's own road ratings; bars compare with the highest in "
                                "Spawn Vehicle."));
  if (page <= 0) {
    for (int k = 1; k < GTAVI_VEHICLE_FACTS; ++k) {
      int is_game = 0;
      const char* v = spawn_fact(user, i, k, &label, &is_game);
      if (v) {
        if (is_game) {
          gtavi_detail_field_add(d, label, v);
        } else {
          gtavi_detail_word_add(d, label, v);
        }
      }
    }
  }
  static const char* const k_names[GTAVI_VEHICLE_RATINGS] = {"Speed (rated)", "Accel. (rated)",
                                                             "Brakes (rated)", "Handling (rated)"};
  static const uint8_t k_tones[GTAVI_VEHICLE_RATINGS] = {GTAVI_TONE_STAMINA, GTAVI_TONE_GOOD,
                                                         GTAVI_TONE_WARN, GTAVI_TONE_FOCUS};
  for (int k = 0; rated && page != 0 && k < GTAVI_VEHICLE_RATINGS; ++k) {
    char num[12];
    gtavi_writer w;
    gtavi_writer_init(&w, num, (int)sizeof(num));
    gtavi_put_int(&w, gtavi_vehicle_ratings[i][k]);
    const uint32_t max = gtavi_vehicle_rating_max[k];
    gtavi_detail_meter_add(
        d, k_names[k], num,
        max ? (int32_t)((uint32_t)gtavi_vehicle_ratings[i][k] * 10000u / max) : 0, k_tones[k]);
  }
  if (page != 1 && d->field_count < GTAVI_DETAIL_FIELDS) {
    gtavi_detail_field_add(d, "Model", gtavi_vehicle_key((uint32_t)i));
  }
}

// Spawn Vehicle > Browse By: the same entries grouped by the game's Progress facts, era and
// mod-shop specialist, beside the game's classes. Built once, on the first visit. One category per
// value in the order of its generated name (eras read "1950 Antique", so they come out
// chronological), and a last one for the vehicles without a value. Names are the game's text where
// it has one (refreshed on every visit), else the generated name. A view only orders entry indices,
// so Recent, pins, spawning and the card belong to the entry in every view.
#define SPAWN_VIEW_CATS (GTAVI_VEHICLE_FACT_VALUES + 1u)
static gtavi_catalog_category s_spawn_vcats[2][SPAWN_VIEW_CATS];
static uint32_t s_spawn_vkey[2][SPAWN_VIEW_CATS];  // each category's fact key (0 = none listed)
static char s_spawn_vname[2][SPAWN_VIEW_CATS][32];
static uint16_t s_spawn_vorder[2][GTAVI_VEHICLE_COUNT];
// A third view bands the game's authored speed rating (the card's "Speed (rated)": a
// unitless road rating, not a measured speed), fastest first within each band, the unrated last.
#define SPAWN_SPEED_BANDS 8u
static const uint16_t k_spawn_speed_floor[SPAWN_SPEED_BANDS] = {800, 700, 600, 500,
                                                                400, 300, 200, 1};
static const char* const k_spawn_speed_names[SPAWN_SPEED_BANDS + 1] = {
    "Rated 800 and Up", "Rated 700-799", "Rated 600-699",   "Rated 500-599", "Rated 400-499",
    "Rated 300-399",    "Rated 200-299", "Rated Below 200", "Not Rated"};
static gtavi_catalog_category s_spawn_speed_cats[SPAWN_SPEED_BANDS + 1];
static uint16_t s_spawn_speed_order[GTAVI_VEHICLE_COUNT];
// A fourth view groups by manufacturer (catalog_vehicle_make.h, only makes that this game's data
// proves). A group is named by the game's text for the make, else by the English name where the
// build has it (GTAVI_GAME_TEXT_BAKED), else "Make N". Vehicles with no known make are the last
// group, Unknown Manufacturer.
#include "generated/catalog_vehicle_make.h"  // static tables for this file only
#if GTAVI_GAME_TEXT_BAKED
#include "generated/catalog_vehicle_make_text.h"  // game text: private builds only
#endif
#define SPAWN_MAKE_CATS (GTAVI_VEHICLE_MAKE_COUNT + 1u)
_Static_assert(GTAVI_VEHICLE_MAKE_COUNT < 255u, "make indexes are uint8_t");
static const char k_spawn_make_none[] = "Unknown Manufacturer";
static gtavi_catalog_category s_spawn_mcats[SPAWN_MAKE_CATS];
static uint8_t
    s_spawn_mcat_make[SPAWN_MAKE_CATS];  // each group's make (GTAVI_VEHICLE_MAKE_COUNT: none)
static char s_spawn_mname[SPAWN_MAKE_CATS][32];
static uint16_t s_spawn_morder[GTAVI_VEHICLE_COUNT];
static uint32_t s_spawn_header_next[4];
static gtavi_catalog_view s_spawn_views[4] = {
    {.name = "Era",
     .categories = s_spawn_vcats[0],
     .order = s_spawn_vorder[0],
     .order_count = GTAVI_VEHICLE_COUNT},
    {.name = "Specialist",
     .categories = s_spawn_vcats[1],
     .order = s_spawn_vorder[1],
     .order_count = GTAVI_VEHICLE_COUNT},
    {.name = "Speed Rating",
     .categories = s_spawn_speed_cats,
     .order = s_spawn_speed_order,
     .order_count = GTAVI_VEHICLE_COUNT,
     .ranked = 1},
    {.name = "Manufacturer",
     .categories = s_spawn_mcats,
     .order = s_spawn_morder,
     .order_count = GTAVI_VEHICLE_COUNT},
};
// Vehicle i's make (an index into gtavi_vehicle_make_keys), GTAVI_VEHICLE_MAKE_COUNT for none.
static uint32_t spawn_make_of(uint32_t i) {
  const uint32_t id = gtavi_vehicle_entries[i].id;
  uint32_t lo = 0, hi = GTAVI_VEHICLE_MAKE_MODELS;
  while (lo < hi) {
    const uint32_t mid = (lo + hi) / 2u;
    if (gtavi_vehicle_make_models[mid] < id) {
      lo = mid + 1u;
    } else {
      hi = mid;
    }
  }
  return lo < GTAVI_VEHICLE_MAKE_MODELS && gtavi_vehicle_make_models[lo] == id
             ? gtavi_vehicle_make_of[lo]
             : GTAVI_VEHICLE_MAKE_COUNT;
}
static void spawn_make_view_build(void) {
  uint8_t make[GTAVI_VEHICLE_COUNT];
  for (uint32_t i = 0; i < GTAVI_VEHICLE_COUNT; ++i) {
    make[i] = (uint8_t)spawn_make_of(i);
  }
  uint32_t at = 0, ncat = 0;
  for (uint32_t k = 0; k <= GTAVI_VEHICLE_MAKE_COUNT; ++k) {  // by English name, the unknown last
    const uint32_t first = at;
    for (uint32_t i = 0; i < GTAVI_VEHICLE_COUNT; ++i) {
      if (make[i] == k) {
        s_spawn_morder[at++] = (uint16_t)i;
      }
    }
    if (at > first) {
      s_spawn_mcat_make[ncat] = (uint8_t)k;
      s_spawn_mcats[ncat] = (gtavi_catalog_category){
          .name = s_spawn_mname[ncat], .first = first, .count = at - first};
      ++ncat;
    }
  }
  s_spawn_views[3].category_count = ncat;
}
// The band of vehicle i's speed rating (SPAWN_SPEED_BANDS = not rated: all four ratings zero).
static uint32_t spawn_speed_band(uint32_t i) {
  const uint16_t* r = gtavi_vehicle_ratings[i];
  if (!(r[0] | r[1] | r[2] | r[3])) {
    return SPAWN_SPEED_BANDS;
  }
  uint32_t b = 0;
  while (b < SPAWN_SPEED_BANDS - 1 && r[0] < k_spawn_speed_floor[b]) {
    ++b;
  }
  return b;
}
static void spawn_speed_view_build(void) {
  uint32_t at = 0, ncat = 0;
  for (uint32_t b = 0; b <= SPAWN_SPEED_BANDS; ++b) {
    const uint32_t first = at;
    for (uint32_t i = 0; i < GTAVI_VEHICLE_COUNT; ++i) {
      if (spawn_speed_band(i) != b) {
        continue;
      }
      // Insert fastest first; equal ratings keep the shipped order (class, label).
      uint32_t k = at++;
      while (k > first &&
             gtavi_vehicle_ratings[s_spawn_speed_order[k - 1]][0] < gtavi_vehicle_ratings[i][0]) {
        s_spawn_speed_order[k] = s_spawn_speed_order[k - 1];
        --k;
      }
      s_spawn_speed_order[k] = (uint16_t)i;
    }
    if (at > first) {  // no empty band
      s_spawn_speed_cats[ncat++] = (gtavi_catalog_category){
          .name = k_spawn_speed_names[b], .first = first, .count = at - first};
    }
  }
  s_spawn_views[2].category_count = ncat;
}
static const char* const k_spawn_view_none[2] = {"Era Not Listed", "No Specialist"};
static int spawn_str_less(const char* a, const char* b) {
  for (; *a && *a == *b; ++a, ++b) {
  }
  return (unsigned char)*a < (unsigned char)*b;
}
static void spawn_views_build(void) {
  for (int v = 0; v < 2; ++v) {
    const int k = v + 1;  // facts: 0 class, 1 era, 2 specialist
    uint32_t n = 0;
    for (uint32_t i = 0; i < GTAVI_VEHICLE_COUNT; ++i) {  // distinct values
      const uint32_t key = gtavi_vehicle_facts[i][k];
      uint32_t c = 0;
      while (c < n && s_spawn_vkey[v][c] != key) {
        ++c;
      }
      if (c == n && key && n < SPAWN_VIEW_CATS - 1) {
        s_spawn_vkey[v][n++] = key;
      }
    }
    for (uint32_t a = 1; a < n; ++a) {  // by generated name (insertion sort, once)
      const uint32_t key = s_spawn_vkey[v][a];
      uint32_t b = a;
      while (b > 0 && spawn_str_less(gtavi_vehicle_fact_fallback(key),
                                     gtavi_vehicle_fact_fallback(s_spawn_vkey[v][b - 1]))) {
        s_spawn_vkey[v][b] = s_spawn_vkey[v][b - 1];
        --b;
      }
      s_spawn_vkey[v][b] = key;
    }
    s_spawn_vkey[v][n++] = 0;  // the vehicles with none listed, last
    uint32_t at = 0;
    uint32_t ncat = 0;
    for (uint32_t c = 0; c < n; ++c) {
      const uint32_t first = at;
      for (uint32_t i = 0; i < GTAVI_VEHICLE_COUNT; ++i) {  // the shipped order (class, label)
        if (gtavi_vehicle_facts[i][k] == s_spawn_vkey[v][c]) {
          s_spawn_vorder[v][at++] = (uint16_t)i;
        }
      }
      if (at == first) {
        continue;  // (no vehicle without a value: no empty "none" category)
      }
      s_spawn_vkey[v][ncat] = s_spawn_vkey[v][c];
      s_spawn_vcats[v][ncat] = (gtavi_catalog_category){
          .name = s_spawn_vname[v][ncat], .first = first, .count = at - first};
      ++ncat;
    }
    s_spawn_views[v].category_count = ncat;
  }
  spawn_speed_view_build();
  spawn_make_view_build();
}
#if !GTAVI_GAME_TEXT_BAKED
// A make the game's text did not name, in a build without the private names: "Make 7".
static void spawn_make_number(char* out, int cap, uint32_t k) {
  gtavi_writer w;
  gtavi_writer_init(&w, out, cap);
  gtavi_put_tr(&w, "Make ");
  gtavi_put_int(&w, (int32_t)k + 1);
}
#endif
static void spawn_view_name(uint32_t v, uint32_t c, gtavi_worker_mem* m) {
  if (v < 2) {
    const uint32_t key = s_spawn_vkey[v][c];
    const char* t = gtavi_worker_label_text(m, key);
    const int is_game = t != 0;
    t = t ? t : key ? gtavi_vehicle_fact_fallback(key) : k_spawn_view_none[v];
    s_spawn_vcats[v][c].flags = is_game ? GTAVI_CAT_VERBATIM : 0u;
    gtavi_str_copy(s_spawn_vname[v][c], (int)sizeof(s_spawn_vname[v][c]),
                   t[0] ? t : k_spawn_view_none[v]);
    return;
  }
  const uint32_t k = s_spawn_mcat_make[c];
  const char* t = 0;
  int verbatim = 0;
  if (k < GTAVI_VEHICLE_MAKE_COUNT) {
    t = gtavi_worker_label_text(m, gtavi_vehicle_make_keys[k]);
    verbatim = t != 0;
#if GTAVI_GAME_TEXT_BAKED
    if (!t) {
      t = gtavi_vehicle_make_strings + gtavi_vehicle_make_name_offsets[k];
      verbatim = 1;
    }
#else
    if (!t) {
      spawn_make_number(s_spawn_mname[c], (int)sizeof(s_spawn_mname[c]), k);
      s_spawn_mcats[c].flags = GTAVI_CAT_VERBATIM;
      return;
    }
#endif
  }
  s_spawn_mcats[c].flags = verbatim ? GTAVI_CAT_VERBATIM : 0u;
  gtavi_str_copy(s_spawn_mname[c], (int)sizeof(s_spawn_mname[c]), t ? t : k_spawn_make_none);
}

static void spawn_views_open(void* user) {
  (void)user;
  if (!s_spawn_views[0].category_count) {
    spawn_views_build();
  }
  for (uint32_t v = 0; v < 4; ++v) {
    if (v == 2) {
      continue;  // Speed Rating has fixed names
    }
    s_spawn_header_next[v] = 0;
    for (uint32_t c = 0; c < s_spawn_views[v].category_count; ++c) {
      spawn_view_name(v, c, 0);
    }
  }
}

// Runs after the frame's scene is published. It refreshes only the chosen view, with the budget its
// rows left, and resumes at the next heading on the following tick.
static void spawn_views_tick(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const gtavi_catalog_view* view = gtavi_catalog_view_shown();
  const gtavi_menu_state* st = user ? &gtavi_core_of(user)->state : 0;
  if (!view || view == &s_spawn_views[2] || !gtavi_catalog_in_use(&k_vehicle_catalog, st)) {
    return;
  }
  const uint32_t v = (uint32_t)(view - s_spawn_views);
  uint32_t* next = &s_spawn_header_next[v];
  while (*next < view->category_count && gtavi_text_budget_available(user)) {
    spawn_view_name(v, (*next)++, m);
  }
}

// In the Speed Rating view each row shows the speed rating it is ranked by ("880", the card's
// "Speed (rated)"); elsewhere, and for an unrated vehicle, nothing.
static const char* spawn_meta(const gtavi_catalog_entry* e, void* user) {
  (void)user;
  const gtavi_catalog_category* c = gtavi_catalog_category_shown();
  const int32_t i = gtavi_vehicle_index(e);
  if (gtavi_catalog_view_shown() != &s_spawn_views[2] || i < 0 || !c || c < s_spawn_speed_cats ||
      c >= s_spawn_speed_cats + s_spawn_views[2].category_count ||
      spawn_speed_band((uint32_t)i) == SPAWN_SPEED_BANDS) {
    return 0;
  }
  static char ring[16][8];
  static uint32_t next;
  gtavi_writer w;
  gtavi_writer_init(&w, ring[next++ % 16u], 8);
  gtavi_put_int(&w, gtavi_vehicle_ratings[i][0]);
  return w.buf;
}
GTAVI_SHARED const gtavi_catalog k_vehicle_catalog = {.title = "Spawn Vehicle",
                                                      .categories = gtavi_vehicle_classes,
                                                      .category_count = GTAVI_VEHICLE_CLASS_COUNT,
                                                      .entries = gtavi_vehicle_entries,
                                                      .entry_count = GTAVI_VEHICLE_COUNT,
                                                      .activate = spawn_activate,
                                                      .unavailable = spawn_unavailable,
                                                      .verb = "Spawn",
                                                      .category_hint = "Class",
                                                      .label_text = spawn_label_text,
                                                      .sort_key = gtavi_menu_catalog_sort_key,
                                                      .page_id = 0x4100,
                                                      .detail = spawn_detail,
                                                      .strings = gtavi_vehicle_strings,
                                                      .op = spawn_op,
                                                      .focus = gtavi_vehicle_model_entry,
                                                      .on_open = spawn_views_open,
                                                      .tick = spawn_views_tick,
                                                      .meta = spawn_meta,
                                                      .views = s_spawn_views,
                                                      .view_count = 4};
// Spawn Options' on/off rows are ordinary toggles; they are preferences, so Turn Off All Features
// skips their page (features_off_page).
static int spawn_colour_text(int32_t value, char* buf, int cap, void* user) {
  (void)user;
  if (cap < 2) {
    return 0;
  }
  return value <= 0 ? gtavi_tr_copy(buf, cap, "Original")
                    : gtavi_paint_colour_text(value - 1, buf, cap, user);
}
static void spawn_delete_prev_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  switch (gtavi_spawn_previous_state(user)) {
    case GTAVI_PREV_QUEUED:
      out->status = GTAVI_STATUS_WAITING;
      out->text = "Pending deletion when you get out. Turn this off now to cancel.";
      break;
    case GTAVI_PREV_SENT:
      out->status = GTAVI_STATUS_WAITING;
      out->text =
          "Delete already sent. Turning this off stops further attempts but cannot undo "
          "that request.";
      break;
    case GTAVI_PREV_DRAINING:
      out->status = GTAVI_STATUS_WAITING;
      out->text = "Checking the delete already sent. No automatic retry.";
      break;
    case GTAVI_PREV_CANCELLED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Pending deletes canceled. Delete Spawned Vehicles is separate.";
      break;
    case GTAVI_PREV_DELETED:
      out->status = GTAVI_STATUS_DONE;
      out->text = "Previous spawn deleted";
      break;
    case GTAVI_PREV_GONE:
      out->status = GTAVI_STATUS_DONE;
      out->text = "The previous vehicle was already gone.";
      break;
    case GTAVI_PREV_FAILED:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Previous spawn deletion not confirmed.";
      break;
    case GTAVI_PREV_PARTIAL:
      out->status = GTAVI_STATUS_PARTIAL;
      out->text = "Some previous-spawn deletions were not confirmed.";
      break;
    default:
      break;
  }
}
static const gtavi_menu_item k_spawn_option_items[] = {
    {GTAVI_TOGGLE_BOUND_F("Spawn Inside", spawn_seat), GTAVI_SPAWN_OPTION, .id = 0x4401,
     .holds = GTAVI_HOLDS_OPTION,
     .desc =
         "On: tries to put you in the driver's seat when free. Off: leaves it in front of you."},
    {GTAVI_TOGGLE_BOUND_F("Delete Previous Spawn", spawn_delete_prev), GTAVI_SPAWN_OPTION,
     .id = 0x4402, .holds = GTAVI_HOLDS_OPTION, .op = spawn_delete_prev_op,
     .desc =
         "On spawn, deletes the previous vehicle only if this character spawned it. Waits until "
         "you get out. Turn off to cancel pending deletes. Delete Spawned Vehicles is separate."},
    {GTAVI_TOGGLE_BOUND_F("Engine On", spawn_engine_on), GTAVI_SPAWN_OPTION, .id = 0x4403,
     .holds = GTAVI_HOLDS_OPTION, .desc = "Starts the engine of the new vehicle."},
    {GTAVI_SLIDER_F("Spawn Color", &(int32_t){0}, 0, GTAVI_PAINT_COLOUR_COUNT, 1, 0),
     GTAVI_BIND_RANGE(spawn_colour), GTAVI_SPAWN_OPTION, .id = 0x4404, .flags = GTAVI_ITEM_CHOICE,
     .value_text = spawn_colour_text,
     .desc =
         "The primary color for new vehicles, applied once you drive them; do so soon. Original "
         "keeps the game's color."},
    {GTAVI_TOGGLE_BOUND_F("Remove Tracker on Spawn", spawn_untrack), GTAVI_SPAWN_OPTION,
     .id = 0x4405, .holds = GTAVI_HOLDS_OPTION,
     .op = gtavi_spawn_untrack_op,
     .desc = "Drive the new car soon to remove its tracker. Turn off to cancel before removal."},
};
GTAVI_SHARED const gtavi_menu_page g_spawn_options_page = {
    GTAVI_PAGE_F("Spawn Options", k_spawn_option_items), .id = 0x4400, .crumb = "Spawn Options"};
_Static_assert(GTAVI_SPAWN_LIST_MAX == 16, "Spawn Vehicle's full-list text names 16");
