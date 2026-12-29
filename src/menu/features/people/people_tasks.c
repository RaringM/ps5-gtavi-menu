// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Attack, Go There, Come Here and Face Me: tasks for one of your people, each sent and then watched
// until the game reports it done or ended.

#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"

// --- People > [actor] > Attack (people.h GTAVI_ATK_*) -----------------------------------

static int gtavi_atk_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, TASK_COMBAT_PED) && GTAVI_NAT(m, GET_SCRIPT_TASK_STATUS) &&
         GTAVI_NAT(m, CANCEL_SCRIPT_TASK) && GTAVI_NAT(m, DOES_ENTITY_EXIST) &&
         GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) && GTAVI_NAT(m, GET_ENTITY_MODEL) &&
         m->entity_resolver && m->player_ped_global;
}

// The script task the running attack sent (21 for a person's TASK_COMBAT_PED, 22 for an animal's
// charge); 21 when none was recorded.
static uint64_t gtavi_atk_task(const gtavi_worker_mem* m) {
  return m->atk_task ? m->atk_task : GTAVI_ATK_TASK;
}

static void gtavi_atk_report(gtavi_worker_mem* m, int32_t r) {
  m->atk_result = r;
  m->atk_tick = m->tick_count;
}

static int32_t gtavi_atk_status(gtavi_worker_mem* m) {
  m->atk_status = gtavi_ret_i32(
      GTAVI_ECALL2(m, GET_SCRIPT_TASK_STATUS, m->atk_h, GTAVI_PLAIN, gtavi_atk_task(m), 0));
  return m->atk_status;
}

static const char* gtavi_task_actor_why(const gtavi_worker_mem* m, int slot) {
  if (slot < 0) {
    return "No longer here";
  }
  if (gtavi_ac_played(m, (uint32_t)slot)) {
    return "You are playing as them";
  }
  const int32_t blocked = gtavi_ac_order_block(m, (uint32_t)slot);
  if (blocked) {
    int32_t status;
    return gtavi_actor_result_text(blocked, &status);
  }
  const int32_t st = m->actors[slot].state;
  if (!gtavi_actor_settled(st)) {
    return "Wait for them to join";
  }
  return 0;
}

// A dismissed actor's task may still be draining after another person takes the slot.
GTAVI_SHARED int gtavi_atk_busy(const gtavi_worker_mem* m, uint32_t actor_id) {
  return m->atk_state != GTAVI_ATK_S_IDLE && m->atk_actor == actor_id;
}

static const char* gtavi_atk_actor_why(const gtavi_worker_mem* m, int slot) {
  const char* why = gtavi_task_actor_why(m, slot);
  if (why) {
    return why;
  }
  const int32_t st = m->actors[slot].state;
  // Somebody on Hold may attack: the stand-still waits while they fight and resumes where they end
  // up.
  if (st == GTAVI_ACTOR_HOLDING && m->actors[slot].going) {
    return "Wait until they get there";
  }
  if (m->actors[slot].at_wheel) {
    return "They are at the wheel";
  }
  if (m->actors[slot].boarding) {
    return "Wait for them to get in";
  }
  if (gtavi_ch_driving_slot(m, (uint32_t)slot)) {
    return "They are driving you";
  }
  return 0;
}

// The target is down: dead or dying, fatally injured, or knocked out. The last two matter because
// the combat task can end while the target is down but not yet dead. Each extra reading is used
// only when this build has it.
static int gtavi_atk_target_down(gtavi_worker_mem* m, const uint64_t t[2]) {
  if (gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, t, GTAVI_PLAIN, 1))) {
    return 1;
  }
  if (GTAVI_NAT(m, IS_PED_FATALLY_INJURED) &&
      gtavi_ret_bool(GTAVI_ECALL0(m, IS_PED_FATALLY_INJURED, t, GTAVI_PLAIN))) {
    return 1;
  }
  return GTAVI_NAT(m, WAS_PED_KNOCKED_OUT) &&
         gtavi_ret_bool(GTAVI_ECALL0(m, WAS_PED_KNOCKED_OUT, t, GTAVI_PLAIN));
}

static const char* gtavi_atk_entry_unavailable(const gtavi_worker_mem* m, uint32_t actor_id,
                                               const gtavi_np_entry* e) {
  if (!m || !gtavi_atk_natives(m)) {
    return "Not in this build";
  }
  if (m->atk_state != GTAVI_ATK_S_IDLE || m->atk_req) {
    return "An attack is under way";
  }
  const int slot = gtavi_ac_slot(m, actor_id);
  const char* why = gtavi_atk_actor_why(m, slot);
  if (why) {
    return why;
  }
  if (m->actors[slot].animal && !GTAVI_NAT(m, TASK_COMBAT_ANIMAL_CHARGE_PED)) {
    return "Not in this build";
  }
  if (!e) {
    return "No longer nearby";
  }
  if (e->flags & GTAVI_NP_F_DEAD) {
    return "They are not alive";
  }
  if (e->flags & GTAVI_NP_F_ACTOR) {
    return "One of yours";
  }
  if (e->flags & GTAVI_NP_F_SCRIPT) {
    return gtavi_np_script_reason(e->flags);
  }
  return 0;
}

const char* gtavi_actor_attack_unavailable(void* user, uint32_t actor_id, uint32_t np_id) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return gtavi_atk_entry_unavailable(m, actor_id, m ? gtavi_np_find(m, np_id) : 0);
}

const char* gtavi_actor_attack_unavailable_ref(void* user, uint32_t actor_id,
                                               const gtavi_person_ref* ref) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return gtavi_atk_entry_unavailable(m, actor_id, m ? gtavi_np_find_ref(m, ref) : 0);
}

static int gtavi_atk_entry(gtavi_worker_mem* m, uint32_t actor_id, const gtavi_np_entry* e) {
  if (!m || m->release_all || gtavi_atk_entry_unavailable(m, actor_id, e)) {
    return 0;
  }
  m->atk_req_actor = actor_id;
  m->atk_req_h[0] = e->h[0];
  m->atk_req_h[1] = e->h[1];
  m->atk_req_ptr = e->ptr;
  m->atk_req_model = e->model;
  m->atk_req_gen = gtavi_ac_owner_generation(m);
  m->atk_req = GTAVI_ATK_REQ_START;
  return 1;
}

int gtavi_actor_attack(void* user, uint32_t actor_id, uint32_t np_id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return gtavi_atk_entry(m, actor_id, m ? gtavi_np_find(m, np_id) : 0);
}

int gtavi_actor_attack_ref(void* user, uint32_t actor_id, const gtavi_person_ref* ref) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return gtavi_atk_entry(m, actor_id, m ? gtavi_np_find_ref(m, ref) : 0);
}

