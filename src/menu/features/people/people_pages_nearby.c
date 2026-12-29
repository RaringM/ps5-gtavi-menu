// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "menu/features/people/people_pages_nearby.h"
#include "menu/core/worker_access.h"
#include "menu/features/menu_pages.h"
#include "menu/features/people/people_pages.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/teleport/teleport_pages_places.h"
#include "menu/ui/menu_format.h"
#include "menu/ui/menu_scene.h"
#include "menu/ui/menu_slots.h"

// --- People > Nearby People: the people within GTAVI_NP_RADIUS_M (a read-only scan). ---
// Nearest first when the page opens, then in a STABLE order for the visit: a person keeps their row
// and number while listed, newcomers join at the end, and someone who left keeps a locked "Gone"
// row until the page is opened again. So the row under the selection never turns into somebody
// else.
//
// Row 0 chooses People (at each visit) or Animals, and the rows below list only that kind. Names
// are the catalog's, else a kind and a number within it ("Pedestrian 3", "Animal 1").
//
// Each person opens a page bound to their scan id; the worker checks handle, CPed* and model again
// on every action. It offers Recruit and, in diagnostic builds, Play As This Person. Ids: list rows
// NP_ROW_ID | (id & 0x0fffffff) (the full id is in `data`), page 0x3850, rows 0x0b50..0x0b56.
#define NP_ROW_ID GTAVI_ID_RANGE(0x70000000u, 0x7fffffffu, "a nearby person")
#define NP_ORDER_MAX 16
#define NP_RING 4
static uint32_t s_np_order[NP_ORDER_MAX];  // ids in display order for this visit
static gtavi_person_ref s_np_order_ref[NP_ORDER_MAX];
static uint8_t s_np_animal[NP_ORDER_MAX];  // the kind seen when first listed (for the name)
static uint64_t s_np_model[NP_ORDER_MAX];  // the model seen when first listed (its catalog name)
static int32_t s_np_order_n;
static uint32_t s_np_id;     // the person whose page is open
static gtavi_person_ref s_np_ref;
static gtavi_person_ref s_people_req_ref;
static int32_t s_np_number;  // their visit number (1-based), 0 = not from this visit
static uint8_t s_np_is_animal;
static char s_np_title[PEOPLE_NAME_CAP];
static gtavi_menu_item s_np_ring[NP_RING];
static gtavi_person_ref s_np_ring_ref[NP_RING];
static char s_np_ring_label[NP_RING][PEOPLE_NAME_CAP];
static char s_np_ring_note[NP_RING][GTAVI_SCENE_VALUE];
static unsigned s_np_next;
static int32_t g_np_show;   // 0 = People, 1 = Animals (row 0, 0x0b5d)
static int32_t g_atk_pick;  // the person page's Attack: who attacks (-1 = pick on first fill)
static char s_np_show_text[2][20];
static const char* const s_np_show_opts[2] = {s_np_show_text[0], s_np_show_text[1]};

static int np_ref_same(const gtavi_person_ref* a, const gtavi_person_ref* b) {
  return a && b && a->id && a->id == b->id && a->h[0] == b->h[0] && a->h[1] == b->h[1] &&
         a->ptr == b->ptr && a->model == b->model;
}

// The visit entries of the shown kind: `nth` (0-based) to its visit index, or -1.
static int32_t np_shown_at(int32_t nth) {
  for (int32_t k = 0; k < s_np_order_n; ++k) {
    if (s_np_animal[k] == (uint8_t)g_np_show && nth-- == 0) {
      return k;
    }
  }
  return -1;
}
static int32_t np_kind_count(int animal) {
  int32_t c = 0;
  for (int32_t k = 0; k < s_np_order_n; ++k) {
    c += s_np_animal[k] == (uint8_t)animal;
  }
  return c;
}
// Visit entry k's number within its kind (1-based): "Animal 1" is the first animal of the visit.
static int32_t np_kind_number(int32_t k) {
  int32_t c = 0;
  for (int32_t j = 0; j <= k; ++j) {
    c += s_np_animal[j] == s_np_animal[k];
  }
  return c;
}

