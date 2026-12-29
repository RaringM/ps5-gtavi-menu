// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Weapons: ammo, quick switch between weapons, and the fixed loadouts.

#include "menu/core/worker_internal.h"
#include "menu/features/weapons/weapons.h"

#pragma weak gtavi_loadouts
#pragma weak gtavi_loadout_count
#pragma weak gtavi_loadout_probes

// The weapons that Refill Ammo covers, as joaat of the lower-case name. Those without an ammo type
// (melee, tools, animals) are kept and skipped at run time; arcade weapons are left out. A test
// re-derives each named entry from its comment and checks that the generated weapon catalog has it.
// The one entry without a known name is kept by hash.
const uint32_t gtavi_firearm_specs[] = {
    0x5dd5e66d,  // WEAPONSPEC_AUTORIFLE_ASSAULT_DEFAULT
    0x01b42dd9,  // WEAPONSPEC_AUTORIFLE_ASSAULT_SHORT
    0xd20c3144,  // WEAPONSPEC_AUTORIFLE_BATTLE_DEFAULT
    0x1cdd313e,  // WEAPONSPEC_AUTORIFLE_BULLPUP_DEFAULT
    0x298d4e30,  // WEAPONSPEC_AUTORIFLE_CARBINE_DEFAULT
    0xb371b958,  // WEAPONSPEC_AUTORIFLE_SPECIAL_DEFAULT
    0x0e4bf0bb,  // hash only (a weapon made for one character)
    0xd1882243,  // WEAPONSPEC_HEAVY_COMBATMG_DEFAULT
    0xf2fb85f4,  // WEAPONSPEC_HEAVY_GPMG_DEFAULT
    0x9a605b86,  // WEAPONSPEC_LAUNCHED_COMPACTGL_DEFAULT
    0x7115d13a,  // WEAPONSPEC_LAUNCHED_GRENADE_DEFAULT
    0x1fef3cbd,  // WEAPONSPEC_LAUNCHED_RPG_DEFAULT
    0x9c7767fe,  // WEAPONSPEC_LAUNCHED_SPEARGUN_DEFAULT
    0x304358ed,  // WEAPONSPEC_MELEE_BATON_DEFAULT
    0x29e48687,  // WEAPONSPEC_MELEE_BAT_DEFAULT
    0xa856495a,  // WEAPONSPEC_MELEE_BAT_METAL
    0xd5b28de0,  // WEAPONSPEC_MELEE_CLEAVER_01A
    0xd39bacd9,  // WEAPONSPEC_MELEE_CROWBAR_01A
    0x3bb4edf6,  // WEAPONSPEC_MELEE_HAMMERLADY_01
    0xf59f9d17,  // WEAPONSPEC_MELEE_HAMMER_01A
    0x573fe73a,  // WEAPONSPEC_MELEE_HAMMER_03A
    0x98e79c22,  // WEAPONSPEC_MELEE_KNIFE_CHEF_01A
    0x4969611c,  // WEAPONSPEC_MELEE_KNIFE_COMBAT
    0x6b992eee,  // WEAPONSPEC_MELEE_KNIFE_DEFAULT
    0xec26da4a,  // WEAPONSPEC_MELEE_KNIFE_DIVER
    0xbb98e9a9,  // WEAPONSPEC_MELEE_KNIFE_EDC
    0x1f1a340c,  // WEAPONSPEC_MELEE_KNIFE_FILLET
    0x8d6185fc,  // WEAPONSPEC_MELEE_KNIFE_FIXED
    0xa17b7528,  // WEAPONSPEC_MELEE_KNIFE_SURVIVAL
    0x3def9f33,  // WEAPONSPEC_MELEE_KNIFE_SWITCHBLADE
    0x8a545ec9,  // WEAPONSPEC_MELEE_KNIFE_VEGETABLE_01A
    0xe9578d10,  // WEAPONSPEC_MELEE_KNUCKLE_DEFAULT
    0xed6e6008,  // WEAPONSPEC_MELEE_MACHETE_DEFAULT
    0x72e7b75c,  // WEAPONSPEC_MELEE_MALLETHAMMER_01A
    0x2edafb4b,  // WEAPONSPEC_MELEE_PIPE_01A
    0x25dcbacc,  // WEAPONSPEC_MELEE_POOLCUE_DEFAULT
    0xfb1f3128,  // WEAPONSPEC_MELEE_SHOVEL_01A
    0x027df103,  // WEAPONSPEC_MELEE_SLEDGEHAMMER_01A
    0x44b3e022,  // WEAPONSPEC_MELEE_SPADE_01A
    0x6531e559,  // WEAPONSPEC_MELEE_SPANNER_04A
    0x92b24a47,  // WEAPONSPEC_MELEE_TOOLHAMMER_02A
    0xc64cc482,  // WEAPONSPEC_MELEE_TORQUEWRENCH_01A
    0xdc972f17,  // WEAPONSPEC_MELEE_WRENCH_01A
    0x2ada4ba0,  // WEAPONSPEC_MELEE_WRENCH_01B
    0xa0f6d6a7,  // WEAPONSPEC_PISTOL_CIVILIAN_DEFAULT
    0x29eb8ae0,  // WEAPONSPEC_PISTOL_FIFTYCAL_DEFAULT
    0xb46f4efe,  // WEAPONSPEC_PISTOL_MILITARY_BURST
    0x362c337e,  // WEAPONSPEC_PISTOL_MILITARY_DEFAULT
    0x58a6daa2,  // WEAPONSPEC_PISTOL_POLYMER_AUTO
    0x5875b5dc,  // WEAPONSPEC_PISTOL_POLYMER_DEFAULT
    0x63701876,  // WEAPONSPEC_PISTOL_SERVICE_DEFAULT
    0x9fcad864,  // WEAPONSPEC_PISTOL_TACTICAL_DEFAULT
    0xb0942fb7,  // WEAPONSPEC_REVOLVER_CIVILIAN_DEFAULT
    0x40c2bfb8,  // WEAPONSPEC_REVOLVER_COMPACT_DEFAULT
    0xa96d4140,  // WEAPONSPEC_REVOLVER_HEAVY_DEFAULT
    0x796a1f2a,  // WEAPONSPEC_REVOLVER_LONG_DEFAULT
    0x63900e61,  // WEAPONSPEC_REVOLVER_MAGNUM_DEFAULT
    0x8a47693c,  // WEAPONSPEC_SHOTGUN_ASSAULT_DEFAULT
    0x62315124,  // WEAPONSPEC_SHOTGUN_AUTO_DEFAULT
    0xa4c51aae,  // WEAPONSPEC_SHOTGUN_COMBAT_DEFAULT
    0x6ee185ac,  // WEAPONSPEC_SHOTGUN_DOUBLE_DEFAULT
    0xdd26fa33,  // WEAPONSPEC_SHOTGUN_DOUBLE_SHORT
    0xf238661c,  // WEAPONSPEC_SHOTGUN_PUMPACTION_DEFAULT
    0x73c0e6bd,  // WEAPONSPEC_SHOTGUN_PUMPACTION_SHORT
    0x3a7f4de1,  // WEAPONSPEC_SHOTGUN_SBS_DEFAULT
    0xf6a49c8c,  // WEAPONSPEC_SHOTGUN_SBS_SHORT
    0x2e40179c,  // WEAPONSPEC_SHOTGUN_SEMIAUTO_DEFAULT
    0x218cbd7d,  // WEAPONSPEC_SHOTGUN_SEMIAUTO_SHORT
    0x78f78bad,  // WEAPONSPEC_SMG_ASSAULT_DEFAULT
    0x42a2194a,  // WEAPONSPEC_SMG_COMBATPDW_DEFAULT
    0x9b877501,  // WEAPONSPEC_SMG_COMPACT_DEFAULT
    0xedda1bf8,  // WEAPONSPEC_SMG_COMPACT_SHORT
    0x5ea6e528,  // WEAPONSPEC_SMG_HEAVY_DEFAULT
    0x817f229b,  // WEAPONSPEC_SMG_MACHINE_DEFAULT
    0x241c85a2,  // WEAPONSPEC_SMG_MICRO_DEFAULT
    0x3b209582,  // WEAPONSPEC_SMG_TACTICAL_DEFAULT
    0x13a8dc79,  // WEAPONSPEC_SNIPER_COUNTRY_DEFAULT
    0xf6f083a9,  // WEAPONSPEC_SNIPER_HEAVY_DEFAULT
    0xc4e9d4ed,  // WEAPONSPEC_SNIPER_HUNTER_ADV
    0x3db03763,  // WEAPONSPEC_SNIPER_HUNTER_DEFAULT
    0x2f824957,  // WEAPONSPEC_SNIPER_SERVICE_DEFAULT
    0xf591e1d5,  // WEAPONSPEC_SPECIAL_STUNGUN_DEFAULT
    0x1d1eabbb,  // WEAPONSPEC_SPORTS_GOLF_PUTTER_DEFAULT
    0xe685e32f,  // WEAPONSPEC_TACRIFLE_CARBINE_DEFAULT
    0x77080f3e,  // WEAPONSPEC_TACRIFLE_HUNTING_DEFAULT
    0xcf339c0d,  // WEAPONSPEC_TACRIFLE_MARKSMAN_ADV
    0xacbf3e81,  // WEAPONSPEC_TACRIFLE_MARKSMAN_DEFAULT
    0x5694b416,  // WEAPONSPEC_TACRIFLE_SPORTING_DEFAULT
    0x25eae03c,  // WEAPONSPEC_THROWN_BOMB_DEFAULT
    0x82ace2d4,  // WEAPONSPEC_THROWN_FLASHBANG_DEFAULT
    0xc24e18bf,  // WEAPONSPEC_THROWN_GRENADE_DEFAULT
    0x517ab3f0,  // WEAPONSPEC_THROWN_MOLOTOV_DEFAULT
    0x9b1c613c,  // WEAPONSPEC_TOOL_BINOCULARS_DEFAULT
    0xd17e2826,  // WEAPONSPEC_TOOL_DETECTOR_DEFAULT
    0xeba4bbde,  // WEAPONSPEC_TOOL_FLASHLIGHT_DEFAULT
    0xa2fb1cae,  // WEAPONSPEC_TOOL_FUELCAN_DEFAULT
    0x7ce5574e,  // WEAPONSPEC_ALLIGATOR_DEFAULT
    0x49d27b05,  // WEAPONSPEC_ANIMAL_DEFAULT
    0xe7a06ce9,  // WEAPONSPEC_BEAR_DEFAULT
    0xed1cdff9,  // WEAPONSPEC_COUGAR_DEFAULT
    0xf0c8aeda,  // WEAPONSPEC_COYOTE_DEFAULT
    0x117c38e9,  // WEAPONSPEC_DEER_DEFAULT
    0xca18897a,  // WEAPONSPEC_FOX_DEFAULT
    0x05671924,  // WEAPONSPEC_HORSE_DEFAULT
    0xe55c5763,  // WEAPONSPEC_MUSKRAT_DEFAULT
    0xd09c7b82,  // WEAPONSPEC_SHARK_DEFAULT
    0xaa9a07a0,  // WEAPONSPEC_SNAKE_DEFAULT
    0x51f46b13,  // WEAPONSPEC_SNAPPING_TURTLE_DEFAULT
    0x36570765,  // WEAPONSPEC_WOLF_DEFAULT
};
const int32_t gtavi_firearm_spec_count =
    (int32_t)(sizeof(gtavi_firearm_specs) / sizeof(gtavi_firearm_specs[0]));

