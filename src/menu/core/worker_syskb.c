// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "menu/core/latin_letters.h"
#include "menu/core/worker_internal.h"

// --- System keyboard ---
// The console's own text dialog, through the functions the loader resolved (sk_fn). It is opened
// and polled on this thread as the game's own helper does it (0x6f55d20, poll 0x2567fa0): a zeroed
// 96-byte parameter, a persistent UTF-16 buffer, the panel centred on 1920x1080, finished = status
// 2, a zeroed 16-byte result, then Term.
//
// It is refused while the game's own keyboard is active (a byte the game sets only after its
// successful Init) or a common dialog is in use. Abort ends only what the menu opened. A status of
// "none" before our Term means that someone else ended it (LOST).
static int gtavi_sk_bound(const gtavi_worker_mem* m) {
  return m && m->sk_enabled && m->sk_fn[GTAVI_SK_FN_INIT] && m->sk_fn[GTAVI_SK_FN_STATUS] &&
         m->sk_fn[GTAVI_SK_FN_RESULT] && m->sk_fn[GTAVI_SK_FN_TERM] &&
         m->sk_fn[GTAVI_SK_FN_ABORT] && m->sk_fn[GTAVI_SK_FN_PANEL] && m->sk_fn[GTAVI_SK_FN_USER] &&
         m->sk_active_addr;
}

int gtavi_syskb_enabled(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->sk_enabled;
}

const char* gtavi_syskb_unavailable(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !m->sk_enabled) {
    return "Not in this build";
  }
  if (!gtavi_sk_bound(m)) {
    return "System keyboard not found";
  }
  if (m->sk_state == GTAVI_SK_S_STRANDED) {
    return "Last keyboard did not close";
  }
  if (m->sk_state != GTAVI_SK_S_IDLE || m->sk_req) {
    return "Typing in progress";
  }
  return m->release_all ? "Menu is shutting down" : 0;
}

static void gtavi_sk_finish(gtavi_worker_mem* m, int32_t r) {
  m->sk_result = r;
  m->sk_result_token = m->sk_token;
}

// A malformed sequence replaces only the bad byte, so the next letter stays intact.
static void gtavi_sk_utf16(uint16_t* out, uint32_t cap, const char* text) {
  const uint8_t* p = (const uint8_t*)text;
  uint32_t n = 0;
  while (p && *p && n + 1 < cap) {
    uint32_t c = *p++;
    if (c >= 0x80u) {
      static const uint32_t least[] = {0, 0x80, 0x800, 0x10000};
      const unsigned more = c < 0xc2 || c > 0xf4 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
      c &= 0x3fu >> more;
      unsigned i = 0;
      while (i < more && (p[i] & 0xc0u) == 0x80u) {
        c = (c << 6) | (p[i++] & 0x3fu);
      }
      if (!more || i != more || c < least[more] || (c >= 0xd800 && c <= 0xdfff) || c > 0x10ffff) {
        c = '?';
      } else {
        p += more;
      }
    }
    if (c > 0xffff) {
      if (n + 2 >= cap) break;
      c -= 0x10000;
      out[n++] = (uint16_t)(0xd800u + (c >> 10));
      c = 0xdc00u + (c & 0x3ffu);
    }
    out[n++] = (uint16_t)c;
  }
  while (n < cap) out[n++] = 0;
}

uint32_t gtavi_syskb_open(void* user, const char* title, const char* initial, int digits) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || gtavi_syskb_unavailable(m)) {
    if (m && m->sk_enabled && !gtavi_sk_bound(m)) {
      m->sk_refusals++;
      gtavi_sk_finish(m, GTAVI_SK_R_REFUSED_UNBOUND);
    }
    return 0;
  }
  gtavi_sk_utf16(m->sk_text16, GTAVI_SK_MAX_UNITS + 1, initial);
  gtavi_sk_utf16(m->sk_title16, sizeof(m->sk_title16) / sizeof(m->sk_title16[0]), title);
  m->sk_digits = digits ? 1 : 0;
  m->sk_token = m->sk_token + 1 ? m->sk_token + 1 : 1;  // never 0
  m->sk_req = 1;
  m->sk_cancel = 0;
  return m->sk_token;
}