static void np_name(char* out, int cap, int animal, int32_t number) {
  gtavi_writer w;
  gtavi_writer_init(&w, out, cap);
  gtavi_put_tr(&w, animal ? "Animal " : "Pedestrian ");
  gtavi_put_int(&w, number);
}
// The person's state in words: the most telling flag first. "Story" only when a script owns them.
// The game's own mission test is also true for people it merely keeps for a while, so those read
// "Held by the game"; the menu leaves both alone.
static const char* np_state_text(uint32_t f) {
  return (f & GTAVI_NP_F_DEAD)      ? "Dead"
         : (f & GTAVI_NP_F_ACTOR)   ? "With you"
         : (f & GTAVI_NP_F_STORY)   ? "Story"
         : (f & GTAVI_NP_F_SCRIPT)  ? "Held by the game"
         : (f & GTAVI_NP_F_VEHICLE) ? "In a vehicle"
                                    : "On foot";
}
GTAVI_SHARED void np_distance(char* out, float metres, void* user) {
  gtavi_writer w;
  gtavi_writer_init(&w, out, 12);
  gtavi_put_distance(&w, metres, gtavi_units_imperial(user));
}
// "6 m" for someone ordinary; "Dead, 4 m" / "Story, 12 m" / "In a vehicle, 9 m" otherwise. A
// distance the worker could not read (-1) is left out, never shown as 0.
static void np_note(char* out, int cap, const gtavi_np_info* p, void* user) {
  const int known = p->distance >= 0.0f;
  int n = 0;
  if (!known ||
      (p->flags & (GTAVI_NP_F_DEAD | GTAVI_NP_F_ACTOR | GTAVI_NP_F_SCRIPT | GTAVI_NP_F_VEHICLE))) {
    n = gtavi_tr_copy(out, cap, np_state_text(p->flags));
  }
  if (known) {
    char d[12];
    np_distance(d, p->distance, user);
    n += n ? gtavi_str_copy(out + n, cap - n, ", ") : 0;
    gtavi_str_copy(out + n, cap - n, d);
  }
}
// Fold the current scan into the visit's order (ids already shown keep their place).
static int np_sync(void* user, gtavi_np_info* list, int* listed) {
  const int n = gtavi_nearby_people(user, list, (int)GTAVI_NP_MAX);
  *listed = n;
  for (int i = 0; i < n && s_np_order_n < NP_ORDER_MAX; ++i) {
    int known = 0;
    for (int32_t k = 0; k < s_np_order_n && !known; ++k) {
      known = s_np_order[k] == list[i].id;
    }
    if (!known) {
      s_np_animal[s_np_order_n] = !(list[i].flags & GTAVI_NP_F_HUMAN);
      s_np_model[s_np_order_n] = list[i].model;
      s_np_order_ref[s_np_order_n] = (gtavi_person_ref){0};
      (void)gtavi_person_ref_from_nearby(user, list[i].id, &s_np_order_ref[s_np_order_n]);
      s_np_order[s_np_order_n++] = list[i].id;
    }
  }
  return n;
}
// Visit entry i's name: the catalog's, numbered from its second appearance in the visit; else
// "Pedestrian 3" / "Animal 1". `ask` = the row is shown (an unknown model is asked for).
static void np_label(char* out, int cap, int32_t i, int ask) {
  const char* name = ask ? gtavi_ped_name(s_np_model[i]) : gtavi_ped_name_peek(s_np_model[i]);
  if (!name) {
    np_name(out, cap, s_np_animal[i], np_kind_number(i));
    return;
  }
  int nth = 1;
  for (int32_t j = 0; j < i; ++j) {
    const char* o = gtavi_ped_name_peek(s_np_model[j]);
    nth += o && gtavi_name_same(o, name);
  }
  gtavi_name_label(out, cap, name, nth);
}
static void np_open(const gtavi_menu_item* from, void* user) {
  (void)from;
  gtavi_names_retry();
  s_np_order_n = 0;  // a new visit: nearest first again, people shown
  g_np_show = 0;
  gtavi_np_info list[GTAVI_NP_MAX];
  int listed;
  np_sync(user, list, &listed);
}
static const gtavi_menu_item k_np_looking = {
    .kind = GTAVI_ITEM_INFO,
    .label = "Looking around",
    .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
    .id = 0x0b56,
    .desc = "Reading who is around you. The list appears in a moment."};
