// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Vehicle page and its subpages: Status, Handling, Doors & Locks, Wheels, Controls, Looking At.

#include "menu/features/vehicle/vehicle_pages.h"
#include "menu/core/worker_access.h"
#include "menu/features/menu_pages.h"
#include "menu/features/mod_shop/mod_shop_pages.h"
#include "menu/features/spawning/spawning_pages.h"
#include "menu/features/vehicle/vehicle.h"
#include "menu/features/vehicle/vehicle_pages_towing.h"
#include "menu/ui/menu_catalog.h"
#include "menu/ui/menu_format.h"

int32_t gtavi_menu_ghost_vehicle;
static const char* ghost_vehicle_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_ghost_text(user, GTAVI_GHOST_VEHICLE);
}
// Vehicle Weapons (vehicle_weapons.c): the toggle and the weapon.
int32_t gtavi_menu_vehicle_weapons;  // the row (the worker zeroes it at retirement)
static int32_t g_vw_preset = GTAVI_VW_PRESET_DEFAULT;
static const char* const k_vw_presets[GTAVI_VW_PRESETS] = {"Rifle Rounds", "Shotgun Shells",
                                                           "Sniper Rounds", "Rockets"};
static const char* vw_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_vw_text(user);
}
static int32_t g_hdl_power;   // Vehicle > Handling > Engine Power step (tentative)
static int32_t g_hdl_gears;   // Vehicle > Handling > Gear Limit step (tentative)
static int32_t g_engine;      // proposed engine state: 0 on, 1 off
static int32_t g_dirt;        // proposed dirt level, % (Cross applies)
static int32_t g_horn_boost;  // Vehicle > Horn Boost (never persisted: inert on load)
static const char* speed_lock_reason(void* user) {
  switch (gtavi_veh_speed_lock(user)) {
    case GTAVI_SPEED_RETRY:
      return "Speed unconfirmed. Retry Turn Off All.";
    case GTAVI_SPEED_UNCERTAIN:
      return "Original speed not confirmed. No further changes.";
    case GTAVI_SPEED_RESTORING:
      return "Stock requested. Original speed not confirmed.";
    default:
      return 0;
  }
}
static const char* need_vehicle_reading(void* user) {
  const char* why = gtavi_need_vehicle(user);
  return why ? why : (gtavi_menu_readings.veh_valid ? 0 : "No reading yet");
}
// Horn Boost: switching it on says how to use it, once, as a toast, so that it is also seen when it
// was switched on from the Quick Wheel. While it is on, the description says what is still needed
// (a car, the driver's seat).
static void horn_boost_change(int row, int32_t value, void* user) {
  gtavi_feature_horn_boost(row, value, user);
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (value && m) {
    gtavi_menu_core_toast(gtavi_core_of(m), GTAVI_TOAST_INFO,
                          "Horn Boost on: press the horn while driving");
  }
}
static const char* horn_boost_describe(const gtavi_menu_item* it, void* user) {
  if (!it->value || !*it->value) {
    return 0;
  }
  return gtavi_need_vehicle(user) ? "On. Get in a vehicle as the driver and press the horn."
                                  : "On. Press the horn for one push forward.";
}

// Vehicle batch 1. Bound values: navigation is
// the single writer; Spawn Options' are restored by the worker before the first menu step.
int32_t gtavi_menu_vehicle_gravity;  // Vehicles > Zero Gravity
int32_t gtavi_menu_vehicle_speed;    // step index: Stock, +10 % .. +100 %
static const char* const k_top_speed[GTAVI_TOP_SPEED_STEPS] = {
    "Stock", "+10%", "+20%", "+30%", "+40%", "+50%", "+60%", "+70%", "+80%", "+90%", "+100%"};
// The vehicle's speed in the user's units (Appearance > Behaviour > Units).
static int veh_speed_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  gtavi_put_speed(&w, gtavi_menu_readings.veh_speed_kmh, gtavi_units_imperial(user));
  return w.len;
}
static const char* boost_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  static char text[128];
  char speed[16];
  gtavi_writer w;
  gtavi_writer_init(&w, speed, (int)sizeof(speed));
  gtavi_put_speed(&w, gtavi_boost_increment_kmh, gtavi_units_imperial(user));
  const gtavi_arg amount = gtavi_arg_raw(speed, GTAVI_RAW_NUMBER_TEXT);
  gtavi_writer_init(&w, text, (int)sizeof(text));
  gtavi_put_fmt(&w, "One push adds up to {0}. Horn Boost puts it on the horn.", &amount, 1);
  return text;
}
static const char* need_fuel_reading(void* user) {
  const char* why = gtavi_need_vehicle(user);
  return why ? why : (gtavi_menu_readings.veh_fuel_valid ? 0 : "No fuel or charge reading");
}

