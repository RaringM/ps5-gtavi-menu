// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Vehicle > Handling, Engine Power and Gear Limit (PPSA38500 01.002.001). Only a build with
// GTAVI_ARM_DIAG_HANDLING binds the power component. The natives are described in gameplay-params.h
// ("Vehicle > Handling").
//
// Each control is one hold. A selection belongs to the vehicle it was made in: leaving that
// vehicle, another character or a load ends it, and nothing is ever applied to another vehicle.
// k_hdl_table determines what to send and how to interpret each reading. Host tests compare
// every state and event pair with an independent model.

#include "menu/core/worker_internal.h"
#include "menu/features/vehicle/vehicle.h"

#ifndef GTAVI_HDL_RELEASE_WAIT_MAX
#define GTAVI_HDL_RELEASE_WAIT_MAX 600u  // retirement: ticks a power release waits for the flags
#endif
#ifndef GTAVI_HDL_PERIOD
#define GTAVI_HDL_PERIOD(m) ((m)->tick_count % GTAVI_HDL_RECHECK_TICKS == 0)
#endif
#ifndef GTAVI_HDL_TRACE
#define GTAVI_HDL_TRACE(m, c, state, event) ((void)0)
#endif

static const float k_hdl_power_add[GTAVI_HDL_POWER_STEPS] = {0.0f, 0.25f, 0.5f, 1.0f, 1.5f, 2.0f};