static const char* np_why(void* user);
static const gtavi_menu_item k_np_why = {.kind = GTAVI_ITEM_INFO,
                                         .label = "Nearby People",
                                         .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
                                         .id = 0x0b55,
                                         .unavailable = np_why,
                                         .desc = "People nearby cannot be read in this build."};
static const gtavi_menu_item k_np_nobody = {
    .kind = GTAVI_ITEM_INFO,
    .label = "No people listed",
    .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
    .id = 0x0b54,
    .desc =
        "The list has no person. It takes in the 12 nearest people and animals within 40 m and "
        "updates as people come close. Open it again for a fresh list."};
static const gtavi_menu_item k_np_no_animals = {
    .kind = GTAVI_ITEM_INFO,
    .label = "No animals listed",
    .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
    .id = 0x0b54,
    .desc =
        "The list has no animal. It takes in the 12 nearest people and animals within 40 m. Open "
        "it again for a fresh list. Show switches back to people."};
static gtavi_menu_item s_np_show_row = {
    GTAVI_STEPPER_F("Show", &g_np_show, s_np_show_opts, 2, 0), .id = 0x0b5d,
    .flags = GTAVI_ITEM_CHOICE | GTAVI_ITEM_NO_PIN | GTAVI_ITEM_NO_COUNT,
    .desc =
        "People or animals near you. An animal can become your companion; only people can "
        "be played as."};