static const char* const k_engine_states[] = {"On", "Off"};
// Spawn Vehicle's value, "3 of 16": how many vehicles the menu spawned, against the size of its
// list. The list rechecks one entry at a time, so a vehicle the game removed can count for several
// seconds. A spawn at 16 rechecks them all first and is refused only if none has gone, because a
// vehicle outside the list could never be deleted.
static int spawn_count_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_spawn_enabled(user)) {
    return 0;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  const gtavi_arg a[2] = {GTAVI_ARG_INT((int32_t)gtavi_spawn_tracked(user)),
                          GTAVI_ARG_INT(GTAVI_SPAWN_LIST_MAX)};
  gtavi_put_fmt(&w, "{0} of {1}", a, 2);
  return w.len;
}
// Spawn Vehicle says what Cross does in this build: a build with the spawner spawns,
// trying the driver's seat only when Spawn Inside is on; any
// other build, diagnostic or not, only browses.
static const char* spawn_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_spawn_enabled(user)) {
    return 0;
  }
  if (gtavi_spawn_tracked(user) >= GTAVI_SPAWN_LIST_MAX) {
    return "The list of 16 spawned vehicles is full. A spawn first checks which are gone; if none "
           "are, Delete Spawned Vehicles (Vehicle > Spawning) makes room.";
  }
  return gtavi_spawn_seat(user)
             ? "Browse the vehicles by class. Cross spawns one ahead of you and tries the driver's "
               "seat. If needed, use Vehicle > Spawning > Enter Last Spawn."
             : "Browse the vehicles by class. Cross spawns one ahead of you.";
}
// A vehicle protection that is on while you are on foot holds nothing yet: say so, so "On" is not
// read as protecting a car (it takes effect in whichever vehicle you are in). Otherwise its text.
// Vehicle > Keep Engine Running: the menu owns the value; the
// worker applies it when you get out, and it moves to the next car you drive.
static int32_t g_veh_keep_engine;
static const char* veh_toggle_describe(const gtavi_menu_item* it, void* user) {
  return (gtavi_item_value(it, user) && gtavi_need_vehicle(user))
             ? "On. It takes effect while you are in a vehicle."
             : 0;
}
static const char* veh_gravity_describe(const gtavi_menu_item* it, void* user) {
  gtavi_op_state op = {0};
  gtavi_veh_gravity_op(it, &op, user);
  if (op.text) return op.text;
  const char* text = gtavi_veh_gravity_text(user);
  if (!gtavi_item_value(it, user) || !text) {
    return text;
  }
  static char line[128];
  gtavi_writer w;
  gtavi_writer_init(&w, line, sizeof(line));
  gtavi_put_tr(&w, text);
  gtavi_put(&w, ". ");
  gtavi_put_tr(&w, "Off in the air may drop the car.");
  return line;
}
// Vehicle > Handling (vehicle.h GTAVI_HDL_*). Top Speed is the only speed control: the max-speed
// override uses the same field, and the game's speed cap is a global table with no release
// (gameplay-params.h).
//
// Engine Power and Gear Limit each hold one value on the vehicle the step was chosen in. Leaving
// it, Stock, Turn Off All and unloading put the vehicle's own value back; nothing follows the
// player into another vehicle. If the game or a script takes the value back, Cross applies the
// shown step again (GTAVI_ITEM_REAPPLY). The worker's cue and line replace the description.
static int32_t g_hdl_power;  // step: Stock, +25 % .. +200 %
static int32_t g_hdl_gears;  // step: Stock, then the highest forward gear: 1st .. 8th
static const char* const k_hdl_power[GTAVI_HDL_POWER_STEPS] = {"Stock", "+25%",  "+50%",
                                                               "+100%", "+150%", "+200%"};
static const char* const k_hdl_gears[GTAVI_HDL_GEAR_STEPS] = {"Stock", "1st", "2nd", "3rd", "4th",
                                                              "5th",   "6th", "7th", "8th"};
static const char* hdl_power_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_hdl_text(user, GTAVI_HDL_POWER);
}
static const char* hdl_gears_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_hdl_text(user, GTAVI_HDL_GEARS);
}
static void hdl_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  gtavi_hdl_op(user, it->id == 0x0435 ? GTAVI_HDL_POWER : GTAVI_HDL_GEARS, out);
}
static const char* hdl_power_reason(void* user) {
  return gtavi_hdl_unavailable(user, GTAVI_HDL_POWER);
}
static const char* hdl_gears_reason(void* user) {
  return gtavi_hdl_unavailable(user, GTAVI_HDL_GEARS);
}
static int hdl_gear_count_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  const int32_t n = gtavi_hdl_gear_count(user);
  if (n <= 0) {
    return gtavi_str_copy(buf, cap, "-");  // not in a vehicle, not read, or not in this build
  }
  gtavi_format_opts plain = {0};
  return gtavi_format_number(buf, cap, n, GTAVI_FMT_INT, 0, 0, &plain);
}
static int32_t g_hdl_zero;
static const gtavi_menu_item k_handling_items[] = {
    {GTAVI_STEPPER_F("Top Speed", &gtavi_menu_vehicle_speed, k_top_speed, GTAVI_TOP_SPEED_STEPS,
                     gtavi_feature_vehicle_top_speed),
     .id = 0x0414, .op = gtavi_veh_speed_op, .describe = gtavi_veh_speed_desc,
     .unavailable = speed_lock_reason,
     .flags = GTAVI_ITEM_HOLDS | GTAVI_ITEM_NO_WRAP | GTAVI_ITEM_REAPPLY | GTAVI_ITEM_WHEEL_VEHICLE,
     .holds = GTAVI_HOLDS(GTAVI_HELD_VEH_SPEED), .target = GTAVI_TARGET_VEHICLE,
     .desc = "This vehicle only. Stock requests the original setting. Choose again after leaving."},
    {GTAVI_STEPPER_F("Engine Power", &g_hdl_power, k_hdl_power, GTAVI_HDL_POWER_STEPS, 0),
     GTAVI_BIND_RANGE(hdl_req[GTAVI_HDL_POWER]),
     .bind_mark = GTAVI_BIND_AT(hdl_mark[GTAVI_HDL_POWER]), .id = 0x0435,
     .needs = GTAVI_ARM_HANDLING, .unavailable = hdl_power_reason, .describe = hdl_power_describe,
     .op = hdl_op, .holds = GTAVI_HOLDS2(GTAVI_HELD2_POWER), .target = GTAVI_TARGET_VEHICLE,
     .flags = GTAVI_ITEM_HOLDS | GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_WRAP | GTAVI_ITEM_REAPPLY,
     .desc = "More engine power for this vehicle only. Stock or getting out puts its own back."},
    {GTAVI_STEPPER_F("Gear Limit", &g_hdl_gears, k_hdl_gears, GTAVI_HDL_GEAR_STEPS, 0),
     GTAVI_BIND_RANGE(hdl_req[GTAVI_HDL_GEARS]),
     .bind_mark = GTAVI_BIND_AT(hdl_mark[GTAVI_HDL_GEARS]), .id = 0x0436,
     .unavailable = hdl_gears_reason, .describe = hdl_gears_describe, .op = hdl_op,
     .holds = GTAVI_HOLDS2(GTAVI_HELD2_GEARS), .target = GTAVI_TARGET_VEHICLE,
     .flags = GTAVI_ITEM_HOLDS | GTAVI_ITEM_NO_WRAP | GTAVI_ITEM_REAPPLY,
     .desc =
         "The highest gear for this vehicle only. Stock or getting out puts its own limit back."},
    {GTAVI_INFO_F("Forward Gears", &g_hdl_zero, hdl_gear_count_text), .id = 0x0437,
     .desc = "How many forward gears the game gives the vehicle you are in, read from the vehicle "
             "itself."},
};
static const gtavi_menu_page g_handling_page = {GTAVI_PAGE_F("Handling", k_handling_items),
                                                .id = 0x4900, .crumb = "Handling",
                                                .hidden = gtavi_rows_hidden};
