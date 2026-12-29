// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Player > Performances, Scenarios and the animation lists: catalogs of clips and scenarios to play
// on you or on somebody with you.

#include "menu/features/people/people_pages_animations.h"
#include "menu/features/menu_pages.h"
#include "menu/features/studio/studio.h"
#include "menu/ui/menu_catalog.h"
#include "menu/ui/menu_format.h"

// Player > Performances: animations of the game played on your character. Cross plays; while one
// runs, Cross on it stops it. Built once from gtavi_anim_entries. An entry's id is a hash of
// dictionary and clip, so it stays the same across builds and can be pinned. Never turned on by a
// load.
#define PERF_N GTAVI_ANIM_ENTRIES
static gtavi_catalog_entry s_perf_entries[PERF_N];
static uint8_t s_perf_src[PERF_N];  // the gtavi_anim_entries index of each catalog entry
static char s_perf_strings[PERF_N * 32];
static gtavi_catalog_category s_perf_cats[GTAVI_ANIM_GROUPS];
static const char* const k_perf_groups[GTAVI_ANIM_GROUPS] = {"Idle", "Gestures", "Dances",
                                                             "Scenarios", "Actions"};
_Static_assert(sizeof(k_perf_groups) / sizeof(k_perf_groups[0]) == GTAVI_ANIM_GROUPS,
               "one name per animation group");
static int s_perf_init;
// Categories from the worker's groups (empty ones left out), entries by group then name.
GTAVI_SHARED void perf_init(void) {
  if (s_perf_init) {
    return;
  }
  uint32_t at = 0, n = 0, ncat = 0;
  for (uint32_t g = 0; g < GTAVI_ANIM_GROUPS; ++g) {
    const uint32_t first = n;
    for (uint32_t i = 0; i < PERF_N; ++i) {
      const gtavi_anim_entry* a = &gtavi_anim_entries[i];
      if (a->group != g) {
        continue;
      }
      const char* name = a->label ? a->label : "Performance";
      uint32_t k = n;  // insert by name inside the group (a few entries: a plain insertion)
      while (k > first) {
        const char* prev = s_perf_strings + s_perf_entries[k - 1].label;
        uint32_t c = 0;
        while (prev[c] && prev[c] == name[c]) {
          ++c;
        }
        if ((uint8_t)prev[c] <= (uint8_t)name[c]) {
          break;
        }
        s_perf_entries[k] = s_perf_entries[k - 1];
        s_perf_src[k] = s_perf_src[k - 1];
        --k;
      }
      s_perf_entries[k].id = a->dict * 0x9e3779b1u ^ a->clip;
      s_perf_entries[k].label_hash = 0;
      s_perf_entries[k].label = at;
      s_perf_entries[k].category = (uint16_t)ncat;
      s_perf_entries[k].flags = 0;
      s_perf_src[k] = (uint8_t)i;
      at += (uint32_t)gtavi_str_copy(s_perf_strings + at, 31, name) + 1u;
      ++n;
    }
    if (n > first) {
      s_perf_cats[ncat] = (gtavi_catalog_category){k_perf_groups[g], 0, 0, first, n - first};
      ++ncat;
    }
  }
  k_perf_catalog.category_count = ncat;
  k_perf_catalog.entry_count = n;
  s_perf_init = 1;
}
// The worker's index of a catalog entry, or -1.
static int32_t perf_index(const gtavi_catalog_entry* e) {
  return (e >= s_perf_entries && e < s_perf_entries + PERF_N) ? s_perf_src[e - s_perf_entries] : -1;
}
// The entry the worker is loading, playing or stopping, or -1 (its own getter).
static int32_t perf_playing(void* user) {
  return gtavi_anim_current(user);
}
// Who a performance plays on: 0 = you, else the id of a person with you. Set by the row that opened
// the catalog (a person's Performances row carries their id) and by the Play On row, which heads
// the catalog while anyone is with you.
static uint32_t s_perf_target;
// A pin (Favorites, Quick Wheel) has no page behind it: it plays on you.
static uint32_t perf_target(const gtavi_catalog* c, void* user) {
  return gtavi_catalog_in_use(c, &gtavi_core_of(user)->state) ? s_perf_target : 0;
}
static int32_t s_perf_target_sel;
static uint32_t s_perf_target_ids[1 + GTAVI_ACTORS_MAX];
static const char* s_perf_target_opts[1 + GTAVI_ACTORS_MAX];
static char s_perf_target_names[GTAVI_ACTORS_MAX][PEOPLE_NAME_CAP];
// "Person 3": an actor's name until the ped model catalog gives one (the id is the session serial).
GTAVI_SHARED void people_name(char* out, int cap, uint32_t id) {
  gtavi_writer w;
  gtavi_writer_init(&w, out, cap);
  gtavi_put_tr(&w, "Person ");
  gtavi_put_int(&w, (int32_t)id);
}
static void perf_target_changed(int row, int32_t v, void* user) {
  (void)row;
  (void)user;
  s_perf_target = (v >= 0 && v <= (int32_t)GTAVI_ACTORS_MAX) ? s_perf_target_ids[v] : 0;
}
static gtavi_menu_item s_perf_head = {
    GTAVI_STEPPER_F("Play On", &s_perf_target_sel, s_perf_target_opts, 1, perf_target_changed),
    .id = 0x0b30, .flags = GTAVI_ITEM_CHOICE | GTAVI_ITEM_NO_PIN,
    .desc = "Who the performance plays on: you, or someone with you (People)."};