// (state, event) -> next state | outcome << 4; 0 = a pair the model never meets (every row into IDLE
// has an outcome). A row sends exactly when it enters a *_SENT state: FIRST_SENT and CHANGE_SENT
// apply, RELEASE_SENT puts the baseline back.
#define T(s, e, next, out) \
  [GTAVI_HDL_S_##s][GTAVI_HDL_E_##e] = (uint8_t)(GTAVI_HDL_S_##next | GTAVI_HDL_O_##out << 4)
// The events that every state still in charge of a vehicle answers alike. They differ only in the
// outcome when the readback shows values that are not ours (R_OTHER): `other`.
#define HELD(s, other)                                                         \
  T(s, V_GONE, IDLE, GONE), T(s, V_UNKNOWN, s, NONE), T(s, R_UNREAD, s, NONE), \
      T(s, R_OTHER, IDLE, other), T(s, GAP, QUARANTINE, UNCERTAIN), T(s, R_PARTIAL, IDLE, DROPPED)
static const uint8_t k_hdl_table[GTAVI_HDL_STATES][GTAVI_HDL_EVENTS] = {
    T(QUARANTINE, ALIAS, QUARANTINE, NONE),
    T(QUARANTINE, V_UNKNOWN, QUARANTINE, NONE),
    T(QUARANTINE, V_GONE, IDLE, GONE),
    T(IDLE, ACQUIRE, FIRST_SENT, NONE),
    T(IDLE, ACQUIRE_WAIT, IDLE, WAITING),
    T(IDLE, NO_EFFECT, IDLE, NO_EFFECT),
    T(ON, DUE, PENDING, NONE),
    T(ON, CHANGE, CHANGE_SENT, NONE),
    T(ON, CHANGE_WAIT, ON, WAITING),
    T(ON, R_OURS, ON, NONE),
    T(ON, R_OURS_WAIT, ON, NONE),
    T(ON, R_BASE, IDLE, SUPERSEDED),
    T(PENDING, DUE, PENDING, NONE),
    T(PENDING, R_OURS, RELEASE_SENT, NONE),
    T(PENDING, R_OURS_WAIT, PENDING, WAITING),
    T(PENDING, R_BASE, IDLE, AT_BASE),
    T(RETAINED, DUE, PENDING, NONE),
    T(RETAINED, R_OURS, RETAINED, NONE),
    T(RETAINED, R_OURS_WAIT, RETAINED, NONE),
    T(RETAINED, R_BASE, IDLE, RESTORED),
    T(FIRST_SENT, B_SENT, ON, CONFIRMED),
    T(FIRST_SENT, B_BASE, IDLE, REFUSED),
    T(FIRST_SENT, B_OTHER, IDLE, DROPPED),
    T(FIRST_SENT, B_UNREAD, AMB_FIRST, AMBIGUOUS),
    T(CHANGE_SENT, B_SENT, ON, CONFIRMED),
    T(CHANGE_SENT, B_PRIOR, ON, KEPT),
    T(CHANGE_SENT, B_BASE, IDLE, REFUSED),
    T(CHANGE_SENT, B_OTHER, IDLE, DROPPED),
    T(CHANGE_SENT, B_UNREAD, AMB_CHANGE, AMBIGUOUS),
    T(RELEASE_SENT, B_BASE, IDLE, RESTORED),
    T(RELEASE_SENT, B_PRIOR, RETAINED, RETAINED),
    T(RELEASE_SENT, B_OTHER, IDLE, DROPPED),
    T(RELEASE_SENT, B_UNREAD, AMB_RELEASE, AMBIGUOUS),
    T(AMB_FIRST, DUE, AMB_FIRST_DUE, NONE),
    T(AMB_FIRST, R_SENT, ON, CONFIRMED),
    T(AMB_FIRST, R_SENT_WAIT, ON, CONFIRMED),
    T(AMB_FIRST, R_BASE, IDLE, REFUSED),
    T(AMB_FIRST_DUE, DUE, AMB_FIRST_DUE, NONE),
    T(AMB_FIRST_DUE, R_SENT, RELEASE_SENT, CONFIRMED),
    T(AMB_FIRST_DUE, R_SENT_WAIT, PENDING, CONFIRMED),
    T(AMB_FIRST_DUE, R_BASE, IDLE, AT_BASE),
    T(AMB_CHANGE, DUE, AMB_CHANGE_DUE, NONE),
    T(AMB_CHANGE, R_SENT, ON, CONFIRMED),
    T(AMB_CHANGE, R_SENT_WAIT, ON, CONFIRMED),
    T(AMB_CHANGE, R_OURS, ON, KEPT),
    T(AMB_CHANGE, R_OURS_WAIT, ON, KEPT),
    T(AMB_CHANGE, R_BASE, IDLE, REFUSED),
    T(AMB_CHANGE_DUE, DUE, AMB_CHANGE_DUE, NONE),
    T(AMB_CHANGE_DUE, R_SENT, RELEASE_SENT, CONFIRMED),
    T(AMB_CHANGE_DUE, R_SENT_WAIT, PENDING, CONFIRMED),
    T(AMB_CHANGE_DUE, R_OURS, RELEASE_SENT, NONE),
    T(AMB_CHANGE_DUE, R_OURS_WAIT, PENDING, WAITING),
    T(AMB_CHANGE_DUE, R_BASE, IDLE, AT_BASE),
    T(AMB_RELEASE, DUE, AMB_RELEASE_DUE, NONE),
    T(AMB_RELEASE, R_OURS, RETAINED, RETAINED),
    T(AMB_RELEASE, R_OURS_WAIT, RETAINED, RETAINED),
    T(AMB_RELEASE, R_BASE, IDLE, RESTORED),
    T(AMB_RELEASE_DUE, DUE, AMB_RELEASE_DUE, NONE),
    T(AMB_RELEASE_DUE, R_OURS, RELEASE_SENT, NONE),
    T(AMB_RELEASE_DUE, R_OURS_WAIT, PENDING, WAITING),
    T(AMB_RELEASE_DUE, R_BASE, IDLE, RESTORED),
    HELD(ON, SUPERSEDED),
    HELD(PENDING, SUPERSEDED),
    HELD(RETAINED, DROPPED),
    HELD(AMB_FIRST, DROPPED),
    HELD(AMB_FIRST_DUE, DROPPED),
    HELD(AMB_CHANGE, DROPPED),
    HELD(AMB_CHANGE_DUE, DROPPED),
    HELD(AMB_RELEASE, DROPPED),
    HELD(AMB_RELEASE_DUE, DROPPED),
};
#undef HELD
#undef T

#define HDL_BIT(s) (1u << GTAVI_HDL_S_##s)
#define HDL_OWED (HDL_BIT(PENDING) | HDL_BIT(AMB_FIRST_DUE) | HDL_BIT(AMB_CHANGE_DUE) | HDL_BIT(AMB_RELEASE_DUE))
#define HDL_AMB_APPLY \
  (HDL_BIT(AMB_FIRST) | HDL_BIT(AMB_FIRST_DUE) | HDL_BIT(AMB_CHANGE) | HDL_BIT(AMB_CHANGE_DUE))
#define HDL_ONE(o) (1u << GTAVI_HDL_O_##o)
#define HDL_YIELDS (HDL_ONE(SUPERSEDED) | HDL_ONE(DROPPED) | HDL_ONE(REFUSED))

static int gtavi_hdl_bound(const gtavi_worker_mem* m, int32_t c) {
  return c == GTAVI_HDL_POWER ? m->veh_power_comp_fn && GTAVI_NAT(m, VEH_POWER_SET)
                              : m->veh_gear_comp_fn && GTAVI_NAT(m, VEH_GEAR_LIMITS_SET);
}

static int hdl_same(const gtavi_hdl_rec* a, const gtavi_hdl_rec* b) {
  return a->ptr == b->ptr && a->id == b->id && a->h[0] == b->h[0] && a->h[1] == b->h[1];
}

// The vehicle in use is r (it was resolved in this tick).
static int hdl_live_is(const gtavi_worker_mem* m, const gtavi_hdl_rec* r) {
  return m->hdl_live_kind == GTAVI_HDL_LIVE_VEH && r->ptr && hdl_same(&m->hdl_live, r);
}

// A gear range the native can take: it dereferences the component without a check. Both words are
// compared as signed: a maximum with its high bit set is below every minimum, never above it.
static int hdl_gears_ok(int32_t n, const uint32_t v[2]) {
  const int32_t hi = (int32_t)v[0], lo = (int32_t)v[1];
  return n >= 2 && n <= GTAVI_VEH_GEAR_COUNT_MAX && lo >= 0 && lo <= hi && hi < n;
}

// The control's words on r's vehicle (r checked in this tick). Engine Power: the four lanes, *aux
// the game's flags. Gear Limit: highest and lowest gear, two zero words, *aux the gear count.
// 0 = unbound, no component, or not a plausible value.
static int hdl_read(gtavi_worker_mem* m, int32_t c, const gtavi_hdl_rec* r, uint32_t v[4],
                    uint32_t* aux) {
  if (!gtavi_hdl_bound(m, c)) {
    return 0;
  }
  const int power = c == GTAVI_HDL_POWER;
  const uint8_t* comp = gtavi_game_lookup_ptr(power ? m->veh_power_comp_fn : m->veh_gear_comp_fn,
                                              r->id);
  if (!comp) {
    return 0;
  }
  if (power) {
    const volatile uint32_t* p = (const volatile uint32_t*)(comp + GTAVI_VEH_POWER_OFFSET);
    for (int i = 0; i < 4; ++i) {
      v[i] = p[i];
    }
    *aux = (*(const volatile uint32_t*)(comp + GTAVI_VEH_POWER_FLAGS_A_OFFSET) |
            *(const volatile uint32_t*)(comp + GTAVI_VEH_POWER_FLAGS_B_OFFSET)) &
           GTAVI_VEH_POWER_FLAGS_MASK;
    const float f = bits_f32(v[0]);
    return f == f && f < 1000.0f && f > -1000.0f;
  }
  *aux = *(const volatile uint32_t*)(comp + GTAVI_VEH_GEAR_COUNT_OFFSET);
  v[0] = *(const volatile uint32_t*)(comp + GTAVI_VEH_GEAR_MAX_OFFSET);
  v[1] = *(const volatile uint32_t*)(comp + GTAVI_VEH_GEAR_MIN_OFFSET);
  v[2] = v[3] = 0;
  return hdl_gears_ok((int32_t)*aux, v);
}

// Whether r is still the vehicle it was: ALIAS (the same entity and id), V_GONE or V_UNKNOWN.
static int32_t hdl_check(gtavi_worker_mem* m, const gtavi_hdl_rec* r) {
  if (!m->entity_resolver) {
    return GTAVI_HDL_E_V_UNKNOWN;
  }
  const uint8_t* e = gtavi_entity_ptr(m, r->h);
  return e && (uintptr_t)e == r->ptr && *(const uint32_t*)(e + GTAVI_ENTITY_ID_OFFSET) == r->id
             ? GTAVI_HDL_E_ALIAS
             : GTAVI_HDL_E_V_GONE;
}

// Engine Power compares lane 0 only: the native sets nothing else.
static int hdl_match(int32_t c, const uint32_t* x, const uint32_t* t) {
  return x[0] == t[0] && (c == GTAVI_HDL_POWER || x[1] == t[1]);
}

// The value step `req` asks for over `base`. 0 = nothing above that (Gear Limit only).
static int hdl_target(int32_t c, int32_t req, const uint32_t base[4], uint32_t t[2]) {
  if (c == GTAVI_HDL_POWER) {
    t[0] = f32_bits(bits_f32(base[0]) + k_hdl_power_add[req]);
    t[1] = 0;
    return 1;
  }
  const int32_t lo = (int32_t)base[1], top = req < lo ? lo : req;
  t[0] = (uint32_t)top;
  t[1] = (uint32_t)lo;
  return top < (int32_t)base[0];
}

// A reading (back = 0) or the readback right after a send (back = 1), as the model's event.
static int32_t hdl_classify(const gtavi_hdl_ctl* k, int32_t c, const uint32_t* v, int back,
                            int wait) {
  if (!v) {
    return back ? GTAVI_HDL_E_B_UNREAD : GTAVI_HDL_E_R_UNREAD;
  }
  const uint32_t* b = k->base;
  if (v[0] == b[0] && v[1] == b[1] && v[2] == b[2] && v[3] == b[3]) {
    return back ? GTAVI_HDL_E_B_BASE : GTAVI_HDL_E_R_BASE;
  }
  if (hdl_match(c, v, b)) {
    return back ? GTAVI_HDL_E_B_OTHER : GTAVI_HDL_E_R_PARTIAL;
  }
  if ((back || (HDL_AMB_APPLY >> k->state & 1u)) && hdl_match(c, v, k->sent)) {
    return back ? GTAVI_HDL_E_B_SENT : GTAVI_HDL_E_R_SENT + wait;
  }
  if (k->has_ours && hdl_match(c, v, k->ours)) {
    return back ? GTAVI_HDL_E_B_PRIOR : GTAVI_HDL_E_R_OURS + wait;
  }
  return back ? GTAVI_HDL_E_B_OTHER : GTAVI_HDL_E_R_OTHER;
}

enum { HDL_T_WARN, HDL_T_CANCELLED, HDL_T_UNKNOWN, HDL_T_UNSETTLED, HDL_T_UNAVAILABLE };
static const char* const k_hdl_names[GTAVI_HDL_COUNT] = {"Engine Power", "Gear Limit"};
static const char* const k_hdl_missed[GTAVI_HDL_COUNT] = {"Engine Power: restore not confirmed",
                                                          "Gear Limit: restore not confirmed"};

// Every one is a warning, so the warnings-only filter keeps it: a refused press, a missed release,
// a cancel. A cancel can come while another row is selected, so it names its row.
static void hdl_toast(gtavi_worker_mem* m, int32_t c, int which) {
  GTAVI_HDL_TRACE(m, c, -1, which);
  if (which != HDL_T_CANCELLED) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN,
                       which == HDL_T_WARN        ? k_hdl_missed[c]
                       : which == HDL_T_UNKNOWN   ? "Vehicle not checked. Select again."
                       : which == HDL_T_UNSETTLED ? "Not settled yet. Select again later."
                                                  : "Select again in a vehicle.");
    return;
  }
  char text[GTAVI_TOAST_TEXT];
  const gtavi_arg args[] = {
      gtavi_arg_raw(gtavi_tr(k_hdl_names[c]), GTAVI_RAW_RESOLVED_TEXT),
      gtavi_arg_raw(gtavi_tr("Canceled. Select again."), GTAVI_RAW_RESOLVED_TEXT)};
  gtavi_writer w;
  gtavi_writer_init(&w, text, sizeof(text));
  gtavi_put_fmt(&w, "{0}: {1}", args, 2);
  gtavi_worker_toast_formatted(m, GTAVI_TOAST_WARN, text);
}

