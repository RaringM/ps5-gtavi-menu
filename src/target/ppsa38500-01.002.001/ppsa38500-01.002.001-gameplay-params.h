// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// The addresses, offsets and hashes of GTA VI PPSA38500 01.002.001 that the features use, from
// decoded instructions and shipped data. Live = linked + 0x400000.
//
// "Plain" means no dependency on the calling script was found. An owner-keyed native uses the
// calling script's identity. A pinned call uses a fixed script, sometimes as a precaution even
// for a plain native. "Stock" refers to the game's own scripts. A cell is a 64-bit argument or
// result. {ped(2), bool} takes two cells for the handle and one for the flag.

// Local player CPed pointer: CPed* p = *(void**)GTAVI_PLAYER_PED_GLOBAL_LIVE (null = not ready,
// e.g. loading / cutscene).
#define GTAVI_PLAYER_PED_GLOBAL_LIVE 0x0e0dbcb0ull

// GET_PLAYER_PED {player} -> handle(2). For player 0 it returns the same handle as PLAYER_PED_ID,
// whose wrapper carries the menu's frame hook. (The transposed 0x070c7270 is mid-function.)
#define GTAVI_GET_PLAYER_PED_LIVE 0x0707c270ull  // hash 0x2dfe46c8d8a0daa1

// CEntity layout, corroborated from GET_ENTITY_COORDS (0x06b5d2e0) and the GUID maker.
#define GTAVI_ENTITY_TYPE_OFFSET 0x30u       // entity-type byte
#define GTAVI_ENTITY_POS_OFFSET 0x70u        // packed matrix translation (raw float row read here)
#define GTAVI_ENTITY_TYPE_PED 3              // [+0x30] value for a ped (2 = vehicle, 4 = object)

// Invincibility: {ped(2), bool}. On a ped both add a reversible invincibility "reason" (ids 6 and
// 1, tag 0x48391b87).
#define GTAVI_SET_PLAYER_INVINCIBLE_LIVE 0x06fba9d0ull  // hash 0x3cdc5451252f7504
#define GTAVI_SET_ENTITY_INVINCIBLE_LIVE 0x06f63a70ull  // hash 0x3bd903475a3c78c9

// handle -> CEntity* resolver (spinlocked entity-pool lookup); rdi = &16-byte handle, returns
// CEntity* in rax (0 on miss).
#define GTAVI_ENTITY_RESOLVER_LIVE 0x00accc70ull

// Current-script TLS slot (decoded from 0x00161a70, the owner-id function the invincibility reason
// add 0x03700070 / remove 0x036d2390 both use): holder = *(fs:[0] - 0x180); holder[1] = current
// script thread (0 => no script, owner id 0); thread+0x350 = script id, validated against the
// script-thread map at live 0x0e946310 (linked 0x0e546310). Reasons are keyed by (owner, tag
// 0x48391b87); add is a set insert (re-adding a key is a no-op).
#define GTAVI_SCRIPT_TLS_HOLDER_OFFSET 0x180u
// Script thread fields used by 0x00161a70: state byte (7 = not running -> owner 0) and the script
// id that becomes the reason owner. States 1 to 3 belong to a script that can run; one whose body
// returned goes to 4, one that was killed to 5, then 6 and 7, and never back under the same id
// (0x8a8b78d, 0x8a8d130). The sweep 0x6e54100 takes back everything a script set, once, when it
// finds it in 4 to 6, and marks it cleaned. It passes over a script in 4 that asked to be kept
// (0x6ae5050): that one still owns what it set. The game shows 3 while it calls one function of a
// script in 4 (0x124f71d). The thread map (linked 0x0e546310) holds a u32 power-of-two capacity,
// entries at +8 of {u32 id; thread* at +8}, and a lock at 0x0e546360.
#define GTAVI_SCRIPT_THREAD_STATE_OFFSET 0x34cu
#define GTAVI_SCRIPT_THREAD_STATE_FINISHED 4u
#define GTAVI_SCRIPT_THREAD_STATE_DEAD 7u
#define GTAVI_SCRIPT_THREAD_ID_OFFSET 0x350u
#define GTAVI_SCRIPT_THREAD_FLAGS_OFFSET 0x3b4u
#define GTAVI_SCRIPT_THREAD_FLAG_KEPT 4u
#define GTAVI_SCRIPT_THREAD_FLAG_CLEANED 8u

// These calls are plain. Freeze Time pins PAUSE_CLOCK on both enable and release.
//   SET_CLOCK_TIME   cells {hour 0-23, minute 0-59, second 0-59, fireEvent=0}, argc 4, one-shot
//   GET_CLOCK_HOURS  argc 0, 1 return cell
//   SET_WEATHER_TYPE cells {type hash, now=1, persist=1, overtime=0, f32 seconds=0, 0, 1}, argc 7
//   CLEAR_WEATHER_TYPE_PERSIST argc 0: returns weather to the natural schedule (may complete only
//   after a transition; read back the persist index, -1 = none).
#define GTAVI_SET_CLOCK_TIME_LIVE 0x06f144d0ull  // hash 0x04d21127c5ad3a60
#define GTAVI_GET_CLOCK_HOURS_LIVE 0x06f14800ull  // hash 0x3d4e6e6637d30df7
#define GTAVI_SET_WEATHER_TYPE_LIVE 0x06fc52e0ull  // hash 0x01f6a4a5a6e8b0e5
#define GTAVI_CLEAR_WEATHER_TYPE_PERSIST_LIVE 0x06fcc050ull  // hash 0xece1b51627a201a3
#define GTAVI_WEATHER_PERSIST_INDEX_LIVE 0x0db96d4cull  // int32 readback, -1 = no persisted weather
// Clock minutes: GET_CLOCK_MINUTES argc 0, 1 return cell (sign-extended 0x0dcec6e4 linked); plain
// (no script lookup). 337 stock calls.
#define GTAVI_GET_CLOCK_MINUTES_LIVE 0x06f14e10ull  // hash 0x47dc2440b1e9ddce

// Game help-text popup (derived from five stock callers).
// help(hud, const char* utf8) posts a self-expiring help message (~0.72 s per word); the text is
// copied, so it need only live for the call. It dereferences the HUD object and the help-history
// pointer WITHOUT null checks, and the guard byte is a static-init guard (nonzero = initialized;
// never run the init ourselves). Not owner-keyed.
#define GTAVI_HELP_TEXT_FN_LIVE 0x05712040ull
#define GTAVI_HUD_OBJECT_PTR_LIVE 0x0b3b1b18ull    // void* global (0 until the HUD exists)
#define GTAVI_HUD_INIT_GUARD_LIVE 0x0b3a9500ull    // u8 static-init guard (gate on != 0)
#define GTAVI_HELP_HISTORY_PTR_LIVE 0x0c71fcc0ull  // void* global (gate on != 0)

// Vectors are 2 cells {x,y},{z,0}.
// Never Wanted: plain. CLEAR draws from a message pool and traps (int 0x41) when it is exhausted:
// call it only when the level is > 0, rate-limited.
#define GTAVI_GET_PLAYER_WANTED_LEVEL_LIVE 0x06fb9b40ull    // hash 0xf6740262543acd06
// GET_PLAYER_WANTED_LEVEL returns zero when this player component is missing.
#define GTAVI_WANTED_PLAYER_COMP_LIVE 0x01a37050ull
#define GTAVI_CLEAR_PLAYER_WANTED_LEVEL_LIVE 0x06fbad60ull  // hash 0x6d738559b1b46693
#define GTAVI_SET_MAX_WANTED_LEVEL_LIVE 0x06fbbea0ull       // hash 0x11dc91e6d75b42d3
#define GTAVI_GET_MAX_WANTED_LEVEL_LIVE 0x06fbbb20ull       // hash 0x1d4867b52fb3052e
// Set Wanted Level: {ped(2), level}; 15 stock calls with levels 1-5. Levels above the max raise the
// global max permanently (the worker refuses them); level 0 is never passed.
#define GTAVI_SET_PLAYER_WANTED_LEVEL_LIVE 0x06fb9f60ull    // hash 0x88c97e5e37d82c5f
// Infinite Ammo: {handle, bool} argc 3; set semantics, not owner-keyed; one call with 0 releases.
#define GTAVI_SET_PED_INFINITE_AMMO_CLIP_LIVE 0x07183800ull  // hash 0x494358be0455e1f9
// Teleport to Waypoint. START_PLAYER_TELEPORT IS keyed to the calling script (records its id;
// teardown cleans up) -> call it with the home thread pinned. The waypoint natives read
// *GTAVI_WAYPOINT_STATE_PTR and the HUD guard without null checks -> gate on both.
#define GTAVI_IS_WAYPOINT_ACTIVE_LIVE 0x07115650ull         // hash 0x3954a11bdfd4e440
#define GTAVI_GET_WAYPOINT_COORDS_LIVE 0x07116cb0ull        // hash 0x3c0878c4d64cf2f8
#define GTAVI_GET_GROUND_Z_AND_NORMAL_LIVE 0x06fcfe30ull    // hash 0x9ce61954d5d63565
#define GTAVI_START_PLAYER_TELEPORT_LIVE 0x0707e770ull      // hash 0xa12259a42077dd3a
#define GTAVI_UPDATE_PLAYER_TELEPORT_LIVE 0x0707fbb0ull     // hash 0x8d34043e3c6231b9
#define GTAVI_STOP_PLAYER_TELEPORT_LIVE 0x0707df20ull       // hash 0xb99fe417f7a7479e
#define GTAVI_IS_PLAYER_TELEPORT_ACTIVE_LIVE 0x07080ee0ull  // hash 0x787c014af7a11514
// {vec3(2), f32* height} -> bool: water lies over the ground found below the point, or there is
// water and no ground. A bridge over water is 0. Plain.
#define GTAVI_GET_WATER_HEIGHT_LIVE 0x071731e0ull           // hash 0xd77ec09603574dc0
#define GTAVI_SET_ENTITY_COORDS_LIVE 0x06f5e540ull          // hash 0xf9f5fd94f97bc258
#define GTAVI_GET_ENTITY_COORDS_LIVE 0x06f5d2e0ull          // hash 0x6c660bb25792a0f9
#define GTAVI_GET_VEHICLE_PED_IS_USING_LIVE 0x06eeeb50ull   // hash 0xe5d157829f6b52fe
#define GTAVI_WAYPOINT_STATE_PTR_LIVE 0x0b3ab588ull         // void* global the waypoint natives read
// Teleport screen fade. The fade-out and fade-in are owner-keyed (pinned); the queries are plain.
// The names are descriptions.
#define GTAVI_SCREEN_FADE_OUT_KEYED_LIVE 0x06f197f0ull  // hash 0xf9d89f596fc8a650
#define GTAVI_SCREEN_FADE_IN_KEYED_LIVE 0x06f19b50ull   // hash 0x4ceedcc24aa10604
#define GTAVI_IS_SCREEN_FADED_IN_LIVE 0x06f19920ull     // hash 0x0430b50dc8065bd9
#define GTAVI_IS_SCREEN_FADED_OUT_LIVE 0x06f19d60ull    // hash 0x20d007b80ab8d37f
#define GTAVI_IS_SCREEN_FADING_IN_LIVE 0x06f19db0ull    // hash 0x005d10dbf313339c
#define GTAVI_FADE_MANAGER_PTR_LIVE 0x0c754c48ull       // the fade manager pointer (0 = none)
// Teleport to Objective. GET_BLIP_COORDS {handle} -> 2 return cells (16 bytes: x,y | z,w) from the
// blip's position source, zero for a stale handle; plain, but it runs the HUD static init when the
// HUD guard is 0 (gate on it, like the waypoints).
#define GTAVI_GET_BLIP_COORDS_LIVE 0x071147a0ull  // hash 0x684259fcdfe3ce68
// The blip pool every blip native resolves a handle through (decoded from GET_BLIP_COORDS
// 0x06d147a0 and _BLIP_SET_STYLE 0x06d13bc0): *ptr -> {u8* base +0, u32 stride +8, u32 count +0xc,
// u32* gen +0x20, u32 in-use mask +0x28}. A handle h is valid when (h >> 8) < count, the top byte
// of gen[h >> 8] equals (h & 0x7f) and (gen & mask) == mask; the natives skip a set byte +0x14a.
#define GTAVI_BLIP_POOL_PTR_LIVE 0x0eb69488ull  // linked 0x0e769488
#define GTAVI_BLIP_DISABLED_OFFSET 0x14au       // u8: nonzero = the natives treat the blip as gone
#define GTAVI_BLIP_HANDLE_OFFSET 0x140u         // u32: the entry's own handle (0x06e4e21c)
#define GTAVI_BLIP_STYLE_COUNT_OFFSET 0x44u     // u32: style list length (0x08c67a21)
#define GTAVI_BLIP_STYLE_LIST_OFFSET 0x48u      // u32*: style hashes (0x08c67a2c)
#define GTAVI_BLIP_LABEL_HASH_OFFSET 0xc8u      // u32: resolved label key read by the pause legend
#define GTAVI_BLIP_STYLE_OBJECTIVE 0x1857a152u  // joaat("blip_style_objective"), 6 stock uses
// Saved location names: GET_STREET_NAME_AT_COORD {vec(2), u32* street, u32* crossing}, void, plain;
// writes the road number only when a path node is found (pre-zero the outputs). 3 stock calls.
#define GTAVI_GET_STREET_NAME_AT_COORD_LIVE 0x070db5f0ull  // hash 0x4b3e1b3fd14bef8d
// Vehicle status readouts: entity handle -> f32, plain calls. Stock scripts compare engine and body
// health with 0..1 fractions and set them to 1.0 (normalized on this build, read from the scripts).
// Speed: stock thresholds 3, 5, 10, 35 fit m/s (a lead, not verified).
#define GTAVI_GET_ENTITY_SPEED_LIVE 0x06f5c270ull           // hash 0x5acc207e04945aef
// Invisible: {entity(2), bool}; the setter calls the script owner lookup at depth 0 (owner-keyed, like
// invincibility), so apply and release both run pinned. The getter is plain (308 stock calls).
#define GTAVI_SET_ENTITY_VISIBLE_LIVE 0x06f60110ull         // hash 0x37b27ed0e86b4b03
// World: Slow Motion and Traffic Density, both plain. SET_TIME_SCALE(f32): stock 1.0 (140 calls),
// 0.5, 0.4, 0.1. The density multiplier lasts one frame (stock 0, 0.75, 0.5, 0.2), so it is re-sent
// while on. Engine text lookup: const char* (uint64_t* ctx, u32 hash). ctx = 0xffffffff00000000
// fresh each call; returns a borrowed string ("" on a miss) under the text-store mutex it takes
// itself.
#define GTAVI_TEXT_LOOKUP_LIVE 0x03d1dc90ull  // linked 0x0391dc90
// const u32* (u32 road): the text label of a road number, 0 for an unknown one. The numbers of
// GET_STREET_NAME_AT_COORD are not text labels. Only reads, takes no lock and makes no call. The
// game fills the list at the first start of the world, not at the load of a save.
#define GTAVI_STREET_LABEL_FN_LIVE 0x0384e150ull  // linked 0x0344e150
// u32: the language the loaded text tables are in (joaat of "en", "fr", "es-mx" ...). The game
// writes it after it has dropped the old tables. The language native (hash 0x397ca033246e825a)
// answers with the chosen language, which can change before the tables do.
#define GTAVI_TEXT_LANGUAGE_ADDR_LIVE 0x0eb6b358ull  // linked 0x0e76b358
// Full Clear Wanted. All plain. The HUD's red stars are the law HUD script's heat state, held while
// the player is "known to police" (15FA506F); CLEAR never removes those records, 86C2F731 does (the
// script's own heat clear).
#define GTAVI_LAW_INCIDENT_ID_LIVE 0x06fbdf40ull        // hash 0xc6083b9eaaa46238 (ped(2), key, incl) -> id|-1
#define GTAVI_DELETE_INCIDENT_LIVE 0x06fc4c80ull        // hash 0x9551f511a302f0f2 (id)
#define GTAVI_LAW_KNOWLEDGE_REMOVE_LIVE 0x06f95900ull   // hash 0x86c2f731ea528e4d (ent(2), kind, ped(2))
#define GTAVI_LAW_KNOWLEDGE_QUERY_LIVE 0x06f96240ull    // hash 0x15fa506ff1ba23ff (ent(2), kind, ped(2), pos)
#define GTAVI_LAW_RECORD_RESET_LIVE 0x06fc07a0ull       // hash 0xde5e897c76041647 (ped(2), which)
#define GTAVI_IS_LAW_INCIDENT_ACTIVE_LIVE 0x06fbb1d0ull // hash 0xea75345552bfe39c (ped(2), key, incl)
// Wanted State readout. Both plain (native mutex only) and read-only, with the same slot and flag
// test as IS_LAW_INCIDENT_ACTIVE (no incident = 0): the phase is the incident's i32 +0xb21c (stock
// compares it with 1, 3, 5, 0, 4, 6; meaning per value not established), the second its f32 +0xacb0
// (the scripts' name for it says time since last seen; units not established). Telemetry only.
//
// The incident's update (0x02952f17) writes 0 to that float while the phase is below 2: it reads 0
// with an officer in sight, and only a later phase lets it run.
#define GTAVI_LAW_INCIDENT_PHASE_LIVE 0x06fba130ull     // hash 0x336ff3b161b9577a (ped(2), key, incl) -> i32
#define GTAVI_LAW_TIME_SINCE_SEEN_LIVE 0x06fc1620ull    // hash 0xe206f7aa8e825dd7 (ped(2), key, incl) -> f32
// Wanted incident escape time. All plain (native mutex only), keyed by the incident id from
// LAW_INCIDENT_ID(ped, 0, 0); an id with no live incident writes nothing and reads -2. The last
// cell of each is "also act on a flagged incident": stock always passes 0. Set stores the override
// (-1 = the countdown never runs out, -2 = the default); a new incident starts at the default.
// Reset returns the override it replaced (else the default duration), or -2 when nothing was reset.
// Get returns the running duration, which takes the override only once evasion starts.
#define GTAVI_LAW_SET_ESCAPE_TIME_LIVE 0x06fc0fa0ull    // hash 0xf1da91bc5bd3e664 (id, ms, incl)
#define GTAVI_LAW_RESET_ESCAPE_TIME_LIVE 0x06fc19e0ull  // hash 0xe6a54fa37ebeeff1 (id, incl) -> i32
#define GTAVI_LAW_GET_ESCAPE_TIME_LIVE 0x06fc0c20ull    // hash 0xb26ad661dc03cfb8 (id, incl) -> i32
#define GTAVI_SET_TIME_SCALE_LIVE 0x06fc4840ull             // hash 0xaf7ab7a9697d509f
#define GTAVI_SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME_LIVE 0x071c3b10ull  // hash 0x03d84ecc9f9c8b14
// Pedestrian Density: the ambient and scenario ped multipliers, same shape as the vehicle one (1
// cell f32, plain: native mutex only; stock 29 and 14 calls with 0, 0.2, 0.5, 0.65, sent each
// frame).
#define GTAVI_SET_AMBIENT_PED_DENSITY_MULTIPLIER_THIS_FRAME_LIVE 0x0706a230ull   // hash 0x1df591da54f2aac0
#define GTAVI_SET_SCENARIO_PED_DENSITY_MULTIPLIER_THIS_FRAME_LIVE 0x0706abe0ull  // hash 0x5e3fc76785aa9ebc
// Crowd Panic (decoded handlers linked 0x6bc04f0 / 0x6bc29e0): {ped(2)} under the native mutex only
// (plain); the ped passes the class check 0x94821659, then the handler ORs bit 2 (all) or bit 0
// (neutral) into byte +0x14 of the ped's component (slot 0x4a, lookup 0x27626b0). Nothing else is
// read or written. Stock: 10 scripts pass PLAYER_PED_ID() from their update paths; no native clears
// the bits, so the game resets them itself (frame lifetime not decoded). "Neutral" (Bystanders) is
// from the native name only. Sent every frame from the worker, it made nobody flee in either mode,
// so the row is behind GTAVI_ARM_DIAG_PANIC. Open: the consumer of +0x14 and when the bits clear.
#define GTAVI_SET_ALL_RANDOM_PEDS_FLEE_THIS_FRAME_LIVE 0x06fc04f0ull  // hash 0xd0e214f52a3e6759
#define GTAVI_SET_ALL_NEUTRAL_RANDOM_PEDS_FLEE_THIS_FRAME_LIVE 0x06fc29e0ull  // hash 0x8192c08de98ad255
// Delete Spawned Vehicle: the stock idiom is SET_ENTITY_AS_MISSION_ENTITY(entity(2), 1, 1) (1,042 of
// 1,297 calls) then DELETE_VEHICLE(&handle) (1 cell: a pointer to the 2-cell handle); both reach the
// script handler (owner-keyed), so both run pinned. DOES_ENTITY_EXIST is plain (16,199 calls).
#define GTAVI_SET_ENTITY_AS_MISSION_ENTITY_LIVE 0x06f6b500ull  // hash 0xf7d1a79123e63d77
#define GTAVI_DELETE_VEHICLE_LIVE 0x07192340ull                // hash 0x73b58f071df56f62
// The stock release of a claimed vehicle: &handle -> 0, pinned; it returns early on an empty or
// unresolvable handle.
#define GTAVI_SET_VEHICLE_AS_NO_LONGER_NEEDED_LIVE 0x06f6c6d0ull  // hash 0xbe729dc69d64058b
#define GTAVI_DOES_ENTITY_EXIST_LIVE 0x06f5d230ull             // hash 0xd1f0e9882bd42914
#define GTAVI_IS_ENTITY_VISIBLE_LIVE 0x06f5e3a0ull          // hash 0x805bfb3500369134
#define GTAVI_GET_VEHICLE_ENGINE_HEALTH_LIVE 0x071a5580ull  // hash 0xbc4ddf7e6f240053
#define GTAVI_GET_VEHICLE_BODY_HEALTH_LIVE 0x0719f5f0ull    // hash 0x81cc3e91bdeec47a

