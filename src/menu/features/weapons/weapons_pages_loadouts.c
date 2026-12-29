// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Weapons > Loadouts: the pages of the saved loadouts, and the Put Away page.

#include "weapons_pages_loadouts.h"

#include "generated/catalog_weapons.h"
#include "menu/core/menu_prefs.h"
#include "menu/core/worker_access.h"
#include "menu/features/menu_pages.h"
#include "menu/features/weapons/weapons.h"
#include "menu/ui/menu_detail.h"
#include "menu/ui/menu_format.h"
#include "menu/ui/menu_keyboard.h"
#include "weapons_stow.h"

// Weak: a host test may link this page without menu_pages.c (then nothing is left out).
#pragma weak gtavi_rows_hidden

// Row layout: the loadouts first (the page opens on one), then a "Manage" heading over Save
// Current Weapons; with none, Save alone. Rows key on their ids, never on position.
#define LO_ROW_SAVE 0x5a01u
#define LO_ROW_LOADOUT 0x5a10u  // + loadout index
#define LO_ROW_NONE 0x5a40u
#define LO_ROW_APPLY 0x5a51u  // the loadout page (0x5a50)
#define LO_ROW_APPLY_EXACT 0x5a52u
#define LO_ROW_DELETE 0x5a53u
#define LO_ROW_RENAME 0x5a54u
#define LO_ROW_SAVE_NAME 0x5a55u

// An Apply result reads "Last result: With you: n / n. <weapon>: <reason>", the reason in the
// menu's language. The longest reason is 53 bytes (Spanish), a weapon name 47, the Spanish frame 18
// and its label 19; a test holds both sizes to the real texts.
#define LO_REASON_MAX 56
#define LO_APPLY_TEXT_MAX 144

const char* gtavi_weapon_add_words(int32_t r, int32_t* status) {
  static const struct {
    int32_t status;
    const char* text;
  } k[] = {
      {GTAVI_STATUS_NONE, 0},
      {GTAVI_STATUS_PENDING, "Adding to your inventory"},
      {GTAVI_STATUS_CANCELLED, "Already in your inventory: nothing sent"},
      {GTAVI_STATUS_FAILED, "Not owned: nothing to add"},
      {GTAVI_STATUS_FAILED, "Owned, not in your inventory: no room for this kind"},
      {GTAVI_STATUS_FAILED, "The game refused it"},
      {GTAVI_STATUS_DONE, "In your inventory"},
      {GTAVI_STATUS_PARTIAL, "Sent; not seen in your inventory yet"},
      {GTAVI_STATUS_FAILED, "Another weapon is being added"},
      {GTAVI_STATUS_FAILED, "Not available right now"},
      {GTAVI_STATUS_FAILED, "Weapon record unclear: nothing sent"},
      {GTAVI_STATUS_DONE, "Added to your inventory"},
      {GTAVI_STATUS_CANCELLED, "Character changed"},
      {GTAVI_STATUS_CANCELLED, "Stopped"},
      {GTAVI_STATUS_FAILED, "Not while a mission holds your weapons"},
      {GTAVI_STATUS_CANCELLED, "Stopped: you went down"},
      {GTAVI_STATUS_FAILED, "Not owned. Confirm Give to keep it."},
      {GTAVI_STATUS_PARTIAL, "With you but not yours"},
  };
  _Static_assert(sizeof(k) / sizeof(k[0]) == GTAVI_WGI_R_CARRIED_ONLY + 1, "words for every result");
  const int ok = r > GTAVI_WGI_R_NONE && r <= GTAVI_WGI_R_CARRIED_ONLY;
  *status = ok ? k[r].status : GTAVI_STATUS_NONE;
  return ok ? k[r].text : 0;
}

static gtavi_worker_mem* lo_mem(void* user) {
  return (gtavi_worker_mem*)user;
}
static uint32_t lo_count(void* user) {
  const gtavi_worker_mem* m = lo_mem(user);
  return (m && gtavi_prefs_of(m)->loadout_count <= GTAVI_PREFS_LOADOUTS)
             ? gtavi_prefs_of(m)->loadout_count
             : 0u;
}
static const gtavi_saved_loadout* lo_at(void* user, int32_t i) {
  return (i >= 0 && (uint32_t)i < lo_count(user)) ? &gtavi_prefs_of(user)->loadouts[i] : 0;
}
static const char* lo_char_name(uint32_t c) {
  return c == GTAVI_CHAR_LUCIA ? "Lucia" : c == GTAVI_CHAR_JASON ? "Jason" : "Someone";
}
static const char* lo_name(const gtavi_saved_loadout* l, int32_t i, char* buf, int cap) {
  if (l && l->name.text[0]) {
    return l->name.text;
  }
  char tmp[24];
  gtavi_writer o;
  gtavi_writer_init(&o, tmp, (int)sizeof(tmp));
  gtavi_put(&o, gtavi_tr("Loadout"));
  gtavi_put(&o, " ");
  gtavi_put_uint(&o, (uint32_t)i + 1u, 0);
  gtavi_str_copy(buf, cap, tmp);
  return buf;
}
static int32_t lo_entry_of(uint32_t spec) {
  for (int32_t e = 0; spec && e < (int32_t)GTAVI_WEAPON_COUNT; ++e) {
    if (gtavi_weapon_entries[e].id == spec) {
      return e;
    }
  }
  return -1;
}
// The game's name for the weapon (its text, as the Weapon Browser shows it), else the catalog's
// generated label: that label is the definition's identifier ("Smg Assault"), not a name.
static const char* lo_weapon_name(void* user, uint32_t spec) {
  const int32_t e = lo_entry_of(spec);
  if (e < 0) {
    return gtavi_tr("Unknown weapon");  // among the game's names: in the menu's language here
  }
  const char* game =
      gtavi_worker_label_text((gtavi_worker_mem*)user, gtavi_weapon_entries[e].label_hash);
  return game ? game : gtavi_weapon_strings + gtavi_weapon_entries[e].label;
}
// 1 when any weapon of the loadout is in this build's list: with none, Apply Exactly would find
// every firearm outside it and put them all away.
static int lo_listed(const gtavi_saved_loadout* l) {
  for (uint32_t k = 0; l && k < l->count; ++k) {
    if (lo_entry_of(l->spec[k]) >= 0) {
      return 1;
    }
  }
  return 0;
}
// The with-you reading of a spec (1, 0, -1 unknown or a spec the catalog does not list).
static int lo_with(void* user, uint32_t spec) {
  const int32_t e = lo_entry_of(spec);
  return e >= 0 ? gtavi_weapon_carried(user, e) : -1;
}

// A record's identity without its name: a page or an apply follows its loadout when the list
// shifts, and a rename keeps it.
static uint32_t lo_fp(const gtavi_saved_loadout* l) {
  uint32_t h = 2166136261u;
  const uint32_t w[3] = {l->character, l->hand, l->count};
  for (int k = 0; k < 3; ++k) {
    h = (h ^ w[k]) * 16777619u;
  }
  for (uint32_t k = 0; k < l->count && k < GTAVI_PREFS_LOADOUT_WEAPONS; ++k) {
    h = (h ^ l->spec[k]) * 16777619u;
  }
  return h ? h : 1u;
}
typedef struct {
  int32_t at;  // the loadout's index when bound (-1 = none)
  uint32_t fp;
} lo_ref;
static void lo_bind(lo_ref* r, int32_t i, void* user) {
  const gtavi_saved_loadout* l = lo_at(user, i);
  r->at = l ? i : -1;
  r->fp = l ? lo_fp(l) : 0;
}
static int32_t lo_resolve(lo_ref* r, void* user) {
  if (r->at < 0) {
    return -1;
  }
  const gtavi_saved_loadout* l = lo_at(user, r->at);
  if (l && lo_fp(l) == r->fp) {
    return r->at;
  }
  for (int32_t i = 0; i < (int32_t)lo_count(user); ++i) {
    if (lo_fp(lo_at(user, i)) == r->fp) {
      r->at = i;
      return i;
    }
  }
  r->at = -1;
  return -1;
}