static void hdl_feed(gtavi_worker_mem* m, int32_t c, int32_t ev, const uint32_t* base,
                     const uint32_t* t) {
  gtavi_hdl_ctl* const k = &m->hdl[c];
  const uint32_t row = k_hdl_table[k->state][ev];
  if (!row) {
    return;
  }
  GTAVI_HDL_TRACE(m, c, k->state, ev);
  const int32_t from = k->state, out = (int32_t)(row >> 4);
  k->state = (int32_t)(row & 15u);
  const int32_t send = k->state == GTAVI_HDL_S_RELEASE_SENT ? GTAVI_HDL_SEND_RELEASE
                       : k->state >= GTAVI_HDL_S_FIRST_SENT ? GTAVI_HDL_SEND_APPLY
                                                            : 0;
  if (send == GTAVI_HDL_SEND_APPLY) {
    if (from == GTAVI_HDL_S_IDLE) {
      k->veh = m->hdl_live;
      for (int i = 0; i < 4; ++i) {
        k->base[i] = base[i];
      }
    }
    k->sent[0] = t[0];
    k->sent[1] = t[1];
  }
  if (send == GTAVI_HDL_SEND_APPLY || ev == GTAVI_HDL_E_NO_EFFECT) {
    k->token = 0;
  }
  if (out == GTAVI_HDL_O_CONFIRMED) {
    k->ours[0] = k->sent[0];
    k->ours[1] = k->sent[1];
    k->has_ours = 1;
  }
  if (send == GTAVI_HDL_SEND_RELEASE) {
    k->sent[0] = k->base[0];
    k->sent[1] = k->base[1];
  }
  if (k->state == GTAVI_HDL_S_IDLE) {
    k->veh = (gtavi_hdl_rec){{0, 0}, 0, 0, 0};
    for (int i = 0; i < 4; ++i) {
      k->base[i] = 0;
    }
    k->ours[0] = k->ours[1] = k->sent[0] = k->sent[1] = 0;
    k->has_ours = 0;
  }
  if (out) {
    k->note = out;
    if (out == GTAVI_HDL_O_WAITING && (HDL_OWED >> from & 1u) && m->release_all &&
        k->waits < GTAVI_HDL_RELEASE_WAIT_MAX) {
      k->waits++;
    }
    if (from == GTAVI_HDL_S_RELEASE_SENT && out != GTAVI_HDL_O_RESTORED) {
      hdl_toast(m, c, HDL_T_WARN);  // one per release send that missed
    }
    if (out == GTAVI_HDL_O_DROPPED) {
      k->miss_walk = m->release_walk;
    }
  }
  if (send) {
    if (c == GTAVI_HDL_POWER) {
      GTAVI_ECALL1(m, VEH_POWER_SET, k->veh.h, GTAVI_PLAIN, k->sent[0]);
    } else {
      GTAVI_ECALL2(m, VEH_GEAR_LIMITS_SET, k->veh.h, GTAVI_PLAIN, k->sent[0], k->sent[1]);
    }
    k->sends++;
    uint32_t v[4], aux;
    const int ok = hdl_read(m, c, &k->veh, v, &aux);
    hdl_feed(m, c, hdl_classify(k, c, ok ? v : 0, 1, 0), 0, 0);
  }
}

