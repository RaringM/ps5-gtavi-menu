// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// What features share to reach the game, defined by the files of game/. Of the core it needs the
// header that defines the worker's memory and the linkage words.
#ifndef GTAVI_GAME_H
#define GTAVI_GAME_H

#include "menu/core/blob_linkage.h"
#include "menu/core/worker_core.h"
#include "menu/game/game_calls.h"

// --- Typed native calls (game_natives.c). A native is one of the game's own script functions;
// feature code names it by its worker_natives.def id. Arguments and results are 64-bit cells: an
// entity's handle takes two, and up to four more follow. The helper packs the cells and returns the
// first return cell (the second is world_call.ret[1]). An unbound native (address 0) is never
// called: the helper returns 0. Natives run only inside the worker tick, on the hooked game thread.
//
// The game remembers some settings under the script that made them and takes them back only from
// that script. Those natives are called PINNED: while the call runs, the game sees one chosen story
// script, the "home", as the caller. The others are called PLAIN. Without a home script a pinned
// call goes out plain, so ask gtavi_home_ready before a setting that must be taken back.
enum { GTAVI_PLAIN = 0, GTAVI_PINNED = 1 };

// Native `id` with the arguments already in world_call.args.
GTAVI_SHARED uint64_t gtavi_invoke(gtavi_worker_mem* m, int id, uint64_t argc, int pin);
// Native `id` on entity e (cells 0-1) plus n further cells a..d.
GTAVI_SHARED uint64_t gtavi_ecall(gtavi_worker_mem* m, int id, const uint64_t e[2], int pin, int n,
                                  uint64_t a, uint64_t b, uint64_t c, uint64_t d);
// Native `id` with up to two scalar cells (no entity).
GTAVI_SHARED uint64_t gtavi_call2(gtavi_worker_mem* m, int id, int pin, int n, uint64_t a,
                                  uint64_t b);

// Whether the person in actor slot s may be sent anything in this update: only when they read as
// somebody other than the player, by address and by handle (gtavi_ped_is_other). A failed reading
// counts as no. The first answer holds for the rest of the update, so an order goes out whole or
// not at all. Ask before the first of several calls that belong together, and before changing state
// for a call.
GTAVI_SHARED int gtavi_may_send(gtavi_worker_mem* m, int s);
// Forgets those answers: at the end of an update and after a change of player.
GTAVI_SHARED void gtavi_send_ask_again(gtavi_worker_mem* m);
// Sends one order or change to the person in slot s, if they may be sent anything: 0 = they may
// not. 1 does not prove that the native ran: gtavi_invoke skips an unbound one, and every one after
// the operation under way was refused. The handle (cells 0-1) is filled in here, the other cells by
// the caller. GTAVI_SEND_OWN is a row for the player's own character: nobody is asked about, and
// the caller fills in cells 0-1 too. Any other s below 0 is somebody who left.
#define GTAVI_SEND_OWN (-2)
GTAVI_SHARED int gtavi_send(gtavi_worker_mem* m, int s, int id, uint64_t argc, int pin);
GTAVI_SHARED int gtavi_send_two(gtavi_worker_mem* m, int s, int id, int pin, uint64_t a,
                                uint64_t b);
