// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// People page: the list of people with you, each person's own page, group orders, rides, Looked At
// and Recently Left.

#include "menu/features/people/people_pages.h"
#include "generated/catalog_places.h"
#include "menu/core/worker_access.h"
#include "menu/features/menu_pages.h"
#include "menu/features/people/people_pages_animations.h"
#include "menu/features/people/people_pages_nearby.h"
#include "menu/features/player/player_pages.h"
#include "menu/features/settings/settings_pages.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/spawning/spawning_pages_play_as.h"
#include "menu/features/teleport/teleport_pages.h"
#include "menu/features/teleport/teleport_pages_places.h"
#include "menu/features/vehicle/vehicle.h"
#include "menu/features/weapons/weapons_pages.h"
#include "menu/features/weapons/weapons_pages_loadouts.h"
#include "menu/ui/menu_catalog.h"
#include "menu/ui/menu_format.h"
#include "menu/ui/menu_slots.h"

// Waypoint Ride: somebody at the wheel of the vehicle you ride in as a passenger drives you to the
// map waypoint. The row (0x4e02) is on the driver's page: a pace, then the ride's state (progress =
// share of the distance covered, never a time). Cross again stops the ride.
static const char* const k_ride_speeds[] = {"Normal", "Fast", "Very Fast"};
static int32_t g_ride_speed;
// The pace stepper's index as the worker's speed (Very Fast: 45 m/s through
// the cruise speed; the ride starts at Fast and reads Very Fast once that is sent).
static int32_t ride_pace_of(int32_t v) {
  return v == 2 ? GTAVI_CH_VERY_FAST : v == 1 ? GTAVI_CH_FAST : GTAVI_CH_NORMAL;
}
#define RIDE_VERY_FAST_NOTE \
  "Very Fast asks the driver for more than Fast; the game may not drive that quickly."
static const char* ride_go_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  (void)user;
  return g_ride_speed == 2 ? RIDE_VERY_FAST_NOTE : 0;
}
static GTAVI_OUTLINE int ride_running(void* user) {
  gtavi_op_state o = {0};
  gtavi_chauffeur_op(0, &o, user);
  return gtavi_op_running(o.status);
}
static int ride_pace_differs(void* user);
static void drive_asked(uint32_t row, const gtavi_catalog_entry* e);
// While the ride drives (ACTIVE), Cross with another pace sets it, and with the same pace sends
// them on to the waypoint as it is now; it never ends the ride (Stop the Ride does).
static void ride_go(int row, int32_t v, void* user) {
  (void)row;
  gtavi_op_state o = {0};
  gtavi_chauffeur_op(0, &o, user);
  if (o.status == GTAVI_STATUS_ACTIVE && ride_pace_differs(user)) {
    gtavi_chauffeur_set_speed(user, ride_pace_of(v));
    return;
  }
  gtavi_chauffeur_request(user, ride_pace_of(v));
  drive_asked(0, 0);  // the ride is this row's now: no Drive To destination shows it
}
static void ride_cancel(const gtavi_menu_item* it, void* user) {
  (void)it;
  if (ride_pace_differs(user)) {
    gtavi_chauffeur_set_speed(user, ride_pace_of(g_ride_speed));
    return;
  }
  gtavi_chauffeur_stop(user);  // ends the ride where you are; the driver waits at the wheel
}

// People: recruit someone near you or the person you aim at, at most GTAVI_ACTORS_MAX, then per
// person: hold or follow, play a performance, dismiss. A row is keyed by the person's session id,
// never their slot, so the page of somebody dismissed locks instead of acting on whoever took the
// slot. Results are the worker's (gtavi_actor_op), shown on the row that asked. Ids:
// 0x0b01..0x0b13, rows per person 0x00b10000 + id, their Performances row PEOPLE_PERF_ID + id.
GTAVI_SHARED uint32_t
    s_people_req_row;  // the row whose action the worker's last outcome belongs to
GTAVI_SHARED uint32_t s_people_req_actor;
static uint32_t s_people_id;      // the person whose page is open
static int32_t s_people_hold;     // Hold Position as the worker reports it (refreshed per row)
static int32_t s_people_protect;  // Protect as the worker reports it (protected_on)
static int32_t s_people_guard;    // Bodyguard as the worker reports it
static char s_people_with[24];    // "With You (2 of 4)"
static char s_people_label[4][PEOPLE_NAME_CAP];
static char s_people_note[4][32];  // "Holding, 12 m", "Ready to drive you, 1.0 km"
static unsigned s_people_next;

static int people_find(void* user, uint32_t id, gtavi_actor_info* out) {
  gtavi_actor_info a[GTAVI_ACTORS_MAX];
  const int n = gtavi_actor_list(user, a, (int)GTAVI_ACTORS_MAX);
  for (int i = 0; i < n; ++i) {
    if (a[i].id == id) {
      *out = a[i];
      return 1;
    }
  }
  return 0;
}
static const char* people_state_text(const gtavi_actor_info* a) {
  const uint32_t state = a->state;
  if (state == GTAVI_ACTOR_STOPPING) return "Stopping";
  if (state == GTAVI_ACTOR_STOP_INCOMPLETE || state == GTAVI_ACTOR_WHEEL_UNCONFIRMED)
    return "Stop incomplete";
  if (state == GTAVI_ACTOR_BOARDING) return "Getting in";
  if (state == GTAVI_ACTOR_IDLE) return "Ready";
  if (state == GTAVI_ACTOR_STOPPED) return "Stopped";
  if (state == GTAVI_ACTOR_STROLL_STARTING) return "Starting to stroll";
  if (state == GTAVI_ACTOR_GO_STARTING) return "Starting";
  if (state == GTAVI_ACTOR_WALKING) return "Walking there";
  if (state == GTAVI_ACTOR_STROLLING) return "Strolling around";
  if (state == GTAVI_ACTOR_HOLD_UNCONFIRMED) return "Hold uncertain";
  if (state == GTAVI_ACTOR_FOLLOW_UNCONFIRMED) return "Follow uncertain";
  if (state == GTAVI_ACTOR_FOLLOWING) return a->group_member ? "In your group" : "Follow ordered";
  return state == GTAVI_ACTOR_HOLDING   ? "Hold ordered"
         : state == GTAVI_ACTOR_JOINING ? "Joining"
         : state == GTAVI_ACTOR_STRAYED ? "Join unconfirmed"
                                        : "With you";
}
// A recovery join needs the player's help even when membership already reads true.
static const char* people_join_help(const gtavi_actor_info* a, int32_t* status) {
  int32_t ignored;
  if (a->regroup_prompt) {
    return gtavi_actor_result_text(a->regroup_prompt, status ? status : &ignored);
  }
  if (status) *status = GTAVI_STATUS_PENDING;
  return "Still joining you";
}
static int people_retry_follow(const gtavi_actor_info* a) {
  return a->group_member && !a->resume_follow && !a->spawned && !a->animal && !a->bodyguard &&
         a->distance >= 0.0f && a->distance <= GTAVI_ACTOR_JOIN_RANGE_M;
}
static const char* people_follow_help(const gtavi_actor_info* a) {
  if (a->resume_follow) {
    return "They may still follow. Choose Follow Me to resume automatic rejoining or Hold "
           "Position to ask them to stay.";
  }
  return a->spawned
             ? "They may still follow after Turn Off All Features. If they walk away, try Bring "
               "to Me. Use Hold Position to ask them to stay."
             : "Check their movement. If they walk away, try Bring to Me.";
}
static const char* people_stop_help(const gtavi_actor_info* a) {
  switch (a->state) {
    case GTAVI_ACTOR_FOLLOW_UNCONFIRMED:
      return "Cannot verify this person. Check what they do before trying Follow Me again.";
    case GTAVI_ACTOR_HOLD_UNCONFIRMED:
      return "Hold is off. The last order may still be in effect. Choose Hold Position to ask "
             "again or Follow Me to rejoin.";
    case GTAVI_ACTOR_STOPPING:
      return "Checking that the order ended. Wait before giving another order.";
    case GTAVI_ACTOR_WHEEL_UNCONFIRMED:
      return "Take the Wheel is off. They may still get in or wait in the car. Check before giving another order.";
    case GTAVI_ACTOR_STOP_INCOMPLETE:
      return a->spawned
                 ? "They may still be moving. Retry Turn Off All Features in Settings, or choose Remove."
                 : "They may still be moving. Retry Turn Off All Features in Settings, or choose Dismiss.";
    case GTAVI_ACTOR_IDLE:
    case GTAVI_ACTOR_STOPPED:
      return "No active order. Choose Hold Position to keep them here or Follow Me to call them back.";
    default:
      return 0;
  }
}
// A departure as the worker saw it (gtavi_actor_departures): never "left" before that.
static const char* people_depart_note(const gtavi_actor_depart_info* d) {
  switch (d->outcome) {
    case GTAVI_DEPART_PENDING:
      return "Leaving";
    case GTAVI_DEPART_RELEASED:
      return !d->sent ? "Not confirmed" : d->why == GTAVI_DEPART_WHY_DIED ? "Died" : "Released";
    case GTAVI_DEPART_DELETED:
      return "Removed";
    case GTAVI_DEPART_UNRESOLVED:
      return "Not confirmed";
    case GTAVI_DEPART_LOST:
      return "Gone";
    case GTAVI_DEPART_UNCLAIMED:
      return "Not claimed";
    default:
      return "";
  }
}
static const char* people_depart_desc(const gtavi_actor_depart_info* d) {
  switch (d->outcome) {
    case GTAVI_DEPART_PENDING:
      return "Checking that the game has taken them back.";
    case GTAVI_DEPART_RELEASED:
      return !d->sent                               ? "Removal not confirmed"
             : d->why == GTAVI_DEPART_WHY_DIED      ? "They died; the menu let them go."
             : d->why == GTAVI_DEPART_WHY_CHARACTER ? "You switched character, so they left."
             : d->why == GTAVI_DEPART_WHY_JOIN_FAILED
                 ? "They would not join you; the menu let them go."
                 : "They went back to their day. The menu no longer holds them.";
    case GTAVI_DEPART_DELETED:
      return "You spawned them, so they were removed from the world.";
    case GTAVI_DEPART_UNRESOLVED:
      return d->spawned ? "The menu could not confirm that they were removed. They may still be "
                          "there. Nothing more is sent."
                        : "The menu could not confirm that the game took them back. Nothing more "
                          "is sent; they may stay around.";
    case GTAVI_DEPART_LOST:
      return "They disappeared before they could leave. Nothing was left to release.";
    case GTAVI_DEPART_UNCLAIMED:
      if (d->spawned) return "Removal not confirmed";
      return d->why == GTAVI_DEPART_WHY_SPAWN_OBSERVED
                 ? "Someone like them appeared, but the menu cannot yet prove it made them, so it "
                   "did not take them and will not remove them."
                 : "A spawn the menu could not safely identify. Someone may have appeared; the "
                   "menu did not take them and will not remove them.";
    default:
      return "";
  }
}
static void people_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  if (!user) return;
  const int asked = it->id == s_people_req_row && s_people_req_actor == s_people_id;
  const int follow = it->id == GTAVI_ACTOR_FOLLOW_ID;
  if (follow || (asked && it->id == 0x0b12)) {
    gtavi_actor_info a;
    if (people_find(user, s_people_id, &a) &&
        ((follow && a.regroup_prompt == GTAVI_ACTOR_R_LEADER_REPLACED) ||
         (asked && a.state == GTAVI_ACTOR_JOINING))) {
      // A press on the replaced reason's row shows its own result first, then the reason again.
      if (asked) gtavi_actor_order_op(user, s_people_id, out);
      if (!out->status || a.state == GTAVI_ACTOR_JOINING) {
        out->text = people_join_help(&a, &out->status);
        out->progress = -1;
      }
      return;
    }
  }
  if (it->id != s_people_req_row) return;
  if (it->id == 0x0b01 || it->id == 0x0b02) {
    const int source = it->id == 0x0b01 ? GTAVI_ACTOR_SRC_NEAREST : GTAVI_ACTOR_SRC_AIMED;
    gtavi_actor_recruit_op(user, source, out);
    return;
  }
  if (s_people_req_actor && !asked) return;
  gtavi_actor_order_op(user, s_people_req_actor, out);
}
static void people_recruit_nearest(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  if (gtavi_actor_recruit(user, GTAVI_ACTOR_SRC_NEAREST)) {
    s_people_req_row = 0x0b01;
    s_people_req_actor = 0;
  }
}
static void people_recruit_aimed(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  if (gtavi_actor_recruit(user, GTAVI_ACTOR_SRC_AIMED)) {
    s_people_req_row = 0x0b02;
    s_people_req_actor = 0;
  }
}
static void people_spawn_lookalike(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  if (gtavi_actor_spawn_entry(user, 0)) {
    s_people_req_row = 0;
  }
}
static void people_lookalike_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_actor_spawn_op(user, 0, out);
}
static void people_dismiss_all(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_actor_dismiss_all(user);
  s_people_req_row = 0x0b03;
  s_people_req_actor = 0;
}
static int32_t people_count_list(void* user) {
  gtavi_actor_info a[GTAVI_ACTORS_MAX];
  return gtavi_actor_list(user, a, (int)GTAVI_ACTORS_MAX);
}
static const char* people_none_left(void* user) {
  return people_count_list(user) > 0 ? 0 : "Nobody is with you";
}
// Two sections before the people with you: Add Someone (recruit or spawn) and
// Around You (who and what is near: Nearby People, Looked At, Get In for a looked-at vehicle).
static const gtavi_menu_item k_people_section_recruit = {GTAVI_SECTION_F("Add Someone")};
static const gtavi_menu_item k_people_section_around = {GTAVI_SECTION_F("Around You")};
static const gtavi_menu_item k_people_nearest = {
    GTAVI_ACTION_F("Recruit Nearest", people_recruit_nearest),
    .id = 0x0b01,
    .verb = "Recruit",
    .unavailable = gtavi_actor_recruit_unavailable,
    .op = people_op,
    .desc =
        "Ask the nearest person within 10 m to follow you. Never someone a story mission uses."};