static int32_t hdl_observe(gtavi_worker_mem* m, int32_t c, uint32_t* flags) {
  const gtavi_hdl_ctl* const k = &m->hdl[c];
  const int32_t answer = hdl_check(m, &k->veh);
  if (answer != GTAVI_HDL_E_ALIAS) {
    return answer;
  }
  uint32_t v[4], aux = 0;
  const int ok = hdl_read(m, c, &k->veh, v, &aux) &&
                 (c == GTAVI_HDL_POWER || hdl_gears_ok((int32_t)aux, k->base));
  if (c == GTAVI_HDL_POWER) {
    *flags = aux;
  }
  const int wait = c == GTAVI_HDL_POWER && aux &&
                   !(m->release_all && k->waits >= GTAVI_HDL_RELEASE_WAIT_MAX);
  return hdl_classify(k, c, ok ? v : 0, 0, wait);
}

static int hdl_reapply(const gtavi_worker_mem* m, int32_t c);

static void hdl_end(gtavi_worker_mem* m, int32_t c, int notify) {
  gtavi_hdl_ctl* const k = &m->hdl[c];
  const int cancel = notify && k->request;
  if (cancel && !m->release_all) {
    hdl_toast(m, c, HDL_T_CANCELLED);
  }
  k->sel = (gtavi_hdl_rec){{0, 0}, 0, 0, 0};
  k->request = 0;
  k->token = 0;
  k->note = cancel ? GTAVI_HDL_O_CANCELLED : GTAVI_HDL_O_NONE;
}