// Vehicle > Doors and Locks (vehicle.h GTAVI_DOOR_*): each door row proposes
// Open or Close and Cross sends it; the row's state comes from the worker's readback on the same
// vehicle (DONE only once the door reads there). Rows key on their id: door key = id - 0x4801.
static int32_t g_door_dir[GTAVI_DOOR_COUNT];  // proposed direction per door row: 0 open, 1 close
static const char* const k_door_dirs[] = {"Open", "Close"};
static void door_set(int32_t key, int32_t value, void* user) {
  g_door_dir[key] = value != 0;
  gtavi_vehicle_door_request(user, key, value == 0);
}
#define DOOR_ROW_FN(name, key)                           \
  static void name(int row, int32_t value, void* user) { \
    (void)row;                                           \
    door_set((key), value, user);                        \
  }
// Keys 0-3 are left front, left rear, right front, right rear (the door records'
// key maps to part ids 5, 10, 12, 17; the window consumer independently maps 0-3 the same way).
DOOR_ROW_FN(door_lf_set, 0)
DOOR_ROW_FN(door_lr_set, 1)
DOOR_ROW_FN(door_rf_set, 2)
DOOR_ROW_FN(door_rr_set, 3)
DOOR_ROW_FN(door_hood_set, 4)
DOOR_ROW_FN(door_trunk_set, 5)
#undef DOOR_ROW_FN
static void doors_open_all(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_vehicle_door_request(user, GTAVI_DOOR_ALL, 1);
}
static void doors_close_all(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_vehicle_door_request(user, GTAVI_DOOR_ALL, 0);
}
static void doors_lock(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_vehicle_lock_request(user, 1);
}
static void doors_unlock(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_vehicle_lock_request(user, 0);
}
static int32_t door_key(const gtavi_menu_item* it) {
  return it->id >= 0x4801 && it->id <= 0x4806 ? (int32_t)(it->id - 0x4801) : GTAVI_DOOR_ALL;
}
static int32_t door_direction(const gtavi_menu_item* it) {
  return it->id == 0x4807 ? 1 : it->id == 0x4808 ? 0 : -1;
}
static void door_row_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const int32_t key = door_key(it);
  // The All rows differ by direction (0x4807 opens, 0x4808 closes). A single door shows a readback
  // in flight whatever direction is proposed; otherwise switching Open/Close while it runs would
  // hide "busy" and let Cross send twice. A settled result shows only for the direction it belongs
  // to.
  gtavi_vehicle_door_op(user, key, door_direction(it), out);
  if (key != GTAVI_DOOR_ALL && out->status != GTAVI_STATUS_NONE && !gtavi_op_busy(out->status)) {
    gtavi_vehicle_door_op(user, key, g_door_dir[key] == 0, out);
  }
}
static const char* door_row_reason(const gtavi_menu_item* it, void* user) {
  return gtavi_vehicle_door_reason(user, door_key(it), door_direction(it));
}
static void lock_row_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  gtavi_vehicle_lock_op(user, it->id == 0x480a, out);
}
static const char* lock_state_unavailable(void* user) {
  const char* why = gtavi_need_vehicle(user);
  return why ? why : (gtavi_vehicle_lock_status(user) < 0 ? "No reading yet" : 0);
}
// The lock status in words where the worker has them (the values Lock and Unlock send), else its
// number: the meaning of other values is not established.
static int lock_state_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  const int32_t s = gtavi_vehicle_lock_status(user);
  const char* word = gtavi_vehicle_lock_word(s);
  if (word) {
    return gtavi_tr_copy(buf, cap, word);
  }
  if (cap < 8) {
    return gtavi_str_copy(buf, cap, "");
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  const gtavi_arg a[1] = {GTAVI_ARG_INT(s)};
  gtavi_put_fmt(&w, "State {0}", a, 1);
  return w.len;
}
#define DOOR_ROW(lbl, n, fn, text)                                 \
  {GTAVI_PARAM_OPTIONS_F(lbl, &g_door_dir[n], k_door_dirs, 2, fn), \
   .id = 0x4801 + (n),                                             \
   .verb = "Set",                                                  \
   .unavailable = gtavi_need_vehicle,                              \
   .reason = door_row_reason,                                      \
   .op = door_row_op,                                              \
   .flags = GTAVI_ITEM_WHEEL_VEHICLE,                              \
   .desc = text}
static const gtavi_menu_item k_doors_items[] = {
    GTAVI_SECTION("Doors"),
    // Listed front first; each row's id stays its game door key (0x4801 + key).
    DOOR_ROW("Front Left", 0, door_lf_set, "Opens or closes the left front door."),
    DOOR_ROW("Front Right", 2, door_rf_set, "Opens or closes the right front door."),
    DOOR_ROW("Rear Left", 1, door_lr_set, "Opens or closes the left rear door."),
    DOOR_ROW("Rear Right", 3, door_rr_set, "Opens or closes the right rear door."),
    DOOR_ROW("Hood", 4, door_hood_set, "Opens or closes the hood."),
    DOOR_ROW("Trunk", 5, door_trunk_set, "Opens or closes the trunk."),
    {GTAVI_ACTION_F("Open All", doors_open_all), .id = 0x4807, .verb = "Open",
     .unavailable = gtavi_need_vehicle, .reason = door_row_reason, .op = door_row_op,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE,
     .desc = "Opens every door the vehicle has that is not broken."},
    {GTAVI_ACTION_F("Close All", doors_close_all), .id = 0x4808, .verb = "Close All",
     .unavailable = gtavi_need_vehicle, .reason = door_row_reason, .op = door_row_op,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE, .desc = "Closes every door of the vehicle."},
    GTAVI_SECTION("Lock"),
    {GTAVI_INFO_F("Lock State", 0, lock_state_text), .id = 0x4809,
     .unavailable = lock_state_unavailable,
     .desc = "The lock status the game reports for the vehicle you are in."},
    {GTAVI_ACTION_F("Lock Doors", doors_lock), .id = 0x480a, .verb = "Lock",
     .unavailable = gtavi_vehicle_lock_unavailable, .op = lock_row_op,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE,
     .desc = "Locks the doors. Turn Off All Features puts back the lock it found."},
    {GTAVI_ACTION_F("Unlock Doors", doors_unlock), .id = 0x480b, .verb = "Unlock",
     .unavailable = gtavi_vehicle_unlock_unavailable, .op = lock_row_op,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE,
     .desc = "Unlocks the doors. On foot, it unlocks the vehicle you locked here. Turn Off All "
             "Features puts back the lock it found."},
};
#undef DOOR_ROW
static const gtavi_menu_page g_doors_page = {GTAVI_PAGE_F("Doors and Locks", k_doors_items),
                                             .id = 0x4800, .crumb = "Doors"};