#define GTAVI_SEND0(m, s, id, pin) gtavi_send((m), (int)(s), GTAVI_N_##id, 2, (pin))
#define GTAVI_SEND1(m, s, id, pin, a) \
  ((m)->world_call.args[2] = (a), gtavi_send((m), (int)(s), GTAVI_N_##id, 3, (pin)))
#define GTAVI_SEND2(m, s, id, pin, a, b) \
  gtavi_send_two((m), (int)(s), GTAVI_N_##id, (pin), (a), (b))

// Fills the unused arguments in one place: each call site would otherwise carry them.
static inline GTAVI_OUTLINE uint64_t gtavi_ecall_zero(gtavi_worker_mem* m, int id,
                                                      const uint64_t e[2], int pin) {
  return gtavi_ecall(m, id, e, pin, 0, 0, 0, 0, 0);
}

static inline GTAVI_OUTLINE uint64_t gtavi_ecall_one(gtavi_worker_mem* m, int id,
                                                     const uint64_t e[2], int pin, uint64_t a) {
  return gtavi_ecall(m, id, e, pin, 1, a, 0, 0, 0);
}

static inline GTAVI_OUTLINE uint64_t gtavi_ecall_two(gtavi_worker_mem* m, int id,
                                                     const uint64_t e[2], int pin, uint64_t a,
                                                     uint64_t b) {
  return gtavi_ecall(m, id, e, pin, 2, a, b, 0, 0);
}

#define GTAVI_ECALL0(m, id, e, pin) gtavi_ecall_zero((m), GTAVI_N_##id, (e), (pin))
#define GTAVI_ECALL1(m, id, e, pin, a) gtavi_ecall_one((m), GTAVI_N_##id, (e), (pin), (a))
#define GTAVI_ECALL2(m, id, e, pin, a, b) gtavi_ecall_two((m), GTAVI_N_##id, (e), (pin), (a), (b))
#define GTAVI_ECALL3(m, id, e, pin, a, b, c) \
  gtavi_ecall((m), GTAVI_N_##id, (e), (pin), 3, (a), (b), (c), 0)
#define GTAVI_ECALL4(m, id, e, pin, a, b, c, d) \
  gtavi_ecall((m), GTAVI_N_##id, (e), (pin), 4, (a), (b), (c), (d))

// The handle the last call returned. Take it before the next call overwrites it.
static inline void gtavi_ret_handle(const gtavi_worker_mem* m, uint64_t out[2]) {
  out[0] = m->world_call.ret[0];
  out[1] = m->world_call.ret[1];
}

// The current vehicle of a known ped, with includeLast set to 0.
static inline GTAVI_OUTLINE void gtavi_ped_vehicle(gtavi_worker_mem* m, const uint64_t ped[2],
                                                   uint64_t vehicle[2]) {
  (void)GTAVI_ECALL1(m, GET_VEHICLE_PED_IS_USING, ped, GTAVI_PLAIN, 0);
  gtavi_ret_handle(m, vehicle);
}

// What moves with a ped: its vehicle, or the ped itself on foot.
static inline void gtavi_ped_mover(gtavi_worker_mem* m, const uint64_t ped[2], uint64_t mover[2]) {
  gtavi_ped_vehicle(m, ped, mover);
  if (!mover[0] && !mover[1]) {
    mover[0] = ped[0];
    mover[1] = ped[1];
  }
}

// Who sits in the driver's seat (seat -1); both words 0 for an empty one.
static inline GTAVI_OUTLINE void gtavi_vehicle_driver(gtavi_worker_mem* m,
                                                      const uint64_t vehicle[2],
                                                      uint64_t driver[2]) {
  (void)GTAVI_ECALL1(m, GET_PED_IN_VEHICLE_SEAT, vehicle, GTAVI_PLAIN, 0xffffffffu);
  gtavi_ret_handle(m, driver);
}

// The group a ped leads or follows in; both words 0 for none.
static inline GTAVI_OUTLINE void gtavi_ped_group(gtavi_worker_mem* m, const uint64_t ped[2],
                                                 uint64_t group[2]) {
  (void)GTAVI_ECALL0(m, GET_PED_GROUP_INDEX, ped, GTAVI_PINNED);
  gtavi_ret_handle(m, group);
}

#define GTAVI_CALL0(m, id, pin) gtavi_call2((m), GTAVI_N_##id, (pin), 0, 0, 0)
#define GTAVI_CALL1(m, id, pin, a) gtavi_call2((m), GTAVI_N_##id, (pin), 1, (a), 0)
#define GTAVI_CALL2(m, id, pin, a, b) gtavi_call2((m), GTAVI_N_##id, (pin), 2, (a), (b))

// Takes and releases the mutex that every native wrapper of the game takes. Hold it around a read
// of what the wrappers guard, or around a call that the game makes under it. Unbound, neither does
// anything.
GTAVI_SHARED void gtavi_native_lock(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_native_unlock(gtavi_worker_mem* m);

// Return-cell readers: a native BOOL is its low byte; an int is the low 32 bits; a vector is three
// floats, x and y in the halves of the first cell and z in the second.
GTAVI_SHARED int gtavi_ret_bool(uint64_t r);
GTAVI_SHARED int32_t gtavi_ret_i32(uint64_t r);
GTAVI_SHARED void gtavi_ret_vec3(const gtavi_worker_mem* m, float out[3]);

// --- The player, entities, pools, the inventory's plain reads, the script's roots and threads,
// guarded raw reads and text. ---
//
// The button that does here what `button` (L2, R2, L3 or R3) does in the standard layout. In the
// left-handed layout that is the one on the other side.
GTAVI_SHARED uint32_t gtavi_pad_side(const gtavi_worker_mem* m, uint32_t button);
// The local player's 16-byte handle via GET_PLAYER_PED(0) into h[0..1]. 0 if unavailable.
GTAVI_SHARED int gtavi_player_handle(gtavi_worker_mem* m, uint64_t h[2]);
// Is `ptr` still the person behind h, and somebody other than the player? SAME: yes. WAIT: they are
// being played, or a reading failed. LOST: the handle now names another address.
enum { GTAVI_PED_WAIT, GTAVI_PED_SAME, GTAVI_PED_LOST };
GTAVI_SHARED int gtavi_ped_state(gtavi_worker_mem* m, const uint64_t h[2], uint64_t ptr);
GTAVI_SHARED int gtavi_ped_is_other(gtavi_worker_mem* m, const uint64_t h[2], uint64_t ptr);
// The player's CPed pointer from the game global, 0 when unreadable (read only).
GTAVI_SHARED uint64_t gtavi_player_ped_ptr(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_player_using(gtavi_worker_mem* m, uint64_t v[2]);
GTAVI_SHARED int gtavi_player_in_mission_inventory(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ped_on_foot(gtavi_worker_mem* m, const uint64_t h[2]);
// The entity behind a handle (NULL = none), and the same as an address. gtavi_entity_comp returns
// what the lookup `fn` gives for the entity's id when the entity is of `type` (0 = none). The
// caller has checked that the resolver and the lookup are bound.
GTAVI_SHARED const uint8_t* gtavi_entity_ptr(gtavi_worker_mem* m, const uint64_t h[2]);
static inline uint64_t gtavi_entity_addr(gtavi_worker_mem* m, const uint64_t h[2]) {
  return (uint64_t)(uintptr_t)gtavi_entity_ptr(m, h);
}
GTAVI_SHARED uint64_t gtavi_entity_comp(gtavi_worker_mem* m, const uint64_t h[2], uint8_t type,
                                        uint64_t fn);
// 1 when the ped behind h has the component that the lookup fn returns. A 0 is counted.
GTAVI_SHARED int gtavi_ped_comp_present(gtavi_worker_mem* m, const uint64_t h[2], uint64_t fn);
GTAVI_SHARED int gtavi_game_ready(const gtavi_worker_mem* m);
// Whether two handles are equal; any entity, not only vehicles.
GTAVI_SHARED int gtavi_same_veh(const uint64_t a[2], const uint64_t b[2]);
// DOES_ENTITY_EXIST (plain) on handle e; 0 when unbound.
GTAVI_SHARED int gtavi_entity_exists(gtavi_worker_mem* m, const uint64_t e[2]);
// An entity's position by GET_ENTITY_COORDS. 0 when a component is NaN or all three are zero (the
// native's answer for a handle it refuses); xyz is written either way.
GTAVI_SHARED int gtavi_entity_xyz(gtavi_worker_mem* m, const uint64_t h[2], float xyz[3]);
GTAVI_SHARED int gtavi_mv_cam_dir(gtavi_worker_mem* m, float d[3]);  // unit look direction
// A pool of vehicles or peds; both have this layout. It is read only when the layout in memory is
// the one found in the game's code.
typedef struct {
  const uint8_t* entries;
  const uint32_t* flags;
  uint32_t cap;
  uint32_t live;
  uint32_t stride;
  uint32_t mask;
} gtavi_veh_pool;
GTAVI_SHARED int gtavi_pool_get_at(uint64_t ptr_addr, gtavi_veh_pool* out);
GTAVI_SHARED int gtavi_veh_pool_get(const gtavi_worker_mem* m, gtavi_veh_pool* out);
GTAVI_SHARED int gtavi_veh_pool_occupied(const gtavi_veh_pool* pool, uint32_t i);
GTAVI_SHARED const uint8_t* gtavi_veh_pool_entity(const gtavi_veh_pool* pool, uint32_t i);
GTAVI_SHARED uint64_t gtavi_entity_model_raw(const uint8_t* ent);
GTAVI_SHARED int32_t gtavi_entity_pop_field(const uint8_t* ent);  // the population type
GTAVI_SHARED int32_t gtavi_entity_script_ext(const gtavi_worker_mem* m, const uint8_t* ent);
// SET_ENTITY_AS_MISSION_ENTITY takes over an entity of this type
GTAVI_SHARED int gtavi_pop_claimable(int32_t field);
// Inventory item reads (plain). Every out pointer is worker memory, zeroed before the call: the
// natives write only the fields of a found item.
// ROOT_GUID(inv, idx, &out): 1 when the root exists.
GTAVI_SHARED int gtavi_inv_root_guid(gtavi_worker_mem* m, uint32_t inv, uint32_t idx,
                                     uint32_t out[4]);
// GET_ITEM(inv, &guid, &m->inv_info, 0): 1 when the item exists.
GTAVI_SHARED int gtavi_inv_get_item(gtavi_worker_mem* m, uint32_t inv, const uint32_t guid[4]);
// CHILDREN_IN_SLOT_COUNT(inv, &guid, slot).
GTAVI_SHARED uint32_t gtavi_inv_children(gtavi_worker_mem* m, uint32_t inv, const uint32_t guid[4],
                                         uint32_t slot);
// ITEM_IN_SLOT(inv, &guid, slot, index, &m->inv_info): 1 when that child exists.
GTAVI_SHARED int gtavi_inv_item_in_slot(gtavi_worker_mem* m, uint32_t inv, const uint32_t guid[4],
                                        uint32_t slot, uint32_t index);
// GUID_FROM_ITEMID(inv, 0, key, 0, &out): a null parent searches the default pathset, then the
// tree.
GTAVI_SHARED int gtavi_inv_guid_from_key(gtavi_worker_mem* m, uint32_t inv, uint32_t key,
                                         uint32_t out[4]);
// ITEM_COUNT(inv, key, flag): the 64-bit sum of the matching records' quantities.
GTAVI_SHARED uint64_t gtavi_inv_count(gtavi_worker_mem* m, uint32_t inv, uint32_t key,
                                      uint32_t flag);
GTAVI_SHARED void gtavi_guid_copy(uint32_t dst[4], const uint32_t* src);
// 1 when ped h holds the weapon `spec`, asked as the game's own scripts ask it.
GTAVI_SHARED int gtavi_has_spec(gtavi_worker_mem* m, const uint64_t h[2], uint32_t spec);
// The inventory registry read raw (the table of the resolver 0x1c681d0): the object for id, or 0.
GTAVI_SHARED uint64_t gtavi_q1c_registry(gtavi_worker_mem* m, uint32_t id);
// The home script, its threads and VM types, and calls through the world scratch.
GTAVI_SHARED int gtavi_home_in_use(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_home_finish_release(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_thread_alive(uint64_t t);
GTAVI_SHARED uint32_t gtavi_thread_id(uint64_t t);
GTAVI_SHARED int gtavi_pin_home(gtavi_worker_mem* m, uint64_t current);
GTAVI_SHARED int gtavi_home_ready(gtavi_worker_mem* m);
GTAVI_SHARED uint64_t* gtavi_script_holder(const gtavi_worker_mem* m);
GTAVI_SHARED uint32_t gtavi_vm_type_token(gtavi_worker_mem* m, uint32_t index, uint32_t* fail);
GTAVI_SHARED void gtavi_world_call(gtavi_worker_mem* m, uint64_t fn, uint64_t argc);
GTAVI_SHARED void gtavi_world_call_pinned(gtavi_worker_mem* m, uint64_t fn, uint64_t argc);
GTAVI_SHARED int gtavi_model_query(gtavi_worker_mem* m, uint64_t fn, uint64_t model);
// What gtavi_gc_where returns: whether a root can be used from this tick.
enum { GTAVI_GC_UNUSABLE = -1, GTAVI_GC_ELSEWHERE = 0, GTAVI_GC_HERE = 1 };
GTAVI_SHARED int gtavi_gc_room(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_gc_where(gtavi_worker_mem* m, uint32_t root);
GTAVI_SHARED uint32_t gtavi_gc_pin(gtavi_worker_mem* m, uint64_t obj);
GTAVI_SHARED uint64_t gtavi_gc_get(gtavi_worker_mem* m, uint32_t root);
GTAVI_SHARED void gtavi_gc_release(gtavi_worker_mem* m, uint32_t* root);
// Guarded raw reads.
GTAVI_SHARED int gtavi_rd_range(uint64_t p, uint64_t size);  // [p, p+size) in the user range
GTAVI_SHARED int gtavi_rd_ptr(uint64_t p, uint64_t size);    // and 8-aligned
GTAVI_SHARED uint64_t gtavi_rd64(uint64_t p);
GTAVI_SHARED uint32_t gtavi_rd32(uint64_t p);
GTAVI_SHARED uint32_t gtavi_rd16(uint64_t p);
GTAVI_SHARED uint32_t gtavi_rd8(uint64_t p);
// A load that checks the address first (range, natural alignment): 0 and *v untouched when refused.
GTAVI_SHARED int gtavi_rd8_at(uint64_t p, uint32_t* v);
GTAVI_SHARED int gtavi_rd16_at(uint64_t p, uint32_t* v);
GTAVI_SHARED int gtavi_rd32_at(uint64_t p, uint32_t* v);
GTAVI_SHARED int gtavi_rd64_at(uint64_t p, uint64_t* v);
// The once-a-tick part of the runtime names.
GTAVI_SHARED void gtavi_worker_text_tick(gtavi_worker_mem* m);
// The text label of a road number from GET_STREET_NAME_AT_COORD; 0 when the game names none, or
// without a player.
GTAVI_SHARED uint32_t gtavi_street_label(const gtavi_worker_mem* m, uint32_t road);

#endif
