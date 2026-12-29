// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "menu_names.h"

#include "menu_browser.h"
#include "menu_format.h"

// --- Names of people for People and Nearby People (gtavi_dcat_ask_ids) ---
// A model id is named by the daemon's ped catalog ("Hiker, Casual (woman)"). A row shows a
// placeholder ("Pedestrian 3", "Person 2") until the name arrives, and keeps it for a model the
// catalog does not list or while the daemon is silent.
//
// How names are asked for: gtavi_ped_name marks the model of a shown row as wanted.
// gtavi_names_service sends up to GTAVI_DCAT_IDS wanted models per request. It is called from the
// count of those pages, so only while one is drawn. There is one request at a time, never while a
// catalog browser waits for a page, and never twice for a model. An unanswered request is tried
// again when the page is next opened (gtavi_names_retry). The names are kept in a small ring by
// model.
static gtavi_name_slot s_pn[GTAVI_NAME_CACHE];
static unsigned s_pn_next;
static uint16_t s_pn_drawn;  // the latest gtavi_names_want_drawn call (0 = none yet)
static uint32_t s_pn_seq;    // the name request in flight (0 = none)
static uint32_t s_pn_cat;    // its catalog

GTAVI_SHARED gtavi_name_slot* gtavi_name_find(uint32_t catalog, uint64_t model) {
  for (unsigned i = 0; model && i < GTAVI_NAME_CACHE; ++i) {
    if (s_pn[i].state && s_pn[i].model == model && s_pn[i].catalog == catalog) {
      return &s_pn[i];
    }
  }
  return 0;
}
// The name already known for `model`, or NULL (asks nothing).
GTAVI_SHARED const char* gtavi_ped_name_peek(uint64_t model) {
  return gtavi_name_peek(GTAVI_DCAT_PEDS, model);
}
// The name for an id a row shows now, or NULL (then it is asked for).
GTAVI_SHARED const char* gtavi_name_of(uint32_t catalog, uint64_t model) {
  if (!model) {
    return 0;
  }
  gtavi_name_slot* p = gtavi_name_find(catalog, model);
  if (!p) {
    // The oldest slot, passing over those the latest drawn window shows: scrolling back to rows
    // whose names were evicted must not evict names still on screen.
    for (unsigned tries = 0; tries < GTAVI_NAME_CACHE; ++tries) {
      p = &s_pn[s_pn_next++ % GTAVI_NAME_CACHE];
      if (!p->state || !s_pn_drawn || p->drawn != s_pn_drawn) {
        break;
      }
    }
    p->drawn = 0;
    p->model = model;
    p->state = GTAVI_NAME_WANTED;
    p->catalog = (uint8_t)catalog;
    p->name[0] = 0;
  }
  return p->state == GTAVI_NAME_NAMED ? p->name : 0;
}
GTAVI_SHARED const char* gtavi_ped_name(uint64_t model) {
  return gtavi_name_of(GTAVI_DCAT_PEDS, model);
}
GTAVI_SHARED const char* gtavi_name_peek(uint32_t catalog, uint64_t model) {
  const gtavi_name_slot* p = gtavi_name_find(catalog, model);
  return (p && p->state == GTAVI_NAME_NAMED) ? p->name : 0;
}
// The flags of an entry the service has named (0 = not named yet).
GTAVI_SHARED uint32_t gtavi_name_flags(uint32_t catalog, uint64_t id) {
  const gtavi_name_slot* p = gtavi_name_find(catalog, id);
  return (p && (p->state == GTAVI_NAME_NAMED || p->state == GTAVI_NAME_UNNAMED)) ? p->flags : 0u;
}
// Asks for the names of the rows that `page`, the open page, can have on screen: from the core's
// scroll, clamped as the scene clamps it for any visible-row setting, so at most GTAVI_SCENE_ROWS
// ids. A row callback must not ask. The scene builds every row of a page of up to
// GTAVI_SCENE_COUNT_ALL_MAX rows each frame to count the selectable ones. That is more ids than the
// ring holds, so each name would be pushed out before it is shown.
GTAVI_SHARED void gtavi_names_want_drawn(
    const gtavi_menu_state* st, const gtavi_menu_page* page, int32_t n, uint32_t catalog,
    int (*ids_of)(int32_t first, int count, uint64_t* out, void* user), void* user) {
  if (!st->open || st->depth < 1 || st->stack[st->depth - 1].page != page) {
    return;
  }
  int32_t lo = st->stack[st->depth - 1].scroll;
  lo = lo > n - GTAVI_SCENE_ROWS ? n - GTAVI_SCENE_ROWS : lo;
  lo = lo < 0 ? 0 : lo;
  uint64_t ids[GTAVI_SCENE_ROWS];
  const int k = ids_of(lo, (int)(n - lo < GTAVI_SCENE_ROWS ? n - lo : GTAVI_SCENE_ROWS), ids, user);
  s_pn_drawn = (uint16_t)(s_pn_drawn + 1u);
  s_pn_drawn = s_pn_drawn ? s_pn_drawn : 1u;  // 0 stays "no window yet"
  for (int i = 0; i < k; ++i) {  // first mark what the window already holds, so asking keeps it
    gtavi_name_slot* p = ids[i] ? gtavi_name_find(catalog, ids[i]) : 0;
    if (p) {
      p->drawn = s_pn_drawn;
    }
  }
  for (int i = 0; i < k; ++i) {
    if (ids[i] && !gtavi_name_find(catalog, ids[i])) {
      (void)gtavi_name_of(catalog, ids[i]);
      gtavi_name_find(catalog, ids[i])->drawn = s_pn_drawn;
    }
  }
}
GTAVI_SHARED void gtavi_names_release_drawn(void) {
  if (s_pn_drawn) {
    for (unsigned i = 0; i < GTAVI_NAME_CACHE; ++i) {
      s_pn[i].drawn = 0;
    }
    s_pn_drawn = 0;
  }
}
// A wardrobe name too long for a row keeps its garment: "Garment, Colourway" is cut at the comma.
static void pn_wardrobe_name(char* out, int cap, const char* name) {
  int n = 0;
  while (name[n]) {
    ++n;
  }
  if (n >= cap) {
    for (n = cap - 1; n > 0 && !(name[n] == ',' && name[n + 1] == ' '); --n) {
    }
  }
  if (n <= 0 || n >= cap) {
    n = cap - 1;
  }
  for (int i = 0; i < n; ++i) {
    out[i] = name[i];
  }
  out[n] = 0;
}
GTAVI_SHARED void gtavi_names_retry(
    void) {  // a page opened: models whose request went unanswered are asked again
  for (unsigned i = 0; i < GTAVI_NAME_CACHE; ++i) {
    if (s_pn[i].state == GTAVI_NAME_ASKED) {
      s_pn[i].state = GTAVI_NAME_WANTED;
    }
  }
}
GTAVI_SHARED void gtavi_names_superseded(void) {
  if (s_pn_seq) {
    s_pn_seq = 0;
    gtavi_names_retry();
  }
}
#if GTAVI_WITH_NAMES_RT
// Whole UTF-8 characters of text[0, at): at the last space before `at`, without a trailing " ,&/",
// or, with no space, at a character boundary.
static int rt_word_cut(const char* t, int at) {
  int cut = at;
  while (cut > 0 && t[cut] != ' ') {
    --cut;
  }
  if (cut <= 0) {
    cut = at;
    while (cut > 0 && ((unsigned char)t[cut] & 0xc0u) == 0x80u) {
      --cut;
    }
    return cut;
  }
  while (cut > 0 &&
         (t[cut - 1] == ' ' || t[cut - 1] == ',' || t[cut - 1] == '&' || t[cut - 1] == '/')) {
    --cut;
  }
  return cut;
}
GTAVI_SHARED int gtavi_wardrobe_rt_name(void* user, const gtavi_dcat_keys* k, char* out, int cap) {
  if (!k || !out || cap < 8) {
    return -1;
  }
  // Each part is copied before the next lookup, which can replace the first one's cache slot.
  char part[2][GTAVI_NAME_CAP + 16];
  int pending = 0;
  for (int i = 0; i < 2; ++i) {
    part[i][0] = 0;
    const char* t = k->key[i] ? gtavi_dcat_key_text(user, k->key[i]) : 0;
    if (t) {
      gtavi_str_copy(part[i], (int)sizeof(part[i]), t);
    } else if (k->key[i] && !gtavi_dcat_key_settled(user, k->key[i])) {
      pending = 1;
    }
  }
  if (pending) {
    return 0;
  }
  if (!part[0][0] && !part[1][0]) {
    return -1;
  }
  char name[2 * (GTAVI_NAME_CAP + 16) + 2];
  gtavi_writer w;
  gtavi_writer_init(&w, name, (int)sizeof(name));
  gtavi_put(&w, part[0][0] ? part[0] : part[1]);
  if (part[0][0] && part[1][0] && !gtavi_name_same(part[0], part[1])) {
    gtavi_put(&w, ", ");
    gtavi_put(&w, part[1]);
  }
  const int len = w.len;
  char pos[24] = "", tail[16] = "";
  if (k->repeat) {
    gtavi_writer_init(&w, pos, (int)sizeof(pos));
    const gtavi_arg a[2] = {GTAVI_ARG_INT(k->repeat), GTAVI_ARG_INT(k->repeats)};
    gtavi_put(&w, " (");
    gtavi_put_fmt(&w, "{0} of {1}", a, 2);
    gtavi_put(&w, ")");
    gtavi_writer_init(&w, tail, (int)sizeof(tail));
    gtavi_put(&w, " ");
    gtavi_put_int(&w, k->repeat);
    gtavi_put(&w, "/");
    gtavi_put_int(&w, k->repeats);
  }
  int plen = 0, tlen = 0;
  while (pos[plen]) {
    ++plen;
  }
  while (tail[tlen]) {
    ++tlen;
  }
  gtavi_writer_init(&w, out, cap);
  if (len + plen <= cap - 1) {
    gtavi_put(&w, name);
    gtavi_put(&w, pos);
    return 1;
  }
  const int room = cap - 1 - tlen;
  if (len > room) {
    if (room < 4) {
      return -1;  // not even one character and "..."
    }
    name[rt_word_cut(name, room - 3)] = 0;
    gtavi_put(&w, name);
    gtavi_put(&w, "...");
  } else {
    gtavi_put(&w, name);
  }
  gtavi_put(&w, tail);
  return 1;
}