// Vehicle > Wheels: each tyre's condition, Pop Tire, Repair Tire and Repair All. Pop asks first,
// since it damages your car. A repair also clears damage that was there before: it is not an undo.
// Row ids: page 0x4d00, rows 0x4d01..0x4d07.
static const char* const k_tyre_names[GTAVI_WHL_TYRES] = {"Tire 1", "Tire 2", "Tire 3", "Tire 4"};
static int32_t g_tyre_pop, g_tyre_fix;            // the proposed tyre of each row
static int whl_state(int32_t tyre, void* user) {  // 0 intact, 1 damaged, 2 flat, -1 no reading
  const int32_t flat = gtavi_vehicle_tyres_flat(user), dmg = gtavi_vehicle_tyres_damaged(user);
  if (flat < 0 || dmg < 0) {
    return -1;
  }
  return (flat >> tyre) & 1 ? 2 : (dmg >> tyre) & 1 ? 1 : 0;
}
static int tyre_text(int32_t v, char* buf, int cap, void* user) {
  static const char* const words[] = {"Intact", "Damaged", "Flat"};
  const int st = whl_state(v, user);
  return gtavi_tr_copy(buf, cap, st < 0 ? "\xe2\x80\x94" : words[st]);
}
static const char* tyre_reading_unavailable(void* user) {
  const char* why = gtavi_need_vehicle(user);
  return why ? why : gtavi_vehicle_tyres_flat(user) < 0 ? "No reading yet" : 0;
}
static int32_t k_tyre_index[GTAVI_WHL_TYRES] = {0, 1, 2, 3};
static void tyre_pop(int row, int32_t v, void* user) {
  (void)row;
  gtavi_vehicle_tyre_request(user, GTAVI_WHL_OP_POP, v);
}
static void tyre_fix(int row, int32_t v, void* user) {
  (void)row;
  gtavi_vehicle_tyre_request(user, GTAVI_WHL_OP_REPAIR, v);
}
static void tyre_fix_all(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_vehicle_tyre_request(user, GTAVI_WHL_OP_REPAIR, GTAVI_WHL_ALL);
}
// The worker can be verifying one tire with another queued. Both remain busy on revisit.
static void tyre_row_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const int k = it->id == GTAVI_WHL_POP_ID ? 0 : it->id == 0x4d06 ? 1 : 2;
  const int32_t cur = k == 0 ? g_tyre_pop : k == 1 ? g_tyre_fix : GTAVI_WHL_ALL;
  gtavi_vehicle_tyre_op(user, k == 0 ? GTAVI_WHL_OP_POP : GTAVI_WHL_OP_REPAIR, cur, out);
}
static const char* tyre_pop_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_vehicle_tyre_reason(user, GTAVI_WHL_OP_POP, g_tyre_pop);
}
static const char* tyre_fix_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_vehicle_tyre_reason(user, GTAVI_WHL_OP_REPAIR, g_tyre_fix);
}
static const char* tyre_fix_all_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_vehicle_tyre_reason(user, GTAVI_WHL_OP_REPAIR, GTAVI_WHL_ALL);
}
#define TYRE_ROW(n)                                                                  \
  {GTAVI_INFO_F("Tire " #n, &k_tyre_index[(n) - 1], tyre_text), .id = 0x4d00 + (n),  \
   .unavailable = tyre_reading_unavailable,                                          \
   .desc =                                                                           \
       "This tire as the game reads it: Intact, Damaged or Flat. Its corner is not " \
       "known yet."}
static const gtavi_menu_item k_wheels_items[] = {
    GTAVI_SECTION("Condition"),
    TYRE_ROW(1),
    TYRE_ROW(2),
    TYRE_ROW(3),
    TYRE_ROW(4),
    GTAVI_SECTION("Change"),
    {GTAVI_PARAM_OPTIONS_F("Pop Tire", &g_tyre_pop, k_tyre_names, GTAVI_WHL_TYRES, tyre_pop),
     .id = 0x4d05, .verb = "Pop", .unavailable = gtavi_need_vehicle, .reason = tyre_pop_reason,
     .op = tyre_row_op,
     .flags = GTAVI_ITEM_DESTRUCTIVE | GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_REPORT,
     .confirm = "Pop this tire on your car?",
     .desc = "Left/Right picks a tire; Cross asks, then bursts it. Done when the tire reads "
             "flat. Not while Bulletproof Tires (Vehicle Protection) is on."},
    {GTAVI_PARAM_OPTIONS_F("Repair Tire", &g_tyre_fix, k_tyre_names, GTAVI_WHL_TYRES, tyre_fix),
     .id = 0x4d06, .verb = "Repair", .unavailable = gtavi_need_vehicle, .reason = tyre_fix_reason,
     .op = tyre_row_op, .flags = GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_REPORT,
     .desc = "Repairs the chosen tire, including damage it had before the menu. Done when it "
             "reads intact."},
    {GTAVI_ACTION_F("Repair All Tires", tyre_fix_all), .id = 0x4d07, .verb = "Repair",
     .unavailable = gtavi_need_vehicle, .reason = tyre_fix_all_reason, .op = tyre_row_op,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_REPORT,
     .desc = "Repairs every damaged tire. The result counts the tires that read intact after."},
};
#undef TYRE_ROW
static const gtavi_menu_page g_wheels_page = {GTAVI_PAGE_F("Tires", k_wheels_items), .id = 0x4d00,
                                              .crumb = "Tires"};
// Vehicle > Controlled Stop: the game's own braking to a stop
// over a short or long approach (2 m / 40 m stock approach distances; how far the car actually
// travels is not measured, so the row promises no metres).
static const char* const k_halt_kinds[] = {"Short", "Long"};
static int32_t g_halt_kind;
static void halt_press(int row, int32_t v, void* user) {
  (void)row;
  gtavi_vehicle_halt_request(user, v == 1 ? GTAVI_CST_LONG : GTAVI_CST_SHORT);
}
static void halt_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_vehicle_halt_op(user, g_halt_kind == 1 ? GTAVI_CST_LONG : GTAVI_CST_SHORT, out);
}