void gtavi_actor_attack_stop(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && (m->atk_state == GTAVI_ATK_S_STARTING || m->atk_state == GTAVI_ATK_S_ACTIVE)) {
    m->atk_req = GTAVI_ATK_REQ_STOP;
  }
}

uint32_t gtavi_actor_attacker(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && (m->atk_state == GTAVI_ATK_S_STARTING || m->atk_state == GTAVI_ATK_S_ACTIVE))
             ? m->atk_actor
             : 0u;
}

static void gtavi_atk_start(gtavi_worker_mem* m) {
  m->atk_req = GTAVI_ATK_REQ_NONE;
  const int slot = gtavi_ac_slot(m, m->atk_req_actor);
  const uint64_t* t = m->atk_req_h;
  const uint64_t pptr = gtavi_player_ped_ptr(m);
  // Attack runs before the actor unit, which lets the group go on a character change this tick.
  // A press made while the owner was unconfirmed is refused, never kept for when it reads again.
  const int owner = gtavi_ac_owner_reads(m);
  if (owner <= 0 || m->played_identity.generation != m->atk_req_gen) {
    // Only a coherent other player is a change of character; an unconfirmed one is just refused.
    gtavi_atk_report(m, owner < 0 ? GTAVI_ATK_R_CHANGED : GTAVI_ATK_R_STOPPED_BY);
    return;
  }
  if (!pptr || gtavi_atk_actor_why(m, slot) ||
      !gtavi_ac_continuing(m, (uint32_t)slot) ||
      (m->actors[slot].animal && !GTAVI_NAT(m, TASK_COMBAT_ANIMAL_CHARGE_PED)) ||
      !gtavi_np_still(m, t, m->atk_req_ptr, m->atk_req_model) || t[0] == 0 ||
      m->atk_req_ptr == pptr || gtavi_np_is_actor(m, t) || gtavi_atk_target_down(m, t) ||
      (GTAVI_NAT(m, IS_ENTITY_A_MISSION_ENTITY) &&
       gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, t, GTAVI_PLAIN)))) {
    gtavi_atk_report(m, GTAVI_ATK_R_REFUSED);
    return;
  }
  m->atk_slot = slot;
  m->atk_actor = m->actors[slot].id;
  m->atk_h[0] = m->actors[slot].h[0];
  m->atk_h[1] = m->actors[slot].h[1];
  m->atk_t[0] = t[0];
  m->atk_t[1] = t[1];
  m->atk_t_ptr = m->atk_req_ptr;
  m->atk_t_model = m->atk_req_model;
  m->atk_ped = pptr;
  const int charge = m->actors[slot].animal != 0;  // Sic 'Em: the animal charge, task 22
  m->atk_task = charge ? GTAVI_ATK_ANIMAL_TASK : GTAVI_ATK_TASK;
  uint64_t* a = m->world_call.args;
  a[2] = t[0];
  a[3] = t[1];
  a[4] = 0;
  a[5] = 0;
  a[6] = 0xffffffffu;  // the stock literal (float bits 0xFFFFFFFF)
  a[7] = 0;
  if (!gtavi_send(m, slot, charge ? GTAVI_N_TASK_COMBAT_ANIMAL_CHARGE_PED : GTAVI_N_TASK_COMBAT_PED,
                  charge ? 4 : 8, GTAVI_PLAIN)) {
    gtavi_atk_report(m, GTAVI_ATK_R_REFUSED);
    return;
  }
  m->atk_sends++;
  m->atk_state = GTAVI_ATK_S_STARTING;
  m->atk_frames = GTAVI_ATK_START_FRAMES;
  m->atk_status = -1;
  m->atk_admit = GTAVI_ATK_START_FRAMES;
  gtavi_atk_report(m, GTAVI_ATK_R_PENDING);
}

GTAVI_SHARED int gtavi_atk_end(gtavi_worker_mem* m, int32_t outcome, int cancel) {
  if (cancel) {
    m->atk_frames += !m->atk_frames;  // refused with its time up: due again at the next frame
    const int scope = gtavi_guard_open(m, m->atk_slot);
    if (m->atk_admit && gtavi_ch_task_active(gtavi_atk_status(m))) {
      m->atk_admit = 0;
    }
    GTAVI_ECALL2(m, CANCEL_SCRIPT_TASK, m->atk_h, GTAVI_PLAIN, gtavi_atk_task(m), 1);
    m->atk_cancels++;
    m->atk_outcome = outcome;
    m->atk_state = GTAVI_ATK_S_STOPPING;
    m->atk_frames = GTAVI_ATK_RELEASE_FRAMES;
    gtavi_atk_report(m, GTAVI_ATK_R_PENDING);
    return !gtavi_guard_close(m, scope);
  }
  m->atk_state = GTAVI_ATK_S_IDLE;
  m->atk_frames = 0;
  gtavi_atk_report(m, outcome);
  return 1;
}