static void perf_opened_from(const gtavi_menu_item* from, void* user) {
  s_perf_target = (from && from->id > PEOPLE_PERF_ID && from->id < PEOPLE_PERF_ID + 0x10000u)
                      ? from->id - PEOPLE_PERF_ID
                  : (from && from->id > PEOPLE_SCEN_ID && from->id < PEOPLE_SCEN_ID + 0x10000u)
                      ? from->id - PEOPLE_SCEN_ID
                      : 0;
  gtavi_actor_info a[GTAVI_ACTORS_MAX];
  const int n = gtavi_actor_list(user, a, (int)GTAVI_ACTORS_MAX);
  s_perf_target_ids[0] = 0;
  s_perf_target_opts[0] = "You";
  s_perf_target_sel = 0;
  int k = 1;
  for (int i = 0; i < n && k <= (int)GTAVI_ACTORS_MAX; ++i, ++k) {
    s_perf_target_ids[k] = a[i].id;
    people_actor_name(s_perf_target_names[k - 1], PEOPLE_NAME_CAP, a, n, i);
    s_perf_target_opts[k] = s_perf_target_names[k - 1];
    if (a[i].id == s_perf_target) {
      s_perf_target_sel = k;
    }
  }
  if (s_perf_target && !s_perf_target_sel) {
    s_perf_target = 0;  // that actor is gone: you
  }
  s_perf_head.option_count = k;
}
static const gtavi_menu_item* perf_head(void* user) {
  (void)user;
  return s_perf_head.option_count > 1 ? &s_perf_head : 0;  // only while anyone is with you
}
static void perf_activate(const gtavi_catalog_entry* e, void* user) {
  const int32_t i = perf_index(e);
  if (i < 0) {
    return;
  }
  if (perf_playing(user) == i) {
    gtavi_anim_stop(user);  // Cross again: stop it
  } else {
    (void)gtavi_anim_play_on(user, perf_target(&k_perf_catalog, user), i);
  }
}
// Any other clip, one from either registry browser included, locks the page.
static const char* perf_unavailable(const gtavi_catalog_entry* e, void* user) {
  const int32_t p = perf_playing(user);
  if (p != -1 && p != perf_index(e)) {
    return "Another animation is playing. Stop it first";
  }
  // NULL while a clip runs: Cross stops it.
  return gtavi_anim_unavailable_on(user, perf_target(&k_perf_catalog, user));
}
// The worker's state on the entry its attempt names: running, or the last answer, a refusal too.
static void perf_op(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user) {
  if (gtavi_anim_attempt_is(user, perf_index(e), 0, 0, 0)) {
    gtavi_anim_op(user, out);
  }
}
// "4.5 s" from milliseconds (one decimal).
static void perf_seconds(gtavi_writer* w, int32_t ms) {
  gtavi_put_fixed(w, ms / 100, 1);
  gtavi_put(w, " s");
}
// A performance's card: the group, how it ends (a loop or a held pose needs Stop, so the card says
// so), its length when known, a female version when one exists (every entry plays on either
// character; the worker picks Lucia's variant itself), and where it plays.
static int perf_detail(const gtavi_catalog_entry* e, gtavi_detail* d, void* user) {
  const int32_t i = perf_index(e);
  if (i < 0) {
    return 0;
  }
  (void)user;
  const gtavi_anim_entry* a = &gtavi_anim_entries[i];
  gtavi_detail_text(d, 0, a->group < GTAVI_ANIM_GROUPS ? k_perf_groups[a->group] : "Performance",
                    0);
  char v[GTAVI_DETAIL_VALUE];
  const int stops = a->ends == GTAVI_ANIM_ENDS_LOOP || a->ends == GTAVI_ANIM_ENDS_HOLD;
  gtavi_writer w;
  gtavi_writer_init(&w, v, (int)sizeof(v));
  if (a->ends == GTAVI_ANIM_ENDS_TIMED && a->duration_ms > 0) {
    char secs[16];  // the length with its unit, formatted here and passed as text
    gtavi_writer ws;
    gtavi_writer_init(&ws, secs, (int)sizeof(secs));
    perf_seconds(&ws, a->duration_ms);
    const gtavi_arg t[1] = {GTAVI_ARG_TEXT(secs)};
    gtavi_put_fmt(&w, "After {0}", t, 1);
    gtavi_detail_field_add(d, "Ends", v);
  } else {
    gtavi_detail_word_add(d, "Ends",
                          a->ends == GTAVI_ANIM_ENDS_LOOP   ? "When you stop it"
                          : a->ends == GTAVI_ANIM_ENDS_HOLD ? "Holds pose until stopped"
                                                            : "By itself");
  }
  if (a->ends != GTAVI_ANIM_ENDS_TIMED && a->duration_ms > 0) {
    gtavi_writer_init(&w, v, (int)sizeof(v));
    perf_seconds(&w, a->duration_ms);
    gtavi_detail_field_add(d, "Length", v);
  }
  if (a->female_dict) {
    gtavi_detail_word_add(d, "Lucia", "Female version");
  }
  gtavi_detail_word_add(d, "Plays", "On foot");
  gtavi_detail_text(d, 0, 0,
                    stops ? "It keeps going until you stop it: Cross on it again. It also stops "
                            "in a vehicle or on a character switch."
                          : "Cross again stops it early; it also stops in a vehicle or on a "
                            "character switch.");
  return 1;
}
static const char* perf_describe(const gtavi_catalog_entry* e, void* user) {
  if (perf_playing(user) != perf_index(e)) {
    return 0;
  }
  const uint32_t on = gtavi_anim_target(user);  // 0 = you
  if (!on) {
    return "Playing. Cross stops it.";
  }
  static char d[48];
  gtavi_writer w;
  gtavi_writer_init(&w, d, (int)sizeof(d));
  const gtavi_arg a[1] = {GTAVI_ARG_INT((int32_t)on)};
  gtavi_put_fmt(&w, "Playing on Person {0}. Cross stops it.", a, 1);  // (people_name's form)
  return d;
}
GTAVI_SHARED gtavi_catalog k_perf_catalog = {.title = "Performances",
                                             .categories = s_perf_cats,
                                             .category_count = 0,  // perf_init
                                             .entries = s_perf_entries,
                                             .entry_count = 0,
                                             .activate = perf_activate,
                                             .unavailable = perf_unavailable,
                                             .verb = "Play",
                                             .page_id = 0x3600,
                                             .strings = s_perf_strings,
                                             .op = perf_op,
                                             .detail = perf_detail,
                                             .describe = perf_describe,
                                             .no_letters = 1,
                                             .opened_from = perf_opened_from,
                                             .head = perf_head,
                                             .prepare = perf_init,
                                             .menu_words = 1};  // people_anim.c's own names

