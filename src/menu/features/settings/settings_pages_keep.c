// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Settings > Keep Features On: remembers which features the player turned on and turns them on
// again after a load (settings_pages_keep.h).

#include "settings_pages_keep.h"

#include "menu/core/worker_access.h"
#include "menu/features/menu_pages.h"
#include "menu/ui/menu_favorites.h"
#include "menu/ui/menu_format.h"
#include "menu/ui/menu_toast.h"

gtavi_keep_state gtavi_keep;
int32_t gtavi_keep_on;

#define KEEP_NOCLIP_ID 0x0112u  // it would hold the character in place at load
// Waves and Water Level: their failure (a story scene's value, no change) reads only briefly, so a
// restore that failed would read as asked.
#define KEEP_WAVES_ID 0x2301u
#define KEEP_WATER_ID 0x2302u
// It holds the level it finds, normally none at a game start: Never Wanted without being asked.
#define KEEP_WANTED_LOCK_ID 0x010fu
// It turns itself off when the character changes; the list follows only the player's presses.
#define KEEP_EXPLOSIVE_ROUNDS_ID 0x0509u
// Pages Turn Off All leaves alone hold preferences, not features (features_off_page).
#define KEEP_SKIP_SETTINGS 0x0900u
#define KEEP_SKIP_SPAWN_OPTIONS 0x4400u
#define KEEP_SKIP_ONSCREEN_INFO 0x9700u
#define KEEP_DEPTH 4

static int32_t keep_rest(const gtavi_menu_item* it) {
  return it->kind == GTAVI_ITEM_SLIDER ? it->max : 0;
}

// The parts of the rule that need no build or game: what the row is.
static int keep_kind(const gtavi_menu_item* it) {
  if (!it || !it->value || !it->id || it->id == KEEP_NOCLIP_ID || it->id == KEEP_WAVES_ID ||
      it->id == KEEP_WATER_ID || (it->flags & GTAVI_ITEM_EXPERIMENTAL)) {
    return 0;
  }
  if (it->id == KEEP_WANTED_LOCK_ID || it->id == KEEP_EXPLOSIVE_ROUNDS_ID) {
    return 0;
  }
  if (it->target != GTAVI_TARGET_PLAYER && it->target != GTAVI_TARGET_WORLD) {
    return 0;
  }
  if (!it->holds || it->holds == GTAVI_HOLDS_OPTION || it->holds == GTAVI_HOLDS_WITH_OWNER) {
    return 0;
  }
  return it->kind == GTAVI_ITEM_TOGGLE ||
         ((it->kind == GTAVI_ITEM_STEPPER || it->kind == GTAVI_ITEM_SLIDER) &&
          (it->flags & GTAVI_ITEM_HOLDS));
}

// A value worth keeping: on, inside the row's own range, and not its rest value.
static int keep_value_ok(const gtavi_menu_item* it, int32_t v) {
  switch (it->kind) {
    case GTAVI_ITEM_TOGGLE:
      return v == 1;
    case GTAVI_ITEM_STEPPER:
      return v > 0 && v < it->option_count;
    case GTAVI_ITEM_SLIDER:
      return v >= it->min && v <= it->max && v != keep_rest(it);
    default:
      return 0;
  }
}

static const gtavi_menu_item* keep_lookup(uint32_t id, int32_t* row, const gtavi_menu_page** page) {
  *row = -1;
  *page = 0;
  const gtavi_menu_item* it = gtavi_fav_find_in(&gtavi_menu_root, id, row, page);
  return (it && *page) ? it : 0;  // a catalog entry is never a held row
}

// 1 when `target` is reached through a BETA submenu row (its rows are BETA too), 0 when not, -1
// when it is not under `pg`.
static int keep_beta_path(const gtavi_menu_page* pg, const gtavi_menu_page* target, int depth) {
  if (!pg || pg->row || depth > KEEP_DEPTH + 4) {
    return -1;
  }
  for (int32_t i = 0; i < pg->item_count; ++i) {
    const gtavi_menu_item* it = &pg->items[i];
    if (it->kind != GTAVI_ITEM_SUBMENU || !it->child || it->child == pg) {
      continue;
    }
    const int beta = (it->flags & GTAVI_ITEM_EXPERIMENTAL) != 0;
    const int below = it->child == target ? 0 : keep_beta_path(it->child, target, depth + 1);
    if (below >= 0) {
      return beta || below;
    }
  }
  return -1;
}

