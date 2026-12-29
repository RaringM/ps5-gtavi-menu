// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Worker unit, Vehicle > Mod Shop, names: holds the game's text block behind the part and paint
// names while a page that shows them is open, and looks the paint names up in it. Contracts in
// mod_shop.h (GTAVI_PN_*) and core/names_rt.h; the state is in gtavi_worker_mem.

#include "menu/core/worker_internal.h"

#include "menu/features/mod_shop/mod_shop.h"

static int gtavi_pn_loaded(gtavi_worker_mem* m) {
  return gtavi_ret_bool(GTAVI_CALL1(m, TEXT_BLOCK_IS_LOADED, GTAVI_PLAIN, GTAVI_PN_BLOCK));
}

// The script to make a request under: the shared home of the owner-keyed calls while it is good,
// else the running script. One whose id does not read could not be known again when the request is
// given back. 0 = none at this update.
static uint64_t gtavi_pn_script(const gtavi_worker_mem* m) {
  const uint64_t* const holder = gtavi_script_holder(m);
  if (!holder) {
    return 0;
  }
  if (m->god_home_id && gtavi_thread_alive(m->god_home_thread) &&
      gtavi_thread_id(m->god_home_thread) == m->god_home_id) {
    return m->god_home_thread;
  }
  return gtavi_thread_alive(holder[1]) && gtavi_thread_id(holder[1]) ? holder[1] : 0;
}

// Request and delete run under the names' own script, not under the shared home: any other
// owner-keyed call can move that one while our script still holds the entry.
static uint64_t gtavi_pn_call(gtavi_worker_mem* m, int native, uint64_t script) {
  uint64_t* const holder = gtavi_script_holder(m);
  const uint64_t running = holder[1];
  m->world_call.args[0] = GTAVI_PN_BLOCK;
  holder[1] = script;
  const uint64_t ret = gtavi_invoke(m, native, 1, GTAVI_PLAIN);
  holder[1] = running;
  return ret;
}

// Names looked up before the block came in were cached as misses: drop them, so the rows ask again.
static void gtavi_pn_clear_misses(gtavi_worker_mem* m) {
  for (uint32_t i = 0; i < GTAVI_TEXT_SLOTS; ++i) {
    if (m->text_cache[i].state == 2) {
      m->text_cache[i].hash = 0;
      m->text_cache[i].state = 0;
      m->pn_misses_cleared++;
    }
  }
}

// The script our request was made under has ended, or another one has its place: the entry went
// with it. An id that does not read says neither.
static int gtavi_pn_owner_gone(const gtavi_worker_mem* m) {
  const uint32_t id = gtavi_thread_id(m->pn_thread);
  return !gtavi_thread_alive(m->pn_thread) || (id && id != m->pn_owner);
}

// Our request goes: deleted once, under the script it was made under. While that script cannot be
// told or the holder is missing, the request stays ours and the next update tries again.
static void gtavi_pn_let_go(gtavi_worker_mem* m) {
  if (!m->pn_ours || !gtavi_script_holder(m) || !gtavi_thread_alive(m->pn_thread) ||
      gtavi_thread_id(m->pn_thread) != m->pn_owner) {
    return;
  }
  m->pn_ours = 0;
  gtavi_pn_call(m, GTAVI_N_TEXT_BLOCK_DELETE, m->pn_thread);
  m->pn_deletes++;
  m->pn_after = gtavi_pn_loaded(m);
  m->pn_release_end = m->pn_after ? GTAVI_PN_END_HELD : GTAVI_PN_END_DELETED;
}

// The names are no longer wanted. Those already shown stay.
static void gtavi_pn_release(gtavi_worker_mem* m) {
  m->pn_state = GTAVI_PN_S_IDLE;
  m->pn_wait = 0;
  gtavi_pn_let_go(m);
}

// The names are shown now: marked in this update or the one before (rows are drawn after the
// holder's step).
static int gtavi_pn_shown(const gtavi_worker_mem* m) {
  return m->pn_ui_tick && m->tick_count + 1 - m->pn_ui_tick <= 1u;
}

// A page that shows part or paint names is open. Without a mark from the ticks before, it is a new
// visit: it asks for the names again even after a Turn Off All.
GTAVI_SHARED void gtavi_pn_mark(gtavi_worker_mem* m) {
  if (m->pn_state == GTAVI_PN_S_GAVE_UP && !m->pn_ui_tick &&
      !gtavi_all_off_selects(m, GTAVI_RELEASE_STOP)) {
    m->pn_state = GTAVI_PN_S_IDLE;
  }
  m->pn_ui_tick = m->tick_count + 1;
}

