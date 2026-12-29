// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"

// --- Player > Performances (contract in people.h). ---
// Pairs of an animation dictionary and a clip that the game's own scripts play, with the other
// arguments they pass. A missing dictionary is refused when played (DOES_ANIM_DICT_EXIST).
#define AF(d, c, fd, fc, bi, bo, dur, fl, f40, f48, ph, f34, lbl, grp, ends, src) \
  {d, c, fd, fc, bi, bo, dur, fl, f40, f48, ph, f34, lbl, grp, ends, src}
const gtavi_anim_entry gtavi_anim_entries[GTAVI_ANIM_ENTRIES] = {
    // Idle
    AF(0xF72F8FF5u, 0x646C0DAFu, 0, 0, 0.5f, 0.5f, 5500, 1u, 0x20009u, 0x8200u, 0.0f, 0,
       "Bad Smell", GTAVI_ANIM_GROUP_IDLE, GTAVI_ANIM_ENDS_TIMED, "0x7408B51726CF6CC1:27263"),
    AF(0x467D32B4u, 0x71F9A8BEu, 0xF0F10343u, 0x71F9A8BEu, 0.125f, 0.125f, -1, 0u, 1u, 0x8000u,
       0.0f, 0, "Shocked", GTAVI_ANIM_GROUP_IDLE, GTAVI_ANIM_ENDS_SELF,
       "0x2EF967F2ED888B0F:178680"),
    AF(0x10DB3069u, 0xD0D48928u, 0, 0, 0.5f, 0.5f, -1, 0u, 0u, 0u, 0.0f, 0, "Neck Ache",
       GTAVI_ANIM_GROUP_IDLE, GTAVI_ANIM_ENDS_SELF, "0x32F79821630AC467:57477"),
    AF(0x47B7F170u, 0x4C633D07u, 0, 0, 1.5f, 0.125f, -1, 1u, 0x2000001u, 0x8001u, 0.0f, 0,
       "Hold Injury", GTAVI_ANIM_GROUP_IDLE, GTAVI_ANIM_ENDS_LOOP, "0x645D8EF0017EA40E:6661"),
    // Gestures (the neutral standing dictionary is record B only in the PS5 table)
    AF(0x420CE9CCu, 0x67084D54u, 0, 0, 0.3f, 0.125f, -1, 0u, 1u, 0x8000u, 0.0f, 0, "Make a Point",
       GTAVI_ANIM_GROUP_GESTURES, GTAVI_ANIM_ENDS_SELF, "0x11F01CFCA4C9107E:20448"),
    AF(0x420CE9CCu, 0xF037D5C6u, 0, 0, 0.3f, 0.125f, -1, 0u, 0u, 0u, 0.0f, 0, "Cheer",
       GTAVI_ANIM_GROUP_GESTURES, GTAVI_ANIM_ENDS_SELF, "0x91F5AF2CE588CC2B:22911"),
    AF(0x420CE9CCu, 0xB0B74E4Du, 0, 0, 0.3f, 0.125f, -1, 0u, 0u, 0u, 0.0f, 0, "Despair",
       GTAVI_ANIM_GROUP_GESTURES, GTAVI_ANIM_ENDS_SELF, "0x91F5AF2CE588CC2B:22937"),
    AF(0x26B0AE17u, 0x0F6BE881u, 0, 0, 0.125f, 0.125f, -1, 0u, 0x48u, 0u, 0.0f, 0, "Wave Over",
       GTAVI_ANIM_GROUP_GESTURES, GTAVI_ANIM_ENDS_SELF, "0xA59181FFDB0364A6:690231"),
    // Scenarios
    AF(0xE72E2890u, 0x7B666B69u, 0, 0, 0.125f, 0.125f, -1, 2u, 0u, 0u, 0.0f, 0, "Play Dead",
       GTAVI_ANIM_GROUP_SCENARIOS, GTAVI_ANIM_ENDS_HOLD, "0xF2AC3B84ED45A354:31640"),
    AF(0x6B4DB6F4u, 0x44E21C90u, 0x8880C1E7u, 0x44E21C90u, 1.0f, 1.75f, -1, 0u, 0u, 0u, 0.0f, 0,
       "Kneel and Inspect", GTAVI_ANIM_GROUP_SCENARIOS, GTAVI_ANIM_ENDS_SELF,
       "0x982BE08AFF02C4C0:16720"),
    AF(0x2D2CF958u, 0xE9BFF8C2u, 0x2D0923FEu, 0xE9BFF8C2u, 1.0f, 1.0f, -1, 0u, 0u, 0u, 0.0f, 0,
       "Stand Up from Kneeling", GTAVI_ANIM_GROUP_SCENARIOS, GTAVI_ANIM_ENDS_SELF,
       "0x982BE08AFF02C4C0:16729"),
    AF(0xC5B66E56u, 0xE58BA1FCu, 0, 0, 1.0f, 1.0f, -1, 1u, 0u, 0u, 0.0f, 0, "Smoke Break",
       GTAVI_ANIM_GROUP_SCENARIOS, GTAVI_ANIM_ENDS_LOOP, "0xCEC98E1E77B8DB5E:28457"),
    AF(0x3D88872Fu, 0x483BE753u, 0, 0, 0.125f, 0.125f, -1, 1u, 0u, 0u, 0.0f, 0,
       "Smoke Break (Restless)", GTAVI_ANIM_GROUP_SCENARIOS, GTAVI_ANIM_ENDS_LOOP,
       "0xCEC98E1E77B8DB5E:74963"),
    // A timed loop: the stock site plays it for 500 ms; the rifle variant's 4500 ms is used here.
    AF(0x5ECA36C2u, 0x63F2F1D1u, 0, 0, 0.125f, 0.125f, 4500, 1u, 0u, 0u, 0.0f, 0, "Radio Call",
       GTAVI_ANIM_GROUP_SCENARIOS, GTAVI_ANIM_ENDS_TIMED, "0x74B94402D94C28CF:12210"),
    // Actions
    AF(0xA397B976u, 0xD3CC8534u, 0, 0, 0.125f, 0.5f, -1, 4u, 0u, 0u, 0.1f, 2, "Door Kick",
       GTAVI_ANIM_GROUP_ACTIONS, GTAVI_ANIM_ENDS_SELF, "0x98A2A4894E69485B:4615"),
};
#undef AF

