// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Names in the game's own language: a text label's hash is looked up in the game, cleaned for
// display and kept in a small cache. Lookups are limited per tick, so a name can take a few frames.

#include "menu/core/worker_internal.h"
#include "menu/ui/menu_catalog.h"  // GTAVI_CATALOG_KEY: gtavi_text_fold writes a catalog sort key

#include "menu/core/worker_catalog_link.h"

// --- Runtime display names. ---

// Copy game text for display: the engine's inline codes ("~b~", "~s~", "~INPUT_JUMP~" ...) are
// dropped, "~n~" (a line break) becomes one space, runs of spaces collapse and the ends are trimmed
// (stunt challenge texts otherwise show raw "~b~"). Truncated to cap - 1 bytes without cutting a
// UTF-8 sequence. Returns the length written (0 for NULL or an empty result).
uint32_t gtavi_text_clean(char* out, uint32_t cap, const char* src) {
  uint32_t n = 0;
  uint32_t i = 0;
  if (!out || !cap) {
    return 0;
  }
  while (src && src[i] && n < cap - 1) {
    if (src[i] == '~') {
      uint32_t j = i + 1;
      while (src[j] && src[j] != '~' && j - i <= 32) {
        ++j;
      }
      if (src[j] == '~') {  // a complete code
        const int newline = j == i + 2 && (src[i + 1] == 'n' || src[i + 1] == 'N');
        if (newline && n && out[n - 1] != ' ') {
          out[n++] = ' ';
        }
        i = j + 1;
        continue;
      }
    }
    const char c = src[i++];
    if (c == ' ' && (!n || out[n - 1] == ' ')) {
      continue;  // collapse runs and trim the start
    }
    out[n++] = c;
  }
  if (src && src[i] && ((unsigned char)src[i] & 0xc0) == 0x80) {
    // Stopped for room inside a UTF-8 sequence: drop its bytes already copied, lead byte included.
    while (n > 0 && ((unsigned char)out[n - 1] & 0xc0) == 0x80) {
      --n;
    }
    if (n > 0 && ((unsigned char)out[n - 1] & 0x80)) {
      --n;
    }
  }
  while (n && out[n - 1] == ' ') {
    --n;
  }
  out[n] = 0;
  return n;
}

static void gtavi_text_cache_clear(gtavi_worker_mem* m) {
  for (uint32_t i = 0; i < GTAVI_TEXT_SLOTS; ++i) {
    m->text_cache[i].hash = 0;
    m->text_cache[i].state = 0;
  }
  m->text_next = 0;
}

// What on the screen shows names (text_was_open): 1 the list menu, 2 the Quick Wheel, 0 neither.
static int gtavi_text_surface(const gtavi_worker_mem* m) {
  return m->core.state.open ? 1 : m->core.state.wheel ? 2 : 0;
}
// Whether the menu, or the wheel from a closed menu, has just opened, while the names from before
// are still cached.
static int gtavi_text_opening(const gtavi_worker_mem* m) {
  const int now = gtavi_text_surface(m), was = m->text_was_open;
  return now && was != now && was != -now && !(now == 2 && was == 1);
}

static gtavi_text_slot* gtavi_text_cached(gtavi_worker_mem* m, uint32_t hash) {
  // A page can ask for a name before this update's text tick. Clear the cache here, once. The minus
  // sign tells the catalog that the menu has just opened. While the menu is closed the cache stays,
  // for the HUD.
  if (gtavi_text_opening(m)) {
    gtavi_text_cache_clear(m);
    m->text_was_open = -gtavi_text_surface(m);
  }
  for (uint32_t i = 0; i < GTAVI_TEXT_SLOTS; ++i) {
    if (m->text_cache[i].hash == hash) {
      return &m->text_cache[i];
    }
  }
  return 0;
}