// Vehicle maintenance. {vehicle handle(2)}, argc 2, no return. Both resolve the handle (0x006ccc70)
// and check the vehicle class 0xf820aaa9; anything else is a silent no-op. Not owner-keyed (no
// 0x161a70 / 0x28d14d0 within depth 6).
#define GTAVI_SET_VEHICLE_FIXED_LIVE 0x07195430ull  // hash 0x562e51a9867eed7d
#define GTAVI_WASH_VEHICLE_LIVE 0x07191510ull       // hash 0x64f3f1110638a77e (unnamed; dirt reset)
// Model streaming. Models are full 64-bit IDs in one cell. REQUEST_MODEL registers the request in
// the CURRENT script's resource list (0x28d14d0) and the release removes it under the current
// script (0x161a70 / 0x28d14d0), so both run with the home thread pinned. Readiness is the one-cell
// predicate (low byte); the catalog's HAS_MODEL_LOADED hash 0x8d3bf9249a7145ee returns a VM Task
// and is NOT used.
#define GTAVI_REQUEST_MODEL_LIVE 0x070d1e10ull         // hash 0x9db903cf05d701c5
#define GTAVI_IS_MODEL_LOADED_LIVE 0x070d0cd0ull       // hash 0x622a2e49ed7c4747
#define GTAVI_RELEASE_MODEL_LIVE 0x070d6590ull         // hash 0xd742b065b5269106
#define GTAVI_IS_MODEL_IN_CDIMAGE_LIVE 0x070d16b0ull   // hash 0x8e930071290c4928
#define GTAVI_IS_MODEL_A_VEHICLE_LIVE 0x070d29b0ull    // hash 0xd21824f5cab09d98
// Self actions (stock declarations name all three). Not owner-keyed. Health is an absolute value
// exposed as an int; the catalog's SET_ENTITY_HEALTH / GET_PED_MAX_HEALTH hashes 0x3f1794613c2b48ab
// / 0x49ec11aa34bd501d act on STAMINA and are not used.
// Heal = the stock idiom SET_ENTITY_HEALTH {ped(2), GET_PED_MAX_HEALTH(ped), 0, 0, 1, 1}, argc 7.
#define GTAVI_SET_ENTITY_HEALTH_LIVE 0x06f5e690ull     // hash 0x742054ea53d89812
#define GTAVI_GET_ENTITY_HEALTH_LIVE 0x06f5d3f0ull     // hash 0x158c3f087dc97878
#define GTAVI_GET_PED_MAX_HEALTH_LIVE 0x0703c8e0ull    // hash 0x17cdb10cb8ff5be9
// Weapons: loadout give REPLACES the ped's weapons and ammo (destructive; the menu asks to
// confirm). Refill = per held WEAPONSPEC: type + max, then SET_PED_AMMO_BY_TYPE (pinned: its
// abort path reads the script holder without a holder[1] check).
#define GTAVI_HAS_PED_GOT_WEAPON_LIVE 0x071791b0ull             // hash 0x770bd74372134fd0
#define GTAVI_GET_PED_AMMO_TYPE_FROM_WEAPON_LIVE 0x07186020ull  // hash 0xcd94608b80152c74
#define GTAVI_GET_MAX_AMMO_LIVE 0x07177200ull                   // hash 0x85df36cc23e9edd3
#define GTAVI_SET_PED_AMMO_BY_TYPE_LIVE 0x0717a720ull           // hash 0xee189281a02e1e0f
#define GTAVI_GIVE_WEAPON_COLLECTION_LIVE 0x0717a0b0ull         // hash 0x338da2fb7665fb50
#define GTAVI_AMMO_SET_REASON 0x4eb1d11au                       // stock SET_PED_AMMO_BY_TYPE reason
// Self: armour slots 0-5 (unnamed pair; stock reads each slot then writes it back), stamina,
// breath (max time underwater; -1 = default), ragdoll (pinned: reaches an inline holder read),
// and the heal-state getter, a byte the game keeps per ped: 0 well, 5 and 6 dead (6 also when there
// is no such ped).
#define GTAVI_ARMOUR_CAPACITY_LIVE 0x0704b4a0ull               // hash 0x9b2b5774602469a3
#define GTAVI_SET_ARMOUR_SLOT_LIVE 0x07043ac0ull               // hash 0xc3357af4a6e5dec9
#define GTAVI_RESTORE_PED_STAMINA_LIVE 0x07041890ull           // hash 0x76405de098a97f2f
#define GTAVI_SET_PED_MAX_TIME_UNDERWATER_LIVE 0x070534c0ull    // hash 0xd7261add945bd73a
// Dive gauge: two unnamed plain readers of the ped's breath component {ped} -> f32. Remaining =
// effective capacity minus the stored consumed amount (no clamp); used = that stored amount. Both
// return 0 for a missing actor or component; the stock caller takes a positive used amount as the
// underwater branch. Units are not established (no seconds claimed).
#define GTAVI_PED_BREATH_REMAINING_LIVE 0x07060140ull  // hash 0x25e96f6f9c85ba19: 2 -> 1, plain
#define GTAVI_PED_BREATH_USED_LIVE 0x07054380ull       // hash 0x086f818a033cb95f: 2 -> 1, plain
#define GTAVI_SET_PED_CAN_RAGDOLL_LIVE 0x0703ed40ull            // hash 0xa95ab1d54ed7c88f
#define GTAVI_HEAL_STATE_LIVE 0x070406b0ull                    // hash 0x7b4746ad264ef619

// Native HUD presenter hook. The movie object's OnAcquire is vtable 0x0a6cafb0 slot 8 = entry
// 0x0a6caff0 (RELRO; written with the same kernel path as the pad GOT). The loader refuses unless
// the entry holds the original.
#define GTAVI_HUD_ONACQUIRE_SLOT_LIVE 0x0a6caff0ull
#define GTAVI_HUD_ONACQUIRE_ORIG_LIVE 0x01b53b30ull
#define GTAVI_HUD_MOVIE_VTABLE_LIVE 0x0a6cafb0ull
// The main HUD's window (src/loader/arm/hud_movie.h). It is one of a row of window objects the game
// builds at fixed addresses, each with an id of its own; loading the HUD puts the main layout into
// this one. A window lists its layouts (count, then a pointer to 40-byte entries that begin with
// the layout's id) and points at the movie it shows. The layout's id is the hash of its path in the
// game's UI archive, "hud/screens/hud"; the view that file describes is called MV_HUD.
#define GTAVI_HUD_WINDOW_LIVE 0x0b396940ull
#define GTAVI_HUD_WINDOW_ID 0x99deb9c4u
#define GTAVI_HUD_WINDOW_ID_OFF 0x14cu
#define GTAVI_HUD_WINDOW_LAYOUT_COUNT_OFF 0xba4u
#define GTAVI_HUD_WINDOW_LAYOUTS_OFF 0xba8u
#define GTAVI_HUD_WINDOW_MOVIE_OFF 0x1348u
#define GTAVI_HUD_LAYOUT_STRIDE 0x28u
#define GTAVI_HUD_LAYOUT_MAIN 0x546f6afeu
// A movie object points at a small record of its file, which begins with the hash of the file's
// name. Several layouts are made from the file "hud", so the file alone does not name the HUD.
#define GTAVI_MOVIE_FILE_OFF 0xb0u
#define GTAVI_HUD_MOVIE_FILE_HUD 0x944fa9d9u  // joaat("hud")
// The movie object's holder, and from there the movie's root, which points back at the holder. The
// game reads the kind before it calls into a root: 2 is a movie of the sort the HUD is.
#define GTAVI_MOVIE_HOLDER_OFF 0xc0u
#define GTAVI_HOLDER_MOVIE_ROOT_OFF 0x18u
#define GTAVI_MOVIE_KIND_OFF 0x20u
#define GTAVI_MOVIE_HOLDER_BACK_OFF 0x10u
// The constructor numbers the movie objects from one counter, so no two carry the same number.
#define GTAVI_MOVIE_ID_OFF 0xc8u
#define GTAVI_GAME_TIMER_MS_LIVE 0x0eb99610ull  // u32 ms (hardware-observed)
#define GTAVI_FRAME_COUNT_LIVE 0x0eb99614ull    // GET_FRAME_COUNT global (hardware-observed)
// In free roam the player's weapons live in a persistent per-character inventory (0xC0000002/3/4);
// a stock mission may switch the player to a mission inventory (ids 0xC0000006-8), asynchronously:
// PENDING while the switch is under way, PLAYER_IN once it holds.
#define GTAVI_MISSION_INVENTORY_PENDING_LIVE 0x06febe30ull        // hash 0xfcb571b66b36854d
#define GTAVI_PLAYER_IN_MISSION_INVENTORY_LIVE 0x06fde670ull      // hash 0xfdf92e7c584eed5a
#define GTAVI_SPEC_PISTOL_MILITARY_DEFAULT 0x362c337eu  // LO_INT_CHASE_JASON's loadout entry names it
// GFx engine entry points for the presenter and the HUD probe.
#define GTAVI_SF_FN_CREATE_LIVE 0x0214f9b0ull
#define GTAVI_SF_FN_SET_LIVE 0x0214c170ull
#define GTAVI_SF_FN_GET_LIVE 0x02149810ull
#define GTAVI_SF_FN_INVOKE_LIVE 0x021516d0ull
#define GTAVI_SF_FN_FIND_LIVE 0x091df110ull
#define GTAVI_SF_FN_RELEASE_LIVE 0x021513d0ull
// The HUD probe's text field (GTAVI_ARM_HUD_PROBE), in frames after its creation: moved after 10 s
// and removed after 60 s at 30 fps.
#define GTAVI_S2_MOVE_FRAMES 300u
#define GTAVI_S2_REMOVE_FRAMES 1800u
#define GTAVI_S2_MOVE_DY 200
// Its layout mode (mode 3) stays until the release removes it (0 = no timeout).
#define GTAVI_S3_MOVE_FRAMES 300u
#define GTAVI_S3_REMOVE_FRAMES 0u
#define GTAVI_S3_MOVE_DY 200
// The panel is suspended after this many consecutive HUD acquires on one frame key (a paused game
// keeps acquiring while the frame counter is frozen; normal play is about 13 per frame).
#define GTAVI_S4_PAUSE_HIDE_CALLS 64u
// Pad hook: consecutive pad reads with no worker tick before the menu's suppression is lifted
// (a paused game keeps reading the pad while the script thread is stopped). The worker ticks once
// per frame, so in play the count never passes a few reads.
#define GTAVI_PAD_STALL_READS 30u
// GET_ENTITY_MODEL {ent(2)} -> the full 64-bit model ID (declared by name in stock scripts); not
// owner-keyed. Story player models (names: metapeds_player in packs_concat.rpf).
#define GTAVI_GET_ENTITY_MODEL_LIVE 0x06f5c1a0ull  // hash 0x6def2c9a2589560c
#define GTAVI_MODEL_LUCIA 0x6b13b6b43f959856ull    // player_story000_00
#define GTAVI_MODEL_JASON 0xfbf1dae41545b75dull    // player_story000_01
// Inventory id of a ped's current inventory: no pinning, no script lookup.
#define GTAVI_INVENTORY_GET_INVENTORY_ID_FROM_PED_LIVE 0x06fe1040ull  // hash 0x5c09919cec2dcb5d
// Probe specs for HAS_PED_GOT_WEAPON (joaat of spec names the Progress dataset lists).
#define GTAVI_SPEC_PISTOL_POLYMER_DEFAULT 0x5875b5dcu
#define GTAVI_SPEC_AUTORIFLE_CARBINE_DEFAULT 0x298d4e30u
#define GTAVI_SPEC_TACRIFLE_MARKSMAN_ADV 0xcf339c0du
#define GTAVI_SPEC_SNIPER_SERVICE_DEFAULT 0x2f824957u
#define GTAVI_SPEC_AUTORIFLE_SPECIAL_DEFAULT 0xb371b958u
// Queued heal: heal state 5 = dead (never healed); other non-zero states are transient (1 read for
// ~15 s after damage) and a heal waits for them to clear.
#define GTAVI_HEAL_STATE_DOWNED 5
#define GTAVI_HEAL_POLL_PERIOD 15u
#define GTAVI_HEAL_WAIT_FRAMES 1800u
// Player: Clean (plain; stock form {ped(2)}).
#define GTAVI_CLEAR_PED_BLOOD_DAMAGE_LIVE 0x07043c40ull  // hash 0x5a5ba7e8701dd98a
#define GTAVI_CLEAR_PED_WETNESS_LIVE 0x0703c380ull       // hash 0x255bc181638df889
// Never Wanted layer: {ped(2), bool}; stock always passes 1 right after CLEAR_PLAYER_WANTED_LEVEL.
// The wrapper sets or clears bit 5 of [player info + 0x14] from the bool (decoded), so 0 releases.
#define GTAVI_SET_DISABLE_PLAYER_WANTED_LEVEL_LIVE 0x06fbf3e0ull  // hash 0xc6e004e4798b2ec7
// Vehicle (plain). ENGINE_ON {veh(2), on, instantly, disable_autostart}: stock on = (1,1,0) x1037,
// off = (0,1,0) x188. ON_GROUND_PROPERLY {veh(2), a, b, c} -> bool: stock (0,0,0) majority; true
// means a placement was queued, not that the vehicle was placed.
// DOORS_LOCKED {veh(2), state}: stock states 1, 2, 3, 5 (1 unlocked / 2 locked is a lead from the
// predecessor game). TYRES_CAN_BURST {veh(2), bool}. DIRT_LEVEL {veh(2), f32}: stock 1.0f and 0.
#define GTAVI_SET_VEHICLE_ENGINE_ON_LIVE 0x0719abf0ull            // hash 0x3465d18749b305eb
#define GTAVI_SET_VEHICLE_ON_GROUND_PROPERLY_LIVE 0x071b2690ull   // hash 0xfe1f80ad8d9cccda
// ENTITY_UPRIGHT_VALUE {ent(2)} -> f32: the z of the entity's up axis (1 upright, 0 on its side, -1
// upside down). ENTITY_ROTATION {ent(2), vec3(2), order, 0}: Euler angles in radians, stock order
// 2; the position stays. Both plain.
#define GTAVI_GET_ENTITY_UPRIGHT_VALUE_LIVE 0x06f65080ull         // hash 0xae9f3c41a9c67419
#define GTAVI_SET_ENTITY_ROTATION_LIVE 0x06f61090ull              // hash 0x0121bbe16337ceb2
#define GTAVI_SET_VEHICLE_DOORS_LOCKED_LIVE 0x071a3c20ull         // hash 0xf8a2aa2669087595
#define GTAVI_SET_VEHICLE_TYRES_CAN_BURST_LIVE 0x071aa5b0ull      // hash 0xcaef901a142f5b16
#define GTAVI_SET_VEHICLE_DIRT_LEVEL_LIVE 0x0719e2b0ull           // hash 0x116ea2f58a73cb9f
// World: PAUSE_CLOCK {bool, 0} (stock second cell always 0); PINNED (reaches script lookups).
#define GTAVI_PAUSE_CLOCK_LIVE 0x06f14210ull  // hash 0x6d40c881b2e5a6f3
// Teleport Forward: GET_ENTITY_FORWARD_VECTOR {ent(2)} -> vec (2 return cells), plain.
#define GTAVI_GET_ENTITY_FORWARD_VECTOR_LIVE 0x06f67370ull  // hash 0xa44f6468dbed263f
// Readings and vehicle-bound toggles: sample periods (frames).
#define GTAVI_READINGS_PERIOD 15u
#define GTAVI_VEH_ASSERT_PERIOD 30u
#define GTAVI_KEEP_CLEAN_PERIOD 60u
#define GTAVI_NW_DISABLE_PERIOD 30u
// Never Wanted: frames between wanted-level checks (CLEAR is pool-backed, only when level > 0) and
// between heat passes (law knowledge query; removal only when something is known). About 1 s at
// 30 fps; a multiple of the clear period.
#define GTAVI_NW_CLEAR_PERIOD 15u
#define GTAVI_NW_HEAT_PERIOD 30u
// Vehicle door lock states (stock values; meaning per the predecessor game's, unqualified).
#define GTAVI_DOORS_UNLOCKED 1u
#define GTAVI_DOORS_LOCKED 2u
// Saved locations: GET_ENTITY_HEADING {ent(2)} -> f32 radians (stock-declared, 794 calls), plain.
#define GTAVI_GET_ENTITY_HEADING_LIVE 0x06f5eaf0ull  // hash 0x91d0aaf83dcf226a
// Inventory reads. All plain. The two class predicates are unnamed in stock; the names are from
// reading their bodies.
#define GTAVI_INVENTORY_IS_CHARACTER_LIVE 0x06fe5bf0ull  // hash 0xdd3cedb4d0457edd
#define GTAVI_INVENTORY_IS_MISSION_LIVE 0x06fe65f0ull    // hash 0x4c1cedad1a068d83
#define GTAVI_INVENTORY_ITEM_COUNT_LIVE 0x06fe8950ull    // hash 0x0368842118780fa2
#define GTAVI_ITEMDATABASE_IS_KEY_VALID_LIVE 0x06fee5f0ull  // hash 0x77ccc02e92a2ae4e
#define GTAVI_ITEMDATABASE_GET_ITEM_PATHSET_LIVE 0x06ff73e0ull  // hash 0xcee738c70bbad317
#define GTAVI_INV_FAIL_VALUE_LIVE 0x0db96260ull  // u32: the submit/commit failure value
#define GTAVI_INV_TXN_SLOTS_LIVE 0x0c71d930ull   // 15 x {u32 inv, u32 pad, ptr txn}
#define GTAVI_INV_TXN_SLOT_COUNT 15
#define GTAVI_PATHSET_DEFAULT 0xe4df46d5u        // joaat("default")
// Persistent weapon give. The add-item submit {u32 inventory id, ptr op} -> 1 cell: a transaction
// id, or the u32 at GTAVI_INV_FAIL_VALUE_LIVE on refusal (plain; the worker pins it anyway, like
// SET_PED_AMMO_BY_TYPE). The op is a VM object: [[op]+0x10] must hold the add-item type hash, then
// a 72-byte payload from op+0x08 (worker_core.h).
#define GTAVI_INV_SUBMIT_ADD_OP_LIVE 0x06fdf4f0ull  // hash 0x89a26b655be4ee2c
#define GTAVI_VMTYPE_INV_ADD_ITEM_OP 0xd21b3990df027728ull  // [[op]+0x10] checked by the submit
#define GTAVI_INV_REASON_LOADOUT 0x066532ddu   // op +0x08: joaat("LOADOUT"), not in the refused set
#define GTAVI_INV_TAG_PROGRESSION 0xc5729763u  // op +0x10: the stock `progression` source tag
#define GTAVI_INV_CHAR_FIRST 0xc0000002u       // persistent character inventories 0xC0000002..4
#define GTAVI_INV_CHAR_LAST 0xc0000004u
#define GTAVI_INV_MISSION_FIRST 0xc0000006u  // mission inventories 0xC0000006..8 (always refused)
#define GTAVI_INV_MISSION_LAST 0xc0000008u
// Inventory item reads. All plain (the native mutex only). Cells, decoded from the wrappers:
//   ROOT_GUID      {u32 inv, i32 idx, ptr out16} -> 1/0: root [inv_obj+0x78+idx*8]; idx > 12 is
//                  refused but a negative idx is not (signed compare): pass only 0..12
//   CHILDREN_COUNT {u32 inv, ptr guid16, u32 slot} -> children of that item whose slot matches
//   ITEM_IN_SLOT   {u32 inv, ptr guid16, u32 slot, u32 index, ptr out64} -> 1/0 (out unchecked)
//   GUID_FROM_ITEMID {u32 inv, ptr parent16 or 0, u32 key, u32 slot (0 = any), ptr out16} -> 1/0
//   GET_ITEM       {u32 inv, ptr guid16, ptr out64, (unread)} -> 1/0
//   DEFAULT_SLOT   {u32 itemKey, u32 parentKey, (unread)} -> i32 slot or 0xA1212100 (sign-extended)
// A GUID is 16 bytes, 4 dwords {hi32(q0), lo32(q0), hi32(q1), lo32(q1)}; the item natives return 0
// for a GUID with a zero half. Item info: 64 bytes (worker_core_types.h GTAVI_INV_INFO_*); only the
// fields of a found item are written (the parent GUID only when the item has a parent), so zero it
// first. ROOT_GUID is our name. The slot names from save-garage are tentative: stock puts
// throwables in the slot labelled "unowned".
#define GTAVI_INVENTORY_GET_ROOT_GUID_LIVE 0x06fe4730ull           // hash 0x1cbf7518d855d957
#define GTAVI_INVENTORY_CHILDREN_IN_SLOT_COUNT_LIVE 0x06feb350ull  // hash 0x60c53abafcc11b47
#define GTAVI_INVENTORY_ITEM_IN_SLOT_LIVE 0x06fe5510ull            // hash 0x4da0a53541feda8e
#define GTAVI_INVENTORY_GUID_FROM_ITEMID_LIVE 0x06fec3f0ull        // hash 0xe7a37576779202c1
#define GTAVI_INVENTORY_GET_ITEM_LIVE 0x06fe48d0ull                // hash 0x3b546f7668ff1710
#define GTAVI_ITEMDATABASE_DEFAULT_ITEM_SLOT_LIVE 0x06ff8960ull    // hash 0xa827e8bd9bad4e2c
#define GTAVI_INV_ROOT_WEAPONS 1u  // root index of the weapon container (stock passes 1)
// Give into the inventory. Both plain (the native mutex only); the worker pins the retrieve, like
// the submit.
//   RETRIEVE_WEAPON {u32 inv, ptr guid16} -> i32: a transaction id when a location edit to that
//                   inventory was queued (applied later), 0 for every refusal. It checks no room.
//   WEAPON_HAS_ROOM {ped (2 cells), ptr guid16} -> 1/0: room in the record's weapon class; a failed
//                   lookup is 0 too, so it means "no room" only for a record GET_ITEM confirmed.
// The names are ours, from reading the wrappers.
#define GTAVI_INVENTORY_RETRIEVE_WEAPON_LIVE 0x0718c270ull  // hash 0xd7510256c5c1ae15
#define GTAVI_INVENTORY_WEAPON_HAS_ROOM_LIVE 0x07181020ull  // hash 0xd1850149dd0bae01
// Put away an owned weapon (unnamed in stock). Plain: no script lookup found within two call
// levels. Four stock calls in three files.
//   STOW_ITEM {u32 inv, ptr guid16} -> i32: a transaction id when the retrieve's location edit to
//             destination 0 (owned, not carried) was queued (applied later), 0 for an unknown
//             inventory, a null pointer, a zero GUID half, a GUID not in the map, a non-weapon or a
//             tool definition. The inventory is not checked to be the played character's. A
//             record in an unowned slot sent to destination 0 is destroyed: only owned-slot records
//             are ever asked. Game thread only, like every native.
#define GTAVI_INVENTORY_STOW_ITEM_LIVE 0x0717c6b0ull  // hash 0x3785b81de362c478
#define GTAVI_ITEM_WEAPON_CONTAINER 0x7a2bba25u  // item key `weapon_container`
#define GTAVI_SLOT_OWNED_WEAPONS 0x7a78c04du     // stock ownership slot (non-throwable placement)
#define GTAVI_SLOT_WEAPONS_ALT 0x1d2757a5u       // throwable placement (3rd-party: "unowned")
// joaat("slotid_unowned_weapons_0") = GTAVI_SLOT_WEAPONS_ALT; _1 is the second unowned slot the
// placement planner tries after it (the hash occurs 4 times in the ELF).
#define GTAVI_SLOT_UNOWNED_1 0x2ae8f328u
#define GTAVI_SLOT_NONE 0xa1212100u  // DEFAULT_SLOT's "no slot" / the "any" sentinel
// Inventory id -> object: every inventory native calls 0x1c681d0([0x0dcdbca8], id) (linked; e.g.
// ROOT_GUID at 0x6be4756/0x6be4767). That resolver locks reg+0x7800 and probes a Swiss table:
// u32 group count (a power of two) at reg+0x77c8, groups at [reg+0x77d0], 0x110 bytes each: 16
// control bytes, then 16 entries {u32 id, pad, ptr object}; h = murmur3 fmix32(id), tag h & 0x7f,
// first group (h >> 7) & (count - 1), linear group probing, a 0x80 control byte ends the probe.
// The worker reads it raw (no lock, bounded probes), never calls it.
#define GTAVI_INV_REGISTRY_PTR_LIVE 0x0e0dbca8ull  // linked 0x0dcdbca8: the registry object pointer
#define GTAVI_INV_REG_GROUPS_N_OFF 0x77c8u
#define GTAVI_INV_REG_GROUPS_OFF 0x77d0u
#define GTAVI_INV_REG_GROUP_SIZE 0x110u
// The registry's own lock, which the resolver brackets its probe with: the recursive enter/leave
// at linked 0x1050/0x1000 (the native mutex's pair) on reg+0x7800 (a 0x20-byte lock). Native
// wrappers take the native mutex first and then this one.
#define GTAVI_INV_REG_LOCK_OFF 0x7800u
#define GTAVI_INV_REG_LOCK_SIZE 0x20u
// The weapon item's vtable as stored at [item] (lea at linked 0x26a36b9 -> 0x0a393a20).
#define GTAVI_INV_WEAPON_ITEM_VTABLE_LIVE 0x0a793a20ull
// {ped(2), ptr out16, u32 ap 0..0x11, i32 alt} -> 1 when the attach point holds a weapon (the GUID
// is written only then: record +8, or +0x30 when alt). Plain (native mutex only), read-only.
#define GTAVI_GET_PED_WEAPON_GUID_AT_ATTACH_POINT_LIVE 0x0718ca90ull  // hash 0xa71add9a96d61dde
// Vehicle spawner. SET_PED_INTO_VEHICLE is the stock declaration {ped(2), veh(2), seat}; plain.
// (0xee3a097b6582f6eb / 0x06af1830, which a catalog lists under this name, is another native.)
#define GTAVI_SET_PED_INTO_VEHICLE_LIVE 0x06eed140ull  // hash 0x61e3f9c208a4f29d
#define GTAVI_VEH_POOL_PTR_LIVE 0x0dc27180ull   // *(pool*): vehicles (linked 0x0d827180)
#define GTAVI_VEH_CREATE_LIVE 0x071dd370ull     // linked 0x06ddd370: (req*, closures*, int*)
#define GTAVI_ENTITY_GUID_LIVE 0x00c962f0ull    // (ent*, u32 out[4], mode 2) -> 16-byte handle
#define GTAVI_NATIVE_LOCK_LIVE 0x00401050ull    // recursive native mutex enter (rdi = mutex)
#define GTAVI_NATIVE_UNLOCK_LIVE 0x00401000ull  // ... leave
#define GTAVI_NATIVE_MUTEX_LIVE 0x0eab6f10ull   // the mutex every native wrapper brackets (linked 0x0e6b6f10)
// Its layout (lock linked 0x1050, unlock 0x1000): a 16-byte {state, owner} pair updated by
// cmpxchg16b, owner at +0x08 = -1 when free, else the holder's thread id, which the lock reads from
// TLS at fs:0 - 0x10 once the TLS-ready byte at fs:0 - 0x08 is set. Used read-only, to defer the
// parts readbacks while another thread holds the mutex (which made ticks long).
#define GTAVI_NATIVE_MUTEX_OWNER_OFF 0x08u
#define GTAVI_TLS_THREAD_ID_NEG 0x10u
#define GTAVI_TLS_READY_NEG 0x08u
#define GTAVI_VEH_POOL_STRIDE 0x100u
#define GTAVI_VEH_POOL_OCCUPIED 0x1ffffu
// The slot word: bits 0-16 the occupied mark (else the next free slot), bits 17-26 a generation.
// Freeing a slot writes both in one store (vehicles 0xcd9b44, people 0x53a8b98) and never leaves
// generation 0.
#define GTAVI_VEH_POOL_WORD 0x7ffffffu
#define GTAVI_ENTITY_ID_OFFSET 0x9cu
#define GTAVI_ENTITY_INFO_OFFSET 0x20u
#define GTAVI_MODEL_INFO_MODEL_OFFSET 0x60u
#define GTAVI_ENTITY_TYPE_VEHICLE 2
#define GTAVI_SPAWN_CREATE_RETRY_FRAMES 300u  // status 1 (manager busy) has no side effects: retry
#define GTAVI_SPAWN_FIND_FRAMES 600u
// The population type seen on every vehicle this route created, trailers and bikes included.
// Ordinary traffic has others. A car the menu has just claimed (Clear Area) has it too, so the
// type alone does not prove whose car it is.
#define GTAVI_SPAWN_POP 7
#define GTAVI_SPAWN_AHEAD_METRES 6.0f
#define GTAVI_SPAWN_MATCH_METRES 12.0f
// Delete Spawned Vehicles. Population field: (u32 [ent+0xe8] >> 18) & 0xf (bextr 0x412 at
// 0x028cee8d). The claim (SET_ENTITY_AS_MISSION_ENTITY) converts fields 0 and 2-5 when the entity
// has no script extension; field 7 only transfers an existing extension; 1, 6 and >= 8 are refused
// silently.
// IS_ENTITY_A_MISSION_ENTITY = field 6 or 7.
#define GTAVI_ENTITY_POP_OFFSET 0xe8u
#define GTAVI_ENTITY_POP_SHIFT 18
// World > Clear Area: the pools' people and vehicles near you, removed with the stock claim +
// DELETE_PED / DELETE_VEHICLE (both pinned, as Delete Spawned Vehicles), only when nothing else
// owns them: population type 0 or 2-5 (the claim converts it to 7), no script extension, and
// IS_ENTITY_A_MISSION_ENTITY false. One removal at a time, each read back from its pool slot. A
// delete that was refused leaves the claim, which is let go with the stock release (ped or
// vehicle), at the deadline or when the run stops.
#define GTAVI_CLEAR_RADIUS_M 50.0f
// Its question is about the place it was asked at. Further than this from there is another place: a
// step, a jump or a nudge stays inside, walking off or rolling away does not.
#define GTAVI_CLEAR_MOVED_M 5.0f
#define GTAVI_CLEAR_MAX 64u           // removals per press, at most
#define GTAVI_CLEAR_VERIFY_FRAMES 30  // looks at a removal; not read back gone by then, it failed
#define GTAVI_CLEAR_CALLS 96          // natives per tick, at most (each entity's worst case reserved)
// The tick's own: whom and where it was asked for (6), position, mission, group, your vehicles,
// trailers.
#define GTAVI_CLEAR_COST_TICK 16
#define GTAVI_CLEAR_COST_REMOVE 4       // claim, release or delete, two looks at the player
#define GTAVI_CLEAR_COST_PERSON 9       // existence, on foot, mission, human, group + a removal
#define GTAVI_CLEAR_COST_VEHICLE_MIN 2  // mission, seats; the rest is reserved once seats are known
#define GTAVI_CLEAR_ENTER_M 8.0f      // people this close to a vehicle are asked if they enter it
#define GTAVI_CLEAR_ENTER_ASKS 16     // ...at most; more and the vehicle is left
#define GTAVI_CLEAR_POP_CLAIMED 7     // the population type after the claim took it
// Script extension presence, as DELETE_VEHICLE (0x06d923b3..dd) and 0x01448f00 test it: type id =
// u32 at the global below (0 .. 0x3d valid), present when [ent+0x10] != 0 and bit (id & 31) of
// u32 [ent + 0x18 + (id >> 5) * 4] is set.
#define GTAVI_SCRIPT_EXT_TYPE_ID_LIVE 0x0e0ecd34ull  // u32 (linked 0x0dcecd34)
#define GTAVI_SCRIPT_EXT_TYPE_MAX 0x3du
#define GTAVI_ENTITY_EXT_LIST_OFFSET 0x10u
#define GTAVI_ENTITY_EXT_BITS_OFFSET 0x18u
// Engine delete: bool fn(CEntity* rdi = the pool entry). Looks up
// the destroy-guard component of [ent+0x9c] (0x00022430: component column 0xd, type 2 ids only);
// if present, sets its bit 0 at +0x6a4 with lock bts and returns 0 when it was already set (queued
// once). Then pushes {(type & 0x1f) << 17 | slot | (flags[slot] << 5) & 0xffc00000, 0} into the
// destroy ring (index 0x0cc5cd60, capacity 0x0cc5cd50, base 0x0cc5cd58), the slot taken from the
// per-type pool table below, and returns 1. This is DELETE_VEHICLE's tail (0x06d92457..f6) without
// its owner gate and without 0x01448f00 (the script-extension detach). No lock, no TLS.
#define GTAVI_ENTITY_DELETE_LIVE 0x02cca6b0ull         // (linked 0x028ca6b0)
#define GTAVI_ENTITY_DESTROY_GUARD_LIVE 0x00422430ull  // data* fn(u32 id) (linked 0x00022430), leaf
#define GTAVI_ENTITY_POOL_TABLE_LIVE 0x0eb99500ull     // pool* [entity type] (linked 0x0e799500)
// Vehicle > Paint. Item-token customization natives, all plain (no script lookup reached, checked
// on this build for every hash below). Install {veh(2), token} -> void and remove {veh(2), token}
// -> void are silent no-ops on a bad handle, a non-vehicle or an unknown token, but both
// dereference the vehicle's customization data object unchecked (crash risk when it is null): guard
// with the data lookup below first. Readback {veh(2), category} -> the installed token of the
// category, 0 when none (or no data object), -1 for an invalid handle or a non-vehicle. Colour
// {token, &r, &g, &b} -> bool, writing one dword per out cell (paint tokens only). Never the preset
// native 0x6641A3E95C5A9BCF: it rewrites every installed item.
#define GTAVI_VEH_ITEM_INSTALL_LIVE 0x07193a60ull        // hash 0xf8d9720ab9633c40
#define GTAVI_VEH_ITEM_REMOVE_LIVE 0x071a0790ull         // hash 0xbaf45734dd937c4e
#define GTAVI_VEH_ITEM_GET_INSTALLED_LIVE 0x071b7e20ull  // hash 0x5f92584040affa8b
#define GTAVI_VEH_PAINT_RGB_LIVE 0x0719f120ull           // hash 0xcc9674c536710c5c
// Paint guards (stock declarations; plain). GET_PED_IN_VEHICLE_SEAT {veh(2), seat} -> ped handle
// (2 cells); the driver is seat -1 (the stock literal (-1) in 62 of 136 calls).
// IS_ENTITY_A_MISSION_ENTITY, IS_ENTITY_A_VEHICLE and IS_ENTITY_DEAD {ent(2)} -> bool.
#define GTAVI_GET_PED_IN_VEHICLE_SEAT_LIVE 0x0719caf0ull     // hash 0x8f49ac9944bf22dd
// Actor Sandbox > Get In My Vehicle (plain, native mutex only). TASK_ENTER_VEHICLE {ped(2), veh(2),
// timeout ms, seat, speed f32, flags} -> void, 1,182 stock calls (20000 / 2.0f / 1 the literal
// majorities); GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS {veh(2)} -> int. The seat reader above maps -1
// driver, 0..14 passengers; -2 reads empty on this build.
#define GTAVI_TASK_ENTER_VEHICLE_LIVE 0x06eecbe0ull                // hash 0xb92f63573df1af55
#define GTAVI_GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS_LIVE 0x071ab1d0ull  // hash 0xea19d1f9563aa0e3
#define GTAVI_IS_ENTITY_A_MISSION_ENTITY_LIVE 0x06f675e0ull  // hash 0xb24b442eec7e6f09
#define GTAVI_IS_ENTITY_A_VEHICLE_LIVE 0x06f5edb0ull         // hash 0xa03313b33c26950b
#define GTAVI_IS_ENTITY_DEAD_LIVE 0x06f5b5b0ull              // hash 0x18afb44582a4e077
// Spawned-car tracker clean-up. The stock clean-car triplet (0x02C3AF298FB50310.ysc.cs:15506) plus
// the owned-by-player bit, all plain, {veh(2), bool} -> none; the stolen getter {veh(2)} -> bool
// (bit 3 of the ownership flags word).
#define GTAVI_SET_VEHICLE_INFLUENCES_WANTED_LEVEL_LIVE 0x071beb60ull   // hash 0x02afe25d3e7bd0bf
#define GTAVI_ENTITY_CRIME_TAG_LIVE 0x06f521d0ull                      // hash 0x61dea2c9752a9062
#define GTAVI_SET_VEHICLE_IS_STOLEN_LIVE 0x0719ae40ull                 // hash 0x200da36593cd037e
#define GTAVI_SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER_LIVE 0x071bd0e0ull  // hash 0x12c6863a44a5c057
#define GTAVI_IS_VEHICLE_STOLEN_LIVE 0x07194a10ull                     // hash 0x14e9193cddcca2cf
// The customization data lookup the install/remove handlers use (linked 0x0069cb50, a leaf: no
// lock, no call): data* = fn(u32 [ent + GTAVI_ENTITY_ID_OFFSET]), 0 unless the id's component type
// is 2 and its slot is mapped. Decoded from install 0x06d93a60: resolver 0x006ccc70(&handle) ->
// IsA(joaat("cvehicle")) -> 0x0069cb50([ent+0x9c]) -> 0x0805c480(data, token). A null result is
// the crash case above: the worker refuses paint then.
#define GTAVI_VEH_CUSTOM_DATA_LOOKUP_LIVE 0x00a9cb50ull
#define GTAVI_PAINT_VERIFY_FRAMES 30u  // frames the readback may take to show an install