// The rule's build and menu parts: the row is offered here and not under a BETA submenu.
static int keep_offered(const gtavi_menu_page* page, int32_t row, void* user) {
  return page && !gtavi_page_row_hidden(page, row, user) &&
         (page == &gtavi_menu_root || keep_beta_path(&gtavi_menu_root, page, 0) == 0);
}

int gtavi_keep_admits(const gtavi_menu_item* it, void* user) {
  if (!keep_kind(it)) {
    return 0;
  }
  int32_t row;
  const gtavi_menu_page* page;
  return keep_lookup(it->id, &row, &page) == it && keep_offered(page, row, user);
}

static int keep_index(uint32_t id) {
  for (int i = 0; i < gtavi_keep.n; ++i) {
    if (gtavi_keep.e[i].id == id) {
      return i;
    }
  }
  return -1;
}

static void keep_remove(int i) {
  for (int j = i + 1; j < gtavi_keep.n; ++j) {
    gtavi_keep.e[j - 1] = gtavi_keep.e[j];
  }
  gtavi_keep.n--;
  // A running restore keeps its place: the entries after it moved down by one.
  if (i < gtavi_keep.next) {
    gtavi_keep.next--;
  } else if (i == gtavi_keep.next) {
    gtavi_keep.busy_ticks = 0;
  }
}

// The row's new requested value: kept when it is worth keeping, forgotten at its rest value.
static void keep_note(const gtavi_menu_item* it, int32_t v) {
  const int i = keep_index(it->id);
  if (!keep_value_ok(it, v)) {
    if (i >= 0) {
      keep_remove(i);
      gtavi_keep.generation++;
    }
    return;
  }
  if (i >= 0) {
    if (gtavi_keep.e[i].value != v) {
      gtavi_keep.e[i].value = v;
      gtavi_keep.generation++;
    }
    return;
  }
  if (gtavi_keep.n < GTAVI_KEEP_MAX) {
    gtavi_keep_entry* e = &gtavi_keep.e[gtavi_keep.n++];
    e->id = it->id;
    e->value = v;
    e->result = GTAVI_KEEP_PENDING;
    gtavi_keep.generation++;
  }
}

// Turning the setting on keeps the rows that are on now (the same pages Turn Off All walks).
static void keep_seed(const gtavi_menu_page* pg, int depth, void* user) {
  if (!pg || pg->row || depth > KEEP_DEPTH || pg->id == KEEP_SKIP_SETTINGS ||
      pg->id == KEEP_SKIP_SPAWN_OPTIONS || pg->id == KEEP_SKIP_ONSCREEN_INFO) {
    return;
  }
  for (int32_t i = 0; i < pg->item_count; ++i) {
    const gtavi_menu_item* it = &pg->items[i];
    if (it->kind == GTAVI_ITEM_SUBMENU) {
      if (!(it->flags & GTAVI_ITEM_EXPERIMENTAL)) {
        keep_seed(it->child, depth + 1, user);  // a BETA submenu's rows are BETA
      }
    } else if (keep_kind(it) && !gtavi_page_row_hidden(pg, i, user)) {
      keep_note(it, gtavi_item_value(it, user));
    }
  }
}

void gtavi_keep_forget_all(void) {
  if (gtavi_keep.n || gtavi_keep.unknown) {
    gtavi_keep.generation++;
  }
  gtavi_keep.n = 0;
  gtavi_keep.unknown = 0;
  gtavi_keep_cancel(0);
}

gtavi_job_phase gtavi_keep_job_state(const gtavi_worker_mem* m) {
  (void)m;
  if (gtavi_keep.run == GTAVI_KEEP_RUN_RUNNING) {
    return GTAVI_JOB_RUNNING;
  }
  return gtavi_keep.run == GTAVI_KEEP_RUN_IDLE && gtavi_keep_on && gtavi_keep.n
             ? GTAVI_JOB_WAITING
             : GTAVI_JOB_IDLE;
}

void gtavi_keep_cancel(void* user) {
  (void)user;
  if (gtavi_keep.run == GTAVI_KEEP_RUN_IDLE || gtavi_keep.run == GTAVI_KEEP_RUN_RUNNING) {
    gtavi_keep.run = GTAVI_KEEP_RUN_CANCELLED;
  }
}