GTAVI_SHARED gtavi_job_phase gtavi_attack_job_state(const gtavi_worker_mem* m) {
  if (m->atk_state != GTAVI_ATK_S_IDLE) {
    return GTAVI_JOB_RUNNING;
  }
  return m->atk_req == GTAVI_ATK_REQ_START ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_attack_job_stop(gtavi_worker_mem* m) {
  if (!m->release_all && gtavi_attack_job_state(m) == GTAVI_JOB_WAITING) {
    m->atk_req = GTAVI_ATK_REQ_NONE;
    gtavi_atk_report(m, GTAVI_ATK_R_STOPPED_BY);
  }
}

GTAVI_SHARED void gtavi_worker_attack(gtavi_worker_mem* m) {
  if (m->atk_state == GTAVI_ATK_S_IDLE) {
    if (m->atk_req == GTAVI_ATK_REQ_START && !m->release_all) {
      if (gtavi_all_off_selects(m, GTAVI_RELEASE_STOP)) {
        gtavi_atk_report(m, GTAVI_ATK_R_STOPPED_BY);  // a press while everything stops
      } else if (gtavi_atk_natives(m)) {
        gtavi_atk_start(m);
      }
    }
    m->atk_req = GTAVI_ATK_REQ_NONE;
    return;
  }
  if (!gtavi_atk_natives(m)) {
    return;
  }
  const int stop_all = m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP);
  const int access = gtavi_ac_task_access(m, (uint32_t)m->atk_slot, m->atk_actor, m->atk_h);
  if (access != GTAVI_AC_TASK_OWNED) {
    m->atk_req = GTAVI_ATK_REQ_NONE;
    if (m->atk_state == GTAVI_ATK_S_STARTING || m->atk_state == GTAVI_ATK_S_ACTIVE) {
      m->atk_outcome = GTAVI_ATK_R_LOST;
    }
    if (access == GTAVI_AC_TASK_GONE ||
        (access == GTAVI_AC_TASK_OBSERVE && gtavi_ac_task_settled(gtavi_atk_status(m), &m->atk_admit))) {
      gtavi_atk_end(m, m->atk_outcome, 0);
    } else if (m->atk_state != GTAVI_ATK_S_UNRESOLVED) {
      m->atk_state = GTAVI_ATK_S_UNRESOLVED;
      gtavi_atk_report(m, GTAVI_ATK_R_UNRESOLVED);
    }
    return;
  }
  if (m->atk_state == GTAVI_ATK_S_STARTING || m->atk_state == GTAVI_ATK_S_ACTIVE) {
    int32_t why = 0;
    if (stop_all) {
      why = GTAVI_ATK_R_STOPPED_BY;
    } else if (m->atk_req == GTAVI_ATK_REQ_STOP) {
      why = GTAVI_ATK_R_STOPPED;
    } else if (gtavi_player_ped_ptr(m) != m->atk_ped) {
      why = GTAVI_ATK_R_CHANGED;
    }
    m->atk_req = GTAVI_ATK_REQ_NONE;
    if (why) {
      if (!gtavi_atk_end(m, why, 1) && why == GTAVI_ATK_R_STOPPED) {
        m->atk_req = GTAVI_ATK_REQ_STOP;
      }
      return;
    }
    const int32_t st = gtavi_atk_status(m);
    (void)gtavi_ac_task_settled(st, &m->atk_admit);
    const int active = gtavi_ch_task_active(st);
    const int there = gtavi_np_still(m, m->atk_t, m->atk_t_ptr, m->atk_t_model);
    if (!there) {
      gtavi_atk_end(m, GTAVI_ATK_R_TARGET_GONE, 1);
      return;
    }
    if (gtavi_np_is_actor(m, m->atk_t)) {
      gtavi_atk_end(m, GTAVI_ATK_R_JOINED, 1);  // recruited since: never fight your own
      return;
    }
    if (gtavi_atk_target_down(m, m->atk_t)) {
      gtavi_atk_end(m, GTAVI_ATK_R_DOWN, active);  // a task still on is ended, scoped
      return;
    }
    if (m->atk_state == GTAVI_ATK_S_STARTING) {
      if (active) {
        m->atk_state = GTAVI_ATK_S_ACTIVE;
        m->atk_frames = GTAVI_ATK_MAX_FRAMES;
      } else if (--m->atk_frames == 0) {
        gtavi_atk_end(m, GTAVI_ATK_R_NOT_TAKEN, 0);
      }
      return;
    }
    if (!active) {
      gtavi_atk_end(m, GTAVI_ATK_R_ENDED, 0);
    } else if (--m->atk_frames == 0) {
      gtavi_atk_end(m, GTAVI_ATK_R_TIMED_OUT, 1);
    }
    return;
  }
  // STOPPING / UNRESOLVED: task 21 must read inactive on the attacker.
  if (gtavi_task_ped_gone(m, m->atk_h) || gtavi_ac_task_settled(gtavi_atk_status(m), &m->atk_admit)) {
    m->atk_state = GTAVI_ATK_S_IDLE;
    m->atk_frames = 0;
    gtavi_atk_report(m, m->atk_outcome);
    return;
  }
  if (m->atk_state == GTAVI_ATK_S_STOPPING && --m->atk_frames == 0) {
    m->atk_state = GTAVI_ATK_S_UNRESOLVED;
    gtavi_atk_report(m, GTAVI_ATK_R_UNRESOLVED);
  }
  if (m->atk_state == GTAVI_ATK_S_UNRESOLVED && (stop_all || m->tick_count % 30u == 0)) {
    const int scope = gtavi_guard_open(m, m->atk_slot);
    GTAVI_ECALL2(m, CANCEL_SCRIPT_TASK, m->atk_h, GTAVI_PLAIN, gtavi_atk_task(m), 1);
    m->atk_cancels++;
    gtavi_guard_close(m, scope);
  }
}

void gtavi_actor_attack_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->atk_req == GTAVI_ATK_REQ_START) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Starting";
    return;
  }
  const int32_t r = m->atk_result;
  if (r == GTAVI_ATK_R_NONE ||
      (r != GTAVI_ATK_R_PENDING && (r != GTAVI_ATK_R_UNRESOLVED || !m->atk_state) &&
       !gtavi_recent(m, m->atk_tick))) {
    return;
  }
  if (r == GTAVI_ATK_R_PENDING) {
    // ACTIVE only once the combat task has read active; the send alone is still PENDING.
    out->status = m->atk_state == GTAVI_ATK_S_ACTIVE ? GTAVI_STATUS_ACTIVE : GTAVI_STATUS_PENDING;
    out->text = m->atk_state == GTAVI_ATK_S_ACTIVE     ? "Attacking"
                : m->atk_state == GTAVI_ATK_S_STARTING ? "Starting"
                                                       : "Stopping";
    return;
  }
  static const gtavi_people_result k[] = {
      {GTAVI_ATK_R_DOWN, GTAVI_STATUS_DONE, "They are down"},
      {GTAVI_ATK_R_ENDED, GTAVI_STATUS_PARTIAL, "Stopped attacking"},
      {GTAVI_ATK_R_NOT_TAKEN, GTAVI_STATUS_FAILED, "They did not attack"},
      {GTAVI_ATK_R_TIMED_OUT, GTAVI_STATUS_FAILED, "Called off after a minute"},
      {GTAVI_ATK_R_REFUSED, GTAVI_STATUS_FAILED, "That person or actor changed"},
      {GTAVI_ATK_R_STOPPED, GTAVI_STATUS_CANCELLED, "Called off"},
      {GTAVI_ATK_R_TARGET_GONE, GTAVI_STATUS_CANCELLED, "The person is gone"},
      {GTAVI_ATK_R_LOST, GTAVI_STATUS_CANCELLED, "Your actor is gone"},
      {GTAVI_ATK_R_CHANGED, GTAVI_STATUS_CANCELLED, "Character changed"},
      {GTAVI_ATK_R_STOPPED_BY, GTAVI_STATUS_CANCELLED, "Stopped"},
      {GTAVI_ATK_R_UNRESOLVED, GTAVI_STATUS_FAILED, "They may still be attacking"},
      {GTAVI_ATK_R_JOINED, GTAVI_STATUS_CANCELLED, "Called off: they joined you"},
  };
  for (uint32_t i = 0; i < sizeof(k) / sizeof(k[0]); ++i) {
    if (k[i].r == r) {
      out->status = k[i].status;
      out->text = k[i].text;
      return;
    }
  }
}