// A press. n is the step the row proposed (-1: none) and shown the step it showed when pressed.
// Left and Right are one step from shown; if this tick has just ended the selection, they are a
// step from Stock instead (the Quick Wheel's wrap to Stock counts as a step up). re: Cross on the
// step already shown, to apply it again.
//
// While an earlier value could not be put back yet, a new selection is refused, never queued. A
// lower step and Stock are always allowed.
static void hdl_select(gtavi_worker_mem* m, int32_t c, int re, int32_t n, int32_t shown) {
  gtavi_hdl_ctl* const k = &m->hdl[c];
  const int32_t kind = m->hdl_live_kind;
  if (k->sel.ptr && kind != GTAVI_HDL_LIVE_UNKNOWN && !hdl_live_is(m, &k->sel)) {
    hdl_end(m, c, re);  // departed: a Cross made for it is refused, a departure alone is quiet
  }
  if (n < 0) {
    return;
  }
  // The Quick Wheel's Cross cycles the row: its Stock after the last step is a step up, not a
  // choice of Stock, so it is refused like any step while the vehicle cannot be checked.
  const int wrap = !n && m->act_src == GTAVI_FIRE_WHEEL && m->act_tick + 1u == m->tick_count &&
                   m->act_id == (c == GTAVI_HDL_POWER ? 0x0435u : 0x0436u);
  if (!re && k->request != shown) {
    n = wrap ? 1 : n < shown ? 0 : n - shown;
  }
  if (!n && !re && !(wrap && kind == GTAVI_HDL_LIVE_UNKNOWN)) {
    hdl_end(m, c, 0);  // Stock, also again
    return;
  }
  if (kind == GTAVI_HDL_LIVE_UNKNOWN) {
    hdl_toast(m, c, HDL_T_UNKNOWN);
    if (!k->request) {
      k->note = GTAVI_HDL_O_UNKNOWN;
    }
    return;
  }
  n = re ? k->request : n;
  if (!n || (n == k->request && !re)) {
    return;
  }
  if (kind == GTAVI_HDL_LIVE_NONE) {
    hdl_toast(m, c, HDL_T_UNAVAILABLE);
    k->note = GTAVI_HDL_O_UNAVAILABLE;
    return;
  }
  if (k->state && !(k->state == GTAVI_HDL_S_ON && hdl_live_is(m, &k->veh))) {
    if (n < k->request) {
      hdl_end(m, c, 0);
      return;
    }
    hdl_toast(m, c, HDL_T_UNSETTLED);
    return;
  }
  k->sel = m->hdl_live;
  k->request = n;
  k->token = 1;
  k->note = GTAVI_HDL_O_NONE;
}

static void hdl_apply(gtavi_worker_mem* m, int32_t c, uint32_t flags) {
  gtavi_hdl_ctl* const k = &m->hdl[c];
  if (!hdl_live_is(m, &k->sel) || m->release_all) {
    return;
  }
  const int power = c == GTAVI_HDL_POWER;
  uint32_t read[4], t[2];
  const uint32_t* base = k->base;
  int32_t ev = GTAVI_HDL_E_CHANGE;
  if (!k->state) {
    if (!hdl_read(m, c, &m->hdl_live, read, &flags)) {
      return;
    }
    base = read;
    ev = GTAVI_HDL_E_ACQUIRE;
  }
  ev += power && flags;  // the _WAIT event
  if (!hdl_target(c, k->request, base, t)) {
    ev = GTAVI_HDL_E_NO_EFFECT;
  } else if (k->has_ours && hdl_match(c, t, k->ours)) {
    k->token = 0;
    return;
  } else if (power && !(bits_f32(t[0]) < 1000.0f && bits_f32(t[0]) > -1000.0f)) {
    k->token = 0;
    k->note = GTAVI_HDL_O_REFUSED;
    return;
  }
  hdl_feed(m, c, ev, base, t);
  if (k->state) {
    k->wanted = 0;
  }
}