// --- Movement and screen effects. Every line is from this build: stock declaration, PS5 wrapper
// with its inline hash, stock literals and the owner scan. Only FREEZE_ENTITY_POSITION and
// SET_ENTITY_COLLISION reach a current-script lookup (0x161a70), so the worker pins those two to
// the home script; the rest are plain.
// Super Jump. IS_PED_JUMPING {ped(2)} -> bool (23 stock calls). GET_ENTITY_VELOCITY {ent(2), -1}
// -> vec (2 cells; the stock literal (-1) in every call). SET_ENTITY_VELOCITY {ent(2), xy, z} (73
// calls). The fall layer is ped config flag 1049 through the stock pair: SET_PED_CONFIG_FLAG
// {ped(2), flag, bool} and GET_PED_CONFIG_FLAG {ped(2), flag} -> bool. Stock sets 1049 for 13.5 s
// and clears it (0x6823303D69F9EE39.ysc.cs:91325). That it makes a fall safe on this build is a
// lead, not established. IS_PED_ON_FOOT {ped(2)} -> bool.
#define GTAVI_IS_PED_JUMPING_LIVE 0x070373f0ull       // hash 0xff5f4068312543a6
#define GTAVI_GET_ENTITY_VELOCITY_LIVE 0x06f60640ull  // hash 0x27306b56b7fa2d4e
#define GTAVI_SET_ENTITY_VELOCITY_LIVE 0x06f61490ull  // hash 0x91692e90e3664484
#define GTAVI_SET_PED_CONFIG_FLAG_LIVE 0x0703ee80ull  // hash 0x40be3b9ce6ec01b3
#define GTAVI_GET_PED_CONFIG_FLAG_LIVE 0x0703d8f0ull  // hash 0x376d4aec811acee7
#define GTAVI_IS_PED_ON_FOOT_LIVE 0x07035ed0ull       // hash 0x4c80a64dfe011982
#define GTAVI_PED_FLAG_FALL_SAFETY 1049u              // the config flag of the fall layer (a lead)
// PCF_PreventAutoShuffleToDriversSeat (DurtyFree/gta-vi-data-dumps enums.json,
// ePedScriptConfigFlags). Stock sets it on PLAYER_PED_ID() before seating the player as a passenger
// (0x5064033CA072C00A: SET_PED_CONFIG_FLAG(.., 51, 1) then SET_PED_INTO_VEHICLE(.., 0); also
// 0x2CC10383B818622E with a transport seat preference) and clears it again (58 on / 37 off calls).
#define GTAVI_PED_FLAG_NO_AUTO_SHUFFLE 51u
#define GTAVI_PED_FLAG_LAW_77 77u
#define GTAVI_PED_FLAG_DONT_BEHAVE_LIKE_LAW 96u
#define GTAVI_PED_FLAG_DISABLE_TALK_TO 98u
#define GTAVI_PED_FLAG_COMPANION_AI_ANALYSIS 120u
#define GTAVI_PED_FLAG_COMPANION_AI_SUPPORT 121u
#define GTAVI_PED_FLAG_NEVER_LEAVES_GROUP 222u
// No-Clip. FREEZE_ENTITY_POSITION {ent(2), bool} (4,102 calls; PINNED: 0x6ba5900 calls 0x161a70)
// with its getter _IS_ENTITY_FROZEN {ent(2)} -> bool; SET_ENTITY_COLLISION {ent(2), on, 0, 0} (the
// stock majority: arg 3 = 0 in 1,980 of 2,092 calls, arg 4 = 0 in 2,090; PINNED: calls 0x161a70)
// with its getter GET_ENTITY_COLLISION_DISABLED {ent(2)} -> bool. GET_GAMEPLAY_CAM_ROT {2} -> vec
// (pitch, roll, yaw in radians: 0x06b1a4d0 returns the Euler conversion 0x06b447c0 unscaled, and
// every console sample reads yaw within +-pi; the literal 2 in all 61 calls).
#define GTAVI_FREEZE_ENTITY_POSITION_LIVE 0x06f641e0ull         // hash 0x294e68ab82610485
#define GTAVI_IS_ENTITY_FROZEN_LIVE 0x06f5c660ull               // hash 0xa848bff0f7c2b682
#define GTAVI_SET_ENTITY_COLLISION_LIVE 0x06f62a10ull           // hash 0xf6bac47309907df6
#define GTAVI_GET_ENTITY_COLLISION_DISABLED_LIVE 0x06f6cb40ull  // hash 0xf0ba562555d0522c
#define GTAVI_GET_GAMEPLAY_CAM_ROT_LIVE 0x06f1a4d0ull           // hash 0xa7d6a859fdad2d4a
#define GTAVI_GET_GAMEPLAY_CAM_COORD_LIVE 0x06f1b3a0ull         // hash 0xf467a691a6acdfdf
#define GTAVI_START_SHAPE_TEST_LOS_PROBE_LIVE 0x070cf710ull     // hash 0xc22b06f181160a27
#define GTAVI_GET_SHAPE_TEST_RESULT_LIVE 0x070cf0a0ull          // hash 0xaef704e212175383
#define GTAVI_TASK_COMBAT_PED_LIVE 0x0711bf30ull                // hash 0xf8453b7b0e991b7b
#define GTAVI_TASK_GO_TO_COORD_ANY_MEANS_LIVE 0x07130ff0ull     // hash 0x8705c177a43bb734
#define GTAVI_GET_NUMBER_OF_FIRES_IN_RANGE_LIVE 0x06f55fe0ull   // hash 0x0519e1f7069e8439
#define GTAVI_STOP_FIRE_IN_RANGE_LIVE 0x06f54750ull             // hash 0x42bde8f724c70db8
#define GTAVI_APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS_LIVE 0x06f71c70ull  // hash 0xaccb24c8ce258313
#define GTAVI_TASK_TURN_PED_TO_FACE_ENTITY_LIVE 0x071358c0ull   // hash 0xeeacac53a52dc2bf
#define GTAVI_IS_PED_FACING_PED_LIVE 0x0703ad00ull              // hash 0xf5aba55c28e9b624
// Screen effects: the timecycle modifier slot at linked 0x0d79c344 {index, strength f32, next
// index}. The setter is stock-unnamed _0xDF6B189FEBC2F881 {u32 joaat(modifier name)} (47 calls; the
// hash is stored in a one-slot struct, e.g. 0xB8E89960 = MKU_drugtrip_intro): it maps aliases,
// binary searches the loaded modifiers by hash and writes the found index to the slot, or -1 for an
// unknown hash. SET_TIMECYCLE_MODIFIER_STRENGTH {f32} writes slot +4. CLEAR_TIMECYCLE_MODIFIER
// {} writes {-1, 1.0f, -1}. GET_TIMECYCLE_MODIFIER_INDEX {} -> slot index (-1 = none). All
// plain. The strength wrapper abuts the previous wrapper's closing tail jump (no int3 pad); the
// entry check accepts that shape.
#define GTAVI_SET_TIMECYCLE_MODIFIER_LIVE 0x06f87970ull           // hash 0xdf6b189febc2f881
#define GTAVI_SET_TIMECYCLE_MODIFIER_STRENGTH_LIVE 0x06f88150ull  // hash 0x3ab3c0c80248b363
#define GTAVI_CLEAR_TIMECYCLE_MODIFIER_LIVE 0x06f84040ull         // hash 0x29cb6e04f1c0b50d
#define GTAVI_GET_TIMECYCLE_MODIFIER_INDEX_LIVE 0x06f85df0ull     // hash 0x6c1d4c2c58fac6bd
// Camera. All four are plain (each takes the native mutex, no script lookup).
// First person on foot: two stock-unnamed natives on the camera director keyed 0x2B95EA5E. The
// setter {bool} -> void computes mode = arg ? 2 : 0 and, when [director+0x98] differs, saves the
// old value at +0x9c and writes mode to +0x98 (5 stock calls, all 0). The getter {} -> bool
// returns 1 when [director+0x98] == 2, else the byte [director+0xd4] (10 calls in 8 files).
// Reading (medium confidence): +0x98 is a script override, 2 = force first person and 0 = no
// override (setter(0) hands the choice back to the player); +0xd4 is the current first-person
// state. That 2 means first person rests on the getter's == 2 test and on what the screen shows.
#define GTAVI_SET_FIRST_PERSON_ON_FOOT_LIVE 0x06f189b0ull  // hash 0xf800dcff50a3ec2b
#define GTAVI_GET_FIRST_PERSON_ON_FOOT_LIVE 0x06f1d160ull  // hash 0x6ba55ef6a2a154f5