void gtavi_keep_switch(int row, int32_t value, void* user) {
  (void)row;
  gtavi_keep_on = value ? 1 : 0;
  gtavi_keep.generation++;
  if (value) {
    keep_seed(&gtavi_menu_root, 0, user);
  } else {
    gtavi_keep_forget_all();
  }
}

// The player's own presses (the list menu and the Quick Wheel; never a restore) change the set.
// The core notes the last row it fired; the menu fires at most one row per tick.
static void keep_record(gtavi_menu_core* c, void* user) {
  if (!gtavi_keep.fire_synced) {
    gtavi_keep.fire_synced = 1;
    gtavi_keep.fire_seen = c->fire_count;
    return;
  }
  if (c->fire_count == gtavi_keep.fire_seen) {
    return;
  }
  gtavi_keep.fire_seen = c->fire_count;
  if (!gtavi_keep_on || (c->fire_src != GTAVI_FIRE_MENU && c->fire_src != GTAVI_FIRE_WHEEL)) {
    return;
  }
  gtavi_keep_note_choice(c->fire_id, c->fire_value, user);
}

void gtavi_keep_note_choice(uint32_t id, int32_t value, void* user) {
  int32_t row;
  const gtavi_menu_page* page;
  const gtavi_menu_item* it = keep_lookup(id, &row, &page);
  if (gtavi_keep_on && it && keep_kind(it) && keep_offered(page, row, user)) {
    keep_note(it, value);
  }
}

// Append `s` whole or not at all, leaving `reserve` bytes free.
static int keep_append(gtavi_writer* w, const char* s, int reserve) {
  int len = 0;
  while (s[len]) {
    len++;
  }
  if (len + reserve > gtavi_writer_room(w)) {
    return 0;
  }
  gtavi_put(w, s);
  return 1;
}

// "<prefix> A, B +2": the names of the entries with `result` (or `also`) that fit, then how many
// did not. With no name fitting, "<count> <noun>" instead.
static void keep_toast(gtavi_menu_core* c, int kind, uint8_t result, uint8_t also,
                       const char* prefix, const char* noun, void* user) {
  char t[GTAVI_TOAST_TEXT];
  int named = 0, total = 0;
  gtavi_writer w;
  gtavi_writer_init(&w, t, (int)sizeof(t));
  keep_append(&w, gtavi_tr(prefix), 0);
  for (int i = 0; i < gtavi_keep.n; ++i) {
    const gtavi_keep_entry* e = &gtavi_keep.e[i];
    if (e->result != result && e->result != also) {
      continue;
    }
    total++;
    int32_t row;
    const gtavi_menu_page* page;
    const gtavi_menu_item* it = keep_lookup(e->id, &row, &page);
    if (named == total - 1 && it && it->label) {
      if (keep_append(&w, named ? ", " : " ", 6) && keep_append(&w, gtavi_tr(it->label), 5)) {
        named++;
      }
    }
  }
  (void)user;
  if (!total) {
    return;
  }
  if (!named) {
    gtavi_format_number(t, (int)sizeof(t), total, GTAVI_FMT_INT, 0, gtavi_tr(noun), 0);
  } else if (named < total) {
    char more[12];
    more[0] = ' ';
    more[1] = '+';
    gtavi_format_number(more + 2, (int)sizeof(more) - 2, total - named, GTAVI_FMT_INT, 0, 0, 0);
    keep_append(&w, more, 0);
  }
  gtavi_menu_core_toast(c, kind, t);
}

static void keep_finish(gtavi_menu_core* c, void* user) {
  int dropped = 0;
  gtavi_keep.restored = gtavi_keep.refused = 0;
  for (int i = 0; i < gtavi_keep.n; ++i) {
    if (gtavi_keep.e[i].result == GTAVI_KEEP_ASKED && gtavi_keep.e[i].failing) {
      gtavi_keep.e[i].result = GTAVI_KEEP_FAILED;  // still failing when the confirm time ended
    }
    const uint8_t r = gtavi_keep.e[i].result;
    gtavi_keep.restored += r == GTAVI_KEEP_RESTORED;
    gtavi_keep.refused +=
        r == GTAVI_KEEP_REFUSED || r == GTAVI_KEEP_FAILED || r == GTAVI_KEEP_NOT_ADMITTED;
    dropped += r == GTAVI_KEEP_NOT_ADMITTED;
  }
  keep_toast(c, GTAVI_TOAST_INFO, GTAVI_KEEP_RESTORED, GTAVI_KEEP_RESTORED,
             "Kept on:", "kept feature on|kept features on", user);
  keep_toast(c, GTAVI_TOAST_INFO, GTAVI_KEEP_ASKED, GTAVI_KEEP_ASKED,
             "Asked to turn on:", "kept feature asked for|kept features asked for", user);
  keep_toast(c, GTAVI_TOAST_WARN, GTAVI_KEEP_REFUSED, GTAVI_KEEP_FAILED,
             "Not turned back on:", "kept feature not on|kept features not on", user);
  keep_toast(c, GTAVI_TOAST_WARN, GTAVI_KEEP_NOT_ADMITTED, GTAVI_KEEP_NOT_ADMITTED,
             "No longer kept:", "feature no longer kept|features no longer kept", user);
  if (dropped || gtavi_keep.unknown) {
    gtavi_keep.generation++;  // the next write leaves them out
  }
  gtavi_keep.run = GTAVI_KEEP_RUN_DONE;
}