// --- Apply: the missing specs go to the worker's list run, then the hand weapon is equipped.
// gtavi_loadouts_tick advances it every frame; the pages only read it.
enum { LO_AP_IDLE = 0, LO_AP_STOW, LO_AP_BATCH, LO_AP_HAND, LO_AP_EQUIP, LO_AP_DONE };
static lo_ref s_ap = {-1, 0};
static uint32_t s_ap_phase;
static int32_t s_ap_refused;  // GTAVI_WGI_R_* of a refused start (0 = started)
static uint32_t s_ap_sent[GTAVI_PREFS_LOADOUT_WEAPONS];  // spec k's place in the list run + 1
static int32_t s_ap_r[GTAVI_PREFS_LOADOUT_WEAPONS];      // ...its result, copied when the run ended
static uint32_t s_ap_hand;                               // the hand spec to equip (0 = none)
static int32_t s_ap_hand_status;  // the equip's outcome (GTAVI_STATUS_*), NONE = not asked
static uint32_t s_ap_hand_until;  // when a brought-back hand weapon stops being waited for
#define LO_HAND_WAIT_TICKS 90u    // the with-you scan's full pass plus its rest
static int32_t s_ap_char;         // the character that pressed: the apply acts only for them
static uint64_t s_ap_generation;  // ...and their coherent ped and handle then
static uint32_t s_ap_run;         // the worker run it started (wgi_all_runs), 0 = none sent
static uint32_t s_ap_unknown;     // bit k: spec k is not in this build's weapon list (never sent)
static const char* s_ap_stop;     // why the apply ended early (0 = it ran its course)
static uint32_t s_ap_missing[GTAVI_PREFS_LOADOUT_WEAPONS];  // the specs the list run brings back
static uint32_t s_ap_missing_n;
static int s_ap_exact;  // Apply Exactly: what is with you and not in the loadout is put away first
static uint32_t s_ap_extra[GTAVI_WGI_LIST_MAX];   // the weapons sent to be put away, in order
static int32_t s_ap_extra_r[GTAVI_WGI_LIST_MAX];  // ...their results, copied when the run ended
static uint32_t s_ap_extra_n;
static uint32_t s_ap_extra_over;  // more than one run takes: never sent, never "exactly"
static uint32_t s_ap_held;        // in your hands at the press and not in the loadout: never sent
static char s_ap_text[LO_APPLY_TEXT_MAX];

static int lo_applying(void) {
  return s_ap_phase != LO_AP_IDLE && s_ap_phase != LO_AP_DONE;
}
static int lo_mine(const gtavi_saved_loadout* l, void* user) {
  const int c = gtavi_player_character(lo_mem(user));
  return l && c != GTAVI_CHAR_ANY && (int)l->character == c;
}
static int lo_ok(int32_t r) {
  return r == GTAVI_WGI_R_VERIFIED || r == GTAVI_WGI_R_GIVEN || r == GTAVI_WGI_R_ALREADY;
}
// Spec k's outcome: the list run's result while it runs, then the copy taken when it ended.
static int32_t lo_spec_result(void* user, int32_t i, uint32_t k) {
  if (lo_resolve(&s_ap, user) != i || !s_ap_sent[k] || s_ap_refused) {
    return GTAVI_WGI_R_NONE;
  }
  return s_ap_phase == LO_AP_BATCH ? gtavi_weapon_add_list_result(user, s_ap_sent[k] - 1u)
                                   : s_ap_r[k];
}

// The stow run's results, copied once it has ended or is being left: a stop in the middle keeps
// what the run already did.
static void lo_stow_copy(void* user) {
  for (uint32_t k = 0; k < s_ap_extra_n; ++k) {
    s_ap_extra_r[k] = gtavi_weapon_stow_list_result(user, k);
  }
}
static void lo_finish(void* user, const char* stop) {
  if (s_ap_phase == LO_AP_STOW) {
    lo_stow_copy(user);
  }
  s_ap_stop = stop;
  s_ap_phase = LO_AP_DONE;
}

// The list run ended: its results are copied, and only a run that finished un-cancelled goes on
// to the hand weapon.
static void lo_batch_step(void* user, const gtavi_worker_mem* m) {
  const gtavi_saved_loadout* l = lo_at(user, lo_resolve(&s_ap, user));
  if (gtavi_wgi_all_runs(m) != s_ap_run) {
    lo_finish(user, "Stopped: other weapons are being added");
    return;
  }
  int32_t last = GTAVI_WGI_R_NONE;
  const int32_t st = gtavi_weapon_give_inventory_all_state(user, 0, 0, 0, &last);
  if (st == GTAVI_WGI_ALL_RUNNING) {
    return;
  }
  for (uint32_t k = 0; l && k < l->count; ++k) {
    s_ap_r[k] =
        s_ap_sent[k] ? gtavi_weapon_add_list_result(user, s_ap_sent[k] - 1u) : GTAVI_WGI_R_NONE;
  }
  if (st != GTAVI_WGI_ALL_FINISHED) {
    int32_t ws = 0;
    const char* why = st == GTAVI_WGI_ALL_CANCELLED ? gtavi_weapon_add_words(last, &ws) : 0;
    lo_finish(user, why ? why : "Stopped");
    return;
  }
  s_ap_phase = LO_AP_HAND;
}

// The list run for what the loadout lacks; nothing to bring back goes straight to the hand weapon.
static void lo_start_batch(void* user, const gtavi_worker_mem* m) {
  const uint32_t n = s_ap_missing_n;
  s_ap_refused = n ? gtavi_weapon_add_list(user, s_ap_missing, n) : GTAVI_WGI_R_NONE;
  s_ap_run = (n && !s_ap_refused) ? gtavi_wgi_all_runs(m) : 0;
  if (s_ap_refused) {
    lo_finish(user, 0);
    return;
  }
  s_ap_phase = n ? LO_AP_BATCH : LO_AP_HAND;
}

// Put away by this press or run, as read back. A gun already not with you was never sent: it meets
// Apply Exactly's goal, but it is not counted or shown as put away.
static int lo_put_away(int32_t r) {
  return r == GTAVI_WSTOW_R_VERIFIED || r == GTAVI_WSTOW_R_STILL_AWAY;
}
// The words of a stow result, shared by the run's text and its card (NULL for NONE).
static const char* lo_stow_words(int32_t r) {
  switch (r) {
    case GTAVI_WSTOW_R_NONE:
      return 0;
    case GTAVI_WSTOW_R_PENDING:
      return "Putting away";
    case GTAVI_WSTOW_R_VERIFIED:
      return "Put away";
    case GTAVI_WSTOW_R_NOT_WITH_YOU:
      return "Not with you: nothing to put away";
    case GTAVI_WSTOW_R_NOT_OWNED:
      return "Not yours: cannot be put away";
    case GTAVI_WSTOW_R_UNVERIFIED:
      return "Sent, not seen put away";
    case GTAVI_WSTOW_R_IN_HAND:
      return "In your hands: not put away";
    case GTAVI_WSTOW_R_RETURNED:
      return "Put away, then brought back";
    case GTAVI_WSTOW_R_STILL_AWAY:
      return "Still put away";
    default:
      return "Not put away";
  }
}
// The stow run's refusal of a start, as the list run's words say it.
static int32_t lo_stow_refusal(int32_t r) {
  return r == GTAVI_WSTOW_R_NONE      ? GTAVI_WGI_R_NONE
         : r == GTAVI_WSTOW_R_BUSY    ? GTAVI_WGI_R_BUSY
         : r == GTAVI_WSTOW_R_MISSION ? GTAVI_WGI_R_MISSION
                                      : GTAVI_WGI_R_UNAVAILABLE;
}
// The stow run ended: its results are copied; only a run that finished un-cancelled goes on to
// bring back what is missing. A cancelled run has already asked back what it put away, and each
// weapon's result says from the readback whether it came.
static void lo_stow_step(void* user, const gtavi_worker_mem* m) {
  const int32_t st = gtavi_weapon_stow_list_state(user);
  if (st == GTAVI_WGI_ALL_RUNNING) {
    return;
  }
  lo_stow_copy(user);
  if (st != GTAVI_WGI_ALL_FINISHED) {
    lo_finish(user, "Stopped while putting weapons away");
    return;
  }
  lo_start_batch(user, m);
}

// Apply Exactly's put-away run when it has anything to put away, else straight to the add.
static void lo_start_puts(void* user, const gtavi_worker_mem* m) {
  if (s_ap_exact && s_ap_extra_n) {
    s_ap_refused = lo_stow_refusal(gtavi_weapon_stow_list(user, s_ap_extra, s_ap_extra_n));
    if (s_ap_refused) {
      lo_finish(user, 0);
      return;
    }
    s_ap_phase = LO_AP_STOW;
    return;
  }
  lo_start_batch(user, m);
}

