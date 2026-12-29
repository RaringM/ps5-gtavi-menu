// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "menu/core/worker_internal.h"

// --- Daemon-served catalogs (contract in menu_dcat.h). ---

// A new seq, never 0 and never one the daemon already answered, stored last.
static uint32_t gtavi_dcat_publish(gtavi_worker_mem* m) {
  gtavi_dcat_req* r = &m->dcat.req;
  r->version = GTAVI_DCAT_VERSION;
  uint32_t seq = r->seq + 1u;
  while (!seq || seq == m->dcat.resp.seq) {
    ++seq;
  }
  __atomic_store_n(&r->seq, seq, __ATOMIC_RELEASE);  // last: the daemon serves on a new seq
  m->dcat_ask_tick = m->tick_count ? m->tick_count : 1u;
  return seq;
}

#if GTAVI_WITH_NAMES_RT
// Every wardrobe key reads one way in a language, so the learned names stay right until the game
// loads another. Two languages can share a name, so no name can stand in for this.
static int learn_reset_due(const gtavi_worker_mem* m) {
  return m->learn_state != GTAVI_DCAT_LEARN_S_OFF && m->learn_state != GTAVI_DCAT_LEARN_S_REFUSED &&
         m->text_language != m->learn_language;
}
#endif

uint32_t gtavi_dcat_ask(void* user, uint32_t catalog, uint32_t kind, uint32_t group,
                        const char* query, uint32_t start, uint32_t prefer) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return 0;
  }
#if GTAVI_WITH_NAMES_RT
  if (m->names_rt_enabled && catalog == GTAVI_DCAT_WARDROBE && kind == GTAVI_DCAT_KIND_ENTRIES &&
      query && *query) {
    // The browser retries each tick. Never ask against the old store. Keep a selected hit
    // pending through the partial results until the player moves or the pass finishes.
    const gtavi_menu_level* lv = gtavi_menu_cur(&m->core.state);
    const gtavi_dcat_learn_window* w = &m->dcat_learn;
    const int resetting = m->learn_resets && (w->req.flags & GTAVI_DCAT_LEARN_RESET);
    if (learn_reset_due(m) ||
        (resetting &&
         (__atomic_load_n(&w->resp.seq, __ATOMIC_ACQUIRE) != w->req.seq ||
          w->resp.version != GTAVI_DCAT_VERSION || w->resp.status != GTAVI_DCAT_S_OK)) ||
        (lv && lv->pending_id && m->learn_resets && m->learn_state != GTAVI_DCAT_LEARN_S_DONE)) {
      return 0;
    }
  }
#endif
  gtavi_dcat_req* r = &m->dcat.req;
  r->catalog = catalog;
  r->kind = kind;
  r->group = group;
  r->start = start;
  r->prefer = prefer;
  uint32_t i = 0;
  for (; query && query[i] && i + 1 < GTAVI_DCAT_QUERY; ++i) {
    r->query[i] = query[i];
  }
  for (; i < GTAVI_DCAT_QUERY; ++i) {
    r->query[i] = 0;
  }
  return gtavi_dcat_publish(m);
}

uint32_t gtavi_dcat_ask_ids(void* user, uint32_t catalog, const uint64_t* ids, uint32_t n) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !ids || n == 0 || n > GTAVI_DCAT_IDS) {
    return 0;
  }
  gtavi_dcat_req* r = &m->dcat.req;
  r->catalog = catalog;
  r->kind = GTAVI_DCAT_KIND_IDS;
  r->group = n;
  r->start = 0;
  r->prefer = 0;
  for (uint32_t i = 0; i < GTAVI_DCAT_QUERY; ++i) {
    const uint32_t k = i / 8u;
    r->query[i] = k < n ? (char)(uint8_t)(ids[k] >> (8u * (i % 8u))) : 0;  // little-endian u64s
  }
  return gtavi_dcat_publish(m);
}