static const gtavi_menu_item* np_show_row(void) {
  for (int a = 0; a < 2; ++a) {
    gtavi_writer w;
    gtavi_writer_init(&w, s_np_show_text[a], (int)sizeof(s_np_show_text[a]));
    const gtavi_arg n[1] = {GTAVI_ARG_INT(np_kind_count(a))};
    gtavi_put_fmt(&w, a ? "Animals ({0})" : "People ({0})", n, 1);
  }
  return &s_np_show_row;
}
static const char* np_why(void* user) {
  const char* w = gtavi_nearby_people_unavailable(user);
  return w ? w : "Not available";
}
static int32_t np_count(void* user) {
  gtavi_names_service(user);
  gtavi_np_info list[GTAVI_NP_MAX];
  int listed;
  const int n = np_sync(user, list, &listed);
  if (n < 0) {
    return 1;  // looking, or why not
  }
  const int32_t shown = np_kind_count(g_np_show);
  return 1 + (shown > 0 ? shown : 1);  // Show, then that kind (or one "nobody" line)
}
static int32_t np_first_row(void* user) {
  (void)user;
  return 1;  // the first person (or the "nobody" line), not the Show stepper
}
static const char* np_row_gone(const gtavi_menu_item* it, void* user) {
  gtavi_np_info p;
  return gtavi_person_lookup(user, (const gtavi_person_ref*)it->data, &p) ? 0 : "No longer nearby";
}
static const gtavi_menu_item* np_row(int32_t i, void* user) {
  gtavi_np_info list[GTAVI_NP_MAX];
  int listed;
  const int n = np_sync(user, list, &listed);
  if (n == GTAVI_NP_UNAVAILABLE) {
    return &k_np_why;
  }
  if (n < 0) {
    return &k_np_looking;
  }
  if (i == 0) {
    return np_show_row();
  }
  i = np_shown_at(i - 1);
  if (i < 0) {
    return g_np_show ? &k_np_no_animals : &k_np_nobody;
  }
  const unsigned k = s_np_next++ % NP_RING;
  gtavi_menu_item* it = &s_np_ring[k];
  const uint32_t id = s_np_order[i];
  gtavi_np_info live;
  const gtavi_np_info* p = gtavi_person_lookup(user, &s_np_order_ref[i], &live) ? &live : 0;
  s_np_ring_ref[k] = s_np_order_ref[i];
  np_label(s_np_ring_label[k], PEOPLE_NAME_CAP, i, 1);
  if (p) {
    np_note(s_np_ring_note[k], (int)sizeof(s_np_ring_note[k]), p, user);
  } else {
    gtavi_str_copy(s_np_ring_note[k], (int)sizeof(s_np_ring_note[k]), "Gone");
  }
  it->kind = GTAVI_ITEM_SUBMENU;
  it->child = &g_np_person_page;
  it->label = s_np_ring_label[k];
  it->note = s_np_ring_note[k];
  it->data = &s_np_ring_ref[k];
  it->id = NP_ROW_ID | (id & 0x0fffffffu);
  it->flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM;
  it->reason = np_row_gone;
  it->desc = !p                               ? "Not among the 12 nearest just now. They may "
                                                "have left, or others are nearer."
             : (p->flags & GTAVI_NP_F_DEAD)   ? "Dead. Cross for details."
             : (p->flags & GTAVI_NP_F_ACTOR)  ? "Already with you (People). Cross for details."
             : (p->flags & GTAVI_NP_F_STORY)  ? "A story character. Cross for details; the menu "
                                                "will not take them."
             : (p->flags & GTAVI_NP_F_SCRIPT) ? "Held by the game for now. Cross for details; the "
                                                "menu will not take them."
             : !(p->flags & GTAVI_NP_F_HUMAN)
                 ? "An animal. Cross for where it is and what it is doing."
                 : "Cross: Play As This Person or Recruit.";
  return it;
}
GTAVI_SHARED const gtavi_menu_page g_np_page = {.title = "Nearby People",
                                                .crumb = "Nearby",
                                                .id = 0x3850,
                                                .on_open = np_open,
                                                .count = np_count,
                                                .row = np_row,
                                                .first_row = np_first_row};