static void lo_service(void* user) {
  gtavi_worker_mem* m = lo_mem(user);
  if (!lo_applying() || !m) {
    return;
  }
  if (gtavi_player_character(m) != s_ap_char ||
      gtavi_weapon_player_generation(m) != s_ap_generation) {
    lo_finish(user, "Stopped: your character changed");
    return;
  }
  if (s_ap_phase == LO_AP_STOW) {
    lo_stow_step(user, m);  // the worker's run checks the refusals itself
  }
  if (s_ap_phase == LO_AP_BATCH) {
    lo_batch_step(user, m);  // the worker's run checks the refusals itself
  }
  if (s_ap_phase == LO_AP_HAND || s_ap_phase == LO_AP_EQUIP) {
    // Turn Off All, a mission or the player going down end the apply before any equip is sent.
    const int32_t why = gtavi_wgi_refusal(m);
    if (why) {
      int32_t ws = 0;
      lo_finish(user, gtavi_weapon_add_words(why, &ws));
      return;
    }
  }
  if (s_ap_phase == LO_AP_HAND) {
    // A weapon just brought back reads with you only after the scan's next pass: wait for it,
    // a bounded time, and only when the run reports it back.
    const int32_t e = lo_entry_of(s_ap_hand);
    const int with = e >= 0 ? gtavi_weapon_carried(user, e) : 0;
    if (with == 1 && gtavi_weapon_equip_request(user, e)) {
      s_ap_phase = LO_AP_EQUIP;
      return;
    }
    int back = 0;
    const gtavi_saved_loadout* l = lo_at(user, lo_resolve(&s_ap, user));
    for (uint32_t k = 0; l && k < l->count; ++k) {
      back |= l->spec[k] == s_ap_hand && s_ap_sent[k] && lo_ok(s_ap_r[k]);
    }
    if (with != 1 && back) {
      if (!s_ap_hand_until) {
        s_ap_hand_until = gtavi_tick_of(m) + LO_HAND_WAIT_TICKS;
      }
      if ((int32_t)(s_ap_hand_until - gtavi_tick_of(m)) > 0) {
        return;
      }
    }
    lo_finish(user, 0);
    return;
  }
  if (s_ap_phase == LO_AP_EQUIP) {
    gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
    gtavi_weapon_equip_op(user, s_ap_hand, &o);
    if (o.status != GTAVI_STATUS_PENDING) {
      s_ap_hand_status = o.status == GTAVI_STATUS_NONE ? GTAVI_STATUS_FAILED : o.status;
      lo_finish(user, 0);
    }
  }
}

void gtavi_loadouts_tick(void* user) {
  lo_service(user);
}

gtavi_job_phase gtavi_loadouts_job_state(const gtavi_worker_mem* m) {
  (void)m;
  return lo_applying() ? GTAVI_JOB_RUNNING : GTAVI_JOB_IDLE;
}

void gtavi_loadouts_stop(void* user) {
  if (lo_applying()) {
    int32_t ws = 0;
    lo_finish(user, gtavi_weapon_add_words(GTAVI_WGI_R_STOPPED, &ws));
  }
}

static int lo_carry_known(void* user);
static void lo_apply(void* user, int32_t i, int exact) {
  const gtavi_saved_loadout* l = lo_at(user, i);
  const gtavi_worker_mem* m = lo_mem(user);
  if (!l || !m || lo_applying() || !lo_mine(l, user)) {
    return;
  }
  uint32_t n = 0;
  s_ap_unknown = 0;
  int unread = exact && !lo_carry_known(user);  // the press is refused by its reason; never guess
  for (uint32_t k = 0; k < l->count; ++k) {
    s_ap_sent[k] = 0;
    s_ap_r[k] = GTAVI_WGI_R_NONE;
    if (lo_entry_of(l->spec[k]) < 0) {
      s_ap_unknown |= 1u << k;  // not sendable, and never counted as with you
    } else if (lo_with(user, l->spec[k]) < 0) {
      unread = 1;
    } else if (lo_with(user, l->spec[k]) != 1) {
      s_ap_missing[n] = l->spec[k];
      s_ap_sent[k] = ++n;
    }
  }
  s_ap_missing_n = n;
  s_ap_exact = exact;
  lo_bind(&s_ap, i, user);
  s_ap_char = gtavi_player_character(m);
  s_ap_generation = gtavi_weapon_player_generation(m);
  s_ap_stop = 0;
  s_ap_hand = l->hand;
  s_ap_hand_status = GTAVI_STATUS_NONE;
  s_ap_hand_until = 0;
  s_ap_refused = GTAVI_WGI_R_NONE;
  s_ap_run = 0;
  s_ap_extra_n = s_ap_extra_over = s_ap_held = 0;
  if (unread || !s_ap_generation) {
    s_ap_refused = GTAVI_WGI_R_UNAVAILABLE;
    lo_finish(user, 0);
    return;
  }
  if (exact) {
    // Every firearm with you that the loadout does not hold, but the one in your hands (a stow from
    // the hands is not proven). Melee, throwables and tools are left as they are.
    uint32_t hand = 0;
    if (gtavi_weapon_in_hand(user, &hand) != 1 || !lo_listed(l)) {
      s_ap_refused = GTAVI_WGI_R_UNAVAILABLE;  // the press is refused by its reason; never guess
      lo_finish(user, 0);
      return;
    }
    for (int32_t e = 0; e < (int32_t)GTAVI_WEAPON_COUNT; ++e) {
      const uint32_t spec = gtavi_weapon_entries[e].id;
      int in_loadout = 0;
      for (uint32_t k = 0; k < l->count; ++k) {
        in_loadout |= l->spec[k] == spec;
      }
      if (in_loadout || gtavi_weapon_entries[e].category >= GTAVI_WGIVE_CLASS_LIMIT ||
          gtavi_weapon_carried(user, e) != 1) {
        continue;
      }
      if (spec == hand) {
        s_ap_held = spec;
      } else if (s_ap_extra_n < GTAVI_WGI_LIST_MAX) {
        s_ap_extra_r[s_ap_extra_n] = GTAVI_WSTOW_R_NONE;
        s_ap_extra[s_ap_extra_n++] = spec;
      } else {
        s_ap_extra_over++;
      }
    }
  }
  lo_start_puts(user, m);  // gtavi_loadouts_tick takes it from here
}

// Composed texts are built from parts that each have a translation (gtavi_tr); a part carries a
// number or a weapon name only after a colon, so no part depends on word order.
static void lo_apply_weapon_reason(gtavi_writer* w, void* user, uint32_t have, uint32_t total,
                                   uint32_t spec, const char* why) {
  char name[GTAVI_SCENE_LABEL], reason[LO_REASON_MAX];
  gtavi_str_copy(name, sizeof(name), lo_weapon_name(user, spec));
  gtavi_str_copy(reason, sizeof(reason), gtavi_tr(why));
  const gtavi_arg args[] = {GTAVI_ARG_INT(have), GTAVI_ARG_INT(total),
                            gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME),
                            gtavi_arg_raw(reason, GTAVI_RAW_RESOLVED_TEXT)};
  gtavi_put_fmt(w, "With you: {0} / {1}. {2}: {3}", args, 4);
}