// Vehicle > Status: the vehicle's readings, out of the controls. Same row ids.
static const gtavi_menu_item k_vehicle_status_items[] = {
    {GTAVI_INFO_F("Speed", 0, veh_speed_text), .id = 0x040a, .unavailable = need_vehicle_reading},
    {GTAVI_INFO_F("Engine Health", &gtavi_menu_readings.veh_engine_pct, 0), .id = 0x040b,
     .unavailable = need_vehicle_reading, .flags = GTAVI_ITEM_METER, .min = 0, .max = 100,
     .fmt = GTAVI_FMT_PERCENT, .tone = GTAVI_TONE_GOOD},
    {GTAVI_INFO_F("Body Health", &gtavi_menu_readings.veh_body_pct, 0), .id = 0x040c,
     .unavailable = need_vehicle_reading, .flags = GTAVI_ITEM_METER, .min = 0, .max = 100,
     .fmt = GTAVI_FMT_PERCENT, .tone = GTAVI_TONE_ARMOR},
    {GTAVI_INFO_F("Fuel / Charge", &gtavi_menu_readings.veh_fuel_pct, 0), .id = 0x0412,
     .unavailable = need_fuel_reading, .flags = GTAVI_ITEM_METER, .min = 0, .max = 100,
     .fmt = GTAVI_FMT_PERCENT, .tone = GTAVI_TONE_STAMINA},
};
static const gtavi_menu_page g_vehicle_status_page = {
    GTAVI_PAGE_F("Status", k_vehicle_status_items), .id = 0x0440, .crumb = "Status",
    .desc =
        "The vehicle you are in, sampled while the menu is open. Fuel / Charge counts every "
        "tank and battery together; Repair restores engine and body."};

// Vehicle > Controls: Roof, Landing Gear, Anchor (worker gtavi_worker_vctl). Each row shows the
// position last read on the vehicle in use and toggles it; it locks with the worker's reason (not
// that kind of vehicle, damaged gear, not read yet). What the menu changed goes back on Turn Off
// All Features and when the menu unloads.
static const char* const k_vctl_roof_words[] = {"Up", "Lowering", "Down", "Raising"};
static const char* const k_vctl_gear_words[] = {"Down", "Retracting", "Deploying", "Up"};
static int vctl_text(int32_t c, char* buf, int cap, void* user) {
  int32_t raw = -1, why = 0;
  if (gtavi_vctl_read(user, c, &raw, &why) < 0) {
    buf[0] = '\0';
    return 0;
  }
  const char* w = c == GTAVI_VCTL_ROOF   ? (raw >= 0 && raw < 4 ? k_vctl_roof_words[raw] : 0)
                  : c == GTAVI_VCTL_GEAR ? (raw >= 0 && raw < 4 ? k_vctl_gear_words[raw] : 0)
                                         : (raw ? "Anchored" : "Not anchored");
  return w ? gtavi_tr_copy(buf, cap, w) : 0;
}
static const char* vctl_reason(int32_t c, void* user) {
  int32_t raw = -1, why = 0;
  if (gtavi_vctl_read(user, c, &raw, &why) >= 0) {
    return 0;
  }
  switch (why) {
    case GTAVI_VCTL_R_NO_VEHICLE: {
      const char* reason = gtavi_need_vehicle(user);
      return reason ? reason : "Not in a vehicle";
    }
    case GTAVI_VCTL_R_NOT_THIS:
      return c == GTAVI_VCTL_ROOF   ? "Not a convertible"
             : c == GTAVI_VCTL_GEAR ? "Not a plane"
                                    : "Not a boat";
    case GTAVI_VCTL_R_DAMAGED:
      return "The landing gear is damaged";
    case GTAVI_VCTL_R_PENDING:
      return "Reading the vehicle";
    case GTAVI_VCTL_R_BAD_SAMPLE:
      return "Could not read it";
    default:
      return "Not in this build";
  }
}
static int vctl_roof_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return vctl_text(GTAVI_VCTL_ROOF, buf, cap, user);
}
static int vctl_gear_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return vctl_text(GTAVI_VCTL_GEAR, buf, cap, user);
}
static int vctl_anchor_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return vctl_text(GTAVI_VCTL_ANCHOR, buf, cap, user);
}
static const char* vctl_roof_reason(void* user) {
  return vctl_reason(GTAVI_VCTL_ROOF, user);
}
static const char* vctl_gear_reason(void* user) {
  return vctl_reason(GTAVI_VCTL_GEAR, user);
}
static const char* vctl_anchor_reason(void* user) {
  return vctl_reason(GTAVI_VCTL_ANCHOR, user);
}
static void vctl_roof_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_vctl_op(user, GTAVI_VCTL_ROOF, out);
}
static void vctl_gear_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_vctl_op(user, GTAVI_VCTL_GEAR, out);
}
static void vctl_anchor_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_vctl_op(user, GTAVI_VCTL_ANCHOR, out);
}

// Vehicle keeps the frequent actions on its first rows and gathers the rest into pages by
// purpose. Row ids are unchanged, so favourites and wheel slots follow a row to its page.
static const gtavi_menu_item k_vehicle_spawning_items[] = {
    {GTAVI_SUBMENU_F("Spawn Options", &g_spawn_options_page), .id = 0x0417,
     .desc = "How Spawn Vehicle places a new vehicle: seat, previous spawn, engine, color."},
    {GTAVI_ACTION_F("Enter Last Spawn", gtavi_feature_enter_last_spawn), .id = 0x041e,
     .verb = "Enter", .unavailable = gtavi_need_last_spawn, .status = gtavi_status_enter_last_spawn,
     .flags = GTAVI_ITEM_WHEEL_RECEIPT,
     .desc = "Try the driver's seat of your last spawn without creating another vehicle. Exit "
             "first if you're a passenger."},
    {GTAVI_ACTION_F("Delete Spawned Vehicles", gtavi_feature_delete_spawned), .id = 0x040e,
     .verb = "Delete", .unavailable = gtavi_need_spawned_vehicle,
     .status = gtavi_status_delete_spawned, .value_text = gtavi_delete_spawned_value,
     .flags = GTAVI_ITEM_DESTRUCTIVE, .confirm = "Delete the vehicles you spawned?",
     .desc = "Removes every vehicle the menu spawned that is still around, except the one you are "
             "in."},
};
static const gtavi_menu_page g_vehicle_spawning_page = {
    GTAVI_PAGE_F("Spawning", k_vehicle_spawning_items), .id = 0x4a00, .crumb = "Spawning",
    .hidden = gtavi_rows_hidden,
    .desc = "How Spawn Vehicle places a new vehicle, and the vehicles you spawned."};
