// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"

#define GTAVI_AR_KEEP (GTAVI_WITH_ANIM_REG ? GTAVI_AR_MAX : 1u)
#define GTAVI_AR_NAME_SLOTS GTAVI_AR_NAMES  // names and clips serve the catalog in every build
#define GTAVI_AR_CLIP_SLOTS GTAVI_AR_CLIPS

// --- Animation registry: the game's list of animation dictionaries. ---
// Names and clips are read from a dictionary only while the worker holds a request on it (between
// its own REQUEST_ANIM_DICT and REMOVE_ANIM_DICT), because otherwise the game may unload it.

static uint32_t gtavi_ar_hash[GTAVI_AR_KEEP];
static uint32_t gtavi_ar_slot[GTAVI_AR_KEEP];
static uint16_t gtavi_ar_nclips[GTAVI_AR_KEEP];  // clips + 1 (0 = unknown)
static uint8_t gtavi_ar_stat[GTAVI_AR_KEEP];     // GTAVI_AR_E_*
static char gtavi_ar_names[GTAVI_AR_NAME_SLOTS][GTAVI_AR_NAME_LEN];
static uint32_t gtavi_ar_name_hash[GTAVI_AR_NAME_SLOTS];  // 0 = free
static uint32_t gtavi_ar_name_next;
static uint32_t gtavi_ar_clip_hash[GTAVI_AR_CLIP_SLOTS];
static float gtavi_ar_clip_sec[GTAVI_AR_CLIP_SLOTS];
static char gtavi_ar_clip_name[GTAVI_AR_CLIP_SLOTS][GTAVI_AR_CLIP_NAME];
static uint64_t gtavi_ar_entries;  // pool entry array of the snapshot's header
static uint64_t gtavi_ar_bitmap;
static uint32_t gtavi_ar_reads;  // guarded reads this tick (scan budget)

// The scan's loads: a load that was made counts against the tick's budget.
static int gtavi_ar_counted(int made) {
  gtavi_ar_reads += (uint32_t)made;
  return made;
}

static int gtavi_ar_rd64(uint64_t p, uint64_t* v) {
  return gtavi_ar_counted(gtavi_rd64_at(p, v));
}

static int gtavi_ar_rd32(uint64_t p, uint32_t* v) {
  return gtavi_ar_counted(gtavi_rd32_at(p, v));
}

static int gtavi_ar_rd16(uint64_t p, uint32_t* v) {
  return gtavi_ar_counted(gtavi_rd16_at(p, v));
}

// A {char*, u16 length} string: copied into out (cut to cap - 1), hashed over at most
// GTAVI_AR_NAME_READ bytes after skipping `skip` leading bytes and dropping a trailing `suffix`.
// Returns the hash, and 0 when it cannot be read.
static uint32_t gtavi_ar_string(uint64_t at, char* out, uint32_t cap, const char* prefix,
                                const char* suffix) {
  uint64_t p = 0;
  uint32_t len = 0;
  out[0] = 0;
  if (!gtavi_ar_rd64(at, &p) || !gtavi_ar_rd16(at + 8, &len) || len == 0 ||
      len > GTAVI_AR_NAME_READ || !gtavi_rd_range(p, len)) {
    return 0;
  }
  char buf[GTAVI_AR_NAME_READ + 1];
  for (uint32_t i = 0; i < len; ++i) {
    buf[i] = *(const volatile char*)(uintptr_t)(p + i);
  }
  gtavi_ar_reads += len;
  buf[len] = 0;
  uint32_t b = 0;
  uint32_t e = len;
  uint32_t pl = 0;
  while (prefix && prefix[pl]) {
    pl++;
  }
  if (pl && len > pl) {
    uint32_t k = 0;
    while (k < pl && buf[k] == prefix[k]) {
      k++;
    }
    if (k == pl) {
      b = pl;
    }
  }
  uint32_t sl = 0;
  while (suffix && suffix[sl]) {
    sl++;
  }
  if (sl && e - b > sl) {
    uint32_t k = 0;
    while (k < sl && buf[e - sl + k] == suffix[k]) {
      k++;
    }
    if (k == sl) {
      e -= sl;
    }
  }
  uint32_t n = 0;
  for (uint32_t i = b; i < e && n + 1 < cap; ++i) {
    out[n++] = buf[i];
  }
  out[n] = 0;
  return gtavi_joaat(buf + b, e - b);
}

static const char* gtavi_ar_name_find(uint32_t hash) {
  if (!hash) {
    return 0;
  }
  for (uint32_t i = 0; i < GTAVI_AR_NAME_SLOTS; ++i) {
    if (gtavi_ar_name_hash[i] == hash) {
      return gtavi_ar_names[i];
    }
  }
  return 0;
}

static int gtavi_ar_bound(const gtavi_worker_mem* m) {
  return m->ar_store_addr && m->native_lock_fn && m->native_unlock_fn && m->native_mutex_addr &&
         GTAVI_NAT(m, REQUEST_ANIM_DICT) && GTAVI_NAT(m, HAS_ANIM_DICT_LOADED) &&
         GTAVI_NAT(m, REMOVE_ANIM_DICT);
}