// Player > Scenarios: the game's own ambient scenarios (catalog_scenarios.h), in generated groups
// (Stand, Sit, Lean, ...), the ones the game uses most first. Cross starts one where the target
// stands (Play On, shared with Performances), Cross on it again stops it. A scenario for a seat,
// wall, railing, bed or vehicle (GTAVI_SCEN_SURFACE) may sit on air in the open: its row says
// "Needs a spot" and its card explains. Entry id = the scenario hash, so pins and Recent survive
// table changes.
#include "generated/catalog_scenarios.h"
static gtavi_catalog_entry s_scen_entries[GTAVI_SCENARIO_ENTRIES];
static gtavi_catalog_category s_scen_cats[GTAVI_SCENARIO_GROUPS];
static uint32_t s_scen_last;  // the scenario the menu last started (its result stays on its row)
static uint8_t s_scen_mixed[GTAVI_SCENARIO_GROUPS];  // a group with and without surface scenarios
GTAVI_SHARED void scen_init(void) {
  if (k_scen_catalog.entry_count) {
    return;
  }
  uint32_t ncat = 0;
  for (uint32_t i = 0; i < GTAVI_SCENARIO_ENTRIES; ++i) {
    const gtavi_scenario_entry* s = &gtavi_scenarios[i];
    const uint32_t g = s->group < GTAVI_SCENARIO_GROUPS ? s->group : GTAVI_SCENARIO_GROUPS - 1;
    if (!ncat || s_scen_cats[ncat - 1].name != gtavi_scenario_groups[g]) {
      s_scen_cats[ncat] = (gtavi_catalog_category){gtavi_scenario_groups[g], 0, 0, i, 0};
      ++ncat;  // the table is sorted by group
    }
    s_scen_cats[ncat - 1].count++;
    s_scen_entries[i].id = s->hash;
    s_scen_entries[i].label_hash = 0;
    s_scen_entries[i].label = s->label_off;  // into gtavi_scenario_labels (the catalog's strings)
    s_scen_entries[i].category = (uint16_t)(ncat - 1);
    s_scen_entries[i].flags = 0;
  }
  k_scen_catalog.category_count = ncat;
  k_scen_catalog.entry_count = GTAVI_SCENARIO_ENTRIES;
  for (uint32_t c = 0; c < ncat; ++c) {  // the row note only tells entries apart in a mixed group
    uint32_t surf = 0;
    for (uint32_t j = 0; j < s_scen_cats[c].count; ++j) {
      surf += (gtavi_scenarios[s_scen_cats[c].first + j].flags & GTAVI_SCEN_SURFACE) ? 1u : 0u;
    }
    s_scen_mixed[c] = surf && surf < s_scen_cats[c].count;
  }
}
static const gtavi_scenario_entry* scen_of(const gtavi_catalog_entry* e) {
  return (e >= s_scen_entries && e < s_scen_entries + GTAVI_SCENARIO_ENTRIES)
             ? &gtavi_scenarios[e - s_scen_entries]
             : 0;
}
static void scen_activate(const gtavi_catalog_entry* e, void* user) {
  const gtavi_scenario_entry* s = scen_of(e);
  if (!s) {
    return;
  }
  if (gtavi_scenario_current(user) == s->hash) {
    gtavi_scenario_stop(user);  // Cross again: stop it
  } else {
    s_scen_last = s->hash;  // the attempt's own answer, a refusal included, shows on this entry
    (void)gtavi_scenario_play_on(user, perf_target(&k_scen_catalog, user), s->hash);
  }
}
static const char* scen_unavailable(const gtavi_catalog_entry* e, void* user) {
  const uint32_t now = gtavi_scenario_current(user);
  if (now && now != e->id) {
    return "Another scenario is running. Stop it first";
  }
  return now == e->id ? 0
                      : gtavi_scenario_unavailable_on(user, perf_target(&k_scen_catalog, user));
}
static void scen_op(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user) {
  const uint32_t now = gtavi_scenario_current(user);
  if (now == e->id || (!now && s_scen_last == e->id)) {
    gtavi_scenario_op(user, out);
  }
}
static const char* scen_meta(const gtavi_catalog_entry* e, void* user) {
  (void)user;
  const gtavi_scenario_entry* s = scen_of(e);
  return (s && (s->flags & GTAVI_SCEN_SURFACE) && e->category < GTAVI_SCENARIO_GROUPS &&
          s_scen_mixed[e->category])
             ? "Needs a spot"
             : 0;
}
// A group where every scenario needs a surface says so once, on its row.
static const char* scen_category_describe(const gtavi_catalog_category* c, void* user) {
  (void)user;
  const uint32_t k = (uint32_t)(c - s_scen_cats);
  if (k >= GTAVI_SCENARIO_GROUPS || s_scen_mixed[k] || !c->count ||
      !(gtavi_scenarios[c->first].flags & GTAVI_SCEN_SURFACE)) {
    return 0;
  }
  return "Each one needs its seat, wall, bed or vehicle at the spot: start it there.";
}
static const char* scen_describe(const gtavi_catalog_entry* e, void* user) {
  return gtavi_scenario_current(user) == e->id ? "Running. Cross stops it." : 0;
}
static int scen_detail(const gtavi_catalog_entry* e, gtavi_detail* d, void* user) {
  (void)user;
  const gtavi_scenario_entry* s = scen_of(e);
  if (!s) {
    return 0;
  }
  const uint32_t g = s->group < GTAVI_SCENARIO_GROUPS ? s->group : GTAVI_SCENARIO_GROUPS - 1;
  gtavi_detail_text(d, 0, gtavi_scenario_groups[g], 0);
  char v[GTAVI_DETAIL_VALUE];
  gtavi_writer w;
  gtavi_writer_init(&w, v, (int)sizeof(v));
  const gtavi_arg a[1] = {GTAVI_ARG_INT((int32_t)s->calls)};
  gtavi_put_fmt(&w, s->calls == 1 ? "{0} script reference" : "{0} script references", a, 1);
  gtavi_detail_field_add(d, "Game uses it", v);
  gtavi_detail_word_add(d, "Starts", "Where they stand");
  if (s->flags & GTAVI_SCEN_SURFACE) {
    gtavi_detail_word_add(d, "Needs", "A seat, wall or bed there");
  }
  static char body[GTAVI_DETAIL_BODY];
  char name[65];
  gtavi_str_copy(name, sizeof(name), gtavi_scenario_name((int)(s - gtavi_scenarios)));
  const gtavi_arg key = gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME);
  gtavi_writer_init(&w, body, sizeof(body));
  gtavi_put_fmt(&w, (s->flags & GTAVI_SCEN_SURFACE)
                       ? "Start it at the right spot: in the open it may sit on air or lean on "
                         "nothing. Game name: {0}"
                       : "Cross again stops it. Game name: {0}",
                &key, 1);
  gtavi_detail_text(d, 0, 0, body);
  return 1;
}
GTAVI_SHARED gtavi_catalog k_scen_catalog = {.title = "Scenarios",
                                             .categories = s_scen_cats,
                                             .entries = s_scen_entries,
                                             .activate = scen_activate,
                                             .unavailable = scen_unavailable,
                                             .verb = "Start",
                                             .page_id = 0x3900,
                                             .category_hint = "Group",
                                             .strings = gtavi_scenario_labels,
                                             .meta = scen_meta,
                                             .describe = scen_describe,
                                             .op = scen_op,
                                             .detail = scen_detail,
                                             .no_letters = 1,  // most used first, not by name
                                             .category_describe = scen_category_describe,
                                             .opened_from = perf_opened_from,
                                             .head = perf_head,
                                             .prepare = scen_init};

// Player > Animations in Memory (the animation registry,
// bound only in the anim diagnostic build): the game's animation dictionaries resident in memory
// now (it changes with what is around you), each opening its clips; Cross plays a clip through
// Performances, Cross again stops it. Names are read a few at a time, only for rows on screen;
// until then a row reads "Dictionary 1a2b3c4d". Dictionaries list in hash order with their hash
// as the row id, so a new scan keeps their places; the clips page follows its dictionary by hash.
// Clip row ids: 0xa400 + clip.
#define AREG_CLIP_ID \
  GTAVI_ID_RANGE(0xa400u, 0xa7f8u, "a clip of the open dictionary (Animations in Memory)")
#define AREG_LAST_ID (AREG_CLIP_ID + 0x3fa)
static unsigned s_areg_next;
static char s_areg_label[4][GTAVI_SCENE_LABEL];
static char s_areg_desc[4][GTAVI_AR_NAME_LEN + 48];
static char s_areg_value[4][16];
// The listing in hash order (stable across snapshots: a rescan keeps every dictionary's place
// relative to the others), rebuilt once per generation; the hashes are kept for a binary search.
static uint16_t s_areg_order[GTAVI_AR_MAX];
static uint32_t s_areg_hash[GTAVI_AR_MAX];
static int32_t s_areg_order_n;
static uint32_t s_areg_order_gen;
// The dictionary the clips page shows, by hash (its listing index belongs to one generation).
static uint32_t s_areg_open_hash;
static int32_t s_areg_open = -1;
static uint32_t s_areg_open_gen;
static uint32_t s_areg_last_hash;  // the last dictionary opened (the "Last opened" row)
static char s_areg_last_label[GTAVI_SCENE_LABEL];
static int32_t s_areg_loop;        // Loop toggle on the clips page (UI only)
static gtavi_anim_reg_clip s_areg_clips[GTAVI_AR_CLIPS];