static const gtavi_menu_item k_people_aimed = {
    GTAVI_ACTION_F("Recruit Target", people_recruit_aimed),
    .id = 0x0b02,
    .verb = "Recruit",
    .unavailable = gtavi_actor_recruit_unavailable,
    .op = people_op,
    .desc =
        "Ask the person you aim at to follow you. Pin this to the Quick Wheel to recruit while "
        "you aim."};
static const gtavi_menu_item k_people_lookalike = {
    GTAVI_ACTION_F("Spawn a Lookalike", people_spawn_lookalike),
    .id = 0x0b05,
    .needs = GTAVI_ARM_PEDTASK,
    .verb = "Spawn",
    .flags = GTAVI_ITEM_EXPERIMENTAL,
    .unavailable = gtavi_actor_spawn_unavailable,
    .op = people_lookalike_op,
    .desc =
        "Copies a nearby person's model within 30 m. If the closest is unusable, tries others. "
        "Check State under With You. To ask them to stay, use Hold Position."};
static const gtavi_menu_item k_people_spawn_browse = {
    GTAVI_SUBMENU_F("Spawn Someone", &gtavi_browser_groups_page),
    .data = &k_ped_view,
    .id = 0x0b06,
    .needs = GTAVI_ARM_PEDTASK,
    .unavailable = gtavi_actor_spawn_unavailable,
    .desc =
        "Pick a person or animal model. Check State under With You. To ask them to stay, "
        "set Hold Position to On if available."};
static gtavi_menu_item s_people_section_with = {GTAVI_SECTION_F(s_people_with)};
static const gtavi_menu_item k_people_nobody = {.kind = GTAVI_ITEM_INFO,
                                                .label = "Nobody with you yet",
                                                .flags = GTAVI_ITEM_SELECTABLE,
                                                .id = 0x0b04,
                                                .desc =
                                                    "Recruit someone nearby, or the person "
                                                    "you aim at."};
// Keep Up is off by default, saved across sessions and reset by Turn Off All Features.
static const gtavi_menu_item k_people_keep_up = {
    GTAVI_TOGGLE_F("Keep Up", &s_people_keep_up, gtavi_feature_keep_up), .id = 0x0b27,
    .holds = GTAVI_HOLDS_WITH_OWNER,
    .target = GTAVI_TARGET_PERSON,  // gtavi_menu_release_rows
    .desc =
        "Tries to bring followers back when they fall more than 80 m behind. Not while you "
        "are in a vehicle or playing as someone else, or for someone told to hold."};
static const gtavi_menu_item k_people_dismiss_all = {
    GTAVI_ACTION_F("Dismiss All", people_dismiss_all),
    .id = 0x0b03,
    .verb = "Dismiss",
    .unavailable = people_none_left,
    .op = people_op,
    .desc = "People you spawned are removed from the world. Everyone else goes about their day."};

// People > Everyone (shown from two people up): one order for everyone with you. The worker asks
// each person in turn with that person's own checks (gtavi_actor_all), so a group order succeeds,
// is refused or fails exactly as the same press on each page would. The row that started it shows
// how many it reached; Follow Me counts checked orders, not movement.
static const gtavi_menu_item k_people_section_all = {GTAVI_SECTION_F("Everyone")};
static uint32_t s_all_row;
static int32_t s_all_guard_pick = 1;
static int32_t s_all_protect_pick = 1;
static const char* const k_all_off_on[] = {"Off", "On"};
static char s_all_text[GTAVI_SCENE_VALUE + 32];
static void people_all_send(uint32_t row, int32_t req, void* user) {
  if (gtavi_actor_all(user, req)) {
    s_all_row = row;
    s_people_req_row = 0;  // a batch reuses the same order channel
  }
}
static void people_all_follow(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  people_all_send(0x0b5e, GTAVI_ACTOR_REQ_FOLLOW, user);
}
static void people_all_hold(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  people_all_send(0x0b5f, GTAVI_ACTOR_REQ_HOLD, user);
}
static void people_all_guard(int row, int32_t v, void* user) {
  (void)row;
  people_all_send(0x0b63, v ? GTAVI_ACTOR_REQ_BODYGUARD_ON : GTAVI_ACTOR_REQ_BODYGUARD_OFF, user);
}
static void people_all_protect(int row, int32_t v, void* user) {
  (void)row;
  people_all_send(0x0b64, v ? GTAVI_ACTOR_REQ_PROTECT : GTAVI_ACTOR_REQ_UNPROTECT, user);
}
static const char* people_all_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (m && gtavi_ac_all_state(user) == GTAVI_AC_ALL_RUNNING) {
    return 0;  // the running order shows on its row
  }
  return people_count_list(user) < 2 ? "For two or more people" : 0;
}
// A count of the people asked into s_all_text: {0} done, {1} of them, {2} the reason (may be NULL
// when the sentence has no {2}).
static const char* people_all_count(const char* en, uint32_t done, uint32_t total,
                                    const char* why) {
  gtavi_writer w;
  gtavi_writer_init(&w, s_all_text, (int)sizeof(s_all_text));
  const gtavi_arg a[3] = {GTAVI_ARG_INT((int32_t)done), GTAVI_ARG_INT((int32_t)total),
                          GTAVI_ARG_WORD(why)};
  gtavi_put_fmt(&w, en, a, 3);
  return s_all_text;
}
static void people_all_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  out->status = GTAVI_STATUS_NONE;
  out->progress = -1;
  out->text = 0;
  out->count = 0;
  out->total = 0;
  if (!m || !it || it->id != s_all_row || gtavi_ac_all_state(user) == GTAVI_AC_ALL_IDLE) {
    return;
  }
  const uint32_t total = gtavi_ac_all_total(user);
  const int follow = gtavi_ac_all_req(user) == GTAVI_ACTOR_REQ_FOLLOW;
  if (gtavi_ac_all_state(user) == GTAVI_AC_ALL_RUNNING) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = people_all_count("{0} of {1} asked", gtavi_ac_all_next(user), total, 0);
    return;
  }
  const uint32_t pending = follow ? gtavi_ac_all_pending_id(user) : 0;
  if (pending) {
    gtavi_actor_info a;
    out->status = GTAVI_STATUS_PENDING;
    out->text = people_find(user, pending, &a) ? people_join_help(&a, &out->status) : "Working";
    return;
  }
  if (!gtavi_recent(m, gtavi_ac_all_tick(user))) {
    return;
  }
  if (gtavi_ac_all_state(user) == GTAVI_AC_ALL_CANCELLED) {
    out->status = GTAVI_STATUS_CANCELLED;
    out->text = people_all_count(
        follow ? "{0} of {1} accepted, then stopped" : "{0} of {1} done, then stopped",
        gtavi_ac_all_ok(user), total, 0);
    return;
  }
  const uint32_t ok = gtavi_ac_all_ok(user);
  const char* count = follow ? "Follow orders: {0} of {1}" : "{0} of {1} done";
  if (ok >= total && !gtavi_ac_all_failed(user)) {
    out->status = GTAVI_STATUS_DONE;
    out->text = people_all_count(count, ok, total, 0);
    return;
  }
  // Include the first refusal, if there was one.
  int32_t st = GTAVI_STATUS_NONE;
  const char* why =
      gtavi_ac_all_failed(user) ? gtavi_actor_result_text(gtavi_ac_all_fail_r(user), &st) : 0;
  out->status = GTAVI_STATUS_PARTIAL;
  out->count = (int32_t)ok;
  out->total = (int32_t)total;
  if (why) count = follow ? "Follow orders: {0} of {1}. {2}" : "{0} of {1}. {2}";
  out->text = people_all_count(count, ok, total, why);
}
static const gtavi_menu_item k_people_all_follow = {
    GTAVI_ACTION_F("Follow Me", people_all_follow),
    .id = 0x0b5e,
    .verb = "Call",
    .flags = GTAVI_ITEM_EXPERIMENTAL,
    .unavailable = people_all_unavailable,
    .op = people_all_op,
    .desc =
        "Asks everyone to follow you. Counts orders, not movement. If someone you spawned "
        "is strolling, use Hold Position on them first."};
static const gtavi_menu_item k_people_all_hold = {
    GTAVI_ACTION_F("Hold Position", people_all_hold),
    .id = 0x0b5f,
    .verb = "Hold",
    .flags = GTAVI_ITEM_EXPERIMENTAL,
    .unavailable = people_all_unavailable,
    .op = people_all_op,
    .desc = "Asks everyone with you to wait. Follow Me calls them back."};
static const gtavi_menu_item k_people_all_guard = {
    GTAVI_PARAM_OPTIONS_F("Bodyguards", &s_all_guard_pick, k_all_off_on, 2, people_all_guard),
    .id = 0x0b63,
    .verb = "Apply",
    .flags = GTAVI_ITEM_EXPERIMENTAL,
    .unavailable = people_all_unavailable,
    .op = people_all_op,
    .desc =
        "Left/Right picks On or Off, Cross applies it to everyone with you: they fight for you."};
static const gtavi_menu_item k_people_all_protect = {
    GTAVI_PARAM_OPTIONS_F("Protect", &s_all_protect_pick, k_all_off_on, 2, people_all_protect),
    .id = 0x0b64,
    .verb = "Apply",
    .flags = GTAVI_ITEM_EXPERIMENTAL,
    .unavailable = people_all_unavailable,
    .op = people_all_op,
    .desc =
        "Left/Right picks On or Off, Cross applies it to everyone with you: they cannot be hurt."};