// A slot for a new name. The rows keep pointers to the names they were given until the scene is
// built from them, so a slot given out in this update is not used again before the next one. NULL
// when all are taken.
static gtavi_text_slot* gtavi_text_free_slot(gtavi_worker_mem* m) {
  for (uint32_t i = 0; i < GTAVI_TEXT_SLOTS; ++i) {
    const uint32_t k = m->text_next++ % GTAVI_TEXT_SLOTS;
    if (!((m->text_given[k / 32u] >> (k % 32u)) & 1u)) {
      return &m->text_cache[k];
    }
  }
  return 0;
}
static const char* gtavi_text_give(gtavi_worker_mem* m, const gtavi_text_slot* s) {
  const uint32_t k = (uint32_t)(s - m->text_cache);
  m->text_given[k / 32u] |= 1u << (k % 32u);
  return s->text;
}

// A missed name reads as an empty string. The bytes after its terminator hold a retry flag and the
// tick of the first miss.
enum {
  GTAVI_TEXT_RETRY_TICKS = 12,
  GTAVI_TEXT_RETRY_FLAG = 1,
  GTAVI_TEXT_MISS_TICK = 4,
};
_Static_assert(GTAVI_TEXT_LEN >= GTAVI_TEXT_MISS_TICK + sizeof(uint32_t), "retry fits a text slot");

static int gtavi_text_retry_due(const gtavi_text_slot* s, uint32_t tick) {
  if (s->state != 2 || !s->text[GTAVI_TEXT_RETRY_FLAG]) {
    return 0;
  }
  uint32_t missed_at;
  __builtin_memcpy(&missed_at, s->text + GTAVI_TEXT_MISS_TICK, sizeof(missed_at));
  return tick - missed_at >= GTAVI_TEXT_RETRY_TICKS;
}

// One engine lookup against the tick's budget: 0 when the budget is spent (asked again on a later
// frame: the provider page asks every frame it is visible).
static int gtavi_text_ask(gtavi_worker_mem* m, uint32_t hash, const char** src) {
  if (!m->text_budget) {
    return 0;
  }
  m->text_budget--;
  m->text_lookups++;
  uint64_t ctx = 0xffffffff00000000ull;  // fresh every call: the callee writes it
  *src = gtavi_game_text(m->text_fn, &ctx, hash);
  return 1;
}

#if GTAVI_WITH_NAMES_RT
// The lookup used while the paint names are collected (names_rt.h).
int gtavi_worker_text_fetch(gtavi_worker_mem* m, uint32_t hash, char* out, uint32_t cap) {
  const char* src;
  if (!m->text_fn || !hash || !gtavi_text_ask(m, hash, &src)) {
    return -1;
  }
  return (int)gtavi_text_clean(out, cap, src);
}
#endif

const char* gtavi_worker_label_text(gtavi_worker_mem* m, uint32_t hash) {
  if (!m || !m->text_fn || !hash) {
    return 0;
  }
  gtavi_text_slot* s = gtavi_text_cached(m, hash);
  const int retry = s != 0;
  if (s) {
    if (s->state == 1) {
      return gtavi_text_give(m, s);
    }
    if (!gtavi_text_retry_due(s, m->tick_count)) {
      return 0;
    }
  }
  if (!s) {
    s = m->text_budget ? gtavi_text_free_slot(m) : 0;
  }
  const char* src;
  if (!s || !gtavi_text_ask(m, hash, &src)) {
    return 0;
  }
  s->hash = hash;
  const uint32_t n = gtavi_text_clean(s->text, GTAVI_TEXT_LEN, src);
  s->state = n ? 1 : 2;  // "" is the engine's miss value
  if (!n) {
    m->text_misses++;
    s->text[GTAVI_TEXT_RETRY_FLAG] = (char)!retry;
    if (!retry) {
      __builtin_memcpy(s->text + GTAVI_TEXT_MISS_TICK, &m->tick_count, sizeof(m->tick_count));
    }
  }
  if (n && GTAVI_CATALOG_LINKED) gtavi_catalog_name_resolved(hash, s->text);
  return n ? gtavi_text_give(m, s) : 0;
}

GTAVI_SHARED uint32_t gtavi_street_label(const gtavi_worker_mem* m, uint32_t road) {
  uint32_t label = 0;
  if (road && m->street_label_fn && gtavi_player_ped_ptr(m)) {
    gtavi_rd32_at(gtavi_game_street_label(m->street_label_fn, road), &label);
  }
  return label;
}