static uint32_t areg_gen(void* user) {
  gtavi_anim_reg_info info;
  gtavi_anim_reg_info_get(user, &info);
  return info.generation;  // 0 until the first snapshot completes
}
// Sort the current generation's listing by hash (shell sort; once per generation).
static void areg_sync_order(void* user) {
  const uint32_t gen = areg_gen(user);
  if (gen == s_areg_order_gen) {
    return;
  }
  s_areg_order_gen = gen;
  s_areg_order_n = 0;
  gtavi_anim_reg_dict d;
  for (int32_t i = 0; i < (int32_t)GTAVI_AR_MAX && gtavi_anim_reg_dict_get(user, gen, i, &d); ++i) {
    s_areg_order[i] = (uint16_t)i;
    s_areg_hash[i] = d.hash;
    s_areg_order_n = i + 1;
  }
  for (int32_t gap = s_areg_order_n / 2; gap > 0; gap /= 2) {
    for (int32_t i = gap; i < s_areg_order_n; ++i) {
      const uint16_t o = s_areg_order[i];
      const uint32_t h = s_areg_hash[o];
      int32_t j = i;
      for (; j >= gap && s_areg_hash[s_areg_order[j - gap]] > h; j -= gap) {
        s_areg_order[j] = s_areg_order[j - gap];
      }
      s_areg_order[j] = o;
    }
  }
}
// The listing index of `hash` in the current generation, or -1 (not in memory now).
static int32_t areg_find(void* user, uint32_t hash) {
  areg_sync_order(user);
  int32_t lo = 0, hi = s_areg_order_n - 1;
  while (lo <= hi) {
    const int32_t mid = (lo + hi) / 2;
    const uint32_t h = s_areg_hash[s_areg_order[mid]];
    if (h == hash) {
      return s_areg_order[mid];
    }
    if (h < hash) {
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  return -1;
}
static int areg_has(const char* s, const char* w) {
  for (; *s; ++s) {
    int i = 0;
    while (w[i] && s[i] == w[i]) {
      ++i;
    }
    if (!w[i]) {
      return 1;
    }
  }
  return 0;
}
static int areg_starts(const char* s, const char* w) {
  while (*w && *s == *w) {
    ++s, ++w;
  }
  return !*w;
}
// Static heuristic (a prop clip can hold the player in a T-pose): a name that looks
// like an object's animation ("prop_...", or a dictionary named "..._clip") may not suit people.
// The worker's rig check will replace it.
static int areg_propish(const char* name) {
  return name && (areg_starts(name, "prop_") || areg_has(name, "_clip"));
}
// "neutral · standing": the last two segments of an '@' path.
static void areg_short(char* out, int cap, const char* name) {
  const char* last = name;
  const char* prev = 0;
  for (const char* c = name; *c; ++c) {
    if (*c == '@') {
      prev = last;
      last = c + 1;
    }
  }
  int n = 0;
  if (prev) {
    for (const char* c = prev; c < last - 1 && n < cap - 1; ++c) {
      out[n++] = *c;
    }
    n += gtavi_str_copy(out + n, cap - n, " \xc2\xb7 ");
  }
  gtavi_str_copy(out + n, cap - n, last);
}
// "gameplay > gestures > amb > male": the path read like the menu's own breadcrumbs (the raw '@'
// name is on the card).
static void areg_human(char* out, int cap, const char* name) {
  int n = 0;
  for (const char* c = name; *c && n < cap - 1; ++c) {
    if (*c == '@') {
      n += gtavi_str_copy(out + n, cap - n, " > ");
    } else {
      out[n++] = *c;
    }
  }
  out[n < cap ? n : cap - 1] = 0;
}
// "Dictionary 1a2b3c4d": a name the game does not give, by its hash. `tr` translates the prefix.
static void areg_hash_label(char* out, int cap, const char* prefix, int tr, uint32_t v) {
  gtavi_writer w;
  gtavi_writer_init(&w, out, cap);
  if (tr) {
    gtavi_put_tr(&w, prefix);
  } else {
    gtavi_put(&w, prefix);
  }
  gtavi_put_hex(&w, v, 8, 0);
}

static void areg_scan(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_anim_reg_refresh(user);
}
static void areg_scan_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_anim_reg_info info;
  gtavi_anim_reg_info_get(user, &info);
  if (info.state == GTAVI_AR_SCANNING) {
    out->status = GTAVI_STATUS_LOADING;
    out->progress = info.slots ? (int32_t)((uint64_t)info.scanned * 1000u / info.slots) : -1;
    out->text = "Reading the game's animation list";
  } else if (info.state == GTAVI_AR_FAILED) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = info.fail == GTAVI_AR_F_NOT_READY ? "The game's animation list is not ready yet"
                                                  : "The animation list could not be read";
  }
}
static int areg_count_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  gtavi_anim_reg_info info;
  gtavi_anim_reg_info_get(user, &info);
  if (!info.generation) {
    buf[0] = 0;
    return 0;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  const gtavi_arg a[1] = {GTAVI_ARG_INT((int32_t)info.listed)};
  gtavi_put_fmt(&w, "{0} listed", a, 1);
  return w.len;
}
static char s_areg_summary[160];
static const char* areg_summary_desc(const gtavi_menu_item* it, void* user) {
  (void)it;
  gtavi_anim_reg_info info;
  gtavi_anim_reg_info_get(user, &info);
  if (!info.generation) {
    return 0;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, s_areg_summary, (int)sizeof(s_areg_summary));
  const gtavi_arg a[2] = {GTAVI_ARG_INT((int32_t)info.resident),
                          GTAVI_ARG_INT((int32_t)info.registered)};
  gtavi_put_fmt(&w,
                "{0} in memory of {1} the game knows, in a fixed order: a new scan keeps their "
                "places.",
                a, 2);
  if (info.dropped) {
    const gtavi_arg b[1] = {GTAVI_ARG_INT((int32_t)info.dropped)};
    gtavi_put_fmt(&w, " Not listed: {0} (the list holds 1,024).", b, 1);
  }
  return s_areg_summary;
}

