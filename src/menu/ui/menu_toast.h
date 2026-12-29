// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/blob_linkage.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Toasts: short messages beside the menu about a result (Pinned, Saved, Failed: timed out). They
// stay visible when the menu is closed.
// - Only a result is worth a toast, never navigation or a value being adjusted. SUCCESS only when
//   the feature reports success: a request is not a result.
// - The same kind and text while still shown refreshes the toast and counts it ("x2"); it never
//   stacks.
// - At most GTAVI_TOASTS at once. When full, the oldest of the lowest kind goes, so an error
//   outlives an info.
// - They expire by the clock the worker supplies (gtavi_menu_core_set_time), so the scene changes
//   only when a toast comes or goes, not every frame.
//
// The player chooses On / Important (warnings and errors) / Off (Appearance > Behaviour). Every
// toast is also kept in a short history (Settings > Recent Notifications), whatever that choice and
// even when there was no room for it.

#define GTAVI_TOASTS 3
#define GTAVI_TOAST_TEXT 56
#define GTAVI_TOAST_LOG 16  // history entries (newest kept; a repeat of the newest counts)

enum {
  GTAVI_TOAST_INFO = 0,
  GTAVI_TOAST_SUCCESS,
  GTAVI_TOAST_WARN,
  GTAVI_TOAST_ERROR,
};

#define GTAVI_TOAST_F_READ 1u         // keep visible for GTAVI_TOAST_MS_READ (6 s)
#define GTAVI_TOAST_F_RESTORE_ALL 2u  // superseded when a newer grouped result replaces this batch
#define GTAVI_TOAST_F_LOG_ONLY 4u     // record in history without taking a live slot

typedef struct {
  uint32_t seq;      // 0 = empty slot; otherwise unique and increasing
  uint32_t born_ms;  // last shown (refreshed by a duplicate)
  uint8_t kind;       // GTAVI_TOAST_*
  uint8_t count;      // 1, or how many identical toasts it absorbed
  uint8_t formatted;  // text has already passed through its locale key
  uint8_t flags;      // GTAVI_TOAST_F_*
  char text[GTAVI_TOAST_TEXT];
} gtavi_toast;

// One history entry: the toast as it was pushed, stamped by the same clock.
typedef struct {
  uint32_t ms;    // last pushed (a repeat of the newest entry restamps it)
  uint8_t kind;   // GTAVI_TOAST_*
  uint8_t count;  // 1, or how many identical toasts in a row it absorbed (99 at most)
  uint16_t formatted;  // text has already passed through its locale key
  char text[GTAVI_TOAST_TEXT];
} gtavi_toast_entry;

typedef struct gtavi_toasts {
  gtavi_toast q[GTAVI_TOASTS];  // oldest first
  uint32_t next_seq;
  uint32_t generation;  // bumps when the visible set changes
  // Free-running insertion cursor: a repeat changes the revision, not the entry's identity.
  // Index the ring modulo GTAVI_TOAST_LOG, including after a clear or uint32_t wrap.
  gtavi_toast_entry log[GTAVI_TOAST_LOG];
  uint32_t log_head;
  uint32_t log_count;
  uint32_t log_rev;
} gtavi_toasts;

// Shown for 3 s (warnings and errors 5 s; longer or multi-part results 6 s).
#define GTAVI_TOAST_MS 3000u
#define GTAVI_TOAST_MS_LONG 5000u
#define GTAVI_TOAST_MS_READ 6000u

// gtavi_toast_push: queue a toast and record it in the history. Returns 1 when added, 0 when it
// refreshed an identical one, -1 on bad input or when everything shown outranks it (it is still
// recorded in the history then).
// gtavi_toast_expire: drop expired toasts; returns 1 when something expired.

static inline GTAVI_OUTLINE int gtavi_toast_eq_(const char* a, const char* b) {
  int i = 0;
  for (; i < GTAVI_TOAST_TEXT - 1 && a[i] && b[i]; ++i) {
    if (a[i] != b[i]) {
      return 0;
    }
  }
  return i == GTAVI_TOAST_TEXT - 1 || a[i] == b[i];
}

static inline GTAVI_OUTLINE void gtavi_toast_remove_(gtavi_toasts* t, int i) {
  for (int j = i; j + 1 < GTAVI_TOASTS; ++j) {  // field copies: no memcpy in the freestanding blob
    gtavi_toast* d = &t->q[j];
    const gtavi_toast* s = &t->q[j + 1];
    d->seq = s->seq;
    d->born_ms = s->born_ms;
    d->kind = s->kind;
    d->count = s->count;
    d->formatted = s->formatted;
    d->flags = s->flags;
    for (int k = 0; k < GTAVI_TOAST_TEXT; ++k) {
      d->text[k] = s->text[k];
    }
  }
  t->q[GTAVI_TOASTS - 1].seq = 0;
}

static inline GTAVI_OUTLINE void gtavi_toast_text_copy_(char* d, const char* s) {
  int k = 0;
  for (; k < GTAVI_TOAST_TEXT - 1 && s[k]; ++k) {
    d[k] = s[k];
  }
  while (k > 0 && ((unsigned char)s[k] & 0xc0u) == 0x80u) {
    --k;
  }
  d[k] = 0;
}

// The history entry `i` places back from the newest (0 = newest), or NULL past the last one.
static inline const gtavi_toast_entry* gtavi_toast_log_at(const gtavi_toasts* t, uint32_t i) {
  if (!t || i >= t->log_count || t->log_count > GTAVI_TOAST_LOG) {
    return 0;
  }
  return &t->log[(t->log_head + GTAVI_TOAST_LOG - 1u - i) % GTAVI_TOAST_LOG];
}