const char* gtavi_anim_reg_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_ar_bound(m) || !m->ar_snapshot_on) {
    return "Not in this build";
  }
  return 0;
}

int gtavi_anim_reg_refresh(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || gtavi_anim_reg_unavailable(m) || m->ar_state == GTAVI_AR_SCANNING) {
    return 0;
  }
  m->ar_state = GTAVI_AR_SCANNING;
  m->ar_fail = GTAVI_AR_F_NONE;
  m->ar_next = 0;
  m->ar_slots = 0;
  m->ar_registered = 0;
  m->ar_resident = 0;
  m->ar_listed = 0;
  m->ar_dropped = 0;
  m->ar_scan_ticks = 0;
  m->ar_queue_n = 0;  // queued reads belong to the old listing
  return 1;
}

void gtavi_anim_reg_info_get(const void* user, gtavi_anim_reg_info* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  *out = (gtavi_anim_reg_info){0};
  if (!m) {
    return;
  }
  out->state = m->ar_state;
  out->generation = m->ar_gen;
  out->fail = m->ar_fail;
  out->registered = m->ar_registered;
  out->resident = m->ar_resident;
  out->listed = m->ar_listed;
  out->dropped = m->ar_dropped;
  out->scanned = m->ar_next;
  out->slots = m->ar_slots;
}

static int gtavi_ar_valid(const gtavi_worker_mem* m, uint32_t gen, int32_t i) {
  return m && m->ar_state == GTAVI_AR_READY && gen == m->ar_gen && i >= 0 &&
         (uint32_t)i < m->ar_listed;
}

int gtavi_anim_reg_dict_get(const void* user, uint32_t gen, int32_t i, gtavi_anim_reg_dict* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!gtavi_ar_valid(m, gen, i)) {
    return 0;
  }
  out->hash = gtavi_ar_hash[i];
  out->name = gtavi_ar_name_find(gtavi_ar_hash[i]);
  out->clips = gtavi_ar_nclips[i] ? (int32_t)gtavi_ar_nclips[i] - 1 : -1;
  out->status = gtavi_ar_stat[i];
  if (out->name && out->status != GTAVI_AR_E_READING) {
    out->status = GTAVI_AR_E_NAMED;  // known from an earlier snapshot
  }
  return 1;
}

int gtavi_anim_reg_name(void* user, uint32_t gen, int32_t i) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!gtavi_ar_valid(m, gen, i) || m->release_all) {
    return 0;
  }
  const uint8_t st = gtavi_ar_stat[i];
  if (gtavi_ar_name_find(gtavi_ar_hash[i]) || st == GTAVI_AR_E_QUEUED || st == GTAVI_AR_E_READING) {
    return 1;
  }
  if (st == GTAVI_AR_E_REFUSED || st == GTAVI_AR_E_TIMEOUT) {
    return 0;  // tried this snapshot
  }
  const uint32_t cap = sizeof(m->ar_queue) / sizeof(m->ar_queue[0]);
  if (m->ar_queue_n >= cap) {
    // Full: the oldest request gives way (the menu asks again for rows still shown).
    const int32_t old = m->ar_queue[0];
    if (old >= 0 && (uint32_t)old < m->ar_listed && gtavi_ar_stat[old] == GTAVI_AR_E_QUEUED) {
      gtavi_ar_stat[old] = GTAVI_AR_E_UNNAMED;
    }
    for (uint32_t k = 1; k < cap; ++k) {
      m->ar_queue[k - 1] = m->ar_queue[k];
    }
    m->ar_queue_n = cap - 1;
  }
  m->ar_queue[m->ar_queue_n++] = i;
  gtavi_ar_stat[i] = GTAVI_AR_E_QUEUED;
  return 1;
}

int gtavi_anim_reg_open(void* user, uint32_t gen, int32_t i) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!gtavi_ar_valid(m, gen, i) || m->release_all) {
    return 0;
  }
  if (m->ar_open == i && m->ar_open_gen == gen) {
    return 1;  // listed, or being read
  }
  if (m->ar_job_kind == GTAVI_AR_JOB_CLIPS) {
    return 0;  // one clip listing at a time
  }
  m->ar_open = i;
  m->ar_open_gen = gen;
  m->ar_clip_n = -1;
  m->ar_clip_total = 0;
  return 1;
}

int gtavi_anim_reg_clips(const void* user, uint32_t gen, int32_t i, gtavi_anim_reg_clip* out,
                         int max) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!gtavi_ar_valid(m, gen, i) || m->ar_open != i || m->ar_open_gen != gen || m->ar_clip_n < 0 ||
      m->ar_clips_dict != gtavi_ar_hash[i]) {
    return -1;
  }
  int n = 0;
  for (; n < m->ar_clip_n && n < max; ++n) {
    out[n].hash = gtavi_ar_clip_hash[n];
    out[n].name = gtavi_ar_clip_name[n][0] ? gtavi_ar_clip_name[n] : 0;
    out[n].seconds = gtavi_ar_clip_sec[n];
  }
  return n;
}