// One dictionary row's text into ring slot k: label, description, note. 1 when it may not suit
// people (areg_propish).
static int areg_fill(void* user, uint32_t gen, int32_t i, const gtavi_anim_reg_dict* d,
                     unsigned k) {
  if (!d->name && d->status != GTAVI_AR_E_REFUSED && d->status != GTAVI_AR_E_TIMEOUT) {
    gtavi_anim_reg_name(user, gen, i);  // rows on screen ask for their names (a few a tick)
  }
  const int prop = areg_propish(d->name);
  if (d->name) {
    areg_short(s_areg_label[k], GTAVI_SCENE_LABEL, d->name);
    areg_human(s_areg_desc[k], (int)sizeof(s_areg_desc[k]), d->name);
  } else {
    areg_hash_label(s_areg_label[k], GTAVI_SCENE_LABEL, "Dictionary ", 1, d->hash);
    gtavi_str_copy(s_areg_desc[k], (int)sizeof(s_areg_desc[k]),
                   d->status == GTAVI_AR_E_REFUSED   ? "Its name could not be verified, so it "
                                                       "shows by its hash."
                   : d->status == GTAVI_AR_E_TIMEOUT ? "It did not load in time to read its name."
                                                     : "Reading its name.");
  }
  gtavi_writer w;
  gtavi_writer_init(&w, s_areg_value[k], (int)sizeof(s_areg_value[k]));
  if (prop) {
    gtavi_put_tr(&w, "Prop? ");
  }
  if (d->clips >= 0) {
    const gtavi_arg a[1] = {GTAVI_ARG_INT(d->clips)};
    gtavi_put_fmt(&w, d->clips == 1 ? "{0} clip" : "{0} clips", a, 1);
  }
  return prop;
}
// A dictionary's card: the short name, its clip count, whether its name is verified, the prop
// warning, and the game's raw '@' name in the body (less prominent than the description).
static int areg_dict_card(const gtavi_menu_item* it, gtavi_detail* out, void* user) {
  const uint32_t hash = it->id == AREG_LAST_ID ? s_areg_last_hash : it->id;
  const int32_t i = areg_find(user, hash);
  gtavi_anim_reg_dict d;
  if (i < 0 || !gtavi_anim_reg_dict_get(user, areg_gen(user), i, &d)) {
    return 0;
  }
  gtavi_detail_text(out, 0, "Animation dictionary", 0);
  char v[GTAVI_DETAIL_VALUE];
  if (d.clips >= 0) {
    gtavi_writer w;
    gtavi_writer_init(&w, v, (int)sizeof(v));
    gtavi_put_int(&w, d.clips);
    gtavi_detail_field_add(out, "Clips", v);
  }
  gtavi_detail_word_add(out, "Name", d.name ? "Verified" : "By hash");
  if (areg_propish(d.name)) {
    gtavi_detail_word_add(out, "Suits", "May not suit people");
  }
  char body[GTAVI_DETAIL_BODY];
  char hex[12];
  if (!d.name) {
    gtavi_writer h;
    gtavi_writer_init(&h, hex, (int)sizeof(hex));
    gtavi_put_hex(&h, d.hash, 8, 0);
  }
  const gtavi_arg a = gtavi_arg_raw(d.name ? d.name : hex, GTAVI_RAW_DISPLAY_NAME);
  gtavi_writer w;
  gtavi_writer_init(&w, body, (int)sizeof(body));
  gtavi_put_fmt(&w, "Game name: {0}", &a, 1);
  gtavi_detail_text(out, 0, 0, body);
  return 1;
}

// --- The clips page (one dictionary, followed by hash across snapshots).
// Re-find the open dictionary after a new snapshot: it keeps its clips page if still in memory.
static int areg_clips_sync(void* user) {
  if (!s_areg_open_hash) {
    return 0;
  }
  const uint32_t gen = areg_gen(user);
  if (gen != s_areg_open_gen) {
    s_areg_open_gen = gen;
    s_areg_open = areg_find(user, s_areg_open_hash);
    if (s_areg_open >= 0) {
      gtavi_anim_reg_open(user, gen, s_areg_open);
    }
  }
  return s_areg_open >= 0;
}
static const char* areg_gone_reason(void) {
  return "No longer in memory. It may come back after you move around; scan again";
}
static int areg_open_propish(void* user) {
  gtavi_anim_reg_dict d;
  return s_areg_open >= 0 && gtavi_anim_reg_dict_get(user, s_areg_open_gen, s_areg_open, &d) &&
         areg_propish(d.name);
}
// Play On (the Performances stepper, one shared choice) while anyone is with you.
static int areg_play_on_shown(void) {
  return s_perf_head.option_count > 1;
}
static int32_t areg_clip_base(void* user) {
  // Loop, Play On while anyone is with you, then the warning when it may not suit people
  return 1 + areg_play_on_shown() + areg_open_propish(user);
}
static void areg_clips_open(const gtavi_menu_item* from, void* user) {
  s_areg_open_hash = !from ? 0 : from->id == AREG_LAST_ID ? s_areg_last_hash : from->id;
  perf_opened_from(0, user);  // Play On: you, and whoever is with you now
  s_areg_open_gen = 0;  // areg_clips_sync finds it in the current snapshot and lists its clips
  s_areg_open = -1;
  if (areg_clips_sync(user)) {
    s_areg_last_hash = s_areg_open_hash;
    gtavi_str_copy(s_areg_last_label, GTAVI_SCENE_LABEL, from->label);
  }
}
static int32_t areg_clip_count(void* user) {
  if (!areg_clips_sync(user)) {
    return 2;  // Loop, then "No longer in memory"
  }
  const int n =
      gtavi_anim_reg_clips(user, s_areg_open_gen, s_areg_open, s_areg_clips, (int)GTAVI_AR_CLIPS);
  return areg_clip_base(user) + (n < 0 ? 1 : n);  // the clips (or one "Reading" line)
}
// The worker's attempt, running or answered (a refusal too), is this page's: clip c of the open
// dictionary on Play On's person. All Animations and Performances are other attempts.
static int areg_mine(int32_t c, void* user) {
  return c >= 0 && c < (int32_t)GTAVI_AR_CLIPS &&
         gtavi_anim_attempt_is(user, GTAVI_ANIM_ENTRY_REGISTRY, s_perf_target, s_areg_open_hash,
                               s_areg_clips[c].hash);
}
static void areg_clip_play(int row, int32_t v, void* user) {
  (void)v;
  if (!areg_clips_sync(user)) {
    return;
  }
  const int32_t c = row - areg_clip_base(user);
  if (c < 0) {
    return;
  }
  if (gtavi_anim_current(user) != -1 && areg_mine(c, user)) {
    gtavi_anim_stop(user);  // Cross again: stop it
  } else {
    (void)gtavi_anim_reg_play_on(user, s_perf_target, s_areg_open_gen, s_areg_open, c, s_areg_loop);
  }
}
static void areg_clip_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  if (areg_mine((int32_t)(it->id - AREG_CLIP_ID), user)) {
    gtavi_anim_op(user, out);
  }
}
static const char* areg_clip_reason(const gtavi_menu_item* it, void* user) {
  if (!areg_clips_sync(user)) {
    return areg_gone_reason();
  }
  if (gtavi_anim_current(user) != -1) {  // only the running clip's own row stays open, to stop it
    return areg_mine((int32_t)(it->id - AREG_CLIP_ID), user)
               ? 0
               : "Another animation is playing. Stop it first";
  }
  return gtavi_anim_unavailable_on(user, s_perf_target);
}
static const gtavi_menu_item k_areg_stale = {.kind = GTAVI_ITEM_INFO,
                                             .label = "No longer in memory",
                                             .flags = GTAVI_ITEM_SELECTABLE,
                                             .id = AREG_CLIP_ID + 0x3fb,
                                             .desc =
                                                 "A new scan no longer finds this dictionary. "
                                                 "It may come back after you move around."};