// --- One person's page.
static const char* people_gone(void* user) {
  gtavi_actor_info a;
  return people_find(user, s_people_id, &a) ? 0 : "They are no longer with you";
}
// A person's distance in the theme's units, as the Places card shows it ("12 m", "7.8 km", "40
// ft").
static char* people_distance(char* o, char* end, float metres, void* user) {
  gtavi_writer w;
  gtavi_writer_init(&w, o, (int)(end - o + 1));
  gtavi_put_distance(&w, metres, gtavi_units_imperial(user));
  return o + w.len;
}
// Beyond the automatic rejoin range the page points at Bring to Me.
static int people_far(void* user) {
  gtavi_actor_info a;
  return people_find(user, s_people_id, &a) && a.far && !a.played;
}
static const char* people_state_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  gtavi_actor_info a;
  if (!people_find(user, s_people_id, &a)) return 0;
  const char* help = people_stop_help(&a);
  if (help) return help;
  if (!a.played && a.state == GTAVI_ACTOR_JOINING) return people_join_help(&a, 0);
  if (!a.played && a.resume_follow && !a.spawned) {
    return "Automatic rejoining and Keep Up paused for them. Use Follow Me nearby on foot to "
           "resume, or Dismiss.";
  }
  if (!a.played && people_retry_follow(&a)) {
    return "If they walk away, try Follow Me on foot nearby. Watch what they do. Bring to Me moves "
           "them.";
  }
  if (!a.played && a.state == GTAVI_ACTOR_FOLLOWING) return people_follow_help(&a);
  if (!a.played && a.state == GTAVI_ACTOR_HOLDING)
    return "Hold order sent. They may still fight or flee.";
  return a.far && !a.played ? "Too far away to rejoin automatically. Try Bring to Me below." : 0;
}
static const char* people_call_back_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  gtavi_actor_info a;
  if (people_far(user)) return "Too far away to call back from here: use Bring to Me (below).";
  if (!people_find(user, s_people_id, &a)) return 0;
  if (a.resume_follow && !a.spawned) {
    return "Automatic rejoining and Keep Up paused for them. Use Follow Me nearby on foot to "
           "resume, or Dismiss.";
  }
  if (a.resume_follow) return people_follow_help(&a);
  if (people_retry_follow(&a)) {
    return "Ask them to leave and rejoin your group once. They may not rejoin. Check their "
           "movement.";
  }
  return a.at_wheel ? "Ask them to leave the wheel and follow you. Take the Wheel asks them back."
                    : 0;
}
// A wheel order can precede the seat read. A ride can likewise precede the drive task.
enum {
  WHEEL_NONE = -1, WHEEL_SEATED, WHEEL_READY, WHEEL_DRIVING, WHEEL_ENTERING, WHEEL_MISSED,
  WHEEL_LEAVING, WHEEL_STARTING, WHEEL_ENDING, WHEEL_UNRESOLVED
};
static int people_wheel_step(void* user, const gtavi_actor_info* a) {
  if (a->state == GTAVI_ACTOR_WHEEL_ENTERING) return WHEEL_ENTERING;
  if (a->state == GTAVI_ACTOR_WHEEL_MISSED && a->ride_state == GTAVI_CH_S_IDLE) {
    return WHEEL_MISSED;
  }
  if (a->state == GTAVI_ACTOR_WHEEL_LEAVING) return WHEEL_LEAVING;
  if (a->state != GTAVI_ACTOR_AT_WHEEL && a->state != GTAVI_ACTOR_WHEEL_MISSED &&
      a->state != GTAVI_ACTOR_FOLLOWING && a->state != GTAVI_ACTOR_STRAYED) {
    return WHEEL_NONE;
  }
  if (a->ride_state == GTAVI_CH_S_STOPPING) return WHEEL_ENDING;
  if (a->ride_state == GTAVI_CH_S_UNRESOLVED) return WHEEL_UNRESOLVED;
  if (a->ride_state == GTAVI_CH_S_IDLE && gtavi_chauffeur_driver(user) != a->id) {
    return a->state == GTAVI_ACTOR_AT_WHEEL ? WHEEL_SEATED : WHEEL_NONE;
  }
  if (a->ride_state == GTAVI_CH_S_STARTING) return WHEEL_STARTING;
  return a->ride_state == GTAVI_CH_S_DRIVING ? WHEEL_DRIVING : WHEEL_READY;
}
static const char* const k_wheel_words[] = {
    [WHEEL_SEATED] = "At the wheel",
    [WHEEL_READY] = "Ready to drive you",
    [WHEEL_DRIVING] = "Driving you",
    [WHEEL_ENTERING] = "Getting in",
    [WHEEL_MISSED] = "Not confirmed",
    [WHEEL_LEAVING] = "Getting out for you",
    [WHEEL_STARTING] = "Starting",
    [WHEEL_ENDING] = "Ending the ride",
    [WHEEL_UNRESOLVED] = "Stop incomplete"};
static const char* const k_wheel_descs[] = {
    [WHEEL_SEATED] =
        "At the wheel of a car you are not in. Cross, then Ride With Them to get in beside them.",
    [WHEEL_READY] = "At the wheel with you aboard. Cross, then Waypoint Ride.",
    [WHEEL_DRIVING] = "Driving you. Cross to see the ride; Stop the Ride there ends it.",
    [WHEEL_ENTERING] = "Wait for them to sit down",
    [WHEEL_MISSED] = "They are not at the wheel",
    [WHEEL_LEAVING] = "Getting out for you",
    [WHEEL_STARTING] = "Starting",
    [WHEEL_ENDING] = "Ending the ride",
    [WHEEL_UNRESOLVED] = "The driver may still be driving"};
static int people_state_value(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  gtavi_actor_info a;
  if (!people_find(user, s_people_id, &a)) {
    gtavi_actor_depart_info d;
    return gtavi_tr_copy(
        buf, cap,
        gtavi_actor_departure_of(user, s_people_id, &d) ? people_depart_note(&d) : "Gone");
  }
  char* const end = buf + cap - 1;
  const int wheel = people_wheel_step(user, &a);
  const char* st = a.played ? "You are playing as them"
                   : wheel != WHEEL_NONE ? k_wheel_words[wheel]
                                         : people_state_text(&a);
  char* o = buf + gtavi_tr_copy(buf, cap, st);
  if (a.distance >= 0.0f && !a.played) {
    o += gtavi_str_copy(o, (int)(end - o + 1), ", ");
    o = people_distance(o, end, a.distance, user);
  }
  return (int)(o - buf);
}
// After an order: when the worker accepted it, its progress and result belong to this row and this
// person. A refused order leaves those of the one before.
static void people_asked(uint32_t row, int accepted) {
  if (accepted) {
    s_people_req_row = row;
    s_people_req_actor = s_people_id;
  }
}
static void people_hold_changed(int row, int32_t v, void* user) {
  (void)row;
  people_asked(0x0b12,
               v ? gtavi_actor_hold(user, s_people_id) : gtavi_actor_follow(user, s_people_id));
}
static void people_protect_changed(int row, int32_t v, void* user) {
  (void)row;
  people_asked(0x0b14, gtavi_actor_protect(user, s_people_id, v ? 1 : 0));
}
static void people_bring(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  people_asked(0x0b15, gtavi_actor_bring(user, s_people_id));
}
static void people_heal(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  people_asked(0x0b29, gtavi_actor_heal(user, s_people_id));
}
static void people_board(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  people_asked(0x0b19, gtavi_actor_board(user, s_people_id));
}
static void people_guard_changed(int row, int32_t v, void* user) {
  (void)row;
  people_asked(0x0b16, gtavi_actor_bodyguard(user, s_people_id, v ? 1 : 0));
}
static void people_arm(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  people_asked(0x0b17, gtavi_actor_arm(user, s_people_id));
}
// Give Weapons: the game's own loadout for each kit (gtavi_loadouts, the same order). An option
// names the kit's weapons with the game's text, joined by "+", and the description lists them;
// until all of them have text both name them by class. A kit reads armed only once its probe weapon
// is on them.
#define PEOPLE_KITS 4
static const char* const s_kit_opts[PEOPLE_KITS] = {
    "Pistol + Assault Rifle", "Tactical Rifle + Pistol + Revolver", "Sniper Rifle + Pistol + SMG",
    "Assault Rifle + Pistol + SMG"};
static const char* const s_kit_desc[PEOPLE_KITS] = {
    "A pistol and an assault rifle.", "A tactical rifle, a pistol and a revolver.",
    "A sniper rifle, a pistol and an SMG.", "An assault rifle, a pistol and an SMG."};
static int32_t g_kit_sel;
static int people_kit_text(int32_t v, char* buf, int cap, void* user) {
  if (v < 0 || v >= PEOPLE_KITS) {
    return 0;
  }
  const int n = gtavi_weapon_kit_joined(v, buf, cap, user);
  return n ? n : gtavi_tr_copy(buf, cap, s_kit_opts[v]);
}
static void people_arm_kit(int row, int32_t v, void* user) {
  (void)row;
  people_asked(0x0b2c, v >= 0 && v < PEOPLE_KITS &&
                          gtavi_actor_arm_with(user, s_people_id, gtavi_loadouts[v]));
}
static void people_call_back(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_actor_info a;
  if (!people_find(user, s_people_id, &a)) return;
  const int resume = a.resume_follow && !a.spawned;
  people_asked(GTAVI_ACTOR_FOLLOW_ID, resume || people_retry_follow(&a)
                                          ? gtavi_actor_retry_follow(user, s_people_id, resume)
                                          : gtavi_actor_follow(user, s_people_id));
}
static void people_dismiss(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  people_asked(0x0b13, gtavi_actor_dismiss(user, s_people_id));
}
// While you play as them every action on them is refused (GTAVI_ACTOR_R_PLAYED): locked up front.
static const char* people_played(void* user) {
  gtavi_actor_info a;
  return (people_find(user, s_people_id, &a) && a.played) ? "You are playing as them" : 0;
}
static const char* people_hold_reason(const gtavi_menu_item* it, void* user) {
  const int remove = it->id == 0x0b13;
  gtavi_actor_info a;
  if (!people_find(user, s_people_id, &a)) {
    return "They are no longer with you";
  }
  if (!remove && (a.state == GTAVI_ACTOR_STOPPING || a.state == GTAVI_ACTOR_STOP_INCOMPLETE)) {
    return people_stop_help(&a);
  }
  return a.played                         ? "You are playing as them"
         : a.state == GTAVI_ACTOR_JOINING ? people_join_help(&a, 0)
                                          : 0;
}
static const char* people_call_back_reason(const gtavi_menu_item* it, void* user) {
  const char* r = people_hold_reason(it, user);
  if (r) return r;
  gtavi_actor_info a;
  if (!people_find(user, s_people_id, &a) || a.state != GTAVI_ACTOR_FOLLOWING || a.resume_follow)
    return 0;
  if (people_retry_follow(&a)) return 0;
  return a.group_member ? "Already in your group. Try Bring to Me."
                        : "Follow already ordered. Try Bring to Me.";
}
// Bodyguard and Give Pistol: offered to every actor of yours (the worker's reason: only "No longer
// with you."); what a recruited person keeps afterwards is in the description.
static const char* people_disposable_reason(const gtavi_menu_item* it, void* user) {
  const char* r = people_hold_reason(it, user);
  return r ? r : gtavi_actor_disposable_reason(user, s_people_id);
}
// Any actor may take Bodyguard and a pistol; for someone recruited the description adds what is not
// put back when they leave (gtavi_actor_borrowed_note; NULL for a spawned one).
static char s_borrowed_desc[3][192];
static const char* people_borrowed_describe(const gtavi_menu_item* it, void* user) {
  const char* note = s_people_id ? gtavi_actor_borrowed_note(user, s_people_id) : 0;
  const int kit = it->id == 0x0b2c;
  if (!note && !kit) {
    return 0;  // the plain description
  }
  char* const b = s_borrowed_desc[kit ? 2 : it->id == 0x0b17];
  const int cap = (int)sizeof(s_borrowed_desc[0]);
  // Composed from parts, so each part is translated on its own (the whole has no single key).
  int n = gtavi_str_copy(b, cap, gtavi_tr(it->desc ? it->desc : ""));
  if (kit) {
    n += gtavi_str_copy(b + n, cap - n, " ");
    const int32_t sel = g_kit_sel >= 0 && g_kit_sel < PEOPLE_KITS ? g_kit_sel : 0;
    const char* names = gtavi_weapon_kit_names(sel, user);
    n += gtavi_str_copy(b + n, cap - n, names ? names : gtavi_tr(s_kit_desc[sel]));
    if (!note) {
      return b;
    }
  }
  n += gtavi_str_copy(b + n, cap - n, " ");
  gtavi_str_copy(b + n, cap - n, gtavi_tr(note));
  return b;
}
static const char* people_scen_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  scen_init();
  return people_gone(user)     ? people_gone(user)
         : people_played(user) ? people_played(user)
                               : gtavi_scenario_unavailable_on(user, s_people_id);
}
static const char* people_perf_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return people_gone(user)     ? people_gone(user)
         : people_played(user) ? people_played(user)
                               : gtavi_anim_unavailable_on(user, s_people_id);
}
// Losing the seat or leaving the car locks the row. Keep the last answer visible while locked.
static const char* people_vehicle_order_reason(const gtavi_menu_item* it, void* user) {
  gtavi_op_state o = {0};
  people_op(it, &o, user);
  if (gtavi_op_busy(o.status)) return 0;
  const char* r = people_hold_reason(it, user);
  if (r) return r;
  r = it->id == 0x0b19 ? gtavi_actor_board_unavailable(user)
                       : gtavi_actor_let_me_drive_unavailable(user, s_people_id);
  return r && (o.status == GTAVI_STATUS_DONE || o.status == GTAVI_STATUS_FAILED) && o.text
             ? o.text : r;
}
// Take the Wheel: they get into the driver's seat of the
// vehicle you are in, or of your last vehicle within 30 m; then you get in as a passenger and
// Vehicle > Chauffeur drives you. The outcome is gtavi_actor_op's, on this row for this person.
static void people_wheel(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  people_asked(0x0b1b, gtavi_actor_take_wheel(user, s_people_id));
}
// Go There: they walk or run to the spot Looked At hits now
// (bound at the press), leave the group as Hold does and hold there. The state shows on this row
// only for the actor it was sent for.
static const char* const k_go_paces[] = {"Walk", "Run"};
static int32_t g_go_pace;
static int32_t s_live_pace;        // the live pace stepper's value (0 Walk, 1 Run)
static int32_t s_pace_asked = -1;  // the pace sent and not read back yet (0/1), or -1
static uint32_t s_go_actor;        // the actor Go There or Come Here last sent
static uint32_t s_go_row;          // which of the two sent it (they share the worker's walk and op)
static void people_go(int row, int32_t v, void* user) {
  (void)row;
  if (s_people_id &&
      gtavi_actor_go_there(user, s_people_id, v == 1 ? GTAVI_GO_RUN : GTAVI_GO_WALK)) {
    s_go_actor = s_people_id;
    s_go_row = 0x0b1d;
    s_pace_asked = -1;
  }
}
static void people_go_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  if (s_go_actor && s_go_actor == s_people_id && it->id == s_go_row) {
    gtavi_actor_go_there_op(user, out);
  }
}
// Come Here: Go There to where you stand at the press (they
// head there even if you walk on), then hold. Only while you are on foot.
static int32_t g_come_pace;
static void people_come(int row, int32_t v, void* user) {
  (void)row;
  if (s_people_id &&
      gtavi_actor_come_here(user, s_people_id, v == 1 ? GTAVI_GO_RUN : GTAVI_GO_WALK)) {
    s_go_actor = s_people_id;
    s_go_row = 0x0b1f;
    s_pace_asked = -1;
  }
}
static const char k_come_desc[] =
    "Left/Right picks Walk or Run; Cross: they come to where you stand now and hold there. On "
    "foot only.";