static const gtavi_menu_item k_vehicle_controls_items[] = {
    {GTAVI_PARAM_OPTIONS_F("Engine On / Off", &g_engine, k_engine_states, 2,
                           gtavi_feature_vehicle_engine),
     .id = 0x0404, .verb = "Set", .op = gtavi_vehicle_care_op, .describe = gtavi_vehicle_care_desc,
     .unavailable = gtavi_need_vehicle,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_RECEIPT,
     .desc = "Starts or stops the engine once. The game starts a stopped engine again when you "
             "accelerate."},
    {GTAVI_TOGGLE_F("Keep Engine Running", &g_veh_keep_engine, gtavi_feature_vehicle_keep_engine),
     .id = 0x042f, .flags = GTAVI_ITEM_EXPERIMENTAL, .holds = GTAVI_HOLDS2(GTAVI_HELD2_VEH_ENGINE),
     .target = GTAVI_TARGET_VEHICLE,
     .desc = "Leaves the engine running when you get out. It carries on to the next vehicle you "
             "drive."},
    // Headlights (0x042e) was withdrawn: the game's light mode 0
    // writes nothing, so a forced Off or On could not be handed back. Its id stays retired.
    {GTAVI_SUBMENU_F("Doors and Locks", &g_doors_page), .id = 0x0424,
     .desc = "Open or close each door, and lock or unlock the vehicle you are in."},
    {GTAVI_SUBMENU_F("Tires", &g_wheels_page), .id = 0x0429,
     .desc = "Each tire's condition; pop or repair one, or repair them all."},
    {GTAVI_ACTION_F("Roof", gtavi_feature_vehicle_roof), .id = 0x0431, .verb = "Toggle",
     .value_text = vctl_roof_text, .unavailable = vctl_roof_reason, .op = vctl_roof_op,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_VCTL,
     .desc = "Lowers or raises the roof of the convertible you are in. Turn Off All Features "
             "puts it back as the menu found it."},
    {GTAVI_ACTION_F("Landing Gear", gtavi_feature_vehicle_gear), .id = 0x0432, .verb = "Toggle",
     .value_text = vctl_gear_text, .unavailable = vctl_gear_reason, .op = vctl_gear_op,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_VCTL,
     .desc = "Raises or lowers the landing gear of the plane you are in. Turn Off All Features "
             "puts it back as the menu found it."},
    {GTAVI_ACTION_F("Anchor", gtavi_feature_vehicle_anchor), .id = 0x0433,
     .needs = GTAVI_ARM_PARKED, .verb = "Toggle", .value_text = vctl_anchor_text,
     .unavailable = vctl_anchor_reason, .op = vctl_anchor_op, .flags = GTAVI_ITEM_EXPERIMENTAL,
     .desc = "Drops or raises the anchor of the boat you are in; the game may refuse while "
             "moving. Turn Off All Features puts it back as the menu found it."},
};
static const gtavi_menu_page g_vehicle_controls_page = {
    GTAVI_PAGE_F("Controls", k_vehicle_controls_items), .id = 0x4b00, .crumb = "Controls",
    .hidden = gtavi_rows_hidden,
    .desc =
        "The engine, doors, locks, tires, roof and landing gear of the vehicle you are in."};
static const gtavi_menu_item k_vehicle_care_items[] = {
    {GTAVI_TOGGLE_BOUND_F("Auto Repair", veh_autofix_requested), .id = 0x041d,
     .holds = GTAVI_HOLDS_NOTHING, .target = GTAVI_TARGET_VEHICLE,  // a repair is a one-shot change
     .describe = veh_toggle_describe,
     .desc = "Tries to repair when body or engine health is below 98%. Dents may remain."},
    {GTAVI_ACTION_F("Clean Vehicle", gtavi_feature_vehicle_wash), .id = 0x0402, .verb = "Clean",
     .op = gtavi_vehicle_care_op, .describe = gtavi_vehicle_care_desc,
     .unavailable = gtavi_need_vehicle,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_RECEIPT,
     .desc = "Washes the dirt off the vehicle you are in."},
    {GTAVI_PARAM_F("Dirt Level", &g_dirt, 0, 100, 10, gtavi_feature_vehicle_dirt), .id = 0x040d,
     .verb = "Set", .fmt = GTAVI_FMT_PERCENT, .unavailable = gtavi_need_vehicle,
     .op = gtavi_vehicle_care_op, .describe = gtavi_vehicle_care_desc,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_RECEIPT,
     .desc = "Sets how dirty the vehicle looks. Keep Clean overrides it while on."},
    {GTAVI_TOGGLE_BOUND_F("Keep Clean", veh_clean_requested), .id = 0x0408,
     .holds = GTAVI_HOLDS_NOTHING,
     .target = GTAVI_TARGET_VEHICLE,  // dirt builds up again by itself
     .describe = veh_toggle_describe, .desc = "Keeps the dirt off your vehicle while on."},
    {GTAVI_ACTION_F("Refill Fuel", gtavi_feature_vehicle_refill), .id = 0x0410, .verb = "Refill",
     .unavailable = gtavi_need_vehicle, .status = gtavi_status_vehicle_refill,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_RECEIPT,
     .desc = "Fills the fuel tank or battery of the vehicle you are in."},
    {GTAVI_TOGGLE_BOUND_F("Infinite Fuel", veh_fuel_requested), .id = 0x0411,
     .describe = veh_toggle_describe, .holds = GTAVI_HOLDS(GTAVI_HELD_VEH_FUEL),
     .target = GTAVI_TARGET_VEHICLE,
     .desc = "Keeps your vehicle's fuel or charge full while on. Off resets it to the game's "
             "default."},
};
static const gtavi_menu_page g_vehicle_care_page = {
    GTAVI_PAGE_F("Care", k_vehicle_care_items), .id = 0x4f00, .crumb = "Care",
    .hidden = gtavi_rows_hidden, .desc = "Keep the vehicle you drive repaired, clean and fueled."};