static void lo_apply_live(void* user, const gtavi_saved_loadout* l, int32_t i,
                          gtavi_op_state* out) {
  gtavi_writer o;
  gtavi_writer_init(&o, s_ap_text, (int)sizeof(s_ap_text));
  out->text = s_ap_text;
  if (s_ap_refused) {
    int32_t st = GTAVI_STATUS_FAILED;
    out->text = gtavi_weapon_add_words(s_ap_refused, &st);  // whole: the scene translates it
    out->status = st == GTAVI_STATUS_NONE ? GTAVI_STATUS_FAILED : st;
    return;
  }
  uint32_t sent = 0, done = 0, ok = 0, with = 0;
  int32_t first = GTAVI_WGI_R_NONE;
  uint32_t first_spec = 0;
  uint32_t unknown = 0;
  for (uint32_t k = 0; k < l->count; ++k) {
    const int32_t r = lo_spec_result(user, i, k);
    if (s_ap_unknown & (1u << k)) {
      unknown++;
      continue;
    }
    if (!s_ap_sent[k]) {
      with++;  // with you at the press
      continue;
    }
    sent++;
    done += r != GTAVI_WGI_R_NONE && r != GTAVI_WGI_R_PENDING;
    if (lo_ok(r)) {
      ok++;
    } else if (r != GTAVI_WGI_R_NONE && r != GTAVI_WGI_R_PENDING && !first) {
      first = r;
      first_spec = l->spec[k];
    }
  }
  // Apply Exactly's own part: the first weapon not put away, and whether it was exact.
  int exact_ok = 1;
  const char* stow_why = 0;
  uint32_t stow_spec = 0;
  uint32_t stow_ok = 0;    // put away and read back
  uint32_t stow_back = 0;  // put away, asked back and read back with you
  uint32_t stow_left = 0;  // put away, asked back and not read back
  uint32_t stow_done = 0;
  if (s_ap_exact) {
    for (uint32_t k = 0; k < s_ap_extra_n; ++k) {
      const int32_t r =
          s_ap_phase == LO_AP_STOW ? gtavi_weapon_stow_list_result(user, k) : s_ap_extra_r[k];
      stow_done += r != GTAVI_WSTOW_R_NONE && r != GTAVI_WSTOW_R_PENDING;
      stow_ok += lo_put_away(r) != 0;
      stow_back += r == GTAVI_WSTOW_R_RETURNED;
      stow_left += r == GTAVI_WSTOW_R_STILL_AWAY;
      if (!lo_put_away(r) && r != GTAVI_WSTOW_R_NOT_WITH_YOU) {
        exact_ok = 0;
        const int settled =
            s_ap_phase != LO_AP_STOW || (r != GTAVI_WSTOW_R_NONE && r != GTAVI_WSTOW_R_PENDING);
        if (!stow_why && settled) {
          stow_why = lo_stow_words(r) ? lo_stow_words(r) : "Not put away";
          stow_spec = s_ap_extra[k];
        }
      }
    }
    exact_ok &= !s_ap_extra_over && !s_ap_held;
  }
  if (lo_applying() && s_ap_phase == LO_AP_STOW) {
    out->status = GTAVI_STATUS_PENDING;
    out->count = (int32_t)stow_done;
    out->total = (int32_t)s_ap_extra_n;
    const uint32_t next = stow_done + 1u > s_ap_extra_n ? s_ap_extra_n : stow_done + 1u;
    const gtavi_arg args[] = {GTAVI_ARG_INT(next), GTAVI_ARG_INT(s_ap_extra_n)};
    gtavi_put_fmt(&o, "Putting away: {0} / {1}", args, 2);
    return;
  }
  if (lo_applying()) {
    out->status = GTAVI_STATUS_PENDING;
    out->count = (int32_t)done;
    out->total = (int32_t)sent;
    if (s_ap_phase != LO_AP_BATCH && !s_ap_hand) {
      out->text = "Checking your weapons";
    } else if (s_ap_phase != LO_AP_BATCH) {
      char name[GTAVI_SCENE_LABEL];
      gtavi_str_copy(name, sizeof(name), lo_weapon_name(user, s_ap_hand));
      const gtavi_arg weapon = gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME);
      gtavi_put_fmt(&o, "Putting in your hands: {0}", &weapon, 1);
    } else {
      const uint32_t next = done + 1u > sent ? sent : done + 1u;
      const gtavi_arg args[] = {GTAVI_ARG_INT(next), GTAVI_ARG_INT(sent)};
      gtavi_put_fmt(&o, "Bringing back: {0} / {1}", args, 2);
    }
    return;
  }
  gtavi_put_tr(&o, "Last result:");  // a run that ended: what it saw then, not the inventory now
  gtavi_put(&o, " ");
  const uint32_t have = with + ok;
  const int hand_ok = !s_ap_hand || s_ap_hand_status == GTAVI_STATUS_DONE;
  if (have == l->count && hand_ok && !s_ap_stop && exact_ok) {
    out->status = GTAVI_STATUS_DONE;
    const gtavi_arg count = GTAVI_ARG_INT(l->count);
    gtavi_put_fmt(&o, s_ap_exact ? "Exactly this loadout: {0}" : "All with you: {0}", &count, 1);
    return;
  }
  out->status = s_ap_stop                    ? GTAVI_STATUS_CANCELLED
                : (ok || (have == l->count)) ? GTAVI_STATUS_PARTIAL
                                             : GTAVI_STATUS_FAILED;
  const gtavi_arg current = GTAVI_ARG_INT(have);
  const gtavi_arg total = GTAVI_ARG_INT(l->count);
  if (s_ap_stop) {
    char reason[44];
    gtavi_str_copy(reason, sizeof(reason), gtavi_tr(s_ap_stop));
    const gtavi_arg why = gtavi_arg_raw(reason, GTAVI_RAW_RESOLVED_TEXT);
    // After a restore, show its readback. Before it, show what had been put away.
    if (stow_back || stow_left) {
      if (stow_back && stow_left) {
        const gtavi_arg args[] = {current, total, why, GTAVI_ARG_INT(stow_back),
                                  GTAVI_ARG_INT(stow_left)};
        gtavi_put_fmt(&o, "With you: {0} / {1}. {2}. Brought back: {3}. Still put away: {4}",
                      args, 5);
      } else {
        const uint32_t n = stow_back ? stow_back : stow_left;
        const gtavi_arg args[] = {current, total, why, GTAVI_ARG_INT(n)};
        gtavi_put_fmt(&o,
                      stow_back ? "With you: {0} / {1}. {2}. Brought back: {3}"
                                : "With you: {0} / {1}. {2}. Still put away: {3}",
                      args, 4);
      }
    } else if (stow_ok) {
      const gtavi_arg args[] = {current, total, why, GTAVI_ARG_INT(stow_ok)};
      gtavi_put_fmt(&o, "With you: {0} / {1}. {2}. Put away before the stop: {3}", args, 4);
    } else {
      const gtavi_arg args[] = {current, total, why};
      gtavi_put_fmt(&o, "With you: {0} / {1}. {2}", args, 3);
    }
  } else if (first) {
    int32_t st = 0;
    lo_apply_weapon_reason(&o, user, have, l->count, first_spec, gtavi_weapon_add_words(first, &st));
  } else if (unknown) {
    const gtavi_arg args[] = {current, total, GTAVI_ARG_INT(unknown)};
    gtavi_put_fmt(&o, "With you: {0} / {1}. Not in this build's weapon list: {2}", args, 3);
  } else if (!hand_ok) {
    char name[GTAVI_SCENE_LABEL];
    gtavi_str_copy(name, sizeof(name), lo_weapon_name(user, s_ap_hand));
    const gtavi_arg args[] = {current, total, gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME)};
    gtavi_put_fmt(&o, "With you: {0} / {1}. Not in your hands: {2}", args, 3);
  } else if (stow_why) {
    lo_apply_weapon_reason(&o, user, have, l->count, stow_spec, stow_why);
  } else if (s_ap_extra_over) {
    const gtavi_arg args[] = {current, total, GTAVI_ARG_INT(s_ap_extra_over)};
    gtavi_put_fmt(&o, "With you: {0} / {1}. More weapons with you than one apply puts away: {2}", args, 3);
  } else if (s_ap_held) {
    char name[GTAVI_SCENE_LABEL];
    gtavi_str_copy(name, sizeof(name), lo_weapon_name(user, s_ap_held));
    const gtavi_arg args[] = {current, total, gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME)};
    gtavi_put_fmt(&o, "With you: {0} / {1}. Not put away, it was in your hands: {2}", args, 3);
  } else {
    const gtavi_arg args[] = {current, total};
    gtavi_put_fmt(&o, "With you: {0} / {1}.", args, 2);
  }
}

// The Apply row's state for loadout i: live while it runs, then the last run's result. The words
// are made from the kept counts, results and reason each time they are shown, so they follow the
// menu's language. `exact`: 0 = runs of Apply only, 1 = runs of Apply Exactly, -1 = either (the
// loadout's own row).
static void lo_apply_state(void* user, int32_t i, int exact, gtavi_op_state* out) {
  const gtavi_saved_loadout* l = lo_at(user, i);
  if (!l || lo_resolve(&s_ap, user) != i || s_ap_phase == LO_AP_IDLE ||
      (exact >= 0 && s_ap_exact != exact)) {
    return;
  }
  lo_apply_live(user, l, i, out);
}

// --- The loadout page.
static lo_ref s_lo_page = {-1, 0};
static char s_page_title[GTAVI_PREFS_NAME_MAX + 8];
static char s_page_confirm[GTAVI_PREFS_NAME_MAX + 16];
static char s_name_buf[GTAVI_PREFS_NAME_MAX + 8];
static int32_t s_ren_at = -1;  // the loadout a rename was sent for, until it is served
static void lo_page_title(int32_t i, void* user);
static int32_t lo_page_index(void* user) {
  const int32_t i = lo_resolve(&s_lo_page, user);
  if (s_ren_at >= 0 && !gtavi_loadout_busy(user)) {
    s_ren_at = -1;
    lo_page_title(i, user);  // a served rename: the title and Delete's question follow it
  }
  return i;
}