// Vehicle batch 1. Every native below is plain (no script lookup reached; each takes the native
// mutex itself) and takes the vehicle as 2 cells.
// Energy store ("Fuel / Charge"): one component (lookup 0x0028bdb0([ent+0x9c])) holds an array of
// stores (count +0xc4, array +0xc8, 0x14 bytes each: +0 capacity, +4 current, +8 floor fraction).
// The natives act on EVERY store alike; which one is fuel and which is charge is not established.
// Set level {veh(2), f32} -> void: refuses f outside [0, 1]; current = min(capacity, capacity * f)
// for every store (stock 1.0 x78, 0 x21). Read {veh(2), &capacity f32, &current f32} -> void: sums
// both over the stores, writes nothing when the component is absent (units not established).
// Floor {veh(2), f32} -> void: floor = clamp(f, 0, 1); current = max(current, floor * capacity) for
// every store. No getter reads the floor: the release writes GTAVI_VEH_FUEL_FLOOR_STOCK, the most
// common stock literal (0.05 x10 of 19), a reset to a stock value, not a restore.
#define GTAVI_VEH_FUEL_SET_LEVEL_LIVE 0x0719a840ull  // hash 0x27af2b2cb362ac7b
#define GTAVI_VEH_FUEL_READ_LIVE 0x071a2730ull       // hash 0x9d3825ff88c2acf0
#define GTAVI_VEH_FUEL_SET_FLOOR_LIVE 0x0719e080ull  // hash 0x6b5ae56cdda2d72a
#define GTAVI_VEH_FUEL_FLOOR_STOCK 0.05f
// Vehicle > Doors & Locks (all plain: no script lookup reached). DOOR_OPEN {veh(2), door, loose,
// instantly}: stock loose 0 x283, instantly 1 x215 / 0 x118. DOOR_SHUT {veh(2), door, instantly}:
// stock instantly 1 x89. DOORS_SHUT {veh(2), instantly}: stock 1 x115. LOCK_STATUS {veh(2)} -> int:
// stock compares 1, 3, 4, 5, 7. Door keys in stock calls: 0-3 (most), 4 x21 and 5 x29 (often as a
// pair), and 6, 7, 8, 9, 12, 14, 15, 17, 19, 21; the key-to-part mapping is not established (0-3
// front/rear left/right and 4/5 hood/trunk are leads). The three reads search the vehicle's door
// records by key: PRESENT (_0x668E1BDBC2DA5019, stock-unnamed) is 1 when a record matches; BROKEN
// (_IS_VEHICLE_DOOR_BROKEN) reads either broken flag; RATIO (_0x098A5D55219FEBD4, stock-unnamed) is
// the opening fraction bounded to [0, 1], and also 0 for a rejected vehicle class or a missing
// record.
#define GTAVI_SET_VEHICLE_DOOR_OPEN_LIVE 0x0719aa50ull         // hash 0x5b98dbedaaf31c6d
#define GTAVI_SET_VEHICLE_DOOR_SHUT_LIVE 0x0719ab30ull         // hash 0xe02f15f695c3db46
#define GTAVI_SET_VEHICLE_DOORS_SHUT_LIVE 0x0719e3b0ull        // hash 0xa4ee0da55b00329b
#define GTAVI_GET_VEHICLE_DOOR_LOCK_STATUS_LIVE 0x071ab960ull  // hash 0xb0db962c379802eb
#define GTAVI_IS_VEHICLE_DOOR_BROKEN_LIVE 0x0719d7c0ull        // hash 0xfd52cbfd168644a9
#define GTAVI_VEH_DOOR_PRESENT_LIVE 0x0719b810ull              // hash 0x668e1bdbc2da5019
#define GTAVI_VEH_DOOR_RATIO_LIVE 0x071ab820ull                // hash 0x098a5d55219febd4
// Vehicle > Wheels (stock-unnamed, all plain: no owner lookup reached). DAMAGE {veh(2), selector,
// bool, f32 magnitude} -> void (stock 14 calls: selectors 0/1/4/5, bool 0 x12, magnitude 1000.0f);
// IS_DAMAGED {veh(2), selector, mode} -> bool (stock mode 0: remaining < 1000; nonzero:
// remaining == 0; an absent selector reads 0); REPAIR {veh(2), selector} -> void (no receipt; also
// clears damage that was there before). Selectors 0, 1, 4, 5 are the four wheels (6 and 7 alias 0
// and 4); side and axle are not labelled by the evidence.
#define GTAVI_VEH_TYRE_DAMAGE_LIVE 0x0719e800ull      // hash 0x7ebef0d1e7e88c8d
#define GTAVI_VEH_TYRE_IS_DAMAGED_LIVE 0x0719a060ull  // hash 0x0522993d57192214
#define GTAVI_VEH_TYRE_REPAIR_LIVE 0x0719ea20ull      // hash 0xe96df8fd94b93678
// Wheel part repair and raw damage (unnamed in the corpus: 3 cells -> void / 3 cells -> f32, plain;
// paired with the tyre repair by keysbossradarstation).
#define GTAVI_VEH_PART_REPAIR_LIVE 0x052f07b0ull      // hash 0x39bf898f1305d8f6
#define GTAVI_VEH_PART_RAW_DAMAGE_LIVE 0x052f0a40ull  // hash 0x3af90116c7183177
// Stay On Bike (3 cells -> void, plain; stock modes 1 x91, 0 x80, 3 x56, 2 x27, 4 x23; the handler
// admits 0-4).
#define GTAVI_SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE_LIVE 0x06ef5060ull  // hash 0xe4b883b7859aca96
// Vehicle > Headlights / Keep Engine Running (plain).
#define GTAVI_SET_VEHICLE_LIGHTS_LIVE 0x07196ba0ull  // hash 0x6ad351829d60f5f1: 3 cells -> void
#define GTAVI_SET_VEHICLE_KEEP_ENGINE_ON_WHEN_ABANDONED_LIVE 0x071c2e80ull  // hash 0x17c5dc7ceab64580: 3 cells -> void
// Vehicle > Controls: Roof, Landing Gear, Anchor (every one plain, native mutex only). Roof:
// IS_VEHICLE_A_CONVERTIBLE {veh(2), i32 0 (stock x28)} -> bool; GET_CONVERTIBLE_ROOF_STATE {veh(2)}
// -> i32 (stock: 1 or 2 -> RAISE, so 0 up, 1 lowering, 2 down, 3 raising); LOWER / RAISE {veh(2),
// bool instant}. Landing gear: CONTROL {veh(2), i32: 0/2 deploy, 1/3 retract, 2/3 instantly (the
// helper sends 0x29 for 0/2, 0x28 for 1/3)}; "instantly" is inferred: 0x3837c50 takes the direction
// from bit 0 and sends bit 1 as a second boolean (message 0x6aa906a9) only for 2/3, and stock uses
// 3 x24 / 2 x11 / 1 x1, 3 right after SET_VEHICLE_FORWARD_SPEED on a plane created in flight
// (0x473489E898504D8B.ysc.cs:157159) and 2 after ACTIVATE_PHYSICS at placement
// (0x69B5F3FBB0807F99.ysc.cs:54428); the run confirms it. GET_LANDING_GEAR_STATE {veh(2)} -> i32 0
// deployed or no gear, 1 retracting, 2 deploying, 3 retracted, 4 broken (the wrapper maps internal
// 5..13 to 1,2,1,2,3,3,3,3,4; stock deploys when it reads != 0); _IS_LANDING_GEAR_INTACT {veh(2)}
// -> bool (0 without a gear component). SET_BOAT_ANCHOR {veh(2), bool}. Type checks {model} ->
// bool, named from the wrapper's compare of the model's vehicle type (+0x1e4) against the dump's
// VehicleType enum: PLANE == 1, BOAT in 9..11 (boat, canoe, rowing boat; the stock name
// corroborates).
#define GTAVI_IS_VEHICLE_A_CONVERTIBLE_LIVE 0x071a2e40ull  // hash 0x4393c2f18484220c: 3 cells -> bool
#define GTAVI_GET_CONVERTIBLE_ROOF_STATE_LIVE 0x071a7230ull  // hash 0xb0fd0b996326ba85: 2 cells -> i32
#define GTAVI_LOWER_CONVERTIBLE_ROOF_LIVE 0x071a0520ull  // hash 0x2b04d92d74eb602d: 3 cells -> void
#define GTAVI_RAISE_CONVERTIBLE_ROOF_LIVE 0x071a06c0ull  // hash 0x7b979fb614c5499e: 3 cells -> void
#define GTAVI_CONTROL_LANDING_GEAR_LIVE 0x07198ba0ull  // hash 0xea900015aebaffa7: 3 cells -> void
#define GTAVI_GET_LANDING_GEAR_STATE_LIVE 0x0719c030ull  // hash 0xe0a329f24c24000f: 2 cells -> i32
#define GTAVI_IS_LANDING_GEAR_INTACT_LIVE 0x0719d3b0ull  // hash 0xb3e191fb51f0e95f: 2 cells -> bool
#define GTAVI_SET_BOAT_ANCHOR_LIVE 0x071926d0ull  // hash 0xfa46d9a65154fbb0: 3 cells -> void
// IS_BOAT_ANCHORED (our name; unnamed 0x9189233313c710ac, 2 cells -> bool, stock x17, plain):
// both of its branches return bit 0 of the anchor helper's flags (+0x118 = 0xd0 + 0x48, +0x7e8 =
// 0x7a0 + 0x48), the bit SET_BOAT_ANCHOR's helper sets on anchoring ((flags & ~0x11) + 1 + arg << 4)
// and clears on release (& 0xff7e). The setter can refuse (moving, deep water...): read, don't assume.
#define GTAVI_IS_BOAT_ANCHORED_LIVE 0x07192d40ull  // hash 0x9189233313c710ac: 2 cells -> bool
// SET_BOAT_REMAINS_ANCHORED_WHILE_PLAYER_IS_DRIVER {veh(2), bool, bool} (plain, stock x33):
// replaces bits 2 (first bool) and 5 (second) of the same flag word (0x6dc7534..0x6dc7556).
// SET_BOAT_ANCHOR sets bit 5 on every call and never bit 2, and the vehicle update at 0x3715a87
// releases an anchor whose word reads bit 0 without bit 2 (and 5 == 1 -> SetAnchored(anchor, 0, 0)
// at 0x3715aa4): the likely cause of the anchor's observed NO_CHANGE result. Stock pairs an anchor
// with (1, 1) or (1, 0) (both set bit 2), mostly before it and sometimes after, and a release with
// (0, 0). The order is immaterial on one tick: SetAnchored (0x3909050) writes only bits 0, 1, 4 and
// 7 of the word (0x390929b, 0x39094a2, 0x3909624).
#define GTAVI_SET_BOAT_REMAINS_ANCHORED_WHILE_PLAYER_IS_DRIVER_LIVE 0x071c7380ull  // hash 0xfa65c858d7988e0c: 4 cells -> void
#define GTAVI_IS_THIS_MODEL_A_PLANE_LIVE 0x07197980ull  // hash 0x535078529427c5e3: 1 cell -> bool
#define GTAVI_IS_THIS_MODEL_A_BOAT_LIVE 0x07196480ull  // hash 0xa48bc4ea86630383: 1 cell -> bool
// Player > Health Regeneration (plain): player index, f32.
#define GTAVI_SET_PLAYER_HEALTH_RECHARGE_MULTIPLIER_LIVE 0x07086c00ull  // hash 0x14308f2177663dbb: 2 cells -> void
// The same field of a named character (plain): ped(2), f32. Both wrappers store the float at +0x7c
// of the object at +0x20 of the record the ped's packed id selects.
#define GTAVI_SET_HEALTH_RECHARGE_MULTIPLIER_LIVE 0x0705d210ull  // hash 0x57c5eaaf21e4e6f8: 3 cells -> void
// Vehicle > Controlled Stop (plain). BRING {veh(2), f32 distance, i32 duration (0 and < -1
// rejected; -1 no timeout), flag, flag} -> void (stock distances 2 and 40, duration 1, flags 1, 0);
// a reissue while active keeps the old origin and withdraws a pending cancel. IS_HALTING {veh(2)}
// -> bool (a replaced vehicle also reads 0); STOP {veh(2)} -> void (deferred: the next vehicle
// update completes it).
#define GTAVI_BRING_VEHICLE_TO_HALT_LIVE 0x07198a80ull          // hash 0x61cd95dfd9f4170f
#define GTAVI_IS_VEHICLE_BROUGHT_TO_HALT_LIVE 0x071b5b00ull     // hash 0xfc25f193bfbad843
#define GTAVI_STOP_BRINGING_VEHICLE_TO_HALT_LIVE 0x071b0a30ull  // hash 0x0225e7d183f9ccf4
// Chauffeur (all plain). DRIVE {driver ped(2), veh(2), dest packed vec3 (2 cells: x|y, z|0; the
// wrapper loads 16 bytes at +0x20), f32 speed, style, i32, f32, f32 (both >= 0), i32, i32} -> void:
// script task 205, refused when another ped holds the driver seat. STATUS {ped(2), task id, 0} ->
// i32 (stock form). CANCEL {ped(2), task id, 1} -> void (stock-unnamed; matches task id AND actor;
// no receipt).
#define GTAVI_TASK_VEHICLE_DRIVE_TO_DESTINATION_LIVE 0x07144460ull  // hash 0xebcaba7c80dbe5f2
#define GTAVI_GET_SCRIPT_TASK_STATUS_LIVE 0x0712c240ull             // hash 0x79cd772a880e4147
#define GTAVI_CANCEL_SCRIPT_TASK_LIVE 0x07126f00ull                 // hash 0xa270090d76b26a72
// The vehicle's own task clear (the name is ours: the stock tables carry only the hash). CLEAR
// {veh(2)} -> void, plain (the native mutex only, no script lookup reached); every stock call
// passes one vehicle handle. Decoded: it asks each entry of the vehicle's primary task tree to
// abort, and an entry may refuse, so the effect is read back. Stock scripts end a script task 205
// drive with this on the vehicle and CANCEL on the driver. Game thread, like every native here.
#define GTAVI_CLEAR_VEHICLE_TASKS_LIVE 0x07134aa0ull  // hash 0x7283aad6ebe439b3
// Trailer hitch (names are interpretations of stock calls, all plain: no owner lookup reached).
// HITCH {tow veh(2), trailer veh(2), f32} -> void (87 stock calls; the fifth cell 0 x85, 0.25f x2;
// the wrapper scales it and can decline): mission 0x2CC10383 lines 13726-13731 hitch(A, B, 0) then
// loads C onto B with a different call, so B is the trailer. IS_ATTACHED {tow veh(2)} -> bool (53
// calls): a related record of type 2; it cannot say which trailer. PEER {tow veh(2), ptr out16} ->
// bool (28 calls): writes the trailer's identity only on success (callers zero it first, then
// compare the full identity). DETACH {tow veh(2)} -> void (16 calls): shared.ysc 3601812-3601842
// checks IS_ATTACHED, reads PEER, detaches through the towing vehicle, then releases the peer with
// a separate call.
#define GTAVI_ATTACH_VEHICLE_TO_TRAILER_LIVE 0x071a4530ull       // hash 0x7423906e9a963923
#define GTAVI_IS_VEHICLE_ATTACHED_TO_TRAILER_LIVE 0x071b2200ull  // hash 0xc427798f0a4dd78d
#define GTAVI_GET_VEHICLE_TRAILER_VEHICLE_LIVE 0x071abb70ull     // hash 0x613cf8be307985dc
#define GTAVI_DETACH_VEHICLE_FROM_TRAILER_LIVE 0x071aaca0ull     // hash 0xc2aa01ae86445c34
// Remove Tracker: joaat("tracker") is an item category (6 records in the PS5 raw item blocks); the
// readback / remove natives above (VEH_ITEM_*) read and remove its installed token. What the item
// does (police, blip, mission logic) is not established.
#define GTAVI_VEH_TRACKER_CATEGORY 0x8c570222u
// Proofs. SET_ENTITY_PROOFS {ent(2), mask, bool} -> void REPLACES the proof word (comp+0x10): the
// eight script bits map to internal 0x001 0x002 0x040 0x004 0x008 0x100 0x200 0x800 and the bool to
// 0x400. _GET_ENTITY_PROOFS {ent(2)} -> mask returns exactly the eight script bits (not the bool),
// so a baseline of the mask restores exactly; the bool is written as the stock majority 0 (0 x500,
// 1 x107). Bit meanings are a lead only (bullet, fire, explosion, collision, melee, steam, smoke,
// drown in the earlier title's order; mask 6 sits next to the petrol-tank and engine fire disables).
#define GTAVI_SET_ENTITY_PROOFS_LIVE 0x06f5ea90ull  // hash 0x9076f4470511f663
#define GTAVI_GET_ENTITY_PROOFS_LIVE 0x06f5df30ull  // hash 0x05ef7715930f2528
#define GTAVI_VEH_PROOFS_MASK 0xffu                 // all eight script bits (the exact round trip)
// Driving. MODIFY_VEHICLE_TOP_SPEED {veh(2), f32 percent} -> void clamps to [-99, 100] and writes
// [0x00174910(id)+0x450] (it reads the field only to skip an equal write); no getter. The worker
// reads the field through the setter's own path before its first write and restores that value
// (0x00174910 is a leaf like the paint lookup: no lock, no call, 0 unless the id's component type
// is 2 and its slot is mapped).
// SET_VEHICLE_FORWARD_SPEED {veh(2), f32 m/s, int} -> void sets +0x43c and calls 0x01e7c4f0, a
// one-shot (stock int 0 x535).
#define GTAVI_MODIFY_VEHICLE_TOP_SPEED_LIVE 0x071a3360ull    // hash 0x8b353295ca526c73
#define GTAVI_SET_VEHICLE_FORWARD_SPEED_LIVE 0x071a6830ull  // hash 0x60ed09180606d50b
#define GTAVI_VEH_TOP_SPEED_MAX_PCT 100  // the native's upper clamp
#define GTAVI_VEH_SPEED_COMP_LOOKUP_LIVE 0x00574910ull  // linked 0x00174910
// Zero Gravity. The unnamed plain native 0x588ADBCC60B33179 {vehicle(2), bool}: resolver, vehicle
// class f820aaa9, then the SAME component leaf 0x00174910 as Top Speed WITHOUT a null check, then
// 0x00642160(comp, bool ? 9.8 : 0) stores the value times a class multiplier at comp+0x438.
// 0x642160 itself reads [comp+8] and, unless the vehicle-type byte [ent+0xfa] is 7 or 2,
// [0x0065a6c0(id)+0x30] (slot 0x17) also unchecked. The worker reads both leaves first and refuses
// a vehicle missing either. Stock calls it 3 times, always with 1 (the class default); 0 is the
// zero-gravity value. A population-wide update and a local reset can write +0x438 too: re-checked
// while on.
#define GTAVI_VEH_GRAVITY_SET_LIVE 0x071986a0ull  // hash 0x588adbcc60b33179
#define GTAVI_VEH_GRAVITY_OFFSET 0x438u
#define GTAVI_VEH_GRAVITY_CLASS_LOOKUP_LIVE 0x00a5a6c0ull  // linked 0x0065a6c0
#define GTAVI_VEH_SPEED_PRIMARY_OFFSET 0x450u            // f32 percentage points
// The unnamed plain native 0x080B82B65DBB2DCF {veh(2), f32} -> void (linked 0x6db25c0; a
// dictionary calls it a friction override, uncorroborated) stores the f32 at +0x434 of the same
// component, unchecked; stock writes 0.0 twice, each while bringing a car to rest (engine off,
// forward speed 0). Default and meaning are not established: the worker only reads it.
#define GTAVI_VEH_FRICTION_OFFSET 0x434u
// Vehicle > Handling. The gear leaf is bound in every presenter artifact (Gear Limit); the power
// leaf only by GTAVI_ARM_DIAG_HANDLING (Engine Power, no felt effect): other builds leave it out.
// Both leaves have the shape of 0x00174910 above: the id's component type must be 2 (id & 0x3e0000
// == 0x40000), then a slot word (0xffff = none) times the pool stride plus its base; no lock, no
// call, 0 when absent.
// Engine Power. The unnamed plain native 0xAD41E5E73182066B {veh(2), f32} (linked 0x6db8c00; a
// dictionary names it _SET_VEHICLE_CHEAT_POWER_INCREASE) resolves the vehicle (class f820aaa9),
// takes the leaf 0x002865f0([ent+0x9c]) (slot +0xc; null-checked) and stores into the f32x4 at
// comp+0xb8: lane 0 = the argument (replaced, never added); lanes 1 and 2 += 0.3 / 0.15 / 1.0 when
// the flag words ([+0xb0] | [+0xb4]) & 0x1c are set (lane 0's own flag constants 0.5 / 0.2 for
// bits 2 / 1 are blended away); then the dirty byte comp+0xd9 = 1. The per-vehicle updater 0x0159a980 clears
// +0xd9 (0x159ad92) and folds +0xb8 into +0x78 (0x159b2c0..0x159b2f8); +0xb8 is not cleared: the
// value persists, it is not a per-frame request. Its default and the size of its effect are not
// established: the worker reads lane 0 before its first write, writes the baseline plus the step,
// sends only while (b0 | b4) & 0x1f reads 0 (so lanes 1..3 never move) and verifies all four lanes.
#define GTAVI_VEH_POWER_SET_LIVE 0x071b8c00ull          // hash 0xad41e5e73182066b
#define GTAVI_VEH_POWER_COMP_LOOKUP_LIVE 0x006865f0ull  // linked 0x002865f0
#define GTAVI_VEH_POWER_OFFSET 0xb8u                    // f32x4: lane 0 is the native's value
#define GTAVI_VEH_POWER_FLAGS_A_OFFSET 0xb0u  // u32 flag words: bits 0x1f feed the native's lanes
#define GTAVI_VEH_POWER_FLAGS_B_OFFSET 0xb4u  // (b4 is cleared by each update)
#define GTAVI_VEH_POWER_FLAGS_MASK 0x1fu
// Gear Limit. The unnamed plain native 0xAD1695F626AD9EE8 {veh(2), int max, int min} (linked
// 0x6dae030; a dictionary names it _SET_VEHICLE_MAXIMUM_AND_MINIMUM_GEAR) takes the leaf
// 0x0065b8c0([ent+0x9c]) (slot +0x10) and dereferences it WITHOUT a null check (0x6dae0b6): the
// worker reads the leaf first and never calls the native on a vehicle without it. With n = [+0xe4]:
// max = min(arg, n - 1), and -1 => n - 1, stored at +0xe8; min = max(arg, 0) at +0xec; then the
// current (+0xd4) and target (+0xdc) gears are clamped into [min, max]. The stock floor is 0 and
// reverse must stay reachable under it, so index 0 is reverse and index k the k-th forward gear;
// n - 1 forward gears (_GET_NUM_AVAILABLE_VEHICLE_GEARS 0x5480F51BCA4DD119 returns n). Read from
// the executable only.
#define GTAVI_VEH_GEAR_LIMITS_SET_LIVE 0x071ae030ull   // hash 0xad1695f626ad9ee8
#define GTAVI_VEH_GEAR_COMP_LOOKUP_LIVE 0x00a5b8c0ull  // linked 0x0065b8c0
#define GTAVI_VEH_GEAR_COUNT_OFFSET 0xe4u              // i32 n (reverse plus the forward gears)
#define GTAVI_VEH_GEAR_MAX_OFFSET 0xe8u                // i32 highest gear allowed
#define GTAVI_VEH_GEAR_MIN_OFFSET 0xecu                // i32 lowest gear allowed
#define GTAVI_VEH_GEAR_COUNT_MAX 16                    // a larger n is not a gear count (refused)
// Not used, recorded so nobody adds it as a second speed control: SET_VEHICLE_MAX_SPEED
// 0xD264EE6C33562751 (linked 0x6dadf50) is no per-vehicle field: 0x02be5bd0 inserts {entity id,
// time, duration -1, min(cap, const)} into a small global limiter table (a size check at 5 entries)
// and no release path is identified. _SET_OVERRIDE_VEHICLE_MAX_SPEED 0xA647587907CCC565 shares
// Top Speed's +0x450. Top Speed stays the one speed control.
// Shot effect channels. The plain setter 0xFC2FB742A0E6A6F3 {player index (0), bool} (linked
// 0x6bc6540; stock only in the DOUBLE_SHORT shotgun's script: on while it is equipped, off
// otherwise) takes the local player actor [linked 0xdcdbcb0] (= GTAVI_PLAYER_PED_GLOBAL_LIVE), the
// lock-free leaf 0x00078880([actor+0x9c]) (ped type 3, component slot 51; 0 when absent) and writes
// the encoded byte [row+0x1050]+0x10a with key +0x10b, neither pointer null-checked. The worker
// only reads (gtavi_sfx_decode).
// World > Atmosphere (every native plain, native mutex only). Waves: the unnamed 0x077EC09603F21411
// {i32 level, bool} accepts -1..12; 0..12 sets the override byte [0xdc90a10] = 1 and the level f32
// [0xdc90a14] and blends the time cycle's wave value, -1 clears the byte (weather-driven waves);
// the bool goes to [0xdc90a11], and two stock sites (0x1350951, 0x249aff3) clear the override byte
// when it is 0 (after a call to 0x13541b0 on their update paths). A level sent with bool 0 read
// TAKEN every time: the worker sends 1 with a level and 0 with the release's -1.
// Water level: the unnamed 0x0E6AB09603F21411 {f32 metres} is the only writer of the global offset
// [0xdc8b864] (default 0.0) that the water probes, submersion, render and wave grid all add to the
// water height (stock: 0, -7, -10 and computed values in 2 scripts). Puddles: the unnamed
// 0x6A9F030D8D984D25 {f32} writes [0xd796f94], which the weather update uses when >= 0 (0x151d14e);
// 0x3A56D3FE817FF82F {} writes the default -0.01 back (stock values 0, 0.6, 1.0). Lightning:
// 0x2E86A683986BCAC8 (_FORCE_LIGHTNING_FLASH_AT_COORDS in the corpus) {vec(2)} stores the point
// and state 3 at [0xd0d0604]; the weather update 0x2475540 dispatches the bolt and thunder and sets
// the state back to 0. Wet roads: the unnamed 0xA0A82DD5D52BBF6E {f32} writes [0xd796f90]; when
// >= 0 the weather update copies it into the surface wetness pair (0x151d009 -> 0x151f366), else it
// ramps wetness with the rain; 0xA117AF47CF2C2E11 {} writes the default -0.01 back (stock 0.2, 0.6,
// 0.9). SET_RAIN (0xD97CF029E6C203FA) writes [0xd796f84], which nothing reads (rain intensity comes
// from the cloud globals): inert, not used. The worker reads the four globals through loader
// addresses (0 = unavailable).
#define GTAVI_SET_WAVE_OVERRIDE_LIVE 0x071737b0ull  // hash 0x077ec09603f21411: 2 cells -> void
#define GTAVI_SET_WATER_LEVEL_OFFSET_LIVE 0x07173830ull  // hash 0x0e6ab09603f21411: 1 cells -> void
#define GTAVI_SET_PUDDLE_OVERRIDE_LIVE 0x06fc7a80ull  // hash 0x6a9f030d8d984d25: 1 cells -> void
#define GTAVI_CLEAR_PUDDLE_OVERRIDE_LIVE 0x06fc8890ull  // hash 0x3a56d3fe817ff82f: 0 cells -> void
#define GTAVI_SET_WETNESS_OVERRIDE_LIVE 0x06fc8790ull  // hash 0xa0a82dd5d52bbf6e: 1 cells -> void
#define GTAVI_CLEAR_WETNESS_OVERRIDE_LIVE 0x06fc9900ull  // hash 0xa117af47cf2c2e11: 0 cells -> void
#define GTAVI_ROAD_WETNESS_ADDR_LIVE 0x0db96f90ull  // linked 0xd796f90: f32, < 0 = none
#define GTAVI_FORCE_LIGHTNING_AT_LIVE 0x06fd00d0ull  // hash 0x2e86a683986bcac8: 2 cells -> void
#define GTAVI_WAVE_OVERRIDE_STATE_LIVE 0x0e090a10ull  // linked 0xdc90a10: u8 on, u8 keep, pad, f32 level
#define GTAVI_WATER_LEVEL_OFFSET_ADDR_LIVE 0x0e08b864ull  // linked 0xdc8b864: f32 metres
#define GTAVI_PUDDLE_OVERRIDE_ADDR_LIVE 0x0db96f94ull  // linked 0xd796f94: f32, < 0 = none
#define GTAVI_LIGHTNING_STATE_ADDR_LIVE 0x0d4d0604ull  // linked 0xd0d0604: i32, 3 = strike pending
#define GTAVI_PED_EFFECT_ROW_LOOKUP_LIVE 0x00478880ull  // linked 0x00078880
#define GTAVI_PED_EFFECT_COMPONENT_OFFSET 0x1050u
#define GTAVI_PED_EFFECT_FLAGS_OFFSET 0x108u  // +0x108..+0x10b: two [data, key] pairs
// Weapons > Explosive Rounds. The stock setter 0xFC2FB742A0E6A6F3 {player index, bool} resolves the
// current player's actor and writes its active-low logical bit 0 of the encoded +0x10a pair
// synchronously (0x6bc658d-0x6bc6639). The bullet consumer 0x82589f0 turns an impact into an
// EXP_TAG_BULLET explosion request (type 12) when that bit is on and the shot's damage mode type &
// ~2 == 4 (0x8258f88): the shot's weapon info (0x1ad7be0) +0x28 -> mode list +0x108 [choice] ->
// +0x10 -> +0x1c, eDamageType (reflection table 0x9e5d8b0, case-sensitive names): BULLET 4 and
// ARROW 6 pass, BULLET_RUBBER 5, melee and explosive do not. The struct is CWeaponDamageModeData
// (descriptor 0xa7f2308). Only the Story script limits it to the DOUBLE_SHORT shotgun.
#define GTAVI_SET_PLAYER_EXPLOSIVE_IMPACTS_LIVE 0x06fc6540ull  // hash 0xfc2fb742a0e6a6f3: 2 cells -> void
// Weapons > Fire Rounds. The stock setter 0x080FFE81EDA3499E {player index, bool} (linked
// 0x6bc4420) is byte for byte the Explosive Rounds setter, the same player global, row leaf 0x78880
// (+0x9c) and +0x1050 component, and the same player-index check, but with the read-modify-write
// mask 0xdf / 0x6f: logical bit 1 of the same encoded +0x10a pair (bit 0, the Explosive Rounds bit,
// is preserved). Only these two setters write +0x10a. Readers of bit 1 (masks 0x6f / 0xdf):
// 0x27cf91a and the impact handler 0x8265ff3 (beside the bullet consumer). Its stock caller (script
// 0xCB466D0841607AEC func_041664, delegate key 0xFB44E82B) is not gated on a weapon. "Fire" is the
// effect by the order of the family (explosive ammo, fire ammo, explosive melee at bit 2, a bit 3
// read with 0x3f / 0x7f).
#define GTAVI_SET_PLAYER_FIRE_IMPACTS_LIVE 0x06fc4420ull  // hash 0x080ffe81eda3499e: 2 cells