// Vehicle > Vehicle Protection: every toggle that keeps the vehicle you are in from harm, in one
// place. Auto Repair stays under Care: it mends damage instead of preventing it.
static const gtavi_menu_item k_vehicle_protection_items[] = {
    {GTAVI_TOGGLE_BOUND_F("Vehicle God Mode", veh_god_requested), .id = 0x0406,
     .holds = GTAVI_HOLDS(GTAVI_HELD_VEH_GOD), .target = GTAVI_TARGET_VEHICLE,
     .describe = veh_toggle_describe, .desc = "Your vehicle takes no damage while you are in it."},
    {GTAVI_TOGGLE_BOUND_F("Bulletproof Tires", veh_tyres_requested), .id = 0x0407,
     .holds = GTAVI_HOLDS(GTAVI_HELD_VEH_TYRES), .target = GTAVI_TARGET_VEHICLE,
     .describe = veh_toggle_describe, .desc = "Your vehicle's tires cannot burst while on."},
    {GTAVI_TOGGLE_BOUND_F("Vehicle Proofs", veh_proofs_requested), .id = 0x0413,
     .needs = GTAVI_ARM_PARKED, .holds = GTAVI_HOLDS(GTAVI_HELD_VEH_PROOFS),
     .target = GTAVI_TARGET_VEHICLE, .describe = veh_toggle_describe,
     .flags = GTAVI_ITEM_EXPERIMENTAL,
     .desc = "Blocks the damage types the game can switch off on your vehicle while on; off "
             "puts the vehicle's own back. Dents still show: watch Body Health in Status."},
};
static const gtavi_menu_page g_vehicle_protection_page = {
    GTAVI_PAGE_F("Vehicle Protection", k_vehicle_protection_items), .id = 0x5400,
    .crumb = "Protection", .hidden = gtavi_rows_hidden,
    .desc = "Keeps the vehicle you are in from damage and burst tires."};
static const gtavi_menu_item k_vehicle_stunts_items[] = {
    {GTAVI_ACTION_F("Speed Boost", gtavi_feature_vehicle_boost), .id = 0x0415, .verb = "Boost",
     .unavailable = gtavi_need_vehicle, .status = gtavi_status_vehicle_boost,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_RECEIPT, .describe = boost_describe},
    {GTAVI_TOGGLE_F("Horn Boost", &g_horn_boost, horn_boost_change), .id = 0x041f,
     .holds = GTAVI_HOLDS_NOTHING, .target = GTAVI_TARGET_VEHICLE,  // each press is a one-shot push
     .op = gtavi_horn_boost_op, .describe = horn_boost_describe,
     .desc = "While on, press the horn when driving: one push forward. Holding does not repeat."},
    {GTAVI_ACTION_F("Instant Stop", gtavi_feature_vehicle_stop), .id = 0x041b, .verb = "Stop",
     .unavailable = gtavi_need_vehicle, .op = gtavi_vehicle_stop_op,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_REPORT,
     .desc = "Takes your vehicle's speed away at once. Done when it has nearly stopped, or has a "
             "quarter of its speed or less."},
    {GTAVI_PARAM_OPTIONS_F("Controlled Stop", &g_halt_kind, k_halt_kinds, 2, halt_press),
     .id = 0x042a, .verb = "Brake", .unavailable = gtavi_vehicle_halt_unavailable, .op = halt_op,
     .flags = GTAVI_ITEM_LOCK_RECEIPT | GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_REPORT,
     .desc = "The game brakes your car to a stop: Short or Long approach. Done when it reads "
             "stopped and the brake has let go."},
    {GTAVI_ACTION_F("Vehicle Jump", gtavi_feature_vehicle_jump), .id = 0x041c, .verb = "Jump",
     .unavailable = gtavi_need_vehicle, .op = gtavi_vehicle_jump_op,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_REPORT,
     .desc = "Throws your vehicle up into the air, keeping its speed. Land carefully."},
    {GTAVI_TOGGLE_F("Zero Gravity", &gtavi_menu_vehicle_gravity,
                    gtavi_feature_vehicle_zero_gravity),
     .id = 0x0430, .describe = veh_gravity_describe, .holds = GTAVI_HOLDS2(GTAVI_HELD2_VEH_GRAVITY),
     .unavailable = gtavi_veh_gravity_unavailable, .op = gtavi_veh_gravity_op,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_RECEIPT,
     .target = GTAVI_TARGET_VEHICLE,  // the vehicle's gravity, put back as the row goes off
     .desc = "Choose On again after you leave. Remember that turning this off in the air drops the "
             "car."},
    // Vehicle Weapons (gameplay-params "Vehicle Weapons"): rows only in a build that arms
    // GTAVI_ARM_DIAG_VW (`.needs`).
    {GTAVI_TOGGLE_F("Vehicle Weapons", &gtavi_menu_vehicle_weapons, 0), GTAVI_BIND_BOOL(vw.req),
     .id = 0x0442, .needs = GTAVI_ARM_VW, .unavailable = gtavi_vw_unavailable,
     .describe = vw_describe, .holds = GTAVI_HOLDS_NOTHING,
     .target = GTAVI_TARGET_VEHICLE,  // each shot is a one-shot
     .flags = GTAVI_ITEM_EXPERIMENTAL,
     .desc = "While driving, hold the horn to fire from the front of the vehicle. Shots are sent; "
             "what they hit is not read."},
    {GTAVI_STEPPER_F("Vehicle Weapon", &g_vw_preset, k_vw_presets, GTAVI_VW_PRESETS,
                     gtavi_feature_vw_preset),
     .id = 0x0443, .needs = GTAVI_ARM_VW, .unavailable = gtavi_vw_unavailable,
     .flags = GTAVI_ITEM_CHOICE | GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_WRAP,
     .desc = "What Vehicle Weapons fires: the game's own rounds or rockets."},
};
static const gtavi_menu_page g_vehicle_stunts_page = {
    GTAVI_PAGE_F("Stunts", k_vehicle_stunts_items), .id = 0x4f80, .crumb = "Stunts",
    .hidden = gtavi_rows_hidden,
    .desc = "Boosts, stops, jumps and floating for the vehicle you are in."};