// --- People > [actor] > Go There (people.h GTAVI_GO_*) ---------------------------------

static int gtavi_go_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, TASK_GO_TO_COORD_ANY_MEANS) && GTAVI_NAT(m, GET_SCRIPT_TASK_STATUS) &&
         GTAVI_NAT(m, CANCEL_SCRIPT_TASK) && GTAVI_NAT(m, REMOVE_PED_FROM_GROUP) &&
         GTAVI_NAT(m, TASK_STAND_STILL) && GTAVI_NAT(m, GET_ENTITY_COORDS) &&
         m->player_ped_global && gtavi_la_natives(m);
}

static void gtavi_go_report(gtavi_worker_mem* m, int32_t r) {
  m->go_result = r;
  m->go_tick = m->tick_count;
}

static const char* gtavi_go_actor_why(const gtavi_worker_mem* m, int slot) {
  const char* why = gtavi_task_actor_why(m, slot);
  if (why) {
    return why;
  }
  if (m->actors[slot].spawned && m->actors[slot].strolling) {
    return "Use Hold Position to stop them first";
  }
  if (m->actors[slot].boarding) {
    return "Wait for them to get in";
  }
  if (gtavi_ch_driving_slot(m, (uint32_t)slot)) {
    return "They are driving you";
  }
  if (gtavi_atk_busy(m, m->actors[slot].id)) {
    return "Call off their attack first";
  }
  return 0;
}

const char* gtavi_actor_go_there_unavailable(void* user, uint32_t actor_id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_go_natives(m)) {
    return "Not in this build";
  }
  gtavi_la_ask(m);
  if (m->go_state != GTAVI_GO_S_IDLE || m->go_req) {
    return "Someone is on the way";
  }
  const int slot = gtavi_ac_slot(m, actor_id);
  const char* why = gtavi_go_actor_why(m, slot);
  if (why) {
    return why;
  }
  if (m->la_kind < GTAVI_LA_SURFACE || !m->la_results || !m->la_pt_valid) {
    return "Look at a spot";
  }
  return 0;
}

int gtavi_actor_go_there(void* user, uint32_t actor_id, int32_t pace) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || gtavi_actor_go_there_unavailable(m, actor_id)) {
    return 0;
  }
  m->go_req_actor = actor_id;
  m->go_req_pt[0] = m->la_pt[0];
  m->go_req_pt[1] = m->la_pt[1];
  m->go_req_pt[2] = m->la_pt[2];
  m->go_req_speed = pace == GTAVI_GO_RUN ? 3.0f : 1.0f;
  m->go_req = GTAVI_GO_REQ_START;
  return 1;
}

const char* gtavi_actor_come_here_unavailable(void* user, uint32_t actor_id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_go_natives(m)) {
    return "Not in this build";
  }
  if (m->go_state != GTAVI_GO_S_IDLE || m->go_req) {
    return "Someone is on the way";
  }
  const char* why = gtavi_go_actor_why(m, gtavi_ac_slot(m, actor_id));
  if (why) {
    return why;
  }
  return m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]) ? "Only while you are on foot" : 0;
}

int gtavi_actor_come_here(void* user, uint32_t actor_id, int32_t pace) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || gtavi_actor_come_here_unavailable(m, actor_id)) {
    return 0;
  }
  m->go_req_actor = actor_id;
  m->go_req_speed = pace == GTAVI_GO_RUN ? 3.0f : 1.0f;
  m->go_req = GTAVI_GO_REQ_COME;  // the point is read at the start
  return 1;
}

int gtavi_actor_go_pace(void* user, uint32_t actor_id, int32_t pace) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const float speed = pace == GTAVI_GO_RUN ? 3.0f : 1.0f;
  if (!m || m->release_all || !actor_id || gtavi_actor_going(m) != actor_id ||
      m->go_req != GTAVI_GO_REQ_NONE || m->go_speed == speed) {
    return 0;
  }
  m->go_req_speed = speed;
  m->go_req = GTAVI_GO_REQ_PACE;
  return 1;
}

int32_t gtavi_actor_go_pace_now(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!gtavi_actor_going((void*)m)) {
    return -1;
  }
  const float speed = m->go_req == GTAVI_GO_REQ_PACE ? m->go_req_speed : m->go_speed;
  return speed > 2.0f ? GTAVI_GO_RUN : GTAVI_GO_WALK;
}

uint32_t gtavi_actor_going(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && (m->go_state == GTAVI_GO_S_STARTING || m->go_state == GTAVI_GO_S_WALKING))
             ? m->go_actor
             : 0u;
}

static int32_t gtavi_go_status(gtavi_worker_mem* m) {
  m->go_status = gtavi_ret_i32(
      GTAVI_ECALL2(m, GET_SCRIPT_TASK_STATUS, m->go_h, GTAVI_PLAIN, GTAVI_GO_TASK, 0));
  return m->go_status;
}

// Send the walk to go_pt at go_req_speed (a start, or a pace change on the same walk): it must read
// active again within GTAVI_GO_START_FRAMES. Refused, nothing changed.
static void gtavi_go_send(gtavi_worker_mem* m) {
  uint64_t* a = m->world_call.args;
  a[2] = vec_xy(m->go_pt[0], m->go_pt[1]);
  a[3] = vec_xy(m->go_pt[2], 0.0f);
  a[4] = f32_bits(m->go_req_speed);
  a[5] = 0;  // no vehicle: on foot
  a[6] = 0;
  a[7] = 0;
  a[8] = 0x104083u;  // the stock driving style (197 of 200 calls)
  a[9] = f32_bits(-1.0f);
  if (!gtavi_send(m, m->go_slot, GTAVI_N_TASK_GO_TO_COORD_ANY_MEANS, 10, GTAVI_PLAIN)) {
    gtavi_go_report(m, GTAVI_GO_R_REFUSED);
    return;
  }
  m->go_speed = m->go_req_speed;
  m->go_sends++;
  m->go_state = GTAVI_GO_S_STARTING;
  m->go_frames = GTAVI_GO_START_FRAMES;
  m->go_admit = GTAVI_GO_START_FRAMES;
  m->go_status = -1;
  gtavi_go_report(m, GTAVI_GO_R_PENDING);
}