static void hdl_step(gtavi_worker_mem* m, int32_t c, int retire, int toa, int gap, int re,
                     int32_t shown) {
  gtavi_hdl_ctl* const k = &m->hdl[c];
  if (toa) {
    hdl_end(m, c, 0);
  } else if (!m->release_all && !gap) {
    hdl_select(m, c, re, m->hdl_mark[c] ? m->hdl_req[c] : -1, shown);
  }
  uint32_t t[2];
  const int on_ours = k->state && hdl_same(&k->sel, &k->veh);
  const int want = !on_ours || !hdl_target(c, k->request, k->base, t);
  const int due = retire || toa || (want && !k->wanted);
  if (on_ours && want) {
    k->token = 0;
    k->note = GTAVI_HDL_O_NO_EFFECT;
  }
  k->wanted = (uint8_t)want;
  int can_change = 0;
  uint32_t flags = 0;
  if (k->state == GTAVI_HDL_S_QUARANTINE) {
    hdl_feed(m, c, hdl_check(m, &k->veh), 0, 0);
  } else if (k->state) {
    if (due) {
      hdl_feed(m, c, GTAVI_HDL_E_DUE, 0, 0);
    }
    // A missing answer never authorizes sending over the value.
    if ((HDL_OWED >> k->state & 1u) || GTAVI_HDL_PERIOD(m) ||
        (k->token && !want && hdl_live_is(m, &k->veh))) {
      const int32_t ev = hdl_observe(m, c, &flags);
      hdl_feed(m, c, ev, 0, 0);
      if (!k->state && want && k->sel.ptr && !k->token && k->note == GTAVI_HDL_O_RESTORED) {
        k->note = GTAVI_HDL_O_NO_EFFECT;
      }
      can_change = k->state == GTAVI_HDL_S_ON && !want &&
                   (ev == GTAVI_HDL_E_R_OURS || ev == GTAVI_HDL_E_R_OURS_WAIT);
    }
  }
  if (k->token && (!k->state || can_change)) {
    hdl_apply(m, c, flags);
  }
}

GTAVI_SHARED void gtavi_worker_handling(gtavi_worker_mem* m) {
  const gtavi_played_identity* const p = &m->played_identity;
  const uint64_t ped = p->coherent ? p->observed.ped : 0;
  // If another character is played, straight from one that could be verified, that is a switch: the
  // selection ends and the old vehicle is released by its record. Any other break in who is played
  // may hide a load. Neither means anything before a player was verified, or while unloading with
  // nothing held, when the player's handle is no longer fetched.
  const int moved = p->generation != m->hdl_generation && m->hdl_ped &&
                    !(m->release_all && !gtavi_hdl_held(m));
  const int gap = moved && !(ped && m->hdl_coherent && m->hdl_ped && ped != m->hdl_ped &&
                             !m->tick_gap);
  const int retire = m->release_all && !m->hdl_retired;
  const int toa = m->hdl_toa && !m->release_all;
  int need = 0, re = 0;
  int32_t shown[GTAVI_HDL_COUNT];
  for (int32_t c = 0; c < GTAVI_HDL_COUNT; ++c) {
    gtavi_hdl_ctl* const k = &m->hdl[c];
    // The row showed the selected step (written back below): a press of that same step is Cross,
    // a press only where the row offered it.
    shown[c] = k->request;
    re |= (m->hdl_mark[c] && m->hdl_req[c] == k->request && hdl_reapply(m, c)) << c;
    if (retire) {
      hdl_end(m, c, 0);
    }
    if (moved) {
      hdl_end(m, c, 1);
      if (gap && (uint32_t)(k->state - GTAVI_HDL_S_ON) <= GTAVI_HDL_S_AMB_RELEASE_DUE - GTAVI_HDL_S_ON) {
        hdl_feed(m, c, GTAVI_HDL_E_GAP, 0, 0);
      }
    }
    need |= k->request || k->state || (m->hdl_mark[c] && !toa && !m->release_all && !gap);
  }
  // The vehicle in use, once, from the sampled player. Release by record never needs it.
  m->hdl_live_kind = GTAVI_HDL_LIVE_UNKNOWN;
  if (need && ped && !m->release_all && GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) &&
      m->entity_resolver) {
    uint64_t v[2];
    gtavi_ped_vehicle(m, p->observed.h, v);
    const uint8_t* e = (v[0] || v[1]) ? gtavi_entity_ptr(m, v) : 0;
    if (!v[0] && !v[1]) {
      m->hdl_live_kind = GTAVI_HDL_LIVE_NONE;
    } else if (e && e[GTAVI_ENTITY_TYPE_OFFSET] == GTAVI_ENTITY_TYPE_VEHICLE) {
      m->hdl_live = (gtavi_hdl_rec){{v[0], v[1]}, (uintptr_t)e,
                                    *(const uint32_t*)(e + GTAVI_ENTITY_ID_OFFSET), 0};
      m->hdl_live_kind = GTAVI_HDL_LIVE_VEH;
    }
  }
  for (int32_t c = 0; c < GTAVI_HDL_COUNT; ++c) {
    hdl_step(m, c, retire, toa, gap, re >> c & 1, shown[c]);
    m->hdl_req[c] = m->hdl[c].request;  // a refused or cancelled press shows what is selected
    m->hdl_mark[c] = 0;
  }
  m->hdl_toa = 0;
  m->hdl_retired = m->release_all;
  m->hdl_generation = p->generation;
  m->hdl_coherent = p->coherent;
  if (ped) {
    m->hdl_ped = ped;
  }
  // The forward gear count of the vehicle in use, for the Gear Limit row (menu open only).
  if (!m->menu_open || !m->cur_veh_known || (!m->cur_veh[0] && !m->cur_veh[1]) ||
      !m->veh_gear_comp_fn) {
    m->hdl_gears = 0;
    return;
  }
  if (m->hdl_gears && gtavi_same_veh(m->hdl_gears_veh, m->cur_veh) &&
      m->tick_count % GTAVI_READINGS_PERIOD) {
    return;
  }
  const uint8_t* comp = (const uint8_t*)(uintptr_t)gtavi_entity_comp(
      m, m->cur_veh, GTAVI_ENTITY_TYPE_VEHICLE, m->veh_gear_comp_fn);
  uint32_t g[2] = {0, 0};
  int32_t n = 0;
  if (comp) {
    n = *(const volatile int32_t*)(comp + GTAVI_VEH_GEAR_COUNT_OFFSET);
    g[0] = *(const volatile uint32_t*)(comp + GTAVI_VEH_GEAR_MAX_OFFSET);
    g[1] = *(const volatile uint32_t*)(comp + GTAVI_VEH_GEAR_MIN_OFFSET);
  }
  m->hdl_gears = comp && hdl_gears_ok(n, g) ? n - 1 : 0;
  m->hdl_gears_veh[0] = m->cur_veh[0];
  m->hdl_gears_veh[1] = m->cur_veh[1];
}