// The game's 144-byte parameter block for playing a clip (as script 0x7408B51726CF6CC1:27263-27298
// fills it). The game reads it only during the call, and a block outside the script VM's heap is
// skipped by its write barrier, so it can be static data here.
static uint8_t gtavi_anim_block[0x90] __attribute__((aligned(16)));
// A registry clip's block: the stock library wrapper's defaults (blends 0.125, the clip's own
// length, no flags); a loop sets flags bit 0 (as the stock looping sites do). Rewritten at each
// play.
GTAVI_SHARED gtavi_anim_entry gtavi_anim_reg_fill = {0,
                                                     0,
                                                     0,
                                                     0,
                                                     0.125f,
                                                     0.125f,
                                                     -1,
                                                     0u,
                                                     0u,
                                                     0u,
                                                     0.0f,
                                                     0,
                                                     "Animation",
                                                     GTAVI_ANIM_GROUP_IDLE,
                                                     GTAVI_ANIM_ENDS_SELF,
                                                     "0x3605B69676D588EE func_173F5B defaults"};

// The block as the stock wrapper fills it: defaults first, then the entry's stock values.
static void gtavi_anim_fill(const gtavi_anim_entry* e, uint32_t dict, uint32_t clip) {
  for (unsigned i = 0; i < sizeof(gtavi_anim_block); ++i) {
    gtavi_anim_block[i] = 0;
  }
  uint8_t* b = gtavi_anim_block;
  *(uint32_t*)(b + 0x08) = dict;
  *(uint32_t*)(b + 0x0c) = clip;
  *(uint32_t*)(b + 0x10) = f32_bits(e->phase);
  *(uint32_t*)(b + 0x14) = 0x3f800000u;  // 1.0f
  *(uint32_t*)(b + 0x18) = 0x3f800000u;  // 1.0f
  *(uint32_t*)(b + 0x20) = f32_bits(e->blend_in);
  *(uint32_t*)(b + 0x24) = f32_bits(e->blend_out);
  *(int32_t*)(b + 0x28) = e->duration_ms;
  *(int32_t*)(b + 0x34) = e->f34;
  *(uint64_t*)(b + 0x38) = e->flags;
  *(uint64_t*)(b + 0x40) = e->f40;
  *(uint64_t*)(b + 0x48) = e->f48;
  *(uint32_t*)(b + 0x50) = 0xbf800000u;  // -1.0f
  // +0x58 and +0x68: zero vectors (already zero).
}