// The game's text block is held while the menu or the Quick Wheel shows part or paint names (marked
// within GTAVI_PN_LINGER ticks), and asked for only while they show. It is let go when they are
// left, when the menu or wheel closes, on Turn Off All and when unloading. After Turn Off All it is
// not asked for again until they are left or closed. If the game has it loaded for itself, it is
// used as it is, never requested or deleted by us.
GTAVI_SHARED void gtavi_worker_part_names(gtavi_worker_mem* m) {
  if (!m->pn_enabled) {
    return;
  }
  // Before the block's own state is read: a block in now may be another script's.
  if (m->pn_ours && gtavi_pn_owner_gone(m)) {
    m->pn_ours = 0;
    m->pn_release_end = GTAVI_PN_END_REHOMED;
    if (m->pn_state != GTAVI_PN_S_GAVE_UP) {
      m->pn_state = GTAVI_PN_S_IDLE;
      m->pn_wait = 0;
    }
  }
  if (gtavi_all_off_selects(m, GTAVI_RELEASE_STOP)) {
    gtavi_pn_release(m);
    // Also when nothing was held: a list may still ask later in this tick.
    m->pn_state = GTAVI_PN_S_GAVE_UP;
    if (!gtavi_pn_shown(m)) {
      m->pn_ui_tick = 0;  // the pages were left before the stop: their next visit asks again
    }
    return;
  }
  const int natives = GTAVI_NAT(m, TEXT_BLOCK_REQUEST) && GTAVI_NAT(m, TEXT_BLOCK_IS_LOADED) &&
                      GTAVI_NAT(m, TEXT_BLOCK_DELETE);
  const int shown = m->core.state.open || m->core.state.wheel;
  const int want = natives && !m->release_all && shown && m->pn_ui_tick &&
                   m->tick_count + 1 - m->pn_ui_tick <= GTAVI_PN_LINGER;
  if (!want) {
    gtavi_pn_release(m);
    return;
  }
  if (m->pn_ours && (m->pn_state == GTAVI_PN_S_IDLE || m->pn_state == GTAVI_PN_S_GAVE_UP)) {
    gtavi_pn_let_go(m);  // still owed from an update without the script holder
    return;
  }
  switch (m->pn_state) {
    case GTAVI_PN_S_IDLE: {
      if (!gtavi_pn_shown(m)) {
        return;  // just left: the linger only keeps a request already made
      }
      if (gtavi_pn_loaded(m)) {
        m->pn_state = GTAVI_PN_S_OTHER;
        m->pn_others++;
        gtavi_pn_clear_misses(m);
        return;
      }
      const uint64_t script = gtavi_pn_script(m);
      if (!script) {
        m->pn_refused++;  // no script to ask under at this update: the next one looks again
        if (++m->pn_wait >= GTAVI_PN_WAIT_TICKS) {
          m->pn_state = GTAVI_PN_S_GAVE_UP;
        }
        return;
      }
      m->pn_requests++;
      if (!gtavi_ret_bool(gtavi_pn_call(m, GTAVI_N_TEXT_BLOCK_REQUEST, script))) {
        m->pn_refused++;  // final for this visit (the request holds nothing on a 0)
        m->pn_state = GTAVI_PN_S_GAVE_UP;
        return;
      }
      m->pn_ours = 1;
      m->pn_thread = script;
      m->pn_owner = gtavi_thread_id(script);
      m->pn_wait = 0;
      m->pn_state = GTAVI_PN_S_WAITING;
      return;
    }
    case GTAVI_PN_S_WAITING:
      if (gtavi_pn_loaded(m)) {
        m->pn_load_ticks = m->pn_wait + 1;
        m->pn_state = GTAVI_PN_S_LOADED;
        gtavi_pn_clear_misses(m);
      } else if (++m->pn_wait >= GTAVI_PN_WAIT_TICKS) {
        m->pn_timeouts++;
        gtavi_pn_release(m);
        m->pn_state = GTAVI_PN_S_GAVE_UP;
      }
      return;
    case GTAVI_PN_S_OTHER:
      if (!gtavi_pn_loaded(m)) {
        m->pn_state = GTAVI_PN_S_IDLE;  // the other holder let go: our own request next tick
      }
      return;
    default:
      return;
  }
}

// Paint names (names_rt_enabled). The paint pages and pinned paint rows use the same request as the
// part lists. A page that shows paint names marks the block as wanted; the block is kept for
// GTAVI_PN_LINGER ticks after the last mark. Such pages are
// GTAVI_PAINT_PAGE_FIRST..GTAVI_PAINT_PAGE_LAST, Spawn Options and the Saved Builds pages, without
// the Quick Wheel over them; a pinned paint row marks it when its name is asked
// (gtavi_paint_game_name). When the menu and the wheel are both closed the mark ends before the
// holder runs, so the block goes on that same tick, and opening another page afterwards finds no
// old mark.
static int gtavi_paint_page_showing(const gtavi_menu_state* st) {
  if (!st->open || st->wheel || st->depth < 1 || st->depth > GTAVI_MENU_MAX_DEPTH) {
    return 0;
  }
  const gtavi_menu_page* top = st->stack[st->depth - 1].page;
  return top &&
         ((top->id >= GTAVI_PAINT_PAGE_FIRST && top->id <= GTAVI_PAINT_PAGE_LAST) ||
          top->id == GTAVI_PAINT_PAGE_SPAWN_OPTIONS || top->id == GTAVI_PAINT_PAGE_SAVED_BUILDS ||
          top->id == GTAVI_PAINT_PAGE_SAVED_BUILD);
}