// Settled: a name was found, or the second try missed too. Not settled: the lookup budget is spent,
// or this was only the first miss.
int gtavi_worker_label_ready(gtavi_worker_mem* m, uint32_t hash) {
  if (!m || !m->text_fn || !hash || gtavi_worker_label_text(m, hash)) {
    return 1;
  }
  const gtavi_text_slot* s = gtavi_text_cached(m, hash);
  return s && !s->text[GTAVI_TEXT_RETRY_FLAG];
}

GTAVI_SHARED int gtavi_worker_search_label_ready(gtavi_worker_mem* m, uint32_t hash) {
  if (!m) return 1;
  // A place's id is its label hash. Keep the names of the rows now on the screen cached while more
  // matches load; each takes at most one slot.
  for (uint32_t n = 0; n < m->scene.row_count; ++n) {
    const uint32_t next = m->text_cache[m->text_next % GTAVI_TEXT_SLOTS].hash;
    if (!next) break;
    uint32_t i = 0;
    while (i < m->scene.row_count && m->scene.rows[i].id != next) ++i;
    if (i == m->scene.row_count) break;
    ++m->text_next;
  }
  return gtavi_worker_label_ready(m, hash);
}

static void gtavi_sort_fold(uint8_t* key, const char* text) {
  uint32_t i = 0;
  for (; text && text[i] && i < GTAVI_CATALOG_KEY; ++i) {
    const char c = text[i];
    key[i] = (uint8_t)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
  }
  for (; i < GTAVI_CATALOG_KEY; ++i) {
    key[i] = 0;
  }
}

int gtavi_worker_sort_key(gtavi_worker_mem* m, uint32_t hash, uint8_t* key) {
  if (!m || !m->text_fn) {
    return -1;
  }
  if (!hash) {
    return 0;
  }
  const gtavi_text_slot* const hit = gtavi_text_cached(m, hash);
  if (hit) {
    // A name that was missing on the page can be there by the next pass of the search.
    if (gtavi_text_retry_due(hit, m->tick_count) && !gtavi_worker_label_ready(m, hash)) {
      return 0;
    }
    if (hit->state == 1) {
      gtavi_sort_fold(key, hit->text);
      return 1;
    }
    return hit->text[GTAVI_TEXT_RETRY_FLAG] ? GTAVI_CATALOG_SORT_RETRY : 2;
  }
  const char* src;
  if (!gtavi_text_ask(m, hash, &src)) {
    return 0;
  }
  m->sort_lookups++;
  char display[GTAVI_TEXT_LEN];
  if (!gtavi_text_clean(display, sizeof(display), src)) {
    m->text_misses++;
    return 2;
  }
  gtavi_sort_fold(key, display);
  return 1;
}

#if GTAVI_WITH_NAMES_RT
// Whether the game's text tables are in another language than at the last look that gave one. The
// number is 0 before the game has loaded any: not known yet, so no change. While it changes
// language, the game keeps the old number until the old tables are out.
static int gtavi_text_language_changed(gtavi_worker_mem* m) {
  const uint32_t language =
      m->text_lang_addr ? *(const volatile uint32_t*)(uintptr_t)m->text_lang_addr : 0u;
  if (!language || language == m->text_language) {
    return 0;
  }
  m->text_language = language;
  return 1;
}
#endif

// Names made before an opening or a change of the game's language may be stale. Both are seen here,
// once a tick and before the rows.
GTAVI_SHARED void gtavi_worker_text_tick(gtavi_worker_mem* m) {
  m->text_budget = GTAVI_TEXT_PER_TICK;
  for (uint32_t i = 0; i < GTAVI_TEXT_SLOTS / 32u; ++i) {
    m->text_given[i] = 0;  // the last update's scene has its own copies
  }
  m->text_opened = m->core.state.open && m->text_was_open != 1;
  int stale = gtavi_text_opening(m);
#if GTAVI_WITH_NAMES_RT
  const int changed = gtavi_text_language_changed(m);
  if (m->text_opened || changed) m->text_opens++;
  stale |= changed;
#endif
  if (stale) gtavi_text_cache_clear(m);
  m->text_was_open = gtavi_text_surface(m);
}