#define GTAVI_AMMO_ASSERT_PERIOD \
  30u  // frames between infinite-ammo re-asserts (covers ped changes)

void gtavi_refill_ammo_op(void* user, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
  if (!m) {
    return;
  }
  if (m->refill_active) {
    gtavi_op_set(out, GTAVI_STATUS_PENDING, 0);
  } else if (m->refill_result && gtavi_recent(m, m->refill_tick)) {
    const int32_t r = m->refill_result;
    gtavi_op_set(out,
                 r == GTAVI_REFILL_R_DONE      ? GTAVI_STATUS_DONE
                 : r == GTAVI_REFILL_R_PARTIAL ? GTAVI_STATUS_PARTIAL
                                               : GTAVI_STATUS_FAILED,
                 r == GTAVI_REFILL_R_DONE        ? 0
                 : r == GTAVI_REFILL_R_PARTIAL   ? "Some ammo limits could not be read"
                 : r == GTAVI_REFILL_R_UNREAD    ? "Ammo limits could not be read"
                 : r == GTAVI_REFILL_R_CHANGED   ? "Your character changed"
                 : r == GTAVI_REFILL_R_NONE_HELD ? "No firearms to refill"
                 : r == GTAVI_REFILL_R_NO_PLAYER ? "Not available right now"
                                                 : "Not in this build");
  }
}