const gtavi_dcat_resp* gtavi_dcat_page(const void* user, uint32_t seq) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !seq || m->dcat.req.seq != seq ||
      __atomic_load_n(&m->dcat.resp.seq, __ATOMIC_ACQUIRE) != seq ||
      m->dcat.resp.version != GTAVI_DCAT_VERSION) {
    return 0;  // another version's answer is never read (gtavi_dcat_unavailable says why)
  }
  return &m->dcat.resp;
}

const char* gtavi_dcat_unavailable(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m) {
    return "Not in this build";
  }
  // Every answer carries the daemon's version, so one of another version stays visible.
  if (m->dcat.resp.seq && m->dcat.resp.version != GTAVI_DCAT_VERSION) {
    return "Catalog service out of date";
  }
  if (m->dcat.req.seq && m->dcat.resp.seq != m->dcat.req.seq && m->dcat_ask_tick &&
      m->tick_count - m->dcat_ask_tick >= GTAVI_DCAT_WAIT_TICKS) {
    return "Catalog service not running";
  }
  return 0;
}

#if GTAVI_WITH_NAMES_RT
// --- Wardrobe names by key (names_rt): visible rows' text, the learning pass for Search. ---

const char* gtavi_dcat_key_text(void* user, uint32_t key) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && m->names_rt_enabled && key ? gtavi_worker_label_text(m, key) : 0;
}

int gtavi_dcat_key_settled(void* user, uint32_t key) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return !m || !m->names_rt_enabled || !key || gtavi_worker_label_ready(m, key);
}

uint32_t gtavi_dcat_key_epoch(const void* user, int* enabled) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  *enabled = m && m->names_rt_enabled;
  return m ? m->text_opens : 0u;
}

// A reset invalidates even a partial pass. Refresh once more when names settle, never per batch.
uint32_t gtavi_dcat_search_revision(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !m->names_rt_enabled) {
    return 0;
  }
  return m->learn_resets * 2u +
         (learn_reset_due(m) ? 2u : m->learn_state == GTAVI_DCAT_LEARN_S_DONE);
}

uint32_t gtavi_dcat_learn_progress(const void* user, uint32_t* learned, uint32_t* missed,
                                   uint32_t* total) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const gtavi_dcat_learn_resp* r = m ? &m->dcat_learn.resp : 0;
  const int have = r && r->seq && r->version == GTAVI_DCAT_VERSION && r->status == GTAVI_DCAT_S_OK;
  *learned = have ? r->learned : 0u;
  *missed = have ? r->missed : 0u;
  *total = have ? r->total : 0u;
  return m && m->names_rt_enabled ? m->learn_state : GTAVI_DCAT_LEARN_S_OFF;
}

// The results gathered so far go to the daemon; the next answer says which keys follow.
static void learn_publish(gtavi_worker_mem* m, uint32_t flags) {
  gtavi_dcat_learn_req* r = &m->dcat_learn.req;
  r->version = GTAVI_DCAT_VERSION;
  r->catalog = GTAVI_DCAT_WARDROBE;
  r->flags = flags;
  if (flags & GTAVI_DCAT_LEARN_RESET) {
    r->n = 0;
    r->used = 0;
  }
  uint32_t seq = r->seq + 1u;
  while (!seq || seq == m->dcat_learn.resp.seq) {
    ++seq;
  }
  __atomic_store_n(&r->seq, seq, __ATOMIC_RELEASE);  // last: the daemon serves on a new seq
  m->learn_ask_tick = m->tick_count ? m->tick_count : 1u;
  m->learn_pos = 0;
}

// An opening not yet answered with a retry (learn_check) stays due in the new pass.
static void learn_restart(gtavi_worker_mem* m) {
  m->learn_language = m->text_language;
  m->learn_done_ticks = 0;
  m->learn_start_tick = m->tick_count;
  m->learn_state = GTAVI_DCAT_LEARN_S_RUNNING;
  learn_publish(m, GTAVI_DCAT_LEARN_RESET);
}