// One person's page, bound to s_np_ref (origin + exact handle, CPed* and model).
static int np_person(void* user, gtavi_np_info* out) {
  return gtavi_person_lookup(user, &s_np_ref, out);
}
// Gone, or an animal: the person actions (Play As, Recruit, Attack) take people only; the worker
// refuses animals too (NOT_HUMAN), so the row says so up front instead of failing after Cross.
static const char* np_person_only(void* user) {
  gtavi_np_info p;
  if (!np_person(user, &p)) {
    return "No longer nearby";
  }
  return (p.flags & GTAVI_NP_F_HUMAN) ? 0 : "People only, not animals";
}
static void np_person_open(const gtavi_menu_item* from, void* user) {
  // From Looked At: Cross keeps the person looked at now (the pick) and the page binds to them.
  const int looked = from && from->id == LA_ROW_ID;
  s_np_ref = (gtavi_person_ref){0};
  if (looked) {
    if (gtavi_looked_at_pick(user)) {
      (void)gtavi_person_ref_from_pick(user, &s_np_ref);
    }
  } else if (from && from->data) {
    const gtavi_person_ref* r = (const gtavi_person_ref*)from->data;
    if (r->src == GTAVI_PERSON_SRC_NEARBY && r->id) {
      s_np_ref = *r;
    }
  }
  s_np_id = s_np_ref.id;
  s_np_number = 0;
  s_np_is_animal = 0;
  g_atk_pick = -1;  // Attack picks the first actor free to attack this person (atk_fill)
  if (!looked && s_np_id) {
    for (int32_t k = 0; k < s_np_order_n; ++k) {
      if (np_ref_same(&s_np_order_ref[k], &s_np_ref)) {
        s_np_number = k + 1;
        s_np_is_animal = s_np_animal[k];
      }
    }
  }
  const char* name = (!s_np_number && looked && s_np_id) ? gtavi_ped_name_peek(s_np_ref.model) : 0;
  if (s_np_number) {
    np_label(s_np_title, PEOPLE_NAME_CAP, s_np_number - 1, 0);
  } else {
    gtavi_str_copy(s_np_title, PEOPLE_NAME_CAP, name ? name : gtavi_tr("Person"));
  }
}
static int32_t s_np_zero;
static int np_distance_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  gtavi_np_info p;
  if (!np_person(user, &p) || !(p.distance >= 0.0f)) {
    return gtavi_str_copy(buf, cap, "\xe2\x80\x94");
  }
  char d[12];
  np_distance(d, p.distance, user);
  return gtavi_str_copy(buf, cap, d);
}
static int np_state_value(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  gtavi_np_info p;
  return gtavi_tr_copy(buf, cap, np_person(user, &p) ? np_state_text(p.flags) : "Gone");
}
static void np_take_press(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  if (s_np_ref.id && gtavi_play_as_take_person_ref(user, &s_np_ref)) {
    s_people_req_row = 0x0b52;
    s_people_req_actor = s_np_ref.id;
    s_people_req_ref = s_np_ref;
  }
}
static const char* np_take_unavailable(void* user) {
  const char* g = np_person_only(user);
  return g ? g : gtavi_play_as_take_person_unavailable_ref(user, &s_np_ref);
}
// Play As reports on its Take Control op; this row shows it only when this row asked for this
// person (another person's page, or the nearest-person row, never inherits it).
static void np_take_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  if (it->id == s_people_req_row && np_ref_same(&s_people_req_ref, &s_np_ref)) {
    gtavi_play_as_op(user, GTAVI_PA_REQ_TAKE, out);
  }
}
static void np_recruit_press(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  if (s_np_ref.id && gtavi_actor_recruit_person_ref(user, &s_np_ref)) {
    s_people_req_row = 0x0b53;
    s_people_req_actor = s_np_ref.id;
    s_people_req_ref = s_np_ref;
  }
}
static const char* np_recruit_unavailable(void* user) {
  gtavi_np_info p;
  if (!np_person(user, &p)) {
    return "No longer nearby";
  }
  if (p.flags & GTAVI_NP_F_ACTOR) {
    return "Already with you";
  }
  if (p.flags & GTAVI_NP_F_DEAD) {
    return "They are dead";
  }
  if (p.flags & GTAVI_NP_F_SCRIPT) {
    return (p.flags & GTAVI_NP_F_STORY) ? "A story character" : "Held by the game for now";
  }
  if (!(p.flags & GTAVI_NP_F_HUMAN) && (p.flags & GTAVI_NP_F_VEHICLE)) {
    return "Not while it is in a vehicle";  // an animal on foot only (Make Companion)
  }
  // The worker refuses the same at the press: the game drops a follower beyond its group's range.
  if (p.distance > GTAVI_ACTOR_JOIN_RANGE_M) {
    return "Too far away: get within 25 m";
  }
  return gtavi_actor_recruit_unavailable(user);
}
// Animal companions: the person page's two kind-dependent labels, in one place.
// An animal joins as a companion (the same recruit and release); an animal actor's attack is the
// animal charge.
#define PEOPLE_RECRUIT_LABEL(animal) ((animal) ? "Make Companion" : "Recruit")
#define PEOPLE_ATTACK_LABEL(animal) ((animal) ? "Sic 'Em" : "Attack")
static void np_recruit_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  if (it->id == s_people_req_row && np_ref_same(&s_people_req_ref, &s_np_ref)) {
    gtavi_actor_recruit_op(user, GTAVI_ACTOR_SRC_PERSON, out);
  }
}
static const gtavi_menu_item k_np_person_items[] = {
    {GTAVI_INFO_F("Distance", &s_np_zero, np_distance_text), .id = 0x0b50,
     .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
     .desc = "How far they were at the last look around (every second while this page is open)."},
    {GTAVI_INFO_F("State", &s_np_zero, np_state_value), .id = 0x0b51,
     .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
     .desc = "On foot, in a vehicle, held by the game, a story character, with you, or dead."},
    {GTAVI_ACTION_F("Play As This Person", np_take_press), .id = 0x0b52, .needs = GTAVI_ARM_PLAYAS,
     .verb = "Take", .flags = GTAVI_ITEM_NO_PIN,
     .unavailable = np_take_unavailable, .op = np_take_op,
     .desc = "You become this exact person. The game can move your character while you are away. "
             "People > Play As brings you back. During a mission it may disturb the mission."},
    {GTAVI_ACTION_F("Recruit", np_recruit_press), .id = 0x0b53, .verb = "Recruit",
     .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN, .unavailable = np_recruit_unavailable,
     .op = np_recruit_op,
     .desc = "Ask this person to follow you. Never someone a story mission uses."},
};
// Attack (gtavi_actor_attack): one of your people attacks this person. Left/Right picks who; on
// opening the page that is the first one free to attack. Cross asks first, because it starts a
// fight and what the game, bystanders and the police then do is out of the menu's hands. The result
// shows only on the page of the person attacked. Call Off is the page's last row while an attack
// runs, on whomever: there is one attack at a time. Ids 0x0b5a, 0x0b5b.
static uint32_t s_atk_ids[GTAVI_ACTORS_MAX];
static uint8_t s_atk_animal[GTAVI_ACTORS_MAX];  // 1 = an animal companion (Sic 'Em)
static char s_atk_names[GTAVI_ACTORS_MAX][PEOPLE_NAME_CAP];
static const char* s_atk_opts[GTAVI_ACTORS_MAX];
static int32_t s_atk_n;
static gtavi_person_ref s_atk_target_ref;             // the person this page last sent an attack on
static char s_atk_confirm[2 * PEOPLE_NAME_CAP + 16];  // "X attacks Y?"
static char s_atk_off_desc[96];
static gtavi_menu_item s_atk_row, s_atk_off_row;
// The value names a follower, not a place in the list: it follows them when the list changes, and
// if they are gone an open question closes (Cross asks again, naming whoever is shown).
static void atk_fill(void* user) {
  const uint32_t chosen = g_atk_pick >= 0 && g_atk_pick < s_atk_n ? s_atk_ids[g_atk_pick] : 0;
  gtavi_actor_info a[GTAVI_ACTORS_MAX];
  const int n = gtavi_actor_list(user, a, (int)GTAVI_ACTORS_MAX);
  s_atk_n = n > 0 ? n : 0;
  int32_t at = -1;
  for (int i = 0; i < s_atk_n; ++i) {
    at = a[i].id == chosen ? i : at;
    s_atk_ids[i] = a[i].id;
    s_atk_animal[i] = a[i].animal ? 1 : 0;
    people_actor_name(s_atk_names[i], PEOPLE_NAME_CAP, a, n, i);
    s_atk_opts[i] = s_atk_names[i];
  }
  if (!s_atk_n) {
    s_atk_opts[0] = "No one";
  }
  if (g_atk_pick == -1) {  // the page just opened: the first actor free to attack this person
    g_atk_pick = 0;
    for (int i = s_atk_n - 1; i >= 0; --i) {
      g_atk_pick =
          gtavi_actor_attack_unavailable_ref(user, s_atk_ids[i], &s_np_ref) ? g_atk_pick : i;
    }
  }
  if (at >= 0) {
    g_atk_pick = at;
  } else if (chosen) {
    gtavi_menu_cancel_confirm(gtavi_core_of(user), 0x0b5a);
  }
  if (g_atk_pick < 0 || g_atk_pick >= (s_atk_n ? s_atk_n : 1)) {
    g_atk_pick = 0;
  }
}
static void atk_send(int row, int32_t v, void* user) {
  (void)row;
  if (s_np_ref.id && v >= 0 && v < s_atk_n &&
      gtavi_actor_attack_ref(user, s_atk_ids[v], &s_np_ref)) {
    s_atk_target_ref = s_np_ref;
  }
}
static const char* atk_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  if (!s_atk_n) {
    return "No one is with you (People)";
  }
  if (gtavi_actor_attacker(user) && np_ref_same(&s_atk_target_ref, &s_np_ref)) {
    return 0;  // this page's attack: its state shows on the row
  }
  const char* g = np_person_only(user);
  return g ? g : gtavi_actor_attack_unavailable_ref(user, s_atk_ids[g_atk_pick], &s_np_ref);
}
static void atk_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  if (np_ref_same(&s_atk_target_ref, &s_np_ref)) {
    gtavi_actor_attack_op(0, out, user);
    if (out->status == GTAVI_STATUS_ACTIVE) {
      out->text = "Attacking; Call Off stops it";
      out->cancel_verb = "";  // Cross sends nothing more while they attack
    }
  }
}
static void atk_off(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_actor_attack_stop(user);
}
// "Ana attacks Pedestrian 2: Left/Right picks who, ..." -- both names, so the row reads with the
// value alone ("Attack  < Ana >") and the description says who does it to whom.
static char s_atk_desc[2 * PEOPLE_NAME_CAP + 96];
static const char* atk_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  (void)user;
  if (!s_atk_n) {
    return 0;
  }
  const gtavi_arg names[] = {gtavi_arg_raw(s_atk_names[g_atk_pick], GTAVI_RAW_DISPLAY_NAME),
                             gtavi_arg_raw(s_np_title, GTAVI_RAW_DISPLAY_NAME)};
  gtavi_writer w;
  gtavi_writer_init(&w, s_atk_desc, (int)sizeof(s_atk_desc));
  gtavi_put_fmt(
      &w,
      s_atk_animal[g_atk_pick]
          ? "{0} goes for {1}. Left/Right picks who; Cross asks first. Done when they are down."
          : "{0} attacks {1}. Left/Right picks who; Cross asks first. Done when they are down.",
      names, 2);
  return s_atk_desc;
}
// k_np_person_items by name (favourites find the rows there; the slots below list them).
enum { NP_DISTANCE, NP_STATE, NP_TAKE, NP_RECRUIT, NP_PERSON_ITEMS };
_Static_assert(NP_PERSON_ITEMS == sizeof(k_np_person_items) / sizeof(k_np_person_items[0]),
               "every person row has its name");