#define GTAVI_HOLD_AMMO \
  (&(const gtavi_hold_policy){0x0103u, GTAVI_HOLD_FOLLOW, GTAVI_HOLD_MISSION_LIFT, GTAVI_HOLDS(GTAVI_HELD_AMMO)})

// Infinite Ammo: assert the ped's infinite-clip flag while on (re-asserted every 30 frames, which
// also covers a replaced ped), and clear it once when turned off.
GTAVI_SHARED void gtavi_worker_infinite_ammo(gtavi_worker_mem* m) {
  if (!GTAVI_NAT(m, SET_PED_INFINITE_AMMO_CLIP)) {
    return;
  }
  const int want = m->ammo_requested ? 1 : 0;
  int step = gtavi_hold_step(m, GTAVI_HOLD_AMMO, &m->ammo_on, m->ammo_applied, want,
                            m->ammo_frames % GTAVI_AMMO_ASSERT_PERIOD == 0);
  if (step == GTAVI_HOLD_RELEASE_LEFT) {
    GTAVI_ECALL1(m, SET_PED_INFINITE_AMMO_CLIP, m->ammo_on.h, GTAVI_PLAIN, 0);
    m->ammo_write_count++;
  }
  if (gtavi_hold_left_character(step)) {
    m->ammo_applied = 0;
    m->ammo_frames = 0;
    step = gtavi_hold_step(m, GTAVI_HOLD_AMMO, &m->ammo_on, 0, want, 1);
  }
  if (want) {
    m->ammo_frames++;
  }
  if (step == GTAVI_HOLD_WAIT) {
    return;
  }
  const uint64_t* h = want ? m->played_identity.observed.h : m->ammo_on.h;
  GTAVI_ECALL1(m, SET_PED_INFINITE_AMMO_CLIP, h, GTAVI_PLAIN, (uint64_t)want);
  if (want) {
    gtavi_applied_note(&m->ammo_on, m->played_identity.observed.ped, h);
  }
  m->ammo_write_count++;
  m->ammo_applied = want;
  if (!want) {
    m->ammo_frames = 0;
  }
}