static void gtavi_go_start(gtavi_worker_mem* m) {
  const int come = m->go_req == GTAVI_GO_REQ_COME;
  m->go_req = GTAVI_GO_REQ_NONE;
  m->go_come = (uint32_t)come;
  if (come) {  // Come Here: where you stand now, on foot
    uint64_t player[2], v[2];
    if (!gtavi_player_handle(m, player) || !gtavi_player_using(m, v) || v[0] || v[1] ||
        !gtavi_entity_xyz(m, player, m->go_req_pt)) {
      gtavi_go_report(m, GTAVI_GO_R_REFUSED);
      return;
    }
  }
  const int slot = gtavi_ac_slot(m, m->go_req_actor);
  float a3[3];
  const uint64_t pptr = gtavi_player_ped_ptr(m);
  if (!pptr || gtavi_go_actor_why(m, slot) || !gtavi_ac_fresh_order(m, (uint32_t)slot) ||
      !gtavi_may_send(m, slot) || !gtavi_entity_xyz(m, m->actors[slot].h, a3)) {
    gtavi_go_report(m, GTAVI_GO_R_REFUSED);
    return;
  }
  m->go_start_dist = gtavi_dist3(a3, m->go_req_pt);
  if (!(m->go_start_dist <= GTAVI_GO_FAR_M)) {
    gtavi_go_report(m, GTAVI_GO_R_REFUSED);
    return;
  }
  if (!gtavi_ac_commit_movement(m, (uint32_t)slot)) {
    gtavi_go_report(m, GTAVI_GO_R_REFUSED);
    return;
  }
  m->go_slot = slot;
  m->go_actor = m->actors[slot].id;
  m->go_h[0] = m->actors[slot].h[0];
  m->go_h[1] = m->actors[slot].h[1];
  for (int i = 0; i < 3; ++i) {
    m->go_pt[i] = m->go_req_pt[i];
  }
  m->go_dist = m->go_start_dist;
  m->go_ped = pptr;
  if (m->actors[slot].state != GTAVI_ACTOR_HOLDING) {
    GTAVI_SEND0(m, slot, REMOVE_PED_FROM_GROUP, GTAVI_PLAIN);  // as Hold: out of the group
  }
  m->actors[slot].state = GTAVI_ACTOR_HOLDING;
  m->actors[slot].p_stopped = 0;
  m->actors[slot].since_tick = m->tick_count;
  m->actors[slot].going = 1;
  m->actors[slot].strolling = 0;
  gtavi_go_send(m);
}

// The walk is over: the actor holds where it is (the ordinary hold), unless another order took it.
static void gtavi_go_hold(gtavi_worker_mem* m) {
  const int s = m->go_slot;
  if (m->actors[s].id == m->go_actor && m->actors[s].going &&
      m->actors[s].state == GTAVI_ACTOR_HOLDING &&
      gtavi_same_veh(m->actors[s].h, m->go_h)) {
    m->actors[s].going = 0;
    if (m->actors[s].p_stopped) {
      return;
    }
    if (m->actors[s].spawned && m->actors[s].p_follow_active) {
      m->actors[s].state = GTAVI_ACTOR_STOPPING;
      m->actors[s].since_tick = m->tick_count;
      return;  // Hold must wait for the previous Follow to end.
    }
    (void)gtavi_ac_stand(m, (uint32_t)s);
  }
}

GTAVI_SHARED GTAVI_OUTLINE void gtavi_go_end(gtavi_worker_mem* m, int32_t outcome, int cancel) {
  m->go_req = GTAVI_GO_REQ_NONE;
  if (cancel) {
    m->go_frames += !m->go_frames;  // refused with its time up: due again at the next frame
    const int scope = gtavi_guard_open(m, m->go_slot);
    GTAVI_ECALL2(m, CANCEL_SCRIPT_TASK, m->go_h, GTAVI_PLAIN, GTAVI_GO_TASK, 1);
    m->go_cancels++;
    m->go_outcome = outcome;
    m->go_state = GTAVI_GO_S_STOPPING;
    m->go_frames = GTAVI_GO_RELEASE_FRAMES;
    gtavi_go_report(m, GTAVI_GO_R_PENDING);
    gtavi_guard_close(m, scope);
    return;
  }
  if (outcome == GTAVI_GO_R_ARRIVED || outcome == GTAVI_GO_R_SHORT ||
      outcome == GTAVI_GO_R_NOT_TAKEN) {
    gtavi_go_hold(m);
  }
  m->go_state = GTAVI_GO_S_IDLE;
  m->go_frames = 0;
  gtavi_go_report(m, outcome);
}