static const char k_go_desc[] =
    "Aim at a spot first. Left/Right picks Walk or Run; Cross: they go to where the camera points "
    "and hold there.";
// While that walk runs (so the pace can change), its row is a Walk / Run stepper: a change
// goes to the worker at once (gtavi_actor_go_pace) and the row shows the pace asked for until the
// worker reads it, so a refresh never puts the old pace back. Afterwards the row is an action again
// and keeps the last pace for the next press.
static void people_pace_changed(int row, int32_t v, void* user) {
  (void)row;
  const int32_t pace = v == 1 ? GTAVI_GO_RUN : GTAVI_GO_WALK;
  if (s_people_id && gtavi_actor_go_pace(user, s_people_id, pace)) {
    s_pace_asked = v == 1;
  }
  *(s_go_row == 0x0b1f ? &g_come_pace : &g_go_pace) = v == 1;  // the next Cross uses it too
}
static void people_pace_refresh(gtavi_menu_item* it, void* user) {
  const int come = it->id == 0x0b1f;
  const int live = s_people_id && s_go_actor == s_people_id && it->id == s_go_row &&
                   gtavi_actor_going(user) == s_people_id;
  if (!live) {
    it->kind = GTAVI_ITEM_ACTION;
    it->value = come ? &g_come_pace : &g_go_pace;
    it->on_change = come ? people_come : people_go;
    it->verb = come ? "Call" : "Send";
    it->desc = come ? k_come_desc : k_go_desc;
    return;
  }
  const int32_t now = gtavi_actor_go_pace_now(user) == GTAVI_GO_RUN;
  if (s_pace_asked == now) {
    s_pace_asked = -1;  // the worker reads the pace asked for
  }
  s_live_pace = s_pace_asked >= 0 ? s_pace_asked : now;
  it->kind = GTAVI_ITEM_STEPPER;
  it->value = &s_live_pace;
  it->on_change = people_pace_changed;
  it->verb = 0;
  it->desc = "On their way. Left/Right switches between Walk and Run as they go.";
}
static const char* people_come_reason(const gtavi_menu_item* it, void* user) {
  gtavi_op_state o = {0};
  people_go_op(it, &o, user);
  if (gtavi_op_busy(o.status)) {
    return 0;
  }
  const char* r = people_hold_reason(it, user);
  return r ? r : gtavi_actor_come_here_unavailable(user, s_people_id);
}
// Face Me: one turn toward you, done only when they read as
// facing you (already facing: done, nothing sent). The state shows only for the actor it was for.
static uint32_t s_face_actor;
static void people_face(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  if (s_people_id && gtavi_actor_face_me(user, s_people_id)) {
    s_face_actor = s_people_id;
  }
}
static void people_face_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  if (s_face_actor && s_face_actor == s_people_id) {
    gtavi_actor_face_me_op(user, out);
  }
}
static const char* people_face_reason(const gtavi_menu_item* it, void* user) {
  const char* r = people_hold_reason(it, user);
  return r ? r : gtavi_actor_face_me_unavailable(user, s_people_id);
}
static void people_stroll(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  people_asked(0x0b22, gtavi_actor_stroll(user, s_people_id));
}
static void people_stroll_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  if (gtavi_actor_strolling(user, s_people_id)) {
    gtavi_actor_info a;
    if (people_find(user, s_people_id, &a) && people_stop_help(&a)) {
      out->status = a.state == GTAVI_ACTOR_STOPPING ? GTAVI_STATUS_WAITING : GTAVI_STATUS_FAILED;
      out->text = people_state_text(&a);
    } else {
      out->status = GTAVI_STATUS_ACTIVE;
      out->text = "Strolling; use Hold Position to stop them";
    }
    out->cancel_verb = "";  // Cross sends nothing more while they stroll
    return;
  }
  people_op(it, out, user);
}
static const char* people_stroll_reason(const gtavi_menu_item* it, void* user) {
  const char* r = people_hold_reason(it, user);
  if (r) {
    return r;
  }
  return gtavi_actor_strolling(user, s_people_id)
             ? 0
             : gtavi_actor_stroll_unavailable(user, s_people_id);
}
static const char* people_stroll_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  gtavi_actor_info a;
  if (people_find(user, s_people_id, &a) && people_stop_help(&a)) {
    return people_stop_help(&a);
  }
  return gtavi_actor_strolling(user, s_people_id)
             ? "Strolling nearby. Use Hold Position to stop them before giving another order."
             : 0;
}
// Fighting Style (your people only): the style key that the game's grapple and melee rules read.
// The game has no names for the styles, so the labels say where each key comes from, and nothing
// claims stronger or tougher. Left/Right picks, Cross sets; Their Own gives theirs back.
static int32_t g_fight_sel;
static uint32_t s_fight_actor;  // the person a style was asked for (the op shows only there)
static const char* s_fight_opts[GTAVI_FIGHT_STYLES];
static void people_fight_set(int row, int32_t v, void* user) {
  (void)row;
  if (gtavi_actor_fight_set(user, s_people_id, v)) {
    s_fight_actor = s_people_id;
  }
}
static void people_fight_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  if (s_fight_actor && s_fight_actor == s_people_id) {
    gtavi_actor_fight_op(user, s_people_id, out);
  }
}
static const char* people_fight_reason(const gtavi_menu_item* it, void* user) {
  gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  people_fight_op(it, &o, user);
  if (gtavi_op_busy(o.status)) {
    return 0;
  }
  const char* r = people_hold_reason(it, user);
  return r ? r : gtavi_actor_fight_unavailable(user, s_people_id);
}
static char s_fight_desc[GTAVI_SCENE_DESC];
static const char* people_fight_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  const int32_t now = gtavi_actor_fight(user, s_people_id);
  const char* name = now > 0 ? gtavi_fight_name(now) : 0;
  if (!name) {
    return 0;
  }
  const gtavi_arg style = GTAVI_ARG_WORD(name);
  gtavi_writer w;
  gtavi_writer_init(&w, s_fight_desc, (int)sizeof(s_fight_desc));
  gtavi_put_fmt(&w,
                "Set to {0}: it may show in a brawl, or change nothing you can see. Their Own "
                "gives theirs back.",
                &style, 1);
  return s_fight_desc;
}
// People > [person] > Drunk: the same stages on them (see Player > Drunk). The op shows only on the
// person it was set for; opening a person starts the picker on our stage on them (Sober when none).
static int32_t g_people_drunk_sel;
static uint32_t s_drunk_actor;
static void people_drunk_set(int row, int32_t v, void* user) {
  (void)row;
  if (gtavi_drunk_set(user, s_people_id, v)) {
    s_drunk_actor = s_people_id;
  }
}
static void people_drunk_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  if (s_drunk_actor && s_drunk_actor == s_people_id) {
    gtavi_drunk_op(user, s_people_id, out);
  }
}
static const char* people_drunk_reason(const gtavi_menu_item* it, void* user) {
  gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  people_drunk_op(it, &o, user);
  if (gtavi_op_busy(o.status)) {
    return 0;
  }
  const char* r = people_hold_reason(it, user);
  return r ? r : gtavi_drunk_unavailable(user, s_people_id);
}
// On opening a person: the fighting style picker starts on the style of ours on them (Their Own
// when none). Row id 0x0b23 must not be used again: it once belonged to another row.
static void people_style_sync(void* user) {
  for (int32_t i = 0; i < GTAVI_FIGHT_STYLES; ++i) {
    const char* n = gtavi_fight_name(i);
    s_fight_opts[i] = n ? n : "?";
  }
  const int32_t fs = s_people_id ? gtavi_actor_fight(user, s_people_id) : 0;
  g_fight_sel = (fs > 0 && fs < GTAVI_FIGHT_STYLES) ? fs : 0;
  const int32_t dk = s_people_id ? gtavi_drunk_ours(user, s_people_id) : 0;
  g_people_drunk_sel = (dk > 0 && dk < GTAVI_DRUNK_STAGES) ? dk : 0;
}
// Ride in Front: sets the seat choice that the game's own boarding uses when they get in with you.
// It moves nobody and frees no seat, so the text never says they sit in front. The toggle shows the
// worker's state, not the request.
static int32_t s_people_front;
static uint32_t s_front_actor;
static void people_front_changed(int row, int32_t v, void* user) {
  (void)row;
  if (gtavi_actor_front_set(user, s_people_id, v ? 1 : 0)) {
    s_front_actor = s_people_id;
  }
}
static void people_front_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  if (s_front_actor && s_front_actor == s_people_id) {
    gtavi_actor_front_op(user, s_people_id, out);
  }
}
static const char* people_front_reason(const gtavi_menu_item* it, void* user) {
  gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  people_front_op(it, &o, user);
  if (gtavi_op_busy(o.status)) {
    return 0;
  }
  const char* r = people_hold_reason(it, user);
  return r ? r : gtavi_actor_front_unavailable(user, s_people_id);
}
// Let Me Drive: they leave the driver's seat and follow you. Sliding over is up to you, and whether
// they sit back in as your passenger is up to the game. The result shows here.
static void people_let_me_drive(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  people_asked(0x0b25, gtavi_actor_let_me_drive(user, s_people_id));
}
// A missing seat reading blocks new destinations, but the ride still has an owner.
static int people_owns_ride(void* user) {
  return s_people_id && gtavi_chauffeur_owner(user) == s_people_id;
}
static int people_drives(void* user) {
  return s_people_id && gtavi_chauffeur_driver(user) == s_people_id;
}
// While a ride runs, Cross on Waypoint Ride does what its stepper says (Normal picked mid-drive
// must not stop the ride): another pace than the one asked sets it, the same stops.
static int ride_pace_differs(void* user) {
  const int32_t asked = gtavi_chauffeur_speed_requested(user);
  return asked >= 0 && asked != ride_pace_of(g_ride_speed);
}
static void people_ride_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  if (people_owns_ride(user)) {
    gtavi_chauffeur_op(it, out, user);
    if (gtavi_op_busy(out->status)) {
      out->cancel_verb = ride_pace_differs(user) ? "Set Pace" : "Stop";
    } else if (out->status == GTAVI_STATUS_ACTIVE) {
      out->cancel_verb = ride_pace_differs(user) ? "Set Pace" : "Change Course";
    }
  }
}
static const char* drive_reason(void* user, int waypoint) {
  if (!people_drives(user)) {
    const char* why = gtavi_chauffeur_read_error(user);
    if (why) return why;
    gtavi_actor_info a;
    return people_find(user, s_people_id, &a) && a.at_wheel ? "Use Ride With Them first"
                                                            : "Use Take the Wheel first";
  }
  if (ride_running(user)) return 0;
  const char* why = gtavi_chauffeur_unavailable(user);
  return why || !waypoint ? why : gtavi_need_waypoint(user);
}
static const char* people_ride_reason(const gtavi_menu_item* it, void* user) {
  const char* r = people_hold_reason(it, user);
  return r ? r : drive_reason(user, 1);
}
// Ride With Them (gtavi_actor_ride; every other way in puts the player at the wheel and the
// actor out): seats you straight into a passenger seat of the car this person
// holds at the wheel; the outcome is the People op on this row.
static void people_ride_with(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  people_asked(0x0b20, gtavi_actor_ride(user, s_people_id));
}
// "Riding with them" is true only while they still hold the wheel: once the worker lets the wheel
// go (you took the driver's seat; ac_wheel_yields) the DONE would be stale, so it goes.
static void people_ride_with_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  people_op(it, out, user);
  gtavi_actor_info a;
  if (out->status == GTAVI_STATUS_DONE && !(people_find(user, s_people_id, &a) && a.at_wheel)) {
    out->status = GTAVI_STATUS_NONE;
    out->text = 0;
  }
}
static const char* people_ride_with_reason(const gtavi_menu_item* it, void* user) {
  gtavi_op_state o = {0};
  people_ride_with_op(it, &o, user);
  if (gtavi_op_busy(o.status)) {
    return 0;  // the request in flight shows on the row
  }
  const char* r = people_hold_reason(it, user);
  if (r) {
    return r;
  }
  r = people_drives(user) ? "You are riding with them"
                          : gtavi_actor_ride_unavailable(user, s_people_id);
  return r && o.status == GTAVI_STATUS_FAILED && o.text ? o.text : r;
}
// --- People > [driver] > Drive To: one journey on one page (gtavi_chauffeur_request_to /
// _set_speed / _speed / _speed_requested). ---
// Journey says where it stands. Pace is sent while the drive reads active; the text "Pace set to
// Fast" is what was sent, not a measured speed. A destination is the waypoint, a saved location, a
// place or a map icon; during a ride, choosing one changes course. Stop the Ride ends it. A
// destination's result shows on the row or entry that asked for it.
static uint32_t s_drive_row;  // Waypoint, a saved location or the source catalog
static uint32_t s_drive_entry_id;
static float s_drive_xyz[3];  // of a saved location or a map icon
static void drive_asked(uint32_t row, const gtavi_catalog_entry* e) {
  s_drive_row = row;
  s_drive_entry_id = e ? e->id : 0;
}
static int32_t drive_speed(void) {
  return ride_pace_of(g_ride_speed);
}
static void drive_op_for(int mine, gtavi_op_state* out, void* user) {
  if (mine && people_drives(user)) {
    gtavi_chauffeur_op(0, out, user);
  }
}
static void drive_to(const float p[3], uint32_t row, const gtavi_catalog_entry* e, void* user) {
  if (gtavi_chauffeur_request_to(user, p[0], p[1], p[2], drive_speed())) {
    drive_asked(row, e);
    s_drive_xyz[0] = p[0];
    s_drive_xyz[1] = p[1];
    s_drive_xyz[2] = p[2];
  }
}
// Journey: the ride's own words and share of the distance covered, or that there is none.
static int drive_journey_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  if (people_owns_ride(user)) {
    gtavi_chauffeur_op(0, &o, user);
  }
  if (o.status == GTAVI_STATUS_NONE || !o.text) {
    return gtavi_tr_copy(buf, cap, people_drives(user) ? "No ride under way" : "Not driving you");
  }
  if (o.progress < 0 || !gtavi_op_running(o.status)) {
    return gtavi_tr_copy(buf, cap, o.text);
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  const gtavi_arg a[2] = {GTAVI_ARG_WORD(o.text), GTAVI_ARG_INT(o.progress / 10)};
  gtavi_put_fmt(&w, "{0}, {1}%", a, 2);
  return w.len;
}
// Pace: Left/Right picks it; during a ride it is sent onto the running drive at once.
static void drive_pace_changed(int row, int32_t v, void* user) {
  (void)row;
  if (ride_running(user) && people_drives(user)) {
    gtavi_chauffeur_set_speed(user, ride_pace_of(v));
  }
}
static void drive_pace_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  if (!people_drives(user) || !ride_running(user)) {
    return;
  }
  const int32_t sent = gtavi_chauffeur_speed(user);
  if (sent >= 0 && gtavi_chauffeur_speed_requested(user) != sent) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Setting the pace";
  }
}
static const char* drive_pace_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  if (!people_drives(user) || !ride_running(user)) {
    return ride_go_describe(it, user);
  }
  // What was sent, not a measured speed: a Very Fast ride reads Fast until the cruise speed is sent
  // (the row says "Setting the pace" meanwhile).
  const int32_t sent = gtavi_chauffeur_speed(user);
  return sent == GTAVI_CH_VERY_FAST
             ? "Pace set to Very Fast; the game may not drive that quickly. Left/Right changes it "
               "during the ride."
         : sent == GTAVI_CH_FAST   ? "Pace set to Fast. Left/Right changes it during the ride."
         : sent == GTAVI_CH_NORMAL ? "Pace set to Normal. Left/Right changes it during the ride."
                                   : 0;
}
static const char* const k_drive_paces[] = {"Normal", "Fast", "Very Fast"};
static void drive_waypoint(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_chauffeur_request(user, drive_speed());
  drive_asked(0x0b33, 0);  // the worker's op says whether it was taken
}
static void drive_waypoint_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  drive_op_for(s_drive_row == 0x0b33, out, user);
}
static const char* drive_waypoint_reason(const gtavi_menu_item* it, void* user) {
  gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  drive_waypoint_op(it, &o, user);
  if (gtavi_op_running(o.status)) {
    return 0;
  }
  const char* r = drive_reason(user, 0);
  return r ? r : gtavi_need_waypoint(user);
}
static void drive_stop(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_chauffeur_stop(user);
}
static const char* drive_stop_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  const int ending = gtavi_chauffeur_ending(user);  // a ride of ours is still being ended
  if (ending) {
    return ending == 2 ? "The driver may still be driving" : "Ending the ride";
  }
  return people_owns_ride(user) && ride_running(user) ? 0 : "No ride under way";
}
static const char* drive_dest_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return drive_reason(user, 0);
}
// Saved Locations as destinations: one row per saved location, the position read at the press.
#define DRIVE_LOC_ID GTAVI_ID_RANGE(0x00b70000u, 0x00b7ffffu, "a Drive To destination")
static const gtavi_menu_item k_drive_no_locs = {
    .kind = GTAVI_ITEM_INFO,
    .label = "No saved locations",
    .id = DRIVE_LOC_ID,
    .desc = "Save one under Teleport > Saved Locations."};