static int gtavi_anim_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, DOES_ANIM_DICT_EXIST) && GTAVI_NAT(m, REQUEST_ANIM_DICT) &&
         GTAVI_NAT(m, HAS_ANIM_DICT_LOADED) && GTAVI_NAT(m, REMOVE_ANIM_DICT) &&
         GTAVI_NAT(m, PLAY_ENTITY_SCRIPTED_ANIM) && GTAVI_NAT(m, IS_ENTITY_PLAYING_ANIM) &&
         GTAVI_NAT(m, STOP_ANIM_TASK) && GTAVI_NAT(m, IS_PED_ON_FOOT);
}

static void gtavi_anim_report(gtavi_worker_mem* m, int32_t r) {
  m->anim_result = r;
  m->anim_result_tick = m->tick_count;
}

GTAVI_SHARED int gtavi_anim_subject(gtavi_worker_mem* m, uint32_t target, uint64_t h[2]) {
  return target ? gtavi_actor_handle(m, target, h) : gtavi_player_handle(m, h);
}

static int gtavi_anim_same_player(const gtavi_worker_mem* m) {
  return m->anim_target || (m->played_identity.coherent &&
                            m->anim_generation == m->played_identity.generation);
}

static const char* gtavi_anim_check(gtavi_worker_mem* m, uint32_t target, uint64_t h[2]) {
  if (!m || !gtavi_anim_natives(m)) {
    return "Not in this build";
  }
  if (m->anim_state != GTAVI_ANIM_IDLE) {
    return gtavi_anim_same_player(m) ? 0 : "Waiting for your character";
  }
  if (m->sc_state != GTAVI_SC_IDLE) {
    return "A scenario is running";
  }
  if (target) {
    if (!gtavi_actor_handle(m, target, h)) {
      return "No longer here";
    }
  } else {
    if (!m->played_identity.coherent) {
      return "Waiting for your character";
    }
    h[0] = m->played_identity.observed.h[0];
    h[1] = m->played_identity.observed.h[1];
  }
  if (!gtavi_ped_on_foot(m, h)) {
    return "On foot only";
  }
  if (target && GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) &&
      gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1))) {
    return "They are not alive";
  }
  return 0;
}

const char* gtavi_anim_unavailable_on(void* user, uint32_t target) {
  uint64_t h[2];
  return gtavi_anim_check(user, target, h);
}

int gtavi_anim_play_on(void* user, uint32_t target, int32_t entry) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->anim_state != GTAVI_ANIM_IDLE) {
    return 0;
  }
  if (m->release_all || entry < 0 || entry >= GTAVI_ANIM_ENTRIES) {
    gtavi_anim_report(m, GTAVI_ANIM_R_NONE);  // the earlier answer is not left on any row
    return 0;
  }
  const gtavi_anim_entry* e = &gtavi_anim_entries[entry];
  // Lucia gets the female variant where the game has one (a male clip also plays on her). An
  // actor's sex is not read yet: actors get the base clip.
  const int female = !target && e->female_dict && gtavi_player_character(m) == GTAVI_CHAR_LUCIA;
  return gtavi_anim_begin(m, entry, female ? e->female_dict : e->dict,
                          female ? e->female_clip : e->clip, target);
}

// Bind the attempt before the dictionary check: even a refusal belongs to this subject.
GTAVI_SHARED int gtavi_anim_begin(gtavi_worker_mem* m, int32_t entry, uint32_t dict, uint32_t clip,
                                  uint32_t target) {
  if (gtavi_anim_check(m, target, m->anim_ped)) {
    gtavi_anim_report(m, GTAVI_ANIM_R_NONE);
    return 0;
  }
  m->anim_target = target;
  m->anim_owner = m->played_identity.observed.ped;
  m->anim_generation = m->played_identity.generation;
  m->anim_dict = dict;
  m->anim_clip = clip;
  m->anim_entry = entry;
  m->world_call.args[0] = dict;
  gtavi_world_call(m, GTAVI_NAT(m, DOES_ANIM_DICT_EXIST), 1);
  if (!(m->world_call.ret[0] & 0xff)) {
    gtavi_anim_report(m, GTAVI_ANIM_R_NO_DICT);
    return 0;
  }
  m->world_call.args[0] = dict;
  gtavi_world_call_pinned(m, GTAVI_NAT(m, REQUEST_ANIM_DICT), 1);
  m->anim_dict_held = 1;
  m->anim_wait = 0;
  m->anim_seen_playing = 0;
  m->anim_stop_request = 0;
  m->anim_state = GTAVI_ANIM_LOADING;
  gtavi_anim_report(m, GTAVI_ANIM_R_NONE);
  return 1;
}