static void lo_apply_fn(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  lo_apply(user, lo_page_index(user), 0);
}
static const char* lo_apply_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  const gtavi_saved_loadout* l = lo_at(user, lo_page_index(user));
  if (!l) {
    return "This loadout is no longer saved";
  }
  if (lo_applying()) {
    if (lo_resolve(&s_ap, user) != lo_page_index(user)) {
      return "Another loadout is being applied";
    }
    // The run shows on its own row; the other Apply row says why a press does nothing.
    const int exact_row = it && it->id == LO_ROW_APPLY_EXACT;
    return exact_row == s_ap_exact ? 0
           : s_ap_exact            ? "Apply Exactly is under way"
                                   : "Apply is under way";
  }
  const int c = gtavi_player_character(lo_mem(user));
  if (c == GTAVI_CHAR_ANY) {
    return "Waiting for your character";
  }
  if (!lo_mine(l, user)) {
    return l->character == GTAVI_CHAR_LUCIA ? "Lucia only" : "Jason only";
  }
  for (uint32_t k = 0; k < l->count; ++k) {
    if (lo_entry_of(l->spec[k]) >= 0 && lo_with(user, l->spec[k]) < 0) {
      return "Checking your weapons";
    }
  }
  return 0;
}
static void lo_apply_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  lo_apply_state(user, lo_page_index(user), 0, out);
}
static void lo_apply_exact_fn(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  lo_apply(user, lo_page_index(user), 1);
}
// Apply Exactly decides what to put away at the press, so it needs every firearm read and the
// weapon in your hands (never put away). Why it cannot yet, or 0. A hand the game does not answer
// for does not clear by waiting on the scan, so it says so.
static const char* lo_carry_wait(void* user) {
  for (int32_t e = 0; e < (int32_t)GTAVI_WEAPON_COUNT; ++e) {
    if (gtavi_weapon_entries[e].category < GTAVI_WGIVE_CLASS_LIMIT &&
        gtavi_weapon_carried(user, e) < 0) {
      return "Checking your weapons";
    }
  }
  return gtavi_weapon_in_hand(user, 0) == 1 ? 0 : "The weapon in your hands cannot be read now";
}
static int lo_carry_known(void* user) {
  return !lo_carry_wait(user);
}
static const char* lo_apply_exact_reason(const gtavi_menu_item* it, void* user) {
  const char* why = lo_apply_reason(it, user);
  if (why || lo_applying()) {
    return why;
  }
  if (!lo_listed(lo_at(user, lo_page_index(user)))) {
    return "Not in this build's weapon list";
  }
  return lo_carry_wait(user);
}
static void lo_apply_exact_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  lo_apply_state(user, lo_page_index(user), 1, out);
}

// A weapon's reading on the card: its result after this loadout's Apply, else with you or not.
static const char* lo_card_value(void* user, int32_t i, uint32_t k, uint32_t spec) {
  int32_t r = lo_spec_result(user, i, k);
  const int w = lo_with(user, spec);
  // A finished run's result for a weapon gives way once the reading contradicts it, and while
  // there is no reading at all; the loadout's own result line keeps the run.
  const int added = r == GTAVI_WGI_R_VERIFIED || r == GTAVI_WGI_R_GIVEN;
  if (!lo_applying() &&
      (w < 0 || (added && w == 0) || (r != GTAVI_WGI_R_NONE && !added && w == 1))) {
    r = GTAVI_WGI_R_NONE;
  }
  switch (r) {
    case GTAVI_WGI_R_PENDING:
      return "Bringing back";
    case GTAVI_WGI_R_VERIFIED:
    case GTAVI_WGI_R_GIVEN:
      return "Brought back";
    case GTAVI_WGI_R_NO_RECORD:
      return "Not owned";
    case GTAVI_WGI_R_CLASS_FULL:
      return "Owned, no room";
    case GTAVI_WGI_R_UNVERIFIED:
      return "Sent, not seen yet";
    case GTAVI_WGI_R_NONE:
      break;
    default:
      return "Not brought back";
  }
  if (lo_entry_of(spec) < 0) {
    return "Unknown weapon";
  }
  return w == 1 ? "With You" : w == 0 ? "Not with you" : "Reading";
}
static int lo_card(const gtavi_menu_item* it, gtavi_detail* d, void* user) {
  int32_t i = lo_page_index(user);
  if (it && it->id >= LO_ROW_LOADOUT && it->id < LO_ROW_LOADOUT + GTAVI_PREFS_LOADOUTS) {
    i = (int32_t)(it->id - LO_ROW_LOADOUT);
  }
  const gtavi_saved_loadout* l = lo_at(user, i);
  if (!l) {
    return 0;
  }
  const int pages = (int)((l->count + GTAVI_DETAIL_FIELDS - 1u) / GTAVI_DETAIL_FIELDS);
  const int page = gtavi_detail_pages(d, pages);
  char sub[48];
  gtavi_writer o;
  gtavi_writer_init(&o, sub, (int)sizeof(sub));
  gtavi_put(&o, gtavi_tr(lo_char_name(l->character)));
  gtavi_put(&o, ". ");
  gtavi_put(&o, gtavi_tr("Weapons:"));
  gtavi_put(&o, " ");
  gtavi_put_uint(&o, l->count, 0);
  char body[128];
  gtavi_writer b;
  gtavi_writer_init(&b, body, (int)sizeof(body));
  if (l->hand) {
    gtavi_put(&b, gtavi_tr("In your hands:"));
    gtavi_put(&b, " ");
    gtavi_put(&b, lo_weapon_name(user, l->hand));
    gtavi_put(&b, ". ");
  }
  gtavi_put(&b, gtavi_tr("Apply brings back what is not with you."));
  gtavi_detail_text(d, lo_name(l, i, s_name_buf, (int)sizeof(s_name_buf)), sub, body);
  const uint32_t from = (uint32_t)(page < 0 ? 0 : page) * GTAVI_DETAIL_FIELDS;
  for (uint32_t k = from; k < l->count && k < from + GTAVI_DETAIL_FIELDS; ++k) {
    gtavi_detail_word(gtavi_detail_name_add(d, lo_weapon_name(user, l->spec[k]), ""),
                      lo_card_value(user, i, k, l->spec[k]));
  }
  return 1;
}

static void lo_delete_fn(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  const int32_t i = lo_page_index(user);
  if (!lo_at(user, i) || lo_applying()) {
    return;
  }
  if (lo_resolve(&s_ap, user) == i) {
    s_ap.at = -1;
    s_ap_phase = LO_AP_IDLE;
  }
  gtavi_loadout_delete(user, i);
}
static const char* lo_delete_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  if (!lo_at(user, lo_page_index(user))) {
    return "This loadout is no longer saved";
  }
  if (lo_applying()) {
    return "Wait until the loadout is applied";
  }
  return gtavi_loadout_busy(user) ? "Wait until the loadouts are written" : 0;
}

// --- Rename: the controller keyboard over a draft that starts as the name; Save Name sends it.
static char s_draft[GTAVI_PREFS_NAME_MAX];
static uint32_t s_draft_n;
static const gtavi_keyboard k_lo_kb = GTAVI_KEYBOARD_NAME(s_draft, s_draft_n);
static void lo_save_name_fn(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  const int32_t i = lo_page_index(user);
  if (i >= 0 && !gtavi_keyboard_blank(&k_lo_kb) && gtavi_loadout_rename(user, i, s_draft)) {
    s_ren_at = i;
  }
}
static int lo_renamed(int32_t i, void* user) {
  int32_t at = -1;
  return gtavi_loadout_result(user, &at) == GTAVI_LO_R_RENAMED && at == i && i >= 0;
}
static const char* lo_save_name_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  const int32_t i = lo_page_index(user);
  const gtavi_saved_loadout* l = lo_at(user, i);
  if (!l) {
    return "This loadout is no longer saved";
  }
  if (gtavi_loadout_busy(user)) {
    return s_ren_at >= 0 ? 0 : "Wait until the loadouts are written";
  }
  return gtavi_keyboard_name_reason(&k_lo_kb, l->name.text, lo_renamed(i, user));
}
static void lo_save_name_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const int32_t i = lo_page_index(user);
  const gtavi_saved_loadout* l = lo_at(user, i);
  if (s_ren_at == i && gtavi_loadout_busy(user)) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Writing the new name";
  } else if (l && lo_renamed(i, user) && !gtavi_keyboard_blank(&k_lo_kb) &&
             gtavi_keyboard_name_reason(&k_lo_kb, l->name.text, 1)) {
    out->status = GTAVI_STATUS_DONE;
    out->text = "Renamed";
  }
}
static const char* lo_gone_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return lo_page_index(user) < 0 ? "This loadout is no longer saved" : 0;
}