static gtavi_menu_item s_drive_loc_ring[4];
static char s_drive_loc_label[4][GTAVI_SCENE_LABEL];
static uint32_t s_drive_loc_next;
static void drive_loc_go(int row, int32_t v, void* user) {
  (void)v;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || row < 0 || (uint32_t)row >= gtavi_prefs_of(m)->location_count ||
      row >= GTAVI_PREFS_LOCATIONS) {
    return;
  }
  const gtavi_saved_location* l = &gtavi_prefs_of(m)->locations[row];
  const float p[3] = {l->x, l->y, l->z};
  drive_to(p, DRIVE_LOC_ID, 0, user);
}
static void drive_loc_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  // By position: deleting a location moves the ones after it to other rows.
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const uint32_t r = it->id - DRIVE_LOC_ID - 1u;
  if (!m || r >= gtavi_prefs_of(m)->location_count || r >= GTAVI_PREFS_LOCATIONS) {
    return;
  }
  const gtavi_saved_location* l = &gtavi_prefs_of(m)->locations[r];
  drive_op_for(s_drive_row == DRIVE_LOC_ID && l->x == s_drive_xyz[0] && l->y == s_drive_xyz[1] &&
                   l->z == s_drive_xyz[2],
               out, user);
}
static const char* drive_loc_reason(const gtavi_menu_item* it, void* user) {
  gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  drive_loc_op(it, &o, user);
  return gtavi_op_running(o.status) ? 0 : drive_reason(user, 0);
}
static int32_t drive_locs_count(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const int32_t n = m ? (int32_t)gtavi_prefs_of(m)->location_count : 0;
  return n > 0 ? (n < GTAVI_PREFS_LOCATIONS ? n : GTAVI_PREFS_LOCATIONS) : 1;
}
static const gtavi_menu_item* drive_locs_row(int32_t r, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_prefs_of(m)->location_count || r < 0 ||
      (uint32_t)r >= gtavi_prefs_of(m)->location_count) {
    return &k_drive_no_locs;
  }
  const unsigned k = s_drive_loc_next++ & 3u;
  gtavi_menu_item* it = &s_drive_loc_ring[k];
  it->kind = GTAVI_ITEM_ACTION;
  it->label = saved_location_name(r, s_drive_loc_label[k], GTAVI_SCENE_LABEL, user);
  it->id = DRIVE_LOC_ID + 1u + (uint32_t)r;
  it->verb = "Drive";
  it->flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM;
  it->on_change = drive_loc_go;
  it->op = drive_loc_op;
  it->reason = drive_loc_reason;
  it->desc = "They drive you there; done when the car stops near it.";
  return it;
}
static gtavi_menu_page g_drive_locs_page = {.title = "Saved Locations",
                                            .crumb = "Saved",
                                            .id = 0x3871,
                                            .count = drive_locs_count,
                                            .row = drive_locs_row};
// Places and Map Icons as destinations: second catalogs over the shared tables (as Add a Place's).
// A 2-D map icon has no height: the drive is asked at the car's height (NaN, the worker's rule).
static void drive_place_go(const gtavi_catalog_entry* e, void* user) {
  float p[3];
  if (e >= gtavi_place_entries && e < gtavi_place_entries + GTAVI_PLACE_COUNT) {
    const float* q = gtavi_place_xyz[e - gtavi_place_entries];
    p[0] = q[0];
    p[1] = q[1];
    p[2] = q[2];
    drive_to(p, 0x0b35, e, user);
  }
}
// gtavi_map_icon_xy: any current icon, a 2-D one with a NaN height that the
// ride takes at the car's own height. Add a Place keeps the height rule (a saved place teleports).
static void drive_icon_go(const gtavi_catalog_entry* e, void* user) {
  float p[3];
  if (gtavi_map_icon_xy(e, p)) {
    drive_to(p, 0x0b36, e, user);
  }
}
static const char* drive_icon_reason(const gtavi_catalog_entry* e, void* user) {
  float p[3];
  const char* r = drive_reason(user, 0);
  return r ? r : gtavi_map_icon_xy(e, p) ? 0 : "No longer on the map";
}
static const char* drive_entry_reason(const gtavi_catalog_entry* e, void* user) {
  (void)e;
  return drive_reason(user, 0);
}
static void drive_place_op(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user) {
  drive_op_for(s_drive_row == 0x0b35 && e && e->id == s_drive_entry_id, out, user);
}
static void drive_icon_op(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user) {
  // A refresh can move an icon to another slot or reuse its handle at a different destination.
  float p[3];
  if (s_drive_row != 0x0b36 || !e || e->id != s_drive_entry_id || !gtavi_map_icon_xy(e, p)) {
    return;
  }
  const float z = s_drive_xyz[2];
  const int same_height = p[2] == z || (p[2] != p[2] && z != z);  // both 2-D
  drive_op_for(p[0] == s_drive_xyz[0] && p[1] == s_drive_xyz[1] && same_height, out, user);
}
static const char* drive_entry_describe(const gtavi_catalog_entry* e, void* user) {
  (void)e;
  return ride_running(user) ? "Cross changes course to here; the pace stays."
                            : "They drive you here; done when the car stops near it.";
}
static gtavi_catalog s_drive_icons;
static void drive_icons_open(void* user) {
  (void)user;
  s_drive_icons.categories = gtavi_map_icon_catalog.categories;
  s_drive_icons.category_count = gtavi_map_icon_catalog.category_count;
  s_drive_icons.entries = gtavi_map_icon_catalog.entries;
  s_drive_icons.entry_count = gtavi_map_icon_catalog.entry_count;
  s_drive_icons.strings = gtavi_map_icon_catalog.strings;
  s_drive_icons.label_text = gtavi_map_icon_catalog.label_text;
  s_drive_icons.search_ready = gtavi_map_icon_catalog.search_ready;
  s_drive_icons.meta = gtavi_map_icon_catalog.meta;
  s_drive_icons.detail = gtavi_map_icon_catalog.detail;
}
static const gtavi_catalog k_drive_places = {.title = "Places",
                                             .categories = gtavi_place_classes,
                                             .category_count = GTAVI_PLACE_CLASS_COUNT,
                                             .entries = gtavi_place_entries,
                                             .entry_count = GTAVI_PLACE_COUNT,
                                             .activate = drive_place_go,
                                             .unavailable = drive_entry_reason,
                                             .verb = "Drive",
                                             .category_hint = "Category",
                                             .search_label_ready = place_label_ready,
                                             .label_text = place_label_text,
                                             .sort_key = gtavi_menu_catalog_sort_key,
                                             .page_id = 0x3b30,
                                             .strings = gtavi_place_strings,
                                             .meta = gtavi_place_meta,
                                             .detail = gtavi_drive_place_detail,
                                             .describe = drive_entry_describe,
                                             .op = drive_place_op,
                                             .no_pin = 1};