int gtavi_anim_reg_play_on(void* user, uint32_t target, uint32_t gen, int32_t i, int32_t c,
                           int loop) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!gtavi_ar_valid(m, gen, i) || m->ar_open != i || m->ar_open_gen != gen || c < 0 ||
      c >= m->ar_clip_n || m->release_all || m->anim_state != GTAVI_ANIM_IDLE) {
    return 0;
  }
  gtavi_anim_reg_fill.flags = loop ? 1u : 0u;
  gtavi_anim_reg_fill.ends = loop ? GTAVI_ANIM_ENDS_LOOP : GTAVI_ANIM_ENDS_SELF;
  m->ar_reg_loop = loop ? 1u : 0u;
  return gtavi_anim_begin(m, GTAVI_ANIM_ENTRY_REGISTRY, gtavi_ar_hash[i], gtavi_ar_clip_hash[c], target);
}

int gtavi_anim_reg_play(void* user, uint32_t gen, int32_t i, int32_t c, int loop) {
  return gtavi_anim_reg_play_on(user, 0, gen, i, c, loop);
}

// One scan tick: validate the header on the first, then occupied slots until the read budget.
static void gtavi_ar_scan(gtavi_worker_mem* m) {
  const uint64_t s = m->ar_store_addr;
  if (m->ar_next == 0 && m->ar_slots == 0) {
    uint32_t init = 0;
    uint32_t slots = 0, stride = 0, cap = 0, used = 0, reg = 0;
    uint64_t ent = 0, bm = 0;
    if (!gtavi_rd_range(s + GTAVI_CS_INIT_OFF, 1)) {
      m->ar_state = GTAVI_AR_FAILED;
      m->ar_fail = GTAVI_AR_F_HEADER;
      return;
    }
    init = *(const volatile uint8_t*)(uintptr_t)(s + GTAVI_CS_INIT_OFF);
    if (!init) {
      m->ar_state = GTAVI_AR_FAILED;
      m->ar_fail = GTAVI_AR_F_NOT_READY;
      return;
    }
    if (!gtavi_ar_rd32(s + GTAVI_CS_SLOTS_OFF, &slots) ||
        !gtavi_ar_rd32(s + GTAVI_CS_STRIDE_OFF, &stride) ||
        !gtavi_ar_rd32(s + GTAVI_CS_CAP_OFF, &cap) ||
        !gtavi_ar_rd32(s + GTAVI_CS_USED_OFF, &used) ||
        !gtavi_ar_rd32(s + GTAVI_CS_REGISTERED_OFF, &reg) ||
        !gtavi_ar_rd64(s + GTAVI_CS_ENTRIES_OFF, &ent) ||
        !gtavi_ar_rd64(s + GTAVI_CS_BITMAP_OFF, &bm) || stride != GTAVI_CS_STRIDE || slots == 0 ||
        cap == 0 || used > cap || slots > GTAVI_AR_SLOTS_MAX || cap > GTAVI_AR_SLOTS_MAX) {
      m->ar_state = GTAVI_AR_FAILED;
      m->ar_fail = GTAVI_AR_F_HEADER;
      return;
    }
    const uint32_t n = slots < cap ? slots : cap;
    if (!gtavi_rd_ptr(ent, (uint64_t)n * GTAVI_CS_STRIDE) || !gtavi_rd_range(bm, (n + 7u) / 8u)) {
      m->ar_state = GTAVI_AR_FAILED;
      m->ar_fail = GTAVI_AR_F_HEADER;
      return;
    }
    gtavi_ar_entries = ent;
    gtavi_ar_bitmap = bm;
    m->ar_slots = n;
    m->ar_hdr_registered = reg;
  }
  while (m->ar_next < m->ar_slots && gtavi_ar_reads < GTAVI_AR_READS_PER_TICK) {
    const uint32_t slot = m->ar_next++;
    const uint8_t bits = *(const volatile uint8_t*)(uintptr_t)(gtavi_ar_bitmap + (slot >> 3));
    gtavi_ar_reads++;
    if (!(bits & (1u << (slot & 7u)))) {
      continue;
    }
    m->ar_registered++;
    const uint64_t e = gtavi_ar_entries + (uint64_t)slot * GTAVI_CS_STRIDE;
    uint64_t obj = 0;
    uint32_t hash = 0;
    if (!gtavi_ar_rd64(e, &obj) || !gtavi_ar_rd32(e + GTAVI_CS_ENTRY_HASH_OFF, &hash)) {
      m->ar_state = GTAVI_AR_FAILED;
      m->ar_fail = GTAVI_AR_F_READ;
      return;
    }
    if (!obj || !hash) {
      continue;  // registered, not in memory now
    }
    m->ar_resident++;
    if (m->ar_listed >= GTAVI_AR_KEEP) {
      m->ar_dropped++;
      continue;
    }
    const uint32_t k = m->ar_listed++;
    gtavi_ar_hash[k] = hash;
    gtavi_ar_slot[k] = slot;
    gtavi_ar_nclips[k] = 0;
    gtavi_ar_stat[k] = GTAVI_AR_E_UNNAMED;
  }
  if (m->ar_next >= m->ar_slots) {
    m->ar_state = GTAVI_AR_READY;
    m->ar_gen++;
    m->ar_open_gen = 0;  // nothing open in the new listing
  }
}