// Refill Ammo: start a job that tops every held firearm's ammo type up to its max.
// (_REFILL_AMMO_IN_CURRENT_PED_WEAPON is not used: it only tops up the magazine from reserve during
// scripted aims and did nothing visible.)
void gtavi_feature_refill_ammo(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user) {
    gtavi_worker_mem* m = (gtavi_worker_mem*)user;
    m->refill_active = 1;
    m->refill_cursor = 0;
    m->refill_held = 0;
    m->refill_set = 0;
    m->refill_failed = 0;
    m->refill_result = GTAVI_REFILL_R_NONE;
    m->refill_tick = 0;
    m->refill_count++;
    // The player this tick's identity sample saw (CPed* and both handle words): the job never
    // writes to another one, and a request made where none is verified is refused rather than
    // adopt whoever is read next.
    const gtavi_played_identity* const who = &m->played_identity;
    m->refill_ped = who->coherent ? who->observed.ped : 0;
    m->refill_h[0] = who->coherent ? who->observed.h[0] : 0;
    m->refill_h[1] = who->coherent ? who->observed.h[1] : 0;
    if (!m->refill_ped || (!m->refill_h[0] && !m->refill_h[1])) {
      m->refill_active = 0;
      m->refill_result = GTAVI_REFILL_R_NO_PLAYER;
      m->refill_tick = m->tick_count ? m->tick_count : 1u;
    }
  }
}