static inline void gtavi_toast_log_clear(gtavi_toasts* t) {
  if (t) {
    t->log_rev++;
    t->log_count = 0;
  }
}

static inline const gtavi_toast_entry* gtavi_toast_log_(gtavi_toasts* t, uint32_t now_ms, int kind,
                                                        const char* text, int formatted) {
  t->log_rev++;
  gtavi_toast_entry* last = (gtavi_toast_entry*)gtavi_toast_log_at(t, 0);
  if (last && last->kind == kind && last->formatted == formatted &&
      gtavi_toast_eq_(last->text, text)) {
    last->ms = now_ms;
    if (last->count < 99) {
      last->count++;
    }
    return last;
  }
  gtavi_toast_entry* e = &t->log[t->log_head % GTAVI_TOAST_LOG];
  e->ms = now_ms;
  e->kind = (uint8_t)kind;
  e->count = 1;
  e->formatted = (uint16_t)formatted;
  gtavi_toast_text_copy_(e->text, text);
  t->log_head++;
  if (t->log_count < GTAVI_TOAST_LOG) {
    t->log_count++;
  }
  return e;
}

static inline void gtavi_toast_drop_flag(gtavi_toasts* t, uint8_t flag) {
  if (!t || !flag) {
    return;
  }
  int changed = 0;
  for (int i = 0; i < GTAVI_TOASTS;) {
    if (!t->q[i].seq) {
      break;
    }
    if (t->q[i].flags & flag) {
      gtavi_toast_remove_(t, i);
      changed = 1;
    } else {
      ++i;
    }
  }
  if (changed) {
    t->generation++;
  }
}

static inline int gtavi_toast_push_(gtavi_toasts* t, uint32_t now_ms, int kind,
                                    const char* text, int formatted, uint8_t flags) {
  if (!t || !text || !text[0] || kind < GTAVI_TOAST_INFO || kind > GTAVI_TOAST_ERROR) {
    return -1;
  }
  const gtavi_toast_entry* logged = gtavi_toast_log_(t, now_ms, kind, text, formatted);
  if (flags & GTAVI_TOAST_F_LOG_ONLY) {
    return 1;
  }
  int used = 0;
  for (int i = 0; i < GTAVI_TOASTS; ++i) {
    if (!t->q[i].seq) {
      break;
    }
    ++used;
    if (t->q[i].kind == kind && t->q[i].formatted == formatted && t->q[i].flags == flags &&
        gtavi_toast_eq_(t->q[i].text, logged->text)) {
      t->q[i].born_ms = now_ms;  // a repeat refreshes it instead of stacking a copy
      if (t->q[i].count < 99) {
        t->q[i].count++;
      }
      t->generation++;
      return 0;
    }
  }
  if (used == GTAVI_TOASTS) {
    // Full: the oldest of the lowest kind gives way (only if it ranks no higher than this one).
    int victim = -1;
    for (int i = 0; i < GTAVI_TOASTS; ++i) {
      if (victim < 0 || t->q[i].kind < t->q[victim].kind) {
        victim = i;
      }
    }
    if (t->q[victim].kind > kind) {
      return -1;  // everything shown matters more
    }
    gtavi_toast_remove_(t, victim);
    used--;
  }
  gtavi_toast* n = &t->q[used];
  n->seq = ++t->next_seq ? t->next_seq : ++t->next_seq;
  n->born_ms = now_ms;
  n->kind = (uint8_t)kind;
  n->count = 1;
  n->formatted = (uint8_t)formatted;
  n->flags = flags;
  for (int k = 0; k < GTAVI_TOAST_TEXT; ++k) {
    n->text[k] = logged->text[k];
    if (!logged->text[k]) {
      break;
    }
  }
  t->generation++;
  return 1;
}

static inline int gtavi_toast_push(gtavi_toasts* t, uint32_t now_ms, int kind, const char* text) {
  return gtavi_toast_push_(t, now_ms, kind, text, 0, 0);
}

static inline int gtavi_toast_push_formatted(gtavi_toasts* t, uint32_t now_ms, int kind,
                                             const char* text) {
  return gtavi_toast_push_(t, now_ms, kind, text, 1, 0);
}

static inline int gtavi_toast_push_formatted_flags(gtavi_toasts* t, uint32_t now_ms, int kind,
                                                   const char* text, uint8_t flags) {
  return gtavi_toast_push_(t, now_ms, kind, text, 1, flags);
}

// A newer result can supersede a live notice. Keep the history intact.
static inline GTAVI_OUTLINE void gtavi_toast_dismiss(gtavi_toasts* t, const char* text) {
  for (int i = 0; text && i < GTAVI_TOASTS && t->q[i].seq; ++i) {
    if (!t->q[i].formatted && gtavi_toast_eq_(t->q[i].text, text)) {
      gtavi_toast_remove_(t, i);
      t->generation++;
      return;
    }
  }
}

static inline int gtavi_toast_expire(gtavi_toasts* t, uint32_t now_ms) {
  if (!t) {
    return 0;
  }
  int changed = 0;
  for (int i = 0; i < GTAVI_TOASTS;) {
    const gtavi_toast* q = &t->q[i];
    if (!q->seq) {
      break;
    }
    const uint32_t life = (q->flags & GTAVI_TOAST_F_READ) ? GTAVI_TOAST_MS_READ
                          : q->kind >= GTAVI_TOAST_WARN   ? GTAVI_TOAST_MS_LONG
                                                          : GTAVI_TOAST_MS;
    if ((uint32_t)(now_ms - q->born_ms) >= life) {
      gtavi_toast_remove_(t, i);
      changed = 1;
    } else {
      ++i;
    }
  }
  if (changed) {
    t->generation++;
  }
  return changed;
}

#ifdef __cplusplus
}
#endif