// Whether the worker holds the row's held bit in the game now (-1: the row declares no bit).
static int keep_held(const gtavi_menu_item* it, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const uint32_t h = it->holds;
  if (!m || h < GTAVI_HOLDS_BIT0 || h >= GTAVI_HOLDS_OPTION) {
    return -1;
  }
  return gtavi_held_bit(user, h);
}

// An asked row is on only once a result says so: the worker holds its held bit, or its own
// operation state reads DONE (or ACTIVE as the worker read it); a failed or cancelled state is a
// failure. Read every tick: DONE shows only briefly. Returns 1 while some asked row could still
// confirm.
static int keep_confirm(void* user) {
  int open = 0;
  for (int i = 0; i < gtavi_keep.n; ++i) {
    gtavi_keep_entry* e = &gtavi_keep.e[i];
    if (e->result != GTAVI_KEEP_ASKED) {
      continue;
    }
    int32_t row;
    const gtavi_menu_page* page;
    const gtavi_menu_item* it = keep_lookup(e->id, &row, &page);
    const int held = it ? keep_held(it, user) : -1;
    if (!it || (held < 0 && !it->op && !it->status)) {
      continue;  // nothing to read: stays asked
    }
    gtavi_op_state o;
    const int32_t s = gtavi_item_op(it, &o, user);
    // A failure is not final at once: a row may read FAILED until the game gives it a reading
    // (Infinite Focus without a Focus reading yet), so it stays open until the confirm time ends.
    e->failing = s == GTAVI_STATUS_FAILED || s == GTAVI_STATUS_CANCELLED;
    if (held == 1 || s == GTAVI_STATUS_DONE || s == GTAVI_STATUS_ACTIVE) {
      e->result = GTAVI_KEEP_RESTORED;
    } else {
      open = 1;
    }
  }
  return open;
}

// One entry per tick. A row whose operation is busy is tried again on later ticks.
static void keep_step(gtavi_menu_core* c, void* user) {
  const int open = keep_confirm(user);
  while (gtavi_keep.next < gtavi_keep.n &&
         gtavi_keep.e[gtavi_keep.next].result != GTAVI_KEEP_PENDING &&
         gtavi_keep.e[gtavi_keep.next].result != GTAVI_KEEP_WAITING) {
    gtavi_keep.next++;
  }
  if (gtavi_keep.next >= gtavi_keep.n) {
    if (!open || ++gtavi_keep.confirm_ticks >= GTAVI_KEEP_CONFIRM_TICKS) {
      keep_finish(c, user);
    }
    return;
  }
  gtavi_keep_entry* e = &gtavi_keep.e[gtavi_keep.next];
  int32_t row;
  const gtavi_menu_page* page;
  const gtavi_menu_item* it = keep_lookup(e->id, &row, &page);
  if (!it || !gtavi_keep_admits(it, user) || !keep_value_ok(it, e->value)) {
    e->result = GTAVI_KEEP_NOT_ADMITTED;
    return;
  }
  if (gtavi_item_value(it, user) == e->value) {
    e->result = GTAVI_KEEP_ALREADY_ON;
    return;
  }
  const int r = gtavi_menu_item_set(c, it, row, e->value, GTAVI_FIRE_RESTORE, user);
  if (r == GTAVI_SET_DONE) {
    e->result = GTAVI_KEEP_ASKED;  // the callback ran; keep_confirm reads whether it took
  } else if (r == GTAVI_SET_BUSY && ++gtavi_keep.busy_ticks < GTAVI_KEEP_BUSY_TICKS) {
    e->result = GTAVI_KEEP_WAITING;
    return;
  } else {
    e->result = GTAVI_KEEP_REFUSED;  // a reason now, or a row that asks first: kept for next time
  }
  gtavi_keep.busy_ticks = 0;
}