int gtavi_syskb_result(const void* user, uint32_t token, char* out, int cap) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !token || token != m->sk_token || m->sk_result_token != token) {
    return GTAVI_SK_R_NONE;
  }
  if (m->sk_result == GTAVI_SK_R_ACCEPTED && out && cap > 0) {
    int k = 0;
    for (; k < cap - 1 && m->sk_text[k]; ++k) {
      out[k] = m->sk_text[k];
    }
    out[k] = 0;
  }
  return m->sk_result;
}

void gtavi_syskb_cancel(void* user, uint32_t token) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && token && token == m->sk_token) {
    if (m->sk_req) {  // not opened yet: nothing to abort
      m->sk_req = 0;
      gtavi_sk_finish(m, GTAVI_SK_R_ABORTED);
    } else if (m->sk_state == GTAVI_SK_S_OPEN) {
      m->sk_cancel = 1;
    }
  }
}

// The reasons that pass by themselves: an earlier keyboard still closing, or the menu stopping. Not
// a stranded keyboard, which needs the menu restarted. "Not found" and "Not in this build" leave
// the worker idle with nothing asked, so they count as lasting.
GTAVI_SHARED int gtavi_syskb_passing(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->sk_state != GTAVI_SK_S_STRANDED &&
         (m->sk_state != GTAVI_SK_S_IDLE || m->sk_req || m->release_all);
}
#define GTAVI_SK_RC_INIT_BUSY ((int32_t)0x80bc0001)  // sceImeDialogInit: another dialog is in use
GTAVI_SHARED int gtavi_syskb_init_busy(const void* user, int settled) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (settled && (!m || m->sk_state != GTAVI_SK_S_IDLE || m->sk_req ||
                  m->sk_result != GTAVI_SK_R_INIT_FAILED)) {
    return 0;
  }
  return m->sk_rc_init == GTAVI_SK_RC_INIT_BUSY;
}
int gtavi_syskb_status(const void* user, char* buf, int cap) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!buf || cap <= 0) {
    return 0;
  }
  const int32_t s = m ? m->sk_state : GTAVI_SK_S_IDLE;
  const int32_t r = m ? m->sk_result : GTAVI_SK_R_NONE;
  const char* text = (m && m->sk_req) || s == GTAVI_SK_S_OPEN ? "Typing on the system keyboard"
                     : s == GTAVI_SK_S_ABORTING               ? "Closing the system keyboard"
                     : s == GTAVI_SK_S_UNRESOLVED             ? "System keyboard did not close"
                     : s == GTAVI_SK_S_STRANDED               ? "System keyboard close unverified"
                     : r == GTAVI_SK_R_ACCEPTED               ? "Typed on the system keyboard"
                     : r == GTAVI_SK_R_CANCELLED              ? "Canceled"
                     : r == GTAVI_SK_R_ABORTED                ? "Closed by the menu"
                     : r == GTAVI_SK_R_REFUSED_UNBOUND        ? "System keyboard not found"
                     : r == GTAVI_SK_R_REFUSED_STOCK          ? "The game's keyboard is open"
                     : r == GTAVI_SK_R_REFUSED_BUSY           ? "Another system dialog is open"
                     : r == GTAVI_SK_R_REFUSED_USER           ? "No signed-in user"
                     : r == GTAVI_SK_R_REFUSED_PANEL          ? "System keyboard refused (panel)"
                     : r == GTAVI_SK_R_INIT_FAILED            ? "System keyboard refused to open"
                     : r == GTAVI_SK_R_RESULT_FAILED          ? "Text could not be read"
                     : r == GTAVI_SK_R_LOST                   ? "Closed by the game"
                     : r == GTAVI_SK_R_TERM_FAILED            ? "System keyboard did not close"
                                                              : "Ready";
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  gtavi_put(&w, text);
  return w.len;
}