__attribute__((noinline)) int32_t gtavi_anim_current(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->anim_state != GTAVI_ANIM_IDLE && gtavi_anim_same_player(m) ? m->anim_entry : -1;
}

int gtavi_anim_attempt_is(const void* user, int32_t entry, uint32_t target, uint32_t dict,
                          uint32_t clip) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->anim_entry == entry && gtavi_anim_same_player(m) &&
         (entry >= 0 || (m->anim_target == target && m->anim_dict == dict && m->anim_clip == clip));
}

void gtavi_anim_stop(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && m->anim_state != GTAVI_ANIM_IDLE) {
    m->anim_stop_request = 1;
  }
}

GTAVI_SHARED void gtavi_anim_remove(gtavi_worker_mem* m, int32_t result) {
  if (m->anim_dict_held) {
    m->world_call.args[0] = m->anim_dict;
    gtavi_world_call_pinned(m, GTAVI_NAT(m, REMOVE_ANIM_DICT), 1);
    m->anim_dict_held = 0;
  }
  m->anim_state = GTAVI_ANIM_IDLE;
  m->anim_stop_request = 0;
  gtavi_anim_report(m, result);
}

static int gtavi_anim_playing(gtavi_worker_mem* m) {
  return gtavi_ret_bool(GTAVI_ECALL3(m, IS_ENTITY_PLAYING_ANIM, m->anim_ped, GTAVI_PLAIN,
                                     m->anim_dict, m->anim_clip, 1));
}

// 0 = refused: the clip's person is the player now, and it is still ours to stop.
static int gtavi_anim_send_stop(gtavi_worker_mem* m) {
  const int scope = gtavi_guard_open(m, m->anim_target ? gtavi_ac_slot(m, m->anim_target) : -1);
  GTAVI_ECALL3(m, STOP_ANIM_TASK, m->anim_ped, GTAVI_PLAIN, m->anim_dict, m->anim_clip,
               f32_bits(0.125f));
  m->anim_state = GTAVI_ANIM_STOPPING;
  if (!m->anim_target) {
    m->anim_wait = 0;
  }
  return !gtavi_guard_close(m, scope);
}

static int gtavi_anim_ended(gtavi_worker_mem* m, int owned) {
  if (!gtavi_anim_playing(m)) {
    return !m->anim_target || m->anim_seen_playing || m->anim_wait >= GTAVI_ANIM_SEEN_TICKS;
  }
  if (!m->anim_seen_playing && m->anim_target) {
    if (!owned || gtavi_anim_send_stop(m)) {  // first active read after the earlier stop
      m->anim_seen_playing = 1;
    }
  }
  return 0;
}

static int gtavi_anim_owned(gtavi_worker_mem* m, uint32_t target) {
  if (!target) {
    return 1;
  }
  const int s = gtavi_ac_slot(m, target);
  return s >= 0 && gtavi_ac_continuing(m, (uint32_t)s);
}