// --- Carry More Longarms. Setter 0x8534B36C6846E0EF {inventory id, limit} -> bool (linked
// 0x6d80200; declared unnamed in one stock script, which passes 1): under the native mutex it
// resolves the inventory through 0x1c681d0 and calls 0x56e80a0(inv + 0x190, limit), which stores
// clamp(limit, 0, view+0x24c) at view+0x234 and counts category 3 with 0x1ed07d0(owner, 3, 1, -1);
// at or under the new limit it returns (jle 0x56e81fc: raising moves nothing); above it, it submits
// storage moves for the excess (0x40490b0 at 0x56e81da). The bool reports only that the inventory
// resolved. Plain: no owner lookup within four levels (the call 0 at 0x56e812b is a null-guarded
// weak stub). The count walks the inventory list (+0x3b8, count +0x3b4) in iterator mode 0
// (0x1ed0ff0's fourth argument, 0 from 0x1ed0829, kept at iterator +0x88): item +0x78 -> +0x28 ->
// +0x10 -> dword +0x30 compared with the category (0x1ed0a5f-0x1ed0a6b); a filter callback
// (0x1ed0ad3) can only skip items, so counting every list item of category 3 is an upper bound.
// Object offsets (inv + 0x190 + view):
#define GTAVI_INVENTORY_SET_LONGARM_LIMIT_LIVE 0x07180200ull  // hash 0x8534b36c6846e0ef: 2 cells
#define GTAVI_INV_MAX_LONGARMS_OFF 0x3c4u      // view +0x234 MaxLongarms (the effective limit)
#define GTAVI_INV_DEFAULT_LONGARMS_OFF 0x3ccu  // view +0x23c DefaultMaxLongarms (the reset source)
#define GTAVI_INV_MAXMAX_LONGARMS_OFF 0x3dcu   // view +0x24c MaxMaxLongarms (the setter's ceiling)
#define GTAVI_CARRY_CATEGORY_LONGARM 3u        // the type's +0x30 category the count compares
// Shortarms and melee have no setter native. The room check (0x398f230) reads the view on every
// call (shortarms against the category 2 count at 0x398f615, melee against category 1 at
// 0x398f6a4), and the view reset (0x56e7820) reloads both firearm limits from their defaults, so
// the defaults are written too. Melee has no default and no ceiling field.
#define GTAVI_INV_MAX_SHORTARMS_OFF 0x3c8u      // view +0x238 MaxShortarms (written directly)
#define GTAVI_INV_DEFAULT_SHORTARMS_OFF 0x3d0u  // view +0x240 DefaultMaxShortarms (reset source)
#define GTAVI_INV_MAX_MELEE_OFF 0x3d4u          // view +0x244 MaxMelee (written directly)
#define GTAVI_INV_MAXMAX_SHORTARMS_OFF 0x3e0u   // view +0x250 MaxMaxShortarms (the reset's clamp)
#define GTAVI_CARRY_CATEGORY_SHORTARM 2u
#define GTAVI_CARRY_CATEGORY_MELEE 1u

// --- See-Through. Each wrapper embeds its own hash and resolves the handle through the entity
// lookup (linked 0x6ccc70) with the class check 0xb1389614. None reaches the per-script owner
// lookup (0x161a70) within four direct-call levels (SET_ENTITY_VISIBLE, which calls it directly, is
// the positive control): plain. SET {entity(2), int alpha, bool skin} -> the setter (linked
// 0xa7c350): a 96-entry table of 0x18 records keyed by entity (+8 alpha, +0xc frame, +0x10 byte);
// no free entry = nothing written. It also sets entity flags +0x34 (0x1000 skin / 0x400 not;
// 0x2000000 when alpha is 0, which we never send: Invisible is its own row). GET {entity(2)} ->
// int: the table entry's alpha, else byte +0x90 of the entity, and 255 for a handle that resolves
// to nothing (so a readback of 255 is a restore only on an entity DOES_ENTITY_EXIST confirms).
// RESET {entity(2)} (linked 0x6ba65f0) releases the entry and clears the flags. Nothing has been
// seen on screen.
#define GTAVI_GET_ENTITY_ALPHA_LIVE 0x06f5c0c0ull    // hash 0xb050d415e44afe9d: 2 cells -> int
#define GTAVI_SET_ENTITY_ALPHA_LIVE 0x06f5ca20ull    // hash 0xe2618458f20896d4: 4 cells
#define GTAVI_RESET_ENTITY_ALPHA_LIVE 0x06f5f860ull  // hash 0xb88626548bb4610b: 2 cells

// --- Vehicle Weapons (vehicle_weapons.c). FIRE_SINGLE_BULLET 0x95D5986334365DE0 (linked
// wrapper 0x6bc6190, handler 0x6c0d8a0): plain, the native mutex only (the wrapper locks 0xe6b6f10,
// calls the handler with args[0], unlocks); no script-resource registration in the handler
// (0x6c0d8a0..0x6c0dfcf). One cell: a pointer to a 112-byte block the stock callers zero, then
// fill: start +0x00 and end +0x10 (16 bytes each: x, y, z, 0), the weapon +0x20 (u32; a weapon spec
// hash: the handler looks it up with 0x1e4c0b0 and does nothing when it is unknown), damage +0x24
// (f32; negative or NaN does nothing), speed +0x28 (f32; no stock caller writes it), owner ped
// +0x2c, ignored entity +0x3c and target +0x4c (16-byte handles, all zero = none), then bytes
// +0x5c..+0x63 the handler reads as flags (meaning not decoded). Stock (148 calls with the block
// set up in view): +0x5c = 1 on 145, +0x5d/+0x5e/+0x5f/+0x61 mostly 1, +0x60 and +0x62 mostly 0;
// damage 0, 50, 150, 200, 300; specs such as the polymer pistol, the carbine, the heavy sniper and
// the RPG. The worker copies the usual flags, owner = you, ignored = your vehicle (so the shot
// cannot hit the car it leaves), speed 0. No preload: neither REQUEST_WEAPON_ASSET nor any
// streaming call exists for it, and no stock caller loads anything first (151 sites). Not
// established: whether rockets show their mesh and whether a shot sent from the worker hits
// anything (hardware; nothing reads a shot back).
#define GTAVI_FIRE_SINGLE_BULLET_LIVE 0x06fc6190ull  // hash 0x95d5986334365de0

// --- Animal companions. Both wrappers embed their hash and reach no owner lookup (0x161a70) within
// four direct-call levels (SET_ENTITY_VISIBLE is the positive control): plain. GET_IS_ANIMAL
// {entity(2)} -> bool (type byte +0x30 == 3 and the animal lookup on +0x9c).
// TASK_COMBAT_ANIMAL_CHARGE_PED {animal(2), target(2)}: the target is resolved with the ped class
// check 0x94821659, then the task is given through the task give linked 0x30584d0 with task id 0x16
// (22): TASK_COMBAT_PED gives 21 the same way. Declared 6 cells (stock passes 1/0 in cells 4 and
// 5); cells 4-5 unread by the PS5 wrapper, so argc 4 drops nothing. A group join of an animal has
// not been observed.
// Not used: TASK_FOLLOW_TO_OFFSET_OF_ENTITY (14 cells, their roles not derived) and
// _SET_ANIMAL_IS_WILD (its readback needs a component leaf; a change frees the tuning copy).
#define GTAVI_GET_IS_ANIMAL_LIVE 0x06f5b050ull  // hash 0x0bab99d665eff0e3: 2 cells -> bool
#define GTAVI_TASK_COMBAT_ANIMAL_CHARGE_PED_LIVE 0x07139420ull  // hash 0x30660c9711c55beb: 4 cells