static const gtavi_menu_item k_areg_prop = {.kind = GTAVI_ITEM_INFO,
                                            .label = "May not suit people",
                                            .flags = GTAVI_ITEM_SELECTABLE,
                                            .id = AREG_CLIP_ID + 0x3f9,
                                            .desc =
                                                "Its name suggests an object's animation. On "
                                                "your character it can hold a T-pose until it "
                                                "ends (Cross stops it)."};
static const gtavi_menu_item k_areg_reading = {.kind = GTAVI_ITEM_INFO,
                                               .label = "Reading the clips",
                                               .flags = GTAVI_ITEM_SELECTABLE,
                                               .id = AREG_CLIP_ID + 0x3ff,
                                               .desc =
                                                   "The dictionary is loaded for a moment to "
                                                   "list its clips."};
// Each row kind has its own ring, initialised statically; a row sets only its changing fields (a
// struct literal or copy at run time would need memset or memcpy, which the blob does not link).
#define AREG_CLIP_ROW                                                                    \
  {GTAVI_ACTION_F("", areg_clip_play), .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM, \
   .verb = "Play", .reason = areg_clip_reason, .op = areg_clip_op}
static gtavi_menu_item s_areg_clip_ring[4] = {AREG_CLIP_ROW, AREG_CLIP_ROW, AREG_CLIP_ROW,
                                              AREG_CLIP_ROW};
static const gtavi_menu_item k_areg_loop = {
    GTAVI_TOGGLE_F("Loop", &s_areg_loop, 0), .id = AREG_CLIP_ID + 0x3fe, .flags = GTAVI_ITEM_NO_PIN,
    .holds = GTAVI_HOLDS_OPTION,
    .desc = "On: the next clip loops until you stop it. Off: it plays once."};
static const gtavi_menu_item* areg_clip_row(int32_t r, void* user) {
  if (r == 0) {
    return &k_areg_loop;
  }
  if (!areg_clips_sync(user)) {
    return &k_areg_stale;
  }
  const int32_t base = areg_clip_base(user);
  if (r == 1 && areg_play_on_shown()) {
    return &s_perf_head;
  }
  if (r < base) {
    return &k_areg_prop;
  }
  const unsigned k = s_areg_next++ & 3u;
  gtavi_menu_item* it = &s_areg_clip_ring[k];
  const int n =
      gtavi_anim_reg_clips(user, s_areg_open_gen, s_areg_open, s_areg_clips, (int)GTAVI_AR_CLIPS);
  const int32_t c = r - base;
  if (n < 0 || c >= n) {
    return &k_areg_reading;
  }
  const gtavi_anim_reg_clip* cl = &s_areg_clips[c];
  if (cl->name) {
    gtavi_str_copy(s_areg_label[k], GTAVI_SCENE_LABEL, cl->name);
  } else {
    areg_hash_label(s_areg_label[k], GTAVI_SCENE_LABEL, "Clip ", 0, cl->hash);
  }
  const int prop = areg_starts(cl->name ? cl->name : "", "prop_");
  gtavi_writer w;
  gtavi_writer_init(&w, s_areg_value[k], (int)sizeof(s_areg_value[k]));
  if (prop) {
    gtavi_put_tr(&w, "Prop? ");
  }
  if (cl->seconds > 0.0f) {
    perf_seconds(&w, (int32_t)(cl->seconds * 1000.0f));
  }
  it->label = s_areg_label[k];
  it->id = AREG_CLIP_ID + (uint32_t)c;
  it->note = s_areg_value[k];
  it->desc = prop ? k_areg_prop.desc
             : s_perf_target
                 ? "Plays this clip on the person chosen in Play On. Cross again stops it."
                 : "Plays this clip on your character. Cross again stops it.";
  return it;
}
static gtavi_menu_page g_areg_clips_page = {.title = "Clips",
                                            .crumb = "Clips",
                                            .id = 0x3710,
                                            .on_open = areg_clips_open,
                                            .count = areg_clip_count,
                                            .row = areg_clip_row};

// --- The dictionaries page: Scan, the summary, the last dictionary opened, then the listing in
// hash order. Dictionary rows carry their hash as the row id (stable across snapshots).
static void areg_open(const gtavi_menu_item* from, void* user) {
  (void)from;
  gtavi_anim_reg_info info;
  gtavi_anim_reg_info_get(user, &info);
  if (info.state == GTAVI_AR_IDLE && !info.generation && !gtavi_anim_reg_unavailable(user)) {
    gtavi_anim_reg_refresh(user);  // the first visit reads the list at once
  }
}
static int32_t areg_head(void) {
  return s_areg_last_hash ? 3 : 2;
}
static int32_t areg_count(void* user) {
  areg_sync_order(user);
  return areg_head() + s_areg_order_n;
}
static const gtavi_menu_item k_areg_scan = {
    GTAVI_ACTION_F("Scan Memory", areg_scan),
    .id = AREG_CLIP_ID + 0x3fd,
    .verb = "Scan",
    .flags = GTAVI_ITEM_NO_PIN,
    .unavailable = gtavi_anim_reg_unavailable,
    .op = areg_scan_op,
    .desc =
        "Reads which animations the game has in memory now. It changes with what is around "
        "you."};
static const gtavi_menu_item k_areg_summary = {
    GTAVI_INFO_F("In Memory", 0, areg_count_text), .id = AREG_CLIP_ID + 0x3fc,
    .flags = GTAVI_ITEM_SELECTABLE, .describe = areg_summary_desc,
    .desc = "Scan to list the animations in memory."};
static const gtavi_menu_item k_areg_gone = {GTAVI_SECTION_F("")};
static const char* areg_last_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return areg_find(user, s_areg_last_hash) < 0 ? areg_gone_reason() : 0;
}
static gtavi_menu_item s_areg_last = {GTAVI_SUBMENU_F(s_areg_last_label, &g_areg_clips_page),
                                      .id = AREG_LAST_ID,
                                      .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM,
                                      .reason = areg_last_reason, .detail = areg_dict_card};
#define AREG_DICT_ROW                                                                         \
  {GTAVI_SUBMENU_F("", &g_areg_clips_page), .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM, \
   .detail = areg_dict_card}
static gtavi_menu_item s_areg_dict_ring[4] = {AREG_DICT_ROW, AREG_DICT_ROW, AREG_DICT_ROW,
                                              AREG_DICT_ROW};