static void gtavi_ar_release(gtavi_worker_mem* m) {
  m->world_call.args[0] = m->ar_job_hash;
  gtavi_world_call_pinned(m, GTAVI_NAT(m, REMOVE_ANIM_DICT), 1);
  m->ar_job_kind = 0;  // no dictionary held
}

// Reads the clip map of the held dictionary through its pool entry; the worker's request keeps it
// loaded. Gives the clip count and, when `list`, the first GTAVI_AR_CLIP_SLOTS clips into the clip
// tables (hash, verified name or "", seconds). Returns the clips listed.
static uint32_t gtavi_ar_walk_clips(uint64_t buckets, uint32_t nb, int list, uint32_t* total_out) {
  uint32_t total = 0, listed = 0, visits = 0;
  for (uint32_t b = 0; b < nb && visits < GTAVI_AR_CLIP_VISITS; ++b) {
    uint64_t node = 0;
    if (!gtavi_ar_rd64(buckets + (uint64_t)b * 8u, &node)) {
      break;
    }
    while (node && visits < GTAVI_AR_CLIP_VISITS) {
      visits++;
      uint64_t key = 0, clip = 0, next = 0;
      if (!gtavi_ar_rd64(node, &key) || !gtavi_ar_rd64(node + 8u, &clip) ||
          !gtavi_ar_rd64(node + 16u, &next)) {
        break;
      }
      total++;
      if (list && listed < GTAVI_AR_CLIP_SLOTS && gtavi_rd_ptr(clip, GTAVI_CLIP_SECONDS_OFF + 4u)) {
        const uint32_t ch = (uint32_t)key;
        char* cn = gtavi_ar_clip_name[listed];
        const uint32_t got =
            gtavi_ar_string(clip + GTAVI_CLIP_NAME_OFF, cn, GTAVI_AR_CLIP_NAME, "pack:/", ".clip");
        if (got != ch) {
          cn[0] = 0;  // the clip still plays by hash; its name did not verify
        }
        uint32_t sec_bits = 0;
        float sec = 0.0f;
        if (gtavi_ar_rd32(clip + GTAVI_CLIP_SECONDS_OFF, &sec_bits)) {
          __builtin_memcpy(&sec, &sec_bits, 4);
          if (!(sec > 0.0f && sec < 3600.0f)) {
            sec = 0.0f;
          }
        }
        gtavi_ar_clip_hash[listed] = ch;
        gtavi_ar_clip_sec[listed] = sec;
        listed++;
      }
      node = next;
    }
  }
  *total_out = total;
  return listed;
}

static void gtavi_ar_read_held(gtavi_worker_mem* m) {
  const int32_t i = m->ar_job;
  const int same_gen = m->ar_job_gen == m->ar_gen && (uint32_t)i < m->ar_listed;
  uint64_t d = 0;
  uint32_t dh = 0;
  const uint64_t e = gtavi_ar_entries + (uint64_t)gtavi_ar_slot[i] * GTAVI_CS_STRIDE;
  char name[GTAVI_AR_NAME_LEN];
  name[0] = 0;
  const int ptr_ok = same_gen && gtavi_ar_rd64(e, &d) &&
                     gtavi_rd_ptr(d, GTAVI_CLIPDICT_HASH_OFF + 8u) &&
                     gtavi_ar_rd32(d + GTAVI_CLIPDICT_HASH_OFF, &dh);
  const uint32_t nh =
      ptr_ok ? gtavi_ar_string(d + GTAVI_CLIPDICT_NAME_OFF, name, sizeof(name), 0, 0) : 0;
  if (!ptr_ok || dh != m->ar_job_hash || nh != m->ar_job_hash) {
    if (!ptr_ok) {
      m->ar_ref_ptr++;
    } else if (dh != m->ar_job_hash) {
      m->ar_ref_hash++;
    } else {
      m->ar_ref_name++;
    }
    m->ar_ref_last[0] = m->ar_job_hash;
    m->ar_ref_last[1] = dh;
    m->ar_ref_last[2] = nh;
    m->ar_refused++;
    if (same_gen) {
      gtavi_ar_stat[i] = GTAVI_AR_E_REFUSED;
    }
    if (m->ar_job_kind == GTAVI_AR_JOB_CLIPS) {
      m->ar_clip_n = 0;  // nothing listed (the menu shows why from the entry's status)
    }
    return;
  }
  if (!gtavi_ar_name_find(dh)) {
    const uint32_t slot = gtavi_ar_name_next++ % GTAVI_AR_NAME_SLOTS;
    gtavi_ar_name_hash[slot] = dh;
    for (uint32_t k = 0; k < GTAVI_AR_NAME_LEN; ++k) {
      gtavi_ar_names[slot][k] = name[k];
      if (!name[k]) {
        break;
      }
    }
    m->ar_named++;
  }
  gtavi_ar_stat[i] = GTAVI_AR_E_NAMED;
  // The clip map: count always (for the row), list only for an open request.
  uint64_t buckets = 0;
  uint32_t nb = 0;
  if (!gtavi_ar_rd64(d + GTAVI_CLIPDICT_MAP_OFF, &buckets) ||
      !gtavi_ar_rd32(d + GTAVI_CLIPDICT_MAP_N_OFF, &nb) || nb > GTAVI_AR_MAP_BUCKETS ||
      (nb && !gtavi_rd_ptr(buckets, (uint64_t)nb * 8u))) {
    if (m->ar_job_kind == GTAVI_AR_JOB_CLIPS) {
      m->ar_clip_n = 0;
    }
    return;
  }
  const int list = m->ar_job_kind == GTAVI_AR_JOB_CLIPS;
  uint32_t total = 0;
  const uint32_t listed = gtavi_ar_walk_clips(buckets, nb, list, &total);
  if (list) {
    m->ar_clips_dict = m->ar_job_hash;  // the clip tables now hold this dictionary's clips
  }
  gtavi_ar_nclips[i] = (uint16_t)((total < 0xfffeu ? total : 0xfffeu) + 1u);
  if (list) {
    m->ar_clip_n = (int32_t)listed;
    m->ar_clip_total = total;
  }
}