// --- The player's group (observed: after a long teleport GET_PED_GROUP_INDEX(player) read empty,
// so no join was sent). The native (0x6c3dc40 -> 0x03cb2680) and the player-group entry's own
// lookup (0x030abf00) both take the ped's row from the leaf 0x005b45f0([ped+0x9c]) (no lock, no
// call), require count [row+0x18] > 0 and index byte [row+0x14] (0xff = none), then the group
// pointer from the table at linked 0x0b0f7508; kind [group+0x1260] 6 is the player's group (handle
// [0, 0x5000000000000 | byte +0x12e0]), other kinds need metadata +0x12f0 owned by the calling
// script and enabled (+0x22). The leader's id is [group+0xe80]. Read-only diagnosis.
#define GTAVI_PED_GROUP_ROW_LOOKUP_LIVE 0x009b45f0ull  // linked 0x005b45f0
#define GTAVI_PED_GROUP_TABLE_LIVE 0x0b4f7508ull       // linked 0x0b0f7508
#define GTAVI_PED_GROUP_ROW_COUNT_OFF 0x18u
#define GTAVI_PED_GROUP_ROW_INDEX_OFF 0x14u
#define GTAVI_PED_GROUP_KIND_OFF 0x1260u
#define GTAVI_PED_GROUP_LEADER_OFF 0xe80u
#define GTAVI_PED_GROUP_SLOT_OFF 0x12e0u
#define GTAVI_PED_GROUP_META_OFF 0x12f0u
#define GTAVI_PED_GROUP_META_ENABLED_OFF 0x22u
#define GTAVI_PED_GROUP_KIND_PLAYER 6
// The group's member pass (0x021cd9f0) removes a follower whose squared distance to the leader
// exceeds the square of the float at [group+0x101c] (0x021cf171..0x021cf1ea), and the group's
// reset (0x05bed149) is the only writer of that float: 30.0. A follower farther than that is out
// of the group by the next pass, whatever was sent. Slots are 0xc0 apart from [group+0x40]; a
// slot's first dword is its ped pool token (low 17 bits the pool index, 0x1ffff = empty).
#define GTAVI_PED_GROUP_SEPARATION_M 30.0f
#define GTAVI_PED_GROUP_SEPARATION_WIDE_M 10000.0f
#define GTAVI_PED_GROUP_SEPARATION_OFF 0x101cu
#define GTAVI_PED_GROUP_SLOT0_OFF 0x40u
#define GTAVI_PED_GROUP_SLOT_STRIDE 0xc0u
#define GTAVI_PED_GROUP_FOLLOWER_SLOTS 19u
#define GTAVI_PED_GROUP_TOKEN_NONE 0x1ffffu
// How the group is lost and set up again. The group's members are 20 slots of 0xc0 bytes from
// [group+0x30], ped token at +0x10 of each; slot 19 is the leader (its token is the +0xe80 above).
// The per-frame member pass 0x021cd9f0 removes a slot whose token is stale or whose ped is dead,
// the leader's included, and when the leader is dead (health <= 0 or death state 4) with a living
// follower it removes the leader and makes a follower the leader (0x021ce9bd,
// 0x021ce933..0x021cea7b). A removed leader has no row, so the reader returns empty for the rest of
// the session. The title's setup 0x030abdc0(owner) reads the ped at [owner+0x240], takes its group
// or republishes table slot 0 as kind 6 (0x030ac200), makes the ped its leader (0x02136980) and
// zeroes [owner+0xb6c]; world start calls it through 0x032f4c60 with owner = 0x00078880([player
// ped+0x9c]) + 0xa0, unchecked. Game thread only.
#define GTAVI_PLAYER_GROUP_SETUP_LIVE 0x034abdc0ull       // linked 0x030abdc0
#define GTAVI_PLAYER_OWNER_ARG_OFF 0xa0u
#define GTAVI_PLAYER_OWNER_PED_OFF 0x240u
// The member pass's test of a leader (0x021cdcaf..0x021cdd6a): the component 0x002864e0([ped+0x9c])
// (a leaf: no lock, no call, no write; 0 = none), its block at +0x20, the health float behind
// [block+0x68]+0x50 and the dword [block+0xa8]. A leader whose health is above zero is treated as
// down while that dword reads 4; what the value means is not known. The pass reads the block
// without a null check; the worker checks it.
#define GTAVI_PED_HEALTH_COMP_LOOKUP_LIVE 0x006864e0ull  // linked 0x002864e0
#define GTAVI_PED_HEALTH_COMP_BLOCK_OFF 0x20u
#define GTAVI_PED_HEALTH_BLOCK_STATE_OFF 0xa8u
#define GTAVI_PED_GROUP_LEADER_DOWN_STATE 4
// Observed crash: IS_PED_ON_FOOT (0x6c35ed0) reads [0x00011360([ped+0x9c]) + 0x3c0] without a null
// check (0x6c35fb9..0x6c35fbe). 0x00011360 is a leaf (no lock, no call: index the component table,
// slot 0x46). The worker reads it before every IS_PED_ON_FOOT. Of the worker's bound natives this
// is the only wrapper that uses it unchecked itself (a scan of every wrapper's 0x11360 calls; it
// did not follow what a wrapper calls). GET_CLOSEST_PED does so one call deeper for people who
// pass its earlier filters. Its helper 0x6c787e0 reads [0x00011360(..) + 0x650] at
// 0x6c7891c..0x6c78921. Keep GET_CLOSEST_PED in the diagnostic: a missing component can crash it.
#define GTAVI_PED_COMP_LOOKUP_LIVE 0x00411360ull  // linked 0x00011360
// The same scan's other unchecked use in a called native: PLAY_ENTITY_SCRIPTED_ANIM (0x6d3e6df)
// ORs [0x0001f230([ped+0x9c]) + 0xe4a] after only the ped class check; 0x1f230 is the same kind of
// leaf (slot 0x25). SET_PED_CAN_TELEPORT_TO_GROUP_LEADER (0x6c63060) has one too but is not called.
#define GTAVI_PED_ANIM_COMP_LOOKUP_LIVE 0x0041f230ull  // linked 0x0001f230
#define GTAVI_VEH_BOOST_MPS 15.0f        // added to the current speed (stock literals 10 and 15)
#define GTAVI_VEH_BOOST_MAX_MPS 80.0f    // never asked above this (about 290 km/h)

// --- Vehicle parts browser. A read-only walk of the customization registries, re-derived from this
// build's own lookups. Each *_PTR global holds a registry object pointer: +0x14 u32 count, +0x18
// u32* offsets (entry = [resource base] + offset; the game never uses offset 0), +0x20 / +0x21 the
// sorted flags (the game binary-searches by key only when +0x20 == 1 and +0x21 != 1, else it
// scans). Every entry: +0x10 definition*, +0x19 enabled (== 1), +0x1c key. Arrays inside a
// definition are {u32 capacity, u32 count, u32* data}.
// Item registry: key = token; def +0x0c category, +0x10 label key (install 0x0805c480, readback
// lookup 0x0069b3a0, the option resolver 0x02f44050).
#define GTAVI_VEH_ITEM_REGISTRY_PTR_LIVE 0x0d065280ull  // linked 0x0cc65280 (bss)
// Component registry: entries keyed by a token, +0x28 u64 = the model id they belong to (compared
// with [[ent+0x20]+0x60] by the preset native's worker 0x02115b10), def +0x24 count / +0x28 u32
// item tokens (passed to 0x02f44050, which resolves them in the item registry).
#define GTAVI_VEH_COMPONENT_REGISTRY_PTR_LIVE 0x0d065208ull  // linked 0x0cc65208 (bss)
// Preset (recipe) registry: entries keyed by the vehicle's recipe hash, data object +0x2e0; def
// +0x2c count / +0x30 u32 item tokens (copied by 0x055ea450 for the recipe check). The entry's
// parent lists (+0x4c/+0x50, +0x5c/+0x60) that 0x055ea450 also merges are NOT walked.
#define GTAVI_VEH_PRESET_REGISTRY_PTR_LIVE 0x0e0ecdd8ull  // linked 0x0dcecdd8 (bss)
#define GTAVI_VEH_RESOURCE_BASE_PTR_LIVE 0x0ea7dac0ull    // linked 0x0e67dac0 (bss)
// The class of each registry's entries: the vtable the game writes into a new entry just before it
// puts the entry into that registry. The game never checks them; for the walk they are a guard
// only, and every mismatch is counted in telemetry.
#define GTAVI_VEH_ITEM_VTABLE_LIVE 0x0a515b30ull
#define GTAVI_VEH_COMPONENT_VTABLE_LIVE 0x0a516330ull
#define GTAVI_VEH_PRESET_VTABLE_LIVE 0x0a5167a0ull
#define GTAVI_VREG_COUNT_OFF 0x14u
#define GTAVI_VREG_OFFSETS_OFF 0x18u
#define GTAVI_VREG_SORTED_OFF 0x20u
#define GTAVI_VENT_DEF_OFF 0x10u
#define GTAVI_VENT_ENABLED_OFF 0x19u
#define GTAVI_VENT_KEY_OFF 0x1cu
#define GTAVI_VCOMP_MODEL_OFF 0x28u
#define GTAVI_VCOMP_DEF_LIST_OFF 0x20u    // {cap, count +0x24, data +0x28}
#define GTAVI_VPRESET_DEF_LIST_OFF 0x28u  // {cap, count +0x2c, data +0x30}
#define GTAVI_VITEM_DEF_KEY_OFF 0x08u     // the token again (shipped records; telemetry check only)
#define GTAVI_VITEM_DEF_CATEGORY_OFF 0x0cu
#define GTAVI_VITEM_DEF_LABEL_OFF 0x10u
#define GTAVI_VITEM_DEF_FAMILY_OFF 0x18u
#define GTAVI_VEH_DATA_RECIPE_OFF 0x2e0u  // u32 recipe hash in the customization data object
// The recipe check {veh(2), token} -> bool, plain: 1 when token is in the vehicle's recipe list
// (merged parents included; it allocates and frees a temporary copy). Diagnostic positive control.
#define GTAVI_VEH_RECIPE_HAS_ITEM_LIVE 0x071ad230ull  // hash 0x2a3ef9b7c56c783a
// Money readout. Read-only: every balance is the summed quantity of currency_cash rows (item info
// +0x30) under a container, read with the inventory item reads above. _GET_ITEM_SLOT_MAX_COUNT {u32
// itemKey, u32 slot, (unread)} -> i32 (movsxd), plain, item database only: the slot's max count for
// the item, 0 when the item has no database row, negative = unlimited (stock capacity reader
// func_43F8A2).
#define GTAVI_ITEM_SLOT_MAX_COUNT_LIVE 0x06ff4360ull  // hash 0x1d895ab517f1af41
// Season: 0 cells -> 1, plain (12 stock calls; discoverables func_010785 compares the result with
// joaat("summer") and joaat("autumn") to pick the dry-lightning recipe). Read-only.
#define GTAVI_GET_SEASON_HASH_LIVE 0x06fc9b10ull  // hash 0xa8dea12430b4dbda
// Player > Fast Run: ped (2 cells) + f32 move-rate multiplier, 3 cells -> void, plain (1 stock
// call, rate 0x3F933333 = 1.15f).
#define GTAVI_SET_PED_MOVE_RATE_OVERRIDE_LIVE 0x07060ef0ull  // hash 0x5af5c62ef7a407f0
// Player > Fast Run release: ped (2 cells) -> void, plain; clears the override flag only (7 stock
// calls in 4 files, paired with the setter's role in 0x46FDB3AD0E99943B). Unnamed stock native; the
// name is ours.
#define GTAVI_CLEAR_PED_MOVE_RATE_OVERRIDE_LIVE 0x07053c80ull  // hash 0xa61f8f084be6748a
// Texture key test: one 64-bit pool key cell -> bool, plain (takes the native mutex). Unnamed
// in stock, with 10 calls in 7 files.
#define GTAVI_TEXTURE_KEY_RESOLVES_LIVE 0x07166630ull  // hash 0xd1acb47f05307118
// Texture request / handle test / cleanup. Request: 3 cells
// (managed key array, cancellation token 0, type token) -> Task, pinned (registers with the current
// script's resource record); for one key the handle is the key. Test: key -> bool, plain. Cleanup:
// key -> void, pinned to the same home script.
#define GTAVI_TEXTURE_REQUEST_LIVE 0x071662e0ull       // hash 0xbd5ab7ae2f0dabe6
#define GTAVI_TEXTURE_HANDLE_READY_LIVE 0x07166690ull  // hash 0xcbefb608075b7a5b
#define GTAVI_TEXTURE_RELEASE_LIVE 0x07166780ull       // hash 0x22a0b8ad97fcfb23
// Texture draw: 15 cells -> void, plain: key, handle,
// centre x, y, width, height (normalized), rotation, R, G, B, A (0-255), u0, v0, u1, v1. Immediate
// mode (every frame); draws only a valid, ready handle holding the key.
#define GTAVI_TEXTURE_DRAW_LIVE 0x06f848f0ull  // hash 0x8d4db9b0a2ce7065
// The request's type token, computed like the engine (0x3bfaea0): from [holder + 0x48] step down
// 0x38-byte VM frames to the first with a nonzero +0x18; its module (+0x08) lists imports (count u32
// +0x144, array +0x148, 0x18 bytes: +0 module, +0x10 type start, +0x14 end). The native program's
// import spans 4,028 types; the texture Task type is its #2382, checked by the hashes of #2371 and
// #2386 (descriptors at [module + 0x30], 0x88 bytes, hash at +0x10).
#define GTAVI_VM_TOP_FRAME_OFF 0x48u
#define GTAVI_VM_FRAME_SIZE 0x38u
#define GTAVI_VM_FRAME_MODULE_OFF 0x08u
#define GTAVI_VM_FRAME_LOCALS_OFF 0x18u
#define GTAVI_VM_MODULE_TYPES_N_OFF 0x2cu
#define GTAVI_VM_MODULE_TYPES_OFF 0x30u
#define GTAVI_VM_MODULE_IMPORTS_N_OFF 0x144u
#define GTAVI_VM_MODULE_IMPORTS_OFF 0x148u
#define GTAVI_VM_IMPORT_SIZE 0x18u
#define GTAVI_VM_TYPE_SIZE 0x88u
#define GTAVI_VM_TYPE_HASH_OFF 0x10u
#define GTAVI_TEX_TOKEN_NATIVE_TYPES 4028u
#define GTAVI_TEX_TOKEN_INDEX 2382u
#define GTAVI_TEX_TOKEN_CHECK_A 2371u
#define GTAVI_TEX_TOKEN_CHECK_A_HASH 0x9577a75ef2eb2112ull
#define GTAVI_TEX_TOKEN_CHECK_B 2386u
#define GTAVI_TEX_TOKEN_CHECK_B_HASH 0x9602c4a373e5350bull
// Player > Performances (stock clip on the player). Dictionary and clip are u32 hashes
// zero-extended in one cell each. Request / loaded / remove register with the calling script
// (pinned to the home script, like REQUEST_MODEL); play / is-playing / stop are plain.
#define GTAVI_DOES_ANIM_DICT_EXIST_LIVE 0x070d1830ull       // hash 0xf280eaf2ac80bb34: 1 -> 1, plain
#define GTAVI_REQUEST_ANIM_DICT_LIVE 0x070d12e0ull          // hash 0xcde06b4b579d5d52: 1 -> 0, pinned
#define GTAVI_HAS_ANIM_DICT_LOADED_LIVE 0x070d1940ull       // hash 0xff64bf35d8009017: 1 -> 1, pinned
#define GTAVI_REMOVE_ANIM_DICT_LIVE 0x070d0d30ull           // hash 0xac5cc2b9b89cebaf: 1 -> 0, pinned
#define GTAVI_PLAY_ENTITY_SCRIPTED_ANIM_LIVE 0x0713e140ull  // hash 0xb818030e885e113a: ped(2) + block -> 0
#define GTAVI_IS_ENTITY_PLAYING_ANIM_LIVE 0x06f63630ull     // hash 0x593b6eb7211b62a3: ent(2) dict clip flag -> 1
#define GTAVI_STOP_ANIM_TASK_LIVE 0x0711d1c0ull             // hash 0x2bf15ff56800c95e: ped(2) dict clip f32 -> 0
// Teleport > Enter Last Vehicle: 0 cells -> vehicle handle (2 cells), plain (14 stock calls in 8
// files). Read-only.
#define GTAVI_GET_PLAYERS_LAST_VEHICLE_LIVE 0x07083f00ull  // hash 0xf4f4e615d069188d

// Player > Focus. Ped (2 cells) + slot. The charge getter reads ability +0x58 as one float (a
// failed subject lookup also reads 0); the active getter one bit at +0xb9; the fill request clamps
// a finite fraction to [0, 1], scales it by the ability's effective scale and submits it, returning
// nothing. Stock fills the player's slot 0 with 1.0 (14 calls), then activates it in one helper.
// All three take only the native mutex: plain.
#define GTAVI_SPECIAL_ABILITY_GET_CHARGE_LIVE 0x07087590ull     // hash 0xcb46515410d66217
#define GTAVI_IS_SPECIAL_ABILITY_ACTIVE_LIVE 0x07080f40ull      // hash 0x82569a0f4e9ddc34
// Never fill with 0x74c5d2daf356c98e (0x06c87cb0): it REPLACES the charge from the alternate scale
// (+0x54), so one 1.0 set Lucia's charge to 20 against a trained 10. Refill uses the additive form:
// actor (2 cells), slot, binary32 fraction, ordinary-limit override (0: a row at or above its
// ordinary limit gets nothing, prior charge kept), ordinary-scale selector; 6 cells -> 0, plain
// (native mutex only; 55 stock calls in 21 files, the comparison caller 0x5A0F5200818021F8 sends
// fraction 1 with both trailing cells 0 to slots 0 and 1).
#define GTAVI_SPECIAL_ABILITY_ADD_FRACTION_LIVE 0x07088700ull  // hash 0x8c63a2329e25363c
// Item keys (joaat of the names). Quantity = dollars.
#define GTAVI_ITEM_CURRENCY_CASH 0x7c407083u  // currency_cash: the only money item
#define GTAVI_ITEM_CASH_WALLET 0x7b78a969u    // currency_container_wallet: Pocket Cash
#define GTAVI_ITEM_BANK_CHECKING 0x33d93b8cu  // bank_checking: BuckMe Checking root
#define GTAVI_ITEM_BANK_SAVINGS 0x3cc125deu   // bank_savings: BuckMe Family Savings root
#define GTAVI_ITEM_BANK_FROZEN 0xb26ad4a1u    // bank_frozen: holds checking while locked
// The slot of each account box under its root (3rd-party save layout; not in the corpus or the
// ELF). A row's slot in a box or the wallet comes from DEFAULT_SLOT(currency_cash, its parent key).
#define GTAVI_SLOT_CASH_CONTAINER 0x58dd14dau  // slotid_currency_cash_container
#define GTAVI_SLOT_CASH_POCKET 0xf8248dc6u     // slotid_currency_cash_20000 (the wallet row's slot)
// Inventories searched for the shared accounts after the player's own (which one holds them is
// open).
#define GTAVI_MONEY_INV_FIRST 0xc0000002u
#define GTAVI_MONEY_INV_LAST 0xc0000008u

// Animation registry: the ClipStore and its records. The worker reads the store header, slot bitmap
// and pool entries; a dictionary or clip only while it holds its own request on that dictionary.
#define GTAVI_CLIPSTORE_LIVE 0x0eab7988ull  // the ClipStore object (linked 0x0e6b7988)
#define GTAVI_CS_SLOTS_OFF 0x10u            // u32 slot count (the iteration bound)
#define GTAVI_CS_ENTRIES_OFF 0x38u          // pool entry array (16-byte entries)
#define GTAVI_CS_STRIDE_OFF 0x40u           // u32 entry stride (0x10)
#define GTAVI_CS_CAP_OFF 0x44u              // u32 pool capacity
#define GTAVI_CS_USED_OFF 0x48u             // u32 pool used count
#define GTAVI_CS_BITMAP_OFF 0x58u           // occupancy bitmap (bit slot & 7 of byte slot >> 3)
#define GTAVI_CS_REGISTERED_OFF 0x98u       // u32 registrar count
#define GTAVI_CS_INIT_OFF 0xa0u             // u8, nonzero once initialised
#define GTAVI_CS_STRIDE 0x10u
#define GTAVI_CS_ENTRY_HASH_OFF 0x08u       // u32 dictionary hash in a pool entry (+0x00: the dictionary)
#define GTAVI_CLIPDICT_NAME_OFF 0x38u       // {char*, u16 len, u16 cap}
#define GTAVI_CLIPDICT_MAP_OFF 0x48u        // clip map buckets (node {u64 key, crClip*, next})
#define GTAVI_CLIPDICT_MAP_N_OFF 0x50u      // u32 bucket count
#define GTAVI_CLIPDICT_HASH_OFF 0x68u       // u32 dictionary hash
#define GTAVI_CLIP_NAME_OFF 0x28u           // {char*, u16 len} "pack:/name.clip"
#define GTAVI_CLIP_SECONDS_OFF 0x78u        // f32 length in seconds (inferred)