GTAVI_SHARED gtavi_job_phase gtavi_go_job_state(const gtavi_worker_mem* m) {
  if (m->go_state != GTAVI_GO_S_IDLE) {
    return GTAVI_JOB_RUNNING;
  }
  return (m->go_req == GTAVI_GO_REQ_START || m->go_req == GTAVI_GO_REQ_COME) ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_go_job_stop(gtavi_worker_mem* m) {
  if (!m->release_all && gtavi_go_job_state(m) == GTAVI_JOB_WAITING) {
    m->go_req = GTAVI_GO_REQ_NONE;
    gtavi_go_report(m, GTAVI_GO_R_STOPPED_BY);
  }
}

GTAVI_SHARED void gtavi_worker_go(gtavi_worker_mem* m) {
  if (m->go_state == GTAVI_GO_S_IDLE) {
    if ((m->go_req == GTAVI_GO_REQ_START || m->go_req == GTAVI_GO_REQ_COME) && !m->release_all &&
        !gtavi_all_off_selects(m, GTAVI_RELEASE_STOP) && gtavi_go_natives(m)) {
      gtavi_go_start(m);
    } else {
      m->go_req = GTAVI_GO_REQ_NONE;
    }
    return;
  }
  if (!gtavi_go_natives(m)) {
    return;
  }
  const int stop_all = m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP);
  const int s = m->go_slot;
  const int access = gtavi_ac_task_access(m, (uint32_t)s, m->go_actor, m->go_h);
  if (access != GTAVI_AC_TASK_OWNED) {
    m->go_req = GTAVI_GO_REQ_NONE;
    m->go_outcome = stop_all ? GTAVI_GO_R_STOPPED_BY : GTAVI_GO_R_LOST;
    const int same = m->actors[s].id == m->go_actor && m->actors[s].state != GTAVI_ACTOR_FREE &&
                     gtavi_same_veh(m->actors[s].h, m->go_h);
    if (same && (m->actors[s].going || m->actors[s].state == GTAVI_ACTOR_STOPPING)) {
      m->actors[s].going = 0;
      m->actors[s].state = GTAVI_ACTOR_HOLDING;
      m->actors[s].p_stopped = 1;
    }
    if (access == GTAVI_AC_TASK_GONE ||
        (access == GTAVI_AC_TASK_OBSERVE && gtavi_ac_task_settled(gtavi_go_status(m), &m->go_admit))) {
      gtavi_go_end(m, m->go_outcome, 0);
    } else if (same && access == GTAVI_AC_TASK_WAIT && m->go_admit) {
      if (m->go_state != GTAVI_GO_S_DRAIN_START) {
        m->go_state = GTAVI_GO_S_DRAIN_START;
        m->actors[s].since_tick = m->tick_count;
      }
    } else if (m->go_state != GTAVI_GO_S_UNRESOLVED) {
      m->go_state = GTAVI_GO_S_UNRESOLVED;
      gtavi_go_report(m, GTAVI_GO_R_UNRESOLVED);
    }
    return;
  }
  if (m->go_state == GTAVI_GO_S_DRAIN_START) {
    const int32_t status = gtavi_go_status(m);
    if (gtavi_ac_task_settled(status, &m->go_admit)) {
      gtavi_go_end(m, m->go_outcome, 0);
    } else if (gtavi_ch_task_active(status)) {
      gtavi_go_end(m, m->go_outcome, 1);
    }
    return;
  }
  if (m->go_state == GTAVI_GO_S_STARTING || m->go_state == GTAVI_GO_S_WALKING) {
    const int32_t st = gtavi_go_status(m);
    (void)gtavi_ac_task_settled(st, &m->go_admit);
    const int active = gtavi_ch_task_active(st);
    int32_t why = 0;
    if (stop_all) {
      why = GTAVI_GO_R_STOPPED_BY;
    } else if (!m->actors[s].going) {
      why = GTAVI_GO_R_NEW_ORDER;
    } else if (gtavi_player_ped_ptr(m) != m->go_ped) {
      why = GTAVI_GO_R_CHANGED;
    }
    if (why) {
      m->actors[s].going = 0;
      if (m->go_admit) {
        m->go_state = GTAVI_GO_S_DRAIN_START;
        if (stop_all || m->actors[s].state == GTAVI_ACTOR_STOPPING) {
          m->actors[s].since_tick = m->tick_count;
        }
        m->go_outcome = why;
        return;
      }
      gtavi_go_end(
          m, why,
          active && !gtavi_task_ped_gone(
                        m, m->go_h));  // a task a new order already replaced needs no cancel
      return;
    }
    if (m->go_req == GTAVI_GO_REQ_PACE) {
      m->go_req = GTAVI_GO_REQ_NONE;
      gtavi_go_send(m);  // the same walk at the new pace (replaces the running task 81)
      return;
    }
    float a3[3];
    if (gtavi_entity_xyz(m, m->go_h, a3)) {
      m->go_dist = gtavi_dist3(a3, m->go_pt);
    }
    if (m->go_dist <= GTAVI_GO_ARRIVE_M) {
      if (!active) {
        gtavi_go_end(m, GTAVI_GO_R_ARRIVED, 0);
        return;
      }
      // There, but task 81 still reads active: the hold's stand-still should replace it; the
      // ordinary stopping check confirms that (and cancels, scoped, if it does not).
      gtavi_go_hold(m);
      m->go_outcome = GTAVI_GO_R_ARRIVED;
      m->go_state = GTAVI_GO_S_STOPPING;
      m->go_frames = GTAVI_GO_RELEASE_FRAMES;
      return;
    }
    if (m->go_state == GTAVI_GO_S_STARTING) {
      if (active) {
        m->go_state = GTAVI_GO_S_WALKING;
        m->go_frames = GTAVI_GO_MAX_FRAMES;
      } else if (--m->go_frames == 0) {
        gtavi_go_end(m, GTAVI_GO_R_NOT_TAKEN, 0);  // never active: nothing to cancel; they hold
      }
      return;
    }
    if (!active) {
      gtavi_go_end(m, GTAVI_GO_R_SHORT, 0);
    } else if (--m->go_frames == 0) {
      gtavi_go_end(m, GTAVI_GO_R_TIMED_OUT, 1);
    }
    return;
  }
  if (stop_all) {
    m->actors[s].going = 0;
    m->go_outcome = GTAVI_GO_R_STOPPED_BY;
  }
  if (gtavi_task_ped_gone(m, m->go_h) || !gtavi_ch_task_active(gtavi_go_status(m))) {
    if (m->go_outcome == GTAVI_GO_R_TIMED_OUT || m->go_outcome == GTAVI_GO_R_ARRIVED) {
      gtavi_go_hold(m);
    }
    m->go_state = GTAVI_GO_S_IDLE;
    m->go_frames = 0;
    gtavi_go_report(m, m->go_outcome);
    return;
  }
  if (m->go_state == GTAVI_GO_S_STOPPING && --m->go_frames == 0) {
    m->go_state = GTAVI_GO_S_UNRESOLVED;
    gtavi_go_report(m, GTAVI_GO_R_UNRESOLVED);
  }
  if (m->go_state == GTAVI_GO_S_UNRESOLVED && m->tick_count % 30u == 0) {
    const int scope = gtavi_guard_open(m, m->go_slot);
    GTAVI_ECALL2(m, CANCEL_SCRIPT_TASK, m->go_h, GTAVI_PLAIN, GTAVI_GO_TASK, 1);
    m->go_cancels++;
    gtavi_guard_close(m, scope);
  }
}

void gtavi_actor_go_there_op(void* user, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->go_req != GTAVI_GO_REQ_NONE) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Starting";
    return;
  }
  const int32_t r = m->go_result;
  if (r == GTAVI_GO_R_NONE ||
      (r != GTAVI_GO_R_PENDING && (r != GTAVI_GO_R_UNRESOLVED || !m->go_state) &&
       !gtavi_recent(m, m->go_tick))) {
    return;
  }
  if (r == GTAVI_GO_R_PENDING) {
    out->status = GTAVI_STATUS_PENDING;
    if (m->go_state == GTAVI_GO_S_WALKING) {
      out->text = "On the way";
      const float done = m->go_start_dist > 0.0f ? 1.0f - m->go_dist / m->go_start_dist : 0.0f;
      out->progress = done <= 0.0f ? 0 : done >= 1.0f ? 100 : (int32_t)(done * 100.0f);
    } else {
      out->text = m->go_state == GTAVI_GO_S_STARTING ? "Starting" : "Stopping";
    }
    return;
  }
  if (r == GTAVI_GO_R_ARRIVED || r == GTAVI_GO_R_SHORT) {
    if (m->actors[m->go_slot].id != m->go_actor) {
      return;
    }
    const int32_t blocked = gtavi_ac_order_block(m, (uint32_t)m->go_slot);
    if (blocked) {
      out->text = gtavi_actor_result_text(blocked, &out->status);
      return;
    }
    if (m->actors[m->go_slot].p_stopped ||
        m->actors[m->go_slot].state != GTAVI_ACTOR_HOLDING || m->actors[m->go_slot].strolling ||
        m->actors[m->go_slot].at_wheel) {
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Stopped";
      return;
    }
  }
  static const gtavi_people_result k[] = {
      {GTAVI_GO_R_ARRIVED, GTAVI_STATUS_DONE, "There; holding"},
      {GTAVI_GO_R_SHORT, GTAVI_STATUS_PARTIAL, "Stopped short; holding"},
      {GTAVI_GO_R_NOT_TAKEN, GTAVI_STATUS_FAILED, "They did not set off"},
      {GTAVI_GO_R_TIMED_OUT, GTAVI_STATUS_FAILED, "Did not get there in time"},
      {GTAVI_GO_R_REFUSED, GTAVI_STATUS_FAILED, "Too far, or they changed"},
      {GTAVI_GO_R_NEW_ORDER, GTAVI_STATUS_CANCELLED, "New order given"},
      {GTAVI_GO_R_LOST, GTAVI_STATUS_CANCELLED, "Your actor is gone"},
      {GTAVI_GO_R_CHANGED, GTAVI_STATUS_CANCELLED, "Character changed"},
      {GTAVI_GO_R_STOPPED_BY, GTAVI_STATUS_CANCELLED, "Stopped"},
      {GTAVI_GO_R_UNRESOLVED, GTAVI_STATUS_FAILED, "They may still be walking"},
  };
  for (uint32_t i = 0; i < sizeof(k) / sizeof(k[0]); ++i) {
    if (k[i].r == r) {
      out->status = k[i].status;
      out->text = r == GTAVI_GO_R_ARRIVED && m->go_come ? "Here; holding" : k[i].text;
      return;
    }
  }
}