static gtavi_catalog s_drive_icons = {.title = "Map Icons",
                                      .activate = drive_icon_go,
                                      .unavailable = drive_icon_reason,
                                      .verb = "Drive",
                                      .category_hint = "Category",
                                      .page_id = 0x3b40,
                                      .search_base = 0x3bc0,
                                      .describe = drive_entry_describe,
                                      .op = drive_icon_op,
                                      .on_open = drive_icons_open,
                                      .no_letters = 1,
                                      .no_pin = 1,
                                      .menu_words = 1};  // the map icons' names
static int32_t g_drive_zero;
static const gtavi_menu_item k_drive_items[] = {
    {GTAVI_INFO_F("Journey", &g_drive_zero, drive_journey_text), .id = 0x0b31,
     .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
     .desc = "Where the ride stands, as the menu reads it: on the way, arrived, stopped."},
    {GTAVI_STEPPER_F("Pace", &g_ride_speed, k_drive_paces, 3, drive_pace_changed), .id = 0x0b32,
     .flags = GTAVI_ITEM_CHOICE | GTAVI_ITEM_NO_WRAP | GTAVI_ITEM_NO_PIN, .op = drive_pace_op,
     .describe = drive_pace_describe,
     .desc =
         "Normal, Fast or Very Fast, for the next destination; during a ride it changes the pace "
         "at once."},
    GTAVI_SECTION("Destination"),
    {GTAVI_ACTION_F("Waypoint", drive_waypoint), .id = 0x0b33, .verb = "Drive",
     .flags = GTAVI_ITEM_NO_PIN, .op = drive_waypoint_op, .reason = drive_waypoint_reason,
     .desc = "Your map waypoint. During a ride, Cross changes course to it, so a moved waypoint "
             "is followed."},
    {GTAVI_SUBMENU_F("Saved Locations", &g_drive_locs_page), .id = 0x0b34,
     .flags = GTAVI_ITEM_NO_PIN, .reason = drive_dest_reason,
     .desc = "One of your saved locations."},
    {GTAVI_CATALOG_ITEM_F("Places", &k_drive_places), .id = 0x0b35,
     .flags = GTAVI_ITEM_NO_PIN, .reason = drive_dest_reason,
     .desc = "A place from the game's map data, by category."},
    {GTAVI_CATALOG_ITEM_F("Map Icons", &s_drive_icons), .id = 0x0b36,
     .flags = GTAVI_ITEM_NO_PIN, .unavailable = gtavi_need_map_icons,
     .reason = drive_dest_reason,
     .desc = "Up to 64 of the icons on your map, nearest first. Some near you may be missing."},
    GTAVI_SECTION("Ride"),
    {GTAVI_ACTION_F("Stop the Ride", drive_stop), .id = 0x0b37, .verb = "Stop",
     .flags = GTAVI_ITEM_NO_PIN, .reason = drive_stop_reason,
     .desc = "They stop where you are and wait at the wheel."},
};
static const gtavi_menu_page g_drive_page = {GTAVI_PAGE_F("Drive To", k_drive_items), .id = 0x3870,
                                             .crumb = "Drive"};
static const char* people_go_reason(const gtavi_menu_item* it, void* user) {
  gtavi_op_state o = {0};
  people_go_op(it, &o, user);
  const char* r = gtavi_actor_go_there_unavailable(user, s_people_id);  // keeps Looked At probing
  return gtavi_op_busy(o.status) ? 0 : r;
}
static const char* people_wheel_reason(const gtavi_menu_item* it, void* user) {
  const char* r = people_hold_reason(it, user);
  return r ? r : gtavi_actor_take_wheel_unavailable(user, s_people_id);
}
// Play As Them (diagnostic builds): take control of this person; the result is the Take
// Control op's, shown here only when this row asked for this person.
static void people_take_press(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  people_asked(0x0b1a, s_people_id && gtavi_play_as_take_actor(user, s_people_id));
}
static const char* people_take_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  const char* g = people_gone(user);
  return g                     ? g
         : people_played(user) ? "You are already playing as them"
                               : gtavi_play_as_take_actor_unavailable(user, s_people_id);
}
static void people_take_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  if (it->id == s_people_req_row && s_people_req_actor == s_people_id) {
    gtavi_play_as_op(user, GTAVI_PA_REQ_TAKE, out);
  }
}
// A person's page: what players want first (Come Here, Get In, Hold, Bodyguard, Dismiss) is in the
// first window, then Orders, Rides (in the order a ride runs), Combat and More. Row ids never
// depend on the place. PEOPLE_ROW_* are indexes of s_people_items.
#define PEOPLE_ROW_COME 1
#define PEOPLE_ROW_DISMISS 5
#define PEOPLE_ROW_FOLLOW 7
#define PEOPLE_ROW_GO 8
#define PEOPLE_ROW_BRING 9
#define PEOPLE_ROW_TAKE 29
// The person's Animations page: rows that act through a shared catalog or browser, each carrying
// this person's id (set when the person page opens). A pin would hold that id and find nothing.
#define PEOPLE_ANIM_PERF 0
#define PEOPLE_ANIM_SCEN 1
#define PEOPLE_ANIM_ALLA 2
static gtavi_menu_item s_people_anim_items[] = {
    {GTAVI_CATALOG_ITEM_F("Performances", &k_perf_catalog),
     .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN, .reason = people_perf_reason,
     .desc = "Play an animation on them (the same list as yours). May disturb a mission."},
    {GTAVI_CATALOG_ITEM_F("Scenarios", &k_scen_catalog),
     .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN, .reason = people_scen_reason,
     .desc = "Start an ambient activity on them where they stand (the same list as yours)."},
    {GTAVI_SUBMENU_F("All Animations", &gtavi_browser_groups_page), .data = &k_anim_view,
     .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN, .reason = people_hold_reason,
     .desc = "Every animation in the game, by path; play any clip on them. May disturb a mission."},
};
static const gtavi_menu_page g_people_anim_page = {GTAVI_PAGE_F("Animations", s_people_anim_items),
                                                   .id = 0x3811, .crumb = "Animations"};