static const gtavi_menu_item* areg_row(int32_t r, void* user) {
  if (r == 0) {
    return &k_areg_scan;
  }
  if (r == 1) {
    return &k_areg_summary;
  }
  const uint32_t gen = areg_gen(user);
  gtavi_anim_reg_dict dict;
  if (r == 2 && s_areg_last_hash) {
    // The last dictionary opened, found again by hash: the rows above it never move it out of
    // reach.
    const int32_t i = areg_find(user, s_areg_last_hash);
    s_areg_last.note = "Last opened";
    s_areg_last.desc = "The dictionary you opened last, wherever it is in the list now.";
    if (i >= 0 && gtavi_anim_reg_dict_get(user, gen, i, &dict)) {
      const unsigned k = s_areg_next++ & 3u;
      areg_fill(user, gen, i, &dict, k);
      gtavi_str_copy(s_areg_last_label, GTAVI_SCENE_LABEL, s_areg_label[k]);
      s_areg_last.desc = s_areg_desc[k];
    }
    return &s_areg_last;
  }
  areg_sync_order(user);
  const int32_t at = r - areg_head();
  if (at < 0 || at >= s_areg_order_n) {
    return &k_areg_gone;
  }
  const int32_t i = s_areg_order[at];
  if (!gtavi_anim_reg_dict_get(user, gen, i, &dict)) {
    return &k_areg_gone;
  }
  const unsigned k = s_areg_next++ & 3u;
  gtavi_menu_item* it = &s_areg_dict_ring[k];
  areg_fill(user, gen, i, &dict, k);
  it->label = s_areg_label[k];
  it->id = dict.hash;
  it->note = s_areg_value[k];
  it->desc = s_areg_desc[k];
  return it;
}
GTAVI_SHARED const gtavi_menu_page g_areg_page = {.title = "Animations in Memory",
                                                  .crumb = "In Memory",
                                                  .id = 0x3700,
                                                  .on_open = areg_open,
                                                  .count = areg_count,
                                                  .row = areg_row};

// Performances > All Animations: every animation dictionary the game references. The list comes
// from the daemon by path group ("ambient > scenarios") and can be searched by path. Opening one
// reads its clips (a few ticks); Cross plays a clip on the target; Loop chooses once or until
// stopped. Unnamed dictionaries read "Dictionary 1a2b3c4d".
//
// Animations for props and creatures are in the list too, and put a person in a T-pose. The worker
// cannot tell them apart, so the menu warns about a group or name that looks like one.
#define ALLA_CLIP_ID GTAVI_ID_RANGE(0x00b50000u, 0x00b5ffffu, "a clip of All Animations")
static uint32_t s_alla_target;  // 0 = you, else an actor id
static uint32_t s_alla_hash;    // the open dictionary
static int s_alla_prop;
static char s_alla_desc[GTAVI_DCAT_NAME + 96];
static void alla_opened_from(const gtavi_menu_item* from, void* user) {
  (void)user;
  s_alla_target = (from && from->id > PEOPLE_ALLA_ID && from->id < PEOPLE_ALLA_ID + 0x10000u)
                      ? from->id - PEOPLE_ALLA_ID
                      : 0;
}
static const char* alla_group_name(uint32_t g) {
  const gtavi_dcat_entry* ge =
      gtavi_browser_group_at(g);  // the group index is its place in the group list
  return ge ? ge->name : "";
}
static int alla_propish(const gtavi_dcat_entry* e) {
  return areg_propish(e->name) || areg_has(e->name, "prop") || areg_has(e->name, "creature") ||
         areg_has(alla_group_name(e->group), "creature");
}
// A dictionary that the catalog lists but this game does not register (most of the unnamed ones) is
// dimmed and locked with "Not in this game". gtavi_anim_dict_registered does a few guarded reads
// and requests nothing. Definite answers for the visible rows are kept by hash, so a frame never
// repeats them. "Unknown" (the lookup did not finish, not bound, unloading) is never kept and never
// locks a row. The kept answers belong to one registry context (gtavi_anim_dict_context: the
// registrar, the player ped and model, unloading); another context empties them.
#define ALLA_REG_CACHE 32
static uint32_t s_alla_reg_hash[ALLA_REG_CACHE];
static int8_t s_alla_reg_val[ALLA_REG_CACHE];
static unsigned s_alla_reg_next;
static uint32_t s_alla_reg_ctx;
static int alla_registered(void* user, uint32_t hash) {
  const uint32_t ctx = gtavi_anim_dict_context(user);
  if (ctx != s_alla_reg_ctx) {
    for (unsigned k = 0; k < ALLA_REG_CACHE; ++k) {
      s_alla_reg_hash[k] = 0;
    }
    s_alla_reg_ctx = ctx;
  }
  for (unsigned k = 0; k < ALLA_REG_CACHE; ++k) {
    if (s_alla_reg_hash[k] == hash && hash) {
      return s_alla_reg_val[k];
    }
  }
  const int r = gtavi_anim_dict_registered(user, hash);
  if (r < 0 || !ctx) {
    return r;  // unknown, or no context to hold it: asked again later, never cached
  }
  const unsigned k = s_alla_reg_next++ % ALLA_REG_CACHE;
  s_alla_reg_hash[k] = hash;
  s_alla_reg_val[k] = (int8_t)r;
  return r;
}
static const char* alla_unavailable(const gtavi_dcat_entry* e, void* user) {
  return alla_registered(user, (uint32_t)e->id) == 0
             ? "Not in this game: the catalog lists it, but the game does not register it"
             : 0;
}
static void alla_label(const gtavi_dcat_entry* e, char* out, int cap) {
  if (!e->name[0]) {
    areg_hash_label(out, cap, "Dictionary ", 1, (uint32_t)e->id);
    return;
  }
  areg_short(out, cap, e->name);
}
static const char* alla_describe(const gtavi_dcat_entry* e, void* user) {
  (void)user;
  char* const end = s_alla_desc + sizeof(s_alla_desc) - 1;
  char* o = s_alla_desc;
  if (alla_propish(e)) {
    o += gtavi_tr_copy(o, (int)(end - o + 1), "May not suit people (a prop or creature rig). ");
  }
  if (!e->name[0]) {
    gtavi_tr_copy(o, (int)(end - o + 1),
                  "The menu does not know its name. Cross lists its clips.");
    return s_alla_desc;
  }
  char path[GTAVI_DCAT_NAME + 48];
  int n = gtavi_str_copy(path, (int)sizeof(path), alla_group_name(e->group));
  n += gtavi_str_copy(path + n, (int)sizeof(path) - n, "@");
  gtavi_str_copy(path + n, (int)sizeof(path) - n, e->name);
  areg_human(o, (int)(end - o + 1), path);
  return s_alla_desc;
}
static int32_t alla_base(void) {
  return 1 + (s_alla_prop ? 1 : 0);  // Loop, then the warning
}
static void alla_clips_open(const gtavi_menu_item* from, void* user) {
  // The row's id is the dictionary hash (stable). The entry behind its ring row lives in a page
  // cache that a later page can reuse: it is believed only while it still has that id.
  s_alla_hash = from ? from->id : 0;
  const gtavi_dcat_entry* e = from ? gtavi_browser_entry_of(from) : 0;
  if (e && (uint32_t)(e->id ^ (e->id >> 32)) != s_alla_hash) {
    e = 0;
  }
  s_alla_prop = e ? alla_propish(e) : areg_propish(gtavi_anim_dict_name(user, s_alla_hash));
  if (s_alla_hash) {
    gtavi_anim_dict_open(user, s_alla_hash);
  }
}
static int alla_clips(void* user) {
  return gtavi_anim_dict_clips(user, s_alla_hash, s_areg_clips, (int)GTAVI_AR_CLIPS);
}
static int32_t alla_clip_count(void* user) {
  const int n = alla_clips(user);
  return alla_base() + (n > 0 ? n : 1);  // the clips, or one "Reading" / "could not" / "none" line
}
// The clip the worker plays, or played last, from this page: dictionary, clip and person, read
// from the worker (a Performance or a Memory clip never matches).
static int alla_mine(int32_t c, void* user) {
  return gtavi_anim_dict_is(user, s_alla_target, s_alla_hash, c);
}
static void alla_play(int row, int32_t v, void* user) {
  (void)v;
  const int32_t c = row - alla_base();
  if (c < 0 || alla_clips(user) <= c) {
    return;
  }
  if (gtavi_anim_current(user) != -1 && alla_mine(c, user)) {
    gtavi_anim_stop(user);  // Cross again: stop it
  } else {
    (void)gtavi_anim_dict_play_on(user, s_alla_target, s_alla_hash, c, s_areg_loop);
  }
}
static const char* alla_reason(const gtavi_menu_item* it, void* user) {
  if (gtavi_anim_current(user) != -1) {
    return alla_mine((int32_t)(it->id - ALLA_CLIP_ID), user)
               ? 0
               : "Another animation is playing. Stop it first";
  }
  return gtavi_anim_unavailable_on(user, s_alla_target);
}
static void alla_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  if (alla_mine((int32_t)(it->id - ALLA_CLIP_ID), user)) {
    gtavi_anim_op(user, out);
  }
}
static gtavi_menu_item s_alla_failed = {.kind = GTAVI_ITEM_INFO,
                                        .label = "Could not be read",
                                        .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
                                        .id = ALLA_CLIP_ID + 0xfffeu,
                                        .desc =
                                            "The game did not load this dictionary in "
                                            "time, or its record did not verify."};