// --- People > [actor] > Face Me (people.h GTAVI_FACE_*) --------------------------------

static int gtavi_face_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, TASK_TURN_PED_TO_FACE_ENTITY) && GTAVI_NAT(m, IS_PED_FACING_PED) &&
         GTAVI_NAT(m, GET_SCRIPT_TASK_STATUS) && GTAVI_NAT(m, CANCEL_SCRIPT_TASK) &&
         m->entity_resolver;
}

static void gtavi_face_report(gtavi_worker_mem* m, int32_t r) {
  m->face_result = r;
  m->face_tick = m->tick_count ? m->tick_count : 1u;
}

static const char* gtavi_face_actor_why(const gtavi_worker_mem* m, int slot) {
  const char* why = gtavi_task_actor_why(m, slot);
  if (why) {
    return why;
  }
  if (m->actors[slot].boarding) {
    return "Wait for them to get in";
  }
  const uint32_t id = m->actors[slot].id;
  if (gtavi_ch_driving_slot(m, (uint32_t)slot) || gtavi_atk_busy(m, id) ||
      (m->go_state != GTAVI_GO_S_IDLE && m->go_actor == id)) {
    return "They are busy: call that off first";
  }
  return 0;
}

const char* gtavi_actor_face_me_unavailable(void* user, uint32_t actor_id) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_face_natives(m)) {
    return "Not in this build";
  }
  if (m->face_state != GTAVI_FACE_S_IDLE || m->face_req) {
    return "Someone is turning";
  }
  return gtavi_face_actor_why(m, gtavi_ac_slot(m, actor_id));
}

int gtavi_actor_face_me(void* user, uint32_t actor_id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || gtavi_actor_face_me_unavailable(m, actor_id)) {
    return 0;
  }
  m->face_req_actor = actor_id;
  m->face_req = GTAVI_FACE_REQ_START;
  return 1;
}

static int32_t gtavi_face_status(gtavi_worker_mem* m) {
  m->face_status = gtavi_ret_i32(
      GTAVI_ECALL2(m, GET_SCRIPT_TASK_STATUS, m->face_h, GTAVI_PLAIN, GTAVI_FACE_TASK, 0));
  return m->face_status;
}

// Actor first, player second: does the actor face you (stock role-to-player order).
static int gtavi_face_reads_facing(gtavi_worker_mem* m, const uint64_t player[2]) {
  uint64_t* a = m->world_call.args;
  a[0] = m->face_h[0];
  a[1] = m->face_h[1];
  a[2] = player[0];
  a[3] = player[1];
  a[4] = f32_bits(GTAVI_FACE_ANGLE);
  gtavi_world_call(m, GTAVI_NAT(m, IS_PED_FACING_PED), 5);
  return gtavi_ret_bool(m->world_call.ret[0]);
}

GTAVI_SHARED void gtavi_face_end(gtavi_worker_mem* m, int32_t outcome, int cancel) {
  if (cancel && !gtavi_task_ped_gone(m, m->face_h)) {
    m->face_frames += !m->face_frames;  // refused with its time up: due again at the next frame
    const int scope = gtavi_guard_open(m, m->face_slot);
    if (m->face_admit && gtavi_ch_task_active(gtavi_face_status(m))) {
      m->face_admit = 0;
    }
    GTAVI_ECALL2(m, CANCEL_SCRIPT_TASK, m->face_h, GTAVI_PLAIN, GTAVI_FACE_TASK, 1);
    m->face_cancels++;
    m->face_outcome = outcome;
    m->face_state = GTAVI_FACE_S_STOPPING;
    m->face_frames = GTAVI_FACE_RELEASE_FRAMES;
    gtavi_face_report(m, GTAVI_FACE_R_PENDING);
    gtavi_guard_close(m, scope);
    return;
  }
  m->face_state = GTAVI_FACE_S_IDLE;
  m->face_frames = 0;
  gtavi_face_report(m, outcome);
}

static void gtavi_face_start(gtavi_worker_mem* m) {
  m->face_req = GTAVI_FACE_REQ_NONE;
  const int slot = gtavi_ac_slot(m, m->face_req_actor);
  uint64_t player[2];
  const uint64_t pptr = gtavi_player_ped_ptr(m);
  if (!pptr || gtavi_face_actor_why(m, slot) || !gtavi_player_handle(m, player) ||
      !gtavi_ac_continuing(m, (uint32_t)slot)) {
    gtavi_face_report(m, GTAVI_FACE_R_REFUSED);
    return;
  }
  m->face_slot = slot;
  m->face_actor = m->actors[slot].id;
  m->face_h[0] = m->actors[slot].h[0];
  m->face_h[1] = m->actors[slot].h[1];
  m->face_ped = pptr;
  if (gtavi_face_reads_facing(m, player)) {
    gtavi_face_report(m, GTAVI_FACE_R_ALREADY);  // nothing sent
    return;
  }
  uint64_t* a = m->world_call.args;
  a[2] = player[0];
  a[3] = player[1];
  a[4] = GTAVI_FACE_MS;  // read as an int (ms); a stock literal
  a[5] = f32_bits(-1.0f);
  a[6] = f32_bits(-1.0f);
  a[7] = f32_bits(-1.0f);
  if (!gtavi_send(m, slot, GTAVI_N_TASK_TURN_PED_TO_FACE_ENTITY, 8, GTAVI_PLAIN)) {
    gtavi_face_report(m, GTAVI_FACE_R_REFUSED);
    return;
  }
  m->face_sends++;
  m->face_state = GTAVI_FACE_S_TURNING;
  m->face_frames = GTAVI_FACE_MAX_FRAMES;
  m->face_status = -1;
  m->face_admit = GTAVI_FACE_START_FRAMES;
  gtavi_face_report(m, GTAVI_FACE_R_PENDING);
}