// The accepted UTF-16 text as printable ASCII, never longer than what was typed. An accented Latin
// letter becomes its plain letter, also when the accent arrives as a character of its own. Anything
// else becomes one '?', a surrogate pair (one character) included. sk_replaced counts what changed.
static void gtavi_sk_take_text(gtavi_worker_mem* m) {
  uint32_t k = 0, o = 0;
  m->sk_replaced = 0;
  for (; k < GTAVI_SK_MAX_UNITS && m->sk_text16[k]; ++k) {
    const uint16_t u = m->sk_text16[k];
    if (u >= 0xdc00u && u <= 0xdfffu && k > 0 && m->sk_text16[k - 1] >= 0xd800u &&
        m->sk_text16[k - 1] <= 0xdbffu) {
      continue;  // the second half of a pair already written as one '?'
    }
    const int ok = u >= 0x20 && u < 0x7f;
    m->sk_replaced += ok ? 0u : 1u;
    if (o && u >= 0x300u && u <= 0x36fu) {
      continue;  // a combining accent: its letter is already written
    }
    const char plain = ok ? (char)u : gtavi_plain_latin(u);
    m->sk_text[o++] = plain ? plain : '?';
  }
  m->sk_text[o] = 0;
}

static void gtavi_sk_try_open(gtavi_worker_mem* m) {
  m->sk_req = 0;
  if (!gtavi_sk_bound(m)) {
    m->sk_refusals++;
    gtavi_sk_finish(m, GTAVI_SK_R_REFUSED_UNBOUND);
    return;
  }
  if (*(volatile const uint8_t*)(uintptr_t)m->sk_active_addr & 1u) {
    m->sk_refusals++;
    gtavi_sk_finish(m, GTAVI_SK_R_REFUSED_STOCK);
    return;
  }
  if (m->sk_fn[GTAVI_SK_FN_DIALOG_USED] &&
      (((int (*)(void))(uintptr_t)m->sk_fn[GTAVI_SK_FN_DIALOG_USED])() & 0xff)) {
    m->sk_refusals++;
    gtavi_sk_finish(m, GTAVI_SK_R_REFUSED_BUSY);
    return;
  }
  int32_t user_id = -1;
  m->sk_rc_user = ((int (*)(int32_t*))(uintptr_t)m->sk_fn[GTAVI_SK_FN_USER])(&user_id);
  m->sk_user = user_id;
  if (m->sk_rc_user != 0 || user_id < 0) {
    m->sk_refusals++;
    gtavi_sk_finish(m, GTAVI_SK_R_REFUSED_USER);
    return;
  }
  volatile uint8_t* z = m->sk_param;
  for (unsigned i = 0; i < sizeof(m->sk_param); ++i) {
    z[i] = 0;
  }
  uint8_t* const prm = m->sk_param;
  gtavi_put_u32(prm, 0x00, (uint32_t)user_id);
  // Number type for amounts, else Basic Latin (type 1: stock's choice for four of its seven text
  // modes), so the panel offers what the menu can show.
  gtavi_put_u32(prm, 0x04, m->sk_digits ? 4u : 1u);
  gtavi_put_u32(prm, 0x24, GTAVI_SK_MAX_UNITS);
  *(uint64_t*)(prm + 0x28) = (uint64_t)(uintptr_t)m->sk_text16;
  *(uint64_t*)(prm + 0x48) = (uint64_t)(uintptr_t)m->sk_title16;
  uint32_t w = 0, h = 0;
  m->sk_rc_panel =
      ((int (*)(void*, uint32_t*, uint32_t*))(uintptr_t)m->sk_fn[GTAVI_SK_FN_PANEL])(prm, &w, &h);
  m->sk_panel_w = w;
  m->sk_panel_h = h;
  if (m->sk_rc_panel != 0 || w > 1920u || h > 1080u) {
    m->sk_refusals++;
    gtavi_sk_finish(m, GTAVI_SK_R_REFUSED_PANEL);
    return;
  }
  gtavi_put_f32(prm, 0x30, (float)(960 - (int32_t)(w / 2u)));
  gtavi_put_f32(prm, 0x34, (float)(540 - (int32_t)(h / 2u)));
  m->sk_rc_init = ((int (*)(void*, void*))(uintptr_t)m->sk_fn[GTAVI_SK_FN_INIT])(prm, 0);
  if (m->sk_rc_init != 0) {
    m->sk_refusals++;
    gtavi_sk_finish(m, GTAVI_SK_R_INIT_FAILED);
    return;
  }
  m->sk_opens++;
  m->sk_zero_streak = 0;
  m->sk_state = GTAVI_SK_S_OPEN;
  m->sk_open_tick = m->tick_count;
  m->sk_abort_cause = GTAVI_SK_CAUSE_NONE;
}