GTAVI_SHARED void gtavi_worker_anim(gtavi_worker_mem* m) {
  if (m->anim_state == GTAVI_ANIM_IDLE) {
    return;
  }
  if (!gtavi_anim_natives(m)) {
    if (m->anim_target || !GTAVI_NAT(m, REMOVE_ANIM_DICT)) {
      m->anim_stop_request = 1;
      return;
    }
    gtavi_anim_remove(m, GTAVI_ANIM_R_UNAVAILABLE);
    return;
  }
  m->anim_wait++;
  // The subject: the same actor, alive, on foot (checked every tick).
  if (m->anim_target) {
    // Task ownership includes the actor id, both handle words and the living ped behind them.
    const int access = gtavi_ac_task_access(m, (uint32_t)gtavi_ac_slot(m, m->anim_target),
                                            m->anim_target, m->anim_ped);
    if (access != GTAVI_AC_TASK_OWNED) {
      m->anim_stop_request = 1;
      if (m->anim_state == GTAVI_ANIM_LOADING || access == GTAVI_AC_TASK_GONE ||
          (access == GTAVI_AC_TASK_OBSERVE && gtavi_anim_ended(m, 0))) {
        gtavi_anim_remove(m, GTAVI_ANIM_R_CANCELLED);
      }
      return;
    }
  } else {
    // Even a lost subject gets a stop. Only the original ped may receive it.
    if (!m->entity_resolver || (uintptr_t)gtavi_entity_ptr(m, m->anim_ped) != m->anim_owner) {
      gtavi_anim_remove(m, GTAVI_ANIM_R_CANCELLED);
      return;
    }
  }
  const int same = gtavi_anim_same_player(m);
  const int lost = !same || !gtavi_ped_on_foot(m, m->anim_ped);
  const int stop = m->release_all || m->anim_stop_request;
  if (m->anim_state == GTAVI_ANIM_LOADING) {
    if (stop || lost) {
      gtavi_anim_remove(m, stop ? GTAVI_ANIM_R_STOPPED : GTAVI_ANIM_R_CANCELLED);
      return;
    }
    m->world_call.args[0] = m->anim_dict;
    gtavi_world_call_pinned(m, GTAVI_NAT(m, HAS_ANIM_DICT_LOADED), 1);
    if (!gtavi_ped_comp_present(m, m->anim_ped, m->ped_anim_comp_lookup_fn)) {
      gtavi_anim_remove(m, GTAVI_ANIM_R_CANCELLED);  // PLAY_ENTITY_SCRIPTED_ANIM would fault
      return;
    }
    const int loaded = (m->world_call.ret[0] & 0xff) != 0;
    if (loaded) {
      gtavi_anim_fill(m->anim_entry < 0 ? &gtavi_anim_reg_fill : &gtavi_anim_entries[m->anim_entry],
                      m->anim_dict, m->anim_clip);
      m->world_call.args[0] = m->anim_ped[0];
      m->world_call.args[1] = m->anim_ped[1];
    }
    // One that may not go out yet waits as for the dictionary, no longer.
    if (loaded && GTAVI_SEND1(m, m->anim_target ? gtavi_ac_slot(m, m->anim_target) : GTAVI_SEND_OWN,
                              PLAY_ENTITY_SCRIPTED_ANIM, GTAVI_PLAIN,
                              (uint64_t)(uintptr_t)gtavi_anim_block)) {
      m->anim_plays++;
      m->anim_state = GTAVI_ANIM_PLAYING;
      m->anim_wait = 0;
    } else if (m->anim_wait >= GTAVI_ANIM_LOAD_TICKS) {
      gtavi_anim_remove(m, GTAVI_ANIM_R_TIMEOUT);
    }
    return;
  }
  if (m->anim_state == GTAVI_ANIM_PLAYING) {
    if (stop || lost) {
      m->anim_result = stop ? GTAVI_ANIM_R_STOPPED : GTAVI_ANIM_R_CANCELLED;
      gtavi_anim_send_stop(m);
      return;
    }
    if (!m->anim_seen_playing || m->anim_wait % GTAVI_ANIM_POLL_TICKS == 0) {
      const int playing = gtavi_anim_playing(m);
      if (playing && !m->anim_seen_playing) {
        m->anim_seen_playing = 1;
        gtavi_anim_report(m, GTAVI_ANIM_R_PLAYING);
      } else if (!playing && m->anim_seen_playing) {
        gtavi_anim_remove(m, GTAVI_ANIM_R_FINISHED);  // it ended by itself
      } else if (!playing && m->anim_wait >= GTAVI_ANIM_SEEN_TICKS) {
        gtavi_anim_send_stop(m);  // never shown: make sure nothing is left, then remove
        m->anim_result = GTAVI_ANIM_R_NOT_SEEN;
      }
    }
    return;
  }
  // An owned actor keeps the dictionary until playback has actually ended.
  const int32_t why = m->anim_result;
  if (!same || gtavi_anim_ended(m, 1) || (!m->anim_target && m->anim_wait >= GTAVI_ANIM_STOP_TICKS)) {
    gtavi_anim_remove(
        m, why == GTAVI_ANIM_R_NONE || why == GTAVI_ANIM_R_PLAYING ? GTAVI_ANIM_R_STOPPED : why);
  }
}