// Actor Sandbox (recruit existing people). Positions are packed like the teleport: cell 0 = x | y
// << 32 (f32), cell 1 = z. Handles and group indexes are 2 cells. GET_CLOSEST_PED(pos(2), radius,
// b, b, &out(2 cells), b, b, b, b) -> bool, plain (stock 0, 1, &, 0, 1, 1, 0); it crashes on a
// person without a component (GTAVI_PED_COMP_LOOKUP_LIVE), so only the diagnostic probe calls it.
// GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(player, &out) -> bool, plain. Group join / member test /
// teleport-to-leader and no-longer-needed register with the calling script: pinned to the home
// script, like the vehicle claim.
#define GTAVI_GET_CLOSEST_PED_LIVE 0x070385b0ull                      // hash 0x58807e9b3cc54789: 10 -> 1
#define GTAVI_GET_ENTITY_PLAYER_IS_FREE_AIMING_AT_LIVE 0x07084830ull  // hash 0xf47cf152597e83ee: 2 -> 1
#define GTAVI_IS_PED_HUMAN_LIVE 0x070343c0ull                         // hash 0x566d8862467ff9e2: 2 -> 1
#define GTAVI_IS_PED_A_PLAYER_LIVE 0x07036f70ull                      // hash 0x73934974edacb3cb: 2 -> 1
#define GTAVI_IS_PED_DEAD_OR_DYING_LIVE 0x0703df50ull                 // hash 0x7736afc7cce82124: 3 -> 1
#define GTAVI_GET_PED_GROUP_INDEX_LIVE 0x0703dc40ull                  // hash 0x4b18598a0e9d1ecc: 2 -> 2, pinned
#define GTAVI_SET_PED_AS_GROUP_MEMBER_LIVE 0x07045990ull              // hash 0x9a24ce4a60cb7f01: 4 -> 0, pinned
#define GTAVI_REMOVE_PED_FROM_GROUP_LIVE 0x07042f10ull                // hash 0x04eb943d128bff80: 2 -> 0
#define GTAVI_IS_PED_GROUP_MEMBER_LIVE 0x0703e330ull                  // hash 0xcb98ee6e644fe1c7: 5 -> 1, pinned
#define GTAVI_SET_PED_CAN_TELEPORT_TO_GROUP_LEADER_LIVE 0x07062f70ull  // hash 0x4c0db9b8d1d0bdbf: 5 -> 0, pinned
#define GTAVI_SET_GROUP_SEPARATION_RANGE_LIVE 0x07052fe0ull            // hash 0x73011b1bbefd387a: 3 -> 0, pinned
// Task-carried follow: {ped(2), target(2), offset(2), speed, timeout(-1), stop_range, 0, persist(1), 0, 0, 0}.
// Submits script task 68 (0x44) through the stock task give.
#define GTAVI_TASK_FOLLOW_TO_OFFSET_OF_ENTITY_LIVE 0x0713c070ull  // hash 0xca847381cfb51bd1: 14 -> 0
#define GTAVI_ACTOR_FOLLOW_TASK 68u
// Group size and in-any-group readings for the join failure snapshot, and the downed-target
// readings for Attack.
#define GTAVI_GET_GROUP_SIZE_LIVE 0x07036e40ull                      // hash 0xa35f65ba7219601c: 4 -> 0, pinned
#define GTAVI_IS_PED_IN_GROUP_LIVE 0x07037200ull                     // hash 0x2b53008ba76e353a: 3 -> 1
// Looked At comparison (read only; plain: the native mutex only). TARGET {player index 0, ptr
// out16} -> bool (4 stock calls): the +0x1098 component's mode byte +0x1010 in {1, 2, 3}, a
// generation-checked entity at +0xfc0, written only on success (mode 2 is a point: no entity).
// INTERACTION {player index, ptr out16, 0, 0} -> bool (32 stock calls, the last two always 0): a
// separate +0x14f0 token, +0x10b8 required, an extra ped gate.
#define GTAVI_GET_PLAYER_TARGET_ENTITY_LIVE 0x0707fc30ull  // hash 0x6637598f5199c222: 2 -> 1
#define GTAVI_GET_PLAYER_INTERACTION_TARGET_ENTITY_LIVE 0x070866d0ull  // hash 0x3cd0db1ec11e0857: 4 -> 1
// The aim diagnostic's other two getters (plain: the native mutex only). Same contract as the two
// above: {player index 0, ptr out16} -> bool, written only on a hit. The corpus calls the first the
// free-aim closest entity (27 stock calls); the second is unnamed (1 stock call) and answers only
// entity type 2.
#define GTAVI_GET_PLAYER_FREE_AIM_CLOSEST_ENTITY_LIVE 0x070874d0ull  // hash 0x13eb5e998516c3ba: 2 -> 1
#define GTAVI_GET_PLAYER_AIM_ENTITY_C60B_LIVE 0x07087290ull          // hash 0xc60b3730990c83e4: 2 -> 1
// The lens and speed read (plain: the native mutex only; read only). SPEED {ped(2), f32 move blend
// ratio} -> f32 m/s: the ratio is clamped to 0..3 and looked up in the ped component's speed block
// (+0x1424; below 0.1 it answers 0; a set dirty byte +0x148c makes the game refill the block first,
// as its own readers do). The component comes from the leaf below and is null-checked by the
// callee; 0 also for an entity that is not a ped. The corpus declares the hash as a move blend
// ratio for a speed; the wrapper converts the other way (3 stock calls, one with the literal 3.0).
// GET_GAMEPLAY_CAM_FOV {} -> f32: director +0x1d0, the director pointer read without a check (10
// stock calls).
#define GTAVI_PED_SPEED_FOR_MOVE_BLEND_LIVE 0x07039550ull  // hash 0xf9862919b940d57e: 3 -> 1
#define GTAVI_GET_GAMEPLAY_CAM_FOV_LIVE 0x06f1a470ull      // hash 0x311391af095691a5: 0 -> 1
// Where the weapon records are (plain: the native mutex only; read only). {entity(2)} -> the
// entity's inventory id, sign-extended, or -1: for a null handle, a handle that resolves to
// nothing, an entity that is not the class the getter asks for, and one with no inventory object
// (11 stock calls; unnamed in the corpus, the name is this project's).
#define GTAVI_VEHICLE_INVENTORY_ID_LIVE 0x06fe47f0ull  // hash 0xe4281958371dfeec: 2 -> 1
// The leaf the speed native takes the ped's component from (no lock, no call; slot 0x2c).
#define GTAVI_PED_MOTION_COMP_LOOKUP_LIVE 0x00411500ull  // linked 0x00011500
// The camera director pointer the getter above reads; the active camera is at +0x910, its lens at
// +0x280 (else +0x278), the focal length at lens +0x60 with its valid byte at +0x64.
#define GTAVI_CAM_DIRECTOR_PTR_LIVE 0x0b1b8a30ull  // linked 0x0adb8a30
// Part names. GET_VALUE {item, type, index, 0} -> the label hash, 0 on any miss (plain: the native
// mutex only). The text block request and delete {hash} read the script holder: call them with the
// home script pinned; the is-loaded check {hash} -> bool is plain.
#define GTAVI_ITEMDATABASE_LOCALIZATION_GET_VALUE_LIVE 0x06ff5c70ull  // hash 0x23129158651a9ef0: 4 -> 1
#define GTAVI_TEXT_BLOCK_REQUEST_LIVE 0x071104a0ull                   // hash 0x0aefbbf666eba88c: 1 -> 1
#define GTAVI_TEXT_BLOCK_IS_LOADED_LIVE 0x07110690ull                 // hash 0xdbab40d05dcf1c47: 1 -> 1
#define GTAVI_TEXT_BLOCK_DELETE_LIVE 0x07110320ull                    // hash 0xb256518b77dab261: 1 -> 0
#define GTAVI_IS_PED_FATALLY_INJURED_LIVE 0x07044ee0ull              // hash 0xa912a57f27c6baf8: 2 -> 1
#define GTAVI_WAS_PED_KNOCKED_OUT_LIVE 0x0703f580ull                 // hash 0x153112de9e89808c: 2 -> 1
// Take the Wheel's wait at the wheel (6 cells -> void, plain; stock arg4 33 x24, 24 x21, 34 x14).
#define GTAVI_TASK_VEHICLE_TEMP_ACTION_LIVE 0x07131580ull            // hash 0x4cc61ed63bd62311: 6 -> 0
// SET_DRIVE_TASK_CRUISE_SPEED (hash 0x82ce26f7a3647b42, wrapper linked 0x6d34f40; the wrapper's own
// error path stores that hash): {ped(2), float}, void. Acts only when the ped is in a vehicle whose
// resolved driver is that ped; writes min(speed, 256.0) to the vehicle AI's current task +0x1d4,
// with no task-class check, so the worker calls it only while its drive (205) reads active.
// Walking Style (derived from the wrappers): the gait profile set {ped(2), u32 key} (linked
// 0x6c58110: identity, ped type 94821659, a zero key refused before the component, then
// `mov [comp+0x1610], key`) and clear {ped(2)} (linked 0x6c5bc40: same guards,
// `mov dword [comp+0x1610], 0`). Neither returns anything or sends a task.
#define GTAVI_PED_GAIT_SET_LIVE 0x07058110ull    // hash 0x8ff7d24e3a0c8899: 3 -> 0
#define GTAVI_PED_GAIT_CLEAR_LIVE 0x0705bc40ull  // hash 0xba5fd42bd0178906: 2 -> 0
// The component both use: a leaf (ped type 0x60000, slot 0x2e; 0 when the slot is 0xffff).
#define GTAVI_PED_GAIT_COMP_LOOKUP_LIVE 0x00856cf0ull  // linked 0x00456cf0
#define GTAVI_PED_GAIT_KEY_OFFSET 0x1610u  // the raw profile key (0 = none: the configured lanes)
// Fighting Style (derived from the wrappers): select {ped(2), u32 key} (linked 0x6c45e90: identity,
// ped type 94821659, component 0x1fd28c0 created if missing, then 0x1fd2930 writes the raw key
// +0x10c88 and the effective type +0x5b0, and 0x1fd2880 sets the override bit 0x40 at +0x10dbc) and
// the return to context {ped(2)} (linked 0x6c4c390: the existing component 0x1421a0(entity +0x9c),
// 0x2174870 re-evaluates the context key, then `and byte [comp+0x10dbc], 0xbf`). Neither returns
// anything.
#define GTAVI_PED_BRAWL_SET_LIVE 0x07045e90ull    // hash 0xd7732a927457c33b: 3 -> 0
#define GTAVI_PED_BRAWL_RESET_LIVE 0x0704c390ull  // hash 0x1634b203627201d2: 2 -> 0
#define GTAVI_PED_BRAWL_COMP_LOOKUP_LIVE 0x005421a0ull  // linked 0x001421a0
#define GTAVI_PED_BRAWL_KEY_OFFSET 0x10c88u     // the raw style key
#define GTAVI_PED_BRAWL_FLAGS_OFFSET 0x10dbcu   // bit 0x40: an explicit style is on
#define GTAVI_PED_BRAWL_OVERRIDE_BIT 0x40u
// Map reveals (read from both wrappers): the point discovery {xy packed, z, u32 group} (linked
// 0x6d15a90: the map's initialized byte, the group row, region 0x2cee480(xy); a zero region or a
// missing group writes nothing; else 0x8c9c510 stages the region, mode 2, flag 1; returns nothing)
// and the committed observer, same cells (linked 0x6d160e0 -> 0x2cee330; true also for a zero
// region, an empty group table or a missing group, so only a false before is a usable baseline).
#define GTAVI_MAP_DISCOVER_AT_LIVE 0x07115a90ull       // hash 0xa99134918ccb7bfd: 3 -> 0
#define GTAVI_MAP_IS_DISCOVERED_AT_LIVE 0x071160e0ull  // hash 0x7f9aa9034d23a7fb: 3 -> 1
// The map's initialized byte both wrappers test first.
#define GTAVI_MAP_FOG_INIT_LIVE 0x0b3a9500ull  // linked 0x0afa9500
#define GTAVI_MAP_STORY_GROUP 0x36548962u  // the Story map group every stock caller uses
// TASK_LEAVE_VEHICLE (wrapper linked 0x6d25e90): cells {ped(2), vehicle(2), u32 flags, ped(2)
// (optional), qword, u32 delay ms} into helper 0x6d6eab0; the stock zero form (flags 0, no ped, 0,
// 0) submits script task 53. Returns nothing.
#define GTAVI_TASK_LEAVE_VEHICLE_LIVE 0x07125e90ull  // hash 0x5b6f41fd2c24319e: 9 -> 0
// Ride in Front (read from the wrapper): the group passenger index {ped(2), i32 index} (linked
// 0x6af59d0: identity, ped type 94821659, the transport component 0x1fd9ec0 (created when missing),
// a tuning-dependent lower bound, then bits 3-7 of u16 +0xb18 = low byte of (index + 1) * 8;
// returns nothing). Stock sets 0 on its partner before the group join; the live reader 0x7cbfd80
// decodes (int8)byte >> 3 (index 0 -> 1, the front passenger). The worker reads through the pure
// lookup inside 0x1fd9ec0 (never creates).
#define GTAVI_SET_PED_GROUP_MEMBER_PASSENGER_INDEX_LIVE 0x06ef59d0ull  // hash 0x139430c3f4224726: 3 -> 0
#define GTAVI_PED_TRANSPORT_COMP_LOOKUP_LIVE 0x00954b60ull  // linked 0x00554b60
#define GTAVI_PED_TRANSPORT_SEAT_OFFSET 0xb18u  // bits 3-7: passenger index + 1 (signed)
#define GTAVI_SET_DRIVE_TASK_CRUISE_SPEED_LIVE 0x07134f40ull  // hash 0x82ce26f7a3647b42: 3 -> 0
// ACTIVATE_PHYSICS (hash 0x0f1df8cf8efcee52, wrapper linked 0x6c8f5f0; embedded the same way):
// {entity(2)}, void. 0x1676640 resolves the entity, admits types 2..4 (mask 0x1c) and needs the
// physics component (0x497140, null-checked); 0x167bba0 null-checks the body and clears its +0x10
// dword (subtype 2 goes through 0x167d670). Stock calls it on a car beside ENGINE_ON and unfreeze,
// so its own visible effect is not established.
#define GTAVI_ACTIVATE_PHYSICS_LIVE 0x0708f5f0ull  // hash 0x0f1df8cf8efcee52: 2 -> 0
#define GTAVI_TASK_STAND_STILL_LIVE 0x07122410ull                     // hash 0x126ce6a66e641ec1: 3 -> 0
#define GTAVI_CLEAR_PED_TASKS_LIVE 0x0711db30ull                      // hash 0xe9500d321e10c3ed: 4 -> 0
#define GTAVI_TASK_WANDER_STANDARD_LIVE 0x0712ba20ull                 // hash 0xd8b095e444631f88: 4 -> 0
#define GTAVI_SET_PED_AS_NO_LONGER_NEEDED_LIVE 0x06f6c5e0ull          // hash 0xc9ab631cda6a22bd: &handle -> 0, pinned

// Scenario playback. In-place start: handle(2), scenario hash, then the stock majority (0, 0, 0,
// -1.0f, 0) of 1,110 sites; plain (takes the native mutex, no script lookup). The using-scenario
// readback: handle(2), hash -> bool. Scenario names hash with joaat ("DPS_Stand" = 0x0cd5a298, 27
// stock calls). The stop is CLEAR_PED_TASKS(h, 1, 0), the dominant stock form (2,415 of 2,586).
#define GTAVI_TASK_START_SCENARIO_IN_PLACE_HASH_LIVE 0x07142870ull  // hash 0xedd6eab0adb4abc9: 8 -> 0
#define GTAVI_IS_PED_USING_SCENARIO_HASH_LIVE 0x070c8680ull         // hash 0xa837dd93cb2953ee: 3 -> 1

// Character Studio, read side. Appearance collections are {item, state} rows behind a handle
// gen << 16 | index. All four are plain. Never call the persistent outfit natives
// (FE3B247C095DE5E5, D6F4C201E1AFE58E): they write character records.
#define GTAVI_CS_ALLOC_LIVE 0x06faefa0ull         // hash 0xf3c87e2f9f2ff6b1: 0 -> 1 (handle, -1 = fail)
#define GTAVI_CS_COPY_CURRENT_LIVE 0x06fb3bc0ull  // hash 0xc4a66b60b1ab2291: ped(2), h -> 1
#define GTAVI_CS_COPY_BASE_LIVE 0x06fb4460ull     // hash 0x01905ce10f8f2159: ped(2), h -> 1
#define GTAVI_CS_RELEASE_LIVE 0x06faeea0ull       // hash 0x8d7fc24751107432: h -> 0
// The collection pool: slot count dword at +4, slot i at +8 + i * 0x80 (+0 token u64, +8 token u32 with the
// ready mask in bits 16-23, +0x4c row count, +0x50 rows, +0x78 generation u16, +0x7b valid byte, +0x7c prepared,
// +0x7d requested, +0x7e release deferred while the ped uses it). The item registry: the qword at the root points to 48-byte maps (map 0:
// +0x10 records, stride 0x58; +0x18 group count; +0x20 groups of 0xd0 bytes = 16 control bytes, top bit =
// empty, then 16 entries {u32 key, u32 index, u32}; +0x28 ready byte == 1). Record: +0 id, +4 parent,
// +0x08 state count, +0x18 category.
#define GTAVI_CS_POOL_LIVE 0x0b506568ull           // linked 0x0b106568
#define GTAVI_CS_REGISTRY_ROOT_LIVE 0x0e95fb00ull  // linked 0x0e55fb00
#define GTAVI_CS_SLOT_STRIDE 0x80u
#define GTAVI_CS_SLOT_ROWS_N_OFF 0x4cu
#define GTAVI_CS_SLOT_ROWS_OFF 0x50u
#define GTAVI_CS_SLOT_GEN_OFF 0x78u
#define GTAVI_CS_SLOT_VALID_OFF 0x7bu
// Character Studio apply, stock natives only. Fit 445E(h, desc = item | state << 32, ped(2), 0) ->
// bool, plain; stream 7CB2(h, cancel 0, type token) -> Task (completion only, ignored), PINNED;
// ready FCB8(q, d) -> bool, plain; apply 33E8(ped(2), q, d, 0) -> bool, plain (flag 0 = mode 2;
// never CB938A, which writes the per-model character table). The type token is native-program type
// #2783 (the texture's #2382 + 401): every stock 7CB2 caller resolves to #2783 under the per-script
// import offsets (checked in 5 scripts).
#define GTAVI_CS_FIT_LIVE 0x06fb0b90ull     // hash 0x445e49c55e96bd9e: 5 cells -> 1
// Edits of one collection, both plain. Add appends or restates a row and pushes nothing out; it is 0
// for an identical row, an unknown item and a state the item does not offer. Remove takes every row
// of the item.
#define GTAVI_CS_ADD_LIVE 0x06faf1d0ull     // hash 0x702229c7017811f7: h, item | state << 32 -> 1
#define GTAVI_CS_REMOVE_LIVE 0x06fb1940ull  // hash 0x015459341c6a1f83: h, item -> 1
#define GTAVI_CS_STREAM_LIVE 0x06fb5400ull  // hash 0x7cb2c44217ad78a0: 3 cells -> 1, pinned
#define GTAVI_CS_READY_LIVE 0x06fadd30ull   // hash 0xfcb8dfe9665755db: 2 cells -> 1
#define GTAVI_CS_APPLY_LIVE 0x06facbf0ull   // hash 0x33e80177b03da5b6: 5 cells -> 1
// The stock prepared-token getter: h -> 2 cells (q in the first, d in the low half of the second).
// It checks the low-16 index (sentinel included), bounds, generation and +0x7c/+0x7d both 1, then
// copies the slot's 12 token bytes, else the fallback global. A successful prepare writes the word
// 0x0100 at +0x7b (clearing the editable byte), so the editable-slot accessor cannot read a
// prepared slot: this getter can. Plain (native mutex only).
#define GTAVI_CS_PREPARED_TOKEN_LIVE 0x06fb5900ull  // hash 0xafa09f8beeee7fb7: 1 cell -> 2
#define GTAVI_CS_SLOT_ALLOCATED_OFF 0x7au  // u8, set by the fresh allocator; 0 after a reset
#define GTAVI_CS_STREAM_TYPE_INDEX 2783u
// The descriptor hash of native type #2783, observed live (token 45282 = import start 42499 + 2783,
// fail 0; sorts after #2386 as the hash-sorted table requires). The apply job streams only when the
// live hash equals it (0 would mean observe only: GTAVI_CS_AR_TOKEN_UNCONFIRMED).
#define GTAVI_CS_STREAM_TYPE_HASH 0xaf22fd63d109e336ull
// Wardrobe Witness (a read-only diagnostic). The mode-2 copy B50C(ped(2), h) -> bool: 3 cells -> 1,
// plain (native mutex only, no script lookup), 17 stock calls in 8 files; the same helper 29ac4b0
// as modes 0 and 1, both row classes admitted. The fitted reader 2165(ped(2)) -> a managed array: 2
// cells -> 1, PINNED (holder read at 0x6baf8cf: the current script's id selects its VM context; a
// null context or an unresolved array type is a null dereference, never a refusal), 84 stock calls
// in 23 files. Array (allocator 0xf869c0, appender 0xfa2510): +8 u32 count, +0xc u32 capacity,
// +0x10 u32 stride (16 here), +0x14 bit 0 set only for reference elements, elements at +0x28 + i *
// stride, each four u32 copied from a fitted entry's +0, +8, +0xc, +0x10 (0x6bafb33-0x6bafb4a).
// Stock (native.ysc.cs 9903-9961) tests the result for 0, then reads array_length and
// array_get_value: word +0 the item, +4 its state. A rejected ped returns an empty array
// (0x6bafb60). Allocated in the pinned script's GC heap: read at once, never kept.
#define GTAVI_CS_COPY_ALL_LIVE 0x06fb2990ull     // hash 0xb50c7619ae6b8700: ped(2), h -> 1
#define GTAVI_CS_FITTED_ROWS_LIVE 0x06faf880ull  // hash 0x21657ba953693a3b: ped(2) -> 1, pinned
#define GTAVI_CS_SLOT_AUX0_OFF 0x20u    // first auxiliary record stream: pointer; u16 count at +0x28
#define GTAVI_CS_SLOT_AUX0_N_OFF 0x28u
#define GTAVI_CS_SLOT_AUX1_OFF 0x38u    // second stream: pointer; u16 count at +0x40
#define GTAVI_CS_SLOT_AUX1_N_OFF 0x40u
#define GTAVI_CS_AUX_REC_SIZE 24u       // +0 u32 key, +8 u32 capacity, +0xc u32 length, +0x10 u32*
#define GTAVI_CS_FIT_ARR_COUNT_OFF 0x08u
#define GTAVI_CS_FIT_ARR_CAP_OFF 0x0cu
#define GTAVI_CS_FIT_ARR_STRIDE_OFF 0x10u
#define GTAVI_CS_FIT_ARR_FLAGS_OFF 0x14u
#define GTAVI_CS_FIT_ARR_DATA_OFF 0x28u
#define GTAVI_CS_TOKEN_NULL_D 0xff030025u
#define GTAVI_CS_MAP_SIZE 0x30u
#define GTAVI_CS_MAP_RECORDS_OFF 0x10u
#define GTAVI_CS_MAP_GROUPS_N_OFF 0x18u
#define GTAVI_CS_MAP_GROUPS_OFF 0x20u
#define GTAVI_CS_MAP_READY_OFF 0x28u
#define GTAVI_CS_GROUP_SIZE 0xd0u
#define GTAVI_CS_ENTRY_SIZE 12u
#define GTAVI_CS_RECORD_SIZE 0x58u
#define GTAVI_CS_REC_PARENT_OFF 0x04u
// How many states of its own an item has. The game's loops over the states stop at this number; the
// one before it, at +0x08, is most likely the room in the array, so it can be larger.
#define GTAVI_CS_REC_STATES_N_OFF 0x0cu
#define GTAVI_CS_REC_STATES_OFF 0x10u  // pointer to the item's own states (stride 0xb8, id at +0)
#define GTAVI_CS_STATE_STRIDE 0xb8u
#define GTAVI_CS_REC_CATEGORY_OFF 0x18u

// The title's tracked-IME active byte: the stock text helper 0x6f55d20 tests it at 0x6f55e24 and
// sets it only after a successful sceImeDialogInit (stub 0x8f67460 at 0x6f5604f; store at
// 0x6f56066); its poll 0x2567fa0 clears it at 0x2568040 before Term. Bit 0 set = the game's own
// keyboard is open: the menu does not ask for one of its own.
#define GTAVI_IME_ACTIVE_LIVE 0x0c775800ull  // linked 0x0c375800