// --- Any registered dictionary by hash (the daemon catalog's ids; contract in people.h). ---

// The registrar's slot for `hash`: GTAVI_AR_SLOT_NONE when the registrar was read through and does
// not map it (end of its chain, or an entry without a slot), GTAVI_AR_SLOT_UNREAD when the lookup
// did not finish (a guarded read failed, a bad header, a chain index out of range or too long).
#define GTAVI_AR_SLOT_NONE 0x3fffffu
#define GTAVI_AR_SLOT_UNREAD 0xffffffffu
static uint32_t gtavi_ar_slot_of(const gtavi_worker_mem* m, uint32_t hash) {
  const uint64_t s = m->ar_store_addr;
  uint64_t ents = 0, buckets = 0;
  uint32_t cap = 0, nb = 0, b = 0;
  if (!gtavi_ar_rd64(s + GTAVI_CS_REG_ENTRIES_OFF, &ents) ||
      !gtavi_ar_rd32(s + GTAVI_CS_REG_CAP_OFF, &cap) ||
      !gtavi_ar_rd64(s + GTAVI_CS_REG_BUCKETS_OFF, &buckets) ||
      !gtavi_ar_rd32(s + GTAVI_CS_REG_NBUCKETS_OFF, &nb) || !nb || nb > GTAVI_AR_SLOTS_MAX ||
      cap > GTAVI_AR_SLOTS_MAX || !gtavi_ar_rd32(buckets + (uint64_t)(hash % nb) * 4u, &b)) {
    return GTAVI_AR_SLOT_UNREAD;
  }
  for (uint32_t steps = 0; steps < 256u; ++steps) {
    if (b == 0xffffffffu) {
      return GTAVI_AR_SLOT_NONE;  // the chain ended without it
    }
    const uint64_t e = ents + (uint64_t)b * GTAVI_CS_REG_ENTRY_SIZE;
    uint32_t h = 0, v = 0;
    if (b >= cap || !gtavi_ar_rd32(e, &h) || !gtavi_ar_rd32(e + 4u, &v) ||
        !gtavi_ar_rd32(e + 8u, &b)) {
      return GTAVI_AR_SLOT_UNREAD;
    }
    if (h == hash) {
      return v & 0x3fffffu;
    }
  }
  return GTAVI_AR_SLOT_UNREAD;  // longer than any chain we expect: not a definite answer
}

int gtavi_anim_dict_open(void* user, uint32_t hash) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !hash || m->release_all || !gtavi_ar_bound(m)) {
    return 0;
  }
  if (m->ar_focus_hash == hash && (m->ar_focus_state == GTAVI_AR_FOCUS_REQUESTED ||
                                   m->ar_focus_state == GTAVI_AR_FOCUS_READY)) {
    return 1;  // reading or listed: the getter says which (a failed focus is tried again)
  }
  if (m->ar_focus_state == GTAVI_AR_FOCUS_REQUESTED) {
    m->world_call.args[0] = m->ar_focus_hash;  // another dictionary was loading: let it go
    gtavi_world_call_pinned(m, GTAVI_NAT(m, REMOVE_ANIM_DICT), 1);
  }
  m->ar_focus_hash = hash;
  m->ar_focus_fail = 0;
  m->ar_focus_wait = 0;
  m->ar_focus_slot = gtavi_ar_slot_of(m, hash);
  if (m->ar_focus_slot == GTAVI_AR_SLOT_NONE || m->ar_focus_slot == GTAVI_AR_SLOT_UNREAD) {
    m->ar_focus_state = GTAVI_AR_FOCUS_FAILED;
    if (m->ar_focus_slot == GTAVI_AR_SLOT_NONE) {
      m->ar_focus_fail = GTAVI_AR_FOCUS_F_ABSENT;
      m->ar_focus_unknown++;
    } else {
      m->ar_focus_fail = GTAVI_AR_FOCUS_F_LOOKUP;  // not an absence: opening again retries
    }
    return 1;
  }
  m->world_call.args[0] = hash;
  gtavi_world_call_pinned(m, GTAVI_NAT(m, REQUEST_ANIM_DICT), 1);
  m->ar_focus_state = GTAVI_AR_FOCUS_REQUESTED;
  return 1;
}