void gtavi_anim_op(void* user, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  out->status = GTAVI_STATUS_NONE;
  out->progress = -1;
  out->text = 0;
  if (!m || !gtavi_anim_same_player(m)) {
    return;
  }
  if (m->anim_state == GTAVI_ANIM_LOADING) {
    out->status = GTAVI_STATUS_LOADING;
    out->text = "Loading the animation";
    return;
  }
  if (m->anim_state == GTAVI_ANIM_PLAYING && !m->anim_stop_request) {
    out->status = m->anim_seen_playing ? GTAVI_STATUS_DONE : GTAVI_STATUS_PENDING;
    out->text = m->anim_seen_playing ? "Playing (Cross stops)" : "Starting";
    return;
  }
  if (m->anim_state == GTAVI_ANIM_STOPPING || m->anim_stop_request) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Stopping";
    return;
  }
  if (m->anim_result == GTAVI_ANIM_R_NONE || !gtavi_recent(m, m->anim_result_tick)) {
    return;
  }
  switch (m->anim_result) {
    case GTAVI_ANIM_R_FINISHED:
      out->status = GTAVI_STATUS_DONE;
      out->text = "Finished";
      break;
    case GTAVI_ANIM_R_STOPPED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Stopped";
      break;
    case GTAVI_ANIM_R_CANCELLED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Stopped: only on foot and as the same character";
      break;
    case GTAVI_ANIM_R_NO_DICT:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Animation not in this game version";
      break;
    case GTAVI_ANIM_R_TIMEOUT:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "The animation did not load";
      break;
    case GTAVI_ANIM_R_NOT_SEEN:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "The game did not play it";
      break;
    default:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Not available";
      break;
  }
}

// --- Scenarios (contract in people.h). ---

static int gtavi_sc_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, TASK_START_SCENARIO_IN_PLACE_HASH) &&
         GTAVI_NAT(m, IS_PED_USING_SCENARIO_HASH) && GTAVI_NAT(m, CLEAR_PED_TASKS) &&
         GTAVI_NAT(m, IS_PED_ON_FOOT);
}

GTAVI_SHARED void gtavi_sc_report(gtavi_worker_mem* m, int32_t r) {
  m->sc_result = r;
  m->sc_result_tick = m->tick_count ? m->tick_count : 1u;
}

const char* gtavi_scenario_unavailable_on(void* user, uint32_t target) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_sc_natives(m)) {
    return "Not in this build";
  }
  if (m->sc_state != GTAVI_SC_IDLE) {
    return 0;  // the row stops it
  }
  if (m->anim_state != GTAVI_ANIM_IDLE) {
    return "A performance is playing";
  }
  uint64_t h[2];
  if (!gtavi_anim_subject(m, target, h)) {
    return target ? "No longer here" : "Waiting for your character";
  }
  if (!gtavi_ped_on_foot(m, h)) {
    return "On foot only";
  }
  // On the player it is the player's own task, which a mission may hold. One of your people was
  // checked when they joined.
  if (!target && gtavi_player_in_mission_inventory(m)) {
    return "Not during a story mission";
  }
  return 0;
}

int gtavi_scenario_play_on(void* user, uint32_t target, uint32_t hash) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->sc_state != GTAVI_SC_IDLE) {
    return 0;
  }
  if (m->release_all || !hash || gtavi_scenario_unavailable_on(m, target)) {
    gtavi_sc_report(m, GTAVI_SC_R_NONE);  // no earlier scenario's answer on this attempt's entry
    return 0;
  }
  uint64_t h[2];
  if (!gtavi_anim_subject(m, target, h) || !gtavi_anim_owned(m, target)) {
    gtavi_sc_report(m, GTAVI_SC_R_NOT_OURS);
    return 0;
  }
  uint64_t* a = m->world_call.args;
  a[0] = h[0];
  a[1] = h[1];
  a[2] = hash;
  a[3] = 0;  // the stock majority (0, 0, 0, -1.0f, 0) of 1,110 sites
  a[4] = 0;
  a[5] = 0;
  a[6] = f32_bits(-1.0f);
  a[7] = 0;
  if (!gtavi_send(m, target ? gtavi_ac_slot(m, target) : GTAVI_SEND_OWN,
                  GTAVI_N_TASK_START_SCENARIO_IN_PLACE_HASH, 8, GTAVI_PLAIN)) {
    gtavi_sc_report(m, GTAVI_SC_R_NOT_OURS);
    return 0;
  }
  m->sc_ped[0] = h[0];
  m->sc_ped[1] = h[1];
  m->sc_target = target;
  m->sc_hash = hash;
  m->sc_wait = 0;
  m->sc_seen_using = 0;
  m->sc_stop_request = 0;
  m->sc_state = GTAVI_SC_STARTING;
  m->sc_starts++;
  gtavi_sc_report(m, GTAVI_SC_R_NONE);
  return 1;
}