static gtavi_menu_item s_people_items[] = {
    {GTAVI_INFO_F("State", 0, people_state_value), .id = 0x0b11,
     .flags = GTAVI_ITEM_SELECTABLE, .describe = people_state_describe,
     .desc = "Their current order or group status and distance. Check their movement yourself."},
    {GTAVI_PARAM_OPTIONS_F("Come Here", &g_come_pace, k_go_paces, 2, people_come), .id = 0x0b1f,
     .verb = "Call", .reason = people_come_reason, .op = people_go_op, .desc = k_come_desc},
    {GTAVI_ACTION_F("Get In My Vehicle", people_board), .id = 0x0b19, .verb = "Get In",
     .flags = GTAVI_ITEM_LOCK_RECEIPT, .reason = people_vehicle_order_reason, .op = people_op,
     .desc = "They walk to a free passenger seat of the vehicle you are in and get in. Done when "
             "the game shows them in that seat. If they are in the vehicle already, nothing is "
             "sent."},
    {GTAVI_TOGGLE_F("Hold Position", &s_people_hold, people_hold_changed), .id = 0x0b12,
     .unavailable = gtavi_actor_order_unavailable, .reason = people_hold_reason, .op = people_op,
     .holds = GTAVI_HOLDS_WITH_OWNER,
     .target = GTAVI_TARGET_PERSON,  // gtavi_ac_release_all
     .desc = "On: ask them to stay. Off: ask them to follow again. Check State and watch them."},
    {GTAVI_TOGGLE_F("Bodyguard", &s_people_guard, people_guard_changed), .id = 0x0b16,
     .flags = GTAVI_ITEM_EXPERIMENTAL, .reason = people_disposable_reason, .op = people_op,
     .holds = GTAVI_HOLDS_WITH_OWNER, .target = GTAVI_TARGET_PERSON,  // gtavi_ac_release_all
     .describe = people_borrowed_describe,
     .desc = "Fights for you if you're not wanted. Can't hurt you. Keeps the new combat skill "
             "when off."},
    {GTAVI_ACTION_F("Dismiss", people_dismiss), .id = 0x0b13, .verb = "Dismiss",
     .reason = people_hold_reason, .op = people_op,
     .desc = "They leave you and go about their day (someone you spawned is removed)."},
    GTAVI_SECTION("Orders"),
    {GTAVI_ACTION_F("Follow Me", people_call_back), .id = 0x0b18, .verb = "Call",
     .unavailable = gtavi_actor_order_unavailable, .reason = people_call_back_reason,
     .op = people_op, .describe = people_call_back_describe,
     .desc = "Ask them to follow you again. Check State and watch what they do."},
    {GTAVI_PARAM_OPTIONS_F("Go There", &g_go_pace, k_go_paces, 2, people_go), .id = 0x0b1d,
     .verb = "Send", .reason = people_go_reason,
     .op = people_go_op, .desc = k_go_desc},
    {GTAVI_ACTION_F("Bring to Me", people_bring), .id = 0x0b15, .verb = "Bring",
     .reason = people_hold_reason, .op = people_op,
     .desc = "Ask to move them just ahead of you. Check where they land."},
    {GTAVI_ACTION_F("Face Me", people_face), .id = 0x0b1e, .verb = "Turn",
     .reason = people_face_reason, .op = people_face_op,
     .desc = "They turn to face you. Done when they read as facing you."},
    {GTAVI_ACTION_F("Stroll", people_stroll), .id = 0x0b22, .verb = "Stroll",
     .reason = people_stroll_reason, .op = people_stroll_op, .describe = people_stroll_describe,
     .desc = "They leave your side and wander nearby. Use Hold Position to stop them."},
    {GTAVI_PARAM_OPTIONS_F("Drunk", &g_people_drunk_sel, k_drunk_opts, GTAVI_DRUNK_STAGES,
                           people_drunk_set),
     .id = 0x0b28, .verb = "Set", .reason = people_drunk_reason, .op = people_drunk_op,
     .desc = "Uses the game's own drunkenness on them. How it shows is up to the game; it wears "
             "off over time. Sober ends only what the menu set."},
    GTAVI_SECTION("Rides"),
    {GTAVI_TOGGLE_F("Ride in Front", &s_people_front, people_front_changed), .id = 0x0b26,
     .reason = people_front_reason, .op = people_front_op,
     .holds = GTAVI_HOLDS_WITH_OWNER, .target = GTAVI_TARGET_PERSON,  // gtavi_ac_release_all
     .desc = "They take the front passenger seat when they get in a car with you, if it is free. "
             "It does not move anyone already sitting there."},
    {GTAVI_ACTION_F("Take the Wheel", people_wheel), .id = 0x0b1b, .verb = "Send",
     .reason = people_wheel_reason, .op = people_op,
     .desc = "They get into the driver's seat of your vehicle, or your last one within 30 m. "
             "Then use Ride With Them and Waypoint Ride below."},
    {GTAVI_ACTION_F("Ride With Them", people_ride_with), .id = 0x0b20, .verb = "Get In",
     .flags = GTAVI_ITEM_LOCK_RECEIPT, .reason = people_ride_with_reason, .op = people_ride_with_op,
     .desc = "Puts you in a passenger seat of the car they hold at the wheel, within 30 m. Done "
             "when the game shows you in that seat."},
    {GTAVI_PARAM_OPTIONS_F("Waypoint Ride", &g_ride_speed, k_ride_speeds, 3, ride_go), .id = 0x4e02,
     .verb = "Ride", .reason = people_ride_reason, .op = people_ride_op, .cancel = ride_cancel,
     .describe = ride_go_describe,
     .desc = "Left/Right picks the pace; Cross: they drive you to your map waypoint. While "
             "driving, Cross sets another pace, or re-routes with the same one."},
    {GTAVI_ACTION_F("Stop the Ride", drive_stop), .id = 0x0b2a, .verb = "Stop",
     .flags = GTAVI_ITEM_NO_PIN, .reason = drive_stop_reason,
     .desc = "Ends the ride they are giving you: they stop where you are and wait at the wheel."},
    {GTAVI_SUBMENU_F("Drive To", &g_drive_page), .id = 0x0b21, .reason = drive_dest_reason,
     .desc = "The journey in one place: where it stands, the pace, a saved location, place or map "
             "icon to drive to, and Stop the Ride."},
    {GTAVI_ACTION_F("Let Me Drive", people_let_me_drive), .id = 0x0b25, .verb = "Swap",
     .flags = GTAVI_ITEM_LOCK_RECEIPT, .reason = people_vehicle_order_reason, .op = people_op,
     .desc = "Ask them to get out so you can slide over and drive, then to follow you."},
    GTAVI_SECTION("Combat"),
    {GTAVI_TOGGLE_F("Protect", &s_people_protect, people_protect_changed), .id = 0x0b14,
     .flags = GTAVI_ITEM_EXPERIMENTAL, .reason = people_hold_reason, .op = people_op,
     .holds = GTAVI_HOLDS_WITH_OWNER, .target = GTAVI_TARGET_PERSON,  // gtavi_ac_release_all
     .desc = "On: they cannot be hurt. Always turned off before they leave you."},
    {GTAVI_ACTION_F("Heal", people_heal), .id = 0x0b29, .verb = "Heal",
     .reason = people_hold_reason, .op = people_op,
     .desc = "They may still attack you. Done means full health. Cannot revive the dead."},
    {GTAVI_PARAM_OPTIONS_F("Fighting Style", &g_fight_sel, s_fight_opts, GTAVI_FIGHT_STYLES,
                           people_fight_set),
     .id = 0x0b24, .verb = "Set", .flags = GTAVI_ITEM_EXPERIMENTAL, .reason = people_fight_reason,
     .op = people_fight_op, .describe = people_fight_describe,
     .desc = "How they fight in a brawl. Melee Expert and Alley Ambush are styles "
             "stock encounters give; Sparring A/B are a sparring pair. It may change nothing you "
             "can see."},
    {GTAVI_ACTION_F("Give Pistol", people_arm), .id = 0x0b17, .verb = "Give",
     .reason = people_disposable_reason, .op = people_op, .describe = people_borrowed_describe,
     .desc = "Replaces their weapons with a pistol, their best weapon in hand."},
    {GTAVI_PARAM_OPTIONS_F("Give Weapons", &g_kit_sel, s_kit_opts, PEOPLE_KITS, people_arm_kit),
     .id = 0x0b2c, .verb = "Give", .value_text = people_kit_text,
     .reason = people_disposable_reason, .op = people_op, .describe = people_borrowed_describe,
     .desc = "Replaces their weapons with this kit:"},
    GTAVI_SECTION("More"),
    {GTAVI_SUBMENU_F("Animations", &g_people_anim_page), .id = 0x0b2b, .reason = people_hold_reason,
     .desc = "Performances, scenarios and every animation in the game, on them."},
    {GTAVI_ACTION_F("Play As Them", people_take_press), .id = 0x0b1a, .needs = GTAVI_ARM_PLAYAS,
     .verb = "Take", .reason = people_take_reason, .op = people_take_op,
     .desc = "Control this person, not a copy. Return to My Character at the top of People leaves "
             "them in the world; Follow Me calls them back. During a mission it may disturb the "
             "mission."},
};
static char s_people_title[PEOPLE_NAME_CAP];
static gtavi_menu_page g_people_person_page;
static void people_page_open(const gtavi_menu_item* from, void* user) {
  s_people_id = (from && from->id > PEOPLE_ROW_ID && from->id < PEOPLE_ROW_ID + 0x10000u)
                    ? from->id - PEOPLE_ROW_ID
                    : 0;
  // Titled with the row's name ("Abel", "Person 2"): copied, the row's label is a ring slot.
  gtavi_str_copy(s_people_title, PEOPLE_NAME_CAP,
                 (s_people_id && from->label) ? from->label : gtavi_tr("Person"));
  g_people_person_page.title = s_people_title;
  g_people_person_page.crumb = s_people_title;
  // The rows that act through a shared catalog or browser carry this person's id (opened_from).
  s_people_anim_items[PEOPLE_ANIM_PERF].id = PEOPLE_PERF_ID + s_people_id;
  s_people_anim_items[PEOPLE_ANIM_SCEN].id = PEOPLE_SCEN_ID + s_people_id;
  s_people_anim_items[PEOPLE_ANIM_ALLA].id = PEOPLE_ALLA_ID + s_people_id;
  people_style_sync(user);
}
#define PEOPLE_PAGE_FIXED ((int32_t)(sizeof(s_people_items) / sizeof(s_people_items[0])))
// Call Off: last on the page of the actor attacking now, only while they attack (the
// person page has the same row for whoever attacks).
static void people_call_off(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_actor_attack_stop(user);
}
static void people_call_off_cancel(const gtavi_menu_item* it, void* user) {
  (void)it;
  gtavi_actor_attack_stop(user);  // Cross while the attack is still starting calls it off too
}
static const gtavi_menu_item k_people_call_off = {
    GTAVI_ACTION_F("Call Off", people_call_off),
    .id = 0x0b1c,
    .verb = "Call Off",
    .op = gtavi_actor_attack_op,
    .cancel = people_call_off_cancel,
    .flags = GTAVI_ITEM_NO_PIN,
    .desc = "They stop attacking the person you sent them after."};
// The fixed rows, then Play As Them (left out without Play As, its `.needs`), then Call Off while
// this person attacks. Play As Them is the last fixed row, so the first run is every row above it.
_Static_assert(PEOPLE_ROW_TAKE == PEOPLE_PAGE_FIXED - 1,
               "Play As Them is the person page's last row");
_Static_assert(PEOPLE_ROW_BRING < PEOPLE_ROW_TAKE, "Bring to Me never moves with Play As Them");
static int32_t people_run_count(void* user) {
  (void)user;
  return PEOPLE_ROW_TAKE;
}
static const gtavi_menu_item* people_run_row(int32_t k, void* user) {
  (void)user;
  return &s_people_items[k];
}
static int people_attacking(void* user) {
  return s_people_id && gtavi_actor_attacker(user) == s_people_id;
}
static const gtavi_slot k_person_slots[] = {
    {.count = people_run_count, .row = people_run_row},
    {.item = &s_people_items[PEOPLE_ROW_TAKE]},
    {.item = &k_people_call_off, .offered = people_attacking},
};
static int32_t people_page_count(void* user) {
  return gtavi_slots_count(k_person_slots, GTAVI_SLOT_N(k_person_slots), user);
}
static const gtavi_menu_item* people_page_row(int32_t r, void* user) {
  gtavi_actor_info a;
  const int here = people_find(user, s_people_id, &a);
  s_people_hold = here && a.state == GTAVI_ACTOR_HOLDING;
  s_people_protect = (here && a.protected_on) ? 1 : 0;
  s_people_guard = (here && a.bodyguard) ? 1 : 0;
  s_people_front = (here && gtavi_actor_front(user, s_people_id) == 1) ? 1 : 0;
  gtavi_menu_item* follow = &s_people_items[PEOPLE_ROW_FOLLOW];
  follow->confirm = here && people_retry_follow(&a)
                        ? "Ask them to leave and rejoin your group? They may not rejoin."
                        : 0;
  people_pace_refresh(&s_people_items[PEOPLE_ROW_COME], user);
  people_pace_refresh(&s_people_items[PEOPLE_ROW_GO], user);
  // Someone the menu spawned is removed, not sent on their way (the worker deletes them).
  gtavi_menu_item* dismiss = &s_people_items[PEOPLE_ROW_DISMISS];
  dismiss->label = (here && a.spawned) ? "Remove" : "Dismiss";
  dismiss->verb = dismiss->label;
  dismiss->desc = (here && a.spawned) ? "You spawned them: they are removed from the world."
                                      : "They leave you and go about their day.";
  return gtavi_slots_row(k_person_slots, GTAVI_SLOT_N(k_person_slots), r, user);
}
// A person first opened while far starts on Bring to Me, the order that works from there.
static int32_t people_page_first_row(void* user) {
  return people_far(user) ? PEOPLE_ROW_BRING : 0;
}
static gtavi_menu_page g_people_person_page = {.title = "Person",
                                               .crumb = "Person",
                                               .flags = GTAVI_PAGE_VERBATIM_TITLE,
                                               .id = 0x3810,
                                               .first_row = people_page_first_row,
                                               .on_open = people_page_open,
                                               .count = people_page_count,
                                               .row = people_page_row};
static const gtavi_menu_item k_people_play_as = {
    GTAVI_SUBMENU_F("Play As", &g_play_as_page), .id = 0x0b40, .needs = GTAVI_ARM_PLAYAS,
    .unavailable = gtavi_play_as_unavailable,
    .desc = "Control someone nearby, then return to your character."};
// People > Looked At (gtavi_looked_at): what the game camera points at, as a reading ("Lucia Dad,
// 12 m", "Buffalo, 8 m", "Nothing in range"). On a person the row opens their page, and Cross keeps
// them, so the page still acts on them after the camera moves on. Aiming does not find everybody
// reliably, so the row does not promise it.
static char s_la_note[GTAVI_SCENE_VALUE];
static gtavi_menu_item s_la_row;
static const char* la_why(void* user) {
  const char* w = gtavi_nearby_people_unavailable(user);
  return w ? w : "Not available";
}
static const gtavi_menu_item* people_looked_row(void* user) {
  gtavi_np_info p;
  const int r = gtavi_looked_at(user, &p);  // reading it keeps the worker probing
  gtavi_menu_item* it = &s_la_row;
  *it = (gtavi_menu_item){.kind = GTAVI_ITEM_INFO,
                          .label = "Looking At",
                          .id = LA_ROW_ID,
                          .note = s_la_note,
                          .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN};
  const char* what = 0;
  s_la_note[0] = 0;
  switch (r) {
    case GTAVI_NP_UNAVAILABLE:
      it->unavailable = la_why;
      it->desc = "What the camera points at cannot be read in this build.";
      return it;
    case GTAVI_NP_NOT_READY:
      gtavi_str_copy(s_la_note, (int)sizeof(s_la_note), "Looking");
      it->desc = "Reading what the camera points at.";
      return it;
    case GTAVI_LA_PERSON:
      what = gtavi_ped_name(p.model);
      what = what ? what : gtavi_tr((p.flags & GTAVI_NP_F_HUMAN) ? "Person" : "Animal");
      // An unconfirmed reading (held, or behind something closer) still names them,
      // but the row stays a reading: their page would only open on "No longer nearby".
      if (p.flags & GTAVI_NP_F_UNCONFIRMED) {
        it->desc =
            "Aim at them again: this reading is held or something closer is in the way, "
            "so Cross does not open their page.";
        break;
      }
      it->kind = GTAVI_ITEM_SUBMENU;
      it->child = &g_np_person_page;
      it->desc =
          "Cross keeps this person and opens their page: Play As, Recruit or Attack. It can "
          "name somebody else: check the name first.";
      break;
    case GTAVI_LA_VEHICLE:
      what = gtavi_vehicle_model_name(user, p.model);
      what = what ? what : gtavi_tr("Vehicle");
      it->desc =
          (p.flags & GTAVI_NP_F_UNCONFIRMED)
              ? "A vehicle. Aim at it again before using Get In or Launch It in the Vehicle menu."
              : "A vehicle. In the Vehicle menu, Get In puts you in the driver's seat.";
      break;
    case GTAVI_LA_OBJECT:
      what = gtavi_tr("Object");
      it->desc = "An object. Nothing to do with it here yet.";
      break;
    case GTAVI_LA_SURFACE:
      gtavi_str_copy(s_la_note, (int)sizeof(s_la_note), "Nothing usable");
      it->desc = "The camera points at the world or at something the menu cannot use.";
      return it;
    default:
      gtavi_str_copy(s_la_note, (int)sizeof(s_la_note), "Nothing in range");
      it->desc = "Nothing within 60 m where the camera points. Aim at someone or a vehicle.";
      return it;
  }
  int n = gtavi_str_copy(s_la_note, (int)sizeof(s_la_note), what);
  if (p.distance >= 0.0f) {
    char d[12];
    np_distance(d, p.distance, user);
    n += gtavi_str_copy(s_la_note + n, (int)sizeof(s_la_note) - n, ", ");
    gtavi_str_copy(s_la_note + n, (int)sizeof(s_la_note) - n, d);
  }
  return it;
}
static const gtavi_menu_item k_people_nearby = {
    GTAVI_SUBMENU_F("Nearby People", &g_np_page), .id = 0x0b57, .flags = GTAVI_ITEM_NO_PIN,
    .desc =
        "The nearest people and animals within 40 m, up to 12 at a time: pick a person to Play "
        "As or Recruit, or an animal to make your companion."};