// The Quick Wheel, Favorites or Arrange Favorites.
static int gtavi_pins_showing(const gtavi_menu_state* st) {
  if (st->wheel) {
    return 1;
  }
  if (!st->open || st->depth < 1 || st->depth > GTAVI_MENU_MAX_DEPTH) {
    return 0;
  }
  const gtavi_menu_page* top = st->stack[st->depth - 1].page;
  return top && (top->id == 0xf000u || top->id == 0xf100u);
}

#if GTAVI_WITH_NAMES_SAMPLE
static uint8_t gtavi_names_rt_loaded(gtavi_worker_mem* m, uint32_t table, uint8_t bit) {
  return gtavi_ret_bool(GTAVI_CALL1(m, TEXT_BLOCK_IS_LOADED, GTAVI_PLAIN, table)) ? bit : 0;
}

// The text cache's answer for a key at the sample: a fresh read only when the key is not cached.
// No bit is not a miss: the lookup may have waited for the budget or a retry.
static uint8_t gtavi_names_rt_gave(gtavi_worker_mem* m, uint32_t key, uint8_t bit) {
  const char* t = gtavi_worker_label_text(m, key);
  return t ? bit : 0;
}

// The readout's residency sample: is-loaded of idb_vehiclemod and the three Studio tables, and one
// key of each Studio table, read only (no block is requested or deleted here).
static void gtavi_names_rt_sample(gtavi_worker_mem* m) {
  if (!GTAVI_NAT(m, TEXT_BLOCK_IS_LOADED)) {
    return;
  }
  uint8_t r = GTAVI_NAMES_RT_R_SAMPLED;
  r |= gtavi_names_rt_loaded(m, GTAVI_PN_BLOCK, GTAVI_NAMES_RT_R_VEHICLEMOD);
  r |= gtavi_names_rt_loaded(m, GTAVI_NAMES_RT_TABLE_CLOTHING, GTAVI_NAMES_RT_R_CLOTHING);
  r |= gtavi_names_rt_loaded(m, GTAVI_NAMES_RT_TABLE_COSMETIC, GTAVI_NAMES_RT_R_COSMETIC);
  r |= gtavi_names_rt_loaded(m, GTAVI_NAMES_RT_TABLE_SHOP_MENU, GTAVI_NAMES_RT_R_SHOP_MENU);
  r |= gtavi_names_rt_gave(m, GTAVI_NAMES_RT_KEY_CLOTHING, GTAVI_NAMES_RT_R_CLOTHING_KEY);
  r |= gtavi_names_rt_gave(m, GTAVI_NAMES_RT_KEY_COSMETIC, GTAVI_NAMES_RT_R_COSMETIC_KEY);
  r |= gtavi_names_rt_gave(m, GTAVI_NAMES_RT_KEY_SHOP_MENU, GTAVI_NAMES_RT_R_SHOP_MENU_KEY);
  m->names_rt_resident = r;
  if (m->names_rt_samples != 0xffffu) {
    m->names_rt_samples++;
  }
}
#endif

GTAVI_SHARED void gtavi_worker_names_rt(gtavi_worker_mem* m) {
  if (!m->names_rt_enabled || m->release_all) {
    return;
  }
  if (!m->core.state.open && !m->core.state.wheel) {
    // A closed menu keeps its stack: a mark left fresh here would hold the block again on a
    // reopen at the root, within the linger.
    m->pn_ui_tick = 0;
  } else if (gtavi_paint_page_showing(&m->core.state)) {
    gtavi_pn_mark(m);
  }
#if GTAVI_WITH_NAMES_SAMPLE
  // Keep an opening sample on the next tick, after the cache refresh and
  // with a fresh lookup budget.
  const uint32_t phase = m->tick_count % GTAVI_NAMES_RT_PERIOD;
  const int opening = m->core.state.open && m->text_was_open != 1;
  if ((phase == 0 && !opening) || (phase == 1 && m->text_opened)) {
    gtavi_names_rt_sample(m);
  }
#endif
}

// The paint names: the game's text for `key`, or NULL (not on, no key, or no text yet: the row
// shows the baked or numbered name and asks again on a later frame). Each lookup is counted. A
// pinned row's lookup marks the block as wanted. The game is asked only while a page that shows
// paint names, or Favorites or the wheel, is open (elsewhere only the cache is): every pin is
// resolved again when the list of favorites changes, on any page. In Favorites a pinned palette
// color is looked up off screen too.
const char* gtavi_paint_game_name(void* user, uint32_t key) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !m->names_rt_enabled || !key) {
    return 0;
  }
  const int pins = gtavi_pins_showing(&m->core.state);
  if (pins && !m->release_all) {
    gtavi_pn_mark(m);
  }
  const uint32_t budget = m->text_budget;
  const int showing = pins || gtavi_paint_page_showing(&m->core.state);
  if (!showing) {
    m->text_budget = 0;
  }
  const char* t = gtavi_worker_label_text(m, key);  // NULL for the engine's "" too
  if (!showing) {
    m->text_budget = budget;
  }
  if (t) {
    m->names_rt_resolved++;
  } else {
    m->names_rt_fallback++;
  }
  return t;
}