// Term, and what its answer means (libSceImeDialog of firmware 12.60, function 0x1a50). It reads
// the process's controller (0x10020); without one it answers 0x80bc0107.
// - Busy (0x80bc0106) is the only answer before the cleanup (0x1a73 -> 0x1b67): the dialog is still
//   ours, and a retry addresses the same one.
// - Every other answer, errors included, frees the controller and clears 0x10020 first (0x1b39). So
//   0 and 0x80bc0107 mean released.
// - Any other error leaves the handle gone and the remote close unverified: stranded. Term is never
//   called again then, because the next one could close somebody else's dialog.
enum { GTAVI_SK_T_RELEASED = 0, GTAVI_SK_T_BUSY, GTAVI_SK_T_STRANDED };
static int gtavi_sk_term(gtavi_worker_mem* m) {
  m->sk_rc_term = ((int (*)(void))(uintptr_t)m->sk_fn[GTAVI_SK_FN_TERM])();
  m->sk_terms++;
  return (m->sk_rc_term == 0 || m->sk_rc_term == GTAVI_SK_RC_NO_DIALOG) ? GTAVI_SK_T_RELEASED
         : m->sk_rc_term == GTAVI_SK_RC_BUSY                            ? GTAVI_SK_T_BUSY
                                                                        : GTAVI_SK_T_STRANDED;
}

// A Term that did not release: busy waits for a retry; anything else strands it (held, no calls).
static void gtavi_sk_not_released(gtavi_worker_mem* m, int t) {
  if (t == GTAVI_SK_T_BUSY) {
    m->sk_unresolved++;
    m->sk_state = GTAVI_SK_S_UNRESOLVED;
    m->sk_last_term_try = m->tick_count;
  } else {
    m->sk_stranded++;
    m->sk_state = GTAVI_SK_S_STRANDED;
  }
}