void gtavi_keep_tick(gtavi_menu_core* c, int ready, uint64_t player, void* user) {
  if (!c) {
    return;
  }
  keep_record(c, user);
  switch (gtavi_keep.run) {
    case GTAVI_KEEP_RUN_IDLE:
      if (!gtavi_keep_on || !gtavi_keep.n) {
        gtavi_keep.run = GTAVI_KEEP_RUN_DONE;  // once per process: a later switch-on keeps only
        return;
      }
      if (!ready || !player) {
        gtavi_keep.settled = 0;
        return;
      }
      if (++gtavi_keep.settled < GTAVI_KEEP_SETTLE_TICKS) {
        return;
      }
      gtavi_keep.run = GTAVI_KEEP_RUN_RUNNING;
      gtavi_keep.player = player;
      gtavi_keep.next = 0;
      gtavi_keep.busy_ticks = 0;
      gtavi_keep.confirm_ticks = 0;
      for (int i = 0; i < gtavi_keep.n; ++i) {
        gtavi_keep.e[i].result = GTAVI_KEEP_PENDING;
        gtavi_keep.e[i].failing = 0;
      }
      return;
    case GTAVI_KEEP_RUN_RUNNING:
      if (player && player != gtavi_keep.player) {
        gtavi_keep.run = GTAVI_KEEP_RUN_CANCELLED;  // another character: nothing restored twice
        return;
      }
      if (ready) {
        keep_step(c, user);  // dead or loading: wait, never fail
      }
      return;
    default:
      return;
  }
}

int gtavi_keep_wants_ready(void) {
  return gtavi_keep.run == GTAVI_KEEP_RUN_RUNNING ||
         (gtavi_keep.run == GTAVI_KEEP_RUN_IDLE && gtavi_keep_on && gtavi_keep.n);
}

int gtavi_keep_settings_export(gtavi_setting* out, int cap) {
  int n = 0;
  if (!gtavi_keep_on) {
    return 0;  // off is the default: nothing stored
  }
  if (n >= cap) {
    return -1;
  }
  out[n].id = GTAVI_KEEP_SETTING_FIRST;
  out[n++].value = 1;
  for (int i = 0; i < gtavi_keep.n; ++i) {
    if (gtavi_keep.e[i].result == GTAVI_KEEP_NOT_ADMITTED) {
      continue;
    }
    if (n >= cap) {
      return -1;
    }
    out[n].id = GTAVI_KEEP_SETTING_FIRST + gtavi_keep.e[i].id;
    out[n++].value = gtavi_keep.e[i].value;
  }
  return n;
}

// Silent, at bind: nothing is activated. An id the menu does not know, a row that can no longer be
// kept or a value outside the row's range is left out (and dropped at the next write).
int gtavi_keep_settings_restore(const gtavi_setting* in, int n) {
  gtavi_keep.n = 0;
  gtavi_keep.unknown = 0;
  gtavi_keep_on = 0;
  for (int i = 0; i < n; ++i) {
    if (in[i].id == GTAVI_KEEP_SETTING_FIRST) {
      gtavi_keep_on = in[i].value ? 1 : 0;
    }
  }
  for (int i = 0; i < n && gtavi_keep_on; ++i) {
    const uint32_t id = in[i].id - GTAVI_KEEP_SETTING_FIRST;
    if (in[i].id <= GTAVI_KEEP_SETTING_FIRST || in[i].id > GTAVI_KEEP_SETTING_LAST) {
      continue;
    }
    int32_t row;
    const gtavi_menu_page* page;
    const gtavi_menu_item* it = keep_lookup(id, &row, &page);
    if (!it || !keep_kind(it) || !keep_value_ok(it, in[i].value) || keep_index(id) >= 0 ||
        gtavi_keep.n >= GTAVI_KEEP_MAX) {
      gtavi_keep.unknown++;
      continue;
    }
    gtavi_keep_entry* e = &gtavi_keep.e[gtavi_keep.n++];
    e->id = id;
    e->value = in[i].value;
    e->result = GTAVI_KEEP_PENDING;
  }
  return gtavi_keep.n;
}

uint32_t gtavi_keep_settings_generation(void) {
  return gtavi_keep.generation;
}