// Vehicle > Looking At: Get In and Launch It act on the vehicle the camera points at. Asking
// whether they are available is what keeps the worker looking, and this page asks every frame it is
// shown.
static void la_getin(int row, int32_t v, void* user);
static void la_getin_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
static const char* la_getin_unavailable(void* user);
static void la_launch(int row, int32_t v, void* user);
static void la_launch_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
static const char* la_launch_unavailable(void* user);
static const gtavi_menu_item k_vehicle_items[] = {
    {GTAVI_CATALOG_ITEM_F("Spawn Vehicle", &k_vehicle_catalog), .id = 0x0409,
     .desc = "Browse the vehicles by class.", .describe = spawn_describe,
     .value_text = spawn_count_text},
    {GTAVI_SUBMENU_F("Mod Shop", &g_custom_page), .id = 0x041a,
     .desc = "Respray, wheels, body, performance and Saved Builds to save or reuse a setup."},
    {GTAVI_ACTION_F("Repair", gtavi_feature_vehicle_repair), .id = 0x0401, .verb = "Repair",
     .op = gtavi_vehicle_care_op, .describe = gtavi_vehicle_care_desc,
     .unavailable = gtavi_need_vehicle,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_RECEIPT,
     .desc = "Repairs the body and engine of the vehicle you are in."},
    {GTAVI_SUBMENU_F("Vehicle Protection", &g_vehicle_protection_page), .id = 0x0448,
     .desc = "Vehicle God Mode and Bulletproof Tires for the vehicle you are in."},
    {GTAVI_ACTION_F("Flip Upright", gtavi_feature_vehicle_flip), .id = 0x0403, .verb = "Flip",
     .unavailable = gtavi_need_vehicle, .op = gtavi_vehicle_flip_op,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE | GTAVI_ITEM_WHEEL_RECEIPT,
     .desc = "Puts the vehicle back on its wheels."},
    {GTAVI_SUBMENU_F("Spawning", &g_vehicle_spawning_page), .id = 0x0444,
     .desc = "Spawn Options, Enter Last Spawn and Delete Spawned Vehicles."},
    {GTAVI_SUBMENU_F("Controls", &g_vehicle_controls_page), .id = 0x0445,
     .desc = "Engine, doors and locks, tires, roof and landing gear."},
    {GTAVI_SUBMENU_F("Care", &g_vehicle_care_page), .id = 0x0446,
     .desc = "Auto Repair, cleaning, dirt and fuel."},
    {GTAVI_SUBMENU_F("Handling", &g_handling_page), .id = 0x0434,
     .desc = "Top speed and gear limit for the vehicle you are in; each puts the vehicle's own "
             "back."},
    {GTAVI_SUBMENU_F("Stunts", &g_vehicle_stunts_page), .id = 0x0447,
     .desc = "Speed Boost, Horn Boost, stops, Vehicle Jump and Zero Gravity."},
    {GTAVI_SUBMENU_F("Status", &g_vehicle_status_page), .id = 0x0441,
     .desc = "Speed, engine and body condition, and fuel or charge of the vehicle you are in, "
             "updated while the menu is open."},
    // Towing (vehicle_pages_towing.c): what the game data lists, nothing attached.
    {GTAVI_SUBMENU_F("Trailers and Loads", &gtavi_towing_page), .id = 0x0428,
     .desc = "The trailers your vehicle can tow and what each one carries, from the game's own "
             "data. Hitch a Trailer spawns one behind you."},
    {GTAVI_STEPPER_F("See-Through", &gtavi_menu_ghost_vehicle, k_ghost_steps, GTAVI_GHOST_STEPS,
                     gtavi_feature_ghost_vehicle),
     .id = 0x0438, .unavailable = ghost_reason, .describe = ghost_vehicle_describe,
     .holds = GTAVI_HOLDS2(GTAVI_HELD2_GHOST_VEH), .target = GTAVI_TARGET_VEHICLE,
     .flags = GTAVI_ITEM_HOLDS | GTAVI_ITEM_NO_WRAP,
     .desc = "Makes the vehicle you are in see-through. Off or getting out puts its look back."},
    GTAVI_SECTION("Looking At"),
    {GTAVI_ACTION_F("Get In", la_getin), .id = 0x0b59, .verb = "Get In", .flags = GTAVI_ITEM_NO_PIN,
     .unavailable = la_getin_unavailable, .op = la_getin_op,
     .desc = "Puts you in the driver's seat of the vehicle you look at, or of the cab towing a "
             "trailer. It can pick another: look first. Not one someone else drives. May disturb "
             "a mission."},
    {GTAVI_ACTION_F("Launch It", la_launch), .id = 0x0b5c, .verb = "Launch",
     .flags = GTAVI_ITEM_DESTRUCTIVE | GTAVI_ITEM_NO_PIN, .unavailable = la_launch_unavailable,
     .op = la_launch_op, .confirm = "Launch this vehicle?",
     .desc = "Throws the vehicle you are looking at into the air. Anyone inside can get hurt. May "
             "disturb a mission."},
};
GTAVI_SHARED const gtavi_menu_page g_vehicle_page = {GTAVI_PAGE_F("Vehicle", k_vehicle_items),
                                                     .id = 0x0400, .crumb = "Vehicle",
                                                     .hidden = gtavi_rows_hidden};
// Get In: the driver's seat of the vehicle Looked At reads (gtavi_enter_looked_at). The
// row stays in place (locked "Look at a vehicle" otherwise) so the rows below never move.
static int s_la_getin_asked;
static void la_getin(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  if (gtavi_enter_looked_at(user)) {
    s_la_getin_asked = 1;
  }
}
static void la_getin_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  if (s_la_getin_asked) {
    gtavi_enter_looked_at_op(user, out);
  }
}
static const char* la_getin_unavailable(void* user) {
  gtavi_op_state o = {0};
  la_getin_op(0, &o, user);
  if (o.status == GTAVI_STATUS_PENDING || o.status == GTAVI_STATUS_LOADING) {
    return 0;  // getting in: the state shows on the row
  }
  return gtavi_enter_looked_at_unavailable(user);
}
// Launch It: throws the looked-at vehicle into the air. A
// fun action, but it can hurt whoever is inside: Cross asks first. The strength is uncalibrated, so
// nothing promises a height. Locked like Get In so the rows never move.
static int s_la_launch_asked;
static void la_launch(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  if (gtavi_launch_looked_at(user)) {
    s_la_launch_asked = 1;
  }
}
static void la_launch_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  if (s_la_launch_asked) {
    gtavi_launch_looked_at_op(user, out);
  }
}
static const char* la_launch_unavailable(void* user) {
  gtavi_op_state o = {0};
  la_launch_op(0, &o, user);
  return gtavi_op_busy(o.status) ? 0 : gtavi_launch_looked_at_unavailable(user);
}