GTAVI_SHARED gtavi_job_phase gtavi_syskb_job_state(const gtavi_worker_mem* m) {
  if (m->sk_state != GTAVI_SK_S_IDLE) {
    return GTAVI_JOB_RUNNING;
  }
  return m->sk_req ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_syskb_job_stop(gtavi_worker_mem* m) {
  if (!m->release_all) {
    gtavi_syskb_cancel(m, m->sk_token);
  }
}

void gtavi_worker_syskb(gtavi_worker_mem* m) {
  if (!m || !m->sk_enabled) {
    return;
  }
  if (m->sk_state == GTAVI_SK_S_IDLE) {
    if (m->sk_req) {
      if (m->release_all) {
        m->sk_req = 0;
        gtavi_sk_finish(m, GTAVI_SK_R_ABORTED);
      } else {
        gtavi_sk_try_open(m);
      }
    }
    return;
  }
  if (m->sk_state == GTAVI_SK_S_STRANDED) {
    return;  // held for retirement; nothing of ours is left to call
  }
  if (m->sk_state == GTAVI_SK_S_UNRESOLVED) {  // only after busy: the controller is still ours
    if (m->tick_count - m->sk_last_term_try >= GTAVI_SK_TERM_RETRY_TICKS) {
      m->sk_last_term_try = m->tick_count;
      const int t = gtavi_sk_term(m);
      if (t == GTAVI_SK_T_RELEASED) {
        m->sk_late_terms++;
        m->sk_state = GTAVI_SK_S_IDLE;
      } else if (t == GTAVI_SK_T_STRANDED) {
        gtavi_sk_not_released(m, t);
      }
    }
    return;
  }
  m->sk_ticks_open++;
  if (m->sk_state == GTAVI_SK_S_OPEN) {
    const int32_t cause = m->release_all ? GTAVI_SK_CAUSE_RETIRE
                          : m->sk_cancel ? GTAVI_SK_CAUSE_MENU
                          : m->tick_count - m->sk_open_tick >= GTAVI_SK_TIMEOUT_TICKS
                              ? GTAVI_SK_CAUSE_TIMEOUT
                              : GTAVI_SK_CAUSE_NONE;
    if (cause != GTAVI_SK_CAUSE_NONE) {
      m->sk_cancel = 0;
      m->sk_abort_cause = cause;
      m->sk_rc_abort = ((int (*)(void))(uintptr_t)m->sk_fn[GTAVI_SK_FN_ABORT])();
      m->sk_aborts++;
      m->sk_state = GTAVI_SK_S_ABORTING;
      m->sk_abort_tick = m->tick_count;
    }
  }
  const int32_t st = ((int (*)(void))(uintptr_t)m->sk_fn[GTAVI_SK_FN_STATUS])();
  m->sk_rc_status = st;
  m->sk_polls++;
  if (st == 2) {  // finished: read the result, then Term (as the stock poll does)
    // Zeroed as stock does (12.60 GetResult refuses, 0x80bc0032, unless bytes +4..+0xf are 0:
    // libSceImeDialog 0x19e4-0x1a2f), then outcome -1 so an untouched record never reads as
    // "accepted".
    volatile uint8_t* z = m->sk_res;
    for (unsigned i = 0; i < sizeof(m->sk_res); ++i) {
      z[i] = 0;
    }
    *(volatile int32_t*)m->sk_res = -1;
    m->sk_rc_result = ((int (*)(void*))(uintptr_t)m->sk_fn[GTAVI_SK_FN_RESULT])(m->sk_res);
    m->sk_outcome = *(const int32_t*)m->sk_res;
    int32_t r = m->sk_rc_result != 0 ? GTAVI_SK_R_RESULT_FAILED
                : m->sk_outcome == 0 ? GTAVI_SK_R_ACCEPTED
                : m->sk_outcome == 1 ? GTAVI_SK_R_CANCELLED
                : m->sk_outcome == 2 ? GTAVI_SK_R_ABORTED
                                     : GTAVI_SK_R_RESULT_FAILED;
    if (r == GTAVI_SK_R_ACCEPTED) {
      gtavi_sk_take_text(m);
      m->sk_accepts++;
    } else if (r == GTAVI_SK_R_CANCELLED) {
      m->sk_cancels++;
    }
    const int t = gtavi_sk_term(m);
    if (t != GTAVI_SK_T_RELEASED) {
      gtavi_sk_not_released(m, t);
      r = GTAVI_SK_R_TERM_FAILED;  // the text (if any) stays in sk_text, not offered as a result
    } else {
      m->sk_state = GTAVI_SK_S_IDLE;
    }
    gtavi_sk_finish(m, r);
    return;
  }
  if (st == 0) {
    // Not proof it is gone (startup, or a service 0 with the controller present): keep the buffers
    // and keep polling; past the grace, Term decides (released, none left, busy, or unresolved).
    m->sk_zero_streak++;
    m->sk_zero_max = m->sk_zero_streak > m->sk_zero_max ? m->sk_zero_streak : m->sk_zero_max;
    if (m->sk_zero_streak < GTAVI_SK_ZERO_GRACE_TICKS) {
      return;
    }
    m->sk_zero_streak = 0;
    const int t = gtavi_sk_term(m);
    if (t == GTAVI_SK_T_RELEASED) {
      m->sk_lost++;
      m->sk_state = GTAVI_SK_S_IDLE;
      gtavi_sk_finish(m, GTAVI_SK_R_LOST);
    } else if (t == GTAVI_SK_T_STRANDED) {  // (busy: still ours, keep polling)
      gtavi_sk_not_released(m, t);
      gtavi_sk_finish(m, GTAVI_SK_R_TERM_FAILED);
    }
    return;
  }
  m->sk_zero_streak = 0;
  if (m->sk_state == GTAVI_SK_S_ABORTING &&
      m->tick_count - m->sk_abort_tick >= GTAVI_SK_ABORT_TICKS) {
    // Our Abort did not finish it: Term, then hold unless it released.
    const int t = gtavi_sk_term(m);
    if (t == GTAVI_SK_T_RELEASED) {
      m->sk_state = GTAVI_SK_S_IDLE;
      gtavi_sk_finish(m, GTAVI_SK_R_ABORTED);
    } else {
      gtavi_sk_not_released(m, t);
      gtavi_sk_finish(m, GTAVI_SK_R_TERM_FAILED);
    }
  }
}