GTAVI_SHARED gtavi_job_phase gtavi_face_job_state(const gtavi_worker_mem* m) {
  if (m->face_state != GTAVI_FACE_S_IDLE) {
    return GTAVI_JOB_RUNNING;
  }
  return m->face_req == GTAVI_FACE_REQ_START ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_face_job_stop(gtavi_worker_mem* m) {
  if (!m->release_all && gtavi_face_job_state(m) == GTAVI_JOB_WAITING) {
    m->face_req = GTAVI_FACE_REQ_NONE;
    gtavi_face_report(m, GTAVI_FACE_R_STOPPED_BY);
  }
}

GTAVI_SHARED void gtavi_worker_face(gtavi_worker_mem* m) {
  const int stop_all = m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP);
  if (m->face_state == GTAVI_FACE_S_IDLE) {
    if (m->face_req == GTAVI_FACE_REQ_START && !stop_all && gtavi_face_natives(m)) {
      gtavi_face_start(m);
    } else {
      m->face_req = GTAVI_FACE_REQ_NONE;
    }
    return;
  }
  if (!gtavi_face_natives(m)) {
    return;
  }
  const int access = gtavi_ac_task_access(m, (uint32_t)m->face_slot, m->face_actor, m->face_h);
  if (access != GTAVI_AC_TASK_OWNED) {
    if (m->face_state == GTAVI_FACE_S_TURNING) {
      m->face_outcome = GTAVI_FACE_R_LOST;
    }
    if (access == GTAVI_AC_TASK_GONE ||
        (access == GTAVI_AC_TASK_OBSERVE && gtavi_ac_task_settled(gtavi_face_status(m), &m->face_admit))) {
      gtavi_face_end(m, m->face_outcome, 0);
    } else if (m->face_state != GTAVI_FACE_S_UNRESOLVED) {
      m->face_state = GTAVI_FACE_S_UNRESOLVED;
      gtavi_face_report(m, GTAVI_FACE_R_UNRESOLVED);
    }
    return;
  }
  if (m->face_state == GTAVI_FACE_S_TURNING) {
    if (stop_all || gtavi_player_ped_ptr(m) != m->face_ped) {
      gtavi_face_end(m, stop_all ? GTAVI_FACE_R_STOPPED_BY : GTAVI_FACE_R_CHANGED, 1);
      return;
    }
    uint64_t player[2];
    const int active = gtavi_ch_task_active(gtavi_face_status(m));
    (void)gtavi_ac_task_settled(m->face_status, &m->face_admit);
    if (gtavi_player_handle(m, player) && gtavi_face_reads_facing(m, player)) {
      gtavi_face_end(m, GTAVI_FACE_R_FACING, active);  // a turn still on is ended, scoped
      return;
    }
    if (!active && m->face_frames + GTAVI_FACE_START_FRAMES <= GTAVI_FACE_MAX_FRAMES) {
      gtavi_face_end(m, GTAVI_FACE_R_NOT_TURNED, 0);  // ended (or never began) without facing
    } else if (--m->face_frames == 0) {
      gtavi_face_end(m, GTAVI_FACE_R_TIMED_OUT, 1);
    }
    return;
  }
  // STOPPING / UNRESOLVED: task 188 must read inactive on the actor.
  if (gtavi_task_ped_gone(m, m->face_h) ||
      gtavi_ac_task_settled(gtavi_face_status(m), &m->face_admit)) {
    m->face_state = GTAVI_FACE_S_IDLE;
    m->face_frames = 0;
    gtavi_face_report(m, m->face_outcome);
    return;
  }
  if (m->face_state == GTAVI_FACE_S_STOPPING && --m->face_frames == 0) {
    m->face_state = GTAVI_FACE_S_UNRESOLVED;
    gtavi_face_report(m, GTAVI_FACE_R_UNRESOLVED);
  }
  if (m->face_state == GTAVI_FACE_S_UNRESOLVED && (stop_all || m->tick_count % 30u == 0)) {
    const int scope = gtavi_guard_open(m, m->face_slot);
    GTAVI_ECALL2(m, CANCEL_SCRIPT_TASK, m->face_h, GTAVI_PLAIN, GTAVI_FACE_TASK, 1);
    m->face_cancels++;
    gtavi_guard_close(m, scope);
  }
}

void gtavi_actor_face_me_op(void* user, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->face_req) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Turning";
    return;
  }
  const int32_t r = m->face_result;
  if (r == GTAVI_FACE_R_NONE ||
      (r != GTAVI_FACE_R_PENDING && (r != GTAVI_FACE_R_UNRESOLVED || !m->face_state) &&
       !gtavi_recent(m, m->face_tick))) {
    return;
  }
  if (r == GTAVI_FACE_R_PENDING) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = m->face_state == GTAVI_FACE_S_TURNING ? "Turning" : "Stopping";
    return;
  }
  static const gtavi_people_result k[] = {
      {GTAVI_FACE_R_FACING, GTAVI_STATUS_DONE, "Facing you"},
      {GTAVI_FACE_R_ALREADY, GTAVI_STATUS_DONE, "Already facing you"},
      {GTAVI_FACE_R_NOT_TURNED, GTAVI_STATUS_FAILED, "They did not turn"},
      {GTAVI_FACE_R_TIMED_OUT, GTAVI_STATUS_FAILED, "They did not turn in time"},
      {GTAVI_FACE_R_REFUSED, GTAVI_STATUS_FAILED, "They changed or are busy"},
      {GTAVI_FACE_R_LOST, GTAVI_STATUS_CANCELLED, "Your actor is gone"},
      {GTAVI_FACE_R_CHANGED, GTAVI_STATUS_CANCELLED, "Character changed"},
      {GTAVI_FACE_R_STOPPED_BY, GTAVI_STATUS_CANCELLED, "Stopped"},
      {GTAVI_FACE_R_UNRESOLVED, GTAVI_STATUS_FAILED, "They may still be turning"},
  };
  for (uint32_t i = 0; i < sizeof(k) / sizeof(k[0]); ++i) {
    if (k[i].r == r) {
      out->status = k[i].status;
      out->text = k[i].text;
      return;
    }
  }
}