int gtavi_anim_dict_clips(const void* user, uint32_t hash, gtavi_anim_reg_clip* out, int max) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || hash != m->ar_focus_hash || m->ar_focus_state == GTAVI_AR_FOCUS_IDLE ||
      m->ar_focus_state == GTAVI_AR_FOCUS_REQUESTED) {
    return -1;
  }
  if (m->ar_focus_state == GTAVI_AR_FOCUS_FAILED || m->ar_clips_dict != hash) {
    return -2;
  }
  int n = 0;
  for (; n < (int)m->ar_focus_listed && n < max; ++n) {
    out[n].hash = gtavi_ar_clip_hash[n];
    out[n].name = gtavi_ar_clip_name[n][0] ? gtavi_ar_clip_name[n] : 0;
    out[n].seconds = gtavi_ar_clip_sec[n];
  }
  return n;
}

int gtavi_anim_dict_registered(const void* user, uint32_t hash) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !hash || m->release_all || !gtavi_ar_bound(m)) {
    return -1;
  }
  const uint32_t slot = gtavi_ar_slot_of(m, hash);
  return slot == GTAVI_AR_SLOT_UNREAD ? -1 : slot != GTAVI_AR_SLOT_NONE;
}

uint32_t gtavi_anim_dict_context(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  uint64_t ents = 0;
  uint32_t count = 0;
  if (!m || m->release_all || !gtavi_ar_bound(m) ||
      !gtavi_ar_rd64(m->ar_store_addr + GTAVI_CS_REG_ENTRIES_OFF, &ents) ||
      !gtavi_ar_rd32(m->ar_store_addr + GTAVI_CS_REGISTERED_OFF, &count)) {
    return 0;
  }
  const uint64_t x = ents ^ ((uint64_t)count * 0x9e3779b97f4a7c15ull) ^
                     (m->god_ped_ptr * 0xc2b2ae3d27d4eb4full) ^ (m->player_model << 1);
  const uint32_t c = (uint32_t)(x ^ (x >> 32));
  return c ? c : 1u;
}

uint32_t gtavi_anim_dict_fail(const void* user, uint32_t hash) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && hash && hash == m->ar_focus_hash && m->ar_focus_state == GTAVI_AR_FOCUS_FAILED)
             ? m->ar_focus_fail
             : 0u;
}

const char* gtavi_anim_dict_name(const void* user, uint32_t hash) {
  (void)user;
  return gtavi_ar_name_find(hash);
}

int gtavi_anim_dict_play_on(void* user, uint32_t target, uint32_t hash, int32_t c, int loop) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || hash != m->ar_focus_hash || m->ar_focus_state != GTAVI_AR_FOCUS_READY ||
      m->ar_clips_dict != hash || c < 0 || c >= (int32_t)m->ar_focus_listed || m->release_all ||
      m->anim_state != GTAVI_ANIM_IDLE) {
    return 0;
  }
  gtavi_anim_reg_fill.flags = loop ? 1u : 0u;
  gtavi_anim_reg_fill.ends = loop ? GTAVI_ANIM_ENDS_LOOP : GTAVI_ANIM_ENDS_SELF;
  m->ar_reg_loop = loop ? 1u : 0u;
  return gtavi_anim_begin(m, GTAVI_ANIM_ENTRY_DICT, hash, gtavi_ar_clip_hash[c], target);
}

int gtavi_anim_dict_is(const void* user, uint32_t target, uint32_t hash, int32_t clip) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->ar_clips_dict == hash && clip >= 0 && clip < (int32_t)m->ar_focus_listed &&
         gtavi_anim_attempt_is(m, GTAVI_ANIM_ENTRY_DICT, target, hash, gtavi_ar_clip_hash[clip]);
}