// The person pool and the deletion of a spawned person.
#define GTAVI_PED_POOL_PTR_LIVE 0x0e0ece80ull  // linked 0x0dcece80 (stride 0x100, cap 600 observed)
#define GTAVI_SCRIPT_THREAD_OWNER_OFF 0x380u
#define GTAVI_DELETE_PED_LIVE 0x07033b20ull                        // hash 0x066c9a3a33f10ebf: &h -> 0, pinned
#define GTAVI_GET_NUM_FREE_SLOTS_IN_PED_POOL_LIVE 0x070443e0ull    // hash 0x356ea71dcec88712: 0 -> 1, plain

// Bodyguards. The stock ally-fighter helper (0x3FA675FA7AEC3F1E:46464-46515) applied verbatim;
// groups by joaat-verified name. All plain except SET_PED_RELATIONSHIP_GROUP_HASH (pinned). Never
// SET_RELATIONSHIP_BETWEEN_GROUPS (global, persistent).
#define GTAVI_SET_BLOCKING_OF_NON_TEMPORARY_EVENTS_LIVE 0x07064320ull  // hash 0x9268240b607556b2: 3 -> 0
// Pure read-only component leaves for exact raw baseline capture & readback of event blocking
// (linked 0x6c5720, bit 4 of +0x10), keep-task (linked 0x788d0, bit 20 of +0x24), and flee
// attributes (linked 0x1f230 = GTAVI_PED_ANIM_COMP_LOOKUP_LIVE, bitmask at +0x1570).
#define GTAVI_PED_BLOCK_COMP_LOOKUP_LIVE 0x00ac5720ull  // linked 0x006c5720
#define GTAVI_PED_BLOCK_FLAGS_OFF 0x10u
#define GTAVI_PED_BLOCK_FLAG_BIT 0x10u
#define GTAVI_PED_KEEP_COMP_LOOKUP_LIVE 0x004788d0ull   // linked 0x000788d0
#define GTAVI_PED_KEEP_FLAGS_OFF 0x24u
#define GTAVI_PED_KEEP_FLAG_BIT 0x100000u
#define GTAVI_PED_FLEE_ATTR_OFF 0x1570u
#define GTAVI_SET_PED_KEEP_TASK_LIVE 0x0703b950ull                     // hash 0xf043fd1068e2c789: 3 -> 0
#define GTAVI_SET_PED_COMBAT_ATTRIBUTES_LIVE 0x06f2fda0ull             // hash 0xf86a1fe660886b8c: 4 -> 0
#define GTAVI_SET_PED_FLEE_ATTRIBUTES_LIVE 0x07049640ull               // hash 0x837128368f5d2eec: 4 -> 0
#define GTAVI_SET_PED_COMBAT_MOVEMENT_LIVE 0x06f2f1e0ull               // hash 0x65042fa8b2635eff: 3 -> 0
#define GTAVI_GET_PED_COMBAT_MOVEMENT_LIVE 0x06f2f000ull               // hash 0x03514c0a2156dbed: 2 -> 1
#define GTAVI_SET_PED_COMBAT_ABILITY_LIVE 0x06f2e990ull                // hash 0xc94d0257389dd3f2: 3 -> 0
#define GTAVI_SET_PED_ACCURACY_LIVE 0x0703b740ull                      // hash 0xe2b62149851047a3: 3 -> 0
#define GTAVI_GET_PED_ACCURACY_LIVE 0x0703a980ull                      // hash 0x1343f329c80b52a9: 2 -> 1
#define GTAVI_SET_PED_COMBAT_RANGE_LIVE 0x06f2e230ull                  // hash 0x4dc1b684c39f98b8: 3 -> 0
#define GTAVI_GET_PED_COMBAT_RANGE_LIVE 0x06f2e160ull                  // hash 0x2471d05f0626080d: 2 -> 1
#define GTAVI_SET_PED_RELATIONSHIP_GROUP_HASH_LIVE 0x0705db90ull       // hash 0x7d62226d37f58b53: 3 -> 0, pinned
#define GTAVI_GET_PED_RELATIONSHIP_GROUP_HASH_LIVE 0x0705c570ull       // hash 0x9d26a0fb82422fb7: 2 -> 1
#define GTAVI_GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH_LIVE 0x070670c0ull  // hash 0xe84e1c71bd022f0f: 2 -> 1
#define GTAVI_SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH_LIVE 0x07068770ull  // hash 0xae786617524c0df9: 3 -> 0
#define GTAVI_REGISTER_HATED_TARGETS_AROUND_PED_LIVE 0x06f32640ull     // hash 0x407cab016ddd0cff: 4 -> 0
#define GTAVI_TASK_COMBAT_HATED_TARGETS_LIVE 0x07132350ull             // hash 0x5d642a687e7d4a9e: 10 -> 0
#define GTAVI_IS_PED_IN_COMBAT_LIVE 0x06f2ca30ull                      // hash 0x9959d871b7a60e03: 4 -> 1
#define GTAVI_SET_ENTITY_CAN_BE_DAMAGED_BY_RELATIONSHIP_GROUP_LIVE 0x06f73860ull  // hash 0x79b61feaf10e504e: 4 -> 0
#define GTAVI_GET_BEST_PED_WEAPON_LIVE 0x07179e20ull                   // hash 0x7477751d7b7c1671: 4 -> 1
#define GTAVI_SET_CURRENT_PED_WEAPON_LIVE 0x0717ebc0ull                // hash 0xab6883f352096d4d: 8 -> 0
// Return to Remembered Weapon (plain calls; names are interpretations of stock calls). CUR_GUID
// {ped(2), ptr out16} -> bool: the selected item's full GUID (both native halves nonzero, else the
// default GUID and 0). CAN_EQUIP_GUID {ped(2), ptr guid} -> bool: the ped's inventory holds that
// very item and it may be equipped (item flag +0x44 & 0x10 and a missing definition refuse).
// BY_GUID {ped(2), ptr guid, 0, 0, 0, 0, 4} as coastguardcargoship 061c1c. GET_CURRENT_PED_WEAPON
// {ped(2), ptr spec, 0, 0} -> bool (1,387 stock calls): the spec, written only on success (a
// failure leaves the caller's output as it was).
#define GTAVI_GET_PED_CURRENT_WEAPON_GUID_LIVE 0x07183fc0ull         // hash 0xc498b5e24b6de1d7
#define GTAVI_CAN_PED_EQUIP_WEAPON_GUID_LIVE 0x0717ccc0ull           // hash 0x080ed752edc9fb6e
#define GTAVI_SET_CURRENT_PED_WEAPON_BY_GUID_LIVE 0x07189450ull      // hash 0xc2a86dc7ed046a01
#define GTAVI_GET_CURRENT_PED_WEAPON_LIVE 0x0717d7e0ull              // hash 0x465fe2abc5781bb4
#define GTAVI_REL_PLAYER_ALLY 0xa448ef1cu   // joaat("REL_PLAYER_ALLY"): story companions' group
#define GTAVI_COMBAT_PROFILE_BUDDY 0x2c9c4e99u  // joaat("buddy"): the stock ally task profile
#define GTAVI_LO_MISSION_DEFAULT_PISTOL 0x8db35c42u
#define GTAVI_LO_LOADOUT_DEFAULT 0xafef2a99u  // the stock strip (allies released)
// The ClipStore registrar: entries {u32 hash, u32 value (slot in the low 22 bits; 0x3fffff none),
// u32 next} at +0x78, capacity +0x80, u32 buckets +0x88, bucket count +0x90; lookup buckets[hash %
// n], then next until 0xffffffff (observed live: its count matched the scan's).
#define GTAVI_CS_REG_ENTRIES_OFF 0x78u
#define GTAVI_CS_REG_CAP_OFF 0x80u
#define GTAVI_CS_REG_BUCKETS_OFF 0x88u
#define GTAVI_CS_REG_NBUCKETS_OFF 0x90u
#define GTAVI_CS_REG_ENTRY_SIZE 12u
// Objects sandbox v1. The ordinary object creator _0xB5D931480F975EE7 {model, xy, z, 1, 1, 0, 0, 1,
// 0, cancel 0, type token} -> Task (11 cells -> 1; 8 stock calls in 5 files; cells 3-6 are the
// literals (1, 1, 0, 0) in 5 of them, the wrapper never reads cell 5). PINNED: its creation core
// 0x6c2bf10 calls the owner id 0x161a70 and its Task builder 0x32db970 reads the script holder. The
// creation is asynchronous: the core submits a ticketed request and registers the Task under the
// ticket; the 16-byte object identity appears at Task +0x28 on completion (native.ysc.cs:40727
// reads it). DELETE_OBJECT {&handle} -> void (527 calls; PINNED: the script handler 0x28d14d0; an
// owner mismatch clears the caller's two words and can leave the object): pass a copy and read
// existence back. SET_ENTITY_HEADING {ent(2), f32} -> void, plain (192 calls; the stock literals
// 1.81, 1.3 and -1.515 read as radians, like GET_ENTITY_HEADING's return).
#define GTAVI_CREATE_OBJECT_TASK_LIVE 0x07018150ull  // hash 0xb5d931480f975ee7
#define GTAVI_DELETE_OBJECT_LIVE 0x07017650ull       // hash 0x78dd3d9c6ce6ebd9
#define GTAVI_SET_ENTITY_HEADING_LIVE 0x06f5fa60ull  // hash 0xba3b9ae430d463f9
// The creator's type token (cell 10) picks the Task type the builder allocates, resolved like the
// texture request's (gtavi_vm_type_token). Every stock caller resolves to native-program type
// #1443: native.ysc passes 1443 itself; 0x7CCF416188A4BC1F passes 32891 and its 7CB2 stream token
// 34231 = start + 2783 puts its native import at 31448; 0xED879E82B50285AA passes 35599 against
// 36939 - 2783.
#define GTAVI_OBJ_TASK_TYPE_INDEX 1443u
// Descriptor hash seen behind token 0x781f. A mismatch stops creation (GTAVI_OBJ_R_TOKEN).
// GTAVI_OBJ_R_TOKEN_UNCONFIRMED means no expected hash was set. The wrapper clears its own slot and
// the request's bookkeeping is erased on callback, so the Task is rooted in the same tick and read
// only through its root (GTAVI_GC_ROOT_* below; worker_core.h gc_*).
#define GTAVI_OBJ_TASK_TYPE_HASH 0x5a67ca801eb43ec7ull
#define GTAVI_OBJ_TASK_RESULT_OFF 0x28u  // 16-byte identity in the completed Task
// Completion (exact PS5): the create callback 6c2c6c0 may publish an empty GUID; the managed route
// writes state 5 at Task+0x12 (32d59a5) BEFORE the typed 16-byte result copy (32d5a04). So:
// state != 5 pending; 5 with a GUID completed; 5 still empty after a grace: no identity returned.
#define GTAVI_OBJ_TASK_STATE_OFF 0x12u  // read as one byte
#define GTAVI_OBJ_TASK_STATE_DONE 5u
// The managed ped creator: {model, XY, Z/pad, f32 heading, bool, bool, (unread), optional 12-byte
// record as cell 7 + cell 8 low32, bool, optional key list (1-16 nonzero dwords), cancellation
// reference (to the Task constructor 0x32db970), type token low32} -> Task. 13 cells; PINNED
// (mutex, owner id 0x161a70 via 0x2ac0790): it registers with the calling script, which then owns
// the delete guard (0x6c33c0d). Stock arcade 058727 (native::0118FC, mode 0x20) passes [model, XY,
// Z, 0f, 0, 1, 0, 0, 0, 1, 0, activity cancellation, token]; the worker passes the same with no
// cancellation reference (0). Stock D2601E252151E04B VM 093914 (mode 0, no key list) zeroes that
// field explicitly, so 0 has a stock precedent there, not in the arcade mode. The ped's 16-byte
// identity appears at Task +0x28 after state 5 at +0x12, like the object creator. Animals use the
// same creator (goat E92CB77A, rat 2EF967F2, outer mode 0 and the optional record route).
#define GTAVI_CREATE_PED_TASK_LIVE 0x0703a540ull  // hash 0xc3a8018f37c83a00
// The person creator's Task type and its descriptor hash (size 32, flags 00400022), observed live
// behind tokens 30611, 36845 and 43802, one per calling program. The person creator checks the
// live hash against GTAVI_PED_TASK_TYPE_HASH before creating anyone.
#define GTAVI_PED_TASK_TYPE_INDEX 1303u
#define GTAVI_PED_TASK_TYPE_HASH 0x50c400f33d4a0d55ull
// The engine's native-code GC roots. The pin 0x03bfaa60 takes the domain from TLS -0x12ac, pops a
// free slot from the domain's ring (int 0x41 when none: the worker checks the room first), stores
// the object at [entry+8][slot] and returns the slot; the release 0x03bfa840 zeroes the slot and
// pushes it back. The creators' wrappers release their own root the same way before returning
// (0x06c1826d). The minor collection 0x000b8b10 evacuates a nursery object (forwarded header bit 0)
// and rewrites the root slot in place, so a raw Task pointer is stale after a collection and
// unrooted after the callback erases the request's handle (0x032d5aaa).
// Between the creator's return and the pin: the minor collection 0x08aafda0 has two entries; the
// allocation path 0x08ab3670 is synchronous on the allocating thread and nothing allocates in that
// window (proved statically); the scheduled entry 0x08a37500 is dispatched indirectly, so its
// exclusion from the hooked tick is inferred from the stock wrappers, which return an unrooted
// pointer under the same assumption (not proved).
#define GTAVI_GC_ROOT_PIN_LIVE 0x03ffaa60ull      // linked 0x03bfaa60
#define GTAVI_GC_ROOT_RELEASE_LIVE 0x03ffa840ull  // linked 0x03bfa840
#define GTAVI_GC_ROOTS_LIVE 0x0afc2818ull         // linked 0x0abc2818: 0x30 B per domain
#define GTAVI_GC_DOMAIN_TLS_OFFSET 0x12acu
// IS_PED_IN_ANY_VEHICLE {ped(2), i32, i32, i32} -> bool, plain (4,812 stock calls; the dominant form
// 0, 0, 1 is used). What cells 3 and 4 select is unknown.
#define GTAVI_IS_PED_IN_ANY_VEHICLE_LIVE 0x06eecea0ull  // hash 0xe2da35f466854298
// The engine's bulk player-flag reset 0x5e29020 (the only engine writer of a 0 to flag 51 found)
// applies 237 {flag, value} rows from linked 0x9dbceb0; 16 rows set 1 (509, 4, 22, 23, 31, 70, 79,
// 84, 201, 202, 213, 216, 264, 308, 310, 764), the rest 0. The ride trace reads these to tell that
// reset (several flags moving to their row values on the 51 drop) from a script clearing 51 alone.
// Re-derive the reset table for each build.
#define GTAVI_PFLAG_RESET_TABLE_LINKED 0x09dbceb0ull
#define GTAVI_PFLAG_RESET_ROWS 237u
// Drunk. All four plain (the native mutex only). _SET_PED_DRUNKNESS {ped(2), bool enable, f32
// strength} -> void (110 stock calls in 33 files; enable 1 x93, strength 1.0f x62, 0.5 x9): enable
// on the ready drink channel 10, finite strengths clamped to [0,1], stored as the absolute level
// (wrapper 0x6c36950 -> 0x1655890).
#define GTAVI_SET_PED_DRUNKNESS_LIVE 0x07036950ull  // hash 0xa4fb052cbf9330aa
// _GET_PED_DRUNKNESS {ped(2)} -> f32 level (56 calls); 0 also for a missing actor or channel.
#define GTAVI_GET_PED_DRUNKNESS_LIVE 0x07038f80ull  // hash 0xb965429790489bbd
// The committed stage {ped(2)} -> int 0 sober .. 4 smashed (39 calls; controller +8; 0 also when absent).
#define GTAVI_GET_PED_DRUNK_STAGE_LIVE 0x0703db70ull  // hash 0xbc408ba01ca9b0aa
// The stock sober operation {ped(2)} -> void (42 calls): the disable path, which clears pending doses.
#define GTAVI_SET_PED_SOBER_LIVE 0x0703a050ull  // hash 0x11f9f41c1a1c8e20
// Weapon pickup. All three are owner-sensitive: the create resolves the current script's handler
// (0x28d14d0: holder[1] -> thread id +0x350 -> registered thread -> qword +0x380), dereferences it
// without a null check and registers the pickup under it (0x275e660); the handler's normal teardown
// drains it and requests the manager's removal. CREATE_PICKUP {key, xyz(2), flags, i32, i32, 0, 0,
// 0, guid(2), 0} -> pickup(2); the stock form (0xB27420D7168C6FF5 VM 055507: 0x2200080, -1, 1,
// zeros) is used.
#define GTAVI_CREATE_PICKUP_LIVE 0x07019370ull      // hash 0xc22a05a7045f73af
#define GTAVI_DOES_PICKUP_EXIST_LIVE 0x0701b7c0ull  // hash 0x52bf8b2e503e358a
// DOES_PICKUP_OBJECT_EXIST (2 cells -> 1, PINNED: d3 script holder read): the pickup's object,
// which goes on collection while the placement above can stay (observed).
#define GTAVI_DOES_PICKUP_OBJECT_EXIST_LIVE 0x0701f1d0ull  // hash 0x0825515c26104924
#define GTAVI_REMOVE_PICKUP_LIVE 0x070178c0ull      // hash 0x5132d54dcd772753
#define GTAVI_SCRIPT_THREAD_HANDLER_OFFSET 0x380u   // the handler the create registers under (0x28d17b7)
#define GTAVI_PICKUP_CREATE_FLAGS 0x2200080u
// The ordinary carbine pickup: c35cb8a9 -> reward 4e0437e4 -> preset 5f99671c -> weapon spec
// e685e32f (WEAPONSPEC_TACRIFLE_CARBINE_DEFAULT), plus a second reward of AMMO_MARKSMAN 10-20.
#define GTAVI_PICKUP_CARBINE_KEY 0xc35cb8a9u
#define GTAVI_PICKUP_CARBINE_SPEC 0xe685e32fu
// The other carbine pickup, the comparison selector's other branch: fe627bbf -> reward ac572320 ->
// preset ae11dba5 -> spec 298d4e30 (rifle group 39d5c192), plus a separate reward 84e77471. Absent
// from every owned row that was read, so it is the acquisition control (the carbine was already
// owned).
#define GTAVI_PICKUP_AUTORIFLE_CARBINE_KEY 0xfe627bbfu
#define GTAVI_PICKUP_AUTORIFLE_CARBINE_SPEC 0x298d4e30u
// People > Play As. The player transfer {player index, ped(2), flag, flag, flag} ->
// bool, PINNED (it takes the native mutex and the manager 0x5e2a040 calls owner id 0x161a70). The
// name says what it does here. The Boolean says only whether the target differed from the original
// player pointer: never proof.
#define GTAVI_CHANGE_PLAYER_PED_LIVE 0x0707c7a0ull  // hash 0x0ab768c90340657c: 6 -> 1, pinned
// Play As player index: GET_PLAYER_INDEX, 0 cells -> the local player index (0 on this build).
// Plain: the wrapper takes the native mutex at 0x6c7c56a, no script lookup.
#define GTAVI_GET_PLAYER_INDEX_LIVE 0x0707c550ull  // hash 0x26a8372bb81c7a4f: 0 -> 1, plain
// Play As Story key (wrapper linked 0x6c7c8d0): {player index} -> the current player actor's
// persistent Story key, the 32-bit definition word sign-extended (Lucia 0xffffffffd058819f, Jason
// 0x72b3ff4); 0 for a nonzero index byte, no actor, no persistent record or a stale generation. It
// reads the current actor (linked 0xdcdbcb0), not a ped argument. Plain: native mutex only, no
// script lookup.
#define GTAVI_STORY_CHARACTER_KEY_LIVE 0x0707c8d0ull  // hash 0x6bb683fc651cce47: 1 -> 1, plain
// Player > Stats. The character-context attribute pair; both PLAIN (each wrapper takes only the
// native mutex, no script lookup). Getter {character key, attribute} -> one signed word: it
// resolves the key in the context hash table (linked 0x5e35e30, read-only) and returns
// context+0xa8+4*attribute when attribute <= 36, else 0; a MISSING context also returns 0 (a 0 is
// never proof of a record). A negative attribute is not rejected (movsxd, jg only): pass only the
// constants below. Setter {key, attribute, value} -> nothing: same lookup and bound, stores the
// word FIRST, then posts a follow-up event only when the context's linked entity (+0x13c) is live.
// No clamp on the value. Stock passes joaat("jason") / joaat("lucia") literals or the current key
// below.
#define GTAVI_CHAR_ATTR_GET_LIVE 0x06ee5550ull  // hash 0x5bea2e0b99571f5a: 2 -> 1, plain
#define GTAVI_CHAR_ATTR_SET_LIVE 0x06ee56a0ull  // hash 0xc9441974e6fa0bd7: 3 -> 0, plain
// The current Story character's key {} -> u32: dword +4 of the record linked 0x1642400 returns, 0 when none. Stock
// compares it with joaat("jason") and picks joaat("lucia") as the other, and passes it to the getter above.
#define GTAVI_CURRENT_CHARACTER_KEY_LIVE 0x070828d0ull  // hash 0x726ffb7950d1eb82: 0 -> 1, plain
#define GTAVI_CHAR_KEY_JASON 0x257e5bacu  // joaat("jason")
#define GTAVI_CHAR_KEY_LUCIA 0x2fe5af54u  // joaat("lucia")
// Capacity attributes and the paired value stock keeps at a fixed difference (comparison shared VM 3dcecf;
// "Maximum health / stamina / Focus increased"). 32/2 is not paired there. Both builds bound the index at 36.
#define GTAVI_ATTR_MAX_HEALTH 30
#define GTAVI_ATTR_MAX_STAMINA 31
#define GTAVI_ATTR_MAX_FOCUS 33
#define GTAVI_ATTR_HEALTH_PAIR 0
#define GTAVI_ATTR_STAMINA_PAIR 1
#define GTAVI_ATTR_FOCUS_PAIR 3
#define GTAVI_ATTR_INDEX_MAX 36