// Recruit on a person, Make Companion on an animal: the same id 0x0b53, press, reasons and result
// (a second row, chosen by pointer: the blob has no memcpy for a copied item).
static const gtavi_menu_item k_np_companion_row = {
    GTAVI_ACTION_F(PEOPLE_RECRUIT_LABEL(1), np_recruit_press),
    .id = 0x0b53,
    .verb = "Befriend",
    .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN,
    .unavailable = np_recruit_unavailable,
    .op = np_recruit_op,
    .desc =
        "Ask this animal to join you as a companion. Whether an animal keeps up is not known "
        "yet. Never one a story mission uses."};
static const gtavi_menu_item* np_recruit_row(int32_t k, void* user) {
  (void)k;
  gtavi_np_info p;
  const int animal = np_person(user, &p) && !(p.flags & GTAVI_NP_F_HUMAN);
  return animal ? &k_np_companion_row : &k_np_person_items[NP_RECRUIT];
}
static const gtavi_menu_item* np_call_off_row(int32_t k, void* user) {
  (void)k;
  atk_fill(user);
  const uint32_t attacker = gtavi_actor_attacker(user);
  gtavi_arg who[1] = {GTAVI_ARG_WORD("your actor")};
  for (int32_t i = 0; i < s_atk_n; ++i) {
    if (s_atk_ids[i] == attacker) {
      who[0] = gtavi_arg_raw(s_atk_names[i], GTAVI_RAW_DISPLAY_NAME);
    }
  }
  gtavi_writer w;
  gtavi_writer_init(&w, s_atk_off_desc, (int)sizeof(s_atk_off_desc));
  gtavi_put_fmt(&w, "Stops {0}'s attack, on whoever it is.", who, 1);
  s_atk_off_row =
      (gtavi_menu_item){GTAVI_ACTION_F("Call Off", atk_off), .id = 0x0b5b, .verb = "Call Off",
                        .flags = GTAVI_ITEM_NO_PIN, .desc = s_atk_off_desc};
  return &s_atk_off_row;
}
static const gtavi_menu_item* np_attack_row(int32_t k, void* user) {
  (void)k;
  atk_fill(user);
  const int sic = s_atk_n && s_atk_animal[g_atk_pick];
  const gtavi_arg names[] = {
      gtavi_arg_raw(s_atk_n ? s_atk_names[g_atk_pick] : "", GTAVI_RAW_DISPLAY_NAME),
      gtavi_arg_raw(s_np_title, GTAVI_RAW_DISPLAY_NAME)};
  gtavi_writer w;
  gtavi_writer_init(&w, s_atk_confirm, (int)sizeof(s_atk_confirm));
  gtavi_put_fmt(&w, sic ? "{0} goes for {1}?" : "{0} attacks {1}?", names, 2);
  s_atk_row = (gtavi_menu_item){
      GTAVI_PARAM_OPTIONS_F(PEOPLE_ATTACK_LABEL(sic), &g_atk_pick, s_atk_opts,
                            s_atk_n ? s_atk_n : 1, atk_send),
      .id = 0x0b5a,
      .verb = PEOPLE_ATTACK_LABEL(sic),
      .reason = atk_reason,
      .op = atk_op,
      .confirm = s_atk_confirm,
      .describe = atk_describe,
      .flags = GTAVI_ITEM_DESTRUCTIVE | GTAVI_ITEM_NO_PIN,
      .desc =
          "The value is who attacks: Left/Right picks one of your people, Cross asks first. "
          "Done when this person is down; police and bystanders react as the game decides."};
  if (sic) {
    s_atk_row.flags |= GTAVI_ITEM_EXPERIMENTAL;
  }
  return &s_atk_row;
}
static int np_attack_running(void* user) {
  return gtavi_actor_attacker(user) != 0;
}
// Play As This Person needs the Play As arm (its `.needs`); Call Off is the last row while an
// attack runs.
static const gtavi_slot k_np_person_slots[] = {
    {.item = &k_np_person_items[NP_DISTANCE]},
    {.item = &k_np_person_items[NP_STATE]},
    {.item = &k_np_person_items[NP_TAKE]},
    {.row = np_recruit_row},
    {.row = np_attack_row},
    {.row = np_call_off_row, .offered = np_attack_running},
};
static int32_t np_person_count(void* user) {
  return gtavi_slots_count(k_np_person_slots, GTAVI_SLOT_N(k_np_person_slots), user);
}
static const gtavi_menu_item* np_person_row(int32_t r, void* user) {
  return gtavi_slots_row(k_np_person_slots, GTAVI_SLOT_N(k_np_person_slots), r, user);
}
GTAVI_SHARED const gtavi_menu_page g_np_person_page = {.title = s_np_title,
                                                       .flags = GTAVI_PAGE_VERBATIM_TITLE,
                                                       .crumb = s_np_title,
                                                       .id = 0x3851,
                                                       .on_open = np_person_open,
                                                       .count = np_person_count,
                                                       .row = np_person_row};