// The focus dictionary: once loaded, read through its pool entry (held by our request), verify,
// list its clips, release. One dictionary at a time, beside the snapshot's own reads.
static void gtavi_ar_focus_step(gtavi_worker_mem* m) {
  if (m->ar_focus_state != GTAVI_AR_FOCUS_REQUESTED) {
    return;
  }
  const uint32_t hash = m->ar_focus_hash;
  m->world_call.args[0] = hash;
  gtavi_world_call_pinned(m, GTAVI_NAT(m, HAS_ANIM_DICT_LOADED), 1);
  if (!(m->world_call.ret[0] & 0xff)) {
    if (++m->ar_focus_wait >= GTAVI_AR_LOAD_TICKS) {
      m->world_call.args[0] = hash;
      gtavi_world_call_pinned(m, GTAVI_NAT(m, REMOVE_ANIM_DICT), 1);
      m->ar_focus_state = GTAVI_AR_FOCUS_FAILED;
      m->ar_focus_fail = GTAVI_AR_FOCUS_F_TIMEOUT;
      m->ar_focus_timeouts++;
    }
    return;
  }
  uint64_t ents = 0, d = 0, buckets = 0;
  uint32_t dh = 0, nb = 0;
  char name[GTAVI_AR_NAME_LEN];
  name[0] = 0;
  const int ok = gtavi_ar_rd64(m->ar_store_addr + GTAVI_CS_ENTRIES_OFF, &ents) &&
                 gtavi_ar_rd64(ents + (uint64_t)m->ar_focus_slot * GTAVI_CS_STRIDE, &d) &&
                 gtavi_rd_ptr(d, GTAVI_CLIPDICT_HASH_OFF + 8u) &&
                 gtavi_ar_rd32(d + GTAVI_CLIPDICT_HASH_OFF, &dh) && dh == hash;
  if (ok) {
    if (gtavi_ar_string(d + GTAVI_CLIPDICT_NAME_OFF, name, sizeof(name), 0, 0) == hash &&
        !gtavi_ar_name_find(hash)) {
      const uint32_t slot = gtavi_ar_name_next++ % GTAVI_AR_NAME_SLOTS;
      gtavi_ar_name_hash[slot] = hash;
      for (uint32_t k = 0; k < GTAVI_AR_NAME_LEN; ++k) {
        gtavi_ar_names[slot][k] = name[k];
        if (!name[k]) {
          break;
        }
      }
    }
    uint32_t total = 0;
    m->ar_focus_listed = 0;
    if (gtavi_ar_rd64(d + GTAVI_CLIPDICT_MAP_OFF, &buckets) &&
        gtavi_ar_rd32(d + GTAVI_CLIPDICT_MAP_N_OFF, &nb) && nb <= GTAVI_AR_MAP_BUCKETS &&
        (!nb || gtavi_rd_ptr(buckets, (uint64_t)nb * 8u))) {
      m->ar_focus_listed = gtavi_ar_walk_clips(buckets, nb, 1, &total);
    }
    m->ar_focus_total = total;
    m->ar_clips_dict = hash;
    m->ar_open_gen = 0;  // the snapshot's open dictionary no longer owns the clip tables
    m->ar_focus_state = GTAVI_AR_FOCUS_READY;
  } else {
    m->ar_focus_state = GTAVI_AR_FOCUS_FAILED;
    m->ar_focus_fail = GTAVI_AR_FOCUS_F_REFUSED;  // its record did not verify (an alias?)
    m->ar_focus_refusals++;
    m->ar_refused++;
  }
  m->world_call.args[0] = hash;
  gtavi_world_call_pinned(m, GTAVI_NAT(m, REMOVE_ANIM_DICT), 1);
}

GTAVI_SHARED gtavi_job_phase gtavi_anim_reg_job_state(const gtavi_worker_mem* m) {
  if (m->ar_job_kind || m->ar_focus_state == GTAVI_AR_FOCUS_REQUESTED) {
    return GTAVI_JOB_RUNNING;
  }
  return m->ar_queue_n || m->ar_state == GTAVI_AR_SCANNING ||
                 (m->ar_open_gen && m->ar_open_gen == m->ar_gen && m->ar_clip_n < 0)
             ? GTAVI_JOB_WAITING
             : GTAVI_JOB_IDLE;
}

static void gtavi_ar_stop(gtavi_worker_mem* m) {
  if (!m->ar_store_addr) {
    return;
  }
  if (m->ar_job_kind) {
    gtavi_ar_release(m);
  }
  if (m->ar_focus_state == GTAVI_AR_FOCUS_REQUESTED) {
    m->world_call.args[0] = m->ar_focus_hash;
    gtavi_world_call_pinned(m, GTAVI_NAT(m, REMOVE_ANIM_DICT), 1);
    m->ar_focus_state = GTAVI_AR_FOCUS_IDLE;
  }
  m->ar_queue_n = 0;
  if (m->ar_state == GTAVI_AR_SCANNING) {
    m->ar_state = GTAVI_AR_IDLE;
  }
}