// A failure worth trying again (the registry could not be read, or the load timed out): Cross
// opens the same dictionary (s_alla_hash) again.
static void alla_retry(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  if (s_alla_hash) {
    gtavi_anim_dict_open(user, s_alla_hash);
  }
}
static gtavi_menu_item s_alla_retry = {GTAVI_ACTION_F("Could not check the game", alla_retry),
                                       .flags = GTAVI_ITEM_NO_PIN, .verb = "Retry",
                                       .id = ALLA_CLIP_ID + 0xfffcu};
static const gtavi_menu_item k_alla_none = {.kind = GTAVI_ITEM_INFO,
                                            .label = "No clips",
                                            .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
                                            .id = ALLA_CLIP_ID + 0xfffdu,
                                            .desc = "This dictionary holds no clips."};
#define ALLA_CLIP_ROW                                                               \
  {GTAVI_ACTION_F("", alla_play), .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM, \
   .verb = "Play", .reason = alla_reason, .op = alla_op}
static gtavi_menu_item s_alla_ring[4] = {ALLA_CLIP_ROW, ALLA_CLIP_ROW, ALLA_CLIP_ROW,
                                         ALLA_CLIP_ROW};
static char s_alla_label[4][GTAVI_SCENE_LABEL];
static char s_alla_note[4][16];
static unsigned s_alla_next;
static const gtavi_menu_item* alla_clip_row(int32_t r, void* user) {
  if (r == 0) {
    return &k_areg_loop;
  }
  if (r < alla_base()) {
    return &k_areg_prop;
  }
  const int n = alla_clips(user);
  if (n == -1) {
    return &k_areg_reading;
  }
  if (n < 0) {
    // Why (many unnamed entries fail). Only a registrar read through says "Not registered"; a
    // lookup that did not finish or a load that timed out can be retried.
    const uint32_t why = gtavi_anim_dict_fail(user, s_alla_hash);
    if (why == GTAVI_AR_FOCUS_F_STOPPED) {
      s_alla_retry.label = "Stopped";
      s_alla_retry.desc = 0;
      return &s_alla_retry;
    }
    if (why == GTAVI_AR_FOCUS_F_LOOKUP || why == GTAVI_AR_FOCUS_F_TIMEOUT) {
      s_alla_retry.label =
          why == GTAVI_AR_FOCUS_F_LOOKUP ? "Could not check the game" : "Did not load in time";
      s_alla_retry.desc = why == GTAVI_AR_FOCUS_F_LOOKUP
                              ? "The game's registry could not be read just now. Cross tries again."
                              : "The game did not load it in time. Cross tries again.";
      return &s_alla_retry;
    }
    s_alla_failed.label =
        why == GTAVI_AR_FOCUS_F_ABSENT ? "Not registered in this game" : "Could not be read";
    s_alla_failed.desc =
        why == GTAVI_AR_FOCUS_F_ABSENT
            ? "The catalog lists it, but the game's own registry does not have it now."
            : "Its record did not verify, so its clips are not read.";
    return &s_alla_failed;
  }
  if (n == 0) {
    return &k_alla_none;
  }
  const int32_t c = r - alla_base();
  if (c >= n) {
    return &k_alla_none;
  }
  const unsigned k = s_alla_next++ & 3u;
  gtavi_menu_item* it = &s_alla_ring[k];
  const gtavi_anim_reg_clip* cl = &s_areg_clips[c];
  if (cl->name) {
    gtavi_str_copy(s_alla_label[k], GTAVI_SCENE_LABEL, cl->name);
  } else {
    areg_hash_label(s_alla_label[k], GTAVI_SCENE_LABEL, "Clip ", 0, cl->hash);
  }
  gtavi_writer w;
  gtavi_writer_init(&w, s_alla_note[k], (int)sizeof(s_alla_note[k]));
  if (cl->seconds > 0.0f) {
    perf_seconds(&w, (int32_t)(cl->seconds * 1000.0f));
  }
  it->label = s_alla_label[k];
  it->note = s_alla_note[k];
  it->id = ALLA_CLIP_ID + (uint32_t)c;
  it->desc = s_alla_target ? "Plays this clip on them. Cross again stops it."
                           : "Plays this clip on you. Cross again stops it.";
  return it;
}
static gtavi_menu_page g_alla_clips_page = {.title = "Clips",
                                            .crumb = "Clips",
                                            .id = 0x3833,
                                            .on_open = alla_clips_open,
                                            .count = alla_clip_count,
                                            .row = alla_clip_row};
GTAVI_SHARED const gtavi_dcat_view k_anim_view = {.catalog = GTAVI_DCAT_ANIMS,
                                                  .page_id = 0x3830,
                                                  .title = "All Animations",
                                                  .unavailable = alla_unavailable,
                                                  .label = alla_label,
                                                  .describe = alla_describe,
                                                  .child = &g_alla_clips_page,
                                                  .opened_from = alla_opened_from,
                                                  .no_game_name = 1};