// Refill Ammo job: up to GTAVI_AMMO_SPECS_PER_FRAME table entries per frame. For each held spec,
// set its ammo type to the max (pinned SET). Ammo types repeat across specs; a repeat set is a
// harmless set to the same value.
GTAVI_SHARED void gtavi_worker_refill(gtavi_worker_mem* m) {
  if (!m->refill_active) {
    return;
  }
  const uint32_t* const specs = gtavi_firearm_specs;
  if (!GTAVI_NAT(m, HAS_PED_GOT_WEAPON) || !GTAVI_NAT(m, GET_PED_AMMO_TYPE_FROM_WEAPON) ||
      !GTAVI_NAT(m, GET_MAX_AMMO) || !GTAVI_NAT(m, SET_PED_AMMO_BY_TYPE) || !specs ||
      gtavi_firearm_spec_count <= 0) {
    m->refill_active = 0;
    m->refill_result = GTAVI_REFILL_R_NOT_READY;
    m->refill_tick = m->tick_count ? m->tick_count : 1u;
    return;
  }
  const gtavi_played_identity* const who = &m->played_identity;
  if (!who->coherent) {
    return;  // loading or unverified: resume next frame, on the same player
  }
  const uint64_t* const h = who->observed.h;
  if (who->observed.ped != m->refill_ped || h[0] != m->refill_h[0] || h[1] != m->refill_h[1]) {
    m->refill_active = 0;  // never finish a job on a replacement player
    m->refill_result = GTAVI_REFILL_R_CHANGED;
    m->refill_tick = m->tick_count ? m->tick_count : 1u;
    return;
  }
  for (int n = 0; n < GTAVI_AMMO_SPECS_PER_FRAME && m->refill_cursor < gtavi_firearm_spec_count;
       ++n) {
    const uint32_t spec = specs[m->refill_cursor++];
    if (!gtavi_has_spec(m, h, spec)) {
      continue;
    }
    m->refill_held++;
    const uint32_t type =
        (uint32_t)GTAVI_ECALL1(m, GET_PED_AMMO_TYPE_FROM_WEAPON, h, GTAVI_PLAIN, spec);
    if (!type) {
      continue;
    }
    m->refill_max_out = 0;
    const uint64_t out = (uint64_t)(uintptr_t)&m->refill_max_out;
    if (!gtavi_ret_bool(GTAVI_ECALL2(m, GET_MAX_AMMO, h, GTAVI_PLAIN, out, spec)) ||
        m->refill_max_out <= 0) {
      m->refill_failed++;
      continue;
    }
    GTAVI_ECALL3(m, SET_PED_AMMO_BY_TYPE, h, GTAVI_PINNED, type,
                 (uint64_t)(uint32_t)m->refill_max_out, GTAVI_AMMO_SET_REASON);
    m->refill_set++;
  }
  if (m->refill_cursor >= gtavi_firearm_spec_count) {
    m->refill_active = 0;
    if (m->refill_failed) {
      m->refill_result = m->refill_set ? GTAVI_REFILL_R_PARTIAL : GTAVI_REFILL_R_UNREAD;
    } else {
      m->refill_result = m->refill_set ? GTAVI_REFILL_R_DONE : GTAVI_REFILL_R_NONE_HELD;
    }
    m->refill_tick = m->tick_count ? m->tick_count : 1u;
  }
}

GTAVI_SHARED uint32_t gtavi_loadout_probe(uint32_t lo) {
  const uint32_t* const probes = gtavi_loadout_probes;
  for (int32_t i = 0; probes && gtavi_loadouts && i < gtavi_loadout_count; ++i) {
    if (gtavi_loadouts[i] == lo) {
      return probes[i];
    }
  }
  return 0;
}

GTAVI_SHARED void gtavi_weapon_refill_drop(gtavi_worker_mem* m) {
  m->refill_active = 0;
}