GTAVI_SHARED void gtavi_anim_reg_job_stop(gtavi_worker_mem* m) {
  if (m->release_all || !m->ar_store_addr) {
    return;  // retirement releases at the original point in the worker tick
  }
  if (m->ar_job_kind && m->ar_job_gen == m->ar_gen && (uint32_t)m->ar_job < m->ar_listed) {
    gtavi_ar_stat[m->ar_job] = GTAVI_AR_E_UNNAMED;
  }
  for (uint32_t i = 0; i < m->ar_queue_n; ++i) {
    const uint32_t q = (uint32_t)m->ar_queue[i];
    if (q < m->ar_listed && gtavi_ar_stat[q] == GTAVI_AR_E_QUEUED) {
      gtavi_ar_stat[q] = GTAVI_AR_E_UNNAMED;
    }
  }
  const int focus_pending = m->ar_focus_state == GTAVI_AR_FOCUS_REQUESTED;
  gtavi_ar_stop(m);
  if (focus_pending) {
    m->ar_focus_state = GTAVI_AR_FOCUS_FAILED;
    m->ar_focus_fail = GTAVI_AR_FOCUS_F_STOPPED;
  }
  if (m->ar_clip_n < 0) {
    m->ar_open_gen = 0;
  }
  m->ar_auto = 0;
}

GTAVI_SHARED void gtavi_worker_anim_reg(gtavi_worker_mem* m) {
  if (!m->ar_store_addr) {
    return;
  }
  gtavi_ar_reads = 0;
  if (m->release_all) {
    gtavi_ar_stop(m);
    return;
  }
  if (!gtavi_ar_bound(m)) {
    return;
  }
  gtavi_ar_focus_step(m);  // a catalog dictionary by hash (independent of the snapshot)
  // Diagnostic auto run (no menu page needed for the read-only observation).
  if (m->ar_auto && !m->ar_auto_done) {
    if (m->ar_state == GTAVI_AR_IDLE && m->tick_count >= GTAVI_AR_AUTO_TICK) {
      gtavi_anim_reg_refresh(m);
    } else if (m->ar_state == GTAVI_AR_READY) {
      for (uint32_t k = 0; k < GTAVI_AR_AUTO_NAMES && k < m->ar_listed; ++k) {
        gtavi_anim_reg_name(m, m->ar_gen, (int32_t)k);
      }
      if (m->ar_listed) {
        gtavi_anim_reg_open(m, m->ar_gen, 0);
      }
      m->ar_auto_done = 1;
    } else if (m->ar_state == GTAVI_AR_FAILED) {
      m->ar_auto_done = 1;
    }
  }
  if (m->ar_state == GTAVI_AR_SCANNING) {
    if (gtavi_vp_defer(m)) {
      m->ar_deferred++;
      return;
    }
    gtavi_native_lock(m);
    gtavi_ar_scan(m);
    gtavi_native_unlock(m);
    m->ar_scan_ticks++;
    if (gtavi_ar_reads > m->ar_reads_max) {
      m->ar_reads_max = gtavi_ar_reads;
    }
    return;  // reads wait for a finished listing
  }
  if (m->ar_state != GTAVI_AR_READY) {
    return;
  }
  if (m->ar_job_kind) {
    m->ar_job_wait++;
    m->world_call.args[0] = m->ar_job_hash;
    gtavi_world_call_pinned(m, GTAVI_NAT(m, HAS_ANIM_DICT_LOADED), 1);
    if (m->world_call.ret[0] & 0xff) {
      gtavi_ar_read_held(m);
      gtavi_ar_release(m);
    } else if (m->ar_job_wait >= GTAVI_AR_LOAD_TICKS) {
      m->ar_timeouts++;
      if (m->ar_job_gen == m->ar_gen && (uint32_t)m->ar_job < m->ar_listed) {
        gtavi_ar_stat[m->ar_job] = GTAVI_AR_E_TIMEOUT;
      }
      if (m->ar_job_kind == GTAVI_AR_JOB_CLIPS) {
        m->ar_clip_n = 0;
      }
      gtavi_ar_release(m);
    }
    return;
  }
  // Next job: the open dictionary's clips first, then queued names.
  int32_t i = -1;
  uint32_t kind = 0;
  if (m->ar_open_gen && m->ar_open_gen == m->ar_gen && m->ar_clip_n < 0) {
    i = m->ar_open;
    kind = GTAVI_AR_JOB_CLIPS;
  } else {
    while (m->ar_queue_n && i < 0) {
      const int32_t q = m->ar_queue[0];
      for (uint32_t k = 1; k < m->ar_queue_n; ++k) {
        m->ar_queue[k - 1] = m->ar_queue[k];
      }
      m->ar_queue_n--;
      if (q >= 0 && (uint32_t)q < m->ar_listed && gtavi_ar_stat[q] == GTAVI_AR_E_QUEUED) {
        if (gtavi_ar_name_find(gtavi_ar_hash[q])) {
          gtavi_ar_stat[q] = GTAVI_AR_E_NAMED;
        } else {
          i = q;
          kind = GTAVI_AR_JOB_NAME;
        }
      }
    }
  }
  if (i < 0) {
    return;
  }
  m->ar_job = i;
  m->ar_job_kind = kind;
  m->ar_job_gen = m->ar_gen;
  m->ar_job_hash = gtavi_ar_hash[i];
  m->ar_job_wait = 0;
  gtavi_ar_stat[i] = GTAVI_AR_E_READING;
  m->world_call.args[0] = m->ar_job_hash;
  gtavi_world_call_pinned(m, GTAVI_NAT(m, REQUEST_ANIM_DICT), 1);
}