// After the visible rows, from what they left of the tick's lookup budget (worker_tick.c), with the
// menu open or closed. It takes no hold on the text tables it reads: a key whose table is out is
// missed. It stops for good at release_all. Out of line: inlined into the tick body, it changed the
// inliner's choices there and cost about 9 KB of code.
GTAVI_SHARED __attribute__((noinline)) void gtavi_dcat_learn_tick(gtavi_worker_mem* m) {
  if (!m->names_rt_enabled) {
    return;
  }
  if (m->text_opened) {
    m->learn_check = 1;  // kept until the pass is done
  }
  if (m->release_all || !m->text_fn || m->learn_state == GTAVI_DCAT_LEARN_S_REFUSED) {
    return;
  }
  if (m->learn_state == GTAVI_DCAT_LEARN_S_OFF) {
    learn_restart(m);
    return;
  }
  gtavi_dcat_learn_window* w = &m->dcat_learn;
  const uint32_t seq = w->req.seq;
  if (__atomic_load_n(&w->resp.seq, __ATOMIC_ACQUIRE) != seq) {
    if (m->tick_count - m->learn_ask_tick >= GTAVI_DCAT_WAIT_TICKS) {
      m->learn_state = GTAVI_DCAT_LEARN_S_SILENT;
    }
    return;
  }
  if (w->resp.version != GTAVI_DCAT_VERSION || w->resp.status != GTAVI_DCAT_S_OK) {
    m->learn_state = GTAVI_DCAT_LEARN_S_REFUSED;
    return;
  }
  if (m->learn_state == GTAVI_DCAT_LEARN_S_SILENT) {
    m->learn_state = GTAVI_DCAT_LEARN_S_RUNNING;
  }
  char text[GTAVI_DCAT_LEARN_TEXT + 1u];
  if (learn_reset_due(m)) {
    m->learn_resets++;
    learn_restart(m);
    return;
  }
  if (m->learn_check && m->learn_state == GTAVI_DCAT_LEARN_S_DONE) {
    m->learn_check = 0;  // one more round for an opening, however many keys it misses
    if (w->resp.missed) {
      m->learn_state = GTAVI_DCAT_LEARN_S_RUNNING;
      w->req.n = 0;
      w->req.used = 0;
      learn_publish(m, GTAVI_DCAT_LEARN_RETRY);
      return;
    }
  }
  if (!w->resp.n) {
    if (m->learn_state != GTAVI_DCAT_LEARN_S_DONE) {
      m->learn_state = GTAVI_DCAT_LEARN_S_DONE;
      m->learn_done_ticks = m->tick_count - m->learn_start_tick;
    }
    return;
  }
  if (m->learn_pos == 0) {
    w->req.n = 0;  // a new batch: the daemon has taken the last one
    w->req.used = 0;
  }
  int full = 0;
  while (m->learn_pos < w->resp.n && m->learn_pos < GTAVI_DCAT_LEARN_KEYS) {
    const uint32_t key = w->resp.keys[m->learn_pos];
    const uint32_t room = GTAVI_DCAT_LEARN_BYTES - w->req.used;
    if (room < 5u + GTAVI_DCAT_LEARN_TEXT && w->req.n) {
      full = 1;  // the rest wait for the next request
      break;
    }
    const int n = gtavi_worker_text_fetch(m, key, text, sizeof(text));
    if (n < 0) {
      break;  // the tick's budget is spent
    }
    m->learn_lookups++;
    uint8_t* o = w->req.buf + w->req.used;
    o[0] = (uint8_t)key;
    o[1] = (uint8_t)(key >> 8);
    o[2] = (uint8_t)(key >> 16);
    o[3] = (uint8_t)(key >> 24);
    o[4] = (uint8_t)n;
    for (int k = 0; k < n; ++k) {
      o[5 + k] = (uint8_t)text[k];
    }
    w->req.used += 5u + (uint32_t)n;
    w->req.n++;
    m->learn_pos++;
  }
  if (full || m->learn_pos >= w->resp.n) {
    learn_publish(m, 0);
  }
}
#endif