enum { PN_RT_NONE, PN_RT_NAMED, PN_RT_MISSED };
typedef struct {
  char base_name[GTAVI_NAME_CAP];  // daemon fallback: baked name or unnamed heading
  uint16_t base_number;            // daemon wardrobe.number before non-alike RT clears it
  uint8_t base_state;              // GTAVI_NAME_NAMED or GTAVI_NAME_UNNAMED
  uint8_t lang;                    // gtavi_menu_language when a repeating RT name was formatted
} pn_rt_slot;
static pn_rt_slot s_pn_rt[GTAVI_NAME_CACHE];

// A listed wardrobe entry takes the game's text for its keys in place of its built-in name or
// fallback, once both keys have answered. It is looked up again when the menu opens or the game's
// language changes (and goes back to the daemon's fallback when nothing is found), and when a
// change of the menu's language changes the "(2 of 3)".
static void pn_rt_names(void* user) {
  int enabled;
  const uint32_t epoch = gtavi_dcat_key_epoch(user, &enabled);
  const uint8_t lang = (uint8_t)gtavi_menu_language;
  for (unsigned i = 0; i < GTAVI_NAME_CACHE; ++i) {
    gtavi_name_slot* p = &s_pn[i];
    pn_rt_slot* rt = &s_pn_rt[i];
    if (p->catalog != GTAVI_DCAT_WARDROBE ||
        (p->state != GTAVI_NAME_UNNAMED && p->state != GTAVI_NAME_NAMED) ||
        (!p->keys.key[0] && !p->keys.key[1]) || (!enabled && !p->rt)) {
      continue;
    }
    if (enabled && p->rt && p->rt_epoch == epoch &&
        (p->rt == PN_RT_MISSED || !p->keys.repeat || rt->lang == lang)) {
      continue;
    }
    char name[GTAVI_NAME_CAP];
    const int made = enabled ? gtavi_wardrobe_rt_name(user, &p->keys, name, GTAVI_NAME_CAP) : -1;
    if (made == 1) {
      gtavi_str_copy(p->name, GTAVI_NAME_CAP, name);
      // Only an item that reads like another carries its number beside an RT name.
      p->wardrobe_number = p->keys.alike ? rt->base_number : (uint16_t)0u;
      p->state = GTAVI_NAME_NAMED;
      p->rt = PN_RT_NAMED;
      p->rt_epoch = epoch;
      rt->lang = lang;
    } else if (made < 0) {
      if (p->rt == PN_RT_NAMED) {
        gtavi_str_copy(p->name, GTAVI_NAME_CAP, rt->base_name);
        p->wardrobe_number = rt->base_number;
        p->state = rt->base_state;
      }
      p->rt = enabled ? PN_RT_MISSED : PN_RT_NONE;
      p->rt_epoch = epoch;
    }
  }
}
#endif
GTAVI_SHARED void gtavi_names_service(void* user) {
#if GTAVI_WITH_NAMES_RT
  pn_rt_names(user);
#endif
  if (s_pn_seq) {
    const gtavi_dcat_resp* r = gtavi_dcat_page(user, s_pn_seq);
    if (!r) {
      if (gtavi_dcat_unavailable(user)) {
        s_pn_seq = 0;  // the daemon is silent: stay asked until the next page open
      }
      return;
    }
    for (unsigned i = 0; i < GTAVI_NAME_CACHE; ++i) {
      gtavi_name_slot* p = &s_pn[i];
      if (p->state != GTAVI_NAME_ASKED) {
        continue;
      }
      if (p->catalog != s_pn_cat) {
        continue;
      }
      if (r->status != GTAVI_DCAT_S_OK) {
        continue;  // a refused request lists nothing: stay asked until the next page open
      }
      p->state = GTAVI_NAME_UNLISTED;  // also for an id the answer leaves out
      for (uint32_t k = 0; r->status == GTAVI_DCAT_S_OK && k < r->n && k < GTAVI_DCAT_IDS; ++k) {
        if (r->e[k].id != p->model || r->e[k].group == GTAVI_DCAT_ALL) {
          continue;  // an id the catalog does not list comes back unnamed in group ALL
        }
        p->flags = (uint8_t)r->e[k].flags;
        p->state = GTAVI_NAME_UNNAMED;
#if GTAVI_WITH_NAMES_RT
        p->keys = r->e[k].keys;
        p->rt = PN_RT_NONE;
        p->rt_epoch = 0;
#endif
        if (p->catalog == GTAVI_DCAT_WARDROBE) {
          p->wardrobe_group = (uint8_t)r->e[k].group;
          p->wardrobe_number = (uint16_t)r->e[k].wardrobe.number;
          if (!r->e[k].name[0]) {
            gtavi_str_copy(p->name, GTAVI_NAME_CAP, r->e[k].wardrobe.heading);
          }
        }
        if (r->e[k].name[0]) {
          if (p->catalog == GTAVI_DCAT_WARDROBE) {
            pn_wardrobe_name(p->name, GTAVI_NAME_CAP, r->e[k].name);
          } else {
            gtavi_browser_shown_name(p->name, GTAVI_NAME_CAP, r->e[k].name);
          }
          p->state = GTAVI_NAME_NAMED;
        }
#if GTAVI_WITH_NAMES_RT
        if (p->catalog == GTAVI_DCAT_WARDROBE) {
          pn_rt_slot* rt = &s_pn_rt[i];
          gtavi_str_copy(rt->base_name, GTAVI_NAME_CAP, p->name);
          rt->base_number = p->wardrobe_number;
          rt->base_state = p->state;
          rt->lang = 0;
        }
#endif
      }
    }
    s_pn_seq = 0;
  }
  uint64_t ids[GTAVI_DCAT_IDS];
  uint32_t n = 0, cat = 0;
  for (unsigned i = 0; i < GTAVI_NAME_CACHE && n < GTAVI_DCAT_IDS; ++i) {
    if (s_pn[i].state == GTAVI_NAME_WANTED && (!n || s_pn[i].catalog == cat)) {
      cat = s_pn[i].catalog;
      ids[n++] = s_pn[i].model;
    }
  }
  if (!n || !gtavi_browser_release(user)) {
    return;  // the browser's request goes first, until it is answered
  }
  s_pn_seq = gtavi_dcat_ask_ids(user, cat, ids, n);
  s_pn_cat = cat;
  for (unsigned i = 0; s_pn_seq && i < GTAVI_NAME_CACHE; ++i) {
    for (uint32_t k = 0; k < n; ++k) {
      if (s_pn[i].state == GTAVI_NAME_WANTED && s_pn[i].catalog == cat && s_pn[i].model == ids[k]) {
        s_pn[i].state = GTAVI_NAME_ASKED;
      }
    }
  }
}
GTAVI_SHARED int gtavi_name_same(const char* a,
                                 const char* b) {  // two models' variants can share a name
  return gtavi_str_eq(a, b);
}
// `name`, numbered from its second appearance in a list ("Hiker Casual 2"); nth counts from 1.
GTAVI_SHARED void gtavi_name_label(char* out, int cap, const char* name, int nth) {
  gtavi_writer w;
  gtavi_writer_init(&w, out, cap);
  gtavi_put(&w, name);
  if (nth > 1 && gtavi_writer_room(&w) > 3) {
    gtavi_put(&w, " ");
    gtavi_put_int(&w, nth);
  }
}