static const gtavi_menu_item k_lo_page_items[] = {
    {GTAVI_ACTION_F("Apply", lo_apply_fn), .id = LO_ROW_APPLY, .verb = "Equip",
     .reason = lo_apply_reason, .op = lo_apply_op, .detail = lo_card, .flags = GTAVI_ITEM_NO_PIN,
     .desc = "Brings back each saved weapon that is not with you, then puts the saved one in your "
             "hands. Weapons you no longer own are reported."},
    {GTAVI_ACTION_F("Apply Exactly", lo_apply_exact_fn), .id = LO_ROW_APPLY_EXACT,
     .needs = GTAVI_ARM_PUT_AWAY, .verb = "Equip", .reason = lo_apply_exact_reason,
     .op = lo_apply_exact_op, .detail = lo_card,
     .confirm =
         "Put away the guns with you that are not in this loadout (up to 16), except one in your "
         "hands, then bring back the rest? Add in the Weapon Browser brings a weapon back.",
     .flags = GTAVI_ITEM_NO_PIN,
     .desc = "As Apply, but first puts away the guns with you that the loadout lacks, up to 16 "
             "each time. Melee and thrown weapons stay, and so does a gun in your hands."},
    {GTAVI_KEYBOARD_ITEM_F("Rename", &k_lo_kb), .id = LO_ROW_RENAME, .reason = lo_gone_reason,
     .detail = lo_card, .flags = GTAVI_ITEM_NO_PIN, .desc = "Type a new name. Save Name keeps it."},
    {GTAVI_ACTION_F("Save Name", lo_save_name_fn), .id = LO_ROW_SAVE_NAME, .verb = "Save",
     .note = s_draft, .reason = lo_save_name_reason, .op = lo_save_name_op, .detail = lo_card,
     .flags = GTAVI_ITEM_NO_PIN, .desc = "Keeps the name you typed for this loadout."},
    {GTAVI_ACTION_F("Delete Loadout", lo_delete_fn), .id = LO_ROW_DELETE, .verb = "Delete",
     .reason = lo_delete_reason, .detail = lo_card, .confirm = s_page_confirm,
     .flags = GTAVI_ITEM_DESTRUCTIVE | GTAVI_ITEM_RETURN | GTAVI_ITEM_NO_PIN,
     .desc = "Deletes this saved loadout. Your weapons are not touched."},
};
static void lo_page_open(const gtavi_menu_item* from, void* user);
static gtavi_menu_page k_lo_page = {
    GTAVI_PAGE_F("Loadout", k_lo_page_items), .id = 0x5a50,
    .flags = GTAVI_PAGE_VERBATIM_TITLE | GTAVI_PAGE_SAVED_IN(GTAVI_PREFS_FILE_LOADOUTS),
    .on_open = lo_page_open, .hidden = gtavi_rows_hidden};
static void lo_page_open(const gtavi_menu_item* from, void* user) {
  const int32_t i =
      (from && from->id >= LO_ROW_LOADOUT && from->id < LO_ROW_LOADOUT + GTAVI_PREFS_LOADOUTS)
          ? (int32_t)(from->id - LO_ROW_LOADOUT)
          : -1;
  const gtavi_saved_loadout* l = lo_at(user, i);
  gtavi_weapon_scan_restart(user);  // an action here acts on what is with you now
  lo_bind(&s_lo_page, i, user);
  gtavi_keyboard_set(&k_lo_kb, l ? l->name.text : 0);
  s_ren_at = -1;
  lo_page_title(i, user);
}
static void lo_page_title(int32_t i, void* user) {
  const gtavi_saved_loadout* l = lo_at(user, i);
  const char* name =
      l ? lo_name(l, i, s_name_buf, (int)sizeof(s_name_buf)) : gtavi_tr("Saved Loadout");
  gtavi_str_copy(s_page_title, (int)sizeof(s_page_title), name);
  gtavi_writer c;
  gtavi_writer_init(&c, s_page_confirm, (int)sizeof(s_page_confirm));
  const gtavi_arg a = gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME);
  gtavi_put_fmt(&c, "Delete {0}?", &a, 1);
  k_lo_page.title = s_page_title;
  k_lo_page.crumb = s_page_title;
}

// --- The list: Save Current Weapons.
static uint32_t s_save_cut;  // weapons with you that did not fit the loadout at the last save
static const char* lo_save_reason(const gtavi_menu_item* it, void* user);
static void lo_save_fn(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  const gtavi_worker_mem* m = lo_mem(user);
  if (lo_save_reason(0, user)) {
    return;  // a save never takes what has not been read since this character was played
  }
  gtavi_saved_loadout l;
  for (unsigned b = 0; b < sizeof(l); ++b) {
    ((volatile uint8_t*)&l)[b] = 0;  // no memset call in the freestanding blob
  }
  l.character = (uint32_t)gtavi_player_character(m);
  // The one in your hands first, so a full loadout never leaves it out.
  uint32_t hand = 0;
  const int32_t he = gtavi_weapon_in_hand(user, &hand) == 1 ? lo_entry_of(hand) : -1;
  if (he >= 0 && gtavi_weapon_carried(user, he) == 1) {
    l.spec[l.count++] = hand;
    l.hand = hand;
  }
  s_save_cut = 0;
  for (int32_t e = 0; e < (int32_t)GTAVI_WEAPON_COUNT; ++e) {
    if (!gtavi_weapon_entries[e].id || e == he || gtavi_weapon_carried(user, e) != 1) {
      continue;
    }
    if (l.count < GTAVI_PREFS_LOADOUT_WEAPONS) {
      l.spec[l.count++] = gtavi_weapon_entries[e].id;
    } else {
      s_save_cut++;
    }
  }
  uint32_t same = 1;  // "Lucia 2": the character's next number
  for (uint32_t k = 0; k < lo_count(user); ++k) {
    same += gtavi_prefs_of(m)->loadouts[k].character == l.character;
  }
  char name[GTAVI_PREFS_NAME_MAX];
  gtavi_writer o;
  gtavi_writer_init(&o, name, (int)sizeof(name));
  gtavi_put(&o, lo_char_name(l.character));
  gtavi_put(&o, " ");
  gtavi_put_uint(&o, same, 0);
  l.name.kind = GTAVI_PREFS_KIND_LOADOUT;
  l.name.source = GTAVI_PREFS_SRC_NONE;
  gtavi_prefs_name_copy(l.name.text, name);
  gtavi_loadout_save(user, &l);
}
static const char* lo_save_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  if (gtavi_player_character(lo_mem(user)) == GTAVI_CHAR_ANY) {
    return "Waiting for your character";
  }
  if (lo_count(user) >= GTAVI_PREFS_LOADOUTS) {
    _Static_assert(GTAVI_PREFS_LOADOUTS == 8, "the reason names the count");
    return "Up to 8 loadouts: delete one first";
  }
  if (gtavi_loadout_busy(user)) {
    return 0;  // the save in flight shows on the row
  }
  int any = 0;
  for (int32_t e = 0; e < (int32_t)GTAVI_WEAPON_COUNT; ++e) {
    if (!gtavi_weapon_entries[e].id) {
      continue;
    }
    const int w = gtavi_weapon_carried(user, e);
    if (w < 0) {
      return "Checking your weapons";
    }
    any |= w == 1;
  }
  return any ? 0 : "No weapons with you";
}
static void lo_save_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  int32_t at = -1;
  const int32_t r = gtavi_loadout_result(user, &at);
  if (gtavi_loadout_busy(user) && gtavi_loadout_saving(user)) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Saving";
  } else if (r == GTAVI_LO_R_SAVED) {
    static char s_saved[GTAVI_PREFS_NAME_MAX + 112];
    gtavi_writer o;
    gtavi_writer_init(&o, s_saved, (int)sizeof(s_saved));
    gtavi_put(&o, gtavi_tr(gtavi_prefs_file_held(user, GTAVI_PREFS_FILE_LOADOUTS)
                               ? "Kept this session only:"
                               : "Added:"));
    gtavi_put(&o, " ");
    gtavi_put(&o, lo_name(lo_at(user, at), at, s_name_buf, (int)sizeof(s_name_buf)));
    if (s_save_cut) {
      _Static_assert(GTAVI_PREFS_LOADOUT_WEAPONS == 16, "the text names the bound");
      gtavi_put(&o, ". ");
      gtavi_put(&o, gtavi_tr("Left out, past the 16 a loadout holds:"));
      gtavi_put(&o, " ");
      gtavi_put_uint(&o, s_save_cut, 0);
    }
    out->status = s_save_cut ? GTAVI_STATUS_PARTIAL : GTAVI_STATUS_DONE;
    out->text = s_saved;
  } else if (r == GTAVI_LO_R_FULL) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = "No room for another loadout";
  }
}