void gtavi_scenario_stop(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && m->sc_state != GTAVI_SC_IDLE) {
    m->sc_stop_request = 1;
  }
}

uint32_t gtavi_scenario_current(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && m->sc_state != GTAVI_SC_IDLE) ? m->sc_hash : 0u;
}

static int gtavi_sc_using(gtavi_worker_mem* m) {
  return gtavi_ret_bool(
      GTAVI_ECALL1(m, IS_PED_USING_SCENARIO_HASH, m->sc_ped, GTAVI_PLAIN, m->sc_hash));
}

static int gtavi_sc_send_stop(gtavi_worker_mem* m, int32_t why) {
  const int scope = gtavi_guard_open(m, m->sc_target ? gtavi_ac_slot(m, m->sc_target) : -1);
  GTAVI_ECALL2(m, CLEAR_PED_TASKS, m->sc_ped, GTAVI_PLAIN, 1, 0);
  m->sc_state = GTAVI_SC_STOPPING;
  if (!m->sc_target) {
    m->sc_wait = 0;
  }
  m->sc_result = why;  // reported when the readback clears
  return !gtavi_guard_close(m, scope);
}

static int gtavi_sc_ended(gtavi_worker_mem* m, int owned) {
  if (!gtavi_sc_using(m)) {
    return !m->sc_target || m->sc_seen_using || m->sc_wait >= GTAVI_SC_SEEN_TICKS;
  }
  if (!m->sc_seen_using && m->sc_target) {
    if (!owned || gtavi_sc_send_stop(m, m->sc_result)) {
      m->sc_seen_using = 1;
    }
  }
  return 0;
}

// A clip still loading has put nothing on them: it ends, and its dictionary goes back once.
GTAVI_SHARED void gtavi_anim_unload(gtavi_worker_mem* m, uint32_t s) {
  if (m->anim_state == GTAVI_ANIM_LOADING && m->anim_target == m->actors[s].id &&
      gtavi_same_veh(m->anim_ped, m->actors[s].h)) {
    gtavi_anim_remove(m, GTAVI_ANIM_R_CANCELLED);
  }
}

// Scenario runs after actor release; Performance normally runs before it.
// Neither may send a stop on the saved handle after the slot is relinquished.
GTAVI_SHARED void gtavi_anim_leave_actor(gtavi_worker_mem* m, uint32_t s) {
  const uint32_t id = m->actors[s].id;
  if (m->anim_state != GTAVI_ANIM_IDLE && m->anim_target == id &&
      gtavi_same_veh(m->anim_ped, m->actors[s].h)) {
    if (m->anim_state == GTAVI_ANIM_PLAYING && GTAVI_NAT(m, STOP_ANIM_TASK)) {
      gtavi_anim_send_stop(m);
    }
  }
  if (m->sc_state != GTAVI_SC_IDLE && m->sc_target == id &&
      gtavi_same_veh(m->sc_ped, m->actors[s].h)) {
    if (m->sc_state != GTAVI_SC_STOPPING && GTAVI_NAT(m, CLEAR_PED_TASKS)) {
      gtavi_sc_send_stop(m, GTAVI_SC_R_CANCELLED);
    }
  }
}