GTAVI_SHARED uint32_t gtavi_hdl_held(const gtavi_worker_mem* m) {
  return (m->hdl[GTAVI_HDL_POWER].state ? GTAVI_HELD2_POWER : 0u) |
         (m->hdl[GTAVI_HDL_GEARS].state ? GTAVI_HELD2_GEARS : 0u);
}

// The release walk: a release that missed in this walk stays unconfirmed; an obligation still owed
// waits (the walk ends that wait); one held but not owed is not put back yet.
GTAVI_SHARED gtavi_release_outcome gtavi_hdl_walk(const gtavi_worker_mem* m, int32_t c,
                                                  int capture) {
  const gtavi_hdl_ctl* const k = &m->hdl[c];
  if (!capture && (k->miss_walk == m->release_walk || (k->state && !(HDL_OWED >> k->state & 1u)))) {
    return GTAVI_RELEASE_UNCONFIRMED;
  }
  return gtavi_release_state(k->state != 0, capture);
}

GTAVI_SHARED int32_t gtavi_hdl_row(const gtavi_worker_mem* m, int32_t c) {
  const gtavi_hdl_ctl* const k = &m->hdl[c];
  switch (k->state) {
    case GTAVI_HDL_S_IDLE:
      break;
    case GTAVI_HDL_S_RETAINED:
      return GTAVI_HDL_ROW_STILL_HELD;
    case GTAVI_HDL_S_PENDING:
    case GTAVI_HDL_S_AMB_FIRST_DUE:
    case GTAVI_HDL_S_AMB_CHANGE_DUE:
      return GTAVI_HDL_ROW_PUTTING_BACK;
    case GTAVI_HDL_S_ON: {
      uint32_t t[2];
      if (!hdl_live_is(m, &k->veh) || !hdl_same(&k->sel, &k->veh)) {
        return GTAVI_HDL_O_WAITING;
      }
      if (hdl_target(c, k->request, k->base, t) && hdl_match(c, t, k->ours)) {
        return GTAVI_HDL_ROW_ON;
      }
      return k->note == GTAVI_HDL_O_KEPT ? GTAVI_HDL_O_KEPT : GTAVI_HDL_ROW_CHANGING;
    }
    default:
      return GTAVI_HDL_ROW_NOT_CONFIRMED;
  }
  const uint32_t note = 1u << k->note;
  if (k->request) {
    return !k->token && (note & (HDL_YIELDS | HDL_ONE(NO_EFFECT) | HDL_ONE(GONE)))
               ? k->note
               : GTAVI_HDL_O_WAITING;
  }
  return note & (HDL_ONE(UNAVAILABLE) | HDL_ONE(UNKNOWN) | HDL_ONE(CANCELLED) | HDL_ONE(RESTORED) |
                 HDL_ONE(AT_BASE) | HDL_ONE(GONE) | HDL_ONE(DROPPED))
             ? k->note
             : GTAVI_HDL_ROW_OFF;
}