static const gtavi_menu_item k_lo_save = {
    GTAVI_ACTION_F("Save Current Weapons", lo_save_fn),
    .id = LO_ROW_SAVE,
    .verb = "Save",
    .reason = lo_save_reason,
    .op = lo_save_op,
    .flags = GTAVI_ITEM_NO_PIN,
    .desc =
        "Saves the weapons with you now and the one in your hands, for this character. Ammo "
        "and attachments are not saved."};
static const gtavi_menu_item k_lo_heading = {GTAVI_SECTION_F("Manage")};
static const gtavi_menu_item k_lo_head_jason = {GTAVI_SECTION_F("Jason's Loadouts")};
static const gtavi_menu_item k_lo_head_lucia = {GTAVI_SECTION_F("Lucia's Loadouts")};
static const gtavi_menu_item k_lo_none = {.kind = GTAVI_ITEM_INFO,
                                          .label = "No saved loadouts",
                                          .flags = GTAVI_ITEM_SELECTABLE,
                                          .id = LO_ROW_NONE,
                                          .desc = "Loadouts you save appear here."};

static gtavi_menu_item s_lo_ring[4];
static char s_lo_label[4][GTAVI_PREFS_NAME_MAX + 8];
static char s_lo_note[4][16];
static uint32_t s_lo_next;

static void lo_row_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  lo_apply_state(user, (int32_t)(it->id - LO_ROW_LOADOUT), -1, out);
}
// The list shows the played character's loadouts first, in saved order, then the other
// character's under their own heading. Rows keep each loadout's id (its saved index), so a
// selection follows the loadout, not the row.
enum { LO_AT_HEAD_OTHER = -1, LO_AT_HEAD_MANAGE = -2, LO_AT_SAVE = -3 };
static int32_t lo_mine_count(void* user, int* split) {
  const int c = gtavi_player_character(lo_mem(user));
  const int32_t n = (int32_t)lo_count(user);
  int32_t k = 0;
  for (int32_t i = 0; i < n; ++i) {
    k += (int)lo_at(user, i)->character == c;
  }
  *split = c != GTAVI_CHAR_ANY && k < n;
  return *split ? k : n;
}
// The k-th loadout (0-based) that is the played character's (mine = 1) or not (mine = 0).
static int32_t lo_nth(void* user, int mine, int32_t k) {
  const int c = gtavi_player_character(lo_mem(user));
  const int32_t n = (int32_t)lo_count(user);
  for (int32_t i = 0; i < n; ++i) {
    if (((int)lo_at(user, i)->character == c) == mine && k-- == 0) {
      return i;
    }
  }
  return -1;
}
// Row r: a loadout's saved index (>= 0), or one of LO_AT_*.
static int32_t lo_list_at(void* user, int32_t r) {
  int split = 0;
  const int32_t n = (int32_t)lo_count(user);
  const int32_t mine = lo_mine_count(user, &split);
  if (!split && r < n) {
    return r;
  }
  if (split && r < mine) {
    return lo_nth(user, 1, r);
  }
  if (split && r == mine) {
    return LO_AT_HEAD_OTHER;
  }
  if (split && r <= n) {
    return lo_nth(user, 0, r - mine - 1);
  }
  const int32_t past = r - n - split;  // rows after the loadouts: the Manage heading, then Save
  return (n && past == 0) ? LO_AT_HEAD_MANAGE : LO_AT_SAVE;
}
static int32_t lo_list_count(void* user) {
  int split = 0;
  const int32_t n = (int32_t)lo_count(user);
  (void)lo_mine_count(user, &split);
  return n ? n + split + 2 : 1;  // loadouts, the other character's heading, Manage, Save
}
static const gtavi_menu_item* lo_list_row(int32_t r, void* user) {
  const int32_t i = lo_list_at(user, r);
  if (i == LO_AT_HEAD_OTHER) {
    return gtavi_player_character(lo_mem(user)) == GTAVI_CHAR_LUCIA ? &k_lo_head_jason
                                                                    : &k_lo_head_lucia;
  }
  if (i == LO_AT_HEAD_MANAGE) {
    return &k_lo_heading;
  }
  if (i == LO_AT_SAVE) {
    return &k_lo_save;
  }
  const gtavi_saved_loadout* l = lo_at(user, i);
  if (!l) {
    return &k_lo_none;
  }
  const uint32_t k = s_lo_next++ % 4u;
  gtavi_menu_item* it = &s_lo_ring[k];
  it->kind = GTAVI_ITEM_SUBMENU;
  it->label = lo_name(l, i, s_lo_label[k], (int)sizeof(s_lo_label[k]));
  it->child = &k_lo_page;
  it->id = LO_ROW_LOADOUT + (uint32_t)i;
  gtavi_writer o;
  gtavi_writer_init(&o, s_lo_note[k], (int)sizeof(s_lo_note[k]));
  gtavi_put(&o, lo_char_name(l->character));
  gtavi_put(&o, ", ");
  gtavi_put_uint(&o, l->count, 0);
  it->note = s_lo_note[k];
  it->op = lo_row_op;
  it->detail = lo_card;
  it->flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM;
  it->desc = "Apply it, rename it or delete it.";
  return it;
}
// The "n / total" counter counts the loadouts and Save, never a heading.
static int32_t lo_list_ordinal(int32_t row, int32_t* total, void* user) {
  const int32_t n = (int32_t)lo_count(user);
  *total = n + 1;
  int32_t k = 0;
  for (int32_t r = 0; r <= row; ++r) {
    const int32_t at = lo_list_at(user, r);
    k += at >= 0 || at == LO_AT_SAVE;
  }
  return k;
}

static void lo_list_open(const gtavi_menu_item* from, void* user) {
  (void)from;
  gtavi_weapon_scan_restart(user);  // Save acts on what is with you now
}
const gtavi_menu_page gtavi_loadouts_page = {
    .title = "Saved Loadouts",
    .on_open = lo_list_open,
    .id = 0x5a00,
    .crumb = "Loadouts",
    .flags = GTAVI_PAGE_SAVED_IN(GTAVI_PREFS_FILE_LOADOUTS),
    .count = lo_list_count,
    .row = lo_list_row,
    .ordinal = lo_list_ordinal};