// --- The People page: Recruit, then everyone with you, then Dismiss All.
#define PEOPLE_PERSON_ROW \
  {GTAVI_SUBMENU_F("", &g_people_person_page), .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM}
static gtavi_menu_item s_people_ring[4] = {PEOPLE_PERSON_ROW, PEOPLE_PERSON_ROW, PEOPLE_PERSON_ROW,
                                           PEOPLE_PERSON_ROW};
// Recently Left: the newest departures as the worker saw them, keyed by record serial. Rows are
// this base + the serial (0x00b5 is ALLA_CLIP_ID).
#define PEOPLE_LEFT_ID \
  GTAVI_ID_RANGE(0x00b80000u, 0x00b8ffffu, "a person who left, by departure serial")
#define PEOPLE_LEFT_ROWS 3
static const gtavi_menu_item k_people_section_left = {GTAVI_SECTION_F("Recently Left")};
static gtavi_menu_item s_people_left[PEOPLE_LEFT_ROWS];
static char s_people_left_label[PEOPLE_LEFT_ROWS][PEOPLE_NAME_CAP];
static int32_t people_left_count(void* user) {
  gtavi_actor_depart_info d[PEOPLE_LEFT_ROWS];
  return gtavi_actor_departures(user, d, PEOPLE_LEFT_ROWS);
}
static const gtavi_menu_item* people_left_row(int32_t i, void* user) {
  gtavi_actor_depart_info d[PEOPLE_LEFT_ROWS];
  const int n = gtavi_actor_departures(user, d, PEOPLE_LEFT_ROWS);
  if (i < 0 || i >= n) {
    return &k_people_section_left;
  }
  gtavi_menu_item* it = &s_people_left[i];
  const char* name = gtavi_ped_name(d[i].model);
  if (d[i].id && name) {
    gtavi_str_copy(s_people_left_label[i], PEOPLE_NAME_CAP, name);
  } else if (d[i].id) {
    people_name(s_people_left_label[i], PEOPLE_NAME_CAP, d[i].id);
  } else {
    gtavi_tr_copy(s_people_left_label[i], PEOPLE_NAME_CAP, "Unclaimed Spawn");
  }
  it->kind = GTAVI_ITEM_INFO;
  it->flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM;
  it->label = s_people_left_label[i];
  it->id = PEOPLE_LEFT_ID + d[i].serial;
  it->note = people_depart_note(&d[i]);
  it->desc = people_depart_desc(&d[i]);
  return it;
}
// While you play as someone, and while the return shows its result, Return to My Character leads
// People, so the way back is one press from the menu's second row. Same callback and result as the
// row on the Play As page. When this row comes or goes the menu keeps the selection on its row.
static const gtavi_menu_item k_people_return = {
    GTAVI_ACTION_F("Return to My Character", play_as_return_press),
    .id = 0x0b44,
    .verb = "Return",
    .op = play_as_return_op,
    .unavailable = gtavi_play_as_return_unavailable,
    .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_LOCK_RECEIPT,
    .desc = "Try to return to the character you left, where you left them."};
static int people_return_shown(void* user) {
  gtavi_op_state o = {0, -1, 0, 0, 0, 0};
  gtavi_play_as_op(user, GTAVI_PA_REQ_RETURN, &o);
  return gtavi_play_as_return_unavailable(user) == 0 || o.status != GTAVI_STATUS_NONE;
}
static const gtavi_menu_item* people_looked_slot(int32_t k, void* user) {
  (void)k;
  return people_looked_row(user);
}
static const gtavi_menu_item* people_with_row(int32_t k, void* user) {
  (void)k;
  gtavi_writer w;
  gtavi_writer_init(&w, s_people_with, (int)sizeof(s_people_with));
  const gtavi_arg a[2] = {GTAVI_ARG_INT(people_count_list(user)),
                          GTAVI_ARG_INT((int32_t)GTAVI_ACTORS_MAX)};
  gtavi_put_fmt(&w, "With You ({0} of {1})", a, 2);
  return &s_people_section_with;
}
static int people_nobody_shown(void* user) {
  return people_count_list(user) <= 0;
}
static const gtavi_menu_item* people_keep_up_row(int32_t k, void* user) {
  (void)k;
  s_people_keep_up = gtavi_actor_keep_up(user) ? 1 : 0;
  return &k_people_keep_up;
}
// The Everyone section and its four orders, from two people up.
static const gtavi_menu_item* const k_people_all_rows[] = {
    &k_people_section_all, &k_people_all_follow, &k_people_all_hold, &k_people_all_guard,
    &k_people_all_protect};
static int32_t people_all_rows_count(void* user) {
  return people_count_list(user) >= 2
             ? (int32_t)(sizeof(k_people_all_rows) / sizeof(k_people_all_rows[0]))
             : 0;
}
static const gtavi_menu_item* people_all_row(int32_t k, void* user) {
  (void)user;
  return k_people_all_rows[k];
}
static int people_left_shown(void* user) {
  return people_left_count(user) > 0;
}
// One of the people with you, in recruit order.
static const gtavi_menu_item* people_actor_row(int32_t i, void* user) {
  gtavi_actor_info a[GTAVI_ACTORS_MAX];
  const int n = gtavi_actor_list(user, a, (int)GTAVI_ACTORS_MAX);
  if (i >= n) {
    return 0;
  }
  const unsigned k = s_people_next++ & 3u;
  gtavi_menu_item* it = &s_people_ring[k];
  people_actor_name(s_people_label[k], PEOPLE_NAME_CAP, a, n, i);
  it->label = s_people_label[k];
  it->id = PEOPLE_ROW_ID + a[i].id;
  const int wheel = people_wheel_step(user, &a[i]);
  const char* stop = people_stop_help(&a[i]);
  const char* st = a[i].played ? "Playing"
                   : wheel != WHEEL_NONE ? k_wheel_words[wheel]
                   : a[i].state == GTAVI_ACTOR_WALKING ? "Walking"
                   : a[i].state == GTAVI_ACTOR_STROLLING ? "Strolling"
                                                        : people_state_text(&a[i]);
  // Group members can walk away too. Show the last distance without inferring movement.
  if (!a[i].played && a[i].distance >= 0.0f &&
      (stop || wheel != WHEEL_NONE || a[i].state == GTAVI_ACTOR_BOARDING ||
       a[i].state == GTAVI_ACTOR_HOLDING ||
       a[i].state == GTAVI_ACTOR_GO_STARTING || a[i].state == GTAVI_ACTOR_WALKING ||
       a[i].state == GTAVI_ACTOR_STROLL_STARTING || a[i].state == GTAVI_ACTOR_STROLLING ||
       a[i].state == GTAVI_ACTOR_STRAYED || a[i].state == GTAVI_ACTOR_FOLLOWING)) {
    char* const end = s_people_note[k] + sizeof(s_people_note[k]) - 1;
    char* o = s_people_note[k] + gtavi_tr_copy(s_people_note[k], 24, st);
    o += gtavi_str_copy(o, (int)(end - o + 1), ", ");
    people_distance(o, end, a[i].distance, user);
    st = s_people_note[k];
  }
  it->note = st;
  it->desc = a[i].played ? "You are playing as them. Return to My Character leads this page."
             : stop      ? stop
             : wheel != WHEEL_NONE ? k_wheel_descs[wheel]
             : a[i].state == GTAVI_ACTOR_BOARDING ? "Wait for them to sit down"
             : a[i].state == GTAVI_ACTOR_STROLLING
                 ? "Strolling nearby. Use Hold Position to stop them before giving another order."
             : a[i].state == GTAVI_ACTOR_GO_STARTING || a[i].state == GTAVI_ACTOR_WALKING ||
                     a[i].state == GTAVI_ACTOR_STROLL_STARTING
                 ? people_state_text(&a[i])
             : a[i].state == GTAVI_ACTOR_HOLDING
                 ? "Hold ordered. They may still fight or flee. Cross for options."
             : a[i].state == GTAVI_ACTOR_STRAYED && gtavi_actor_follow_paused(user)
                 ? "Automatic retries pause during this mission. Try Follow Me nearby or Bring "
                   "to Me from farther away."
             : a[i].state == GTAVI_ACTOR_STRAYED && a[i].far && a[i].keep_up
                 ? "Too far to rejoin. Try Bring to Me. Keep Up may help beyond 80 m if both "
                   "of you are on foot."
             : a[i].state == GTAVI_ACTOR_STRAYED && a[i].far
                 ? "Too far to rejoin automatically. Cross, then Bring to Me."
             : a[i].state == GTAVI_ACTOR_STRAYED ? "Join unconfirmed. Cross, then try Follow Me."
             : a[i].state == GTAVI_ACTOR_JOINING ? people_join_help(&a[i], 0)
             : people_retry_follow(&a[i])
                 ? "In your group but walking away? Cross for Follow Me or Bring to Me."
                 : people_follow_help(&a[i]);
  return it;
}
// Return to My Character while playing as someone else; Add Someone (the spawn rows need the
// creator arm, their `.needs`); Around You; With You (the people, or one line when nobody is); Keep
// Up; Play As (its `.needs`); Everyone from two people up; Dismiss All; Recently Left while anyone
// left.
enum { PEOPLE_SLOT_ACTORS = 10 };
static const gtavi_slot k_people_slots[] = {
    {.item = &k_people_return, .offered = people_return_shown},
    {.item = &k_people_section_recruit},
    {.item = &k_people_nearest},
    {.item = &k_people_aimed},
    {.item = &k_people_spawn_browse},
    {.item = &k_people_lookalike},
    {.item = &k_people_section_around},
    {.item = &k_people_nearby},
    {.row = people_looked_slot},
    {.row = people_with_row},
    [PEOPLE_SLOT_ACTORS] = {.count = people_count_list, .row = people_actor_row},
    {.item = &k_people_nobody, .offered = people_nobody_shown},
    {.row = people_keep_up_row},
    {.item = &k_people_play_as},
    {.count = people_all_rows_count, .row = people_all_row},
    {.item = &k_people_dismiss_all},
    {.item = &k_people_section_left, .offered = people_left_shown},
    {.count = people_left_count, .row = people_left_row},
};
static int32_t people_count(void* user) {
  gtavi_names_service(user);  // the names of the people shown (drawn rows asked for them)
  return gtavi_slots_count(k_people_slots, GTAVI_SLOT_N(k_people_slots), user);
}
static const gtavi_menu_item* people_row(int32_t r, void* user) {
  return gtavi_slots_row(k_people_slots, GTAVI_SLOT_N(k_people_slots), r, user);
}
static void people_list_open(const gtavi_menu_item* from, void* user) {
  (void)from;
  (void)user;
  gtavi_names_retry();
}
// First open with people beside you starts on the first of them (the rows used most once someone
// is with you), not seven rows above at Recruit Nearest; Return to My Character, when shown, stays
// first. A remembered place wins, as on every page.
static int32_t people_first_row(void* user) {
  return !people_return_shown(user) && people_count_list(user) > 0
             ? gtavi_slots_count(k_people_slots, PEOPLE_SLOT_ACTORS, user)  // the rows above them
             : 0;
}
GTAVI_SHARED const gtavi_menu_page g_people_page = {.title = "People",
                                                    .crumb = "People",
                                                    .id = 0x3800,
                                                    .on_open = people_list_open,
                                                    .first_row = people_first_row,
                                                    .count = people_count,
                                                    .row = people_row};