// Cross applies the shown step again: a kept selection yielded on the vehicle in use.
static int hdl_reapply(const gtavi_worker_mem* m, int32_t c) {
  const gtavi_hdl_ctl* const k = &m->hdl[c];
  return k->request && !k->state && !k->token && !m->release_all && hdl_live_is(m, &k->sel) &&
         (HDL_YIELDS >> k->note & 1u);
}

// Each row's tag (GTAVI_STATUS_*) | its cue << 4. A cue is a FAILED or WAITING note, which shows
// even with descriptions hidden; WAITING here means the player must act (select again, or press
// Cross). RESTORED is shown as DONE, because it also follows the player's own choice of Stock.
static const char* const k_hdl_cue_text[] = {
    0,
    "Select again in a vehicle.",
    "Changed. Select again to apply.",
    "Result unconfirmed",
    "Restored (checked)",
    "Canceled. Select again.",
    "Vehicle not checked. Select again.",
    "Change unconfirmed",
    "Restoring previous setting",
    "Still applied",
};
#define CUE(status, text) (uint8_t)(GTAVI_STATUS_##status | (text) << 4)
static const uint8_t k_hdl_cues[GTAVI_HDL_ROWS] = {
    [GTAVI_HDL_O_UNAVAILABLE] = CUE(FAILED, 1),
    [GTAVI_HDL_O_REFUSED] = CUE(FAILED, 0),
    [GTAVI_HDL_O_KEPT] = CUE(FAILED, 0),
    [GTAVI_HDL_O_WAITING] = CUE(PENDING, 0),
    [GTAVI_HDL_O_SUPERSEDED] = CUE(WAITING, 2),
    [GTAVI_HDL_O_DROPPED] = CUE(FAILED, 3),
    [GTAVI_HDL_O_RESTORED] = CUE(DONE, 4),
    [GTAVI_HDL_O_AT_BASE] = CUE(DONE, 0),
    [GTAVI_HDL_O_GONE] = CUE(DONE, 0),
    [GTAVI_HDL_O_CANCELLED] = CUE(WAITING, 5),
    [GTAVI_HDL_O_UNKNOWN] = CUE(FAILED, 6),
    [GTAVI_HDL_ROW_CHANGING] = CUE(PENDING, 0),
    [GTAVI_HDL_ROW_NOT_CONFIRMED] = CUE(FAILED, 7),
    [GTAVI_HDL_ROW_PUTTING_BACK] = CUE(WAITING, 8),
    [GTAVI_HDL_ROW_STILL_HELD] = CUE(FAILED, 9),
};
#undef CUE

void gtavi_hdl_op(const void* user, int32_t c, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || c < 0 || c >= GTAVI_HDL_COUNT) {
    return;
  }
  const int32_t r = gtavi_hdl_row(m, c);
  out->status = k_hdl_cues[r] & 15u;
  out->text = k_hdl_cue_text[k_hdl_cues[r] >> 4];
  if (hdl_reapply(m, c)) {
    out->status = GTAVI_STATUS_WAITING;
    out->text = "Cross to reapply";
    out->cancel_verb = "Reapply";  // GTAVI_ITEM_REAPPLY: Cross applies the shown step again
  }
}

int32_t gtavi_hdl_gear_count(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m ? m->hdl_gears : 0;
}

const char* gtavi_hdl_unavailable(void* user, int32_t c) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && c >= 0 && c < GTAVI_HDL_COUNT && !gtavi_hdl_bound(m, c) ? "Not in this build" : 0;
}

// The longer line under a row, when the cue says nothing more.
const char* gtavi_hdl_text(const void* user, int32_t c) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || c < 0 || c >= GTAVI_HDL_COUNT) {
    return 0;
  }
  const int power = c == GTAVI_HDL_POWER;
  switch (gtavi_hdl_row(m, c)) {
    case GTAVI_HDL_ROW_ON:
      return power ? "On this vehicle: more power requested; how much faster is not measured"
                   : "On this vehicle: it will not shift above that gear";
    case GTAVI_HDL_O_WAITING:
      return power && m->hdl[c].note == GTAVI_HDL_O_WAITING
                 ? "Waiting: the game is changing this vehicle's power right now"
                 : "Could not read this vehicle";
    case GTAVI_HDL_O_REFUSED:
      return "The game did not take it on this vehicle";
    case GTAVI_HDL_O_KEPT:
      return "The game kept the previous value";
    case GTAVI_HDL_O_NO_EFFECT:
      return "This vehicle has no gear above that";
    case GTAVI_HDL_O_GONE:
      return "The vehicle was gone; nothing to put back";
    case GTAVI_HDL_O_AT_BASE:
      return "Already as it was; nothing to put back";
    default:
      return 0;
  }
}

GTAVI_SHARED void gtavi_vehicle_handling_release(gtavi_worker_mem* m) {
  m->hdl_toa = 1;  // Vehicle > Handling: each selection ends and every value of ours goes back
}