GTAVI_SHARED void gtavi_worker_scenario(gtavi_worker_mem* m) {
  if (m->sc_state == GTAVI_SC_IDLE) {
    return;
  }
  if (!gtavi_sc_natives(m)) {
    if (m->sc_target) {
      m->sc_stop_request = 1;
      return;
    }
    m->sc_state = GTAVI_SC_IDLE;
    return;
  }
  m->sc_wait++;
  uint64_t h[2];
  const int same =
      gtavi_anim_subject(m, m->sc_target, h) && h[0] == m->sc_ped[0] && h[1] == m->sc_ped[1];
  if (m->sc_target) {
    const int access = gtavi_ac_task_access(m, (uint32_t)gtavi_ac_slot(m, m->sc_target),
                                            m->sc_target, m->sc_ped);
    if (access != GTAVI_AC_TASK_OWNED) {
      m->sc_stop_request = 1;
      if (access == GTAVI_AC_TASK_GONE ||
          (access == GTAVI_AC_TASK_OBSERVE && gtavi_sc_ended(m, 0))) {
        m->sc_state = GTAVI_SC_IDLE;
        m->sc_stop_request = 0;
        gtavi_sc_report(m, GTAVI_SC_R_CANCELLED);
      }
      return;
    }
  }
  if (m->release_all && !m->sc_target) {
    if (m->sc_state != GTAVI_SC_STOPPING) {
      GTAVI_ECALL2(m, CLEAR_PED_TASKS, m->sc_ped, GTAVI_PLAIN, 1, 0);
    }
    m->sc_state = GTAVI_SC_IDLE;
    gtavi_sc_report(m, GTAVI_SC_R_STOPPED);
    return;
  }
  if (m->sc_state == GTAVI_SC_STOPPING) {
    if (!same || gtavi_sc_ended(m, 1) || (!m->sc_target && m->sc_wait >= GTAVI_SC_STOP_TICKS)) {
      const int32_t why = m->sc_result;
      m->sc_state = GTAVI_SC_IDLE;
      gtavi_sc_report(
          m, why == GTAVI_SC_R_NONE || why == GTAVI_SC_R_ACTIVE ? GTAVI_SC_R_STOPPED : why);
    }
    return;
  }
  const int lost = !same || !gtavi_ped_on_foot(m, m->sc_ped) ||
                   (!m->sc_target && gtavi_player_in_mission_inventory(m));
  if (m->sc_stop_request || lost) {
    gtavi_sc_send_stop(m, m->sc_stop_request ? GTAVI_SC_R_STOPPED : GTAVI_SC_R_CANCELLED);
    return;
  }
  if (m->sc_state == GTAVI_SC_STARTING) {
    if (gtavi_sc_using(m)) {
      m->sc_seen_using = 1;
      m->sc_state = GTAVI_SC_ACTIVE;
      m->sc_wait = 0;
      gtavi_sc_report(m, GTAVI_SC_R_ACTIVE);
    } else if (m->sc_wait >= GTAVI_SC_SEEN_TICKS) {
      gtavi_sc_send_stop(m, GTAVI_SC_R_NOT_SEEN);
    }
    return;
  }
  if (m->sc_wait % GTAVI_SC_POLL_TICKS == 0 && !gtavi_sc_using(m)) {
    m->sc_state = GTAVI_SC_IDLE;
    gtavi_sc_report(m, GTAVI_SC_R_FINISHED);  // it ended by itself
  }
}

void gtavi_scenario_op(void* user, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  out->status = GTAVI_STATUS_NONE;
  out->progress = -1;
  out->text = 0;
  if (!m) {
    return;
  }
  if (m->sc_state == GTAVI_SC_STARTING) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Starting";
    return;
  }
  if (m->sc_state == GTAVI_SC_ACTIVE && !m->sc_stop_request) {
    out->status = GTAVI_STATUS_DONE;
    out->text = "Running (Cross stops)";
    return;
  }
  if (m->sc_state == GTAVI_SC_STOPPING || (m->sc_state != GTAVI_SC_IDLE && m->sc_stop_request)) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Stopping";
    return;
  }
  if (m->sc_result == GTAVI_SC_R_NONE || !gtavi_recent(m, m->sc_result_tick)) {
    return;
  }
  switch (m->sc_result) {
    case GTAVI_SC_R_FINISHED:
      out->status = GTAVI_STATUS_DONE;
      out->text = "Finished";
      break;
    case GTAVI_SC_R_STOPPED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Stopped";
      break;
    case GTAVI_SC_R_NOT_SEEN:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "It did not start here (try a clear spot)";
      break;
    case GTAVI_SC_R_CANCELLED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Stopped: on foot, outside missions, same person only";
      break;
    case GTAVI_SC_R_NOT_OURS:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "No longer in your group";
      break;
    default:
      break;
  }
}

GTAVI_SHARED gtavi_job_phase gtavi_anim_job_state(const gtavi_worker_mem* m) {
  if (m->anim_state == GTAVI_ANIM_IDLE) {
    return GTAVI_JOB_IDLE;
  }
  return m->anim_state == GTAVI_ANIM_LOADING && !m->anim_wait ? GTAVI_JOB_WAITING
                                                             : GTAVI_JOB_RUNNING;
}

GTAVI_SHARED gtavi_job_phase gtavi_scenario_job_state(const gtavi_worker_mem* m) {
  return m->sc_state == GTAVI_SC_IDLE ? GTAVI_JOB_IDLE : GTAVI_JOB_RUNNING;
}

GTAVI_SHARED void gtavi_anim_release(gtavi_worker_mem* m) {
  if (m->anim_state != GTAVI_ANIM_IDLE) {
    m->anim_stop_request = 1;  // a playing clip is a held effect
  }
}