// --- Put Away. The firearms with you when the page opens, in catalog order; one picked up while it
// is open joins at the end. Rows never move or leave while the page is open, because a press only
// knows its row; a gun put away keeps its row and its result. The page does not know what is owned
// (the menu reads that only for the open card), so a gun you found comes back from the worker as
// NOT_OWNED with nothing sent.
#define PA_ROW_FIRST 0x5310u  // + the weapon's catalog index
#define PA_ROW_NONE 0x5301u
static uint8_t s_pa_list[GTAVI_WEAPON_COUNT];
static int32_t s_pa_n;
static int s_pa_char;  // the played character the list was gathered for
static int pa_firearm(int32_t e) {
  return gtavi_weapon_entries[e].category < GTAVI_WGIVE_CLASS_LIMIT;
}
static int pa_has(int32_t e) {
  for (int32_t i = 0; i < s_pa_n; ++i) {
    if (s_pa_list[i] == e) {
      return 1;
    }
  }
  return 0;
}
static void pa_gather(void* user) {
  const int c = gtavi_player_character(lo_mem(user));
  if (c != s_pa_char) {  // another character's guns and results are not this one's
    s_pa_char = c;
    s_pa_n = 0;
  }
  for (int32_t e = 0; e < (int32_t)GTAVI_WEAPON_COUNT && s_pa_n < (int32_t)GTAVI_WEAPON_COUNT;
       ++e) {
    if (pa_firearm(e) && gtavi_weapon_carried(user, e) == 1 && !pa_has(e)) {
      s_pa_list[s_pa_n++] = (uint8_t)e;
    }
  }
}
static void pa_open(const gtavi_menu_item* from, void* user) {
  (void)from;
  s_pa_n = 0;
  s_pa_char = gtavi_player_character(lo_mem(user));
  pa_gather(user);
}
static int32_t pa_entry_of(const gtavi_menu_item* it) {
  const uint32_t e = it ? it->id - PA_ROW_FIRST : GTAVI_WEAPON_COUNT;
  return e < GTAVI_WEAPON_COUNT ? (int32_t)e : -1;
}
static int pa_any_pending(void* user) {
  for (int32_t i = 0; i < s_pa_n; ++i) {
    if (gtavi_weapon_stow_result(user, gtavi_weapon_entries[s_pa_list[i]].id) ==
        GTAVI_WSTOW_R_PENDING) {
      return 1;
    }
  }
  return 0;
}
// Refused before the press: the gun in your hands (a stow from the hands is not proven), a reading
// not in yet, or another stow or an apply running.
static const char* pa_reason_at(int32_t e, void* user) {
  if (e < 0) {
    return "Not in this build";
  }
  const uint32_t spec = gtavi_weapon_entries[e].id;
  if (gtavi_weapon_stow_result(user, spec) == GTAVI_WSTOW_R_PENDING) {
    return 0;  // its progress shows; the press sends nothing while it runs
  }
  if (lo_applying()) {
    return "A loadout is being applied";
  }
  if (pa_any_pending(user)) {
    return "Another gun is being put away";
  }
  const int with = gtavi_weapon_carried(user, e);
  if (with == 0) {
    return "No longer with you";
  }
  uint32_t hand = 0;
  if (with < 0 || gtavi_weapon_in_hand(user, &hand) != 1) {
    return "Checking your weapons";
  }
  return hand == spec ? "In your hands: switch to another weapon first" : 0;
}
static const char* pa_reason(const gtavi_menu_item* it, void* user) {
  return pa_reason_at(pa_entry_of(it), user);
}
static void pa_press(int row, int32_t value, void* user) {
  (void)value;
  if (row < 0 || row >= s_pa_n || gtavi_player_character(lo_mem(user)) != s_pa_char) {
    return;  // a switch empties the list: the row shown was another character's
  }
  const int32_t e = s_pa_list[row];
  // By index, never a local gtavi_menu_item: zeroing one is a memset the blob has no symbol for.
  if (gtavi_weapon_stow_result(user, gtavi_weapon_entries[e].id) == GTAVI_WSTOW_R_PENDING ||
      pa_reason_at(e, user)) {
    return;  // its state moved under the press: nothing is sent
  }
  gtavi_feature_weapon_stow(row, e, user);
}
static void pa_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const int32_t e = pa_entry_of(it);
  const int32_t r =
      e >= 0 ? gtavi_weapon_stow_result(user, gtavi_weapon_entries[e].id) : GTAVI_WSTOW_R_NONE;
  if (r == GTAVI_WSTOW_R_NONE) {
    return;
  }
  out->text = lo_stow_words(r);
  out->status = r == GTAVI_WSTOW_R_PENDING      ? GTAVI_STATUS_PENDING
                : lo_put_away(r)                ? GTAVI_STATUS_DONE
                : r == GTAVI_WSTOW_R_UNVERIFIED ? GTAVI_STATUS_PARTIAL
                                                : GTAVI_STATUS_FAILED;
}
static const gtavi_menu_item k_pa_none = {.kind = GTAVI_ITEM_INFO,
                                          .label = "No guns with you",
                                          .flags = GTAVI_ITEM_SELECTABLE,
                                          .id = PA_ROW_NONE,
                                          .desc = "The guns you carry are listed here."};
static gtavi_menu_item s_pa_ring[4];
static uint32_t s_pa_next;
static int32_t pa_count(void* user) {
  pa_gather(user);
  return s_pa_n ? s_pa_n : 1;
}
static const gtavi_menu_item* pa_row(int32_t r, void* user) {
  if (r < 0 || r >= s_pa_n) {
    return &k_pa_none;
  }
  const int32_t e = s_pa_list[r];
  // Field by field into the zeroed ring: a local item and a copy are a memset and a memcpy the
  // blob has no symbols for.
  gtavi_menu_item* it = &s_pa_ring[s_pa_next++ % 4u];
  it->kind = GTAVI_ITEM_ACTION;
  it->label = lo_weapon_name(user, gtavi_weapon_entries[e].id);
  it->on_change = pa_press;
  it->id = PA_ROW_FIRST + (uint32_t)e;
  it->verb = "Put Away";
  it->reason = pa_reason;
  it->op = pa_op;
  it->confirm = "Put this gun away? It stays yours; Add in the Weapon Browser brings it back.";
  it->flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM;
  it->desc =
      "Puts it away: still yours, not carried, as a gun you just bought is. Add in the "
      "Weapon Browser brings it back.";
  return it;
}
const gtavi_menu_page gtavi_put_away_page = {.title = "Put Away",
                                             .id = 0x5300,
                                             .crumb = "Put Away",
                                             .on_open = pa_open,
                                             .count = pa_count,
                                             .row = pa_row};

// The kits' weapons: the firearms of each stock loadout in the game's loadout table, in its order.
// Its melee weapon, tools and throwables are not named.
#define LO_KIT_WEAPONS 3u
static const uint32_t k_kits[][LO_KIT_WEAPONS] = {
    // LO_AIR_FINAL_LUCIA_RIFLE: PISTOL_POLYMER, AUTORIFLE_CARBINE
    {0x5875b5dcu, 0x298d4e30u},
    // LO_COA_RAID_LUCIA: TACRIFLE_MARKSMAN_ADV, PISTOL_POLYMER, REVOLVER_HEAVY
    {0xcf339c0du, 0x5875b5dcu, 0xa96d4140u},
    // LO_COA_RAID_JASON: SNIPER_SERVICE, PISTOL_TACTICAL, SMG_TACTICAL
    {0x2f824957u, 0x9fcad864u, 0x3b209582u},
    // LO_COA_SHIP_JASON: AUTORIFLE_SPECIAL, PISTOL_TACTICAL, SMG_TACTICAL
    {0xb371b958u, 0x9fcad864u, 0x3b209582u},
};
#define LO_KIT_COUNT ((int32_t)(sizeof(k_kits) / sizeof(k_kits[0])))
// Kit k's weapon i as the game names it, 0 past its last one or without a name: no generated label
// stands in for it.
static const char* lo_kit_name(int32_t k, uint32_t i, void* user) {
  const int32_t e = lo_entry_of(k_kits[k][i]);
  return e < 0
             ? 0
             : gtavi_worker_label_text((gtavi_worker_mem*)user, gtavi_weapon_entries[e].label_hash);
}
static uint32_t lo_kit_size(int32_t k) {
  uint32_t n = 0;
  while (n < LO_KIT_WEAPONS && k_kits[k][n]) {
    ++n;
  }
  return n;
}
#define LO_KIT_NAMES_LEN (LO_KIT_WEAPONS * GTAVI_TEXT_LEN + 16)  // three whole names
static char s_kit_names[sizeof(k_kits) / sizeof(k_kits[0])][LO_KIT_NAMES_LEN];
const char* gtavi_weapon_kit_names(int32_t k, void* user) {
  static const char* const k_list[LO_KIT_WEAPONS] = {"{0}.", "{0} and {1}.", "{0}, {1} and {2}."};
  if (k < 0 || k >= LO_KIT_COUNT || !user) {
    return 0;
  }
  // Each name is copied out of the text cache before the next lookup, which may reuse its slot.
  char names[LO_KIT_WEAPONS][GTAVI_TEXT_LEN];
  gtavi_arg a[LO_KIT_WEAPONS];
  const uint32_t n = lo_kit_size(k);
  for (uint32_t i = 0; i < n; ++i) {
    const char* game = lo_kit_name(k, i, user);
    if (!game) {
      return 0;
    }
    gtavi_str_copy(names[i], (int)sizeof(names[i]), game);
    a[i].s = names[i];
    a[i].v = 0;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, s_kit_names[k], (int)sizeof(s_kit_names[k]));
  gtavi_put_fmt(&w, k_list[n - 1u], a, (int)n);
  return w.truncated ? 0 : s_kit_names[k];
}
int gtavi_weapon_kit_joined(int32_t k, char* buf, int cap, void* user) {
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  int named = k >= 0 && k < LO_KIT_COUNT && user;
  const uint32_t n = named ? lo_kit_size(k) : 0;
  for (uint32_t i = 0; named && i < n; ++i) {
    const char* game = lo_kit_name(k, i, user);
    named = game != 0;
    gtavi_put(&w, i && game ? " + " : "");
    gtavi_put(&w, game);
  }
  if (!named || w.truncated) {
    if (cap > 0 && buf) {
      buf[0] = 0;
    }
    return 0;
  }
  return w.len;
}
